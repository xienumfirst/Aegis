#pragma once

#include <QString>

namespace backup {

class BackupRetentionManager
{
public:
    static QString taskOutputRoot(const QString &targetRootDir, const QString &taskId);
    static bool isValidTaskId(const QString &taskId);
    static bool cleanup(const QString &managedTaskRoot,
                        int maxVersions,
                        QString *errorMessage = nullptr);
};

} // namespace backup
