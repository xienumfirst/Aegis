#include "TestUtils.h"

#include "core/BackupEngine.h"
#include "core/BackupManifest.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace testutil;

class BackupEngineDirectoryTest : public QObject
{
    Q_OBJECT

private slots:
    void preservesTreeAndManifest();
    void backsUpAndRestoresSingleFile();
    void backsUpWindowsShortcutAsRegularFile();
    void restoresFileSymbolicLinkToRestoredTarget();
    void restoresDirectorySymbolicLinkToRestoredTarget();
    void directorySymbolicLinkSourceScansTargetContents();
    void externalFileSymbolicLinkKeepsOriginalTarget();
    void filterKeepsLinkExternalWhenTargetExcluded();
    void hardLinksPreserveRestoredRelationship();
    void restoreUsesMatchingSkippedHardLinkSource();
    void restoreRejectsMismatchedSkippedHardLinkSource();
    void restoreSkipsExistingHardLinkTarget();
    void restoreSkipsExistingSymbolicLinkTarget();
    void singleHardLinkPathRestoresAsRegularFile();
    void symbolicLinkToHardLinkTargetRestoresToRestoredHardLink();
    void preservesEmptyDirectoryWithoutFilters();
    void filterKeepsOnlyMatchingFilesAndRequiredDirectories();
    void filterNoMatchesCreatesEmptyBackup();
    void rejectsMissingSource();
    void rejectsTargetInsideSource();
    void progressCallbackReportsStartAndFinish();
};

void BackupEngineDirectoryTest::preservesTreeAndManifest()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("nested"));
    writeFile(QDir(sourceDir).filePath("hello.txt"), "hello backup");
    QByteArray binaryData;
    binaryData.append(char(0));
    binaryData.append(char(1));
    binaryData.append("data");
    writeFile(QDir(sourceDir).filePath("nested/data.bin"), binaryData);

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 2);
    QCOMPARE(backupResult.processedDirectories, 1);
    QCOMPARE(backupResult.processedBytes, qint64(18));

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(sorted(filePaths(manifest)), QStringList({"hello.txt", "nested/data.bin"}));
    QCOMPARE(directoryPaths(manifest), QStringList({"nested"}));
    QCOMPARE(manifest.sourcePath(), QFileInfo(sourceDir).canonicalFilePath());

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 2);
    QCOMPARE(readFile(QDir(restoreDir).filePath("hello.txt")), QByteArray("hello backup"));
    QCOMPARE(readFile(QDir(restoreDir).filePath("nested/data.bin")), binaryData);
}

void BackupEngineDirectoryTest::backsUpAndRestoresSingleFile()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceFile = QDir(tempDir.path()).filePath("note.txt");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    writeFile(sourceFile, "single file");

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceFile, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedDirectories, 0);
    QCOMPARE(filePaths(loadManifest(backupResult.outputPath)), QStringList({"note.txt"}));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(readFile(QDir(restoreDir).filePath("note.txt")), QByteArray("single file"));
}

void BackupEngineDirectoryTest::backsUpWindowsShortcutAsRegularFile()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceFile = QDir(tempDir.path()).filePath("demo.lnk");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    writeFile(sourceFile, QByteArray("shortcut-bytes"));

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceFile, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedLinks, 0);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList({"demo.lnk"}));
    QVERIFY(manifest.links().isEmpty());

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(readFile(QDir(restoreDir).filePath("demo.lnk")), QByteArray("shortcut-bytes"));
}

void BackupEngineDirectoryTest::restoresFileSymbolicLinkToRestoredTarget()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(sourceDir);
    const QString targetFile = QDir(sourceDir).filePath("target.txt");
    const QString linkFile = QDir(sourceDir).filePath("link.txt");
    writeFile(targetFile, "target-data");

    QString error;
    if (!createTestSymlink(targetFile, linkFile, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedLinks, 1);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList({"target.txt"}));
    QCOMPARE(linkPaths(manifest), QStringList({"link.txt"}));
    QCOMPARE(QDir::fromNativeSeparators(manifest.links().first().targetPath),
             QDir::fromNativeSeparators(targetFile));
    QCOMPARE(manifest.links().first().internalTargetRelativePath, QStringLiteral("target.txt"));
    QCOMPARE(manifest.links().first().targetIsDirectory, false);
    QVERIFY(!QFileInfo::exists(backupFilePath(backupResult.outputPath, "link.txt")));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));

    const QString restoredLink = QDir(restoreDir).filePath("link.txt");
    QVERIFY(QFileInfo(restoredLink).isSymLink());
    QCOMPARE(QDir::fromNativeSeparators(readSymlinkTarget(restoredLink)),
             QDir::fromNativeSeparators(QDir(restoreDir).filePath("target.txt")));
}

void BackupEngineDirectoryTest::restoresDirectorySymbolicLinkToRestoredTarget()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString realDir = QDir(sourceDir).filePath("real_dir");
    const QString linkDir = QDir(sourceDir).filePath("linked_dir");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(realDir);
    writeFile(QDir(realDir).filePath("inside.txt"), "inside");

    QString error;
    if (!createTestSymlink(realDir, linkDir, true, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建目录符号链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedLinks, 1);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(linkPaths(manifest), QStringList({"linked_dir"}));
    QCOMPARE(manifest.links().first().internalTargetRelativePath, QStringLiteral("real_dir"));
    QCOMPARE(manifest.links().first().targetIsDirectory, true);

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));

    const QString restoredLink = QDir(restoreDir).filePath("linked_dir");
    QVERIFY(QFileInfo(restoredLink).isSymLink());
    QCOMPARE(QDir::fromNativeSeparators(readSymlinkTarget(restoredLink)),
             QDir::fromNativeSeparators(QDir(restoreDir).filePath("real_dir")));
}

void BackupEngineDirectoryTest::directorySymbolicLinkSourceScansTargetContents()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString targetSourceDir = QDir(tempDir.path()).filePath("target_source");
    const QString linkedSourceDir = QDir(tempDir.path()).filePath("linked_source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString targetFile = QDir(targetSourceDir).filePath("data.txt");
    const QString innerLink = QDir(targetSourceDir).filePath("data_link.txt");
    makeDir(targetSourceDir);
    writeFile(targetFile, "target-data");

    QString error;
    if (!createTestSymlink(targetFile, innerLink, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }
    if (!createTestSymlink(targetSourceDir, linkedSourceDir, true, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建目录符号链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(linkedSourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedDirectories, 0);
    QCOMPARE(backupResult.processedLinks, 1);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList({"data.txt"}));
    QCOMPARE(linkPaths(manifest), QStringList({"data_link.txt"}));
    QCOMPARE(QDir::fromNativeSeparators(manifest.sourcePath()),
             QDir::fromNativeSeparators(QFileInfo(linkedSourceDir).absoluteFilePath()));
    QCOMPARE(QDir::fromNativeSeparators(manifest.links().first().targetPath),
             QDir::fromNativeSeparators(targetFile));
    QCOMPARE(manifest.links().first().internalTargetRelativePath, QStringLiteral("data.txt"));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(readFile(QDir(restoreDir).filePath("data.txt")), QByteArray("target-data"));

    const QString restoredLink = QDir(restoreDir).filePath("data_link.txt");
    QVERIFY(QFileInfo(restoredLink).isSymLink());
    QCOMPARE(QDir::fromNativeSeparators(readSymlinkTarget(restoredLink)),
             QDir::fromNativeSeparators(QDir(restoreDir).filePath("data.txt")));
}

void BackupEngineDirectoryTest::externalFileSymbolicLinkKeepsOriginalTarget()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString externalDir = QDir(tempDir.path()).filePath("external");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString externalTarget = QDir(externalDir).filePath("outside.txt");
    const QString linkFile = QDir(sourceDir).filePath("link.txt");
    makeDir(sourceDir);
    writeFile(externalTarget, "external-data");

    QString error;
    if (!createTestSymlink(externalTarget, linkFile, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 0);
    QCOMPARE(backupResult.processedLinks, 1);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(linkPaths(manifest), QStringList({"link.txt"}));
    QCOMPARE(QDir::fromNativeSeparators(manifest.links().first().targetPath),
             QDir::fromNativeSeparators(externalTarget));
    QVERIFY(manifest.links().first().internalTargetRelativePath.isEmpty());

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));

    const QString restoredLink = QDir(restoreDir).filePath("link.txt");
    QVERIFY(QFileInfo(restoredLink).isSymLink());
    QCOMPARE(QDir::fromNativeSeparators(readSymlinkTarget(restoredLink)),
             QDir::fromNativeSeparators(externalTarget));
}

void BackupEngineDirectoryTest::filterKeepsLinkExternalWhenTargetExcluded()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString targetFile = QDir(sourceDir).filePath("target.bin");
    const QString linkFile = QDir(sourceDir).filePath("link.txt");
    makeDir(sourceDir);
    writeFile(targetFile, "filtered-out");

    QString error;
    if (!createTestSymlink(targetFile, linkFile, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.filter.extensions = {"*.txt"};

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 0);
    QCOMPARE(backupResult.processedLinks, 1);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList());
    QCOMPARE(linkPaths(manifest), QStringList({"link.txt"}));
    QVERIFY(manifest.links().first().internalTargetRelativePath.isEmpty());

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));

    const QString restoredLink = QDir(restoreDir).filePath("link.txt");
    QVERIFY(QFileInfo(restoredLink).isSymLink());
    QCOMPARE(QDir::fromNativeSeparators(readSymlinkTarget(restoredLink)),
             QDir::fromNativeSeparators(targetFile));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("target.bin")));
}

void BackupEngineDirectoryTest::hardLinksPreserveRestoredRelationship()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString originalFile = QDir(sourceDir).filePath("a.txt");
    const QString hardLinkFile = QDir(sourceDir).filePath("b.txt");
    makeDir(sourceDir);
    writeFile(originalFile, "shared-data");

    QString error;
    if (!createTestHardLink(originalFile, hardLinkFile, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建硬链接：%1").arg(error)));
    }
    QVERIFY(sameFileIdentity(originalFile, hardLinkFile));

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedHardLinks, 1);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList({"a.txt"}));
    QCOMPARE(hardLinkPaths(manifest), QStringList({"b.txt"}));
    QCOMPARE(manifest.hardLinks().first().sourceRelativePath, QStringLiteral("a.txt"));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 1);
    QCOMPARE(restoreResult.processedHardLinks, 1);

    const QString restoredOriginal = QDir(restoreDir).filePath("a.txt");
    const QString restoredHardLink = QDir(restoreDir).filePath("b.txt");
    QVERIFY(sameFileIdentity(restoredOriginal, restoredHardLink));
    QVERIFY(!sameFileIdentity(originalFile, restoredHardLink));

    writeFile(restoredOriginal, "changed-through-original");
    QCOMPARE(readFile(restoredHardLink), QByteArray("changed-through-original"));
}

void BackupEngineDirectoryTest::restoreUsesMatchingSkippedHardLinkSource()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString originalFile = QDir(sourceDir).filePath("a.txt");
    const QString hardLinkFile = QDir(sourceDir).filePath("b.txt");
    makeDir(sourceDir);
    writeFile(originalFile, "shared-data");

    QString error;
    if (!createTestHardLink(originalFile, hardLinkFile, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建硬链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedHardLinks, 1);

    writeFile(QDir(restoreDir).filePath("a.txt"), "shared-data");

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir, false));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 0);
    QCOMPARE(restoreResult.processedHardLinks, 1);
    QCOMPARE(restoreResult.skippedFiles, 1);

    const QString restoredOriginal = QDir(restoreDir).filePath("a.txt");
    const QString restoredHardLink = QDir(restoreDir).filePath("b.txt");
    QVERIFY(sameFileIdentity(restoredOriginal, restoredHardLink));
    QCOMPARE(readFile(restoredHardLink), QByteArray("shared-data"));
}

void BackupEngineDirectoryTest::restoreRejectsMismatchedSkippedHardLinkSource()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString originalFile = QDir(sourceDir).filePath("a.txt");
    const QString hardLinkFile = QDir(sourceDir).filePath("b.txt");
    makeDir(sourceDir);
    makeDir(QDir(sourceDir).filePath("unrelated-empty-directory"));
    writeFile(originalFile, "backup-data");

    QString error;
    if (!createTestHardLink(originalFile, hardLinkFile, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建硬链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedHardLinks, 1);
    QCOMPARE(backupResult.processedDirectories, 1);

    writeFile(QDir(restoreDir).filePath("a.txt"), "stale-data");

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir, false));
    QVERIFY(!restoreResult.success);
    QVERIFY2(restoreResult.message.contains(QStringLiteral("现有硬链接源与备份清单不一致")),
             qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedDirectories, 0);
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("b.txt")));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("unrelated-empty-directory")));
}

void BackupEngineDirectoryTest::restoreSkipsExistingHardLinkTarget()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString originalFile = QDir(sourceDir).filePath("a.txt");
    const QString hardLinkFile = QDir(sourceDir).filePath("b.txt");
    makeDir(sourceDir);
    writeFile(originalFile, "backup-data");

    QString error;
    if (!createTestHardLink(originalFile, hardLinkFile, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建硬链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedHardLinks, 1);

    writeFile(QDir(restoreDir).filePath("b.txt"), "keep-existing-target");

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir, false));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 1);
    QCOMPARE(restoreResult.processedHardLinks, 0);
    QCOMPARE(restoreResult.skippedFiles, 1);
    QCOMPARE(readFile(QDir(restoreDir).filePath("a.txt")), QByteArray("backup-data"));
    QCOMPARE(readFile(QDir(restoreDir).filePath("b.txt")), QByteArray("keep-existing-target"));
}

void BackupEngineDirectoryTest::restoreSkipsExistingSymbolicLinkTarget()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString sourceTarget = QDir(sourceDir).filePath("target.txt");
    const QString sourceLink = QDir(sourceDir).filePath("link.txt");
    writeFile(sourceTarget, "backup-target");

    QString error;
    if (!createTestSymlink(sourceTarget, sourceLink, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));

    const QString existingTarget = QDir(tempDir.path()).filePath("existing-target.txt");
    const QString existingLink = QDir(restoreDir).filePath("link.txt");
    writeFile(existingTarget, "existing-target");
    if (!createTestSymlink(existingTarget, existingLink, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建已有文件符号链接：%1").arg(error)));
    }

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath,
                                                  restoreDir,
                                                  false));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 1);
    QCOMPARE(restoreResult.processedLinks, 0);
    QCOMPARE(restoreResult.skippedFiles, 1);
    QVERIFY(QFileInfo(existingLink).isSymLink());
    QCOMPARE(QDir::fromNativeSeparators(readSymlinkTarget(existingLink)),
             QDir::fromNativeSeparators(existingTarget));
    QCOMPARE(readFile(existingLink), QByteArray("existing-target"));
}

void BackupEngineDirectoryTest::singleHardLinkPathRestoresAsRegularFile()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString originalFile = QDir(sourceDir).filePath("a.txt");
    const QString hardLinkFile = QDir(sourceDir).filePath("b.txt");
    makeDir(sourceDir);
    writeFile(originalFile, "single-selected-link");

    QString error;
    if (!createTestHardLink(originalFile, hardLinkFile, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建硬链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(hardLinkFile, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedHardLinks, 0);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList({"b.txt"}));
    QVERIFY(manifest.hardLinks().isEmpty());

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));

    const QString restoredFile = QDir(restoreDir).filePath("b.txt");
    QCOMPARE(readFile(restoredFile), QByteArray("single-selected-link"));
    QVERIFY(!sameFileIdentity(originalFile, restoredFile));
}

void BackupEngineDirectoryTest::symbolicLinkToHardLinkTargetRestoresToRestoredHardLink()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    const QString originalFile = QDir(sourceDir).filePath("a.txt");
    const QString hardLinkFile = QDir(sourceDir).filePath("b.txt");
    const QString symbolicLinkFile = QDir(sourceDir).filePath("link-to-b.txt");
    makeDir(sourceDir);
    writeFile(originalFile, "shared-through-hardlink");

    QString error;
    if (!createTestHardLink(originalFile, hardLinkFile, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建硬链接：%1").arg(error)));
    }
    if (!createTestSymlink(hardLinkFile, symbolicLinkFile, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, backupDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedHardLinks, 1);
    QCOMPARE(backupResult.processedLinks, 1);

    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList({"a.txt"}));
    QCOMPARE(hardLinkPaths(manifest), QStringList({"b.txt"}));
    QCOMPARE(linkPaths(manifest), QStringList({"link-to-b.txt"}));
    QCOMPARE(manifest.links().first().internalTargetRelativePath, QStringLiteral("b.txt"));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 1);
    QCOMPARE(restoreResult.processedHardLinks, 1);
    QCOMPARE(restoreResult.processedLinks, 1);

    const QString restoredOriginal = QDir(restoreDir).filePath("a.txt");
    const QString restoredHardLink = QDir(restoreDir).filePath("b.txt");
    const QString restoredSymbolicLink = QDir(restoreDir).filePath("link-to-b.txt");
    QVERIFY(sameFileIdentity(restoredOriginal, restoredHardLink));
    QVERIFY(QFileInfo(restoredSymbolicLink).isSymLink());
    QCOMPARE(QDir::fromNativeSeparators(readSymlinkTarget(restoredSymbolicLink)),
             QDir::fromNativeSeparators(restoredHardLink));

    writeFile(restoredOriginal, "changed-after-restore");
    QCOMPARE(readFile(restoredSymbolicLink), QByteArray("changed-after-restore"));
}

void BackupEngineDirectoryTest::preservesEmptyDirectoryWithoutFilters()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("empty/child"));

    backup::BackupEngine engine;
    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceDir, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 0);
    QCOMPARE(backupResult.processedDirectories, 2);

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QVERIFY(QFileInfo(QDir(restoreDir).filePath("empty")).isDir());
    QVERIFY(QFileInfo(QDir(restoreDir).filePath("empty/child")).isDir());
}

void BackupEngineDirectoryTest::filterKeepsOnlyMatchingFilesAndRequiredDirectories()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("docs/pdf"));
    makeDir(QDir(sourceDir).filePath("docs/text"));
    makeDir(QDir(sourceDir).filePath("empty/child"));
    writeFile(QDir(sourceDir).filePath("docs/pdf/Report.PDF"), QByteArray(24, 'p'));
    writeFile(QDir(sourceDir).filePath("docs/text/report.txt"), QByteArray(24, 't'));
    writeFile(QDir(sourceDir).filePath("root.pdf"), QByteArray(4, 'r'));

    backup::BackupConfig config = makeBackupConfig(sourceDir, targetDir);
    config.filter.extensions = {"*.pdf"};
    config.filter.nameKeyword = "report";
    config.filter.minSizeBytes = 10;
    config.filter.maxSizeBytes = 30;

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedDirectories, 2);
    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QCOMPARE(filePaths(manifest), QStringList({"docs/pdf/Report.PDF"}));
    QCOMPARE(sorted(directoryPaths(manifest)), QStringList({"docs", "docs/pdf"}));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QVERIFY(QFileInfo::exists(QDir(restoreDir).filePath("docs/pdf/Report.PDF")));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("docs/text")));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("empty")));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("root.pdf")));
}

void BackupEngineDirectoryTest::filterNoMatchesCreatesEmptyBackup()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("empty"));
    writeFile(QDir(sourceDir).filePath("readme.txt"), "not selected");

    backup::BackupConfig config = makeBackupConfig(sourceDir, targetDir);
    config.filter.extensions = {"pdf"};

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 0);
    QCOMPARE(backupResult.processedDirectories, 0);
    const backup::BackupManifest manifest = loadManifest(backupResult.outputPath);
    QVERIFY(manifest.files().isEmpty());
    QVERIFY(manifest.directories().isEmpty());

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("empty")));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("readme.txt")));
}

void BackupEngineDirectoryTest::rejectsMissingSource()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    backup::BackupEngine engine;
    const backup::OperationResult result = engine.backupDirectory(
        makeBackupConfig(QDir(tempDir.path()).filePath("missing"), QDir(tempDir.path()).filePath("backup")));
    QVERIFY(!result.success);
    QVERIFY(result.outputPath.isEmpty());
}

void BackupEngineDirectoryTest::rejectsTargetInsideSource()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(sourceDir).filePath("backup");
    makeDir(sourceDir);

    backup::BackupEngine engine;
    const backup::OperationResult result = engine.backupDirectory(makeBackupConfig(sourceDir, targetDir));
    QVERIFY(!result.success);
    QVERIFY(result.outputPath.isEmpty());
}

void BackupEngineDirectoryTest::progressCallbackReportsStartAndFinish()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceFile = QDir(tempDir.path()).filePath("source.txt");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    writeFile(sourceFile, "progress");

    QList<int> progressValues;
    backup::BackupEngine engine;
    engine.setProgressCallback([&progressValues](int percent) {
        progressValues.append(percent);
    });

    const backup::OperationResult backupResult =
        engine.backupDirectory(makeBackupConfig(sourceFile, targetDir));
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QVERIFY(!progressValues.isEmpty());
    QCOMPARE(progressValues.first(), 0);
    QCOMPARE(progressValues.last(), 100);
    bool hasIntermediateProgress = false;
    int previousValue = progressValues.first();
    for (int value : progressValues) {
        QVERIFY(value >= 0);
        QVERIFY(value <= 100);
        QVERIFY(value >= previousValue);
        if (value > 0 && value < 100) {
            hasIntermediateProgress = true;
        }
        previousValue = value;
    }
    QVERIFY(hasIntermediateProgress);
}

QTEST_MAIN(BackupEngineDirectoryTest)

#include "BackupEngineDirectoryTest.moc"
