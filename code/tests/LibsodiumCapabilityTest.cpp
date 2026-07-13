#include <sodium.h>

#include <QByteArray>
#include <QDebug>
#include <QtTest>

class LibsodiumCapabilityTest : public QObject
{
    Q_OBJECT

private slots:
    void aes256GcmIsAvailableAndRoundTrips();
    void aegis256RoundTrips();
};

void LibsodiumCapabilityTest::aes256GcmIsAvailableAndRoundTrips()
{
    QVERIFY(sodium_init() >= 0);

    const int hasAesNi = sodium_runtime_has_aesni();
    const int hasPclmul = sodium_runtime_has_pclmul();
    const int hasAvx = sodium_runtime_has_avx();
    const int aesAvailable = crypto_aead_aes256gcm_is_available();
    qInfo() << "libsodium AES capability:"
            << "AES-NI=" << hasAesNi
            << "PCLMUL=" << hasPclmul
            << "AVX=" << hasAvx
            << "AES-256-GCM=" << aesAvailable;

    QCOMPARE(hasAesNi, 1);
    QCOMPARE(hasPclmul, 1);
    QCOMPARE(hasAvx, 1);
    QCOMPARE(aesAvailable, 1);

    const QByteArray message("AES-256-GCM source-build probe");
    const QByteArray associatedData("Aegis/libsodium");
    const QByteArray key(crypto_aead_aes256gcm_KEYBYTES, '\x2a');
    const QByteArray nonce(crypto_aead_aes256gcm_NPUBBYTES, '\x17');
    QByteArray cipherText(message.size() + crypto_aead_aes256gcm_ABYTES,
                          Qt::Uninitialized);
    unsigned long long cipherTextSize = 0;

    QCOMPARE(crypto_aead_aes256gcm_encrypt(
                 reinterpret_cast<unsigned char *>(cipherText.data()),
                 &cipherTextSize,
                 reinterpret_cast<const unsigned char *>(message.constData()),
                 static_cast<unsigned long long>(message.size()),
                 reinterpret_cast<const unsigned char *>(associatedData.constData()),
                 static_cast<unsigned long long>(associatedData.size()),
                 nullptr,
                 reinterpret_cast<const unsigned char *>(nonce.constData()),
                 reinterpret_cast<const unsigned char *>(key.constData())),
             0);
    cipherText.resize(static_cast<qsizetype>(cipherTextSize));

    QByteArray restored(message.size(), Qt::Uninitialized);
    unsigned long long restoredSize = 0;
    QCOMPARE(crypto_aead_aes256gcm_decrypt(
                 reinterpret_cast<unsigned char *>(restored.data()),
                 &restoredSize,
                 nullptr,
                 reinterpret_cast<const unsigned char *>(cipherText.constData()),
                 static_cast<unsigned long long>(cipherText.size()),
                 reinterpret_cast<const unsigned char *>(associatedData.constData()),
                 static_cast<unsigned long long>(associatedData.size()),
                 reinterpret_cast<const unsigned char *>(nonce.constData()),
                 reinterpret_cast<const unsigned char *>(key.constData())),
             0);
    restored.resize(static_cast<qsizetype>(restoredSize));
    QCOMPARE(restored, message);
}

void LibsodiumCapabilityTest::aegis256RoundTrips()
{
    QVERIFY(sodium_init() >= 0);
    QVERIFY(sodium_runtime_has_armcrypto() != 0
            || (sodium_runtime_has_aesni() != 0
                && sodium_runtime_has_avx() != 0));

    const QByteArray message("AEGIS-256 source-build probe");
    const QByteArray associatedData("Aegis/libsodium/aegis256");
    const QByteArray key(crypto_aead_aegis256_KEYBYTES, '\x35');
    const QByteArray nonce(crypto_aead_aegis256_NPUBBYTES, '\x29');
    QByteArray cipherText(message.size() + crypto_aead_aegis256_ABYTES,
                          Qt::Uninitialized);
    unsigned long long cipherTextSize = 0;

    QCOMPARE(crypto_aead_aegis256_encrypt(
                 reinterpret_cast<unsigned char *>(cipherText.data()),
                 &cipherTextSize,
                 reinterpret_cast<const unsigned char *>(message.constData()),
                 static_cast<unsigned long long>(message.size()),
                 reinterpret_cast<const unsigned char *>(associatedData.constData()),
                 static_cast<unsigned long long>(associatedData.size()),
                 nullptr,
                 reinterpret_cast<const unsigned char *>(nonce.constData()),
                 reinterpret_cast<const unsigned char *>(key.constData())),
             0);
    cipherText.resize(static_cast<qsizetype>(cipherTextSize));
    QCOMPARE(cipherText.size(), message.size() + qsizetype(crypto_aead_aegis256_ABYTES));

    QByteArray restored(message.size(), Qt::Uninitialized);
    unsigned long long restoredSize = 0;
    QCOMPARE(crypto_aead_aegis256_decrypt(
                 reinterpret_cast<unsigned char *>(restored.data()),
                 &restoredSize,
                 nullptr,
                 reinterpret_cast<const unsigned char *>(cipherText.constData()),
                 static_cast<unsigned long long>(cipherText.size()),
                 reinterpret_cast<const unsigned char *>(associatedData.constData()),
                 static_cast<unsigned long long>(associatedData.size()),
                 reinterpret_cast<const unsigned char *>(nonce.constData()),
                 reinterpret_cast<const unsigned char *>(key.constData())),
             0);
    restored.resize(static_cast<qsizetype>(restoredSize));
    QCOMPARE(restored, message);

    cipherText[cipherText.size() / 2] ^= 0x01;
    QCOMPARE(crypto_aead_aegis256_decrypt(
                 reinterpret_cast<unsigned char *>(restored.data()),
                 &restoredSize,
                 nullptr,
                 reinterpret_cast<const unsigned char *>(cipherText.constData()),
                 static_cast<unsigned long long>(cipherText.size()),
                 reinterpret_cast<const unsigned char *>(associatedData.constData()),
                 static_cast<unsigned long long>(associatedData.size()),
                 reinterpret_cast<const unsigned char *>(nonce.constData()),
                 reinterpret_cast<const unsigned char *>(key.constData())),
             -1);
}

QTEST_MAIN(LibsodiumCapabilityTest)

#include "LibsodiumCapabilityTest.moc"
