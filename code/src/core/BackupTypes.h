#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>

namespace backup {

enum class CompressionAlgorithm
{
    Rle = 1,
    Huffman = 2,
    Deflate = 3,
    Lz4 = 4
};

enum class EncryptionAlgorithm
{
    XChaCha20Poly1305Ietf = 1
};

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
        Package,
        CompressedPackage,
        EncryptedCompressedPackage
    };

    QString sourcePath;
    QString targetRootDir;
    OutputMode outputMode = OutputMode::Directory;
    CompressionAlgorithm compressionAlgorithm = CompressionAlgorithm::Deflate;
    EncryptionAlgorithm encryptionAlgorithm = EncryptionAlgorithm::XChaCha20Poly1305Ietf;
    QByteArray encryptionPassword;
    FilterConfig filter;
};

struct RestoreConfig
{
    QString backupDir;
    QString restoreDir;
    bool overwriteExisting = false;
    QByteArray encryptionPassword;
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
