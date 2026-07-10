/**
 * @file BackupManifest.cpp
 * @brief 备份清单的实现
 *
 * 实现了BackupManifest类的功能：
 * - 管理备份清单的条目（文件、目录、链接）
 * - 将清单序列化为JSON格式
 * - 从JSON文件反序列化清单
 *
 * 清单以JSON格式存储，包含格式版本、创建时间和所有备份项的元数据。
 */

#include "core/BackupManifest.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>

namespace backup
{
    namespace
    {

        /// 清单格式版本号
        constexpr int kFormatVersion = 1;
        /// 清单格式标识字符串
        constexpr const char *kFormatName = "Aegis.Manifest";

        QString toIsoDate(const QDateTime &dateTime)
        {
            return dateTime.toUTC().toString(Qt::ISODateWithMs);
        }

        QDateTime fromIsoDate(const QString &value)
        {
            return QDateTime::fromString(value, Qt::ISODateWithMs);
        }

    } // namespace

    BackupManifest::BackupManifest()
        : createdAt_(QDateTime::currentDateTimeUtc())
    {
    }

    void BackupManifest::setSourcePath(const QString &sourcePath)
    {
        sourcePath_ = sourcePath;
    }

    void BackupManifest::addFile(const FileEntry &entry)
    {
        files_.append(entry);
    }

    void BackupManifest::addDirectory(const DirectoryEntry &entry)
    {
        directories_.append(entry);
    }

    void BackupManifest::addLink(const LinkEntry &entry)
    {
        links_.append(entry);
    }

    void BackupManifest::addHardLink(const HardLinkEntry &entry)
    {
        hardLinks_.append(entry);
    }

    const QString &BackupManifest::sourcePath() const
    {
        return sourcePath_;
    }

    const QDateTime &BackupManifest::createdAt() const
    {
        return createdAt_;
    }

    const QList<FileEntry> &BackupManifest::files() const
    {
        return files_;
    }

    const QList<DirectoryEntry> &BackupManifest::directories() const
    {
        return directories_;
    }

    const QList<LinkEntry> &BackupManifest::links() const
    {
        return links_;
    }

    const QList<HardLinkEntry> &BackupManifest::hardLinks() const
    {
        return hardLinks_;
    }

    bool BackupManifest::saveTo(const QString &filePath, QString *errorMessage) const
    {
        QJsonObject root;
        root["format"] = kFormatName;
        root["version"] = kFormatVersion;
        root["createdAt"] = toIsoDate(createdAt_);
        root["sourcePath"] = sourcePath_;

        QJsonArray files;
        for (const FileEntry &entry : files_)
        {
            QJsonObject item;
            item["relativePath"] = entry.relativePath;
            item["size"] = QString::number(entry.size);
            item["lastModified"] = toIsoDate(entry.lastModified);
            item["sha256"] = entry.sha256;
            files.append(item);
        }
        root["files"] = files;

        QJsonArray directories;
        for (const DirectoryEntry &entry : directories_)
        {
            QJsonObject item;
            item["relativePath"] = entry.relativePath;
            item["lastModified"] = toIsoDate(entry.lastModified);
            directories.append(item);
        }
        root["directories"] = directories;

        QJsonArray links;
        for (const LinkEntry &entry : links_)
        {
            QJsonObject item;
            item["relativePath"] = entry.relativePath;
            item["targetPath"] = entry.targetPath;
            item["internalTargetRelativePath"] = entry.internalTargetRelativePath;
            item["targetIsDirectory"] = entry.targetIsDirectory;
            item["lastModified"] = toIsoDate(entry.lastModified);
            links.append(item);
        }
        root["links"] = links;

        QJsonArray hardLinks;
        for (const HardLinkEntry &entry : hardLinks_)
        {
            QJsonObject item;
            item["relativePath"] = entry.relativePath;
            item["sourceRelativePath"] = entry.sourceRelativePath;
            item["lastModified"] = toIsoDate(entry.lastModified);
            hardLinks.append(item);
        }
        root["hardLinks"] = hardLinks;

        QSaveFile file(filePath);
        if (!file.open(QIODevice::WriteOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法写入清单文件：%1").arg(file.errorString());
            }
            return false;
        }

        const QJsonDocument document(root);
        file.write(document.toJson(QJsonDocument::Indented));
        if (!file.commit())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("保存清单文件失败：%1").arg(file.errorString());
            }
            return false;
        }
        return true;
    }

    bool BackupManifest::loadFrom(const QString &filePath,
                                  BackupManifest *manifest,
                                  QString *errorMessage)
    {
        if (manifest == nullptr)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("清单对象为空。");
            }
            return false;
        }

        QFile file(filePath);
        if (!file.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取清单文件：%1").arg(file.errorString());
            }
            return false;
        }

        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("清单文件格式错误：%1").arg(parseError.errorString());
            }
            return false;
        }

        const QJsonObject root = document.object();
        if (root["format"].toString() != kFormatName || root["version"].toInt() != kFormatVersion)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("不支持的备份清单版本。");
            }
            return false;
        }

        BackupManifest loaded;
        loaded.sourcePath_ = root["sourcePath"].toString();
        if (loaded.sourcePath_.isEmpty())
        {
            loaded.sourcePath_ = root["sourceDir"].toString();
        }
        loaded.createdAt_ = fromIsoDate(root["createdAt"].toString());
        if (!loaded.createdAt_.isValid())
        {
            loaded.createdAt_ = QDateTime::currentDateTimeUtc();
        }

        const QJsonArray files = root["files"].toArray();
        for (const QJsonValue &value : files)
        {
            const QJsonObject item = value.toObject();
            FileEntry entry;
            entry.relativePath = item["relativePath"].toString();
            entry.size = item["size"].toString().toLongLong();
            entry.lastModified = fromIsoDate(item["lastModified"].toString());
            entry.sha256 = item["sha256"].toString();
            loaded.files_.append(entry);
        }

        const QJsonArray directories = root["directories"].toArray();
        for (const QJsonValue &value : directories)
        {
            const QJsonObject item = value.toObject();
            DirectoryEntry entry;
            entry.relativePath = item["relativePath"].toString();
            entry.lastModified = fromIsoDate(item["lastModified"].toString());
            loaded.directories_.append(entry);
        }

        const QJsonArray links = root["links"].toArray();
        for (const QJsonValue &value : links)
        {
            const QJsonObject item = value.toObject();
            LinkEntry entry;
            entry.relativePath = item["relativePath"].toString();
            entry.targetPath = item["targetPath"].toString();
            entry.internalTargetRelativePath = item["internalTargetRelativePath"].toString();
            entry.targetIsDirectory = item["targetIsDirectory"].toBool();
            entry.lastModified = fromIsoDate(item["lastModified"].toString());
            loaded.links_.append(entry);
        }

        const QJsonArray hardLinks = root["hardLinks"].toArray();
        for (const QJsonValue &value : hardLinks)
        {
            const QJsonObject item = value.toObject();
            HardLinkEntry entry;
            entry.relativePath = item["relativePath"].toString();
            entry.sourceRelativePath = item["sourceRelativePath"].toString();
            entry.lastModified = fromIsoDate(item["lastModified"].toString());
            loaded.hardLinks_.append(entry);
        }

        *manifest = loaded;
        return true;
    }

} // namespace backup
