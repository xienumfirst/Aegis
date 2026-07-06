#pragma once

#include "core/BackupTypes.h"

#include <QString>
#include <QStringList>

class QFileInfo;

namespace backup {

class FileScanner
{
public:
    explicit FileScanner(const QString &sourcePath);

    QString sourcePath() const;
    QStringList scanFiles(QString *errorMessage) const;
    QStringList scanFiles(const FilterConfig &filter, QString *errorMessage) const;
    QStringList scanDirectories(QString *errorMessage) const;
    QStringList scanLinks(QString *errorMessage) const;
    QStringList scanLinks(const FilterConfig &filter, QString *errorMessage) const;
    QString relativePathFor(const QString &absolutePath) const;

    static QString normalizeRelativePath(const QString &relativePath);
    static bool isSafeRelativePath(const QString &relativePath);
    static bool isPathInside(const QString &parentPath, const QString &childPath);

private:
    static bool acceptsFilter(const QFileInfo &fileInfo, const FilterConfig &filter);

    QString sourcePath_;
    bool sourceIsFile_ = false;
    bool sourceIsLink_ = false;
    bool sourceIsDirectoryLink_ = false;
};

} // namespace backup
