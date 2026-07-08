#pragma once

#include "core/BackupTypes.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <functional>
#include <memory>

namespace backup {

class EncryptionStrategy
{
public:
    virtual ~EncryptionStrategy() = default;

    virtual EncryptionAlgorithm algorithm() const = 0;
    virtual QString displayName() const = 0;
    virtual qsizetype keyBytes() const = 0;
    virtual qsizetype nonceBytes() const = 0;
    virtual qsizetype macBytes() const = 0;

    virtual bool encrypt(const QByteArray &plainText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *cipherText,
                         QString *errorMessage) const = 0;
    virtual bool decrypt(const QByteArray &cipherText,
                         const QByteArray &associatedData,
                         const QByteArray &key,
                         const QByteArray &nonce,
                         QByteArray *plainText,
                         QString *errorMessage) const = 0;
};

class EncryptionStrategyFactory
{
public:
    static QList<EncryptionAlgorithm> supportedAlgorithms();
    static QString displayName(EncryptionAlgorithm algorithm);
    static std::unique_ptr<EncryptionStrategy> create(EncryptionAlgorithm algorithm,
                                                      QString *errorMessage);
};

class EncryptionArchive
{
public:
    using ProgressCallback = std::function<void(quint64, quint64)>;

    static constexpr const char *kExtension = "qbakze";

    static bool isEncryptedPath(const QString &path);
    static bool encryptFile(const QString &sourcePath,
                            const QString &targetPath,
                            const QByteArray &password,
                            EncryptionAlgorithm algorithm,
                            QString *errorMessage,
                            ProgressCallback progressCallback = {});
    static bool decryptFile(const QString &sourcePath,
                            const QString &targetPath,
                            const QByteArray &password,
                            QString *errorMessage,
                            ProgressCallback progressCallback = {});
};

} // namespace backup
