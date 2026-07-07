#include "TestUtils.h"

#include "core/FileScanner.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace testutil;

class FileScannerTest : public QObject
{
    Q_OBJECT

private slots:
    void scansFilesAndDirectories();
    void appliesFilters();
    void separatesSymbolicLinks();
    void scansDirectorySymbolicLinkSourceContents();
    void validatesRelativePaths();
};

void FileScannerTest::scansFilesAndDirectories()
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

void FileScannerTest::appliesFilters()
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

void FileScannerTest::separatesSymbolicLinks()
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

void FileScannerTest::scansDirectorySymbolicLinkSourceContents()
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

void FileScannerTest::validatesRelativePaths()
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

QTEST_MAIN(FileScannerTest)

#include "FileScannerTest.moc"
