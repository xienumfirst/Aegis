#include "service/BackupRetentionManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace backup {
namespace {

bool isManagedBackupEntry(const QFileInfo &info)
{
    if (!info.fileName().startsWith(QStringLiteral("backup_"))) {
        return false;
    }
    if (info.isDir()) {
        return true;
    }
    const QString suffix = info.suffix().toLower();
    return suffix == QStringLiteral("qbak")
           || suffix == QStringLiteral("qbakz")
           || suffix == QStringLiteral("qbakze");
}

} // namespace

QString BackupRetentionManager::taskOutputRoot(const QString &targetRootDir, const QString &taskId)
{
    if (!isValidTaskId(taskId)) {
        return {};
    }
    return QDir(QDir(targetRootDir).filePath(QStringLiteral("AegisAuto"))).filePath(taskId);
}

bool BackupRetentionManager::isValidTaskId(const QString &taskId)
{
    static const QRegularExpression expression(QStringLiteral("^[A-Za-z0-9_-]{1,80}$"));
    return expression.match(taskId).hasMatch();
}

bool BackupRetentionManager::cleanup(const QString &managedTaskRoot,
                                     int maxVersions,
                                     QString *errorMessage)
{
    if (maxVersions < 1) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("备份保留数量必须至少为 1。");
        }
        return false;
    }

    QDir root(managedTaskRoot);
    if (!root.exists()) {
        return true;
    }

    QList<QFileInfo> entries;
    const QFileInfoList candidates = root.entryInfoList(
        QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks,
        QDir::NoSort);
    for (const QFileInfo &candidate : candidates) {
        if (isManagedBackupEntry(candidate)) {
            entries.append(candidate);
        }
    }
    std::sort(entries.begin(), entries.end(), [](const QFileInfo &left, const QFileInfo &right) {
        if (left.lastModified() == right.lastModified()) {
            return left.fileName() > right.fileName();
        }
        return left.lastModified() > right.lastModified();
    });

    QStringList failures;
    for (qsizetype index = maxVersions; index < entries.size(); ++index) {
        const QFileInfo &entry = entries.at(index);
        bool removed = false;
        if (entry.isDir()) {
            removed = QDir(entry.absoluteFilePath()).removeRecursively();
        } else {
            removed = QFile::remove(entry.absoluteFilePath());
        }
        if (!removed) {
            failures.append(entry.fileName());
        }
    }
    if (!failures.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法淘汰以下旧备份：%1").arg(failures.join(QStringLiteral("、")));
        }
        return false;
    }
    return true;
}

} // namespace backup
