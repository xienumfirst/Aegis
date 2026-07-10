#include <QtTest>

#include "service/BackupManager.h"
#include "TestUtils.h"

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>

class BackupManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void appliesRetentionInWorkerThread();
};

void BackupManagerTest::appliesRetentionInWorkerThread()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());

    const QString sourceDir = QDir(temporaryDir.path()).filePath(QStringLiteral("source"));
    const QString managedRoot = QDir(temporaryDir.path()).filePath(QStringLiteral("managed"));
    testutil::writeFile(QDir(sourceDir).filePath(QStringLiteral("data.txt")), "backup-data");
    testutil::makeDir(QDir(managedRoot).filePath(QStringLiteral("backup_000001")));
    testutil::makeDir(QDir(managedRoot).filePath(QStringLiteral("backup_000002")));

    backup::BackupConfig config = testutil::makeBackupConfig(sourceDir, managedRoot);
    backup::BackupExecutionOptions options;
    options.retentionRoot = managedRoot;
    options.maxRetainedVersions = 1;

    backup::BackupManager manager;
    const QThread *callerThread = QThread::currentThread();
    std::atomic_bool cleanupStartedOffCallerThread{false};
    connect(&manager,
            &backup::BackupManager::logMessage,
            &manager,
            [&](const QString &, const QString &message) {
                if (message.startsWith(QStringLiteral("正在清理"))) {
                    cleanupStartedOffCallerThread.store(QThread::currentThread() != callerThread);
                }
            },
            Qt::DirectConnection);

    QSignalSpy finishedSpy(&manager, &backup::BackupManager::taskFinished);
    QVERIFY(manager.startBackup(config, QStringLiteral("retention-test"), options));
    QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!manager.isRunning(), 10000);

    const QList<QVariant> result = finishedSpy.takeFirst();
    QVERIFY(result.at(1).toBool());
    const QString outputPath = result.at(3).toString();
    QVERIFY2(QFileInfo::exists(outputPath), qPrintable(outputPath));
    QVERIFY(cleanupStartedOffCallerThread.load());

    const QFileInfoList retained = QDir(managedRoot).entryInfoList(
        QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
        QDir::Name);
    QCOMPARE(retained.size(), 1);
    QCOMPARE(retained.constFirst().absoluteFilePath(), QFileInfo(outputPath).absoluteFilePath());
}

QTEST_MAIN(BackupManagerTest)
#include "BackupManagerTest.moc"
