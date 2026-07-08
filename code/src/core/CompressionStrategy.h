#pragma once

#include "core/BackupTypes.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <memory>
#include <functional>

namespace backup {

class CompressionStrategy
{
public:
    virtual ~CompressionStrategy() = default;

    virtual CompressionAlgorithm algorithm() const = 0;
    virtual QString displayName() const = 0;
    virtual QByteArray compress(const QByteArray &input, QString *errorMessage) const = 0;
    virtual QByteArray decompress(const QByteArray &input, QString *errorMessage) const = 0;
    virtual QByteArray decompress(const QByteArray &input,
                                  qsizetype originalSize,
                                  QString *errorMessage) const
    {
        (void)originalSize;
        return decompress(input, errorMessage);
    }
};

class CompressionStrategyFactory
{
public:
    static QList<CompressionAlgorithm> supportedAlgorithms();
    static QString displayName(CompressionAlgorithm algorithm);
    static std::unique_ptr<CompressionStrategy> create(CompressionAlgorithm algorithm,
                                                       QString *errorMessage);
};

class CompressionArchive
{
public:
    using ProgressCallback = std::function<void(quint64, quint64)>;

    static constexpr const char *kExtension = "qbakz";

    static bool isCompressedPath(const QString &path);
    static bool compressFile(const QString &sourcePath,
                             const QString &targetPath,
                             CompressionAlgorithm algorithm,
                             QString *errorMessage,
                             ProgressCallback progressCallback = {});
    static bool decompressFile(const QString &sourcePath,
                               const QString &targetPath,
                               QString *errorMessage,
                               ProgressCallback progressCallback = {});
};

} // namespace backup
