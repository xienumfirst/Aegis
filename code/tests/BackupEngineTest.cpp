#include "core/BackupEngine.h"
#include "core/BackupManifest.h"
#include "core/FileScanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <filesystem>
#endif

namespace {

#ifndef Q_OS_WIN
std::filesystem::path toFilesystemPath(const QString &path)
{
    return std::filesystem::path(path.toStdString());
}

QString fromFilesystemPath(const std::filesystem::path &path)
{
    return QString::fromStdString(path.string());
}
#endif

#ifdef Q_OS_WIN
QString windowsErrorMessage(DWORD errorCode)
{
    wchar_t *messageBuffer = nullptr;
    const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER
                                          | FORMAT_MESSAGE_FROM_SYSTEM
                                          | FORMAT_MESSAGE_IGNORE_INSERTS,
                                      nullptr,
                                      errorCode,
                                      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                      reinterpret_cast<LPWSTR>(&messageBuffer),
                                      0,
                                      nullptr);
    QString message = size > 0
                          ? QString::fromWCharArray(messageBuffer).trimmed()
                          : QStringLiteral("Windows error %1").arg(errorCode);
    if (messageBuffer != nullptr) {
        LocalFree(messageBuffer);
    }
    return message;
}
#endif

} // namespace

class BackupEngineTest : public QObject
{
    Q_OBJECT

private slots:
    void fileScannerScansFilesAndDirectories();
    void fileScannerAppliesFilters();
    void fileScannerSeparatesSymbolicLinks();
    void fileScannerScansDirectorySymbolicLinkSourceContents();
    void fileScannerValidatesRelativePaths();

    void manifestRoundTrip();
    void manifestLoadsLinkWithoutInternalTargetAsExternal();
    void manifestLoadsLegacySourceDir();
    void manifestRejectsMalformedJson();

    void backupAndRestoreDirectoryPreservesTreeAndManifest();
    void backupAndRestoreSingleFile();
    void windowsShortcutFileIsBackedUpAsRegularFile();
    void backupAndRestoreFileSymbolicLink();
    void backupAndRestoreDirectorySymbolicLink();
    void backupDirectorySymbolicLinkSourceScansTargetContents();
    void backupAndRestoreExternalFileSymbolicLinkKeepsOriginalTarget();
    void backupWithFilterKeepsLinkExternalWhenTargetExcluded();
    void backupAndRestoreHardLinksPreservesRestoredRelationship();
    void backupSingleHardLinkPathRestoresAsRegularFile();
    void backupAndRestoreSymbolicLinkToHardLinkTarget();
    void backupAndRestoreEmptyDirectoryWithoutFilters();
    void backupWithFilterKeepsOnlyMatchingFilesAndRequiredDirectories();
    void backupWithFilterNoMatchesCreatesEmptyBackup();

    void restoreSkipsExistingFilesWhenOverwriteDisabled();
    void restoreOverwritesExistingFilesWhenEnabled();
    void restoreFailsWhenBackupFileIsCorrupted();
    void restoreFailsWhenStoredFileIsMissing();

    void backupRejectsMissingSource();
    void backupRejectsTargetInsideSource();
    void restoreRejectsMissingManifest();
    void restoreRejectsMissingFilesDirectory();
    void restoreRejectsUnsafeManifestPath();
    void restoreRejectsUnsafeInternalLinkTarget();

    void progressCallbackReportsStartAndFinish();

private:
    static backup::BackupConfig makeBackupConfig(const QString &sourcePath,
                                                 const QString &targetRootDir);
    static backup::RestoreConfig makeRestoreConfig(const QString &backupDir,
                                                   const QString &restoreDir,
                                                   bool overwriteExisting = true);
    static void makeDir(const QString &dirPath);
    static void writeFile(const QString &filePath, const QByteArray &content);
    static QByteArray readFile(const QString &filePath);
    static QStringList sorted(QStringList values);
    static QStringList filePaths(const backup::BackupManifest &manifest);
    static QStringList directoryPaths(const backup::BackupManifest &manifest);
    static QStringList linkPaths(const backup::BackupManifest &manifest);
    static QStringList hardLinkPaths(const backup::BackupManifest &manifest);
    static backup::BackupManifest loadManifest(const QString &backupDir);
    static QString backupFilePath(const QString &backupDir, const QString &relativePath);
    static bool createTestSymlink(const QString &targetPath,
                                  const QString &linkPath,
                                  bool directory,
                                  QString *errorMessage);
    static bool createTestHardLink(const QString &existingPath,
                                   const QString &hardLinkPath,
                                   QString *errorMessage);
    static bool sameFileIdentity(const QString &firstPath, const QString &secondPath);
    static QString readSymlinkTarget(const QString &linkPath);
};

void BackupEngineTest::fileScannerScansFilesAndDirectories()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    makeDir(QDir(sourceDir).filePath("nested"));
    makeDir(QDir(sourceDir).filePath("empty"));
    writeFile(QDir(sourceDir).filePath("root.txt"), "root");
    writeFile(QDir(sourceDir).filePath("nested/data.bin"), QByteArray("\x00\x01\x02", 3));

    backup::FileScanner scanner(sourceDir);
    QString error;
    const QStringList files = scanner.scanFiles(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList relativeFiles;
    for (const QString &filePath : files) {
        relativeFiles.append(scanner.relativePathFor(filePath));
    }
    QCOMPARE(sorted(relativeFiles), QStringList({"nested/data.bin", "root.txt"}));

    const QStringList directories = scanner.scanDirectories(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList relativeDirectories;
    for (const QString &dirPath : directories) {
        relativeDirectories.append(scanner.relativePathFor(dirPath));
    }
    QCOMPARE(sorted(relativeDirectories), QStringList({"empty", "nested"}));

    backup::FileScanner fileScanner(QDir(sourceDir).filePath("root.txt"));
    QCOMPARE(fileScanner.scanFiles(&error).size(), 1);
    QCOMPARE(fileScanner.scanDirectories(&error).size(), 0);
    QCOMPARE(fileScanner.relativePathFor(QDir(sourceDir).filePath("root.txt")),
             QStringLiteral("root.txt"));
}

void BackupEngineTest::fileScannerAppliesFilters()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    makeDir(sourceDir);
    writeFile(QDir(sourceDir).filePath("Report.PDF"), QByteArray(24, 'a'));
    writeFile(QDir(sourceDir).filePath("report-small.pdf"), QByteArray(3, 'b'));
    writeFile(QDir(sourceDir).filePath("notes.txt"), QByteArray(24, 'c'));

    backup::FilterConfig filter;
    filter.extensions = {"*.pdf"};
    filter.nameKeyword = "report";
    filter.minSizeBytes = 10;
    filter.maxSizeBytes = 30;

    backup::FileScanner scanner(sourceDir);
    QString error;
    const QStringList files = scanner.scanFiles(filter, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList relativeFiles;
    for (const QString &filePath : files) {
        relativeFiles.append(scanner.relativePathFor(filePath));
    }
    QCOMPARE(relativeFiles, QStringList({"Report.PDF"}));
}

void BackupEngineTest::fileScannerSeparatesSymbolicLinks()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    makeDir(sourceDir);
    const QString targetFile = QDir(sourceDir).filePath("target.txt");
    const QString linkFile = QDir(sourceDir).filePath("link.txt");
    writeFile(targetFile, "target");

    QString error;
    if (!createTestSymlink(targetFile, linkFile, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }

    backup::FileScanner scanner(sourceDir);
    const QStringList files = scanner.scanFiles(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList relativeFiles;
    for (const QString &filePath : files) {
        relativeFiles.append(scanner.relativePathFor(filePath));
    }
    QCOMPARE(relativeFiles, QStringList({"target.txt"}));

    const QStringList links = scanner.scanLinks(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList relativeLinks;
    for (const QString &linkPath : links) {
        relativeLinks.append(scanner.relativePathFor(linkPath));
    }
    QCOMPARE(relativeLinks, QStringList({"link.txt"}));
}

void BackupEngineTest::fileScannerScansDirectorySymbolicLinkSourceContents()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString targetDir = QDir(tempDir.path()).filePath("target");
    const QString linkRoot = QDir(tempDir.path()).filePath("linked_root");
    const QString targetFile = QDir(targetDir).filePath("data.txt");
    const QString innerLink = QDir(targetDir).filePath("data_link.txt");
    makeDir(targetDir);
    writeFile(targetFile, "target-data");

    QString error;
    if (!createTestSymlink(targetFile, innerLink, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }
    if (!createTestSymlink(targetDir, linkRoot, true, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建目录符号链接：%1").arg(error)));
    }

    backup::FileScanner scanner(linkRoot);
    const QStringList files = scanner.scanFiles(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList relativeFiles;
    for (const QString &filePath : files) {
        relativeFiles.append(scanner.relativePathFor(filePath));
    }
    QCOMPARE(relativeFiles, QStringList({"data.txt"}));

    const QStringList links = scanner.scanLinks(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList relativeLinks;
    for (const QString &linkPath : links) {
        relativeLinks.append(scanner.relativePathFor(linkPath));
    }
    QCOMPARE(relativeLinks, QStringList({"data_link.txt"}));
}

void BackupEngineTest::fileScannerValidatesRelativePaths()
{
    QVERIFY(backup::FileScanner::isSafeRelativePath("a/b.txt"));
    QVERIFY(backup::FileScanner::isSafeRelativePath("a/./b.txt"));
    QVERIFY(!backup::FileScanner::isSafeRelativePath(""));
    QVERIFY(!backup::FileScanner::isSafeRelativePath("."));
    QVERIFY(!backup::FileScanner::isSafeRelativePath("../escape.txt"));
    QVERIFY(!backup::FileScanner::isSafeRelativePath("safe/../../escape.txt"));
    QVERIFY(!backup::FileScanner::isSafeRelativePath(QDir::current().absoluteFilePath("x.txt")));

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString parent = QDir(tempDir.path()).filePath("parent");
    const QString child = QDir(parent).filePath("child");
    const QString sibling = QDir(tempDir.path()).filePath("parent-other");
    makeDir(child);
    makeDir(sibling);
    QVERIFY(backup::FileScanner::isPathInside(parent, child));
    QVERIFY(backup::FileScanner::isPathInside(parent, parent));
    QVERIFY(!backup::FileScanner::isPathInside(parent, sibling));
}

void BackupEngineTest::manifestRoundTrip()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    backup::BackupManifest manifest;
    manifest.setSourcePath("source-root");

    backup::DirectoryEntry directory;
    directory.relativePath = "empty";
    directory.lastModified = QDateTime::currentDateTimeUtc();
    manifest.addDirectory(directory);

    backup::LinkEntry link;
    link.relativePath = "empty/link.txt";
    link.targetPath = "../target.txt";
    link.internalTargetRelativePath = "empty/file.txt";
    link.targetIsDirectory = false;
    link.lastModified = QDateTime::currentDateTimeUtc();
    manifest.addLink(link);

    backup::HardLinkEntry hardLink;
    hardLink.relativePath = "empty/hard-link.txt";
    hardLink.sourceRelativePath = "empty/file.txt";
    hardLink.lastModified = QDateTime::currentDateTimeUtc();
    manifest.addHardLink(hardLink);

    backup::FileEntry file;
    file.relativePath = "empty/file.txt";
    file.size = 4;
    file.lastModified = QDateTime::currentDateTimeUtc();
    file.sha256 = "abcd";
    manifest.addFile(file);

    QString error;
    const QString manifestPath = QDir(tempDir.path()).filePath(backup::BackupManifest::kFileName);
    QVERIFY2(manifest.saveTo(manifestPath, &error), qPrintable(error));

    backup::BackupManifest loaded;
    QVERIFY2(backup::BackupManifest::loadFrom(manifestPath, &loaded, &error), qPrintable(error));
    QCOMPARE(loaded.sourcePath(), QStringLiteral("source-root"));
    QCOMPARE(filePaths(loaded), QStringList({"empty/file.txt"}));
    QCOMPARE(directoryPaths(loaded), QStringList({"empty"}));
    QCOMPARE(linkPaths(loaded), QStringList({"empty/link.txt"}));
    QCOMPARE(hardLinkPaths(loaded), QStringList({"empty/hard-link.txt"}));
    QCOMPARE(loaded.links().first().targetPath, QStringLiteral("../target.txt"));
    QCOMPARE(loaded.links().first().internalTargetRelativePath, QStringLiteral("empty/file.txt"));
    QCOMPARE(loaded.links().first().targetIsDirectory, false);
    QCOMPARE(loaded.hardLinks().first().sourceRelativePath, QStringLiteral("empty/file.txt"));
    QCOMPARE(loaded.files().first().size, 4);
    QCOMPARE(loaded.files().first().sha256, QStringLiteral("abcd"));
}

void BackupEngineTest::manifestLoadsLinkWithoutInternalTargetAsExternal()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QJsonObject link;
    link["relativePath"] = "link.txt";
    link["targetPath"] = "D:/outside/target.txt";
    link["targetIsDirectory"] = false;
    link["lastModified"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);

    QJsonObject root;
    root["format"] = "BackupMaster.Manifest";
    root["version"] = 1;
    root["createdAt"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    root["sourcePath"] = "source";
    root["files"] = QJsonArray();
    root["directories"] = QJsonArray();
    root["links"] = QJsonArray{link};
    root["hardLinks"] = QJsonArray();

    const QString manifestPath = QDir(tempDir.path()).filePath("manifest.json");
    writeFile(manifestPath, QJsonDocument(root).toJson());

    QString error;
    backup::BackupManifest loaded;
    QVERIFY2(backup::BackupManifest::loadFrom(manifestPath, &loaded, &error), qPrintable(error));
    QCOMPARE(linkPaths(loaded), QStringList({"link.txt"}));
    QCOMPARE(loaded.links().first().targetPath, QStringLiteral("D:/outside/target.txt"));
    QVERIFY(loaded.links().first().internalTargetRelativePath.isEmpty());
}

void BackupEngineTest::manifestLoadsLegacySourceDir()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QJsonObject root;
    root["format"] = "BackupMaster.Manifest";
    root["version"] = 1;
    root["createdAt"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    root["sourceDir"] = "legacy-source";
    root["files"] = QJsonArray();
    root["directories"] = QJsonArray();

    const QString manifestPath = QDir(tempDir.path()).filePath("manifest.json");
    writeFile(manifestPath, QJsonDocument(root).toJson());

    QString error;
    backup::BackupManifest loaded;
    QVERIFY2(backup::BackupManifest::loadFrom(manifestPath, &loaded, &error), qPrintable(error));
    QCOMPARE(loaded.sourcePath(), QStringLiteral("legacy-source"));
}

void BackupEngineTest::manifestRejectsMalformedJson()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString manifestPath = QDir(tempDir.path()).filePath("manifest.json");
    writeFile(manifestPath, "{not-json");

    QString error;
    backup::BackupManifest loaded;
    QVERIFY(!backup::BackupManifest::loadFrom(manifestPath, &loaded, &error));
    QVERIFY(!error.isEmpty());
}

void BackupEngineTest::backupAndRestoreDirectoryPreservesTreeAndManifest()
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

void BackupEngineTest::backupAndRestoreSingleFile()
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

void BackupEngineTest::windowsShortcutFileIsBackedUpAsRegularFile()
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

void BackupEngineTest::backupAndRestoreFileSymbolicLink()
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

void BackupEngineTest::backupAndRestoreDirectorySymbolicLink()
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

void BackupEngineTest::backupDirectorySymbolicLinkSourceScansTargetContents()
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

void BackupEngineTest::backupAndRestoreExternalFileSymbolicLinkKeepsOriginalTarget()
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
        QSKIP(qPrintable(QStringLiteral("褰撳墠鐜鏃犳硶鍒涘缓鏂囦欢绗﹀彿閾炬帴锛?1").arg(error)));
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

void BackupEngineTest::backupWithFilterKeepsLinkExternalWhenTargetExcluded()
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
        QSKIP(qPrintable(QStringLiteral("褰撳墠鐜鏃犳硶鍒涘缓鏂囦欢绗﹀彿閾炬帴锛?1").arg(error)));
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

void BackupEngineTest::backupAndRestoreHardLinksPreservesRestoredRelationship()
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

void BackupEngineTest::backupSingleHardLinkPathRestoresAsRegularFile()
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

void BackupEngineTest::backupAndRestoreSymbolicLinkToHardLinkTarget()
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

void BackupEngineTest::backupAndRestoreEmptyDirectoryWithoutFilters()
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

void BackupEngineTest::backupWithFilterKeepsOnlyMatchingFilesAndRequiredDirectories()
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

void BackupEngineTest::backupWithFilterNoMatchesCreatesEmptyBackup()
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

void BackupEngineTest::restoreSkipsExistingFilesWhenOverwriteDisabled()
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

void BackupEngineTest::restoreOverwritesExistingFilesWhenEnabled()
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

void BackupEngineTest::restoreFailsWhenBackupFileIsCorrupted()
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

void BackupEngineTest::restoreFailsWhenStoredFileIsMissing()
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

void BackupEngineTest::backupRejectsMissingSource()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    backup::BackupEngine engine;
    const backup::OperationResult result = engine.backupDirectory(
        makeBackupConfig(QDir(tempDir.path()).filePath("missing"), QDir(tempDir.path()).filePath("backup")));
    QVERIFY(!result.success);
    QVERIFY(result.outputPath.isEmpty());
}

void BackupEngineTest::backupRejectsTargetInsideSource()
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

void BackupEngineTest::restoreRejectsMissingManifest()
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

void BackupEngineTest::restoreRejectsMissingFilesDirectory()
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

void BackupEngineTest::restoreRejectsUnsafeManifestPath()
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

void BackupEngineTest::restoreRejectsUnsafeInternalLinkTarget()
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

void BackupEngineTest::progressCallbackReportsStartAndFinish()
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
    for (int value : progressValues) {
        QVERIFY(value >= 0);
        QVERIFY(value <= 100);
    }
}

backup::BackupConfig BackupEngineTest::makeBackupConfig(const QString &sourcePath,
                                                        const QString &targetRootDir)
{
    backup::BackupConfig config;
    config.sourcePath = sourcePath;
    config.targetRootDir = targetRootDir;
    return config;
}

backup::RestoreConfig BackupEngineTest::makeRestoreConfig(const QString &backupDir,
                                                          const QString &restoreDir,
                                                          bool overwriteExisting)
{
    backup::RestoreConfig config;
    config.backupDir = backupDir;
    config.restoreDir = restoreDir;
    config.overwriteExisting = overwriteExisting;
    return config;
}

void BackupEngineTest::makeDir(const QString &dirPath)
{
    QVERIFY2(QDir().mkpath(dirPath), qPrintable(dirPath));
}

void BackupEngineTest::writeFile(const QString &filePath, const QByteArray &content)
{
    makeDir(QFileInfo(filePath).absolutePath());
    QFile file(filePath);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(file.errorString()));
    QCOMPARE(file.write(content), static_cast<qint64>(content.size()));
}

QByteArray BackupEngineTest::readFile(const QString &filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

QStringList BackupEngineTest::sorted(QStringList values)
{
    values.sort();
    return values;
}

QStringList BackupEngineTest::filePaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::FileEntry &entry : manifest.files()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

QStringList BackupEngineTest::directoryPaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::DirectoryEntry &entry : manifest.directories()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

QStringList BackupEngineTest::linkPaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::LinkEntry &entry : manifest.links()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

QStringList BackupEngineTest::hardLinkPaths(const backup::BackupManifest &manifest)
{
    QStringList paths;
    for (const backup::HardLinkEntry &entry : manifest.hardLinks()) {
        paths.append(entry.relativePath);
    }
    return sorted(paths);
}

backup::BackupManifest BackupEngineTest::loadManifest(const QString &backupDir)
{
    backup::BackupManifest manifest;
    QString error;
    const QString manifestPath = QDir(backupDir).filePath(backup::BackupManifest::kFileName);
    const bool loaded = backup::BackupManifest::loadFrom(manifestPath, &manifest, &error);
    if (!loaded) {
        QTest::qFail(qPrintable(error), __FILE__, __LINE__);
        return {};
    }
    return manifest;
}

QString BackupEngineTest::backupFilePath(const QString &backupDir, const QString &relativePath)
{
    return QDir(QDir(backupDir).filePath("files")).filePath(relativePath);
}

bool BackupEngineTest::createTestSymlink(const QString &targetPath,
                                         const QString &linkPath,
                                         bool directory,
                                         QString *errorMessage)
{
    makeDir(QFileInfo(linkPath).absolutePath());
#ifdef Q_OS_WIN
    DWORD flags = directory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
#ifdef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
    flags |= SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
#else
    flags |= 0x2;
#endif
    const BOOLEAN created = CreateSymbolicLinkW(reinterpret_cast<LPCWSTR>(linkPath.utf16()),
                                                reinterpret_cast<LPCWSTR>(targetPath.utf16()),
                                                flags);
    if (created == 0) {
        if (errorMessage != nullptr) {
            *errorMessage = windowsErrorMessage(GetLastError());
        }
        return false;
    }
    return true;
#else
    std::error_code errorCode;
    if (directory) {
        std::filesystem::create_directory_symlink(toFilesystemPath(targetPath),
                                                  toFilesystemPath(linkPath),
                                                  errorCode);
    } else {
        std::filesystem::create_symlink(toFilesystemPath(targetPath),
                                        toFilesystemPath(linkPath),
                                        errorCode);
    }

    if (errorCode) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromStdString(errorCode.message());
        }
        return false;
    }
    return true;
#endif
}

bool BackupEngineTest::createTestHardLink(const QString &existingPath,
                                          const QString &hardLinkPath,
                                          QString *errorMessage)
{
    makeDir(QFileInfo(hardLinkPath).absolutePath());
#ifdef Q_OS_WIN
    const BOOL created = CreateHardLinkW(reinterpret_cast<LPCWSTR>(hardLinkPath.utf16()),
                                        reinterpret_cast<LPCWSTR>(existingPath.utf16()),
                                        nullptr);
    if (created == 0) {
        if (errorMessage != nullptr) {
            *errorMessage = windowsErrorMessage(GetLastError());
        }
        return false;
    }
    return true;
#else
    std::error_code errorCode;
    std::filesystem::create_hard_link(toFilesystemPath(existingPath),
                                      toFilesystemPath(hardLinkPath),
                                      errorCode);
    if (errorCode) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromStdString(errorCode.message());
        }
        return false;
    }
    return true;
#endif
}

bool BackupEngineTest::sameFileIdentity(const QString &firstPath, const QString &secondPath)
{
#ifdef Q_OS_WIN
    const auto readInformation = [](const QString &path, BY_HANDLE_FILE_INFORMATION *information) {
        const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),
                                          FILE_READ_ATTRIBUTES,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          nullptr,
                                          OPEN_EXISTING,
                                          FILE_ATTRIBUTE_NORMAL,
                                          nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return false;
        }
        const bool ok = GetFileInformationByHandle(handle, information) != 0;
        CloseHandle(handle);
        return ok;
    };

    BY_HANDLE_FILE_INFORMATION firstInformation = {};
    BY_HANDLE_FILE_INFORMATION secondInformation = {};
    if (!readInformation(firstPath, &firstInformation)
            || !readInformation(secondPath, &secondInformation)) {
        return false;
    }

    return firstInformation.dwVolumeSerialNumber == secondInformation.dwVolumeSerialNumber
           && firstInformation.nFileIndexHigh == secondInformation.nFileIndexHigh
           && firstInformation.nFileIndexLow == secondInformation.nFileIndexLow;
#else
    std::error_code errorCode;
    const bool equivalent = std::filesystem::equivalent(toFilesystemPath(firstPath),
                                                        toFilesystemPath(secondPath),
                                                        errorCode);
    return !errorCode && equivalent;
#endif
}

QString BackupEngineTest::readSymlinkTarget(const QString &linkPath)
{
#ifdef Q_OS_WIN
    return QDir::fromNativeSeparators(QFileInfo(linkPath).symLinkTarget());
#else
    std::error_code errorCode;
    const std::filesystem::path target = std::filesystem::read_symlink(
        toFilesystemPath(linkPath),
        errorCode);
    if (errorCode) {
        return {};
    }
    return QDir::fromNativeSeparators(fromFilesystemPath(target));
#endif
}

QTEST_MAIN(BackupEngineTest)

#include "BackupEngineTest.moc"
