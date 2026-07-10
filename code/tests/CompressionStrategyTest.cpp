#include "core/CompressionStrategy.h"

#include <QByteArray>
#include <QtTest>

#include <memory>

class CompressionStrategyTest : public QObject
{
    Q_OBJECT

private slots:
    void algorithmsRoundTrip_data();
    void algorithmsRoundTrip();
    void rleRejectsMalformedData();
    void huffmanRejectsMalformedData();
    void deflateRejectsMalformedData();
};

void CompressionStrategyTest::algorithmsRoundTrip_data()
{
    QTest::addColumn<int>("algorithm");
    QTest::addColumn<QByteArray>("input");

    QByteArray binary;
    for (int value = 0; value < 256; ++value)
    {
        binary.append(static_cast<char>(value));
    }
    binary.append(QByteArray(128, '\0'));
    binary.append(QByteArray(128, 'A'));

    const QByteArray repeated("aaaaaaaaaaaaaaaaaaaaaaaaabbbbbbbbbbbbbbbbbbbbbcccccccccccccccccccc");
    const QByteArray text("Aegis compression strategy round trip text.");

    for (backup::CompressionAlgorithm algorithm : backup::CompressionStrategyFactory::supportedAlgorithms())
    {
        const QString name = backup::CompressionStrategyFactory::displayName(algorithm);
        QTest::newRow(qPrintable(name + "-empty")) << static_cast<int>(algorithm) << QByteArray();
        QTest::newRow(qPrintable(name + "-text")) << static_cast<int>(algorithm) << text;
        QTest::newRow(qPrintable(name + "-repeated")) << static_cast<int>(algorithm) << repeated;
        QTest::newRow(qPrintable(name + "-binary")) << static_cast<int>(algorithm) << binary;
    }
}

void CompressionStrategyTest::algorithmsRoundTrip()
{
    QFETCH(int, algorithm);
    QFETCH(QByteArray, input);

    QString error;
    std::unique_ptr<backup::CompressionStrategy> strategy =
        backup::CompressionStrategyFactory::create(
            static_cast<backup::CompressionAlgorithm>(algorithm),
            &error);
    QVERIFY2(strategy, qPrintable(error));

    const QByteArray compressed = strategy->compress(input, &error);
    QVERIFY2(input.isEmpty() || !compressed.isEmpty(), qPrintable(error));
    const QByteArray decompressed = strategy->decompress(compressed, input.size(), &error);
    QCOMPARE(decompressed, input);
}

void CompressionStrategyTest::rleRejectsMalformedData()
{
    QString error;
    std::unique_ptr<backup::CompressionStrategy> strategy =
        backup::CompressionStrategyFactory::create(backup::CompressionAlgorithm::Rle, &error);
    QVERIFY2(strategy, qPrintable(error));

    QVERIFY(strategy->decompress(QByteArray(1, '\x01'), &error).isEmpty());
    QVERIFY(!error.isEmpty());

    error.clear();
    QByteArray zeroRun;
    zeroRun.append('\0');
    zeroRun.append('x');
    QVERIFY(strategy->decompress(zeroRun, &error).isEmpty());
    QVERIFY(!error.isEmpty());
}

void CompressionStrategyTest::huffmanRejectsMalformedData()
{
    QString error;
    std::unique_ptr<backup::CompressionStrategy> strategy =
        backup::CompressionStrategyFactory::create(backup::CompressionAlgorithm::Huffman, &error);
    QVERIFY2(strategy, qPrintable(error));

    QVERIFY(strategy->decompress(QByteArray("bad-data"), &error).isEmpty());
    QVERIFY(!error.isEmpty());
}

void CompressionStrategyTest::deflateRejectsMalformedData()
{
    QString error;
    std::unique_ptr<backup::CompressionStrategy> strategy =
        backup::CompressionStrategyFactory::create(backup::CompressionAlgorithm::Deflate, &error);
    QVERIFY2(strategy, qPrintable(error));

    QVERIFY(strategy->decompress(QByteArray("bad-data"), &error).isEmpty());
    QVERIFY(!error.isEmpty());
}

QTEST_MAIN(CompressionStrategyTest)

#include "CompressionStrategyTest.moc"
