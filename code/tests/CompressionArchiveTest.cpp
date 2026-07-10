#include "TestUtils.h"

#include "core/CompressionArchive.h"
#include "core/CompressionStrategy.h"

#include <QDataStream>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace testutil;

namespace
{
    QByteArray patternedData(qsizetype size)
    {
        QByteArray data(size, Qt::Uninitialized);
        for (qsizetype index = 0; index < size; ++index)
        {
            data[index] = static_cast<char>((index / 97) % 251);
        }
        return data;
    }

    void configureStream(QDataStream &stream)
    {
        stream.setVersion(QDataStream::Qt_6_5);
        stream.setByteOrder(QDataStream::LittleEndian);
    }

    void verifyMonotonicProgress(const QList<QPair<quint64, quint64>> &values,
                                 quint64 expectedTotal)
    {
        QVERIFY(!values.isEmpty());
        QCOMPARE(values.first().first, quint64(0));
        QCOMPARE(values.first().second, expectedTotal);
        QCOMPARE(values.last().first, expectedTotal);
        QCOMPARE(values.last().second, expectedTotal);

        quint64 previous = 0;
        for (const auto &value : values)
        {
            QCOMPARE(value.second, expectedTotal);
            QVERIFY(value.first >= previous);
            QVERIFY(value.first <= expectedTotal);
            previous = value.first;
        }
    }
} // namespace

class CompressionArchiveTest : public QObject
{
    Q_OBJECT

private slots:
    void allAlgorithmsRoundTrip_data();
    void allAlgorithmsRoundTrip();
    void blockBoundariesRoundTrip_data();
    void blockBoundariesRoundTrip();
    void incompressibleRleBlockUsesRawStorage();
    void progressReportsBlockBoundaries();
    void rejectsTruncatedArchive();
    void rejectsCorruptedFooterHash();
    void rejectsInvalidBlockSize();
    void rejectsInvalidBlockMode();
    void rejectsLegacyWholeBufferFormat();
};

void CompressionArchiveTest::allAlgorithmsRoundTrip_data()
{
    QTest::addColumn<int>("algorithm");
    for (backup::CompressionAlgorithm algorithm :
         backup::CompressionStrategyFactory::supportedAlgorithms())
    {
        QTest::newRow(qPrintable(backup::CompressionStrategyFactory::displayName(algorithm)))
            << static_cast<int>(algorithm);
    }
}

void CompressionArchiveTest::allAlgorithmsRoundTrip()
{
    QFETCH(int, algorithm);

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    const QByteArray input = patternedData(
        static_cast<qsizetype>(backup::CompressionArchive::kDefaultBlockSize) + 257);
    writeFile(sourcePath, input);

    QString error;
    QVERIFY2(backup::CompressionArchive::compressFile(
                 sourcePath,
                 archivePath,
                 static_cast<backup::CompressionAlgorithm>(algorithm),
                 &error),
             qPrintable(error));
    QVERIFY2(backup::CompressionArchive::decompressFile(
                 archivePath,
                 outputPath,
                 &error),
             qPrintable(error));
    QCOMPARE(readFile(outputPath), input);
}

void CompressionArchiveTest::blockBoundariesRoundTrip_data()
{
    QTest::addColumn<quint64>("size");
    const quint64 blockSize = backup::CompressionArchive::kDefaultBlockSize;
    QTest::newRow("empty") << quint64(0);
    QTest::newRow("block-minus-one") << blockSize - 1;
    QTest::newRow("exact-block") << blockSize;
    QTest::newRow("block-plus-one") << blockSize + 1;
    QTest::newRow("two-blocks-plus-tail") << blockSize * 2 + 17;
}

void CompressionArchiveTest::blockBoundariesRoundTrip()
{
    QFETCH(quint64, size);

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    const QByteArray input(static_cast<qsizetype>(size), 'x');
    writeFile(sourcePath, input);

    QString error;
    QVERIFY2(backup::CompressionArchive::compressFile(sourcePath,
                                                       archivePath,
                                                       backup::CompressionAlgorithm::Lz4,
                                                       &error),
             qPrintable(error));
    QVERIFY2(backup::CompressionArchive::decompressFile(archivePath,
                                                         outputPath,
                                                         &error),
             qPrintable(error));
    QCOMPARE(readFile(outputPath), input);
}

void CompressionArchiveTest::incompressibleRleBlockUsesRawStorage()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");

    QByteArray input(1024 * 1024, Qt::Uninitialized);
    for (qsizetype index = 0; index < input.size(); ++index)
    {
        input[index] = static_cast<char>(index % 251);
    }
    writeFile(sourcePath, input);

    QString error;
    QVERIFY2(backup::CompressionArchive::compressFile(sourcePath,
                                                       archivePath,
                                                       backup::CompressionAlgorithm::Rle,
                                                       &error),
             qPrintable(error));

    QFile archive(archivePath);
    QVERIFY2(archive.open(QIODevice::ReadOnly), qPrintable(archive.errorString()));
    QCOMPARE(archive.read(8), QByteArray("QBAKZ002", 8));
    QDataStream stream(&archive);
    configureStream(stream);
    quint32 version = 0;
    quint8 algorithm = 0;
    quint64 originalSize = 0;
    quint32 blockSize = 0;
    quint64 blockCount = 0;
    quint8 mode = 0;
    quint32 rawSize = 0;
    quint32 storedSize = 0;
    stream >> version >> algorithm >> originalSize >> blockSize >> blockCount;
    stream >> mode >> rawSize >> storedSize;

    QCOMPARE(stream.status(), QDataStream::Ok);
    QCOMPARE(version, quint32(2));
    QCOMPARE(blockCount, quint64(1));
    QCOMPARE(mode, quint8(1));
    QCOMPARE(rawSize, static_cast<quint32>(input.size()));
    QCOMPARE(storedSize, rawSize);
}

void CompressionArchiveTest::progressReportsBlockBoundaries()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    const quint64 blockSize = backup::CompressionArchive::kDefaultBlockSize;
    const quint64 totalSize = blockSize * 2 + 31;
    writeFile(sourcePath, QByteArray(static_cast<qsizetype>(totalSize), 'p'));

    QList<QPair<quint64, quint64>> compressionProgress;
    QString error;
    QVERIFY2(backup::CompressionArchive::compressFile(
                 sourcePath,
                 archivePath,
                 backup::CompressionAlgorithm::Lz4,
                 &error,
                 [&compressionProgress](quint64 processed, quint64 total)
                 {
                     compressionProgress.append({processed, total});
                 }),
             qPrintable(error));
    verifyMonotonicProgress(compressionProgress, totalSize);
    QVERIFY(compressionProgress.contains({blockSize, totalSize}));
    QVERIFY(compressionProgress.contains({blockSize * 2, totalSize}));

    QList<QPair<quint64, quint64>> decompressionProgress;
    QVERIFY2(backup::CompressionArchive::decompressFile(
                 archivePath,
                 outputPath,
                 &error,
                 [&decompressionProgress](quint64 processed, quint64 total)
                 {
                     decompressionProgress.append({processed, total});
                 }),
             qPrintable(error));
    verifyMonotonicProgress(decompressionProgress, totalSize);
    QVERIFY(decompressionProgress.contains({blockSize, totalSize}));
    QVERIFY(decompressionProgress.contains({blockSize * 2, totalSize}));
}

void CompressionArchiveTest::rejectsTruncatedArchive()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    writeFile(sourcePath, QByteArray(1024 * 1024, 't'));

    QString error;
    QVERIFY(backup::CompressionArchive::compressFile(sourcePath,
                                                      archivePath,
                                                      backup::CompressionAlgorithm::Lz4,
                                                      &error));
    QFile archive(archivePath);
    QVERIFY(archive.open(QIODevice::ReadWrite));
    QVERIFY(archive.resize(archive.size() - 12));
    archive.close();

    QVERIFY(!backup::CompressionArchive::decompressFile(archivePath, outputPath, &error));
    QVERIFY(!QFileInfo::exists(outputPath));
}

void CompressionArchiveTest::rejectsCorruptedFooterHash()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    writeFile(sourcePath, QByteArray(1024 * 1024, 'h'));

    QString error;
    QVERIFY(backup::CompressionArchive::compressFile(sourcePath,
                                                      archivePath,
                                                      backup::CompressionAlgorithm::Lz4,
                                                      &error));
    QFile archive(archivePath);
    QVERIFY(archive.open(QIODevice::ReadWrite));
    QVERIFY(archive.seek(archive.size() - 1));
    char value = 0;
    QCOMPARE(archive.read(&value, 1), qint64(1));
    value ^= 0x01;
    QVERIFY(archive.seek(archive.size() - 1));
    QCOMPARE(archive.write(&value, 1), qint64(1));
    archive.close();

    QVERIFY(!backup::CompressionArchive::decompressFile(archivePath, outputPath, &error));
    QVERIFY(error.contains(QStringLiteral("校验失败")));
    QVERIFY(!QFileInfo::exists(outputPath));
}

void CompressionArchiveTest::rejectsInvalidBlockSize()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    writeFile(sourcePath, QByteArray(1024, 's'));

    QString error;
    QVERIFY(backup::CompressionArchive::compressFile(sourcePath,
                                                      archivePath,
                                                      backup::CompressionAlgorithm::Lz4,
                                                      &error));
    QFile archive(archivePath);
    QVERIFY(archive.open(QIODevice::ReadWrite));
    QVERIFY(archive.seek(8 + 4 + 1 + 8));
    QDataStream stream(&archive);
    configureStream(stream);
    stream << quint32(0);
    QCOMPARE(stream.status(), QDataStream::Ok);
    archive.close();

    QVERIFY(!backup::CompressionArchive::decompressFile(archivePath, outputPath, &error));
    QVERIFY(error.contains(QStringLiteral("分块参数异常")));
}

void CompressionArchiveTest::rejectsInvalidBlockMode()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString sourcePath = QDir(tempDir.path()).filePath("source.bin");
    const QString archivePath = QDir(tempDir.path()).filePath("archive.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    writeFile(sourcePath, QByteArray(1024, 'm'));

    QString error;
    QVERIFY(backup::CompressionArchive::compressFile(sourcePath,
                                                      archivePath,
                                                      backup::CompressionAlgorithm::Lz4,
                                                      &error));
    QFile archive(archivePath);
    QVERIFY(archive.open(QIODevice::ReadWrite));
    QVERIFY(archive.seek(8 + 4 + 1 + 8 + 4 + 8));
    const char invalidMode = 9;
    QCOMPARE(archive.write(&invalidMode, 1), qint64(1));
    archive.close();

    QVERIFY(!backup::CompressionArchive::decompressFile(archivePath, outputPath, &error));
    QVERIFY(error.contains(QStringLiteral("存储模式无效")));
}

void CompressionArchiveTest::rejectsLegacyWholeBufferFormat()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString archivePath = QDir(tempDir.path()).filePath("legacy.qbakz");
    const QString outputPath = QDir(tempDir.path()).filePath("output.bin");
    writeFile(archivePath, QByteArray("QBAKZ001", 8));

    QString error;
    QVERIFY(!backup::CompressionArchive::decompressFile(archivePath, outputPath, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!QFileInfo::exists(outputPath));
}

QTEST_MAIN(CompressionArchiveTest)

#include "CompressionArchiveTest.moc"
