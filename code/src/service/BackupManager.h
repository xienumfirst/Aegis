#pragma once

#include "core/BackupTypes.h"

#include <QObject>

class QThread;

namespace backup {

struct BackupExecutionOptions
{
    QString retentionRoot;
    int maxRetainedVersions = 0;

    bool retentionEnabled() const
    {
        return !retentionRoot.isEmpty() && maxRetainedVersions > 0;
    }
};

class BackupManager : public QObject
{
    Q_OBJECT

public:
    explicit BackupManager(QObject *parent = nullptr);
    ~BackupManager() override;

    bool isRunning() const;
    bool startBackup(const BackupConfig &config,
                     const QString &requestId = {},
                     const BackupExecutionOptions &options = {});
    bool startRestore(const RestoreConfig &config, const QString &requestId = {});

signals:
    void progressChanged(const QString &requestId, int percent);
    void logMessage(const QString &requestId, const QString &message);
    void taskFinished(const QString &requestId,
                      bool success,
                      const QString &message,
                      const QString &outputPath,
                      const QString &postProcessingWarning);
    void runningChanged(bool running);

private:
    enum class Operation
    {
        Backup,
        Restore
    };

    bool startTask(Operation operation,
                   const BackupConfig &backupConfig,
                   const RestoreConfig &restoreConfig,
                   const QString &requestId,
                   const BackupExecutionOptions &options);

    QThread *workerThread_ = nullptr;
};

} // namespace backup
