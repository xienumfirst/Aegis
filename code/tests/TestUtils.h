#pragma once

#include "core/BackupManifest.h"
#include "core/BackupTypes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStringList>
#include <QtTest>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <filesystem>
#endif

namespace testutil {

#ifndef Q_OS_WIN
inline std::filesystem::path toFilesystemPath(const QString &path)
{
    return std::filesystem::path(path.toStdString());
}

inline QString fromFilesystemPath(const std::filesystem::path &path)
{
    return QString::fromStdString(path.string());
}
#endif

#ifdef Q_OS_WIN
inline QString windowsErrorMessage(DWORD errorCode)
{
    wchar_t *messageBuffer = nullptr;
    const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER
                                          | FORMAT_MESSAGE_FROM_SYSTEM
                                          | FORMAT_MESSAGE_IGNORE_INSERTS,
                                      nullptr,
                                      errorCode,
                                      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                      reinterpret_cast<LPWSTR>(&messageBuffer),
                                      0,
                                      nullptr);
    QString message = size > 0
                          ? QString::fromWCharArray(messageBuffer).trimmed()
                          : QStringLiteral("Windows error %1").arg(errorCode);
    if (messageBuffer != nullptr) {
        LocalFree(messageBuffer);
    }
    return message;
}
#endif

inline backup::BackupConfig makeBackupConfig(const QString &sourcePath,
                                             const QString &targetRootDir)
{
    backup::BackupConfig config;
    config.sourcePath = sourcePath;
    config.targetRootDir = targetRootDir;
    return config;
}

inline backup::RestoreConfig makeRestoreConfig(const QString &backupDir,
                                               const QString &restoreDir,
                                               bool overwriteExisting = true)
{
    backup::RestoreConfig config;
    config.backupDir = backupDir;
    config.restoreDir = restoreDir;
    config.overwriteExisting = overwriteExisting;
    return config;
}

inline void makeDir(const QString &dirPath)
{
    QVERIFY2(QDir().mkpath(dirPath), qPrintable(dirPath));
}

inline void writeFile(const QString &filePath, const QByteArray &content)
{
    makeDir(QFileInfo(filePath).absolutePath());
    QFile file(filePath);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(content), static_cast<qint64>(content.size()));
}

inline QByteArray readFile(const QString &filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

inline QStringList sorted(QStringList values)
{
    values.sort();
    return values;
}

inline QStringList filePaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::FileEntry &entry : manifest.files()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

inline QStringList directoryPaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::DirectoryEntry &entry : manifest.directories()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

inline QStringList linkPaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::LinkEntry &entry : manifest.links()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

inline QStringList hardLinkPaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::HardLinkEntry &entry : manifest.hardLinks()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

inline backup::BackupManifest loadManifest(const QString &backupDir)
{
    backup::BackupManifest manifest;
    QString error;
    const QString manifestPath = QDir(backupDir).filePath(backup::BackupManifest::kFileName);
    const bool loaded = backup::BackupManifest::loadFrom(manifestPath, &manifest, &error);
    if (!loaded) {
        QTest::qFail(qPrintable(error), __FILE__, __LINE__);
        return {};
    }
    return manifest;
}

inline QString backupFilePath(const QString &backupDir, const QString &relativePath)
{
    return QDir(QDir(backupDir).filePath("files")).filePath(relativePath);
}

inline bool createTestSymlink(const QString &targetPath,
                              const QString &linkPath,
                              bool directory,
                              QString *errorMessage)
{
    makeDir(QFileInfo(linkPath).absolutePath());
#ifdef Q_OS_WIN
    DWORD flags = directory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
#ifdef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
    flags |= SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
#else
    flags |= 0x2;
#endif
    const BOOLEAN created = CreateSymbolicLinkW(reinterpret_cast<LPCWSTR>(linkPath.utf16()),
                                                reinterpret_cast<LPCWSTR>(targetPath.utf16()),
                                                flags);
    if (created == 0) {
        if (errorMessage != nullptr) {
            *errorMessage = windowsErrorMessage(GetLastError());
        }
        return false;
    }
    return true;
#else
    std::error_code errorCode;
    if (directory) {
        std::filesystem::create_directory_symlink(toFilesystemPath(targetPath),
                                                  toFilesystemPath(linkPath),
                                                  errorCode);
    } else {
        std::filesystem::create_symlink(toFilesystemPath(targetPath),
                                        toFilesystemPath(linkPath),
                                        errorCode);
    }

    if (errorCode) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromStdString(errorCode.message());
        }
        return false;
    }
    return true;
#endif
}

inline bool createTestHardLink(const QString &existingPath,
                               const QString &hardLinkPath,
                               QString *errorMessage)
{
    makeDir(QFileInfo(hardLinkPath).absolutePath());
#ifdef Q_OS_WIN
    const BOOL created = CreateHardLinkW(reinterpret_cast<LPCWSTR>(hardLinkPath.utf16()),
                                        reinterpret_cast<LPCWSTR>(existingPath.utf16()),
                                        nullptr);
    if (created == 0) {
        if (errorMessage != nullptr) {
            *errorMessage = windowsErrorMessage(GetLastError());
        }
        return false;
    }
    return true;
#else
    std::error_code errorCode;
    std::filesystem::create_hard_link(toFilesystemPath(existingPath),
                                      toFilesystemPath(hardLinkPath),
                                      errorCode);
    if (errorCode) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromStdString(errorCode.message());
        }
        return false;
    }
    return true;
#endif
}

inline bool createTestJunction(const QString &targetPath,
                               const QString &junctionPath,
                               QString *errorMessage)
{
#ifdef Q_OS_WIN
    makeDir(QFileInfo(junctionPath).absolutePath());
    const int exitCode = QProcess::execute(QStringLiteral("cmd.exe"),
                                           {QStringLiteral("/d"),
                                            QStringLiteral("/c"),
                                            QStringLiteral("mklink"),
                                            QStringLiteral("/J"),
                                            QDir::toNativeSeparators(junctionPath),
                                            QDir::toNativeSeparators(targetPath)});
    if (exitCode != 0) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("mklink /J 退出码：%1").arg(exitCode);
        }
        return false;
    }
    return true;
#else
    return createTestSymlink(targetPath, junctionPath, true, errorMessage);
#endif
}

inline bool sameFileIdentity(const QString &firstPath, const QString &secondPath)
{
#ifdef Q_OS_WIN
    const auto readInformation = [](const QString &path, BY_HANDLE_FILE_INFORMATION *information) {
        const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),
                                          FILE_READ_ATTRIBUTES,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          nullptr,
                                          OPEN_EXISTING,
                                          FILE_ATTRIBUTE_NORMAL,
                                          nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return false;
        }
        const bool ok = GetFileInformationByHandle(handle, information) != 0;
        CloseHandle(handle);
        return ok;
    };

    BY_HANDLE_FILE_INFORMATION firstInformation = {};
    BY_HANDLE_FILE_INFORMATION secondInformation = {};
    if (!readInformation(firstPath, &firstInformation)
            || !readInformation(secondPath, &secondInformation)) {
        return false;
    }

    return firstInformation.dwVolumeSerialNumber == secondInformation.dwVolumeSerialNumber
           && firstInformation.nFileIndexHigh == secondInformation.nFileIndexHigh
           && firstInformation.nFileIndexLow == secondInformation.nFileIndexLow;
#else
    std::error_code errorCode;
    const bool equivalent = std::filesystem::equivalent(toFilesystemPath(firstPath),
                                                        toFilesystemPath(secondPath),
                                                        errorCode);
    return !errorCode && equivalent;
#endif
}

inline QString readSymlinkTarget(const QString &linkPath)
{
#ifdef Q_OS_WIN
    return QDir::fromNativeSeparators(QFileInfo(linkPath).symLinkTarget());
#else
    std::error_code errorCode;
    const std::filesystem::path target = std::filesystem::read_symlink(
        toFilesystemPath(linkPath),
        errorCode);
    if (errorCode) {
        return {};
    }
    return QDir::fromNativeSeparators(fromFilesystemPath(target));
#endif
}

} // namespace testutil
