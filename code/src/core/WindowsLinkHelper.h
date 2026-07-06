#pragma once

#include <QString>
#include <QStringList>

namespace backup {

class WindowsLinkHelper
{
public:
    static bool handleCommandLine(const QStringList &arguments, int *exitCode);
    static bool createLinkWithElevation(const QString &linkPath,
                                        const QString &targetPath,
                                        bool targetIsDirectory,
                                        QString *errorMessage);

private:
    WindowsLinkHelper() = delete;
};

} // namespace backup
