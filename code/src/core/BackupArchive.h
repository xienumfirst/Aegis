#pragma once

#include <QString>
#include <QtGlobal>

#include <functional>

namespace backup {

class BackupArchive
{
public:
    using ProgressCallback = std::function<void(quint64, quint64)>;

    static constexpr const char *kExtension = "qbak";

    static bool isArchivePath(const QString &path);
    static bool createFromDirectory(const QString &sourceDir,
                                    const QString &archivePath,
                                    QString *errorMessage,
                                    ProgressCallback progressCallback = {});
    static bool extractToDirectory(const QString &archivePath,
                                   const QString &targetDir,
                                   QString *errorMessage,
                                   ProgressCallback progressCallback = {});
};

} // namespace backup
