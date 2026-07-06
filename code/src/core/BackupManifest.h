#pragma once

#include "core/BackupTypes.h"

#include <QList>
#include <QString>

namespace backup {

class BackupManifest
{
public:
    static constexpr const char *kFileName = "manifest.json";

    BackupManifest();

    void setSourcePath(const QString &sourcePath);
    void addFile(const FileEntry &entry);
    void addDirectory(const DirectoryEntry &entry);
    void addLink(const LinkEntry &entry);
    void addHardLink(const HardLinkEntry &entry);

    const QString &sourcePath() const;
    const QDateTime &createdAt() const;
    const QList<FileEntry> &files() const;
    const QList<DirectoryEntry> &directories() const;
    const QList<LinkEntry> &links() const;
    const QList<HardLinkEntry> &hardLinks() const;

    bool saveTo(const QString &filePath, QString *errorMessage) const;
    static bool loadFrom(const QString &filePath,
                         BackupManifest *manifest,
                         QString *errorMessage);

private:
    QString sourcePath_;
    QDateTime createdAt_;
    QList<FileEntry> files_;
    QList<DirectoryEntry> directories_;
    QList<LinkEntry> links_;
    QList<HardLinkEntry> hardLinks_;
};

} // namespace backup
