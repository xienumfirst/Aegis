#pragma once

#include <QString>

namespace backup {

class BackupArchive
{
public:
    static constexpr const char *kExtension = "qbak";

    static bool isArchivePath(const QString &path);
    static bool createFromDirectory(const QString &sourceDir,
                                    const QString &archivePath,
                                    QString *errorMessage);
    static bool extractToDirectory(const QString &archivePath,
                                   const QString &targetDir,
                                   QString *errorMessage);
};

} // namespace backup
