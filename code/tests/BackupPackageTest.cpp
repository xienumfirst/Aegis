#include "TestUtils.h"

#include "core/BackupEngine.h"
#include "core/EncryptionStrategy.h"

#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace testutil;

class BackupPackageTest : public QObject
{
    Q_OBJECT

private slots:
    void preservesTree();
    void filterKeepsOnlyMatchingFiles();
    void preservesSymbolicAndHardLinks();
    void compressedPackageRoundTrip_data();
    void compressedPackageRoundTrip();
    void packageProgressReportsIntermediateValues();
    void encryptedPackageRoundTrip_data();
    void encryptedPackageRoundTrip();
    void encryptedPackageRejectsWrongPassword();
    void encryptedPackageProgressReportsIntermediateValues();
    void rejectsInvalidPackageFile();
    void rejectsTruncatedPackage();
    void rejectsPackageWithTooManyEntries();
};

void BackupPackageTest::preservesTree()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("nested/empty"));
    writeFile(QDir(sourceDir).filePath("hello.txt"), "hello qbak");
    QByteArray binaryData;
    binaryData.append(char(0));
    binaryData.append(char(1));
    binaryData.append("package");
    writeFile(QDir(sourceDir).filePath("nested/data.bin"), binaryData);

    backup::BackupConfig config = makeBackupConfig(sourceDir, targetDir);
    config.outputMode = backup::BackupConfig::OutputMode::Package;

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 2);
    QCOMPARE(backupResult.processedDirectories, 2);
    QCOMPARE(backupResult.processedLinks, 0);
    QCOMPARE(backupResult.processedHardLinks, 0);
    QVERIFY(QFileInfo(backupResult.outputPath).isFile());
    QCOMPARE(QFileInfo(backupResult.outputPath).suffix(), QStringLiteral("qbak"));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 2);
    QCOMPARE(readFile(QDir(restoreDir).filePath("hello.txt")), QByteArray("hello qbak"));
    QCOMPARE(readFile(QDir(restoreDir).filePath("nested/data.bin")), binaryData);
    QVERIFY(QFileInfo(QDir(restoreDir).filePath("nested/empty")).isDir());
}

void BackupPackageTest::filterKeepsOnlyMatchingFiles()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString targetDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("docs/pdf"));
    makeDir(QDir(sourceDir).filePath("docs/text"));
    writeFile(QDir(sourceDir).filePath("docs/pdf/Report.PDF"), QByteArray(24, 'p'));
    writeFile(QDir(sourceDir).filePath("docs/text/report.txt"), QByteArray(24, 't'));

    backup::BackupConfig config = makeBackupConfig(sourceDir, targetDir);
    config.outputMode = backup::BackupConfig::OutputMode::Package;
    config.filter.extensions = {"*.pdf"};
    config.filter.nameKeyword = "report";

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedDirectories, 2);
    QVERIFY(QFileInfo(backupResult.outputPath).isFile());

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QVERIFY(QFileInfo::exists(QDir(restoreDir).filePath("docs/pdf/Report.PDF")));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("docs/text")));
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("docs/text/report.txt")));
}

void BackupPackageTest::preservesSymbolicAndHardLinks()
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
    writeFile(originalFile, "package-shared-data");

    QString error;
    if (!createTestHardLink(originalFile, hardLinkFile, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建硬链接：%1").arg(error)));
    }
    if (!createTestSymlink(hardLinkFile, symbolicLinkFile, false, &error)) {
        QSKIP(qPrintable(QStringLiteral("当前环境无法创建文件符号链接：%1").arg(error)));
    }

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.outputMode = backup::BackupConfig::OutputMode::Package;

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 1);
    QCOMPARE(backupResult.processedHardLinks, 1);
    QCOMPARE(backupResult.processedLinks, 1);
    QVERIFY(QFileInfo(backupResult.outputPath).isFile());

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

    writeFile(restoredOriginal, "changed-after-package-restore");
    QCOMPARE(readFile(restoredHardLink), QByteArray("changed-after-package-restore"));
    QCOMPARE(readFile(restoredSymbolicLink), QByteArray("changed-after-package-restore"));
}

void BackupPackageTest::compressedPackageRoundTrip_data()
{
    QTest::addColumn<int>("algorithm");

    QTest::newRow("rle") << static_cast<int>(backup::CompressionAlgorithm::Rle);
    QTest::newRow("huffman") << static_cast<int>(backup::CompressionAlgorithm::Huffman);
    QTest::newRow("deflate") << static_cast<int>(backup::CompressionAlgorithm::Deflate);
    QTest::newRow("lz4") << static_cast<int>(backup::CompressionAlgorithm::Lz4);
}

void BackupPackageTest::compressedPackageRoundTrip()
{
    QFETCH(int, algorithm);

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("nested/empty"));
    writeFile(QDir(sourceDir).filePath("repeated.txt"), QByteArray(2048, 'x'));

    QByteArray binaryData;
    for (int value = 0; value < 256; ++value) {
        binaryData.append(static_cast<char>(value));
    }
    writeFile(QDir(sourceDir).filePath("nested/data.bin"), binaryData);

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.outputMode = backup::BackupConfig::OutputMode::CompressedPackage;
    config.compressionAlgorithm = static_cast<backup::CompressionAlgorithm>(algorithm);

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QCOMPARE(backupResult.processedFiles, 2);
    QCOMPARE(backupResult.processedDirectories, 2);
    QVERIFY(QFileInfo(backupResult.outputPath).isFile());
    QCOMPARE(QFileInfo(backupResult.outputPath).suffix(), QStringLiteral("qbakz"));

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(restoreResult.processedFiles, 2);
    QCOMPARE(readFile(QDir(restoreDir).filePath("repeated.txt")), QByteArray(2048, 'x'));
    QCOMPARE(readFile(QDir(restoreDir).filePath("nested/data.bin")), binaryData);
    QVERIFY(QFileInfo(QDir(restoreDir).filePath("nested/empty")).isDir());
}

void BackupPackageTest::packageProgressReportsIntermediateValues()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    makeDir(sourceDir);
    writeFile(QDir(sourceDir).filePath("large-ish.bin"), QByteArray(3 * 1024 * 1024, 'p'));

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.outputMode = backup::BackupConfig::OutputMode::CompressedPackage;
    config.compressionAlgorithm = backup::CompressionAlgorithm::Lz4;

    QList<int> progressValues;
    backup::BackupEngine engine;
    engine.setProgressCallback([&progressValues](int percent) {
        progressValues.append(percent);
    });

    const backup::OperationResult backupResult = engine.backupDirectory(config);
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

void BackupPackageTest::encryptedPackageRoundTrip_data()
{
    QTest::addColumn<int>("algorithm");
    for (backup::EncryptionAlgorithm algorithm :
         backup::EncryptionStrategyFactory::supportedAlgorithms()) {
        const QByteArray rowName = backup::EncryptionStrategyFactory::displayName(algorithm)
                                       .toLatin1();
        QTest::newRow(rowName.constData()) << static_cast<int>(algorithm);
    }
}

void BackupPackageTest::encryptedPackageRoundTrip()
{
    QFETCH(int, algorithm);
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(QDir(sourceDir).filePath("nested"));
    writeFile(QDir(sourceDir).filePath("hello.txt"), "encrypted package");
    writeFile(QDir(sourceDir).filePath("nested/data.bin"), QByteArray(4096, 'e'));

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.outputMode = backup::BackupConfig::OutputMode::EncryptedCompressedPackage;
    config.compressionAlgorithm = backup::CompressionAlgorithm::Lz4;
    config.encryptionAlgorithm = static_cast<backup::EncryptionAlgorithm>(algorithm);
    config.encryptionPassword = QByteArray("package-password");

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));
    QVERIFY(QFileInfo(backupResult.outputPath).isFile());
    QCOMPARE(QFileInfo(backupResult.outputPath).suffix(), QStringLiteral("qbakze"));

    backup::RestoreConfig restoreConfig =
        makeRestoreConfig(backupResult.outputPath, restoreDir);
    restoreConfig.encryptionPassword = QByteArray("package-password");
    const backup::OperationResult restoreResult = engine.restoreDirectory(restoreConfig);
    QVERIFY2(restoreResult.success, qPrintable(restoreResult.message));
    QCOMPARE(readFile(QDir(restoreDir).filePath("hello.txt")), QByteArray("encrypted package"));
    QCOMPARE(readFile(QDir(restoreDir).filePath("nested/data.bin")), QByteArray(4096, 'e'));
}

void BackupPackageTest::encryptedPackageRejectsWrongPassword()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    makeDir(sourceDir);
    writeFile(QDir(sourceDir).filePath("secret.txt"), "secret");

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.outputMode = backup::BackupConfig::OutputMode::EncryptedCompressedPackage;
    config.compressionAlgorithm = backup::CompressionAlgorithm::Lz4;
    config.encryptionPassword = QByteArray("right-password");

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));

    backup::RestoreConfig restoreConfig =
        makeRestoreConfig(backupResult.outputPath, restoreDir);
    restoreConfig.encryptionPassword = QByteArray("wrong-password");
    const backup::OperationResult restoreResult = engine.restoreDirectory(restoreConfig);
    QVERIFY(!restoreResult.success);
    QVERIFY(!QFileInfo::exists(QDir(restoreDir).filePath("secret.txt")));
}

void BackupPackageTest::encryptedPackageProgressReportsIntermediateValues()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    makeDir(sourceDir);
    writeFile(QDir(sourceDir).filePath("large-ish.bin"), QByteArray(3 * 1024 * 1024, 'p'));

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.outputMode = backup::BackupConfig::OutputMode::EncryptedCompressedPackage;
    config.compressionAlgorithm = backup::CompressionAlgorithm::Lz4;
    config.encryptionAlgorithm = backup::EncryptionAlgorithm::XChaCha20Poly1305Ietf;
    config.encryptionPassword = QByteArray("progress-password");

    QList<int> progressValues;
    backup::BackupEngine engine;
    engine.setProgressCallback([&progressValues](int percent) {
        progressValues.append(percent);
    });

    const backup::OperationResult backupResult = engine.backupDirectory(config);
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

void BackupPackageTest::rejectsInvalidPackageFile()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString packagePath = QDir(tempDir.path()).filePath("broken.qbak");
    writeFile(packagePath, "not a qbak archive");

    backup::BackupEngine engine;
    const backup::OperationResult result =
        engine.restoreDirectory(makeRestoreConfig(packagePath, QDir(tempDir.path()).filePath("restore")));
    QVERIFY(!result.success);
    QVERIFY(!QFileInfo::exists(QDir(tempDir.path()).filePath("restore/manifest.json")));
}

void BackupPackageTest::rejectsTruncatedPackage()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourceDir = QDir(tempDir.path()).filePath("source");
    const QString backupDir = QDir(tempDir.path()).filePath("backup");
    const QString restoreDir = QDir(tempDir.path()).filePath("restore");
    writeFile(QDir(sourceDir).filePath("note.txt"), "package integrity");

    backup::BackupConfig config = makeBackupConfig(sourceDir, backupDir);
    config.outputMode = backup::BackupConfig::OutputMode::Package;

    backup::BackupEngine engine;
    const backup::OperationResult backupResult = engine.backupDirectory(config);
    QVERIFY2(backupResult.success, qPrintable(backupResult.message));

    QFile packageFile(backupResult.outputPath);
    QVERIFY2(packageFile.open(QIODevice::ReadWrite), qPrintable(packageFile.errorString()));
    QVERIFY(packageFile.size() > 0);
    QVERIFY(packageFile.resize(packageFile.size() - 1));
    packageFile.close();

    const backup::OperationResult restoreResult =
        engine.restoreDirectory(makeRestoreConfig(backupResult.outputPath, restoreDir));
    QVERIFY(!restoreResult.success);
}

void BackupPackageTest::rejectsPackageWithTooManyEntries()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString packagePath = QDir(tempDir.path()).filePath("too_many.qbak");
    QFile packageFile(packagePath);
    QVERIFY2(packageFile.open(QIODevice::WriteOnly), qPrintable(packageFile.errorString()));
    QCOMPARE(packageFile.write("QBAK0001", 8), qint64(8));

    QDataStream stream(&packageFile);
    stream.setVersion(QDataStream::Qt_6_5);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint32(1) << quint32(1000001);
    QCOMPARE(stream.status(), QDataStream::Ok);
    packageFile.close();

    backup::BackupEngine engine;
    const backup::OperationResult restoreResult = engine.restoreDirectory(
        makeRestoreConfig(packagePath, QDir(tempDir.path()).filePath("restore")));
    QVERIFY(!restoreResult.success);
    QVERIFY(!QFileInfo::exists(QDir(tempDir.path()).filePath("restore")));
}

QTEST_MAIN(BackupPackageTest)

#include "BackupPackageTest.moc"
