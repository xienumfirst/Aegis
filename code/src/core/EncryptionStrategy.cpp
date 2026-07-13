/**
 * @file EncryptionStrategy.cpp
 * @brief 加密算法策略的实现
 *
 * 实现了XChaCha20-Poly1305-IETF、AES-256-GCM和AEGIS-256认证加密（AEAD）算法。
 * 特性：
 * - 基于libsodium库实现
 * - 使用密码派生密钥（Argon2id KDF）
 * - 支持关联数据认证
 * - 防止篡改检测
 *
 * 还实现了EncryptionArchive，用于创建和解密加密档案文件(.qbakze格式)。
 */

#include "core/EncryptionStrategy.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QIODevice>
#include <QSaveFile>

#include <algorithm>
#include <array>
#include <limits>

#include <sodium.h>

namespace backup
{
    namespace
    {

        /// 加密档案文件格式版本号
        constexpr quint32 kEncryptedFormatVersion = 1;
        /// KDF算法标识（Argon2id）
        constexpr quint8 kKdfArgon2id = 1;
        /// KDF操作限制（交互式）
        constexpr quint64 kKdfOpsLimit = crypto_pwhash_OPSLIMIT_INTERACTIVE;
        /// KDF内存限制（字节）
        constexpr quint64 kKdfMemLimit = crypto_pwhash_MEMLIMIT_INTERACTIVE;
        /// 单个明文块的大小（1MB）
        constexpr quint32 kPlainChunkSize = 1024 * 1024;
        /// 每个加密块的头部大小（索引8字节+大小4字节+标志1字节）
        constexpr qsizetype kChunkHeaderSize = 13;
        /// 加密档案文件的魔数（magic number）
        constexpr char kEncryptedMagic[] = {'Q', 'B', 'A', 'K', 'Z', 'E', '0', '1'};
        /// 固定头部大小
        constexpr qsizetype kFixedEncryptedHeaderSize = sizeof(kEncryptedMagic) + 4 // version
                                                        + 1                         // algorithm
                                                        + 1                         // kdf algorithm
                                                        + 8                         // ops limit
                                                        + 8                         // mem limit
                                                        + 8                         // total bytes
                                                        + 4                         // chunk size
                                                        + 2                         // salt size
                                                        + 2;                        // nonce size

        using ProgressCallback = EncryptionArchive::ProgressCallback;

        bool ensureSodiumInitialized(QString *errorMessage)
        {
            if (sodium_init() < 0)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("初始化 libsodium 失败。");
                }
                return false;
            }
            return true;
        }

        bool aes256GcmAvailable()
        {
            return ensureSodiumInitialized(nullptr)
                   && crypto_aead_aes256gcm_is_available() != 0;
        }

        bool aegis256HardwareAvailable()
        {
            if (!ensureSodiumInitialized(nullptr))
            {
                return false;
            }
            return sodium_runtime_has_armcrypto() != 0
                   || (sodium_runtime_has_aesni() != 0
                       && sodium_runtime_has_avx() != 0);
        }

        void appendUint64(QByteArray *data, quint64 value)
        {
            for (int index = 0; index < 8; ++index)
            {
                data->append(static_cast<char>((value >> (index * 8)) & 0xff));
            }
        }

        void appendUint32(QByteArray *data, quint32 value)
        {
            for (int index = 0; index < 4; ++index)
            {
                data->append(static_cast<char>((value >> (index * 8)) & 0xff));
            }
        }

        void appendUint16(QByteArray *data, quint16 value)
        {
            for (int index = 0; index < 2; ++index)
            {
                data->append(static_cast<char>((value >> (index * 8)) & 0xff));
            }
        }

        void appendUint8(QByteArray *data, quint8 value)
        {
            data->append(static_cast<char>(value));
        }

        quint64 readUint64(const QByteArray &data, qsizetype offset)
        {
            quint64 value = 0;
            for (int index = 0; index < 8; ++index)
            {
                value |= static_cast<quint64>(static_cast<quint8>(data.at(offset + index))) << (index * 8);
            }
            return value;
        }

        quint32 readUint32(const QByteArray &data, qsizetype offset)
        {
            quint32 value = 0;
            for (int index = 0; index < 4; ++index)
            {
                value |= static_cast<quint32>(static_cast<quint8>(data.at(offset + index))) << (index * 8);
            }
            return value;
        }

        quint16 readUint16(const QByteArray &data, qsizetype offset)
        {
            quint16 value = 0;
            for (int index = 0; index < 2; ++index)
            {
                value |= static_cast<quint16>(static_cast<quint8>(data.at(offset + index))) << (index * 8);
            }
            return value;
        }

        quint8 readUint8(const QByteArray &data, qsizetype offset)
        {
            return static_cast<quint8>(data.at(offset));
        }

        bool canFitInQByteArray(quint64 size)
        {
            return size <= static_cast<quint64>(std::numeric_limits<qsizetype>::max());
        }

        struct EncryptedHeader
        {
            quint32 version = 0;
            quint8 rawAlgorithm = 0;
            quint8 rawKdfAlgorithm = 0;
            quint64 opsLimit = 0;
            quint64 memLimit = 0;
            quint64 totalBytes = 0;
            quint32 chunkSize = 0;
            quint16 saltSize = 0;
            quint16 nonceSize = 0;
            QByteArray salt;
            QByteArray nonce;
            QByteArray bytes;
        };

        class SecureByteArray
        {
        public:
            SecureByteArray() = default;
            ~SecureByteArray()
            {
                clear();
            }

            SecureByteArray(const SecureByteArray &) = delete;
            SecureByteArray &operator=(const SecureByteArray &) = delete;

            QByteArray &bytes()
            {
                return bytes_;
            }

            const QByteArray &bytes() const
            {
                return bytes_;
            }

            void resize(qsizetype size)
            {
                bytes_.resize(size);
            }

            char *data()
            {
                return bytes_.data();
            }

            qsizetype size() const
            {
                return bytes_.size();
            }

            void clear()
            {
                if (!bytes_.isEmpty())
                {
                    sodium_memzero(bytes_.data(), static_cast<size_t>(bytes_.size()));
                    bytes_.clear();
                }
            }

        private:
            QByteArray bytes_;
        };

        bool hasMagic(const QByteArray &headerBytes)
        {
            return headerBytes.size() >= static_cast<qsizetype>(sizeof(kEncryptedMagic)) && std::equal(std::begin(kEncryptedMagic),
                                                                                                       std::end(kEncryptedMagic),
                                                                                                       headerBytes.cbegin());
        }

        QByteArray makeHeader(EncryptionAlgorithm algorithm,
                              quint64 opsLimit,
                              quint64 memLimit,
                              quint64 totalBytes,
                              quint32 chunkSize,
                              const QByteArray &salt,
                              const QByteArray &nonce)
        {
            QByteArray headerBytes;
            headerBytes.reserve(kFixedEncryptedHeaderSize + salt.size() + nonce.size());
            headerBytes.append(kEncryptedMagic, sizeof(kEncryptedMagic));
            appendUint32(&headerBytes, kEncryptedFormatVersion);
            appendUint8(&headerBytes, static_cast<quint8>(algorithm));
            appendUint8(&headerBytes, kKdfArgon2id);
            appendUint64(&headerBytes, opsLimit);
            appendUint64(&headerBytes, memLimit);
            appendUint64(&headerBytes, totalBytes);
            appendUint32(&headerBytes, chunkSize);
            appendUint16(&headerBytes, static_cast<quint16>(salt.size()));
            appendUint16(&headerBytes, static_cast<quint16>(nonce.size()));
            headerBytes.append(salt);
            headerBytes.append(nonce);
            return headerBytes;
        }

        bool readHeader(QIODevice *device, EncryptedHeader *header, QString *errorMessage)
        {
            const QByteArray fixedHeader = device->read(kFixedEncryptedHeaderSize);
            if (fixedHeader.size() != kFixedEncryptedHeaderSize || !hasMagic(fixedHeader))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密备份包格式错误或不是 qbakze 文件。");
                }
                return false;
            }

            qsizetype offset = sizeof(kEncryptedMagic);
            header->version = readUint32(fixedHeader, offset);
            offset += 4;
            header->rawAlgorithm = readUint8(fixedHeader, offset);
            offset += 1;
            header->rawKdfAlgorithm = readUint8(fixedHeader, offset);
            offset += 1;
            header->opsLimit = readUint64(fixedHeader, offset);
            offset += 8;
            header->memLimit = readUint64(fixedHeader, offset);
            offset += 8;
            header->totalBytes = readUint64(fixedHeader, offset);
            offset += 8;
            header->chunkSize = readUint32(fixedHeader, offset);
            offset += 4;
            header->saltSize = readUint16(fixedHeader, offset);
            offset += 2;
            header->nonceSize = readUint16(fixedHeader, offset);

            header->salt = device->read(header->saltSize);
            header->nonce = device->read(header->nonceSize);
            if (header->salt.size() != header->saltSize || header->nonce.size() != header->nonceSize)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("qbakze 加密包头不完整。");
                }
                return false;
            }

            header->bytes = fixedHeader;
            header->bytes.append(header->salt);
            header->bytes.append(header->nonce);
            return true;
        }

        bool writeAll(QIODevice *device, const QByteArray &data, QString *errorMessage, const QString &label)
        {
            qsizetype writtenBytes = 0;
            while (writtenBytes < data.size())
            {
                const qint64 written = device->write(data.constData() + writtenBytes,
                                                     data.size() - writtenBytes);
                if (written <= 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("写入%1失败。").arg(label);
                    }
                    return false;
                }
                writtenBytes += static_cast<qsizetype>(written);
            }
            return true;
        }

        QByteArray makePlainChunk(quint64 chunkIndex, const QByteArray &payload, bool finalChunk)
        {
            QByteArray plainText;
            plainText.reserve(kChunkHeaderSize + payload.size());
            appendUint64(&plainText, chunkIndex);
            appendUint32(&plainText, static_cast<quint32>(payload.size()));
            plainText.append(finalChunk ? char(1) : char(0));
            plainText.append(payload);
            return plainText;
        }

        bool splitPlainChunk(const QByteArray &plainText,
                             quint64 expectedChunkIndex,
                             QByteArray *payload,
                             bool *finalChunk,
                             QString *errorMessage)
        {
            if (plainText.size() < kChunkHeaderSize)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密包块格式不完整。");
                }
                return false;
            }

            const quint64 chunkIndex = readUint64(plainText, 0);
            const quint32 payloadSize = readUint32(plainText, 8);
            const quint8 finalFlag = static_cast<quint8>(plainText.at(12));
            if (chunkIndex != expectedChunkIndex || finalFlag > 1)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密包块顺序或结束标记异常。");
                }
                return false;
            }
            if (static_cast<qsizetype>(payloadSize) != plainText.size() - kChunkHeaderSize)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密包块大小不匹配。");
                }
                return false;
            }

            *payload = plainText.mid(kChunkHeaderSize);
            *finalChunk = finalFlag == 1;
            return true;
        }

        bool deriveKey(const QByteArray &password,
                       const QByteArray &salt,
                       quint64 opsLimit,
                       quint64 memLimit,
                       qsizetype keySize,
                       SecureByteArray *key,
                       QString *errorMessage)
        {
            if (password.isEmpty())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密密码不能为空。");
                }
                return false;
            }
            if (salt.size() != crypto_pwhash_SALTBYTES)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密包 salt 大小异常。");
                }
                return false;
            }
            if (opsLimit != kKdfOpsLimit || memLimit != kKdfMemLimit)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密包 KDF 参数不受支持。");
                }
                return false;
            }
            if (memLimit > static_cast<quint64>(std::numeric_limits<size_t>::max()))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密包 KDF 内存参数过大。");
                }
                return false;
            }

            key->resize(keySize);
            const int result = crypto_pwhash(reinterpret_cast<unsigned char *>(key->data()),
                                             static_cast<unsigned long long>(key->size()),
                                             password.constData(),
                                             static_cast<unsigned long long>(password.size()),
                                             reinterpret_cast<const unsigned char *>(salt.constData()),
                                             static_cast<unsigned long long>(opsLimit),
                                             static_cast<size_t>(memLimit),
                                             crypto_pwhash_ALG_ARGON2ID13);
            if (result != 0)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("根据密码派生加密密钥失败。");
                }
                key->clear();
                return false;
            }
            return true;
        }

        EncryptionAlgorithm algorithmFromRawValue(quint8 rawAlgorithm, bool *ok)
        {
            switch (rawAlgorithm)
            {
            case static_cast<quint8>(EncryptionAlgorithm::XChaCha20Poly1305Ietf):
                *ok = true;
                return EncryptionAlgorithm::XChaCha20Poly1305Ietf;
            case static_cast<quint8>(EncryptionAlgorithm::Aes256Gcm):
                *ok = true;
                return EncryptionAlgorithm::Aes256Gcm;
            case static_cast<quint8>(EncryptionAlgorithm::Aegis256):
                *ok = true;
                return EncryptionAlgorithm::Aegis256;
            default:
                *ok = false;
                return EncryptionAlgorithm::XChaCha20Poly1305Ietf;
            }
        }

        class XChaCha20Poly1305IetfStrategy final : public EncryptionStrategy
        {
        public:
            EncryptionAlgorithm algorithm() const override
            {
                return EncryptionAlgorithm::XChaCha20Poly1305Ietf;
            }

            QString displayName() const override
            {
                return QStringLiteral("XChaCha20-Poly1305-IETF");
            }

            qsizetype keyBytes() const override
            {
                return crypto_aead_xchacha20poly1305_ietf_KEYBYTES;
            }

            qsizetype nonceBytes() const override
            {
                return crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
            }

            qsizetype macBytes() const override
            {
                return crypto_aead_xchacha20poly1305_ietf_ABYTES;
            }

            bool encrypt(const QByteArray &plainText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *cipherText,
                         QString *errorMessage) const override
            {
                if (key.size() != keyBytes() || nonce.size() != nonceBytes())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("加密密钥或 nonce 大小异常。");
                    }
                    return false;
                }

                cipherText->resize(plainText.size() + macBytes());
                unsigned long long cipherTextSize = 0;
                const int result = crypto_aead_xchacha20poly1305_ietf_encrypt(
                    reinterpret_cast<unsigned char *>(cipherText->data()),
                    &cipherTextSize,
                    reinterpret_cast<const unsigned char *>(plainText.constData()),
                    static_cast<unsigned long long>(plainText.size()),
                    reinterpret_cast<const unsigned char *>(associatedData.constData()),
                    static_cast<unsigned long long>(associatedData.size()),
                    nullptr,
                    reinterpret_cast<const unsigned char *>(nonce.constData()),
                    reinterpret_cast<const unsigned char *>(key.constData()));
                if (result != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("XChaCha20-Poly1305-IETF 加密失败。");
                    }
                    cipherText->clear();
                    return false;
                }
                cipherText->resize(static_cast<qsizetype>(cipherTextSize));
                return true;
            }

            bool decrypt(const QByteArray &cipherText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *plainText,
                         QString *errorMessage) const override
            {
                if (key.size() != keyBytes() || nonce.size() != nonceBytes() || cipherText.size() < macBytes())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("加密包块大小异常。");
                    }
                    return false;
                }

                plainText->resize(cipherText.size() - macBytes());
                unsigned long long plainTextSize = 0;
                const int result = crypto_aead_xchacha20poly1305_ietf_decrypt(
                    reinterpret_cast<unsigned char *>(plainText->data()),
                    &plainTextSize,
                    nullptr,
                    reinterpret_cast<const unsigned char *>(cipherText.constData()),
                    static_cast<unsigned long long>(cipherText.size()),
                    reinterpret_cast<const unsigned char *>(associatedData.constData()),
                    static_cast<unsigned long long>(associatedData.size()),
                    reinterpret_cast<const unsigned char *>(nonce.constData()),
                    reinterpret_cast<const unsigned char *>(key.constData()));
                if (result != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("密码错误或加密备份包已损坏。");
                    }
                    plainText->clear();
                    return false;
                }
                plainText->resize(static_cast<qsizetype>(plainTextSize));
                return true;
            }
        };

        class Aes256GcmStrategy final : public EncryptionStrategy
        {
        public:
            EncryptionAlgorithm algorithm() const override
            {
                return EncryptionAlgorithm::Aes256Gcm;
            }

            QString displayName() const override
            {
                return QStringLiteral("AES-256-GCM");
            }

            qsizetype keyBytes() const override
            {
                return crypto_aead_aes256gcm_KEYBYTES;
            }

            qsizetype nonceBytes() const override
            {
                return crypto_aead_aes256gcm_NPUBBYTES;
            }

            qsizetype macBytes() const override
            {
                return crypto_aead_aes256gcm_ABYTES;
            }

            bool encrypt(const QByteArray &plainText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *cipherText,
                         QString *errorMessage) const override
            {
                if (key.size() != keyBytes() || nonce.size() != nonceBytes())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("AES-256-GCM 密钥或 nonce 大小异常。");
                    }
                    return false;
                }

                if (!aes256GcmAvailable())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("当前 CPU 不支持 libsodium AES-256-GCM。");
                    }
                    return false;
                }

                cipherText->resize(plainText.size() + macBytes());
                unsigned long long cipherTextSize = 0;
                const int result = crypto_aead_aes256gcm_encrypt(
                    reinterpret_cast<unsigned char *>(cipherText->data()),
                    &cipherTextSize,
                    reinterpret_cast<const unsigned char *>(plainText.constData()),
                    static_cast<unsigned long long>(plainText.size()),
                    reinterpret_cast<const unsigned char *>(associatedData.constData()),
                    static_cast<unsigned long long>(associatedData.size()),
                    nullptr,
                    reinterpret_cast<const unsigned char *>(nonce.constData()),
                    reinterpret_cast<const unsigned char *>(key.constData()));
                if (result != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("AES-256-GCM 加密失败。");
                    }
                    cipherText->clear();
                    return false;
                }
                cipherText->resize(static_cast<qsizetype>(cipherTextSize));
                return true;
            }

            bool decrypt(const QByteArray &cipherText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *plainText,
                         QString *errorMessage) const override
            {
                if (key.size() != keyBytes()
                    || nonce.size() != nonceBytes()
                    || cipherText.size() < macBytes())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("AES-256-GCM 加密包块大小异常。");
                    }
                    return false;
                }

                if (!aes256GcmAvailable())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("当前 CPU 不支持 libsodium AES-256-GCM。");
                    }
                    return false;
                }

                plainText->resize(cipherText.size() - macBytes());
                unsigned long long plainTextSize = 0;
                const int result = crypto_aead_aes256gcm_decrypt(
                    reinterpret_cast<unsigned char *>(plainText->data()),
                    &plainTextSize,
                    nullptr,
                    reinterpret_cast<const unsigned char *>(cipherText.constData()),
                    static_cast<unsigned long long>(cipherText.size()),
                    reinterpret_cast<const unsigned char *>(associatedData.constData()),
                    static_cast<unsigned long long>(associatedData.size()),
                    reinterpret_cast<const unsigned char *>(nonce.constData()),
                    reinterpret_cast<const unsigned char *>(key.constData()));
                if (result != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("密码错误或 AES-256-GCM 加密备份包已损坏。");
                    }
                    plainText->clear();
                    return false;
                }
                plainText->resize(static_cast<qsizetype>(plainTextSize));
                return true;
            }
        };

        class Aegis256Strategy final : public EncryptionStrategy
        {
        public:
            EncryptionAlgorithm algorithm() const override
            {
                return EncryptionAlgorithm::Aegis256;
            }

            QString displayName() const override
            {
                return QStringLiteral("AEGIS-256");
            }

            qsizetype keyBytes() const override
            {
                return crypto_aead_aegis256_KEYBYTES;
            }

            qsizetype nonceBytes() const override
            {
                return crypto_aead_aegis256_NPUBBYTES;
            }

            qsizetype macBytes() const override
            {
                return crypto_aead_aegis256_ABYTES;
            }

            bool encrypt(const QByteArray &plainText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *cipherText,
                         QString *errorMessage) const override
            {
                if (key.size() != keyBytes() || nonce.size() != nonceBytes())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("AEGIS-256 密钥或 nonce 大小异常。");
                    }
                    return false;
                }
                if (!aegis256HardwareAvailable())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("当前 CPU 不支持安全高效的 AEGIS-256 硬件实现。");
                    }
                    return false;
                }

                cipherText->resize(plainText.size() + macBytes());
                unsigned long long cipherTextSize = 0;
                const int result = crypto_aead_aegis256_encrypt(
                    reinterpret_cast<unsigned char *>(cipherText->data()),
                    &cipherTextSize,
                    reinterpret_cast<const unsigned char *>(plainText.constData()),
                    static_cast<unsigned long long>(plainText.size()),
                    reinterpret_cast<const unsigned char *>(associatedData.constData()),
                    static_cast<unsigned long long>(associatedData.size()),
                    nullptr,
                    reinterpret_cast<const unsigned char *>(nonce.constData()),
                    reinterpret_cast<const unsigned char *>(key.constData()));
                if (result != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("AEGIS-256 加密失败。");
                    }
                    cipherText->clear();
                    return false;
                }
                cipherText->resize(static_cast<qsizetype>(cipherTextSize));
                return true;
            }

            bool decrypt(const QByteArray &cipherText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *plainText,
                         QString *errorMessage) const override
            {
                if (key.size() != keyBytes()
                    || nonce.size() != nonceBytes()
                    || cipherText.size() < macBytes())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("AEGIS-256 加密包块大小异常。");
                    }
                    return false;
                }
                if (!aegis256HardwareAvailable())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("当前 CPU 不支持安全高效的 AEGIS-256 硬件实现。");
                    }
                    return false;
                }

                plainText->resize(cipherText.size() - macBytes());
                unsigned long long plainTextSize = 0;
                const int result = crypto_aead_aegis256_decrypt(
                    reinterpret_cast<unsigned char *>(plainText->data()),
                    &plainTextSize,
                    nullptr,
                    reinterpret_cast<const unsigned char *>(cipherText.constData()),
                    static_cast<unsigned long long>(cipherText.size()),
                    reinterpret_cast<const unsigned char *>(associatedData.constData()),
                    static_cast<unsigned long long>(associatedData.size()),
                    reinterpret_cast<const unsigned char *>(nonce.constData()),
                    reinterpret_cast<const unsigned char *>(key.constData()));
                if (result != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("密码错误或 AEGIS-256 加密备份包已损坏。");
                    }
                    plainText->clear();
                    return false;
                }
                plainText->resize(static_cast<qsizetype>(plainTextSize));
                return true;
            }
        };

    } // namespace

    QList<EncryptionAlgorithm> EncryptionStrategyFactory::supportedAlgorithms()
    {
        QList<EncryptionAlgorithm> algorithms = {
            EncryptionAlgorithm::XChaCha20Poly1305Ietf
        };
        if (aes256GcmAvailable())
        {
            algorithms.append(EncryptionAlgorithm::Aes256Gcm);
        }
        if (aegis256HardwareAvailable())
        {
            algorithms.append(EncryptionAlgorithm::Aegis256);
        }
        return algorithms;
    }

    QString EncryptionStrategyFactory::displayName(EncryptionAlgorithm algorithm)
    {
        switch (algorithm)
        {
        case EncryptionAlgorithm::XChaCha20Poly1305Ietf:
            return QStringLiteral("XChaCha20-Poly1305-IETF");
        case EncryptionAlgorithm::Aes256Gcm:
            return QStringLiteral("AES-256-GCM");
        case EncryptionAlgorithm::Aegis256:
            return QStringLiteral("AEGIS-256");
        }
        return QStringLiteral("Unknown");
    }

    std::unique_ptr<EncryptionStrategy> EncryptionStrategyFactory::create(EncryptionAlgorithm algorithm,
                                                                          QString *errorMessage)
    {
        if (!ensureSodiumInitialized(errorMessage))
        {
            return nullptr;
        }
        switch (algorithm)
        {
        case EncryptionAlgorithm::XChaCha20Poly1305Ietf:
            return std::make_unique<XChaCha20Poly1305IetfStrategy>();
        case EncryptionAlgorithm::Aes256Gcm:
            if (!aes256GcmAvailable())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("当前平台没有可用的 AES-256-GCM 加密后端。");
                }
                return nullptr;
            }
            return std::make_unique<Aes256GcmStrategy>();
        case EncryptionAlgorithm::Aegis256:
            if (!aegis256HardwareAvailable())
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("当前平台没有可用的 AEGIS-256 硬件加密后端。");
                }
                return nullptr;
            }
            return std::make_unique<Aegis256Strategy>();
        }

        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("不支持的加密算法。");
        }
        return nullptr;
    }

    bool EncryptionArchive::isEncryptedPath(const QString &path)
    {
        return QFileInfo(path).suffix().compare(QString::fromLatin1(kExtension), Qt::CaseInsensitive) == 0;
    }

    bool EncryptionArchive::encryptFile(const QString &sourcePath,
                                        const QString &targetPath,
                                        const QByteArray &password,
                                        EncryptionAlgorithm algorithm,
                                        QString *errorMessage,
                                        ProgressCallback progressCallback)
    {
        if (!ensureSodiumInitialized(errorMessage))
        {
            return false;
        }

        std::unique_ptr<EncryptionStrategy> strategy =
            EncryptionStrategyFactory::create(algorithm, errorMessage);
        if (!strategy)
        {
            return false;
        }

        QFile sourceFile(sourcePath);
        if (!sourceFile.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取待加密文件：%1，原因：%2")
                                    .arg(sourcePath, sourceFile.errorString());
            }
            return false;
        }

        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建加密包输出目录：%1").arg(targetInfo.absolutePath());
            }
            return false;
        }

        QSaveFile outputFile(targetPath);
        if (!outputFile.open(QIODevice::WriteOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建加密备份包：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }

        QByteArray salt(crypto_pwhash_SALTBYTES, Qt::Uninitialized);
        QByteArray nonce(strategy->nonceBytes(), Qt::Uninitialized);
        randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));
        randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));

        const quint64 opsLimit = kKdfOpsLimit;
        const quint64 memLimit = kKdfMemLimit;
        SecureByteArray key;
        if (!deriveKey(password, salt, opsLimit, memLimit, strategy->keyBytes(), &key, errorMessage))
        {
            return false;
        }

        const quint64 totalBytes = static_cast<quint64>(QFileInfo(sourcePath).size());
        const QByteArray headerBytes = makeHeader(algorithm,
                                                  opsLimit,
                                                  memLimit,
                                                  totalBytes,
                                                  kPlainChunkSize,
                                                  salt,
                                                  nonce);
        if (!writeAll(&outputFile, headerBytes, errorMessage, QStringLiteral("加密包头")))
        {
            return false;
        }

        quint64 processedBytes = 0;
        quint64 chunkIndex = 0;
        QByteArray currentNonce = nonce;
        if (progressCallback)
        {
            progressCallback(processedBytes, totalBytes);
        }

        bool wroteFinalChunk = false;
        do
        {
            const QByteArray payload = sourceFile.read(kPlainChunkSize);
            if (payload.isEmpty() && sourceFile.error() != QFileDevice::NoError)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("读取待加密文件失败：%1，原因：%2")
                                        .arg(sourcePath, sourceFile.errorString());
                }
                return false;
            }

            const bool finalChunk = sourceFile.atEnd();
            const QByteArray plainText = makePlainChunk(chunkIndex, payload, finalChunk);
            QByteArray cipherText;
            if (!strategy->encrypt(plainText,
                                   headerBytes,
                                   key.bytes(),
                                   currentNonce,
                                   &cipherText,
                                   errorMessage))
            {
                return false;
            }

            QByteArray cipherSizeBytes;
            appendUint32(&cipherSizeBytes, static_cast<quint32>(cipherText.size()));
            if (!writeAll(&outputFile, cipherSizeBytes, errorMessage, QStringLiteral("加密包块大小")) || !writeAll(&outputFile, cipherText, errorMessage, QStringLiteral("加密包块")))
            {
                return false;
            }

            processedBytes += static_cast<quint64>(payload.size());
            if (progressCallback)
            {
                progressCallback(processedBytes, totalBytes);
            }
            wroteFinalChunk = finalChunk;
            ++chunkIndex;
            sodium_increment(reinterpret_cast<unsigned char *>(currentNonce.data()),
                             static_cast<size_t>(currentNonce.size()));
        } while (!wroteFinalChunk);

        key.clear();
        if (!outputFile.commit())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("保存加密备份包失败：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }
        if (progressCallback)
        {
            progressCallback(totalBytes, totalBytes);
        }
        return true;
    }

    bool EncryptionArchive::decryptFile(const QString &sourcePath,
                                        const QString &targetPath,
                                        const QByteArray &password,
                                        QString *errorMessage,
                                        ProgressCallback progressCallback)
    {
        if (!ensureSodiumInitialized(errorMessage))
        {
            return false;
        }

        QFile inputFile(sourcePath);
        if (!inputFile.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取加密备份包：%1，原因：%2")
                                    .arg(sourcePath, inputFile.errorString());
            }
            return false;
        }
        EncryptedHeader header;
        if (!readHeader(&inputFile, &header, errorMessage))
        {
            return false;
        }

        if (header.version != kEncryptedFormatVersion || header.rawKdfAlgorithm != kKdfArgon2id || header.opsLimit != kKdfOpsLimit || header.memLimit != kKdfMemLimit || header.chunkSize == 0 || header.chunkSize > kPlainChunkSize || header.saltSize != crypto_pwhash_SALTBYTES || header.nonceSize == 0 || header.nonceSize > 64)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("不支持的 qbakze 加密包版本或参数异常。");
            }
            return false;
        }

        bool algorithmOk = false;
        const EncryptionAlgorithm algorithm = algorithmFromRawValue(header.rawAlgorithm, &algorithmOk);
        if (!algorithmOk)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakze 使用了不支持的加密算法。");
            }
            return false;
        }

        std::unique_ptr<EncryptionStrategy> strategy =
            EncryptionStrategyFactory::create(algorithm, errorMessage);
        if (!strategy)
        {
            return false;
        }
        if (header.nonce.size() != strategy->nonceBytes())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakze nonce 大小异常。");
            }
            return false;
        }
        const quint64 maxCipherSize = static_cast<quint64>(header.chunkSize) + static_cast<quint64>(kChunkHeaderSize) + static_cast<quint64>(strategy->macBytes());
        if (!canFitInQByteArray(maxCipherSize))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakze 加密包块大小参数异常。");
            }
            return false;
        }

        SecureByteArray key;
        if (!deriveKey(password,
                       header.salt,
                       header.opsLimit,
                       header.memLimit,
                       strategy->keyBytes(),
                       &key,
                       errorMessage))
        {
            return false;
        }

        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建解密输出目录：%1").arg(targetInfo.absolutePath());
            }
            return false;
        }

        QSaveFile outputFile(targetPath);
        if (!outputFile.open(QIODevice::WriteOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建解密输出文件：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }

        quint64 processedBytes = 0;
        quint64 chunkIndex = 0;
        bool sawFinalChunk = false;
        QByteArray currentNonce = header.nonce;
        if (progressCallback)
        {
            progressCallback(processedBytes, header.totalBytes);
        }

        while (!sawFinalChunk)
        {
            const QByteArray cipherSizeBytes = inputFile.read(4);
            if (cipherSizeBytes.size() != 4)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密备份包数据不完整。");
                }
                return false;
            }
            const quint32 cipherSize = readUint32(cipherSizeBytes, 0);
            if (cipherSize == 0)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密备份包数据不完整。");
                }
                return false;
            }
            if (cipherSize > maxCipherSize)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密备份包块大小异常。");
                }
                return false;
            }

            const QByteArray cipherText = inputFile.read(cipherSize);
            if (cipherText.size() != static_cast<qsizetype>(cipherSize))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("加密备份包块数据不完整。");
                }
                return false;
            }

            QByteArray plainText;
            if (!strategy->decrypt(cipherText,
                                   header.bytes,
                                   key.bytes(),
                                   currentNonce,
                                   &plainText,
                                   errorMessage))
            {
                return false;
            }

            QByteArray payload;
            bool finalChunk = false;
            if (!splitPlainChunk(plainText, chunkIndex, &payload, &finalChunk, errorMessage))
            {
                return false;
            }
            if (processedBytes + static_cast<quint64>(payload.size()) > header.totalBytes)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("解密结果大小超过加密包记录。");
                }
                return false;
            }
            if (!writeAll(&outputFile, payload, errorMessage, QStringLiteral("解密输出文件")))
            {
                return false;
            }

            processedBytes += static_cast<quint64>(payload.size());
            sawFinalChunk = finalChunk;
            if (progressCallback)
            {
                progressCallback(processedBytes, header.totalBytes);
            }
            ++chunkIndex;
            sodium_increment(reinterpret_cast<unsigned char *>(currentNonce.data()),
                             static_cast<size_t>(currentNonce.size()));
        }

        key.clear();
        if (processedBytes != header.totalBytes || !inputFile.atEnd())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("解密结果大小不匹配，或加密包包含多余数据。");
            }
            return false;
        }
        if (!outputFile.commit())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("保存解密输出文件失败：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }
        if (progressCallback)
        {
            progressCallback(header.totalBytes, header.totalBytes);
        }
        return true;
    }

} // namespace backup
