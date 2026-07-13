#include "TestUtils.h"

#include "core/EncryptionStrategy.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace testutil;

namespace {

constexpr qint64 kMagicOffset = 0;
constexpr qint64 kVersionOffset = 8;
constexpr qint64 kAlgorithmOffset = kVersionOffset + 4;
constexpr qint64 kOpsLimitOffset = kAlgorithmOffset + 1 + 1;
constexpr qint64 kMemLimitOffset = kOpsLimitOffset + 8;
constexpr qint64 kTotalBytesOffset = kMemLimitOffset + 8;
constexpr qint64 kSaltSizeOffset = kAlgorithmOffset + 1 + 1 + 8 + 8 + 8 + 4;
constexpr qint64 kNonceSizeOffset = kSaltSizeOffset + 2;
constexpr qint64 kSaltOffset = kNonceSizeOffset + 2;
constexpr qint64 kSaltBytes = 16;
constexpr qint64 kNonceOffset = kSaltOffset + kSaltBytes;
constexpr qint64 kXChaChaNonceBytes = 24;
constexpr qint64 kFirstChunkSizeOffset = kNonceOffset + kXChaChaNonceBytes;

void addSupportedAlgorithmRows()
{
    QTest::addColumn<int>("algorithm");
    for (backup::EncryptionAlgorithm algorithm :
         backup::EncryptionStrategyFactory::supportedAlgorithms()) {
        const QByteArray rowName = backup::EncryptionStrategyFactory::displayName(algorithm)
                                       .toLatin1();
        QTest::newRow(rowName.constData()) << static_cast<int>(algorithm);
    }
}

void writeLittleEndianValue(const QString &path, qint64 offset, quint64 value, int byteCount)
{
    QFile file(path);
    QVERIFY2(file.open(QIODevice::ReadWrite), qPrintable(file.errorString()));
    QVERIFY(file.seek(offset));
    QByteArray bytes;
    for (int index = 0; index < byteCount; ++index) {
        bytes.append(static_cast<char>((value >> (index * 8)) & 0xff));
    }
    QCOMPARE(file.write(bytes), static_cast<qint64>(bytes.size()));
}

void copyAndResize(const QString &sourcePath, const QString &targetPath, qint64 size)
{
    QFile::remove(targetPath);
    QVERIFY(QFile::copy(sourcePath, targetPath));
    QFile file(targetPath);
    QVERIFY2(file.open(QIODevice::ReadWrite), qPrintable(file.errorString()));
    QVERIFY(file.resize(size));
}

void verifyDecryptFails(const QString &encryptedPath, const QString &outputPath)
{
    QFile::remove(outputPath);
    QString error;
    QVERIFY(!backup::EncryptionArchive::decryptFile(encryptedPath,
                                                   outputPath,
                                                   QByteArray("passphrase"),
                                                   &error));
    QVERIFY(!QFileInfo::exists(outputPath));
}

bool createEncryptedFixture(const QString &tempPath,
                            const QByteArray &content,
                            QString *encryptedPath,
                            backup::EncryptionAlgorithm algorithm =
                                backup::EncryptionAlgorithm::XChaCha20Poly1305Ietf)
{
    const QString sourcePath = QDir(tempPath).filePath("fixture.qbakz");
    *encryptedPath = QDir(tempPath).filePath("fixture.qbakze");
    writeFile(sourcePath, content);

    QString error;
    return backup::EncryptionArchive::encryptFile(sourcePath,
                                                  *encryptedPath,
                                                  QByteArray("passphrase"),
                                                  algorithm,
                                                  &error);
}

} // namespace

class EncryptionStrategyTest : public QObject
{
    Q_OBJECT

private slots:
    void factoryReportsAlgorithmMetadata();
    void encryptedFileRoundTrips_data();
    void encryptedFileRoundTrips();
    void emptyFileRoundTrips_data();
    void emptyFileRoundTrips();
    void wrongPasswordFails_data();
    void wrongPasswordFails();
    void tamperedCipherTextFails_data();
    void tamperedCipherTextFails();
    void headerStoresAlgorithmMetadata_data();
    void headerStoresAlgorithmMetadata();
    void damagedHeaderFieldsFail_data();
    void damagedHeaderFieldsFail();
    void authenticatedHeaderTamperingFails_data();
    void authenticatedHeaderTamperingFails();
    void unsupportedKdfParametersFail_data();
    void unsupportedKdfParametersFail();
    void oversizedCipherSizeFails();
    void truncatedEncryptedFilesFail();
    void sameInputAndPasswordProduceDifferentCipherText_data();
    void sameInputAndPasswordProduceDifferentCipherText();
};

void EncryptionStrategyTest::factoryReportsAlgorithmMetadata()
{
    const QList<backup::EncryptionAlgorithm> algorithms =
        backup::EncryptionStrategyFactory::supportedAlgorithms();
    QVERIFY(algorithms.contains(backup::EncryptionAlgorithm::XChaCha20Poly1305Ietf));

    for (backup::EncryptionAlgorithm algorithm : algorithms) {
        QString error;
        const std::unique_ptr<backup::EncryptionStrategy> strategy =
            backup::EncryptionStrategyFactory::create(algorithm, &error);
        QVERIFY2(strategy != nullptr, qPrintable(error));
        QCOMPARE(strategy->algorithm(), algorithm);
        QCOMPARE(strategy->displayName(),
                 backup::EncryptionStrategyFactory::displayName(algorithm));
        QCOMPARE(strategy->keyBytes(), qsizetype(32));
        if (algorithm == backup::EncryptionAlgorithm::Aes256Gcm) {
            QCOMPARE(strategy->macBytes(), qsizetype(16));
            QCOMPARE(strategy->nonceBytes(), qsizetype(12));
        } else if (algorithm == backup::EncryptionAlgorithm::Aegis256) {
            QCOMPARE(strategy->macBytes(), qsizetype(32));
            QCOMPARE(strategy->nonceBytes(), qsizetype(32));
        } else {
            QCOMPARE(strategy->macBytes(), qsizetype(16));
            QCOMPARE(strategy->nonceBytes(), qsizetype(24));
        }
    }

    QString aesError;
    const std::unique_ptr<backup::EncryptionStrategy> aesStrategy =
        backup::EncryptionStrategyFactory::create(backup::EncryptionAlgorithm::Aes256Gcm,
                                                  &aesError);
    QCOMPARE(aesStrategy != nullptr,
             algorithms.contains(backup::EncryptionAlgorithm::Aes256Gcm));
    if (aesStrategy == nullptr) {
        QVERIFY(!aesError.isEmpty());
    }

    QString aegisError;
    const std::unique_ptr<backup::EncryptionStrategy> aegisStrategy =
        backup::EncryptionStrategyFactory::create(backup::EncryptionAlgorithm::Aegis256,
                                                  &aegisError);
    QCOMPARE(aegisStrategy != nullptr,
             algorithms.contains(backup::EncryptionAlgorithm::Aegis256));
    if (aegisStrategy == nullptr) {
        QVERIFY(!aegisError.isEmpty());
    }
}

void EncryptionStrategyTest::encryptedFileRoundTrips_data()
{
    addSupportedAlgorithmRows();
}

void EncryptionStrategyTest::encryptedFileRoundTrips()
{
    QFETCH(int, algorithm);
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourcePath = QDir(tempDir.path()).filePath("source.qbakz");
    const QString encryptedPath = QDir(tempDir.path()).filePath("backup.qbakze");
    const QString decryptedPath = QDir(tempDir.path()).filePath("decrypted.qbakz");
    QByteArray content;
    content.append(QByteArray(1024 * 1024, 'a'));
    content.append(QByteArray(1024 * 1024, 'b'));
    content.append(QByteArray(123, 'c'));
    writeFile(sourcePath, content);

    QString error;
    QVERIFY2(backup::EncryptionArchive::encryptFile(sourcePath,
                                                    encryptedPath,
                                                    QByteArray("passphrase"),
                                                    static_cast<backup::EncryptionAlgorithm>(algorithm),
                                                    &error),
             qPrintable(error));
    QVERIFY2(backup::EncryptionArchive::decryptFile(encryptedPath,
                                                    decryptedPath,
                                                    QByteArray("passphrase"),
                                                    &error),
             qPrintable(error));
    QCOMPARE(readFile(decryptedPath), content);
}

void EncryptionStrategyTest::emptyFileRoundTrips_data()
{
    addSupportedAlgorithmRows();
}

void EncryptionStrategyTest::emptyFileRoundTrips()
{
    QFETCH(int, algorithm);
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourcePath = QDir(tempDir.path()).filePath("empty.qbakz");
    const QString encryptedPath = QDir(tempDir.path()).filePath("empty.qbakze");
    const QString decryptedPath = QDir(tempDir.path()).filePath("decrypted-empty.qbakz");
    writeFile(sourcePath, {});

    QString error;
    QVERIFY2(backup::EncryptionArchive::encryptFile(sourcePath,
                                                    encryptedPath,
                                                    QByteArray("passphrase"),
                                                    static_cast<backup::EncryptionAlgorithm>(algorithm),
                                                    &error),
             qPrintable(error));
    QVERIFY2(backup::EncryptionArchive::decryptFile(encryptedPath,
                                                    decryptedPath,
                                                    QByteArray("passphrase"),
                                                    &error),
             qPrintable(error));
    QCOMPARE(readFile(decryptedPath), QByteArray());
}

void EncryptionStrategyTest::wrongPasswordFails_data()
{
    addSupportedAlgorithmRows();
}

void EncryptionStrategyTest::wrongPasswordFails()
{
    QFETCH(int, algorithm);
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourcePath = QDir(tempDir.path()).filePath("source.qbakz");
    const QString encryptedPath = QDir(tempDir.path()).filePath("backup.qbakze");
    const QString decryptedPath = QDir(tempDir.path()).filePath("wrong.qbakz");
    writeFile(sourcePath, QByteArray(4096, 'x'));

    QString error;
    QVERIFY2(backup::EncryptionArchive::encryptFile(sourcePath,
                                                    encryptedPath,
                                                    QByteArray("right-password"),
                                                    static_cast<backup::EncryptionAlgorithm>(algorithm),
                                                    &error),
             qPrintable(error));
    QVERIFY(!backup::EncryptionArchive::decryptFile(encryptedPath,
                                                   decryptedPath,
                                                   QByteArray("wrong-password"),
                                                   &error));
    QVERIFY(!QFileInfo::exists(decryptedPath));
}

void EncryptionStrategyTest::tamperedCipherTextFails_data()
{
    addSupportedAlgorithmRows();
}

void EncryptionStrategyTest::tamperedCipherTextFails()
{
    QFETCH(int, algorithm);
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourcePath = QDir(tempDir.path()).filePath("source.qbakz");
    const QString encryptedPath = QDir(tempDir.path()).filePath("backup.qbakze");
    const QString decryptedPath = QDir(tempDir.path()).filePath("tampered.qbakz");
    writeFile(sourcePath, QByteArray(2048, 't'));

    QString error;
    QVERIFY2(backup::EncryptionArchive::encryptFile(sourcePath,
                                                    encryptedPath,
                                                    QByteArray("passphrase"),
                                                    static_cast<backup::EncryptionAlgorithm>(algorithm),
                                                    &error),
             qPrintable(error));

    QFile encryptedFile(encryptedPath);
    QVERIFY2(encryptedFile.open(QIODevice::ReadWrite), qPrintable(encryptedFile.errorString()));
    QVERIFY(encryptedFile.size() > 32);
    QVERIFY(encryptedFile.seek(encryptedFile.size() - 17));
    char byte = 0;
    QCOMPARE(encryptedFile.read(&byte, 1), qint64(1));
    QVERIFY(encryptedFile.seek(encryptedFile.pos() - 1));
    byte = static_cast<char>(byte ^ 0x01);
    QCOMPARE(encryptedFile.write(&byte, 1), qint64(1));
    encryptedFile.close();

    QVERIFY(!backup::EncryptionArchive::decryptFile(encryptedPath,
                                                   decryptedPath,
                                                   QByteArray("passphrase"),
                                                   &error));
    QVERIFY(!QFileInfo::exists(decryptedPath));
}

void EncryptionStrategyTest::headerStoresAlgorithmMetadata_data()
{
    addSupportedAlgorithmRows();
}

void EncryptionStrategyTest::headerStoresAlgorithmMetadata()
{
    QFETCH(int, algorithm);
    const auto encryptionAlgorithm = static_cast<backup::EncryptionAlgorithm>(algorithm);

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    QString encryptedPath;
    QVERIFY(createEncryptedFixture(tempDir.path(),
                                   QByteArray(1024, 'm'),
                                   &encryptedPath,
                                   encryptionAlgorithm));

    QFile encryptedFile(encryptedPath);
    QVERIFY2(encryptedFile.open(QIODevice::ReadOnly),
             qPrintable(encryptedFile.errorString()));
    QVERIFY(encryptedFile.seek(kAlgorithmOffset));
    const QByteArray algorithmByte = encryptedFile.read(1);
    QCOMPARE(algorithmByte.size(), 1);
    QCOMPARE(static_cast<quint8>(algorithmByte.at(0)),
             static_cast<quint8>(encryptionAlgorithm));

    QVERIFY(encryptedFile.seek(kNonceSizeOffset));
    const QByteArray nonceSizeBytes = encryptedFile.read(2);
    QCOMPARE(nonceSizeBytes.size(), 2);
    const quint16 nonceSize = static_cast<quint8>(nonceSizeBytes.at(0))
                              | (static_cast<quint16>(
                                     static_cast<quint8>(nonceSizeBytes.at(1)))
                                 << 8);
    QString error;
    const std::unique_ptr<backup::EncryptionStrategy> strategy =
        backup::EncryptionStrategyFactory::create(encryptionAlgorithm, &error);
    QVERIFY2(strategy != nullptr, qPrintable(error));
    QCOMPARE(nonceSize, static_cast<quint16>(strategy->nonceBytes()));
}

void EncryptionStrategyTest::damagedHeaderFieldsFail_data()
{
    QTest::addColumn<qint64>("offset");
    QTest::addColumn<quint64>("value");
    QTest::addColumn<int>("byteCount");

    QTest::newRow("version") << kVersionOffset << quint64(99) << 4;
    QTest::newRow("algorithm") << kAlgorithmOffset << quint64(99) << 1;
    QTest::newRow("salt-size") << kSaltSizeOffset << quint64(1) << 2;
    QTest::newRow("nonce-size") << kNonceSizeOffset << quint64(65) << 2;
}

void EncryptionStrategyTest::damagedHeaderFieldsFail()
{
    QFETCH(qint64, offset);
    QFETCH(quint64, value);
    QFETCH(int, byteCount);

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QString encryptedPath;
    QVERIFY(createEncryptedFixture(tempDir.path(), QByteArray(2048, 'h'), &encryptedPath));
    const QString damagedPath = QDir(tempDir.path()).filePath("damaged.qbakze");
    QVERIFY(QFile::copy(encryptedPath, damagedPath));
    writeLittleEndianValue(damagedPath, offset, value, byteCount);

    verifyDecryptFails(damagedPath, QDir(tempDir.path()).filePath("damaged-output.qbakz"));
}

void EncryptionStrategyTest::authenticatedHeaderTamperingFails_data()
{
    addSupportedAlgorithmRows();
}

void EncryptionStrategyTest::authenticatedHeaderTamperingFails()
{
    QFETCH(int, algorithm);
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QString encryptedPath;
    QVERIFY(createEncryptedFixture(
        tempDir.path(),
        QByteArray(2048, 'a'),
        &encryptedPath,
        static_cast<backup::EncryptionAlgorithm>(algorithm)));
    const QString damagedPath = QDir(tempDir.path()).filePath("authenticated-header-damaged.qbakze");
    QVERIFY(QFile::copy(encryptedPath, damagedPath));
    writeLittleEndianValue(damagedPath, kTotalBytesOffset, quint64(2049), 8);

    verifyDecryptFails(damagedPath,
                       QDir(tempDir.path()).filePath("authenticated-header-output.qbakz"));
}

void EncryptionStrategyTest::unsupportedKdfParametersFail_data()
{
    QTest::addColumn<qint64>("offset");
    QTest::addColumn<quint64>("value");

    QTest::newRow("ops-limit") << kOpsLimitOffset << quint64(4);
    QTest::newRow("mem-limit") << kMemLimitOffset << quint64(128 * 1024 * 1024);
}

void EncryptionStrategyTest::unsupportedKdfParametersFail()
{
    QFETCH(qint64, offset);
    QFETCH(quint64, value);

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QString encryptedPath;
    QVERIFY(createEncryptedFixture(tempDir.path(), QByteArray(2048, 'k'), &encryptedPath));
    const QString damagedPath = QDir(tempDir.path()).filePath("unsupported-kdf.qbakze");
    QVERIFY(QFile::copy(encryptedPath, damagedPath));
    writeLittleEndianValue(damagedPath, offset, value, 8);

    verifyDecryptFails(damagedPath, QDir(tempDir.path()).filePath("unsupported-kdf-output.qbakz"));
}

void EncryptionStrategyTest::oversizedCipherSizeFails()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QString encryptedPath;
    QVERIFY(createEncryptedFixture(tempDir.path(), QByteArray(2048, 'c'), &encryptedPath));
    const QString damagedPath = QDir(tempDir.path()).filePath("oversized-cipher.qbakze");
    QVERIFY(QFile::copy(encryptedPath, damagedPath));
    writeLittleEndianValue(damagedPath, kFirstChunkSizeOffset, quint64(0xffffffffU), 4);

    verifyDecryptFails(damagedPath, QDir(tempDir.path()).filePath("oversized-output.qbakz"));
}

void EncryptionStrategyTest::truncatedEncryptedFilesFail()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QString encryptedPath;
    QVERIFY(createEncryptedFixture(tempDir.path(), QByteArray(2048, 'r'), &encryptedPath));
    const QList<QPair<QString, qint64>> truncations = {
        {QStringLiteral("magic"), kMagicOffset + 4},
        {QStringLiteral("header"), kSaltSizeOffset + 1},
        {QStringLiteral("salt"), kSaltOffset + 4},
        {QStringLiteral("nonce"), kNonceOffset + 8},
        {QStringLiteral("chunk-size"), kFirstChunkSizeOffset + 2},
        {QStringLiteral("cipher-body"), kFirstChunkSizeOffset + 5}
    };

    for (const auto &truncation : truncations) {
        const QString damagedPath = QDir(tempDir.path()).filePath(
            QStringLiteral("%1.qbakze").arg(truncation.first));
        copyAndResize(encryptedPath, damagedPath, truncation.second);
        verifyDecryptFails(damagedPath,
                           QDir(tempDir.path()).filePath(
                               QStringLiteral("%1-output.qbakz").arg(truncation.first)));
    }
}

void EncryptionStrategyTest::sameInputAndPasswordProduceDifferentCipherText_data()
{
    addSupportedAlgorithmRows();
}

void EncryptionStrategyTest::sameInputAndPasswordProduceDifferentCipherText()
{
    QFETCH(int, algorithm);
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString sourcePath = QDir(tempDir.path()).filePath("source.qbakz");
    const QString firstEncryptedPath = QDir(tempDir.path()).filePath("first.qbakze");
    const QString secondEncryptedPath = QDir(tempDir.path()).filePath("second.qbakze");
    writeFile(sourcePath, QByteArray(8192, 's'));

    QString error;
    QVERIFY2(backup::EncryptionArchive::encryptFile(sourcePath,
                                                    firstEncryptedPath,
                                                    QByteArray("same-password"),
                                                    static_cast<backup::EncryptionAlgorithm>(algorithm),
                                                    &error),
             qPrintable(error));
    QVERIFY2(backup::EncryptionArchive::encryptFile(sourcePath,
                                                    secondEncryptedPath,
                                                    QByteArray("same-password"),
                                                    static_cast<backup::EncryptionAlgorithm>(algorithm),
                                                    &error),
             qPrintable(error));
    QVERIFY(readFile(firstEncryptedPath) != readFile(secondEncryptedPath));
}

QTEST_MAIN(EncryptionStrategyTest)

#include "EncryptionStrategyTest.moc"
