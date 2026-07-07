#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

namespace backup {

struct FilterConfig
{
    QStringList extensions;
    QString nameKeyword;
    qint64 minSizeBytes = -1;
    qint64 maxSizeBytes = -1;

    bool isEnabled() const
    {
        return !extensions.isEmpty()
               || !nameKeyword.trimmed().isEmpty()
               || minSizeBytes >= 0
               || maxSizeBytes >= 0;
    }
};

struct BackupConfig
{
    enum class OutputMode
    {
        Directory,
        Package
    };

    QString sourcePath;
    QString targetRootDir;
    OutputMode outputMode = OutputMode::Directory;
    FilterConfig filter;
};

struct RestoreConfig
{
    QString backupDir;
    QString restoreDir;
    bool overwriteExisting = false;
};

struct FileEntry
{
    QString relativePath;
    qint64 size = 0;
    QDateTime lastModified;
    QString sha256;
};

struct DirectoryEntry
{
    QString relativePath;
    QDateTime lastModified;
};

struct LinkEntry
{
    QString relativePath;
    QString targetPath;
    QString internalTargetRelativePath;
    bool targetIsDirectory = false;
    QDateTime lastModified;
};

struct HardLinkEntry
{
    QString relativePath;
    QString sourceRelativePath;
    QDateTime lastModified;
};

struct OperationResult
{
    bool success = false;
    QString message;
    QString outputPath;
    int processedFiles = 0;
    int processedDirectories = 0;
    int processedLinks = 0;
    int processedHardLinks = 0;
    int skippedFiles = 0;
    qint64 processedBytes = 0;
};

} // namespace backup
