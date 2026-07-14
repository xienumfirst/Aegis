#pragma once

#include "core/BackupTypes.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QTime>
#include <QtGlobal>

namespace backup {

enum class ScheduleType
{
    Interval = 1,
    Daily = 2,
    Weekly = 3
};

enum class AutomaticTaskState
{
    Disabled,
    WaitingForSource,
    WaitingForSchedule,
    Watching,
    Debouncing,
    Queued,
    Running,
    RetryWaiting,
    Cleaning,
    Succeeded,
    Failed
};

enum class SmtpSecurityMode
{
    StartTls = 1,
    ImplicitTls = 2
};

struct EmailServerSettings
{
    QString host;
    quint16 port = 465;
    SmtpSecurityMode securityMode = SmtpSecurityMode::ImplicitTls;
    QString username;
    QString senderAddress;
};

struct EmailNotificationOptions
{
    bool enabled = false;
    QString recipientAddress;
    bool notifyOnSuccess = true;
    bool notifyOnFailure = true;
};

struct ScheduledBackupTask
{
    QString id;
    QString name;
    bool enabled = true;
    BackupConfig backupConfig;
    ScheduleType scheduleType = ScheduleType::Daily;
    int intervalMinutes = 60;
    QTime executionTime = QTime(2, 0);
    QList<int> weekdays = {1};
    int maxVersions = 10;
    QDateTime lastRun;
    QDateTime nextRun;
    QString lastStatus;
    EmailNotificationOptions emailNotification;
};

struct RealtimeBackupTask
{
    QString id;
    QString name;
    bool enabled = true;
    BackupConfig backupConfig;
    int debounceSeconds = 3;
    int cooldownSeconds = 60;
    int maxVersions = 10;
    QDateTime lastRun;
    QString lastStatus;
    bool retryPending = false;
    int retryAttempt = 0;
    QDateTime nextRetry;
};

} // namespace backup
