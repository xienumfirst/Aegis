#pragma once

#include "core/BackupTypes.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QTime>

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
