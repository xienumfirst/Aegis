#include "service/AutomaticBackupService.h"

#include "core/CompressionStrategy.h"
#include "service/BackupManager.h"
#include "service/BackupRetentionManager.h"
#include "service/DirectoryChangeMonitor.h"
#include "service/EmailNotificationService.h"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>
#include <QTimer>
#include <QTimeZone>
#include <QUuid>

#include <algorithm>
#include <limits>
#include <utility>

namespace backup {
namespace {

constexpr int kScheduleCheckIntervalMs = 15 * 1000;
constexpr int kWatcherHealthIntervalMs = 30 * 1000;

QString newTaskId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString normalizedPath(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.exists() ? info.canonicalFilePath() : QString();
    return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
}

bool pathIsInside(const QString &candidate, const QString &parent)
{
    const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    const QString cleanCandidate = normalizedPath(candidate);
    const QString cleanParent = normalizedPath(parent);
    if (cleanCandidate.compare(cleanParent, sensitivity) == 0) {
        return true;
    }
    return cleanCandidate.startsWith(cleanParent + QDir::separator(), sensitivity);
}

bool pathsReferToSameLocation(const QString &first, const QString &second)
{
    const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    return normalizedPath(first).compare(normalizedPath(second), sensitivity) == 0;
}

QDateTime dateTimeForDate(const QDateTime &reference, const QDate &date, const QTime &time)
{
    return QDateTime(date, time, reference.timeZone());
}

bool automaticOutputModeSupported(BackupConfig::OutputMode mode)
{
    return mode == BackupConfig::OutputMode::Directory
           || mode == BackupConfig::OutputMode::Package
           || mode == BackupConfig::OutputMode::CompressedPackage;
}

QString scheduledRuntimeWaitStatus(const BackupConfig &config,
                                   const QString &readinessError)
{
    const int checkIntervalSeconds = kScheduleCheckIntervalMs / 1000;
    if (!QFileInfo::exists(config.sourcePath)) {
        return QStringLiteral("等待备份源恢复（每 %1 秒自动检查）：%2")
            .arg(checkIntervalSeconds)
            .arg(config.sourcePath);
    }
    return QStringLiteral("等待运行条件恢复（每 %1 秒自动检查）：%2")
        .arg(checkIntervalSeconds)
        .arg(readinessError);
}

} // namespace

struct AutomaticBackupService::RealtimeWatchState
{
    DirectoryChangeMonitor *monitor = nullptr;
    QTimer *debounceTimer = nullptr;
    QDateTime lastQueued;
    bool dirty = false;
};

AutomaticBackupService::AutomaticBackupService(BackupManager *backupManager,
                                               QString configFilePath,
                                               QObject *parent)
    : QObject(parent),
      backupManager_(backupManager),
      configStore_(std::move(configFilePath)),
      scheduleTimer_(new QTimer(this)),
      watcherHealthTimer_(new QTimer(this)),
      emailNotificationService_(new EmailNotificationService(this))
{
    scheduleTimer_->setInterval(kScheduleCheckIntervalMs);
    watcherHealthTimer_->setInterval(kWatcherHealthIntervalMs);
    connect(scheduleTimer_, &QTimer::timeout, this, &AutomaticBackupService::evaluateSchedules);
    connect(watcherHealthTimer_, &QTimer::timeout,
            this, &AutomaticBackupService::refreshRealtimeWatchers);
    connect(emailNotificationService_, &EmailNotificationService::deliveryFinished,
            this,
            [this](const QString &requestId,
                   const QString &taskId,
                   bool success,
                   const QString &message) {
                if (requestId.startsWith(QStringLiteral("email:test:"))) {
                    emit logMessage(QStringLiteral("[邮件通知] 测试邮件：%1").arg(message));
                    emit testEmailFinished(success, message);
                    return;
                }
                const QString taskName = findScheduledTask(taskId) != nullptr
                                             ? findScheduledTask(taskId)->name
                                             : taskId;
                emit logMessage(QStringLiteral("[邮件通知] 定时任务“%1”：%2")
                                    .arg(taskName, message));
            });

    if (backupManager_ != nullptr) {
        managerRunning_ = backupManager_->isRunning();
        connect(backupManager_, &BackupManager::progressChanged,
                this, [this](const QString &requestId, int percent) {
                    if (activeJob_.has_value() && activeJob_->requestId == requestId) {
                        emit jobProgressChanged(activeJob_->taskId, percent);
                    }
                });
        connect(backupManager_, &BackupManager::taskFinished,
                this, &AutomaticBackupService::handleManagerFinished);
        connect(backupManager_, &BackupManager::runningChanged,
                this, &AutomaticBackupService::handleManagerRunningChanged);
    }
}

AutomaticBackupService::~AutomaticBackupService()
{
    stop();
}

void AutomaticBackupService::start()
{
    if (started_) {
        return;
    }
    started_ = true;

    QString errorMessage;
    if (!configStore_.load(&scheduledTasks_,
                           &realtimeTasks_,
                           &emailServerSettings_,
                           &errorMessage)) {
        emit logMessage(QStringLiteral("自动备份配置加载失败：%1").arg(errorMessage));
        scheduledTasks_.clear();
        realtimeTasks_.clear();
        emailServerSettings_ = {};
    } else {
        normalizeLoadedTasks();
    }
    emailNotificationService_->setServerSettings(emailServerSettings_);
    scheduleTimer_->start();
    watcherHealthTimer_->start();
    refreshRealtimeWatchers();
    restorePendingRetries();
    evaluateSchedules();
    emit tasksChanged();
}

void AutomaticBackupService::stop()
{
    if (!started_) {
        return;
    }
    started_ = false;
    scheduleTimer_->stop();
    watcherHealthTimer_->stop();
    const QStringList taskIds = realtimeWatchers_.keys();
    for (const QString &taskId : taskIds) {
        removeRealtimeWatcher(taskId);
    }
    pendingJobs_.clear();
    pendingKeys_.clear();
    retriggerKeys_.clear();
    for (QTimer *timer : std::as_const(retryTimers_)) {
        timer->stop();
    }
}

bool AutomaticBackupService::isStarted() const
{
    return started_;
}

QList<ScheduledBackupTask> AutomaticBackupService::scheduledTasks() const
{
    return scheduledTasks_;
}

QList<RealtimeBackupTask> AutomaticBackupService::realtimeTasks() const
{
    return realtimeTasks_;
}

QString AutomaticBackupService::taskStatus(const QString &taskId) const
{
    if (runtimeStatuses_.contains(taskId)) {
        return runtimeStatuses_.value(taskId);
    }
    if (const ScheduledBackupTask *task = findScheduledTask(taskId)) {
        return task->lastStatus;
    }
    if (const RealtimeBackupTask *task = findRealtimeTask(taskId)) {
        return task->lastStatus;
    }
    return {};
}

AutomaticTaskState AutomaticBackupService::taskState(const QString &taskId) const
{
    return taskStates_.value(taskId, AutomaticTaskState::Failed);
}

EmailServerSettings AutomaticBackupService::emailServerSettings() const
{
    return emailServerSettings_;
}

bool AutomaticBackupService::hasStoredEmailPassword() const
{
    return emailNotificationService_->hasStoredPassword();
}

QString AutomaticBackupService::saveScheduledTask(ScheduledBackupTask task, QString *errorMessage)
{
    if (task.id.isEmpty()) {
        task.id = newTaskId();
    }
    if (findRealtimeTask(task.id) != nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("任务 ID 已被实时任务使用。");
        }
        return {};
    }
    if (ScheduledBackupTask *existing = findScheduledTask(task.id)) {
        task.lastRun = existing->lastRun;
        task.lastStatus = existing->lastStatus;
    }
    if (!validateScheduledDefinition(task, errorMessage)) {
        return {};
    }
    if (!task.enabled) {
        task.nextRun = {};
    } else if (!task.nextRun.isValid()) {
        task.nextRun = calculateNextRun(task, QDateTime::currentDateTime());
    }

    const QList<ScheduledBackupTask> previousTasks = scheduledTasks_;
    if (ScheduledBackupTask *existing = findScheduledTask(task.id)) {
        *existing = task;
    } else {
        scheduledTasks_.append(task);
    }
    if (!persist(errorMessage)) {
        scheduledTasks_ = previousTasks;
        return {};
    }
    setTaskStatus(JobKind::Scheduled,
                  task.id,
                  task.enabled ? AutomaticTaskState::WaitingForSchedule
                               : AutomaticTaskState::Disabled,
                  task.enabled ? QStringLiteral("等待下次执行") : QStringLiteral("已停用"));
    if (started_) {
        evaluateSchedules();
    }
    emit tasksChanged();
    return task.id;
}

QString AutomaticBackupService::saveRealtimeTask(RealtimeBackupTask task, QString *errorMessage)
{
    if (task.id.isEmpty()) {
        task.id = newTaskId();
    }
    if (findScheduledTask(task.id) != nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("任务 ID 已被定时任务使用。");
        }
        return {};
    }
    if (RealtimeBackupTask *existing = findRealtimeTask(task.id)) {
        task.lastRun = existing->lastRun;
        task.lastStatus = existing->lastStatus;
        task.retryPending = task.enabled && existing->retryPending;
        task.retryAttempt = task.retryPending ? existing->retryAttempt : 0;
        task.nextRetry = task.retryPending ? existing->nextRetry : QDateTime();
    }
    if (!validateRealtimeDefinition(task, errorMessage)) {
        return {};
    }
    const QList<RealtimeBackupTask> previousTasks = realtimeTasks_;
    if (RealtimeBackupTask *existing = findRealtimeTask(task.id)) {
        *existing = task;
    } else {
        realtimeTasks_.append(task);
    }
    if (!persist(errorMessage)) {
        realtimeTasks_ = previousTasks;
        return {};
    }
    setTaskStatus(JobKind::Realtime,
                  task.id,
                  task.enabled ? AutomaticTaskState::WaitingForSource
                               : AutomaticTaskState::Disabled,
                  task.enabled ? QStringLiteral("正在准备监听") : QStringLiteral("已停用"));
    if (started_) {
        refreshRealtimeWatchers();
        if (task.retryPending) {
            restorePendingRetries();
        } else {
            clearRealtimeRetry(task.id);
        }
    }
    emit tasksChanged();
    return task.id;
}

bool AutomaticBackupService::removeScheduledTask(const QString &taskId, QString *errorMessage)
{
    for (qsizetype index = 0; index < scheduledTasks_.size(); ++index) {
        if (scheduledTasks_.at(index).id == taskId) {
            const QList<ScheduledBackupTask> previousTasks = scheduledTasks_;
            scheduledTasks_.removeAt(index);
            if (!persist(errorMessage)) {
                scheduledTasks_ = previousTasks;
                return false;
            }
            const QString key = QStringLiteral("S:") + taskId;
            pendingKeys_.remove(key);
            removePendingJobs(key);
            runtimeStatuses_.remove(taskId);
            taskStates_.remove(taskId);
            emit tasksChanged();
            return true;
        }
    }
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("未找到要删除的定时任务。");
    }
    return false;
}

bool AutomaticBackupService::removeRealtimeTask(const QString &taskId, QString *errorMessage)
{
    for (qsizetype index = 0; index < realtimeTasks_.size(); ++index) {
        if (realtimeTasks_.at(index).id == taskId) {
            const QList<RealtimeBackupTask> previousTasks = realtimeTasks_;
            realtimeTasks_.removeAt(index);
            if (!persist(errorMessage)) {
                realtimeTasks_ = previousTasks;
                return false;
            }
            removeRealtimeWatcher(taskId);
            const QString key = QStringLiteral("R:") + taskId;
            pendingKeys_.remove(key);
            retriggerKeys_.remove(key);
            removePendingJobs(key);
            if (QTimer *retryTimer = retryTimers_.take(taskId)) {
                retryTimer->stop();
                retryTimer->deleteLater();
            }
            runtimeStatuses_.remove(taskId);
            taskStates_.remove(taskId);
            emit tasksChanged();
            return true;
        }
    }
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("未找到要删除的实时任务。");
    }
    return false;
}

bool AutomaticBackupService::runScheduledNow(const QString &taskId, QString *errorMessage)
{
    const ScheduledBackupTask *task = findScheduledTask(taskId);
    if (task == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("未找到定时任务。");
        }
        return false;
    }
    if (!validateScheduledDefinition(*task, errorMessage)
        || !checkRuntimeReadiness(task->backupConfig, false, true, errorMessage)) {
        return false;
    }
    if (!enqueueScheduledTask(*task)) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("该任务已在运行或等待队列中。");
        }
        return false;
    }
    return true;
}

bool AutomaticBackupService::runRealtimeNow(const QString &taskId, QString *errorMessage)
{
    const RealtimeBackupTask *task = findRealtimeTask(taskId);
    if (task == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("未找到实时任务。");
        }
        return false;
    }
    if (!validateRealtimeDefinition(*task, errorMessage)
        || !checkRuntimeReadiness(task->backupConfig, true, true, errorMessage)) {
        return false;
    }
    if (!enqueueRealtimeTask(*task)) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("该任务已在运行或等待队列中。");
        }
        return false;
    }
    return true;
}

bool AutomaticBackupService::saveEmailServerSettings(const EmailServerSettings &settings,
                                                      const QByteArray &password,
                                                      QString *errorMessage)
{
    if (!EmailNotificationService::validateServerSettings(settings, errorMessage)) {
        return false;
    }
    const bool accountChanged = settings.host.trimmed().compare(
                                    emailServerSettings_.host.trimmed(),
                                    Qt::CaseInsensitive) != 0
                                || settings.username.trimmed()
                                       != emailServerSettings_.username.trimmed();
    if (password.isEmpty()
        && (!emailNotificationService_->hasStoredPassword() || accountChanged)) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("首次配置或更换 SMTP 账号时必须填写授权码。");
        }
        return false;
    }

    const EmailServerSettings previousSettings = emailServerSettings_;
    emailServerSettings_ = settings;
    emailNotificationService_->setServerSettings(settings);
    if (!persist(errorMessage)) {
        emailServerSettings_ = previousSettings;
        emailNotificationService_->setServerSettings(previousSettings);
        return false;
    }
    if (!password.isEmpty()
        && !emailNotificationService_->savePassword(password, errorMessage)) {
        emailServerSettings_ = previousSettings;
        emailNotificationService_->setServerSettings(previousSettings);
        QString rollbackError;
        if (!persist(&rollbackError) && errorMessage != nullptr) {
            *errorMessage += QStringLiteral("；同时回滚 SMTP 配置失败：%1").arg(rollbackError);
        }
        return false;
    }
    emit emailSettingsChanged();
    return true;
}

bool AutomaticBackupService::sendTestEmail(const QString &recipientAddress,
                                           QString *errorMessage)
{
    EmailDeliveryRequest request;
    request.requestId = QStringLiteral("email:test:%1").arg(newTaskId());
    request.recipientAddress = recipientAddress.trimmed();
    request.subject = QStringLiteral("Aegis 邮件通知测试");
    request.body = QStringLiteral(
        "这是一封来自 Aegis 数据备份系统的测试邮件。\n\n"
        "收到此邮件表示 SMTP 服务器、TLS 连接、账号授权和收件地址均可正常工作。\n"
        "发送时间：%1")
                       .arg(QDateTime::currentDateTime().toString(
                           QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    return emailNotificationService_->send(request, errorMessage);
}

QDateTime AutomaticBackupService::calculateNextRun(const ScheduledBackupTask &task,
                                                   const QDateTime &after)
{
    if (!after.isValid()) {
        return {};
    }
    if (task.scheduleType == ScheduleType::Interval) {
        return after.addSecs(std::max(1, task.intervalMinutes) * 60);
    }

    if (!task.executionTime.isValid()) {
        return {};
    }
    if (task.scheduleType == ScheduleType::Daily) {
        QDateTime candidate = dateTimeForDate(after, after.date(), task.executionTime);
        if (candidate <= after) {
            candidate = dateTimeForDate(after, after.date().addDays(1), task.executionTime);
        }
        return candidate;
    }

    if (task.scheduleType == ScheduleType::Weekly && !task.weekdays.isEmpty()) {
        for (int offset = 0; offset <= 7; ++offset) {
            const QDate date = after.date().addDays(offset);
            if (!task.weekdays.contains(date.dayOfWeek())) {
                continue;
            }
            const QDateTime candidate = dateTimeForDate(after, date, task.executionTime);
            if (candidate > after) {
                return candidate;
            }
        }
    }
    return {};
}

bool AutomaticBackupService::persist(QString *errorMessage)
{
    return configStore_.save(scheduledTasks_,
                             realtimeTasks_,
                             emailServerSettings_,
                             errorMessage);
}

bool AutomaticBackupService::validateTaskDefinition(const QString &taskId,
                                                    const QString &name,
                                                    const BackupConfig &config,
                                                    int maxVersions,
                                                    QString *errorMessage) const
{
    QString error;
    if (!BackupRetentionManager::isValidTaskId(taskId)) {
        error = QStringLiteral("自动任务 ID 无效。");
    } else if (name.trimmed().isEmpty()) {
        error = QStringLiteral("任务名称不能为空。");
    } else if (config.sourcePath.trimmed().isEmpty()) {
        error = QStringLiteral("备份源不能为空。");
    } else if (config.targetRootDir.trimmed().isEmpty()) {
        error = QStringLiteral("备份目标目录不能为空。");
    } else if (pathIsInside(config.targetRootDir, config.sourcePath)) {
        error = QStringLiteral("备份目标不能位于备份源内部，否则会形成循环备份。");
    } else if (!automaticOutputModeSupported(config.outputMode)) {
        error = QStringLiteral("自动备份暂不保存密码，因此不能使用加密输出模式。");
    } else if (config.outputMode == BackupConfig::OutputMode::CompressedPackage
               && !CompressionStrategyFactory::supportedAlgorithms().contains(
                   config.compressionAlgorithm)) {
        error = QStringLiteral("自动备份使用了不支持的压缩算法。");
    } else if (maxVersions < 1 || maxVersions > 1000) {
        error = QStringLiteral("保留版本数必须在 1 到 1000 之间。");
    } else if (config.filter.minSizeBytes >= 0
               && config.filter.maxSizeBytes >= 0
               && config.filter.minSizeBytes > config.filter.maxSizeBytes) {
        error = QStringLiteral("最小文件大小不能大于最大文件大小。");
    }
    if (!error.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = error;
        }
        return false;
    }
    return true;
}

bool AutomaticBackupService::validateScheduledDefinition(const ScheduledBackupTask &task,
                                                         QString *errorMessage) const
{
    if (!validateTaskDefinition(task.id,
                                task.name,
                                task.backupConfig,
                                task.maxVersions,
                                errorMessage)) {
        return false;
    }
    if (task.scheduleType != ScheduleType::Interval
        && task.scheduleType != ScheduleType::Daily
        && task.scheduleType != ScheduleType::Weekly) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("定时任务周期类型无效。");
        }
        return false;
    }
    if (task.scheduleType == ScheduleType::Interval && task.intervalMinutes < 1) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("定时间隔必须至少为 1 分钟。");
        }
        return false;
    }
    if ((task.scheduleType == ScheduleType::Daily || task.scheduleType == ScheduleType::Weekly)
        && !task.executionTime.isValid()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("执行时间无效。");
        }
        return false;
    }
    if (task.scheduleType == ScheduleType::Weekly) {
        if (task.weekdays.isEmpty()
            || std::any_of(task.weekdays.cbegin(), task.weekdays.cend(), [](int day) {
                   return day < 1 || day > 7;
               })) {
            if (errorMessage != nullptr) {
                *errorMessage = QStringLiteral("每周任务必须选择至少一个有效星期。");
            }
            return false;
        }
    }
    if (task.emailNotification.enabled) {
        if (!EmailNotificationService::validateEmailAddress(
                task.emailNotification.recipientAddress)) {
            if (errorMessage != nullptr) {
                *errorMessage = QStringLiteral("邮件通知的收件邮箱格式无效。");
            }
            return false;
        }
        if (!task.emailNotification.notifyOnSuccess
            && !task.emailNotification.notifyOnFailure) {
            if (errorMessage != nullptr) {
                *errorMessage = QStringLiteral("邮件通知至少需要选择成功或失败中的一种情况。");
            }
            return false;
        }
    }
    return true;
}

bool AutomaticBackupService::validateRealtimeDefinition(const RealtimeBackupTask &task,
                                                        QString *errorMessage) const
{
    if (!validateTaskDefinition(task.id,
                                task.name,
                                task.backupConfig,
                                task.maxVersions,
                                errorMessage)) {
        return false;
    }
    if (task.debounceSeconds < 1 || task.debounceSeconds > 3600) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("变化合并时间必须在 1 到 3600 秒之间。");
        }
        return false;
    }
    if (task.cooldownSeconds < 0 || task.cooldownSeconds > 86400) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("最短备份间隔必须在 0 到 86400 秒之间。");
        }
        return false;
    }
    return true;
}

bool AutomaticBackupService::checkRuntimeReadiness(const BackupConfig &config,
                                                   bool requireDirectory,
                                                   bool requireWritableTarget,
                                                   QString *errorMessage) const
{
    const QFileInfo sourceInfo(config.sourcePath);
    QString error;
    if (!sourceInfo.exists()) {
        error = QStringLiteral("备份源当前不可用：%1").arg(config.sourcePath);
    } else if (requireDirectory && !sourceInfo.isDir()) {
        error = QStringLiteral("实时备份源必须是目录。");
    } else if (pathIsInside(config.targetRootDir, config.sourcePath)) {
        error = QStringLiteral("备份目标不能位于备份源内部。");
    } else if (requireWritableTarget) {
        QFileInfo targetInfo(config.targetRootDir);
        if (targetInfo.exists() && !targetInfo.isDir()) {
            error = QStringLiteral("备份目标路径不是目录：%1").arg(config.targetRootDir);
        } else {
            QFileInfo existingAncestor = targetInfo;
            while (!existingAncestor.exists()
                   && existingAncestor.absoluteFilePath()
                          != existingAncestor.absolutePath()) {
                existingAncestor.setFile(existingAncestor.absolutePath());
            }
            if (!existingAncestor.exists() || !existingAncestor.isDir()) {
                error = QStringLiteral("备份目标所在磁盘当前不可用：%1")
                            .arg(config.targetRootDir);
            } else if (!existingAncestor.isWritable()) {
                error = QStringLiteral("备份目标所在目录当前不可写：%1")
                            .arg(existingAncestor.absoluteFilePath());
            }
        }
    }
    if (!error.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = error;
        }
        return false;
    }
    return true;
}

void AutomaticBackupService::normalizeLoadedTasks()
{
    QSet<QString> usedIds;
    bool persistentDataChanged = false;
    for (ScheduledBackupTask &task : scheduledTasks_) {
        if (!BackupRetentionManager::isValidTaskId(task.id) || usedIds.contains(task.id)) {
            task.id = newTaskId();
            persistentDataChanged = true;
        }
        usedIds.insert(task.id);
        QString errorMessage;
        if (!validateScheduledDefinition(task, &errorMessage)) {
            setTaskStatus(JobKind::Scheduled,
                          task.id,
                          AutomaticTaskState::Failed,
                          QStringLiteral("配置无效：%1").arg(errorMessage));
        } else if (!task.enabled) {
            setTaskStatus(JobKind::Scheduled,
                          task.id,
                          AutomaticTaskState::Disabled,
                          QStringLiteral("已停用"));
        } else {
            setTaskStatus(JobKind::Scheduled,
                          task.id,
                          AutomaticTaskState::WaitingForSchedule,
                          task.lastStatus.isEmpty() ? QStringLiteral("等待下次执行")
                                                    : task.lastStatus);
        }
        if (task.enabled && !task.nextRun.isValid()) {
            task.nextRun = calculateNextRun(task, QDateTime::currentDateTime());
            persistentDataChanged = true;
        }
    }
    for (RealtimeBackupTask &task : realtimeTasks_) {
        if (!BackupRetentionManager::isValidTaskId(task.id) || usedIds.contains(task.id)) {
            task.id = newTaskId();
            persistentDataChanged = true;
        }
        usedIds.insert(task.id);
        QString errorMessage;
        if (!validateRealtimeDefinition(task, &errorMessage)) {
            setTaskStatus(JobKind::Realtime,
                          task.id,
                          AutomaticTaskState::Failed,
                          QStringLiteral("配置无效：%1").arg(errorMessage));
        } else if (!task.enabled) {
            setTaskStatus(JobKind::Realtime,
                          task.id,
                          AutomaticTaskState::Disabled,
                          QStringLiteral("已停用"));
        } else if (task.retryPending) {
            setTaskStatus(JobKind::Realtime,
                          task.id,
                          AutomaticTaskState::RetryWaiting,
                          QStringLiteral("等待重试"));
        } else {
            setTaskStatus(JobKind::Realtime,
                          task.id,
                          AutomaticTaskState::WaitingForSource,
                          task.lastStatus.isEmpty() ? QStringLiteral("正在准备监听")
                                                    : task.lastStatus);
        }
    }
    if (persistentDataChanged) {
        QString errorMessage;
        if (!persist(&errorMessage)) {
            emit logMessage(QStringLiteral("自动备份配置规范化后保存失败：%1").arg(errorMessage));
        }
    }
}

void AutomaticBackupService::evaluateSchedules()
{
    if (!started_) {
        return;
    }
    const QDateTime now = QDateTime::currentDateTime();
    bool changed = false;
    for (ScheduledBackupTask &task : scheduledTasks_) {
        if (!task.enabled) {
            continue;
        }
        QString errorMessage;
        if (!validateScheduledDefinition(task, &errorMessage)) {
            setTaskStatus(JobKind::Scheduled,
                          task.id,
                          AutomaticTaskState::Failed,
                          QStringLiteral("配置无效：%1").arg(errorMessage));
            continue;
        }
        if (!checkRuntimeReadiness(task.backupConfig, false, true, &errorMessage)) {
            setTaskStatus(JobKind::Scheduled,
                          task.id,
                          AutomaticTaskState::WaitingForSource,
                          scheduledRuntimeWaitStatus(task.backupConfig, errorMessage));
            continue;
        }
        if (!task.nextRun.isValid()) {
            task.nextRun = calculateNextRun(task, now);
            changed = true;
            setTaskStatus(JobKind::Scheduled,
                          task.id,
                          AutomaticTaskState::WaitingForSchedule,
                          QStringLiteral("等待下次执行"));
            continue;
        }
        if (task.nextRun <= now) {
            enqueueScheduledTask(task);
            task.nextRun = calculateNextRun(task, now);
            changed = true;
        } else if (taskState(task.id) != AutomaticTaskState::Queued
                   && taskState(task.id) != AutomaticTaskState::Running) {
            setTaskStatus(JobKind::Scheduled,
                          task.id,
                          AutomaticTaskState::WaitingForSchedule,
                          QStringLiteral("等待下次执行"));
        }
    }
    if (changed) {
        QString errorMessage;
        if (!persist(&errorMessage)) {
            emit logMessage(QStringLiteral("更新定时任务状态失败：%1").arg(errorMessage));
        }
    }
}

void AutomaticBackupService::refreshRealtimeWatchers()
{
    if (!started_) {
        return;
    }
    QSet<QString> enabledTaskIds;
    for (const RealtimeBackupTask &task : std::as_const(realtimeTasks_)) {
        QString errorMessage;
        if (!task.enabled) {
            setTaskStatus(JobKind::Realtime,
                          task.id,
                          AutomaticTaskState::Disabled,
                          QStringLiteral("已停用"));
            continue;
        }
        if (!validateRealtimeDefinition(task, &errorMessage)) {
            setTaskStatus(JobKind::Realtime,
                          task.id,
                          AutomaticTaskState::Failed,
                          QStringLiteral("配置无效：%1").arg(errorMessage));
            continue;
        }
        if (!checkRuntimeReadiness(task.backupConfig, true, false, &errorMessage)) {
            setTaskStatus(JobKind::Realtime,
                          task.id,
                          AutomaticTaskState::WaitingForSource,
                          errorMessage);
            continue;
        }
        if (task.enabled) {
            enabledTaskIds.insert(task.id);
            RealtimeWatchState *state = realtimeWatchers_.value(task.id, nullptr);
            if (!realtimeWatchers_.contains(task.id)) {
                state = new RealtimeWatchState;
                state->monitor = new DirectoryChangeMonitor(this);
                state->debounceTimer = new QTimer(this);
                state->debounceTimer->setSingleShot(true);
                realtimeWatchers_.insert(task.id, state);
                connect(state->monitor, &DirectoryChangeMonitor::sourceChanged,
                        this, [this, taskId = task.id]() {
                            handleRealtimeChange(taskId);
                        });
                connect(state->monitor, &DirectoryChangeMonitor::monitoringError,
                        this, [this, taskId = task.id](const QString &message) {
                            setTaskStatus(JobKind::Realtime,
                                          taskId,
                                          AutomaticTaskState::WaitingForSource,
                                          message);
                        });
                connect(state->debounceTimer, &QTimer::timeout,
                        this, [this, taskId = task.id]() {
                            handleRealtimeDebounce(taskId);
                        });
            }
            if (state->monitor->isRunning()
                && !pathsReferToSameLocation(state->monitor->rootPath(),
                                             task.backupConfig.sourcePath)) {
                state->monitor->stop();
                state->debounceTimer->stop();
                state->dirty = false;
                state->lastQueued = {};
            }
            if (!state->monitor->isRunning()) {
                QString monitorError;
                if (!state->monitor->start(task.backupConfig.sourcePath, &monitorError)) {
                    setTaskStatus(JobKind::Realtime,
                                  task.id,
                                  AutomaticTaskState::WaitingForSource,
                                  monitorError);
                    continue;
                }
            }
            if (taskState(task.id) != AutomaticTaskState::Debouncing
                && taskState(task.id) != AutomaticTaskState::Queued
                && taskState(task.id) != AutomaticTaskState::Running
                && taskState(task.id) != AutomaticTaskState::RetryWaiting) {
                setTaskStatus(JobKind::Realtime,
                              task.id,
                              AutomaticTaskState::Watching,
                              QStringLiteral("正在监听"));
            }
        }
    }

    const QStringList existingIds = realtimeWatchers_.keys();
    for (const QString &taskId : existingIds) {
        if (!enabledTaskIds.contains(taskId)) {
            removeRealtimeWatcher(taskId);
        }
    }
}

void AutomaticBackupService::removeRealtimeWatcher(const QString &taskId)
{
    RealtimeWatchState *state = realtimeWatchers_.take(taskId);
    if (state == nullptr) {
        return;
    }
    state->monitor->stop();
    delete state->monitor;
    delete state->debounceTimer;
    delete state;
}

void AutomaticBackupService::handleRealtimeChange(const QString &taskId)
{
    RealtimeWatchState *state = realtimeWatchers_.value(taskId, nullptr);
    const RealtimeBackupTask *task = findRealtimeTask(taskId);
    if (state == nullptr || task == nullptr || !task->enabled) {
        return;
    }
    state->dirty = true;

    int delaySeconds = task->debounceSeconds;
    if (state->lastQueued.isValid()) {
        const qint64 elapsed = state->lastQueued.secsTo(QDateTime::currentDateTime());
        delaySeconds = std::max(delaySeconds,
                                std::max(0, task->cooldownSeconds - static_cast<int>(elapsed)));
    }
    state->debounceTimer->start(std::max(1, delaySeconds) * 1000);
    setTaskStatus(JobKind::Realtime,
                  taskId,
                  AutomaticTaskState::Debouncing,
                  QStringLiteral("检测到变化，等待合并"));
}

void AutomaticBackupService::handleRealtimeDebounce(const QString &taskId)
{
    RealtimeWatchState *state = realtimeWatchers_.value(taskId, nullptr);
    const RealtimeBackupTask *task = findRealtimeTask(taskId);
    if (state == nullptr || task == nullptr || !task->enabled || !state->dirty) {
        return;
    }
    state->dirty = false;
    state->lastQueued = QDateTime::currentDateTime();
    if (QTimer *retryTimer = retryTimers_.value(taskId, nullptr)) {
        retryTimer->stop();
    }
    enqueueRealtimeTask(*task);
}

int AutomaticBackupService::retryDelaySeconds(int attempt)
{
    static const int delays[] = {5, 30, 120, 600};
    const int index = qBound(0, attempt - 1, 3);
    return delays[index];
}

void AutomaticBackupService::restorePendingRetries()
{
    if (!started_) {
        return;
    }
    const QDateTime now = QDateTime::currentDateTime();
    for (const RealtimeBackupTask &task : std::as_const(realtimeTasks_)) {
        if (!task.enabled || !task.retryPending) {
            continue;
        }
        QTimer *timer = retryTimers_.value(task.id, nullptr);
        if (timer == nullptr) {
            timer = new QTimer(this);
            timer->setSingleShot(true);
            retryTimers_.insert(task.id, timer);
            connect(timer, &QTimer::timeout, this, [this, taskId = task.id]() {
                handleRealtimeRetry(taskId);
            });
        }
        const qint64 delayMs = task.nextRetry.isValid()
                                   ? qMax<qint64>(0, now.msecsTo(task.nextRetry))
                                   : 0;
        timer->start(static_cast<int>(qMin<qint64>(delayMs,
                                                   std::numeric_limits<int>::max())));
        setTaskStatus(JobKind::Realtime,
                      task.id,
                      AutomaticTaskState::RetryWaiting,
                      QStringLiteral("等待重试（第 %1 次）").arg(task.retryAttempt));
    }
}

void AutomaticBackupService::scheduleRealtimeRetry(const QString &taskId,
                                                   const QString &reason)
{
    RealtimeBackupTask *task = findRealtimeTask(taskId);
    if (task == nullptr || !task->enabled) {
        return;
    }
    task->retryPending = true;
    task->retryAttempt = qMin(task->retryAttempt + 1, 1000000);
    task->nextRetry = QDateTime::currentDateTime().addSecs(
        retryDelaySeconds(task->retryAttempt));
    QString errorMessage;
    if (!persist(&errorMessage)) {
        emit logMessage(QStringLiteral("保存实时任务重试状态失败：%1").arg(errorMessage));
    }
    setTaskStatus(JobKind::Realtime,
                  taskId,
                  AutomaticTaskState::RetryWaiting,
                  QStringLiteral("%1；将在 %2 重试")
                      .arg(reason,
                           task->nextRetry.toString(QStringLiteral("HH:mm:ss"))));
    restorePendingRetries();
}

void AutomaticBackupService::handleRealtimeRetry(const QString &taskId)
{
    RealtimeBackupTask *task = findRealtimeTask(taskId);
    if (!started_ || task == nullptr || !task->enabled || !task->retryPending) {
        return;
    }
    QString errorMessage;
    if (!validateRealtimeDefinition(*task, &errorMessage)
        || !checkRuntimeReadiness(task->backupConfig, true, true, &errorMessage)) {
        scheduleRealtimeRetry(taskId, errorMessage);
        return;
    }
    if (!enqueueRealtimeTask(*task)) {
        QTimer *timer = retryTimers_.value(taskId, nullptr);
        if (timer != nullptr) {
            timer->start(1000);
        }
    }
}

void AutomaticBackupService::clearRealtimeRetry(const QString &taskId)
{
    if (QTimer *timer = retryTimers_.value(taskId, nullptr)) {
        timer->stop();
    }
    if (RealtimeBackupTask *task = findRealtimeTask(taskId)) {
        task->retryPending = false;
        task->retryAttempt = 0;
        task->nextRetry = {};
    }
}

bool AutomaticBackupService::enqueueScheduledTask(const ScheduledBackupTask &task)
{
    PendingJob job;
    job.kind = JobKind::Scheduled;
    job.taskId = task.id;
    job.taskName = task.name;
    job.deduplicationKey = QStringLiteral("S:") + task.id;
    job.requestId = QStringLiteral("auto:scheduled:%1:%2").arg(task.id, newTaskId());
    job.config = task.backupConfig;
    job.maxVersions = task.maxVersions;
    job.emailNotification = task.emailNotification;
    return enqueueJob(std::move(job));
}

bool AutomaticBackupService::enqueueRealtimeTask(const RealtimeBackupTask &task)
{
    PendingJob job;
    job.kind = JobKind::Realtime;
    job.taskId = task.id;
    job.taskName = task.name;
    job.deduplicationKey = QStringLiteral("R:") + task.id;
    job.requestId = QStringLiteral("auto:realtime:%1:%2").arg(task.id, newTaskId());
    job.config = task.backupConfig;
    job.maxVersions = task.maxVersions;
    return enqueueJob(std::move(job));
}

bool AutomaticBackupService::enqueueJob(PendingJob job)
{
    const bool activeSameTask = activeJob_.has_value()
                                && activeJob_->deduplicationKey == job.deduplicationKey;
    if (pendingKeys_.contains(job.deduplicationKey)) {
        return false;
    }
    if (activeSameTask) {
        if (job.kind == JobKind::Realtime) {
            retriggerKeys_.insert(job.deduplicationKey);
        }
        return false;
    }
    pendingKeys_.insert(job.deduplicationKey);
    setTaskStatus(job.kind,
                  job.taskId,
                  AutomaticTaskState::Queued,
                  QStringLiteral("已排队"));
    pendingJobs_.enqueue(std::move(job));
    processQueue();
    return true;
}

void AutomaticBackupService::removePendingJobs(const QString &deduplicationKey)
{
    QQueue<PendingJob> retained;
    while (!pendingJobs_.isEmpty()) {
        PendingJob job = pendingJobs_.dequeue();
        if (job.deduplicationKey != deduplicationKey) {
            retained.enqueue(std::move(job));
        }
    }
    pendingJobs_ = std::move(retained);
}

void AutomaticBackupService::processQueue()
{
    if (!started_ || backupManager_ == nullptr || managerRunning_ || activeJob_.has_value()
        || pendingJobs_.isEmpty()) {
        return;
    }

    PendingJob job = pendingJobs_.dequeue();
    pendingKeys_.remove(job.deduplicationKey);
    QString readinessError;
    const bool requireDirectory = job.kind == JobKind::Realtime;
    if (!checkRuntimeReadiness(job.config, requireDirectory, true, &readinessError)) {
        if (job.kind == JobKind::Realtime) {
            scheduleRealtimeRetry(job.taskId, readinessError);
        } else {
            setTaskStatus(job.kind,
                          job.taskId,
                          AutomaticTaskState::WaitingForSource,
                          readinessError);
        }
        QTimer::singleShot(0, this, &AutomaticBackupService::processQueue);
        return;
    }
    const QString outputRoot = BackupRetentionManager::taskOutputRoot(
        job.config.targetRootDir, job.taskId);
    if (outputRoot.isEmpty() || !QDir().mkpath(outputRoot)) {
        setTaskStatus(job.kind,
                      job.taskId,
                      AutomaticTaskState::Failed,
                      QStringLiteral("失败：无法创建自动备份输出目录"));
        if (job.kind == JobKind::Realtime) {
            scheduleRealtimeRetry(job.taskId,
                                  QStringLiteral("无法创建自动备份输出目录"));
        }
        QTimer::singleShot(0, this, &AutomaticBackupService::processQueue);
        return;
    }
    job.config.targetRootDir = outputRoot;
    activeJob_ = job;
    setTaskStatus(job.kind,
                  job.taskId,
                  AutomaticTaskState::Running,
                  QStringLiteral("正在备份"));
    const QString jobType = job.kind == JobKind::Scheduled
                                ? QStringLiteral("定时")
                                : QStringLiteral("实时");
    emit logMessage(QStringLiteral("[自动备份] 开始%1任务“%2”。")
                        .arg(jobType, job.taskName));
    BackupExecutionOptions executionOptions;
    executionOptions.retentionRoot = outputRoot;
    executionOptions.maxRetainedVersions = job.maxVersions;
    if (!backupManager_->startBackup(job.config, job.requestId, executionOptions)) {
        activeJob_.reset();
        pendingKeys_.insert(job.deduplicationKey);
        pendingJobs_.prepend(job);
        QTimer::singleShot(1000, this, &AutomaticBackupService::processQueue);
    }
}

void AutomaticBackupService::handleManagerFinished(const QString &requestId,
                                                   bool success,
                                                   const QString &message,
                                                   const QString &outputPath,
                                                   const QString &postProcessingWarning)
{
    if (!activeJob_.has_value() || activeJob_->requestId != requestId) {
        return;
    }

    PendingJob completedJob = *activeJob_;
    QString status = success ? QStringLiteral("成功") : QStringLiteral("失败：%1").arg(message);
    if (success && !postProcessingWarning.isEmpty()) {
        status = QStringLiteral("成功，旧版本清理失败");
    }
    if (success && completedJob.kind == JobKind::Realtime) {
        clearRealtimeRetry(completedJob.taskId);
    }
    updateTaskAfterRun(completedJob, success, status);
    if (completedJob.kind == JobKind::Scheduled) {
        sendScheduledEmailNotification(completedJob,
                                       success,
                                       message,
                                       outputPath,
                                       postProcessingWarning);
    }
    if (!success && completedJob.kind == JobKind::Realtime) {
        scheduleRealtimeRetry(completedJob.taskId, status);
    }
    const QString jobType = completedJob.kind == JobKind::Scheduled
                                ? QStringLiteral("定时")
                                : QStringLiteral("实时");
    emit logMessage(QStringLiteral("[自动备份] %1任务“%2”%3%4")
                        .arg(jobType,
                             completedJob.taskName,
                             success ? QStringLiteral("完成。") : QStringLiteral("失败：%1").arg(message),
                             outputPath.isEmpty() ? QString() : QStringLiteral(" 输出：%1").arg(outputPath)));
    activeJob_.reset();

    if (success && retriggerKeys_.remove(completedJob.deduplicationKey)) {
        if (const RealtimeBackupTask *task = findRealtimeTask(completedJob.taskId);
            task != nullptr && task->enabled) {
            enqueueRealtimeTask(*task);
        }
    } else if (!success) {
        retriggerKeys_.remove(completedJob.deduplicationKey);
    }
    if (!managerRunning_) {
        processQueue();
    }
}

void AutomaticBackupService::handleManagerRunningChanged(bool running)
{
    managerRunning_ = running;
    if (!running) {
        processQueue();
    }
}

void AutomaticBackupService::updateTaskAfterRun(const PendingJob &job,
                                                bool success,
                                                const QString &status)
{
    const QDateTime now = QDateTime::currentDateTime();
    if (job.kind == JobKind::Scheduled) {
        if (ScheduledBackupTask *task = findScheduledTask(job.taskId)) {
            task->lastRun = now;
            task->lastStatus = status;
        }
    } else if (RealtimeBackupTask *task = findRealtimeTask(job.taskId)) {
        if (success) {
            task->lastRun = now;
        }
        task->lastStatus = status;
    }
    QString errorMessage;
    if (!persist(&errorMessage)) {
        emit logMessage(QStringLiteral("保存自动任务结果失败：%1").arg(errorMessage));
    }
    setTaskStatus(job.kind,
                  job.taskId,
                  success ? AutomaticTaskState::Succeeded
                          : AutomaticTaskState::Failed,
                  status);
}

void AutomaticBackupService::sendScheduledEmailNotification(
    const PendingJob &job,
    bool success,
    const QString &message,
    const QString &outputPath,
    const QString &postProcessingWarning)
{
    const EmailNotificationOptions &options = job.emailNotification;
    if (!options.enabled
        || (success && !options.notifyOnSuccess)
        || (!success && !options.notifyOnFailure)) {
        return;
    }

    EmailDeliveryRequest request;
    request.requestId = QStringLiteral("email:scheduled:%1:%2")
                            .arg(job.taskId, newTaskId());
    request.taskId = job.taskId;
    request.recipientAddress = options.recipientAddress;
    const QString resultText = success ? QStringLiteral("成功") : QStringLiteral("失败");
    request.subject = QStringLiteral("[Aegis] 定时备份%1：%2")
                          .arg(resultText, job.taskName);

    QStringList lines{
        QStringLiteral("Aegis 定时备份任务执行结果"),
        QString(),
        QStringLiteral("任务名称：%1").arg(job.taskName),
        QStringLiteral("执行结果：%1").arg(resultText),
        QStringLiteral("执行时间：%1").arg(
            QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))),
        QStringLiteral("备份源：%1").arg(job.config.sourcePath)
    };
    if (!outputPath.isEmpty()) {
        lines.append(QStringLiteral("输出位置：%1").arg(outputPath));
    }
    if (!message.isEmpty()) {
        lines.append(QStringLiteral("任务信息：%1").arg(message));
    }
    if (!postProcessingWarning.isEmpty()) {
        lines.append(QStringLiteral("清理警告：%1").arg(postProcessingWarning));
    }
    request.body = lines.join('\n');

    emit scheduledEmailNotificationRequested(job.taskId,
                                             options.recipientAddress,
                                             success);

    QString errorMessage;
    if (!emailNotificationService_->send(request, &errorMessage)) {
        emit logMessage(QStringLiteral("[邮件通知] 定时任务“%1”未能发送通知：%2")
                            .arg(job.taskName, errorMessage));
    } else {
        emit logMessage(QStringLiteral("[邮件通知] 已为定时任务“%1”提交发送请求。")
                            .arg(job.taskName));
    }
}

void AutomaticBackupService::setTaskStatus(JobKind kind,
                                            const QString &taskId,
                                            AutomaticTaskState state,
                                            const QString &status)
{
    Q_UNUSED(kind)
    if (taskStates_.value(taskId, AutomaticTaskState::Failed) == state
        && runtimeStatuses_.value(taskId) == status) {
        return;
    }
    taskStates_.insert(taskId, state);
    runtimeStatuses_.insert(taskId, status);
    emit jobStatusChanged(taskId, status);
}

ScheduledBackupTask *AutomaticBackupService::findScheduledTask(const QString &taskId)
{
    auto iterator = std::find_if(scheduledTasks_.begin(), scheduledTasks_.end(),
                                 [&taskId](const ScheduledBackupTask &task) {
                                     return task.id == taskId;
                                 });
    return iterator == scheduledTasks_.end() ? nullptr : &(*iterator);
}

RealtimeBackupTask *AutomaticBackupService::findRealtimeTask(const QString &taskId)
{
    auto iterator = std::find_if(realtimeTasks_.begin(), realtimeTasks_.end(),
                                 [&taskId](const RealtimeBackupTask &task) {
                                     return task.id == taskId;
                                 });
    return iterator == realtimeTasks_.end() ? nullptr : &(*iterator);
}

const ScheduledBackupTask *AutomaticBackupService::findScheduledTask(const QString &taskId) const
{
    auto iterator = std::find_if(scheduledTasks_.cbegin(), scheduledTasks_.cend(),
                                 [&taskId](const ScheduledBackupTask &task) {
                                     return task.id == taskId;
                                 });
    return iterator == scheduledTasks_.cend() ? nullptr : &(*iterator);
}

const RealtimeBackupTask *AutomaticBackupService::findRealtimeTask(const QString &taskId) const
{
    auto iterator = std::find_if(realtimeTasks_.cbegin(), realtimeTasks_.cend(),
                                 [&taskId](const RealtimeBackupTask &task) {
                                     return task.id == taskId;
                                 });
    return iterator == realtimeTasks_.cend() ? nullptr : &(*iterator);
}

} // namespace backup
