#pragma once

#include "core/AutomationTypes.h"

#include <QList>
#include <QString>

namespace backup {

class AutomationConfigStore
{
public:
    explicit AutomationConfigStore(QString filePath = {});

    QString filePath() const;
    bool load(QList<ScheduledBackupTask> *scheduledTasks,
              QList<RealtimeBackupTask> *realtimeTasks,
              EmailServerSettings *emailSettings,
              QString *errorMessage = nullptr) const;
    bool save(const QList<ScheduledBackupTask> &scheduledTasks,
              const QList<RealtimeBackupTask> &realtimeTasks,
              const EmailServerSettings &emailSettings,
              QString *errorMessage = nullptr) const;

private:
    QString filePath_;
};

} // namespace backup
