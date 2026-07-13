/**
 * @file BackupEngine.cpp
 * @brief 备份引擎的实现
 *
 * 实现了BackupEngine类的所有方法，包括备份和恢复的核心逻辑。
 * 主要功能：
 * - 扫描源文件系统
 * - 计算文件哈希值
 * - 处理符号链接和硬链接
 * - 创建备份清单
 * - 生成各种格式的备份包
 * - 恢复备份数据
 */

#include "core/BackupEngine.h"

#include "core/BackupArchive.h"
#include "core/CompressionArchive.h"
#include "core/CompressionStrategy.h"
#include "core/EncryptionStrategy.h"
#include "core/FileSystemUtils.h"
#include "core/FileScanner.h"
#include "core/WindowsLinkHelper.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <filesystem>
#endif

namespace backup
{
    namespace
    {

        /// 读取文件时的缓冲区大小（1MB）
        constexpr qsizetype kReadBufferSize = 1024 * 1024;

#ifndef Q_OS_WIN
        std::filesystem::path toFilesystemPath(const QString &path)
        {
            return std::filesystem::path(path.toStdString());
        }

        QString fromFilesystemPath(const std::filesystem::path &path)
        {
            return QString::fromStdString(path.string());
        }
#endif

#ifdef Q_OS_WIN
        QString windowsErrorMessage(DWORD errorCode)
        {
            wchar_t *messageBuffer = nullptr;
            const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                              nullptr,
                                              errorCode,
                                              MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                              reinterpret_cast<LPWSTR>(&messageBuffer),
                                              0,
                                              nullptr);
            QString message = size > 0
                                  ? QString::fromWCharArray(messageBuffer).trimmed()
                                  : QStringLiteral("Windows error %1").arg(errorCode);
            if (messageBuffer != nullptr)
            {
                LocalFree(messageBuffer);
            }
            return message;
        }

        struct HardLinkInfo
        {
            bool valid = false;
            QString identityKey;
            DWORD linkCount = 0;
        };

        HardLinkInfo hardLinkInfoForFile(const QString &filePath)
        {
            HardLinkInfo result;
            const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(filePath.utf16()),
                                              FILE_READ_ATTRIBUTES,
                                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                              nullptr,
                                              OPEN_EXISTING,
                                              FILE_ATTRIBUTE_NORMAL,
                                              nullptr);
            if (handle == INVALID_HANDLE_VALUE)
            {
                return result;
            }

            BY_HANDLE_FILE_INFORMATION information = {};
            if (GetFileInformationByHandle(handle, &information) != 0)
            {
                result.valid = true;
                result.linkCount = information.nNumberOfLinks;
                result.identityKey = QStringLiteral("%1:%2:%3")
                                         .arg(information.dwVolumeSerialNumber)
                                         .arg(information.nFileIndexHigh)
                                         .arg(information.nFileIndexLow);
            }
            CloseHandle(handle);
            return result;
        }
#else
        struct HardLinkInfo
        {
            bool valid = false;
            QString identityKey;
            unsigned long linkCount = 0;
        };

        HardLinkInfo hardLinkInfoForFile(const QString &filePath)
        {
            Q_UNUSED(filePath);
            return {};
        }
#endif

        QString absoluteLinkTargetPath(const QString &linkPath, const QString &targetPath)
        {
            const QString normalizedTarget = QDir::fromNativeSeparators(targetPath);
            if (QFileInfo(normalizedTarget).isAbsolute())
            {
                return QDir::cleanPath(normalizedTarget);
            }
            return QDir::cleanPath(QFileInfo(linkPath).absoluteDir().absoluteFilePath(normalizedTarget));
        }

        QString internalTargetRelativePathFor(const QString &linkPath,
                                              const QString &targetPath,
                                              const QStringList &sourceRoots,
                                              const QSet<QString> &backedRelativePaths)
        {
            const QString absoluteTarget = absoluteLinkTargetPath(linkPath, targetPath);
            for (const QString &sourceRoot : sourceRoots)
            {
                if (sourceRoot.isEmpty() || !FileScanner::isPathInside(sourceRoot, absoluteTarget))
                {
                    continue;
                }

                const QString relativePath = FileScanner::normalizeRelativePath(
                    QDir(sourceRoot).relativeFilePath(absoluteTarget));
                if (FileScanner::isSafeRelativePath(relativePath) && backedRelativePaths.contains(relativePath))
                {
                    return relativePath;
                }
            }
            return {};
        }

        QString restorePathKey(const QString &relativePath)
        {
            const QString normalized = FileScanner::normalizeRelativePath(relativePath);
#ifdef Q_OS_WIN
            return normalized.toCaseFolded();
#else
            return normalized;
#endif
        }

        bool isSha256Hex(const QString &value)
        {
            if (value.size() != 64)
            {
                return false;
            }
            return std::all_of(value.cbegin(), value.cend(), [](QChar character)
                               {
                const ushort code = character.unicode();
                return (code >= '0' && code <= '9')
                       || (code >= 'a' && code <= 'f')
                       || (code >= 'A' && code <= 'F'); });
        }

        bool validateRestoreManifest(const QList<DirectoryEntry> &directories,
                                     const QList<FileEntry> &files,
                                     const QList<HardLinkEntry> &hardLinks,
                                     const QList<LinkEntry> &links,
                                     const QString &filesDir,
                                     QString *errorMessage)
        {
            if (errorMessage != nullptr)
            {
                errorMessage->clear();
            }
            QHash<QString, QString> entryTypeByPath;
            QSet<QString> nonDirectoryPaths;
            QSet<QString> allPaths;
            QStringList normalizedPaths;

            const auto registerPath = [&](const QString &relativePath,
                                          const QString &entryType,
                                          bool directory) -> bool
            {
                if (!FileScanner::isSafeRelativePath(relativePath))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("清单包含不安全的%1路径：%2")
                                            .arg(entryType, relativePath);
                    }
                    return false;
                }

                const QString normalized = FileScanner::normalizeRelativePath(relativePath);
                const QString key = restorePathKey(normalized);
                if (entryTypeByPath.contains(key))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("清单路径重复或类型冲突：%1（%2 与 %3）")
                                            .arg(normalized,
                                                 entryTypeByPath.value(key),
                                                 entryType);
                    }
                    return false;
                }

                entryTypeByPath.insert(key, entryType);
                allPaths.insert(key);
                normalizedPaths.append(normalized);
                if (!directory)
                {
                    nonDirectoryPaths.insert(key);
                }
                return true;
            };

            for (const DirectoryEntry &entry : directories)
            {
                if (!registerPath(entry.relativePath, QStringLiteral("目录"), true))
                {
                    return false;
                }
            }

            QHash<QString, FileEntry> fileByPath;
            for (const FileEntry &entry : files)
            {
                if (!registerPath(entry.relativePath, QStringLiteral("文件"), false))
                {
                    return false;
                }
                if (entry.size < 0 || !isSha256Hex(entry.sha256))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("清单文件元数据无效：%1")
                                            .arg(entry.relativePath);
                    }
                    return false;
                }

                QString pathError;
                if (!FileSystemUtils::isPathChainSafeForRestore(filesDir,
                                                                entry.relativePath,
                                                                false,
                                                                &pathError))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("备份文件路径不安全：%1")
                                            .arg(pathError);
                    }
                    return false;
                }

                const QString sourcePath = QDir(filesDir).filePath(entry.relativePath);
                const QFileInfo sourceInfo(sourcePath);
                if (!FileSystemUtils::isRegularFileOnDisk(sourcePath)
                    || sourceInfo.size() != entry.size)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("备份文件缺失、类型错误或大小不一致：%1")
                                            .arg(entry.relativePath);
                    }
                    return false;
                }
                fileByPath.insert(restorePathKey(entry.relativePath), entry);
            }

            for (const HardLinkEntry &entry : hardLinks)
            {
                if (!registerPath(entry.relativePath, QStringLiteral("硬链接"), false)
                    || !FileScanner::isSafeRelativePath(entry.sourceRelativePath))
                {
                    if (errorMessage != nullptr && errorMessage->isEmpty())
                    {
                        *errorMessage = QStringLiteral("清单硬链接元数据无效：%1")
                                            .arg(entry.relativePath);
                    }
                    return false;
                }

                const QString sourceKey = restorePathKey(entry.sourceRelativePath);
                if (!fileByPath.contains(sourceKey)
                    || sourceKey == restorePathKey(entry.relativePath))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("硬链接源文件未记录或与目标相同：%1 -> %2")
                                            .arg(entry.relativePath,
                                                 entry.sourceRelativePath);
                    }
                    return false;
                }
            }

            for (const LinkEntry &entry : links)
            {
                if (!registerPath(entry.relativePath, QStringLiteral("符号链接"), false)
                    || entry.targetPath.isEmpty())
                {
                    if (errorMessage != nullptr && errorMessage->isEmpty())
                    {
                        *errorMessage = QStringLiteral("清单符号链接元数据无效：%1")
                                            .arg(entry.relativePath);
                    }
                    return false;
                }
            }

            for (const QString &relativePath : std::as_const(normalizedPaths))
            {
                QString parentPath = QFileInfo(relativePath).path();
                while (parentPath != QStringLiteral(".") && !parentPath.isEmpty())
                {
                    if (nonDirectoryPaths.contains(restorePathKey(parentPath)))
                    {
                        if (errorMessage != nullptr)
                        {
                            *errorMessage = QStringLiteral("清单路径层级冲突，父路径不是目录：%1")
                                                .arg(parentPath);
                        }
                        return false;
                    }
                    parentPath = QFileInfo(parentPath).path();
                }
            }

            for (const LinkEntry &entry : links)
            {
                if (entry.internalTargetRelativePath.isEmpty())
                {
                    continue;
                }
                if (!FileScanner::isSafeRelativePath(entry.internalTargetRelativePath)
                    || !allPaths.contains(restorePathKey(entry.internalTargetRelativePath)))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("清单符号链接的内部目标无效：%1 -> %2")
                                            .arg(entry.relativePath,
                                                 entry.internalTargetRelativePath);
                    }
                    return false;
                }
            }
            return true;
        }

    } // namespace

    class BackupEngineProgressRangeGuard
    {
    public:
        BackupEngineProgressRangeGuard(BackupEngine &engine, int base, int span)
            : engine_(engine),
              previousBase_(engine.progressBase_),
              previousSpan_(engine.progressSpan_)
        {
            engine_.progressBase_ = qBound(0, base, 100);
            engine_.progressSpan_ = qBound(0, span, 100 - engine_.progressBase_);
        }

        BackupEngineProgressRangeGuard(const BackupEngineProgressRangeGuard &) = delete;
        BackupEngineProgressRangeGuard &operator=(const BackupEngineProgressRangeGuard &) = delete;

        ~BackupEngineProgressRangeGuard()
        {
            engine_.progressBase_ = previousBase_;
            engine_.progressSpan_ = previousSpan_;
        }

    private:
        BackupEngine &engine_;
        int previousBase_ = 0;
        int previousSpan_ = 100;
    };

    void BackupEngine::setLogCallback(LogCallback callback)
    {
        logCallback_ = std::move(callback);
    }

    void BackupEngine::setProgressCallback(ProgressCallback callback)
    {
        progressCallback_ = std::move(callback);
    }

    OperationResult BackupEngine::backupDirectory(const BackupConfig &config)
    {
        if (config.outputMode != BackupConfig::OutputMode::Directory)
        {
            return backupPackage(config);
        }

        OperationResult result;
        reportProgress(0, 1);

        const QFileInfo sourceInfo(config.sourcePath);
        const bool sourceIsShortcut = FileSystemUtils::isWindowsShortcutFile(sourceInfo);
        if ((!sourceInfo.exists() && !sourceIsShortcut) || (!sourceInfo.isFile() && !sourceInfo.isDir() && !sourceIsShortcut))
        {
            result.message = QStringLiteral("备份源不存在，或不是普通文件/目录。");
            return result;
        }

        QDir targetRoot(config.targetRootDir);
        if (!targetRoot.exists() && !targetRoot.mkpath("."))
        {
            result.message = QStringLiteral("无法创建备份目标目录。");
            return result;
        }

        const bool sourceIsLink = sourceInfo.isSymLink() && !sourceIsShortcut;
        const bool sourceIsDirectoryLink = sourceIsLink && sourceInfo.isDir();
        const QString sourceCanonical = (sourceIsLink || sourceIsShortcut)
                                            ? sourceInfo.absoluteFilePath()
                                            : sourceInfo.canonicalFilePath();
        const QString sourceContentRoot = sourceIsDirectoryLink
                                              ? sourceInfo.canonicalFilePath()
                                              : sourceCanonical;
        const QString targetCanonical = QFileInfo(targetRoot.absolutePath()).canonicalFilePath();
        if (sourceCanonical.isEmpty() || sourceContentRoot.isEmpty() || targetCanonical.isEmpty())
        {
            result.message = QStringLiteral("无法解析备份源或目标目录路径。");
            return result;
        }
        if (sourceInfo.isDir() && FileScanner::isPathInside(sourceContentRoot, targetCanonical))
        {
            result.message = QStringLiteral("备份目标目录不能位于源目录内部。");
            return result;
        }

        writeLog(QStringLiteral("正在扫描备份源：%1").arg(sourceCanonical));
        FileScanner scanner(sourceCanonical);
        QString errorMessage;
        const QStringList directories = scanner.scanDirectories(&errorMessage);
        if (!errorMessage.isEmpty())
        {
            result.message = errorMessage;
            return result;
        }
        QStringList files = scanner.scanFiles(config.filter, &errorMessage);
        if (!errorMessage.isEmpty())
        {
            result.message = errorMessage;
            return result;
        }
        files.sort();
        const QStringList links = scanner.scanLinks(config.filter, &errorMessage);
        if (!errorMessage.isEmpty())
        {
            result.message = errorMessage;
            return result;
        }

        QStringList directoriesToRecord = directories;
        if (config.filter.isEnabled())
        {
            QSet<QString> requiredDirectories;
            const auto collectParentDirectories = [&requiredDirectories](const QString &relativePath)
            {
                QString parentPath = QFileInfo(relativePath).path();
                while (!parentPath.isEmpty() && parentPath != QStringLiteral("."))
                {
                    parentPath = FileScanner::normalizeRelativePath(parentPath);
                    requiredDirectories.insert(parentPath);
                    parentPath = QFileInfo(parentPath).path();
                }
            };

            for (const QString &filePath : files)
            {
                collectParentDirectories(scanner.relativePathFor(filePath));
            }
            for (const QString &linkPath : links)
            {
                collectParentDirectories(scanner.relativePathFor(linkPath));
            }

            directoriesToRecord.clear();
            for (const QString &directoryPath : directories)
            {
                const QString relativePath = scanner.relativePathFor(directoryPath);
                if (requiredDirectories.contains(relativePath))
                {
                    directoriesToRecord.append(directoryPath);
                }
            }
        }

        QSet<QString> backedRelativePaths;
        const auto addBackedRelativePath = [&backedRelativePaths](const QString &relativePath)
        {
            const QString normalizedPath = FileScanner::normalizeRelativePath(relativePath);
            if (FileScanner::isSafeRelativePath(normalizedPath))
            {
                backedRelativePaths.insert(normalizedPath);
            }
        };
        for (const QString &directoryPath : directoriesToRecord)
        {
            addBackedRelativePath(scanner.relativePathFor(directoryPath));
        }
        for (const QString &filePath : files)
        {
            addBackedRelativePath(scanner.relativePathFor(filePath));
        }
        for (const QString &linkPath : links)
        {
            addBackedRelativePath(scanner.relativePathFor(linkPath));
        }

        const QStringList internalTargetSourceRoots = {scanner.sourcePath(), sourceContentRoot};

        const QString backupDir = createBackupDir(targetRoot.absolutePath(), &errorMessage);
        if (backupDir.isEmpty())
        {
            result.message = errorMessage;
            return result;
        }

        BackupManifest manifest;
        manifest.setSourcePath(sourceCanonical);

        const QString filesDir = filesDirForBackup(backupDir);
        if (!QDir().mkpath(filesDir))
        {
            result.message = QStringLiteral("无法创建备份文件目录。");
            return result;
        }

        writeLog(QStringLiteral("备份目录：%1").arg(backupDir));

        int completedItems = 0;
        const int totalItems = directoriesToRecord.size() + links.size() + files.size();
        QHash<QString, QString> hardLinkPrimaryByIdentity;

        for (const QString &directoryPath : directoriesToRecord)
        {
            const QFileInfo dirInfo(directoryPath);
            const QString relativePath = scanner.relativePathFor(directoryPath);
            if (!FileScanner::isSafeRelativePath(relativePath))
            {
                result.message = QStringLiteral("发现不安全的目录路径：%1").arg(relativePath);
                return result;
            }

            const QString backupDirectoryPath = QDir(filesDir).filePath(relativePath);
            if (!QDir().mkpath(backupDirectoryPath))
            {
                result.message = QStringLiteral("无法创建备份目录：%1").arg(relativePath);
                return result;
            }

            DirectoryEntry entry;
            entry.relativePath = relativePath;
            entry.lastModified = dirInfo.lastModified().toUTC();
            manifest.addDirectory(entry);

            result.processedDirectories += 1;
            completedItems += 1;
            writeLog(QStringLiteral("已记录目录：%1").arg(relativePath));
            reportProgress(completedItems, totalItems);
        }

        for (const QString &linkPath : links)
        {
            const QFileInfo linkInfo(linkPath);
            const QString relativePath = scanner.relativePathFor(linkPath);
            if (!FileScanner::isSafeRelativePath(relativePath))
            {
                result.message = QStringLiteral("发现不安全的链接路径：%1").arg(relativePath);
                return result;
            }

            QString linkTargetError;
            const QString targetPath = readLinkTarget(linkPath, &linkTargetError);
            if (targetPath.isEmpty())
            {
                result.message = linkTargetError;
                return result;
            }

            LinkEntry entry;
            entry.relativePath = relativePath;
            entry.targetPath = targetPath;
            entry.internalTargetRelativePath = internalTargetRelativePathFor(linkPath,
                                                                             targetPath,
                                                                             internalTargetSourceRoots,
                                                                             backedRelativePaths);
            entry.targetIsDirectory = linkInfo.isDir();
            entry.lastModified = linkInfo.lastModified().toUTC();
            manifest.addLink(entry);

            result.processedLinks += 1;
            completedItems += 1;
            writeLog(QStringLiteral("已记录链接：%1 -> %2").arg(relativePath, targetPath));
            reportProgress(completedItems, totalItems);
        }

        for (int index = 0; index < files.size(); ++index)
        {
            const QString sourcePath = files.at(index);
            const QFileInfo fileInfo(sourcePath);
            const QString relativePath = scanner.relativePathFor(sourcePath);
            if (!FileScanner::isSafeRelativePath(relativePath))
            {
                result.message = QStringLiteral("发现不安全的相对路径：%1").arg(relativePath);
                return result;
            }

            const HardLinkInfo hardLinkInfo = hardLinkInfoForFile(sourcePath);
            if (hardLinkInfo.valid && hardLinkInfo.linkCount > 1 && hardLinkPrimaryByIdentity.contains(hardLinkInfo.identityKey))
            {
                HardLinkEntry entry;
                entry.relativePath = relativePath;
                entry.sourceRelativePath = hardLinkPrimaryByIdentity.value(hardLinkInfo.identityKey);
                entry.lastModified = fileInfo.lastModified().toUTC();
                manifest.addHardLink(entry);

                result.processedHardLinks += 1;
                completedItems += 1;
                writeLog(QStringLiteral("已记录硬链接：%1 -> %2").arg(relativePath, entry.sourceRelativePath));
                reportProgress(completedItems, totalItems);
                continue;
            }

            const int itemStart = completedItems;
            const auto reportFileStageProgress = [this, itemStart, totalItems](int stageStart,
                                                                               int stageSpan,
                                                                               quint64 processedBytes,
                                                                               quint64 totalBytes)
            {
                const int stagePercent = totalBytes == 0
                                             ? stageStart + stageSpan
                                             : stageStart + static_cast<int>(
                                                                (static_cast<long double>(processedBytes) / static_cast<long double>(totalBytes)) * static_cast<long double>(stageSpan));
                const int percent = totalItems <= 0
                                        ? 100
                                        : static_cast<int>(
                                              (static_cast<qint64>(itemStart) * 100 + qBound(0, stagePercent, 100)) / totalItems);
                reportProgressPercent(percent);
            };

            QString hashError;
            const QString hash = hashFile(sourcePath,
                                          &hashError,
                                          [&reportFileStageProgress](quint64 processedBytes,
                                                                     quint64 totalBytes)
                                          {
                                              reportFileStageProgress(0, 45, processedBytes, totalBytes);
                                          });
            if (hash.isEmpty())
            {
                result.message = hashError;
                return result;
            }

            const QString targetPath = QDir(filesDir).filePath(relativePath);
            QString copyError;
            if (!copyFileWithMetadata(sourcePath,
                                      targetPath,
                                      fileInfo.lastModified(),
                                      false,
                                      {},
                                      &copyError,
                                      [&reportFileStageProgress](quint64 processedBytes,
                                                                 quint64 totalBytes)
                                      {
                                          reportFileStageProgress(45, 55, processedBytes, totalBytes);
                                      }))
            {
                result.message = copyError;
                return result;
            }

            FileEntry entry;
            entry.relativePath = relativePath;
            entry.size = fileInfo.size();
            entry.lastModified = fileInfo.lastModified().toUTC();
            entry.sha256 = hash;
            manifest.addFile(entry);
            if (hardLinkInfo.valid && hardLinkInfo.linkCount > 1)
            {
                hardLinkPrimaryByIdentity.insert(hardLinkInfo.identityKey, relativePath);
            }

            result.processedFiles += 1;
            result.processedBytes += fileInfo.size();
            completedItems += 1;
            writeLog(QStringLiteral("已备份：%1").arg(relativePath));
            reportProgress(completedItems, totalItems);
        }

        if (!manifest.saveTo(QDir(backupDir).filePath(BackupManifest::kFileName), &errorMessage))
        {
            result.message = errorMessage;
            return result;
        }

        reportProgress(1, 1);
        result.success = true;
        result.outputPath = backupDir;
        result.message = QStringLiteral("备份完成：备份集中记录普通文件 %1 个，目录条目 %2 个，符号链接 %3 个，硬链接 %4 个。")
                             .arg(result.processedFiles)
                             .arg(result.processedDirectories)
                             .arg(result.processedLinks)
                             .arg(result.processedHardLinks);
        return result;
    }

    OperationResult BackupEngine::backupPackage(const BackupConfig &config)
    {
        OperationResult result;
        reportProgress(0, 1);

        const QFileInfo sourceInfo(config.sourcePath);
        const bool sourceIsShortcut = FileSystemUtils::isWindowsShortcutFile(sourceInfo);
        if ((!sourceInfo.exists() && !sourceIsShortcut) || (!sourceInfo.isFile() && !sourceInfo.isDir() && !sourceIsShortcut))
        {
            result.message = QStringLiteral("备份源不存在，或者不是普通文件/目录。");
            return result;
        }

        QDir targetRoot(config.targetRootDir);
        if (!targetRoot.exists() && !targetRoot.mkpath("."))
        {
            result.message = QStringLiteral("无法创建备份目标目录。");
            return result;
        }

        const bool sourceIsLink = sourceInfo.isSymLink() && !sourceIsShortcut;
        const bool sourceIsDirectoryLink = sourceIsLink && sourceInfo.isDir();
        const QString sourceCanonical = (sourceIsLink || sourceIsShortcut)
                                            ? sourceInfo.absoluteFilePath()
                                            : sourceInfo.canonicalFilePath();
        const QString sourceContentRoot = sourceIsDirectoryLink
                                              ? sourceInfo.canonicalFilePath()
                                              : sourceCanonical;
        const QString targetCanonical = QFileInfo(targetRoot.absolutePath()).canonicalFilePath();
        if (sourceCanonical.isEmpty() || sourceContentRoot.isEmpty() || targetCanonical.isEmpty())
        {
            result.message = QStringLiteral("无法解析备份源或目标目录路径。");
            return result;
        }
        if (sourceInfo.isDir() && FileScanner::isPathInside(sourceContentRoot, targetCanonical))
        {
            result.message = QStringLiteral("备份目标目录不能位于源目录内部。");
            return result;
        }

        const bool encrypted = config.outputMode == BackupConfig::OutputMode::EncryptedCompressedPackage;
        if (encrypted && config.encryptionPassword.isEmpty())
        {
            result.message = QStringLiteral("加密备份需要输入密码。");
            return result;
        }

        QTemporaryDir temporaryRoot;
        if (!temporaryRoot.isValid())
        {
            result.message = QStringLiteral("无法创建临时打包目录。");
            return result;
        }

        BackupConfig directoryConfig = config;
        directoryConfig.outputMode = BackupConfig::OutputMode::Directory;
        directoryConfig.targetRootDir = temporaryRoot.path();

        const bool compressed = config.outputMode == BackupConfig::OutputMode::CompressedPackage;
        const bool needsCompression = compressed || encrypted;
        const int directoryProgressSpan = encrypted ? 35 : (needsCompression ? 45 : 50);
        const int archiveProgressSpan = encrypted ? 25 : (needsCompression ? 30 : 50);
        const int compressionProgressSpan = encrypted ? 20 : (needsCompression ? 25 : 0);
        const int encryptionProgressSpan = encrypted ? 20 : 0;

        writeLog(QStringLiteral("正在生成临时目录备份，用于打包为 qbak。"));
        OperationResult directoryResult;
        {
            BackupEngineProgressRangeGuard progressGuard(*this, 0, directoryProgressSpan);
            directoryResult = backupDirectory(directoryConfig);
        }
        if (!directoryResult.success)
        {
            return directoryResult;
        }

        QString errorMessage;
        const QString baseName = QFileInfo(directoryResult.outputPath).fileName();
        const QString outputPath = createPackagePath(
            targetRoot.absolutePath(),
            baseName,
            QString::fromLatin1(encrypted
                                    ? EncryptionArchive::kExtension
                                    : (compressed ? CompressionArchive::kExtension : BackupArchive::kExtension)),
            &errorMessage);
        if (outputPath.isEmpty())
        {
            directoryResult.success = false;
            directoryResult.message = errorMessage;
            directoryResult.outputPath.clear();
            return directoryResult;
        }

        const QString qbakPath = needsCompression
                                     ? QDir(temporaryRoot.path()).filePath(QStringLiteral("%1.%2").arg(baseName, QString::fromLatin1(BackupArchive::kExtension)))
                                     : outputPath;
        const QString qbakzPath = encrypted
                                      ? QDir(temporaryRoot.path()).filePath(QStringLiteral("%1.%2").arg(baseName, QString::fromLatin1(CompressionArchive::kExtension)))
                                      : outputPath;

        writeLog(QStringLiteral("正在生成 qbak 备份包：%1").arg(qbakPath));
        {
            BackupEngineProgressRangeGuard progressGuard(*this,
                                                         directoryProgressSpan,
                                                         archiveProgressSpan);
            if (!BackupArchive::createFromDirectory(directoryResult.outputPath,
                                                    qbakPath,
                                                    &errorMessage,
                                                    [this](quint64 processedBytes,
                                                           quint64 totalBytes)
                                                    {
                                                        reportProgressBytes(processedBytes, totalBytes);
                                                    }))
            {
                directoryResult.success = false;
                directoryResult.message = errorMessage;
                directoryResult.outputPath.clear();
                return directoryResult;
            }
        }

        if (needsCompression)
        {
            writeLog(QStringLiteral("正在使用 %1 压缩 qbak 备份包：%2")
                         .arg(CompressionStrategyFactory::displayName(config.compressionAlgorithm), qbakzPath));
            {
                BackupEngineProgressRangeGuard progressGuard(*this,
                                                             directoryProgressSpan + archiveProgressSpan,
                                                             compressionProgressSpan);
                if (!CompressionArchive::compressFile(qbakPath,
                                                      qbakzPath,
                                                      config.compressionAlgorithm,
                                                      &errorMessage,
                                                      [this](quint64 processedBytes,
                                                             quint64 totalBytes)
                                                      {
                                                          reportProgressBytes(processedBytes, totalBytes);
                                                      }))
                {
                    directoryResult.success = false;
                    directoryResult.message = errorMessage;
                    directoryResult.outputPath.clear();
                    return directoryResult;
                }
            }
        }

        if (encrypted)
        {
            writeLog(QStringLiteral("正在使用 %1 加密 qbakz 备份包：%2")
                         .arg(EncryptionStrategyFactory::displayName(config.encryptionAlgorithm), outputPath));
            {
                BackupEngineProgressRangeGuard progressGuard(*this,
                                                             directoryProgressSpan + archiveProgressSpan + compressionProgressSpan,
                                                             encryptionProgressSpan);
                if (!EncryptionArchive::encryptFile(qbakzPath,
                                                    outputPath,
                                                    config.encryptionPassword,
                                                    config.encryptionAlgorithm,
                                                    &errorMessage,
                                                    [this](quint64 processedBytes,
                                                           quint64 totalBytes)
                                                    {
                                                        reportProgressBytes(processedBytes, totalBytes);
                                                    }))
                {
                    directoryResult.success = false;
                    directoryResult.message = errorMessage;
                    directoryResult.outputPath.clear();
                    return directoryResult;
                }
            }
        }

        reportProgress(1, 1);
        directoryResult.outputPath = outputPath;
        directoryResult.message = encrypted
                                      ? QStringLiteral("加密备份完成：生成 qbakze 文件，压缩算法 %1，加密算法 %2，记录普通文件 %3 个，目录条目 %4 个，符号链接 %5 个，硬链接 %6 个。")
                                            .arg(CompressionStrategyFactory::displayName(config.compressionAlgorithm))
                                            .arg(EncryptionStrategyFactory::displayName(config.encryptionAlgorithm))
                                            .arg(directoryResult.processedFiles)
                                            .arg(directoryResult.processedDirectories)
                                            .arg(directoryResult.processedLinks)
                                            .arg(directoryResult.processedHardLinks)
                                  : compressed
                                      ? QStringLiteral("压缩备份完成：生成 qbakz 文件，压缩算法 %1，记录普通文件 %2 个，目录条目 %3 个，符号链接 %4 个，硬链接 %5 个。")
                                            .arg(CompressionStrategyFactory::displayName(config.compressionAlgorithm))
                                            .arg(directoryResult.processedFiles)
                                            .arg(directoryResult.processedDirectories)
                                            .arg(directoryResult.processedLinks)
                                            .arg(directoryResult.processedHardLinks)
                                      : QStringLiteral("打包备份完成：生成 qbak 文件，记录普通文件 %1 个，目录条目 %2 个，符号链接 %3 个，硬链接 %4 个。")
                                            .arg(directoryResult.processedFiles)
                                            .arg(directoryResult.processedDirectories)
                                            .arg(directoryResult.processedLinks)
                                            .arg(directoryResult.processedHardLinks);
        return directoryResult;
    }

    OperationResult BackupEngine::restoreDirectory(const RestoreConfig &config)
    {
        OperationResult result;
        reportProgress(0, 1);

        const QFileInfo backupPathInfo(config.backupDir);
        if (backupPathInfo.isFile())
        {
            const bool isQbak = BackupArchive::isArchivePath(config.backupDir);
            const bool isQbakz = CompressionArchive::isCompressedPath(config.backupDir);
            const bool isQbakze = EncryptionArchive::isEncryptedPath(config.backupDir);
            if (!isQbak && !isQbakz && !isQbakze)
            {
                result.message = QStringLiteral("所选文件不是受支持的 qbak/qbakz/qbakze 备份包。");
                return result;
            }
            if (isQbakze && config.encryptionPassword.isEmpty())
            {
                result.message = QStringLiteral("还原加密备份包需要输入密码。");
                return result;
            }

            QTemporaryDir temporaryRoot;
            if (!temporaryRoot.isValid())
            {
                result.message = QStringLiteral("无法创建临时还原目录。");
                return result;
            }

            QString errorMessage;
            QString qbakzPath = backupPathInfo.absoluteFilePath();
            QString qbakPath = backupPathInfo.absoluteFilePath();
            if (isQbakze)
            {
                qbakzPath = QDir(temporaryRoot.path()).filePath(QStringLiteral("decrypted.%1").arg(QString::fromLatin1(CompressionArchive::kExtension)));
                writeLog(QStringLiteral("正在解密 qbakze 备份包：%1").arg(backupPathInfo.absoluteFilePath()));
                {
                    BackupEngineProgressRangeGuard progressGuard(*this, 0, 25);
                    if (!EncryptionArchive::decryptFile(backupPathInfo.absoluteFilePath(),
                                                        qbakzPath,
                                                        config.encryptionPassword,
                                                        &errorMessage,
                                                        [this](quint64 processedBytes,
                                                               quint64 totalBytes)
                                                        {
                                                            reportProgressBytes(processedBytes, totalBytes);
                                                        }))
                    {
                        result.message = errorMessage;
                        return result;
                    }
                }
            }

            const bool needsDecompression = isQbakz || isQbakze;
            if (needsDecompression)
            {
                qbakPath = QDir(temporaryRoot.path()).filePath(QStringLiteral("decompressed.%1").arg(QString::fromLatin1(BackupArchive::kExtension)));
                writeLog(QStringLiteral("正在解压 qbakz 备份包：%1").arg(qbakzPath));
                {
                    BackupEngineProgressRangeGuard progressGuard(*this, isQbakze ? 25 : 0, isQbakze ? 25 : 30);
                    if (!CompressionArchive::decompressFile(qbakzPath,
                                                            qbakPath,
                                                            &errorMessage,
                                                            [this](quint64 processedBytes,
                                                                   quint64 totalBytes)
                                                            {
                                                                reportProgressBytes(processedBytes,
                                                                                    totalBytes);
                                                            }))
                    {
                        result.message = errorMessage;
                        return result;
                    }
                }
            }

            const QString extractedBackupDir = QDir(temporaryRoot.path()).filePath("backup");
            writeLog(QStringLiteral("正在解包 qbak 备份包：%1").arg(qbakPath));
            {
                BackupEngineProgressRangeGuard progressGuard(*this,
                                                             isQbakze ? 50 : (isQbakz ? 30 : 0),
                                                             isQbakze ? 25 : (isQbakz ? 30 : 40));
                if (!BackupArchive::extractToDirectory(qbakPath,
                                                       extractedBackupDir,
                                                       &errorMessage,
                                                       [this](quint64 processedBytes,
                                                              quint64 totalBytes)
                                                       {
                                                           reportProgressBytes(processedBytes, totalBytes);
                                                       }))
                {
                    result.message = errorMessage;
                    return result;
                }
            }

            RestoreConfig directoryConfig = config;
            directoryConfig.backupDir = extractedBackupDir;
            BackupEngineProgressRangeGuard progressGuard(*this,
                                                         isQbakze ? 75 : (isQbakz ? 60 : 40),
                                                         isQbakze ? 25 : (isQbakz ? 40 : 60));
            return restoreDirectory(directoryConfig);
        }

        const QDir backupDir(config.backupDir);
        const QString manifestPath = backupDir.filePath(BackupManifest::kFileName);
        if (!QFileInfo::exists(manifestPath))
        {
            result.message = QStringLiteral("所选目录不是有效备份目录，缺少 manifest.json。");
            return result;
        }

        QDir restoreDir(config.restoreDir);
        QString errorMessage;
        BackupManifest manifest;
        if (!BackupManifest::loadFrom(manifestPath, &manifest, &errorMessage))
        {
            result.message = errorMessage;
            return result;
        }

        const QString filesDir = filesDirForBackup(backupDir.absolutePath());
        if (!QFileInfo(filesDir).isDir())
        {
            result.message = QStringLiteral("备份文件目录缺失。");
            return result;
        }

        writeLog(QStringLiteral("正在还原备份：%1").arg(backupDir.absolutePath()));
        writeLog(QStringLiteral("还原目标：%1").arg(restoreDir.absolutePath()));

        const QList<DirectoryEntry> directories = manifest.directories();
        const QList<LinkEntry> links = manifest.links();
        const QList<FileEntry> files = manifest.files();
        const QList<HardLinkEntry> hardLinks = manifest.hardLinks();
        QString pathSafetyError;
        if (!FileSystemUtils::isPathChainSafeForRestore(backupDir.absolutePath(),
                                                        QStringLiteral("files"),
                                                        true,
                                                        &pathSafetyError))
        {
            result.message = QStringLiteral("备份文件目录不安全：%1").arg(pathSafetyError);
            return result;
        }
        if (!validateRestoreManifest(directories,
                                     files,
                                     hardLinks,
                                     links,
                                     filesDir,
                                     &errorMessage))
        {
            result.message = errorMessage;
            return result;
        }

        const auto validateRestorePath = [&restoreDir, &result](const QString &relativePath,
                                                                 bool includeLeaf) -> bool
        {
            QString pathError;
            if (FileSystemUtils::isPathChainSafeForRestore(restoreDir.absolutePath(),
                                                           relativePath,
                                                           includeLeaf,
                                                           &pathError))
            {
                return true;
            }
            result.message = QStringLiteral("恢复目标路径不安全：%1").arg(pathError);
            return false;
        };

        for (const DirectoryEntry &entry : directories)
        {
            if (!validateRestorePath(entry.relativePath, true))
            {
                return result;
            }
        }
        for (const FileEntry &entry : files)
        {
            if (!validateRestorePath(entry.relativePath, false))
            {
                return result;
            }
        }
        for (const HardLinkEntry &entry : hardLinks)
        {
            if (!validateRestorePath(entry.relativePath, false)
                || !validateRestorePath(entry.sourceRelativePath, false))
            {
                return result;
            }
        }
        for (const LinkEntry &entry : links)
        {
            if (!validateRestorePath(entry.relativePath, false)
                || (!entry.internalTargetRelativePath.isEmpty()
                    && !validateRestorePath(entry.internalTargetRelativePath, false)))
            {
                return result;
            }
        }

        int completedItems = 0;
        const int totalItems = directories.size() + links.size() + files.size() + hardLinks.size();
        constexpr int kValidationProgressSpan = 20;
        constexpr int kRestoreProgressSpan = 100 - kValidationProgressSpan;
        const auto reportRestoreItemProgress = [this,
                                                totalItems,
                                                kValidationProgressSpan,
                                                kRestoreProgressSpan](int completed,
                                                                      int itemPercent = 0)
        {
            const int boundedItemPercent = qBound(0, itemPercent, 100);
            const long double completedEquivalent = static_cast<long double>(completed)
                                                    + static_cast<long double>(boundedItemPercent) / 100.0L;
            const int restorePercent = totalItems <= 0
                                           ? 100
                                           : kValidationProgressSpan
                                                 + static_cast<int>((completedEquivalent
                                                                     / static_cast<long double>(totalItems))
                                                                    * kRestoreProgressSpan);
            reportProgressPercent(qBound(kValidationProgressSpan, restorePercent, 100));
        };

        long double totalValidationBytes = 0.0L;
        for (const FileEntry &entry : files)
        {
            totalValidationBytes += static_cast<long double>(entry.size);
        }
        long double validatedBytes = 0.0L;
        writeLog(QStringLiteral("正在验证备份清单与文件完整性。"));
        for (const FileEntry &entry : files)
        {
            const QString sourcePath = QDir(filesDir).filePath(entry.relativePath);
            QString hashError;
            const QString sourceHash = hashFile(
                sourcePath,
                &hashError,
                [this,
                 validatedBytes,
                 totalValidationBytes,
                 kValidationProgressSpan](quint64 processedBytes,
                                          quint64)
                {
                    const long double currentBytes = validatedBytes
                                                     + static_cast<long double>(processedBytes);
                    const int percent = totalValidationBytes <= 0.0L
                                            ? kValidationProgressSpan
                                            : static_cast<int>((currentBytes / totalValidationBytes)
                                                               * kValidationProgressSpan);
                    reportProgressPercent(qBound(0, percent, kValidationProgressSpan));
                });
            if (sourceHash.isEmpty())
            {
                result.message = hashError;
                return result;
            }
            if (sourceHash.compare(entry.sha256, Qt::CaseInsensitive) != 0)
            {
                result.message = QStringLiteral("备份文件校验失败：%1").arg(entry.relativePath);
                return result;
            }
            validatedBytes += static_cast<long double>(entry.size);
        }
        reportProgressPercent(kValidationProgressSpan);

        QSet<QString> requiredHardLinkSources;
        QHash<QString, FileEntry> fileEntryByRelativePath;
        QSet<QString> availableHardLinkSources;

        for (const HardLinkEntry &entry : hardLinks)
        {
            requiredHardLinkSources.insert(entry.sourceRelativePath);
        }
        for (const FileEntry &entry : files)
        {
            fileEntryByRelativePath.insert(entry.relativePath, entry);
        }

        const auto validateExistingHardLinkSource = [this, &result](const FileEntry &entry,
                                                                    const QString &targetPath,
                                                                    const ByteProgressCallback &progressCallback) -> bool
        {
            if (!FileSystemUtils::isRegularFileOnDisk(targetPath))
            {
                result.message = QStringLiteral("硬链接源不是可用的普通文件：%1").arg(entry.relativePath);
                return false;
            }

            QString hashError;
            const QString existingHash = hashFile(targetPath, &hashError, progressCallback);
            if (existingHash.isEmpty())
            {
                result.message = hashError;
                return false;
            }
            if (existingHash != entry.sha256)
            {
                result.message = QStringLiteral("现有硬链接源与备份清单不一致：%1").arg(entry.relativePath);
                return false;
            }
            return true;
        };

        for (const HardLinkEntry &entry : hardLinks)
        {
            if (!FileScanner::isSafeRelativePath(entry.relativePath)
                || !FileScanner::isSafeRelativePath(entry.sourceRelativePath))
            {
                result.message = QStringLiteral("清单包含不安全的硬链接路径：%1").arg(entry.relativePath);
                return result;
            }

            if (!fileEntryByRelativePath.contains(entry.sourceRelativePath))
            {
                result.message = QStringLiteral("硬链接源文件未在普通文件清单中记录：%1")
                                     .arg(entry.sourceRelativePath);
                return result;
            }
        }

        if (!config.overwriteExisting)
        {
            for (const QString &sourceRelativePath : requiredHardLinkSources)
            {
                const QString targetPath = restoreDir.filePath(sourceRelativePath);
                if (!FileSystemUtils::pathExistsOnDisk(targetPath)
                    && !QFileInfo(targetPath).isSymLink())
                {
                    continue;
                }

                const FileEntry &sourceEntry = fileEntryByRelativePath.value(sourceRelativePath);
                if (!validateExistingHardLinkSource(sourceEntry, targetPath, {}))
                {
                    return result;
                }

                availableHardLinkSources.insert(sourceRelativePath);
                writeLog(QStringLiteral("预检查通过：现有文件可作为硬链接源：%1")
                             .arg(sourceRelativePath));
            }
        }

        if (!restoreDir.exists() && !restoreDir.mkpath("."))
        {
            result.message = QStringLiteral("无法创建还原目标目录。");
            return result;
        }

        for (const DirectoryEntry &entry : directories)
        {
            if (!validateRestorePath(entry.relativePath, true))
            {
                return result;
            }

            const QString targetPath = restoreDir.filePath(entry.relativePath);
            if (!QDir().mkpath(targetPath))
            {
                result.message = QStringLiteral("无法创建还原目录：%1").arg(entry.relativePath);
                return result;
            }

            result.processedDirectories += 1;
            completedItems += 1;
            writeLog(QStringLiteral("已创建目录：%1").arg(entry.relativePath));
            reportRestoreItemProgress(completedItems);
        }

        for (int index = 0; index < files.size(); ++index)
        {
            const FileEntry &entry = files.at(index);
            if (!validateRestorePath(entry.relativePath, false))
            {
                return result;
            }

            const QString sourcePath = QDir(filesDir).filePath(entry.relativePath);
            const QString targetPath = restoreDir.filePath(entry.relativePath);
            const int itemStart = completedItems;
            const auto reportFileStageProgress = [&reportRestoreItemProgress,
                                                  itemStart](quint64 processedBytes,
                                                             quint64 totalBytes)
            {
                const int itemPercent = totalBytes == 0
                                            ? 100
                                            : static_cast<int>(
                                                  (static_cast<long double>(processedBytes)
                                                   / static_cast<long double>(totalBytes))
                                                  * 100.0L);
                reportRestoreItemProgress(itemStart, itemPercent);
            };

            if (!FileSystemUtils::pathExistsOnDisk(sourcePath))
            {
                result.message = QStringLiteral("备份文件缺失：%1").arg(entry.relativePath);
                return result;
            }

            if (FileSystemUtils::pathExistsOnDisk(targetPath) && !config.overwriteExisting)
            {
                if (requiredHardLinkSources.contains(entry.relativePath)
                    && !availableHardLinkSources.contains(entry.relativePath))
                {
                    if (!validateExistingHardLinkSource(entry,
                                                        targetPath,
                                                        reportFileStageProgress))
                    {
                        return result;
                    }
                    availableHardLinkSources.insert(entry.relativePath);
                    writeLog(QStringLiteral("已验证现有文件可作为硬链接源：%1").arg(entry.relativePath));
                }

                result.skippedFiles += 1;
                writeLog(QStringLiteral("已跳过现有文件：%1").arg(entry.relativePath));
                completedItems += 1;
                reportRestoreItemProgress(completedItems);
                continue;
            }

            QString copyError;
            if (!copyFileWithMetadata(sourcePath,
                                      targetPath,
                                      entry.lastModified,
                                      config.overwriteExisting,
                                      entry.sha256,
                                      &copyError,
                                      reportFileStageProgress))
            {
                result.message = copyError;
                return result;
            }

            if (requiredHardLinkSources.contains(entry.relativePath))
            {
                availableHardLinkSources.insert(entry.relativePath);
            }

            result.processedFiles += 1;
            result.processedBytes += entry.size;
            completedItems += 1;
            writeLog(QStringLiteral("已还原：%1").arg(entry.relativePath));
            reportRestoreItemProgress(completedItems);
        }

        for (const HardLinkEntry &entry : hardLinks)
        {
            if (!validateRestorePath(entry.relativePath, false)
                || !validateRestorePath(entry.sourceRelativePath, false))
            {
                return result;
            }

            const QString targetPath = restoreDir.filePath(entry.relativePath);
            const QFileInfo targetInfo(targetPath);
            if ((FileSystemUtils::pathExistsOnDisk(targetPath) || targetInfo.isSymLink()) && !config.overwriteExisting)
            {
                result.skippedFiles += 1;
                completedItems += 1;
                writeLog(QStringLiteral("已跳过现有硬链接目标：%1").arg(entry.relativePath));
                reportRestoreItemProgress(completedItems);
                continue;
            }

            if (!availableHardLinkSources.contains(entry.sourceRelativePath))
            {
                if (!fileEntryByRelativePath.contains(entry.sourceRelativePath))
                {
                    result.message = QStringLiteral("硬链接源文件未在普通文件清单中记录：%1").arg(entry.sourceRelativePath);
                    return result;
                }

                const QString sourcePath = restoreDir.filePath(entry.sourceRelativePath);
                if (!validateExistingHardLinkSource(fileEntryByRelativePath.value(entry.sourceRelativePath),
                                                    sourcePath,
                                                    {}))
                {
                    return result;
                }
                availableHardLinkSources.insert(entry.sourceRelativePath);
            }

            QString createError;
            if (!createHardLink(entry, restoreDir.absolutePath(), config.overwriteExisting, &createError))
            {
                result.message = createError;
                return result;
            }

            result.processedHardLinks += 1;
            completedItems += 1;
            writeLog(QStringLiteral("已还原硬链接：%1 -> %2")
                         .arg(entry.relativePath, entry.sourceRelativePath));
            reportRestoreItemProgress(completedItems);
        }

        for (const LinkEntry &entry : links)
        {
            if (!validateRestorePath(entry.relativePath, false))
            {
                return result;
            }

            const QString targetPath = restoreDir.filePath(entry.relativePath);
            const QFileInfo targetInfo(targetPath);
            if ((FileSystemUtils::pathExistsOnDisk(targetPath) || targetInfo.isSymLink())
                && !config.overwriteExisting)
            {
                result.skippedFiles += 1;
                completedItems += 1;
                writeLog(QStringLiteral("已跳过现有符号链接放置路径：%1")
                             .arg(entry.relativePath));
                reportRestoreItemProgress(completedItems);
                continue;
            }

            QString createError;
            if (!createLink(entry, restoreDir.absolutePath(), config.overwriteExisting, &createError))
            {
                result.message = createError;
                return result;
            }

            result.processedLinks += 1;
            completedItems += 1;
            writeLog(QStringLiteral("已还原链接：%1").arg(entry.relativePath));
            reportRestoreItemProgress(completedItems);
        }

        reportProgressPercent(100);
        result.success = true;
        result.outputPath = restoreDir.absolutePath();
        result.message = QStringLiteral("还原完成：恢复普通文件 %1 个，创建目录 %2 个，恢复符号链接 %3 个，恢复硬链接 %4 个，跳过已有条目 %5 个。")
                             .arg(result.processedFiles)
                             .arg(result.processedDirectories)
                             .arg(result.processedLinks)
                             .arg(result.processedHardLinks)
                             .arg(result.skippedFiles);
        return result;
    }

    QString BackupEngine::createBackupDir(const QString &targetRootDir, QString *errorMessage) const
    {
        QDir targetRoot(targetRootDir);
        const QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
        const QString baseName = QStringLiteral("backup_%1").arg(timestamp);

        for (int suffix = 0; suffix < 1000; ++suffix)
        {
            const QString dirName = suffix == 0
                                        ? baseName
                                        : QStringLiteral("%1_%2").arg(baseName).arg(suffix);
            if (targetRoot.exists(dirName))
            {
                continue;
            }
            if (targetRoot.mkpath(dirName))
            {
                return targetRoot.filePath(dirName);
            }
        }

        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("无法创建唯一的备份目录。");
        }
        return {};
    }

    QString BackupEngine::createPackagePath(const QString &targetRootDir,
                                            const QString &baseName,
                                            const QString &extension,
                                            QString *errorMessage) const
    {
        QDir targetRoot(targetRootDir);
        if (!targetRoot.exists() && !targetRoot.mkpath("."))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建备份包目标目录。");
            }
            return {};
        }

        const QString normalizedBaseName = baseName.trimmed().isEmpty()
                                               ? QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")
                                               : baseName.trimmed();
        const QString normalizedExtension = extension.startsWith('.')
                                                ? extension.mid(1)
                                                : extension;
        for (int suffix = 0; suffix < 1000; ++suffix)
        {
            const QString fileName = suffix == 0
                                         ? QStringLiteral("%1.%2")
                                               .arg(normalizedBaseName, normalizedExtension)
                                         : QStringLiteral("%1_%2.%3")
                                               .arg(normalizedBaseName)
                                               .arg(suffix)
                                               .arg(normalizedExtension);
            const QString packagePath = targetRoot.filePath(fileName);
            if (!QFileInfo::exists(packagePath))
            {
                return packagePath;
            }
        }

        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("无法创建唯一的备份包文件名。");
        }
        return {};
    }

    QString BackupEngine::hashFile(const QString &filePath,
                                   QString *errorMessage,
                                   const ByteProgressCallback &progressCallback) const
    {
        QFile file(filePath);
        if (!file.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取文件：%1，原因：%2")
                                    .arg(filePath, file.errorString());
            }
            return {};
        }

        QCryptographicHash hash(QCryptographicHash::Sha256);
        const quint64 totalBytes = static_cast<quint64>(QFileInfo(filePath).size());
        quint64 processedBytes = 0;
        if (progressCallback)
        {
            progressCallback(processedBytes, totalBytes);
        }
        while (!file.atEnd())
        {
            const QByteArray data = file.read(kReadBufferSize);
            if (file.error() != QFileDevice::NoError)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("读取文件失败：%1，原因：%2")
                                        .arg(filePath, file.errorString());
                }
                return {};
            }
            hash.addData(data);
            processedBytes += static_cast<quint64>(data.size());
            if (progressCallback)
            {
                progressCallback(processedBytes, totalBytes);
            }
        }

        if (progressCallback)
        {
            progressCallback(totalBytes, totalBytes);
        }
        return QString::fromLatin1(hash.result().toHex());
    }

    bool BackupEngine::copyFileWithMetadata(const QString &sourcePath,
                                            const QString &targetPath,
                                            const QDateTime &lastModified,
                                            bool overwriteExisting,
                                            const QString &expectedSha256,
                                            QString *errorMessage,
                                            const ByteProgressCallback &progressCallback) const
    {
        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建目标目录：%1").arg(targetInfo.absolutePath());
            }
            return false;
        }

        const bool targetExists = FileSystemUtils::pathExistsOnDisk(targetPath)
                                  || targetInfo.isSymLink();
        if (targetExists)
        {
            if (!overwriteExisting)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("目标文件已存在：%1").arg(targetPath);
                }
                return false;
            }
            if (targetInfo.isDir() && !targetInfo.isSymLink())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法用文件覆盖现有目录：%1").arg(targetPath);
                }
                return false;
            }
        }

        QFile sourceFile(sourcePath);
        if (!sourceFile.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取源文件：%1，原因：%2").arg(sourcePath, sourceFile.errorString());
            }
            return false;
        }

        QSaveFile targetFile(targetPath);
        if (!targetFile.open(QIODevice::WriteOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建目标文件：%1，原因：%2").arg(targetPath, targetFile.errorString());
            }
            return false;
        }

        const quint64 totalBytes = static_cast<quint64>(QFileInfo(sourcePath).size());
        quint64 processedBytes = 0;
        QCryptographicHash copiedHash(QCryptographicHash::Sha256);
        if (progressCallback)
        {
            progressCallback(processedBytes, totalBytes);
        }
        while (!sourceFile.atEnd())
        {
            const QByteArray chunk = sourceFile.read(kReadBufferSize);
            if (chunk.isEmpty() && sourceFile.error() != QFileDevice::NoError)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("读取源文件失败：%1，原因：%2").arg(sourcePath, sourceFile.errorString());
                }
                return false;
            }
            if (targetFile.write(chunk) != chunk.size())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("写入目标文件失败：%1，原因：%2").arg(targetPath, targetFile.errorString());
                }
                return false;
            }
            copiedHash.addData(chunk);
            processedBytes += static_cast<quint64>(chunk.size());
            if (progressCallback)
            {
                progressCallback(processedBytes, totalBytes);
            }
        }

        if (!expectedSha256.isEmpty()
            && QString::fromLatin1(copiedHash.result().toHex())
                       .compare(expectedSha256, Qt::CaseInsensitive)
                   != 0)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("文件校验失败，未写入恢复目标：%1")
                                    .arg(sourcePath);
            }
            return false;
        }

        if (!targetFile.commit())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("保存目标文件失败：%1，原因：%2").arg(targetPath, targetFile.errorString());
            }
            return false;
        }

        QFile writtenFile(targetPath);
        if (writtenFile.open(QIODevice::ReadWrite))
        {
            writtenFile.setFileTime(lastModified.toUTC(), QFileDevice::FileModificationTime);
        }
        if (progressCallback)
        {
            progressCallback(totalBytes, totalBytes);
        }
        return true;
    }

    QString BackupEngine::readLinkTarget(const QString &linkPath, QString *errorMessage) const
    {
#ifdef Q_OS_WIN
        const QString target = QFileInfo(linkPath).symLinkTarget();
        if (target.isEmpty())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取链接目标：%1").arg(linkPath);
            }
            return {};
        }
        return QDir::fromNativeSeparators(target);
#else
        std::error_code errorCode;
        const std::filesystem::path target = std::filesystem::read_symlink(
            toFilesystemPath(linkPath),
            errorCode);
        if (errorCode)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取链接目标：%1，原因：%2")
                                    .arg(linkPath, QString::fromStdString(errorCode.message()));
            }
            return {};
        }
        return QDir::fromNativeSeparators(fromFilesystemPath(target));
#endif
    }

    bool BackupEngine::createLink(const LinkEntry &entry,
                                  const QString &restoreRootDir,
                                  bool overwriteExisting,
                                  QString *errorMessage) const
    {
        const QString targetPath = QDir(restoreRootDir).filePath(entry.relativePath);
        if (!entry.internalTargetRelativePath.isEmpty() && !FileScanner::isSafeRelativePath(entry.internalTargetRelativePath))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("清单包含不安全的链接目标路径：%1")
                                    .arg(entry.internalTargetRelativePath);
            }
            return false;
        }
        const QString linkTargetPath = entry.internalTargetRelativePath.isEmpty()
                                           ? entry.targetPath
                                           : QDir(restoreRootDir).filePath(entry.internalTargetRelativePath);
        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建链接父目录：%1").arg(targetInfo.absolutePath());
            }
            return false;
        }

        if (targetInfo.exists() || targetInfo.isSymLink())
        {
            if (!overwriteExisting)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("符号链接放置路径已存在：%1").arg(targetPath);
                }
                return false;
            }

            if (targetInfo.isDir() && !targetInfo.isSymLink())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("目标路径是普通目录，无法安全覆盖为链接：%1").arg(targetPath);
                }
                return false;
            }

#ifdef Q_OS_WIN
            const BOOL removed = targetInfo.isDir() && targetInfo.isSymLink()
                                     ? RemoveDirectoryW(reinterpret_cast<LPCWSTR>(targetPath.utf16()))
                                     : DeleteFileW(reinterpret_cast<LPCWSTR>(targetPath.utf16()));
            if (removed == 0)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法覆盖已有链接或文件：%1，原因：%2")
                                        .arg(targetPath, windowsErrorMessage(GetLastError()));
                }
                return false;
            }
#else
            std::error_code removeError;
            std::filesystem::remove(toFilesystemPath(targetPath), removeError);
            if (removeError)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法覆盖已有链接或文件：%1，原因：%2")
                                        .arg(targetPath, QString::fromStdString(removeError.message()));
                }
                return false;
            }
#endif
        }

#ifdef Q_OS_WIN
        DWORD flags = entry.targetIsDirectory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
#ifdef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
        flags |= SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
#else
        flags |= 0x2;
#endif
        const BOOLEAN created = CreateSymbolicLinkW(reinterpret_cast<LPCWSTR>(targetPath.utf16()),
                                                    reinterpret_cast<LPCWSTR>(linkTargetPath.utf16()),
                                                    flags);
        if (created == 0)
        {
            const DWORD errorCode = GetLastError();
            if (errorCode == ERROR_PRIVILEGE_NOT_HELD)
            {
                writeLog(QStringLiteral("当前权限不足，正在通过 Windows runas 请求管理员权限恢复符号链接：%1").arg(entry.relativePath));
                QString elevationError;
                if (WindowsLinkHelper::createLinkWithElevation(targetPath,
                                                               linkTargetPath,
                                                               entry.targetIsDirectory,
                                                               &elevationError))
                {
                    writeLog(QStringLiteral("管理员 helper 已恢复符号链接：%1").arg(entry.relativePath));
                    return true;
                }
                if (errorMessage != nullptr)
                {
                    *errorMessage = elevationError;
                }
                return false;
            }

            QString reason = windowsErrorMessage(errorCode);
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建链接：%1 -> %2，原因：%3")
                                    .arg(targetPath, linkTargetPath, reason);
            }
            return false;
        }
        writeLog(QStringLiteral("当前权限已恢复符号链接：%1").arg(entry.relativePath));
#else
        std::error_code createError;
        if (entry.targetIsDirectory)
        {
            std::filesystem::create_directory_symlink(toFilesystemPath(linkTargetPath),
                                                      toFilesystemPath(targetPath),
                                                      createError);
        }
        else
        {
            std::filesystem::create_symlink(toFilesystemPath(linkTargetPath),
                                            toFilesystemPath(targetPath),
                                            createError);
        }

        if (createError)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建链接：%1 -> %2，原因：%3")
                                    .arg(targetPath,
                                         linkTargetPath,
                                         QString::fromStdString(createError.message()));
            }
            return false;
        }
#endif
        return true;
    }

    bool BackupEngine::createHardLink(const HardLinkEntry &entry,
                                      const QString &restoreRootDir,
                                      bool overwriteExisting,
                                      QString *errorMessage) const
    {
        const QString targetPath = QDir(restoreRootDir).filePath(entry.relativePath);
        const QString sourcePath = QDir(restoreRootDir).filePath(entry.sourceRelativePath);
        const QFileInfo targetInfo(targetPath);

        const QString normalizedTargetPath = QDir::cleanPath(QDir::fromNativeSeparators(targetInfo.absoluteFilePath()));
        const QString normalizedSourcePath = QDir::cleanPath(QDir::fromNativeSeparators(QFileInfo(sourcePath).absoluteFilePath()));
#ifdef Q_OS_WIN
        const bool sameSourceAndTarget = normalizedTargetPath.compare(normalizedSourcePath, Qt::CaseInsensitive) == 0;
#else
        const bool sameSourceAndTarget = normalizedTargetPath == normalizedSourcePath;
#endif
        if (sameSourceAndTarget)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("硬链接目标不能与源文件相同：%1").arg(entry.relativePath);
            }
            return false;
        }

        if (!FileSystemUtils::isRegularFileOnDisk(sourcePath))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("硬链接主文件不是可用的普通文件，无法创建硬链接：%1 -> %2")
                                    .arg(entry.relativePath, entry.sourceRelativePath);
            }
            return false;
        }

        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建硬链接父目录：%1").arg(targetInfo.absolutePath());
            }
            return false;
        }

        if (FileSystemUtils::pathExistsOnDisk(targetPath) || targetInfo.isSymLink())
        {
            if (!overwriteExisting)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("硬链接目标路径已存在：%1").arg(targetPath);
                }
                return false;
            }

            if (targetInfo.isDir() && !targetInfo.isSymLink())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("目标路径是普通目录，无法安全覆盖为硬链接：%1").arg(targetPath);
                }
                return false;
            }

#ifdef Q_OS_WIN
            const BOOL removed = targetInfo.isDir() && targetInfo.isSymLink()
                                     ? RemoveDirectoryW(reinterpret_cast<LPCWSTR>(targetPath.utf16()))
                                     : DeleteFileW(reinterpret_cast<LPCWSTR>(targetPath.utf16()));
            if (removed == 0)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法覆盖已有文件以创建硬链接：%1，原因：%2")
                                        .arg(targetPath, windowsErrorMessage(GetLastError()));
                }
                return false;
            }
#else
            std::error_code removeError;
            std::filesystem::remove(toFilesystemPath(targetPath), removeError);
            if (removeError)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法覆盖已有文件以创建硬链接：%1，原因：%2")
                                        .arg(targetPath,
                                             QString::fromStdString(removeError.message()));
                }
                return false;
            }
#endif
        }

#ifdef Q_OS_WIN
        const BOOL created = CreateHardLinkW(reinterpret_cast<LPCWSTR>(targetPath.utf16()),
                                             reinterpret_cast<LPCWSTR>(sourcePath.utf16()),
                                             nullptr);
        if (created == 0)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建硬链接：%1 -> %2，原因：%3")
                                    .arg(targetPath, sourcePath, windowsErrorMessage(GetLastError()));
            }
            return false;
        }
#else
        std::error_code createError;
        std::filesystem::create_hard_link(toFilesystemPath(sourcePath),
                                          toFilesystemPath(targetPath),
                                          createError);
        if (createError)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建硬链接：%1 -> %2，原因：%3")
                                    .arg(targetPath,
                                         sourcePath,
                                         QString::fromStdString(createError.message()));
            }
            return false;
        }
#endif

        return true;
    }

    QString BackupEngine::filesDirForBackup(const QString &backupDir) const
    {
        return QDir(backupDir).filePath(QStringLiteral("files"));
    }

    void BackupEngine::reportProgress(int processed, int total) const
    {
        if (total <= 0)
        {
            reportProgressPercent(100);
            return;
        }

        reportProgressPercent(qBound(0, (processed * 100) / total, 100));
    }

    void BackupEngine::reportProgressPercent(int percent) const
    {
        if (!progressCallback_)
        {
            return;
        }

        const int boundedPercent = qBound(0, percent, 100);
        const int mappedPercent = progressBase_ + (boundedPercent * progressSpan_) / 100;
        progressCallback_(qBound(0, mappedPercent, 100));
    }

    void BackupEngine::reportProgressBytes(quint64 processedBytes, quint64 totalBytes) const
    {
        if (totalBytes == 0)
        {
            reportProgressPercent(100);
            return;
        }

        const long double ratio = static_cast<long double>(processedBytes) / static_cast<long double>(totalBytes);
        reportProgressPercent(static_cast<int>(qMin<long double>(ratio * 100.0L, 100.0L)));
    }

    void BackupEngine::writeLog(const QString &message) const
    {
        if (logCallback_)
        {
            logCallback_(message);
        }
    }

} // namespace backup
