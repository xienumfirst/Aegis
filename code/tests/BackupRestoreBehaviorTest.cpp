#include "TestUtils.h"

#include "core/BackupEngine.h"
#include "core/BackupManifest.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace testutil;

class BackupRestoreBehaviorTest : public QObject
{
    Q_OBJECT

private slots:
    void skipsExistingFilesWhenOverwriteDisabled();
    void overwritesExistingFilesWhenEnabled();
    void failsWhenBackupFileIsCorrupted();
    void failsWhenStoredFileIsMissing();
    void rejectsMissingManifest();
    void rejectsMissingFilesDirectory();
    void rejectsUnsafeManifestPath();
    void rejectsUnsafeInternalLinkTarget();
};

void BackupRestoreBehaviorTest::skipsExistingFilesWhenOverwriteDisabled()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceFile = QDir(tempDir.path()).filePath("source.txt");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    writeFile(sourceFile, "backup version");
    writeFile(QDir(restoreDir).filePath("source.txt"), "local version");

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceFile, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir, false));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 0);
    QCOMPARE(restoreResult.skippedFiles, 1);
    QCOMPARE(readFile(QDir(restoreDir).filePath("source.txt")), QByteArray("local version"));
}

void BackupRestoreBehaviorTest::overwritesExistingFilesWhenEnabled()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceFile = QDir(tempDir.path()).filePath("source.txt");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    writeFile(sourceFile, "backup version");
    writeFile(QDir(restoreDir).filePath("source.txt"), "local version");

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceFile, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir, true));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 1);
    QCOMPARE(restoreResult.skippedFiles, 0);
    QCOMPARE(readFile(QDir(restoreDir).filePath("source.txt")), QByteArray("backup version"));
}

void BackupRestoreBehaviorTest::failsWhenBackupFileIsCorrupted()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceFile = QDir(tempDir.path()).filePath("source.txt");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    writeFile(sourceFile, "trusted bytes");

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceFile, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    writeFile(backupFilePath(backupResult.outputPath, "source.txt"), "tampered bytes");

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY(!restoreResult.success);
}

void BackupRestoreBehaviorTest::failsWhenStoredFileIsMissing()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceFile = QDir(tempDir.path()).filePath("source.txt");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    writeFile(sourceFile, "trusted bytes");

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceFile, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QVERIFY(QFile::remove(backupFilePath(backupResult.outputPath, "source.txt")));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY(!restoreResult.success);
}

void BackupRestoreBehaviorTest::rejectsMissingManifest()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    makeDir(backupDir);

    backup::BackupEngine engine;
    const backup::OperationResult result =
        engine.restoreDirectory(makeRestoreConfig(backupDir, QDir(tempDir.path()).filePath("restore")));
    QVERIFY(!result.success);
}

void BackupRestoreBehaviorTest::rejectsMissingFilesDirectory()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    makeDir(backupDir);

    backup::BackupManifest manifest;
    manifest.setSourcePath("source");
    QString error;
    QVERIFY2(manifest.saveTo(QDir(backupDir).filePath(backup::BackupManifest::kFileName), &error),
             qPrintable(error));

    backup::BackupEngine engine;
    const backup::OperationResult result =
        engine.restoreDirectory(makeRestoreConfig(backupDir, QDir(tempDir.path()).filePath("restore")));
    QVERIFY(!result.success);
}

void BackupRestoreBehaviorTest::rejectsUnsafeManifestPath()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    makeDir(QDir(backupDir).filePath("files"));

    backup::BackupManifest manifest;
    manifest.setSourcePath("source");
    backup::FileEntry file;
    file.relativePath = "../escape.txt";
    file.size = 1;
    file.lastModified = QDateTime::currentDateTimeUtc();
    file.sha256 = "not-used";
    manifest.addFile(file);

    QString error;
    QVERIFY2(manifest.saveTo(QDir(backupDir).filePath(backup::BackupManifest::kFileName), &error),
             qPrintable(error));

    backup::BackupEngine engine;
    const backup::OperationResult result =
        engine.restoreDirectory(makeRestoreConfig(backupDir, QDir(tempDir.path()).filePath("restore")));
    QVERIFY(!result.success);
    QVERIFY(!QFileInfo::exists(QDir(tempDir.path()).filePath("escape.txt")));
}

void BackupRestoreBehaviorTest::rejectsUnsafeInternalLinkTarget()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(backupDir).filePath("files"));

    backup::BackupManifest manifest;
    manifest.setSourcePath("source");
    backup::LinkEntry link;
    link.relativePath = "link.txt";
    link.targetPath = "D:/outside/target.txt";
    link.internalTargetRelativePath = "../escape.txt";
    link.targetIsDirectory = false;
    link.lastModified = QDateTime::currentDateTimeUtc();
    manifest.addLink(link);

    QString error;
    QVERIFY2(manifest.saveTo(QDir(backupDir).filePath(backup::BackupManifest::kFileName), &error),
             qPrintable(error));

    backup::BackupEngine engine;
    const backup::OperationResult result =
        engine.restoreDirectory(makeRestoreConfig(backupDir, restoreDir));
    QVERIFY(!result.success);
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("link.txt")));
    QVERIFY(!QFileInfo::exists(QDir(tempDir.path()).filePath("escape.txt")));
}

QTEST_MAIN(BackupRestoreBehaviorTest)

#include "BackupRestoreBehaviorTest.moc"
