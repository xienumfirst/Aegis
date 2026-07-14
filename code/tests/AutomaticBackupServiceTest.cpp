#include <QtTest>

#include "service/AutomaticBackupService.h"
#include "service/BackupManager.h"
#include "service/BackupRetentionManager.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTimeZone>

class AutomaticBackupServiceTest : public QObject
{
    Q_OBJECT

private slots:
    void calculatesIntervalDailyAndWeeklySchedules();
    void offlineTasksCanBeSavedWithoutRepeatedConfigWrites();
    void overdueScheduledTaskRunsOnceOnStartup();
    void realtimeChangeCreatesBackupAfterDebounce();
    void realtimeSourceChangeMovesWatcher();
    void realtimeFailureRetriesAfterTargetRecovers();
};

void AutomaticBackupServiceTest::calculatesIntervalDailyAndWeeklySchedules()
{
    const QDateTime reference(QDate(2026, 7, 10), QTime(13, 30), QTimeZone::UTC);

    backup::ScheduledBackupTask interval;
    interval.scheduleType = backup::ScheduleType::Interval;
    interval.intervalMinutes = 45;
    QCOMPARE(backup::AutomaticBackupService::calculateNextRun(interval, reference),
             reference.addSecs(45 * 60));

    backup::ScheduledBackupTask daily;
    daily.scheduleType = backup::ScheduleType::Daily;
    daily.executionTime = QTime(12, 0);
    QCOMPARE(backup::AutomaticBackupService::calculateNextRun(daily, reference),
             QDateTime(QDate(2026, 7, 11), QTime(12, 0), QTimeZone::UTC));
    daily.executionTime = QTime(14, 0);
    QCOMPARE(backup::AutomaticBackupService::calculateNextRun(daily, reference),
             QDateTime(QDate(2026, 7, 10), QTime(14, 0), QTimeZone::UTC));

    backup::ScheduledBackupTask weekly;
    weekly.scheduleType = backup::ScheduleType::Weekly;
    weekly.executionTime = QTime(9, 0);
    weekly.weekdays = {1, 3};
    QCOMPARE(backup::AutomaticBackupService::calculateNextRun(weekly, reference),
             QDateTime(QDate(2026, 7, 13), QTime(9, 0), QTimeZone::UTC));
}

void AutomaticBackupServiceTest::offlineTasksCanBeSavedWithoutRepeatedConfigWrites()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString configPath = temporaryDir.filePath(QStringLiteral("offline-automation.json"));

    backup::BackupManager manager;
    backup::AutomaticBackupService service(&manager, configPath);
    backup::ScheduledBackupTask task;
    task.name = QStringLiteral("offline-source");
    task.enabled = false;
    task.backupConfig.sourcePath = temporaryDir.filePath(QStringLiteral("missing-source"));
    task.backupConfig.targetRootDir = temporaryDir.filePath(QStringLiteral("target"));
    task.scheduleType = backup::ScheduleType::Interval;
    task.intervalMinutes = 30;

    QString errorMessage;
    const QString taskId = service.saveScheduledTask(task, &errorMessage);
    QVERIFY2(!taskId.isEmpty(), qPrintable(errorMessage));
    service.start();
    QCOMPARE(service.taskState(taskId), backup::AutomaticTaskState::Disabled);

    task = service.scheduledTasks().constFirst();
    task.enabled = true;
    QVERIFY2(!service.saveScheduledTask(task, &errorMessage).isEmpty(),
             qPrintable(errorMessage));
    QCOMPARE(service.taskState(taskId), backup::AutomaticTaskState::WaitingForSource);
    QVERIFY(service.taskStatus(taskId).contains(
        QStringLiteral("等待备份源恢复（每 15 秒自动检查）")));

    const QDateTime modifiedBefore = QFileInfo(configPath).lastModified();
    QTest::qWait(16000);
    QCOMPARE(QFileInfo(configPath).lastModified(), modifiedBefore);
    service.stop();
}

void AutomaticBackupServiceTest::overdueScheduledTaskRunsOnceOnStartup()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString sourceDir = temporaryDir.filePath(QStringLiteral("scheduled-source"));
    const QString targetDir = temporaryDir.filePath(QStringLiteral("scheduled-target"));
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(targetDir));
    QFile sourceFile(QDir(sourceDir).filePath(QStringLiteral("scheduled.txt")));
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    QCOMPARE(sourceFile.write("scheduled"), qint64(9));
    sourceFile.close();

    backup::BackupManager manager;
    backup::AutomaticBackupService service(
        &manager, temporaryDir.filePath(QStringLiteral("scheduled-automation.json")));
    backup::ScheduledBackupTask task;
    task.name = QStringLiteral("overdue-test");
    task.enabled = true;
    task.backupConfig.sourcePath = sourceDir;
    task.backupConfig.targetRootDir = targetDir;
    task.backupConfig.outputMode = backup::BackupConfig::OutputMode::Directory;
    task.scheduleType = backup::ScheduleType::Interval;
    task.intervalMinutes = 60;
    task.nextRun = QDateTime::currentDateTime().addSecs(-60);
    task.maxVersions = 2;
    task.emailNotification.enabled = true;
    task.emailNotification.recipientAddress = QStringLiteral("receiver@example.com");
    task.emailNotification.notifyOnSuccess = true;
    task.emailNotification.notifyOnFailure = false;

    QString errorMessage;
    const QString taskId = service.saveScheduledTask(task, &errorMessage);
    QVERIFY2(!taskId.isEmpty(), qPrintable(errorMessage));
    QSignalSpy notificationSpy(
        &service,
        &backup::AutomaticBackupService::scheduledEmailNotificationRequested);
    service.start();

    const QString managedRoot = backup::BackupRetentionManager::taskOutputRoot(targetDir, taskId);
    QTRY_VERIFY_WITH_TIMEOUT(
        QDir(managedRoot).entryList({QStringLiteral("backup_*")},
                                    QDir::Dirs | QDir::NoDotAndDotDot)
                .size()
            == 1,
        15000);
    QTRY_VERIFY_WITH_TIMEOUT(!manager.isRunning(), 10000);

    const QList<backup::ScheduledBackupTask> loadedTasks = service.scheduledTasks();
    QCOMPARE(loadedTasks.size(), 1);
    QVERIFY(loadedTasks.constFirst().lastRun.isValid());
    QVERIFY(loadedTasks.constFirst().nextRun > QDateTime::currentDateTime());
    QTRY_COMPARE_WITH_TIMEOUT(notificationSpy.count(), 1, 3000);
    QCOMPARE(notificationSpy.constFirst().at(0).toString(), taskId);
    QCOMPARE(notificationSpy.constFirst().at(1).toString(),
             QStringLiteral("receiver@example.com"));
    QCOMPARE(notificationSpy.constFirst().at(2).toBool(), true);
    service.stop();
}

void AutomaticBackupServiceTest::realtimeChangeCreatesBackupAfterDebounce()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString sourceDir = temporaryDir.filePath(QStringLiteral("source"));
    const QString targetDir = temporaryDir.filePath(QStringLiteral("target"));
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(targetDir));

    QFile sourceFile(QDir(sourceDir).filePath(QStringLiteral("document.txt")));
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    QCOMPARE(sourceFile.write("initial"), qint64(7));
    sourceFile.close();

    backup::BackupManager manager;
    backup::AutomaticBackupService service(
        &manager, temporaryDir.filePath(QStringLiteral("automation.json")));
    backup::RealtimeBackupTask task;
    task.name = QStringLiteral("realtime-test");
    task.enabled = true;
    task.backupConfig.sourcePath = sourceDir;
    task.backupConfig.targetRootDir = targetDir;
    task.backupConfig.outputMode = backup::BackupConfig::OutputMode::Directory;
    task.debounceSeconds = 1;
    task.cooldownSeconds = 0;
    task.maxVersions = 2;

    QString errorMessage;
    const QString taskId = service.saveRealtimeTask(task, &errorMessage);
    QVERIFY2(!taskId.isEmpty(), qPrintable(errorMessage));
    service.start();

    const QString managedRoot = backup::BackupRetentionManager::taskOutputRoot(targetDir, taskId);
    QTest::qWait(1500);
    QCOMPARE(QDir(managedRoot).entryList({QStringLiteral("backup_*")},
                                         QDir::Dirs | QDir::NoDotAndDotDot)
                 .size(),
             0);

    QVERIFY(sourceFile.open(QIODevice::Append));
    QCOMPARE(sourceFile.write("-changed"), qint64(8));
    sourceFile.close();

    QTRY_VERIFY_WITH_TIMEOUT(
        QDir(managedRoot).entryList({QStringLiteral("backup_*")},
                                    QDir::Dirs | QDir::NoDotAndDotDot)
                .size()
            == 1,
        20000);
    QTRY_VERIFY_WITH_TIMEOUT(!manager.isRunning(), 10000);

    const QString backupName = QDir(managedRoot)
                                   .entryList({QStringLiteral("backup_*")},
                                              QDir::Dirs | QDir::NoDotAndDotDot)
                                   .constFirst();
    QVERIFY(QFileInfo::exists(QDir(managedRoot).filePath(
        backupName + QStringLiteral("/files/document.txt"))));
    service.stop();
}

void AutomaticBackupServiceTest::realtimeSourceChangeMovesWatcher()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString firstSource = temporaryDir.filePath(QStringLiteral("source-one"));
    const QString secondSource = temporaryDir.filePath(QStringLiteral("source-two"));
    const QString targetDir = temporaryDir.filePath(QStringLiteral("target"));
    QVERIFY(QDir().mkpath(firstSource));
    QVERIFY(QDir().mkpath(secondSource));
    QVERIFY(QDir().mkpath(targetDir));

    QFile firstFile(QDir(firstSource).filePath(QStringLiteral("one.txt")));
    QVERIFY(firstFile.open(QIODevice::WriteOnly));
    firstFile.write("one");
    firstFile.close();
    QFile secondFile(QDir(secondSource).filePath(QStringLiteral("two.txt")));
    QVERIFY(secondFile.open(QIODevice::WriteOnly));
    secondFile.write("two");
    secondFile.close();

    backup::BackupManager manager;
    backup::AutomaticBackupService service(
        &manager, temporaryDir.filePath(QStringLiteral("move-watcher.json")));
    backup::RealtimeBackupTask task;
    task.name = QStringLiteral("move-watcher");
    task.backupConfig.sourcePath = firstSource;
    task.backupConfig.targetRootDir = targetDir;
    task.debounceSeconds = 1;
    task.cooldownSeconds = 0;

    QString errorMessage;
    const QString taskId = service.saveRealtimeTask(task, &errorMessage);
    QVERIFY2(!taskId.isEmpty(), qPrintable(errorMessage));
    service.start();
    QTRY_COMPARE_WITH_TIMEOUT(service.taskState(taskId),
                              backup::AutomaticTaskState::Watching,
                              3000);

    task = service.realtimeTasks().constFirst();
    task.backupConfig.sourcePath = secondSource;
    QVERIFY2(!service.saveRealtimeTask(task, &errorMessage).isEmpty(),
             qPrintable(errorMessage));
    QTRY_COMPARE_WITH_TIMEOUT(service.taskState(taskId),
                              backup::AutomaticTaskState::Watching,
                              3000);

    QVERIFY(firstFile.open(QIODevice::Append));
    firstFile.write("-old-source-change");
    firstFile.close();
    QTest::qWait(1500);
    const QString managedRoot = backup::BackupRetentionManager::taskOutputRoot(
        targetDir, taskId);
    QCOMPARE(QDir(managedRoot).entryList({QStringLiteral("backup_*")},
                                         QDir::Dirs | QDir::NoDotAndDotDot)
                 .size(),
             0);

    QVERIFY(secondFile.open(QIODevice::Append));
    secondFile.write("-new-source-change");
    secondFile.close();
    QTRY_VERIFY_WITH_TIMEOUT(
        QDir(managedRoot).entryList({QStringLiteral("backup_*")},
                                    QDir::Dirs | QDir::NoDotAndDotDot)
                .size()
            == 1,
        15000);
    QTRY_VERIFY_WITH_TIMEOUT(!manager.isRunning(), 10000);

    const QString backupName = QDir(managedRoot)
                                   .entryList({QStringLiteral("backup_*")},
                                              QDir::Dirs | QDir::NoDotAndDotDot)
                                   .constFirst();
    QVERIFY(QFileInfo::exists(QDir(managedRoot).filePath(
        backupName + QStringLiteral("/files/two.txt"))));
    QVERIFY(!QFileInfo::exists(QDir(managedRoot).filePath(
        backupName + QStringLiteral("/files/one.txt"))));
    service.stop();
}

void AutomaticBackupServiceTest::realtimeFailureRetriesAfterTargetRecovers()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString sourceDir = temporaryDir.filePath(QStringLiteral("retry-source"));
    const QString blockedTarget = temporaryDir.filePath(QStringLiteral("blocked-target"));
    QVERIFY(QDir().mkpath(sourceDir));
    QFile targetBlocker(blockedTarget);
    QVERIFY(targetBlocker.open(QIODevice::WriteOnly));
    targetBlocker.write("not-a-directory");
    targetBlocker.close();

    QFile sourceFile(QDir(sourceDir).filePath(QStringLiteral("document.txt")));
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    sourceFile.write("initial");
    sourceFile.close();

    backup::BackupManager manager;
    backup::AutomaticBackupService service(
        &manager, temporaryDir.filePath(QStringLiteral("retry-automation.json")));
    backup::RealtimeBackupTask task;
    task.name = QStringLiteral("retry-test");
    task.backupConfig.sourcePath = sourceDir;
    task.backupConfig.targetRootDir = blockedTarget;
    task.debounceSeconds = 1;
    task.cooldownSeconds = 0;

    QString errorMessage;
    const QString taskId = service.saveRealtimeTask(task, &errorMessage);
    QVERIFY2(!taskId.isEmpty(), qPrintable(errorMessage));
    service.start();
    QTest::qWait(150);

    QVERIFY(sourceFile.open(QIODevice::Append));
    sourceFile.write("-changed");
    sourceFile.close();
    QTRY_VERIFY_WITH_TIMEOUT(service.realtimeTasks().constFirst().retryPending, 5000);
    QCOMPARE(service.taskState(taskId), backup::AutomaticTaskState::RetryWaiting);

    QVERIFY(QFile::remove(blockedTarget));
    QVERIFY(QDir().mkpath(blockedTarget));
    const QString managedRoot = backup::BackupRetentionManager::taskOutputRoot(
        blockedTarget, taskId);
    QTRY_VERIFY_WITH_TIMEOUT(
        !QDir(managedRoot).entryList({QStringLiteral("backup_*")},
                                     QDir::Dirs | QDir::NoDotAndDotDot)
             .isEmpty(),
        12000);
    QTRY_VERIFY_WITH_TIMEOUT(!manager.isRunning(), 10000);
    QVERIFY(!service.realtimeTasks().constFirst().retryPending);
    service.stop();
}

QTEST_MAIN(AutomaticBackupServiceTest)
#include "AutomaticBackupServiceTest.moc"
