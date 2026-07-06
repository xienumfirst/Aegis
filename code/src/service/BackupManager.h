#pragma once

#include "core/BackupTypes.h"

#include <QObject>

class QThread;

namespace backup {

class BackupManager : public QObject
{
    Q_OBJECT

public:
    explicit BackupManager(QObject *parent = nullptr);
    ~BackupManager() override;

    bool isRunning() const;
    void startBackup(const BackupConfig &config);
    void startRestore(const RestoreConfig &config);

signals:
    void progressChanged(int percent);
    void logMessage(const QString &message);
    void taskFinished(bool success, const QString &message);
    void runningChanged(bool running);

private:
    enum class Operation
    {
        Backup,
        Restore
    };

    void startTask(Operation operation,
                   const BackupConfig &backupConfig,
                   const RestoreConfig &restoreConfig);

    QThread *workerThread_ = nullptr;
};

} // namespace backup
