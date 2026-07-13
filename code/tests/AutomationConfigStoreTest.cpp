#include <QtTest>

#include "service/AutomationConfigStore.h"

#include <QFile>
#include <QTemporaryDir>

class AutomationConfigStoreTest : public QObject
{
    Q_OBJECT

private slots:
    void roundTripsAllTaskFieldsWithoutPersistingPasswords();
    void rejectsDamagedAndUnsupportedConfigurations();
};

void AutomationConfigStoreTest::roundTripsAllTaskFieldsWithoutPersistingPasswords()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString configPath = temporaryDir.filePath(QStringLiteral("automation.json"));
    backup::AutomationConfigStore store(configPath);

    backup::ScheduledBackupTask scheduled;
    scheduled.id = QStringLiteral("scheduled-1");
    scheduled.name = QStringLiteral("每日文档备份");
    scheduled.enabled = true;
    scheduled.backupConfig.sourcePath = QStringLiteral("D:/source");
    scheduled.backupConfig.targetRootDir = QStringLiteral("E:/backup");
    scheduled.backupConfig.outputMode = backup::BackupConfig::OutputMode::CompressedPackage;
    scheduled.backupConfig.compressionAlgorithm = backup::CompressionAlgorithm::Lz4;
    scheduled.backupConfig.encryptionAlgorithm = backup::EncryptionAlgorithm::Aegis256;
    scheduled.backupConfig.encryptionPassword = QByteArrayLiteral("must-not-be-written");
    scheduled.backupConfig.filter.extensions = {QStringLiteral("cpp"), QStringLiteral("h")};
    scheduled.backupConfig.filter.nameKeyword = QStringLiteral("report");
    scheduled.backupConfig.filter.minSizeBytes = 1024;
    scheduled.backupConfig.filter.maxSizeBytes = 4096;
    scheduled.scheduleType = backup::ScheduleType::Weekly;
    scheduled.executionTime = QTime(23, 15);
    scheduled.weekdays = {1, 3, 5};
    scheduled.maxVersions = 7;
    scheduled.lastRun = QDateTime::fromString(QStringLiteral("2026-07-09T23:15:00.000"), Qt::ISODateWithMs);
    scheduled.nextRun = QDateTime::fromString(QStringLiteral("2026-07-10T23:15:00.000"), Qt::ISODateWithMs);
    scheduled.lastStatus = QStringLiteral("成功");

    backup::RealtimeBackupTask realtime;
    realtime.id = QStringLiteral("realtime-1");
    realtime.name = QStringLiteral("工作目录监听");
    realtime.backupConfig.sourcePath = QStringLiteral("D:/work");
    realtime.backupConfig.targetRootDir = QStringLiteral("E:/backup");
    realtime.backupConfig.outputMode = backup::BackupConfig::OutputMode::Package;
    realtime.debounceSeconds = 8;
    realtime.cooldownSeconds = 90;
    realtime.maxVersions = 12;
    realtime.lastStatus = QStringLiteral("正在监听");
    realtime.retryPending = true;
    realtime.retryAttempt = 3;
    realtime.nextRetry = QDateTime::fromString(
        QStringLiteral("2026-07-10T10:30:00.000"), Qt::ISODateWithMs);

    QString errorMessage;
    QVERIFY2(store.save({scheduled}, {realtime}, &errorMessage), qPrintable(errorMessage));

    QFile rawFile(configPath);
    QVERIFY(rawFile.open(QIODevice::ReadOnly));
    const QByteArray rawJson = rawFile.readAll();
    QVERIFY(!rawJson.contains("must-not-be-written"));

    QList<backup::ScheduledBackupTask> loadedScheduled;
    QList<backup::RealtimeBackupTask> loadedRealtime;
    QVERIFY2(store.load(&loadedScheduled, &loadedRealtime, &errorMessage), qPrintable(errorMessage));
    QCOMPARE(loadedScheduled.size(), 1);
    QCOMPARE(loadedRealtime.size(), 1);

    const backup::ScheduledBackupTask &loaded = loadedScheduled.constFirst();
    QCOMPARE(loaded.id, scheduled.id);
    QCOMPARE(loaded.name, scheduled.name);
    QCOMPARE(static_cast<int>(loaded.backupConfig.outputMode),
             static_cast<int>(scheduled.backupConfig.outputMode));
    QCOMPARE(static_cast<int>(loaded.backupConfig.compressionAlgorithm),
             static_cast<int>(scheduled.backupConfig.compressionAlgorithm));
    QCOMPARE(static_cast<int>(loaded.backupConfig.encryptionAlgorithm),
             static_cast<int>(scheduled.backupConfig.encryptionAlgorithm));
    QVERIFY(loaded.backupConfig.encryptionPassword.isEmpty());
    QCOMPARE(loaded.backupConfig.filter.extensions, scheduled.backupConfig.filter.extensions);
    QCOMPARE(loaded.backupConfig.filter.nameKeyword, scheduled.backupConfig.filter.nameKeyword);
    QCOMPARE(loaded.backupConfig.filter.minSizeBytes, scheduled.backupConfig.filter.minSizeBytes);
    QCOMPARE(loaded.backupConfig.filter.maxSizeBytes, scheduled.backupConfig.filter.maxSizeBytes);
    QCOMPARE(static_cast<int>(loaded.scheduleType), static_cast<int>(scheduled.scheduleType));
    QCOMPARE(loaded.executionTime, scheduled.executionTime);
    QCOMPARE(loaded.weekdays, scheduled.weekdays);
    QCOMPARE(loaded.maxVersions, scheduled.maxVersions);
    QCOMPARE(loaded.lastRun, scheduled.lastRun);
    QCOMPARE(loaded.nextRun, scheduled.nextRun);

    const backup::RealtimeBackupTask &loadedRealtimeTask = loadedRealtime.constFirst();
    QCOMPARE(loadedRealtimeTask.debounceSeconds, realtime.debounceSeconds);
    QCOMPARE(loadedRealtimeTask.cooldownSeconds, realtime.cooldownSeconds);
    QCOMPARE(loadedRealtimeTask.maxVersions, realtime.maxVersions);
    QCOMPARE(loadedRealtimeTask.retryPending, realtime.retryPending);
    QCOMPARE(loadedRealtimeTask.retryAttempt, realtime.retryAttempt);
    QCOMPARE(loadedRealtimeTask.nextRetry, realtime.nextRetry);
}

void AutomationConfigStoreTest::rejectsDamagedAndUnsupportedConfigurations()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString configPath = temporaryDir.filePath(QStringLiteral("automation.json"));
    backup::AutomationConfigStore store(configPath);

    QFile file(configPath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("not-json"), qint64(8));
    file.close();

    QList<backup::ScheduledBackupTask> scheduled;
    QList<backup::RealtimeBackupTask> realtime;
    QString errorMessage;
    QVERIFY(!store.load(&scheduled, &realtime, &errorMessage));
    QVERIFY(!errorMessage.isEmpty());

    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const QByteArray unsupported = QByteArrayLiteral(
        "{\"version\":999,\"scheduledTasks\":[],\"realtimeTasks\":[]}");
    QCOMPARE(file.write(unsupported), qint64(unsupported.size()));
    file.close();
    QVERIFY(!store.load(&scheduled, &realtime, &errorMessage));
    QVERIFY(errorMessage.contains(QStringLiteral("版本")));
}

QTEST_MAIN(AutomationConfigStoreTest)
#include "AutomationConfigStoreTest.moc"
