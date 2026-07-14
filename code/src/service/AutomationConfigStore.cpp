#include "service/AutomationConfigStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <utility>

namespace backup {
namespace {

constexpr int kConfigVersion = 2;
constexpr int kOldestSupportedConfigVersion = 1;

QJsonObject filterToJson(const FilterConfig &filter)
{
    QJsonArray extensions;
    for (const QString &extension : filter.extensions) {
        extensions.append(extension);
    }

    QJsonObject object;
    object.insert(QStringLiteral("extensions"), extensions);
    object.insert(QStringLiteral("nameKeyword"), filter.nameKeyword);
    object.insert(QStringLiteral("minSizeBytes"), QString::number(filter.minSizeBytes));
    object.insert(QStringLiteral("maxSizeBytes"), QString::number(filter.maxSizeBytes));
    return object;
}

FilterConfig filterFromJson(const QJsonObject &object)
{
    FilterConfig filter;
    for (const QJsonValue &value : object.value(QStringLiteral("extensions")).toArray()) {
        if (value.isString()) {
            filter.extensions.append(value.toString());
        }
    }
    filter.nameKeyword = object.value(QStringLiteral("nameKeyword")).toString();
    filter.minSizeBytes = object.value(QStringLiteral("minSizeBytes")).toString(
                              QStringLiteral("-1")).toLongLong();
    filter.maxSizeBytes = object.value(QStringLiteral("maxSizeBytes")).toString(
                              QStringLiteral("-1")).toLongLong();
    return filter;
}

QJsonObject backupConfigToJson(const BackupConfig &config)
{
    QJsonObject object;
    object.insert(QStringLiteral("sourcePath"), config.sourcePath);
    object.insert(QStringLiteral("targetRootDir"), config.targetRootDir);
    object.insert(QStringLiteral("outputMode"), static_cast<int>(config.outputMode));
    object.insert(QStringLiteral("compressionAlgorithm"), static_cast<int>(config.compressionAlgorithm));
    object.insert(QStringLiteral("encryptionAlgorithm"), static_cast<int>(config.encryptionAlgorithm));
    object.insert(QStringLiteral("filter"), filterToJson(config.filter));
    return object;
}

BackupConfig backupConfigFromJson(const QJsonObject &object)
{
    BackupConfig config;
    config.sourcePath = object.value(QStringLiteral("sourcePath")).toString();
    config.targetRootDir = object.value(QStringLiteral("targetRootDir")).toString();
    config.outputMode = static_cast<BackupConfig::OutputMode>(
        object.value(QStringLiteral("outputMode")).toInt(
            static_cast<int>(BackupConfig::OutputMode::Directory)));
    config.compressionAlgorithm = static_cast<CompressionAlgorithm>(
        object.value(QStringLiteral("compressionAlgorithm")).toInt(
            static_cast<int>(CompressionAlgorithm::Deflate)));
    config.encryptionAlgorithm = static_cast<EncryptionAlgorithm>(
        object.value(QStringLiteral("encryptionAlgorithm")).toInt(
            static_cast<int>(EncryptionAlgorithm::XChaCha20Poly1305Ietf)));
    config.filter = filterFromJson(object.value(QStringLiteral("filter")).toObject());
    return config;
}

QString dateTimeToJson(const QDateTime &dateTime)
{
    return dateTime.isValid() ? dateTime.toString(Qt::ISODateWithMs) : QString();
}

QDateTime dateTimeFromJson(const QJsonValue &value)
{
    return QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
}

QJsonObject emailSettingsToJson(const EmailServerSettings &settings)
{
    QJsonObject object;
    object.insert(QStringLiteral("host"), settings.host);
    object.insert(QStringLiteral("port"), static_cast<int>(settings.port));
    object.insert(QStringLiteral("securityMode"), static_cast<int>(settings.securityMode));
    object.insert(QStringLiteral("username"), settings.username);
    object.insert(QStringLiteral("senderAddress"), settings.senderAddress);
    return object;
}

EmailServerSettings emailSettingsFromJson(const QJsonObject &object)
{
    EmailServerSettings settings;
    settings.host = object.value(QStringLiteral("host")).toString();
    const int port = object.value(QStringLiteral("port")).toInt(465);
    settings.port = port >= 1 && port <= 65535 ? static_cast<quint16>(port) : 465;
    settings.securityMode = static_cast<SmtpSecurityMode>(
        object.value(QStringLiteral("securityMode")).toInt(
            static_cast<int>(SmtpSecurityMode::ImplicitTls)));
    settings.username = object.value(QStringLiteral("username")).toString();
    settings.senderAddress = object.value(QStringLiteral("senderAddress")).toString();
    return settings;
}

QJsonObject emailNotificationToJson(const EmailNotificationOptions &options)
{
    QJsonObject object;
    object.insert(QStringLiteral("enabled"), options.enabled);
    object.insert(QStringLiteral("recipientAddress"), options.recipientAddress);
    object.insert(QStringLiteral("notifyOnSuccess"), options.notifyOnSuccess);
    object.insert(QStringLiteral("notifyOnFailure"), options.notifyOnFailure);
    return object;
}

EmailNotificationOptions emailNotificationFromJson(const QJsonObject &object)
{
    EmailNotificationOptions options;
    options.enabled = object.value(QStringLiteral("enabled")).toBool(false);
    options.recipientAddress = object.value(QStringLiteral("recipientAddress")).toString();
    options.notifyOnSuccess = object.value(QStringLiteral("notifyOnSuccess")).toBool(true);
    options.notifyOnFailure = object.value(QStringLiteral("notifyOnFailure")).toBool(true);
    return options;
}

QJsonObject scheduledTaskToJson(const ScheduledBackupTask &task)
{
    QJsonArray weekdays;
    for (int weekday : task.weekdays) {
        weekdays.append(weekday);
    }

    QJsonObject object;
    object.insert(QStringLiteral("id"), task.id);
    object.insert(QStringLiteral("name"), task.name);
    object.insert(QStringLiteral("enabled"), task.enabled);
    object.insert(QStringLiteral("backupConfig"), backupConfigToJson(task.backupConfig));
    object.insert(QStringLiteral("scheduleType"), static_cast<int>(task.scheduleType));
    object.insert(QStringLiteral("intervalMinutes"), task.intervalMinutes);
    object.insert(QStringLiteral("executionTime"), task.executionTime.toString(QStringLiteral("HH:mm:ss")));
    object.insert(QStringLiteral("weekdays"), weekdays);
    object.insert(QStringLiteral("maxVersions"), task.maxVersions);
    object.insert(QStringLiteral("lastRun"), dateTimeToJson(task.lastRun));
    object.insert(QStringLiteral("nextRun"), dateTimeToJson(task.nextRun));
    object.insert(QStringLiteral("lastStatus"), task.lastStatus);
    object.insert(QStringLiteral("emailNotification"),
                  emailNotificationToJson(task.emailNotification));
    return object;
}

ScheduledBackupTask scheduledTaskFromJson(const QJsonObject &object)
{
    ScheduledBackupTask task;
    task.id = object.value(QStringLiteral("id")).toString();
    task.name = object.value(QStringLiteral("name")).toString();
    task.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    task.backupConfig = backupConfigFromJson(object.value(QStringLiteral("backupConfig")).toObject());
    task.scheduleType = static_cast<ScheduleType>(
        object.value(QStringLiteral("scheduleType")).toInt(static_cast<int>(ScheduleType::Daily)));
    task.intervalMinutes = object.value(QStringLiteral("intervalMinutes")).toInt(60);
    task.executionTime = QTime::fromString(
        object.value(QStringLiteral("executionTime")).toString(), QStringLiteral("HH:mm:ss"));
    if (!task.executionTime.isValid()) {
        task.executionTime = QTime(2, 0);
    }
    task.weekdays.clear();
    for (const QJsonValue &value : object.value(QStringLiteral("weekdays")).toArray()) {
        task.weekdays.append(value.toInt());
    }
    task.maxVersions = object.value(QStringLiteral("maxVersions")).toInt(10);
    task.lastRun = dateTimeFromJson(object.value(QStringLiteral("lastRun")));
    task.nextRun = dateTimeFromJson(object.value(QStringLiteral("nextRun")));
    task.lastStatus = object.value(QStringLiteral("lastStatus")).toString();
    task.emailNotification = emailNotificationFromJson(
        object.value(QStringLiteral("emailNotification")).toObject());
    return task;
}

QJsonObject realtimeTaskToJson(const RealtimeBackupTask &task)
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), task.id);
    object.insert(QStringLiteral("name"), task.name);
    object.insert(QStringLiteral("enabled"), task.enabled);
    object.insert(QStringLiteral("backupConfig"), backupConfigToJson(task.backupConfig));
    object.insert(QStringLiteral("debounceSeconds"), task.debounceSeconds);
    object.insert(QStringLiteral("cooldownSeconds"), task.cooldownSeconds);
    object.insert(QStringLiteral("maxVersions"), task.maxVersions);
    object.insert(QStringLiteral("lastRun"), dateTimeToJson(task.lastRun));
    object.insert(QStringLiteral("lastStatus"), task.lastStatus);
    object.insert(QStringLiteral("retryPending"), task.retryPending);
    object.insert(QStringLiteral("retryAttempt"), task.retryAttempt);
    object.insert(QStringLiteral("nextRetry"), dateTimeToJson(task.nextRetry));
    return object;
}

RealtimeBackupTask realtimeTaskFromJson(const QJsonObject &object)
{
    RealtimeBackupTask task;
    task.id = object.value(QStringLiteral("id")).toString();
    task.name = object.value(QStringLiteral("name")).toString();
    task.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    task.backupConfig = backupConfigFromJson(object.value(QStringLiteral("backupConfig")).toObject());
    task.debounceSeconds = object.value(QStringLiteral("debounceSeconds")).toInt(3);
    task.cooldownSeconds = object.value(QStringLiteral("cooldownSeconds")).toInt(60);
    task.maxVersions = object.value(QStringLiteral("maxVersions")).toInt(10);
    task.lastRun = dateTimeFromJson(object.value(QStringLiteral("lastRun")));
    task.lastStatus = object.value(QStringLiteral("lastStatus")).toString();
    task.retryPending = object.value(QStringLiteral("retryPending")).toBool(false);
    task.retryAttempt = object.value(QStringLiteral("retryAttempt")).toInt(0);
    task.nextRetry = dateTimeFromJson(object.value(QStringLiteral("nextRetry")));
    return task;
}

} // namespace

AutomationConfigStore::AutomationConfigStore(QString filePath)
    : filePath_(std::move(filePath))
{
    if (filePath_.isEmpty()) {
        const QString configDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        filePath_ = QDir(configDir).filePath(QStringLiteral("automation.json"));
    }
}

QString AutomationConfigStore::filePath() const
{
    return filePath_;
}

bool AutomationConfigStore::load(QList<ScheduledBackupTask> *scheduledTasks,
                                  QList<RealtimeBackupTask> *realtimeTasks,
                                  EmailServerSettings *emailSettings,
                                  QString *errorMessage) const
{
    if (scheduledTasks == nullptr || realtimeTasks == nullptr || emailSettings == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("自动备份配置输出参数无效。");
        }
        return false;
    }

    scheduledTasks->clear();
    realtimeTasks->clear();
    *emailSettings = {};
    QFile file(filePath_);
    if (!file.exists()) {
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法读取自动备份配置：%1").arg(file.errorString());
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("自动备份配置格式损坏：%1").arg(parseError.errorString());
        }
        return false;
    }

    const QJsonObject root = document.object();
    const int version = root.value(QStringLiteral("version")).toInt();
    if (version < kOldestSupportedConfigVersion || version > kConfigVersion) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("不支持的自动备份配置版本。");
        }
        return false;
    }

    if (version >= 2) {
        *emailSettings = emailSettingsFromJson(
            root.value(QStringLiteral("emailSettings")).toObject());
    }

    for (const QJsonValue &value : root.value(QStringLiteral("scheduledTasks")).toArray()) {
        if (value.isObject()) {
            scheduledTasks->append(scheduledTaskFromJson(value.toObject()));
        }
    }
    for (const QJsonValue &value : root.value(QStringLiteral("realtimeTasks")).toArray()) {
        if (value.isObject()) {
            realtimeTasks->append(realtimeTaskFromJson(value.toObject()));
        }
    }
    return true;
}

bool AutomationConfigStore::save(const QList<ScheduledBackupTask> &scheduledTasks,
                                  const QList<RealtimeBackupTask> &realtimeTasks,
                                  const EmailServerSettings &emailSettings,
                                  QString *errorMessage) const
{
    const QFileInfo fileInfo(filePath_);
    if (!QDir().mkpath(fileInfo.absolutePath())) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法创建自动备份配置目录：%1").arg(fileInfo.absolutePath());
        }
        return false;
    }

    QJsonArray scheduledArray;
    for (const ScheduledBackupTask &task : scheduledTasks) {
        scheduledArray.append(scheduledTaskToJson(task));
    }
    QJsonArray realtimeArray;
    for (const RealtimeBackupTask &task : realtimeTasks) {
        realtimeArray.append(realtimeTaskToJson(task));
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), kConfigVersion);
    root.insert(QStringLiteral("scheduledTasks"), scheduledArray);
    root.insert(QStringLiteral("realtimeTasks"), realtimeArray);
    root.insert(QStringLiteral("emailSettings"), emailSettingsToJson(emailSettings));

    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    QSaveFile file(filePath_);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法写入自动备份配置：%1").arg(file.errorString());
        }
        return false;
    }
    if (file.write(data) != data.size() || !file.commit()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("提交自动备份配置失败：%1").arg(file.errorString());
        }
        return false;
    }
    return true;
}

} // namespace backup
