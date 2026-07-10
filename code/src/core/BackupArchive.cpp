/**
 * @file BackupArchive.cpp
 * @brief 备份档案文件的实现
 *
 * 实现了BackupArchive类，提供了：
 * - 从目录创建未压缩的备份档案（.qbak格式）
 * - 将备份档案解压回目录
 *
 * 档案格式包含：
 * - 魔数（magic number）标识文件类型
 * - 格式版本信息
 * - 条目元数据（路径、大小、类型）
 * - 实际文件数据
 */

#include "core/BackupArchive.h"

#include "core/FileScanner.h"

#include <QDataStream>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QIODevice>
#include <QList>
#include <QSaveFile>

#include <algorithm>
#include <iterator>

namespace backup
{
    namespace
    {

        /// 档案文件格式版本号
        constexpr quint32 kFormatVersion = 1;
        /// 档案条目的最大数量限制
        constexpr quint32 kMaxEntryCount = 1000000;
        /// 读取/写入文件时的缓冲块大小（1MB）
        constexpr qsizetype kChunkSize = 1024 * 1024;
        /// 档案文件的魔数（magic number），用于标识文件格式
        constexpr char kMagic[] = {'Q', 'B', 'A', 'K', '0', '0', '0', '1'};

        enum class ArchiveEntryType : quint8
        {
            Directory = 1,
            File = 2
        };

        struct ArchiveEntry
        {
            ArchiveEntryType type = ArchiveEntryType::File;
            QString absolutePath;
            QString relativePath;
            quint64 size = 0;
        };

        using ProgressCallback = BackupArchive::ProgressCallback;

        void configureStream(QDataStream &stream)
        {
            stream.setVersion(QDataStream::Qt_6_5);
            stream.setByteOrder(QDataStream::LittleEndian);
        }

        bool readMagic(QIODevice *device)
        {
            char magic[sizeof(kMagic)] = {};
            return device->read(magic, sizeof(kMagic)) == sizeof(kMagic) && std::equal(std::begin(kMagic), std::end(kMagic), std::begin(magic));
        }

        QString normalizedArchivePath(const QDir &rootDir, const QString &absolutePath)
        {
            return FileScanner::normalizeRelativePath(rootDir.relativeFilePath(absolutePath));
        }

        bool collectEntries(const QString &sourceDir, QList<ArchiveEntry> *entries, QString *errorMessage)
        {
            if (entries == nullptr)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("归档条目列表为空。");
                }
                return false;
            }

            const QFileInfo sourceInfo(sourceDir);
            if (!sourceInfo.isDir())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("打包源不是有效目录：%1").arg(sourceDir);
                }
                return false;
            }

            const QDir rootDir(sourceInfo.absoluteFilePath());
            QDirIterator iterator(sourceInfo.absoluteFilePath(),
                                  QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                                  QDirIterator::Subdirectories);
            while (iterator.hasNext())
            {
                const QString path = iterator.next();
                const QFileInfo itemInfo(path);
                const QString relativePath = normalizedArchivePath(rootDir, itemInfo.absoluteFilePath());
                if (!FileScanner::isSafeRelativePath(relativePath))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("打包源包含不安全路径：%1").arg(relativePath);
                    }
                    return false;
                }

                ArchiveEntry entry;
                entry.absolutePath = itemInfo.absoluteFilePath();
                entry.relativePath = relativePath;
                if (itemInfo.isDir())
                {
                    entry.type = ArchiveEntryType::Directory;
                }
                else if (itemInfo.isFile())
                {
                    entry.type = ArchiveEntryType::File;
                    entry.size = static_cast<quint64>(itemInfo.size());
                }
                else
                {
                    continue;
                }
                entries->append(entry);
            }

            std::sort(entries->begin(), entries->end(), [](const ArchiveEntry &left, const ArchiveEntry &right)
                      {
        if (left.relativePath == right.relativePath) {
            return static_cast<quint8>(left.type) < static_cast<quint8>(right.type);
        }
        return left.relativePath < right.relativePath; });
            return true;
        }

        quint64 totalFileBytes(const QList<ArchiveEntry> &entries)
        {
            quint64 totalBytes = 0;
            for (const ArchiveEntry &entry : entries)
            {
                if (entry.type == ArchiveEntryType::File)
                {
                    totalBytes += entry.size;
                }
            }
            return totalBytes;
        }

        bool copyFileIntoArchive(const ArchiveEntry &entry,
                                 QIODevice *archive,
                                 quint64 *processedBytes,
                                 quint64 totalBytes,
                                 const ProgressCallback &progressCallback,
                                 QString *errorMessage)
        {
            QFile sourceFile(entry.absolutePath);
            if (!sourceFile.open(QIODevice::ReadOnly))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法读取待打包文件：%1，原因：%2")
                                        .arg(entry.relativePath, sourceFile.errorString());
                }
                return false;
            }

            quint64 remainingBytes = entry.size;
            while (remainingBytes > 0)
            {
                const qint64 requestedSize = static_cast<qint64>(
                    qMin<quint64>(remainingBytes, static_cast<quint64>(kChunkSize)));
                const QByteArray chunk = sourceFile.read(requestedSize);
                if (chunk.isEmpty())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = sourceFile.error() != QFileDevice::NoError
                                            ? QStringLiteral("读取待打包文件失败：%1，原因：%2")
                                                  .arg(entry.relativePath, sourceFile.errorString())
                                            : QStringLiteral("待打包文件数据不完整，文件可能在打包过程中被修改：%1")
                                                  .arg(entry.relativePath);
                    }
                    return false;
                }
                if (archive->write(chunk) != chunk.size())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("写入备份包失败：%1").arg(entry.relativePath);
                    }
                    return false;
                }
                remainingBytes -= static_cast<quint64>(chunk.size());
                if (processedBytes != nullptr)
                {
                    *processedBytes += static_cast<quint64>(chunk.size());
                    if (progressCallback)
                    {
                        progressCallback(*processedBytes, totalBytes);
                    }
                }
            }
            return true;
        }

        bool extractFile(QIODevice *archive,
                         const QString &targetPath,
                         quint64 size,
                         quint64 *processedBytes,
                         quint64 totalBytes,
                         const ProgressCallback &progressCallback,
                         QString *errorMessage)
        {
            const QFileInfo targetInfo(targetPath);
            if (!QDir().mkpath(targetInfo.absolutePath()))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法创建解包文件父目录：%1").arg(targetInfo.absolutePath());
                }
                return false;
            }

            if (QFileInfo::exists(targetPath))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("解包目标文件已存在：%1").arg(targetPath);
                }
                return false;
            }

            QFile targetFile(targetPath);
            if (!targetFile.open(QIODevice::WriteOnly))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法创建解包文件：%1，原因：%2")
                                        .arg(targetPath, targetFile.errorString());
                }
                return false;
            }

            quint64 remainingBytes = size;
            while (remainingBytes > 0)
            {
                const qint64 requestedSize = static_cast<qint64>(
                    qMin<quint64>(remainingBytes, static_cast<quint64>(kChunkSize)));
                const QByteArray chunk = archive->read(requestedSize);
                if (chunk.isEmpty())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("备份包文件数据不完整：%1").arg(targetPath);
                    }
                    return false;
                }
                if (targetFile.write(chunk) != chunk.size())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("写入解包文件失败：%1，原因：%2")
                                            .arg(targetPath, targetFile.errorString());
                    }
                    return false;
                }
                remainingBytes -= static_cast<quint64>(chunk.size());
                if (processedBytes != nullptr)
                {
                    *processedBytes += static_cast<quint64>(chunk.size());
                    if (progressCallback)
                    {
                        progressCallback(*processedBytes, totalBytes);
                    }
                }
            }
            return true;
        }

    } // namespace

    bool BackupArchive::isArchivePath(const QString &path)
    {
        return QFileInfo(path).suffix().compare(QString::fromLatin1(kExtension), Qt::CaseInsensitive) == 0;
    }

    bool BackupArchive::createFromDirectory(const QString &sourceDir,
                                            const QString &archivePath,
                                            QString *errorMessage,
                                            ProgressCallback progressCallback)
    {
        QList<ArchiveEntry> entries;
        if (!collectEntries(sourceDir, &entries, errorMessage))
        {
            return false;
        }
        const quint64 totalBytes = totalFileBytes(entries);
        quint64 processedBytes = 0;
        if (progressCallback)
        {
            progressCallback(0, totalBytes);
        }
        if (entries.size() > static_cast<qsizetype>(kMaxEntryCount))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份包条目数量超过限制：%1").arg(entries.size());
            }
            return false;
        }

        const QFileInfo archiveInfo(archivePath);
        if (!QDir().mkpath(archiveInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建备份包输出目录：%1").arg(archiveInfo.absolutePath());
            }
            return false;
        }

        QSaveFile archive(archivePath);
        if (!archive.open(QIODevice::WriteOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建备份包：%1，原因：%2")
                                    .arg(archivePath, archive.errorString());
            }
            return false;
        }

        if (archive.write(kMagic, sizeof(kMagic)) != sizeof(kMagic))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("写入备份包头失败：%1").arg(archivePath);
            }
            return false;
        }

        QDataStream stream(&archive);
        configureStream(stream);
        stream << kFormatVersion << static_cast<quint32>(entries.size());
        if (stream.status() != QDataStream::Ok)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("写入备份包索引失败：%1").arg(archivePath);
            }
            return false;
        }

        for (const ArchiveEntry &entry : entries)
        {
            stream << static_cast<quint8>(entry.type) << entry.relativePath;
            if (entry.type == ArchiveEntryType::File)
            {
                stream << entry.size;
            }
            if (stream.status() != QDataStream::Ok)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("写入备份包条目失败：%1").arg(entry.relativePath);
                }
                return false;
            }

            if (entry.type == ArchiveEntryType::File)
            {
                if (!copyFileIntoArchive(entry,
                                         &archive,
                                         &processedBytes,
                                         totalBytes,
                                         progressCallback,
                                         errorMessage))
                {
                    return false;
                }
            }
        }

        if (!archive.commit())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("保存备份包失败：%1，原因：%2")
                                    .arg(archivePath, archive.errorString());
            }
            return false;
        }
        if (progressCallback)
        {
            progressCallback(totalBytes, totalBytes);
        }
        return true;
    }

    bool BackupArchive::extractToDirectory(const QString &archivePath,
                                           const QString &targetDir,
                                           QString *errorMessage,
                                           ProgressCallback progressCallback)
    {
        QFile archive(archivePath);
        if (!archive.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取备份包：%1，原因：%2")
                                    .arg(archivePath, archive.errorString());
            }
            return false;
        }

        if (!readMagic(&archive))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份包格式错误或不是 qbak 文件：%1").arg(archivePath);
            }
            return false;
        }

        QDataStream stream(&archive);
        configureStream(stream);

        quint32 version = 0;
        quint32 entryCount = 0;
        stream >> version >> entryCount;
        if (stream.status() != QDataStream::Ok || version != kFormatVersion || entryCount > kMaxEntryCount)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("不支持的 qbak 备份包版本或条目数量异常。");
            }
            return false;
        }

        if (!QDir().mkpath(targetDir))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建解包目录：%1").arg(targetDir);
            }
            return false;
        }

        const QDir targetRoot(targetDir);
        quint64 totalFileBytes = 0;
        quint64 processedBytes = 0;
        const qint64 entriesStartOffset = archive.pos();
        if (!archive.isSequential())
        {
            for (quint32 index = 0; index < entryCount; ++index)
            {
                quint8 rawType = 0;
                QString relativePath;
                stream >> rawType >> relativePath;
                if (stream.status() != QDataStream::Ok)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("读取备份包条目失败。");
                    }
                    return false;
                }
                if (static_cast<ArchiveEntryType>(rawType) == ArchiveEntryType::File)
                {
                    quint64 fileSize = 0;
                    stream >> fileSize;
                    if (stream.status() != QDataStream::Ok)
                    {
                        if (errorMessage != nullptr)
                        {
                            *errorMessage = QStringLiteral("读取备份包文件大小失败：%1").arg(relativePath);
                        }
                        return false;
                    }
                    totalFileBytes += fileSize;
                    if (!archive.seek(archive.pos() + static_cast<qint64>(fileSize)))
                    {
                        if (errorMessage != nullptr)
                        {
                            *errorMessage = QStringLiteral("备份包文件数据不完整：%1").arg(relativePath);
                        }
                        return false;
                    }
                }
            }
            if (!archive.seek(entriesStartOffset))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法重新定位备份包读取位置。");
                }
                return false;
            }
            stream.setStatus(QDataStream::Ok);
        }
        if (progressCallback)
        {
            progressCallback(0, totalFileBytes);
        }

        for (quint32 index = 0; index < entryCount; ++index)
        {
            quint8 rawType = 0;
            QString relativePath;
            stream >> rawType >> relativePath;
            if (stream.status() != QDataStream::Ok)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("读取备份包条目失败。");
                }
                return false;
            }

            relativePath = FileScanner::normalizeRelativePath(relativePath);
            if (!FileScanner::isSafeRelativePath(relativePath))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("备份包包含不安全路径：%1").arg(relativePath);
                }
                return false;
            }

            const QString targetPath = targetRoot.filePath(relativePath);
            const ArchiveEntryType type = static_cast<ArchiveEntryType>(rawType);
            if (type == ArchiveEntryType::Directory)
            {
                if (!QDir().mkpath(targetPath))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("无法创建解包目录：%1").arg(targetPath);
                    }
                    return false;
                }
            }
            else if (type == ArchiveEntryType::File)
            {
                quint64 fileSize = 0;
                stream >> fileSize;
                if (stream.status() != QDataStream::Ok)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("读取备份包文件大小失败：%1").arg(relativePath);
                    }
                    return false;
                }
                if (!extractFile(&archive,
                                 targetPath,
                                 fileSize,
                                 &processedBytes,
                                 totalFileBytes,
                                 progressCallback,
                                 errorMessage))
                {
                    return false;
                }
            }
            else
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("备份包包含未知条目类型：%1").arg(relativePath);
                }
                return false;
            }
        }
        if (progressCallback)
        {
            progressCallback(totalFileBytes, totalFileBytes);
        }
        return true;
    }

} // namespace backup
