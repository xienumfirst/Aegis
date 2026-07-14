#pragma once

#include "core/AutomationTypes.h"
#include "service/AutomationConfigStore.h"

#include <QHash>
#include <QByteArray>
#include <QObject>
#include <QQueue>
#include <QSet>

#include <optional>

class QDateTime;
class QTimer;

namespace backup {

class BackupManager;
class EmailNotificationService;

class AutomaticBackupService : public QObject
{
    Q_OBJECT

public:
    explicit AutomaticBackupService(BackupManager *backupManager,
                                    QString configFilePath = {},
                                    QObject *parent = nullptr);
    ~AutomaticBackupService() override;

    void start();
    void stop();
    bool isStarted() const;

    QList<ScheduledBackupTask> scheduledTasks() const;
    QList<RealtimeBackupTask> realtimeTasks() const;
    QString taskStatus(const QString &taskId) const;
    AutomaticTaskState taskState(const QString &taskId) const;
    EmailServerSettings emailServerSettings() const;
    bool hasStoredEmailPassword() const;

    QString saveScheduledTask(ScheduledBackupTask task, QString *errorMessage = nullptr);
    QString saveRealtimeTask(RealtimeBackupTask task, QString *errorMessage = nullptr);
    bool removeScheduledTask(const QString &taskId, QString *errorMessage = nullptr);
    bool removeRealtimeTask(const QString &taskId, QString *errorMessage = nullptr);
    bool runScheduledNow(const QString &taskId, QString *errorMessage = nullptr);
    bool runRealtimeNow(const QString &taskId, QString *errorMessage = nullptr);
    bool saveEmailServerSettings(const EmailServerSettings &settings,
                                 const QByteArray &password,
                                 QString *errorMessage = nullptr);
    bool sendTestEmail(const QString &recipientAddress,
                       QString *errorMessage = nullptr);

    static QDateTime calculateNextRun(const ScheduledBackupTask &task,
                                      const QDateTime &after);

signals:
    void tasksChanged();
    void jobStatusChanged(const QString &taskId, const QString &status);
    void jobProgressChanged(const QString &taskId, int percent);
    void logMessage(const QString &message);
    void emailSettingsChanged();
    void testEmailFinished(bool success, const QString &message);
    void scheduledEmailNotificationRequested(const QString &taskId,
                                             const QString &recipientAddress,
                                             bool backupSucceeded);

private:
    enum class JobKind
    {
        Scheduled,
        Realtime
    };

    struct PendingJob
    {
        JobKind kind = JobKind::Scheduled;
        QString taskId;
        QString taskName;
        QString deduplicationKey;
        QString requestId;
        BackupConfig config;
        int maxVersions = 10;
        EmailNotificationOptions emailNotification;
    };

    struct RealtimeWatchState;

    bool persist(QString *errorMessage = nullptr);
    bool validateTaskDefinition(const QString &taskId,
                                const QString &name,
                                const BackupConfig &config,
                                int maxVersions,
                                QString *errorMessage) const;
    bool validateScheduledDefinition(const ScheduledBackupTask &task,
                                     QString *errorMessage) const;
    bool validateRealtimeDefinition(const RealtimeBackupTask &task,
                                    QString *errorMessage) const;
    bool checkRuntimeReadiness(const BackupConfig &config,
                               bool requireDirectory,
                               bool requireWritableTarget,
                               QString *errorMessage) const;
    void normalizeLoadedTasks();

    void evaluateSchedules();
    void refreshRealtimeWatchers();
    void removeRealtimeWatcher(const QString &taskId);
    void handleRealtimeChange(const QString &taskId);
    void handleRealtimeDebounce(const QString &taskId);
    void restorePendingRetries();
    void scheduleRealtimeRetry(const QString &taskId, const QString &reason);
    void handleRealtimeRetry(const QString &taskId);
    void clearRealtimeRetry(const QString &taskId);
    static int retryDelaySeconds(int attempt);

    bool enqueueScheduledTask(const ScheduledBackupTask &task);
    bool enqueueRealtimeTask(const RealtimeBackupTask &task);
    bool enqueueJob(PendingJob job);
    void removePendingJobs(const QString &deduplicationKey);
    void processQueue();
    void handleManagerFinished(const QString &requestId,
                               bool success,
                               const QString &message,
                               const QString &outputPath,
                               const QString &postProcessingWarning);
    void handleManagerRunningChanged(bool running);
    void updateTaskAfterRun(const PendingJob &job, bool success, const QString &status);
    void sendScheduledEmailNotification(const PendingJob &job,
                                        bool success,
                                        const QString &message,
                                        const QString &outputPath,
                                        const QString &postProcessingWarning);
    void setTaskStatus(JobKind kind,
                       const QString &taskId,
                       AutomaticTaskState state,
                       const QString &status);

    ScheduledBackupTask *findScheduledTask(const QString &taskId);
    RealtimeBackupTask *findRealtimeTask(const QString &taskId);
    const ScheduledBackupTask *findScheduledTask(const QString &taskId) const;
    const RealtimeBackupTask *findRealtimeTask(const QString &taskId) const;

    BackupManager *backupManager_ = nullptr;
    AutomationConfigStore configStore_;
    QList<ScheduledBackupTask> scheduledTasks_;
    QList<RealtimeBackupTask> realtimeTasks_;
    QTimer *scheduleTimer_ = nullptr;
    QTimer *watcherHealthTimer_ = nullptr;
    EmailNotificationService *emailNotificationService_ = nullptr;
    EmailServerSettings emailServerSettings_;
    QHash<QString, RealtimeWatchState *> realtimeWatchers_;
    QHash<QString, QTimer *> retryTimers_;
    QQueue<PendingJob> pendingJobs_;
    QSet<QString> pendingKeys_;
    QSet<QString> retriggerKeys_;
    QHash<QString, QString> runtimeStatuses_;
    QHash<QString, AutomaticTaskState> taskStates_;
    std::optional<PendingJob> activeJob_;
    bool managerRunning_ = false;
    bool started_ = false;
};

} // namespace backup
