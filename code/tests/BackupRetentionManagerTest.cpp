#include <QtTest>

#include "service/BackupRetentionManager.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

class BackupRetentionManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void keepsNewestManagedBackupsOnly();
    void rejectsUnsafeTaskIdsAndInvalidRetentionCounts();
};

void BackupRetentionManagerTest::keepsNewestManagedBackupsOnly()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString managedRoot = backup::BackupRetentionManager::taskOutputRoot(
        temporaryDir.path(), QStringLiteral("task-1"));
    QVERIFY(!managedRoot.isEmpty());
    QVERIFY(QDir().mkpath(managedRoot));

    QVERIFY(QDir().mkpath(QDir(managedRoot).filePath(QStringLiteral("backup_001"))));
    QVERIFY(QDir().mkpath(QDir(managedRoot).filePath(QStringLiteral("backup_002"))));
    QFile package3(QDir(managedRoot).filePath(QStringLiteral("backup_003.qbakz")));
    QVERIFY(package3.open(QIODevice::WriteOnly));
    package3.write("3");
    package3.close();
    QFile package4(QDir(managedRoot).filePath(QStringLiteral("backup_004.qbak")));
    QVERIFY(package4.open(QIODevice::WriteOnly));
    package4.write("4");
    package4.close();

    QFile unrelated(QDir(managedRoot).filePath(QStringLiteral("notes.txt")));
    QVERIFY(unrelated.open(QIODevice::WriteOnly));
    unrelated.write("keep");
    unrelated.close();
    QFile similar(QDir(managedRoot).filePath(QStringLiteral("backup_005.txt")));
    QVERIFY(similar.open(QIODevice::WriteOnly));
    similar.write("keep");
    similar.close();

    QString errorMessage;
    QVERIFY2(backup::BackupRetentionManager::cleanup(managedRoot, 2, &errorMessage),
             qPrintable(errorMessage));

    QVERIFY(!QFileInfo::exists(QDir(managedRoot).filePath(QStringLiteral("backup_001"))));
    QVERIFY(!QFileInfo::exists(QDir(managedRoot).filePath(QStringLiteral("backup_002"))));
    QVERIFY(QFileInfo::exists(QDir(managedRoot).filePath(QStringLiteral("backup_003.qbakz"))));
    QVERIFY(QFileInfo::exists(QDir(managedRoot).filePath(QStringLiteral("backup_004.qbak"))));
    QVERIFY(QFileInfo::exists(unrelated.fileName()));
    QVERIFY(QFileInfo::exists(similar.fileName()));
}

void BackupRetentionManagerTest::rejectsUnsafeTaskIdsAndInvalidRetentionCounts()
{
    QVERIFY(backup::BackupRetentionManager::isValidTaskId(QStringLiteral("task_A-1")));
    QVERIFY(!backup::BackupRetentionManager::isValidTaskId(QStringLiteral("../outside")));
    QVERIFY(!backup::BackupRetentionManager::isValidTaskId(QStringLiteral("a/b")));
    QVERIFY(backup::BackupRetentionManager::taskOutputRoot(QStringLiteral("D:/backup"),
                                                           QStringLiteral("../outside"))
                .isEmpty());

    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    QString errorMessage;
    QVERIFY(!backup::BackupRetentionManager::cleanup(temporaryDir.path(), 0, &errorMessage));
    QVERIFY(!errorMessage.isEmpty());
}

QTEST_MAIN(BackupRetentionManagerTest)
#include "BackupRetentionManagerTest.moc"
