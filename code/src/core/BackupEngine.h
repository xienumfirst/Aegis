#pragma once

#include "core/BackupManifest.h"
#include "core/BackupTypes.h"

#include <functional>

namespace backup {

class BackupEngine
{
public:
    using LogCallback = std::function<void(const QString &)>;
    using ProgressCallback = std::function<void(int)>;

    void setLogCallback(LogCallback callback);
    void setProgressCallback(ProgressCallback callback);

    OperationResult backupDirectory(const BackupConfig &config);
    OperationResult restoreDirectory(const RestoreConfig &config);

private:
    OperationResult backupPackage(const BackupConfig &config);
    QString createBackupDir(const QString &targetRootDir, QString *errorMessage) const;
    QString createPackagePath(const QString &targetRootDir,
                              const QString &baseName,
                              QString *errorMessage) const;
    QString hashFile(const QString &filePath, QString *errorMessage) const;
    bool copyFileWithMetadata(const QString &sourcePath,
                              const QString &targetPath,
                              const QDateTime &lastModified,
                              bool overwriteExisting,
                              QString *errorMessage) const;
    QString readLinkTarget(const QString &linkPath, QString *errorMessage) const;
    bool createLink(const LinkEntry &entry,
                    const QString &restoreRootDir,
                    bool overwriteExisting,
                    QString *errorMessage) const;
    bool createHardLink(const HardLinkEntry &entry,
                        const QString &restoreRootDir,
                        bool overwriteExisting,
                        QString *errorMessage) const;
    QString filesDirForBackup(const QString &backupDir) const;
    void reportProgress(int processed, int total) const;
    void writeLog(const QString &message) const;

    LogCallback logCallback_;
    ProgressCallback progressCallback_;
};

} // namespace backup
