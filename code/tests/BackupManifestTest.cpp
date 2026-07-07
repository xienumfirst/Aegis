#include "TestUtils.h"

#include "core/BackupManifest.h"

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace testutil;

class BackupManifestTest : public QObject
{
    Q_OBJECT

private slots:
    void roundTrip();
    void loadsLinkWithoutInternalTargetAsExternal();
    void loadsLegacySourceDir();
    void rejectsMalformedJson();
};

void BackupManifestTest::roundTrip()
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

void BackupManifestTest::loadsLinkWithoutInternalTargetAsExternal()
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

void BackupManifestTest::loadsLegacySourceDir()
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

void BackupManifestTest::rejectsMalformedJson()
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

QTEST_MAIN(BackupManifestTest)

#include "BackupManifestTest.moc"
