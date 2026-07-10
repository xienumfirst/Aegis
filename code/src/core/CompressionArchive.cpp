/**
 * @file CompressionArchive.cpp
 * @brief qbakz V2 分块压缩档案实现
 */

#include "core/CompressionArchive.h"

#include "core/CompressionStrategy.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QIODevice>
#include <QSaveFile>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>

namespace backup
{
    namespace
    {
        constexpr quint32 kFormatVersion = 2;
        constexpr quint32 kMaxBlockSize = 16U * 1024U * 1024U;
        constexpr quint8 kCompressedBlock = 0;
        constexpr quint8 kRawBlock = 1;
        constexpr qsizetype kSha256Size = 32;
        constexpr std::array<char, 8> kMagic = {'Q', 'B', 'A', 'K', 'Z', '0', '0', '2'};
        constexpr std::array<char, 8> kFooterMagic = {'Q', 'Z', 'E', 'N', 'D', '0', '0', '2'};

        void configureStream(QDataStream &stream)
        {
            stream.setVersion(QDataStream::Qt_6_5);
            stream.setByteOrder(QDataStream::LittleEndian);
        }

        bool writeAll(QIODevice *device,
                      const char *data,
                      qsizetype size,
                      const QString &label,
                      QString *errorMessage)
        {
            qsizetype offset = 0;
            while (offset < size)
            {
                const qint64 written = device->write(data + offset, size - offset);
                if (written <= 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("写入%1失败。").arg(label);
                    }
                    return false;
                }
                offset += static_cast<qsizetype>(written);
            }
            return true;
        }

        bool writeAll(QIODevice *device,
                      const QByteArray &data,
                      const QString &label,
                      QString *errorMessage)
        {
            return writeAll(device, data.constData(), data.size(), label, errorMessage);
        }

        QByteArray readExact(QIODevice *device,
                             quint32 size,
                             const QString &label,
                             QString *errorMessage)
        {
            QByteArray data;
            data.reserve(static_cast<qsizetype>(size));
            while (data.size() < static_cast<qsizetype>(size))
            {
                const qint64 remaining = static_cast<qint64>(size) - data.size();
                const QByteArray chunk = device->read(remaining);
                if (chunk.isEmpty())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("%1不完整。").arg(label);
                    }
                    return {};
                }
                data.append(chunk);
            }
            return data;
        }

        bool readAndMatch(QIODevice *device,
                          const std::array<char, 8> &expected,
                          const QString &label,
                          QString *errorMessage)
        {
            const QByteArray actual = readExact(device,
                                                static_cast<quint32>(expected.size()),
                                                label,
                                                errorMessage);
            const bool matches = actual.size() == static_cast<qsizetype>(expected.size())
                                 && std::equal(expected.begin(), expected.end(), actual.begin());
            if (!matches && errorMessage != nullptr && actual.size() == static_cast<qsizetype>(expected.size()))
            {
                *errorMessage = QStringLiteral("%1格式错误。").arg(label);
            }
            return matches;
        }

        quint64 blockCountFor(quint64 originalSize, quint32 blockSize)
        {
            if (originalSize == 0)
            {
                return 0;
            }
            return originalSize / blockSize + (originalSize % blockSize == 0 ? 0 : 1);
        }

        CompressionAlgorithm algorithmFromRawValue(quint8 rawAlgorithm, bool *ok)
        {
            switch (rawAlgorithm)
            {
            case static_cast<quint8>(CompressionAlgorithm::Rle):
                *ok = true;
                return CompressionAlgorithm::Rle;
            case static_cast<quint8>(CompressionAlgorithm::Huffman):
                *ok = true;
                return CompressionAlgorithm::Huffman;
            case static_cast<quint8>(CompressionAlgorithm::Deflate):
                *ok = true;
                return CompressionAlgorithm::Deflate;
            case static_cast<quint8>(CompressionAlgorithm::Lz4):
                *ok = true;
                return CompressionAlgorithm::Lz4;
            default:
                *ok = false;
                return CompressionAlgorithm::Deflate;
            }
        }

        bool validateBlockHeader(quint8 mode,
                                 quint32 rawSize,
                                 quint32 storedSize,
                                 quint32 expectedRawSize,
                                 quint64 blockIndex,
                                 QString *errorMessage)
        {
            if (rawSize != expectedRawSize || rawSize == 0)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("qbakz 第 %1 块原始大小异常。")
                                        .arg(blockIndex + 1);
                }
                return false;
            }
            if (mode != kCompressedBlock && mode != kRawBlock)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("qbakz 第 %1 块存储模式无效。")
                                        .arg(blockIndex + 1);
                }
                return false;
            }
            if (storedSize == 0 || storedSize > rawSize)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("qbakz 第 %1 块存储大小异常。")
                                        .arg(blockIndex + 1);
                }
                return false;
            }
            if ((mode == kRawBlock && storedSize != rawSize)
                || (mode == kCompressedBlock && storedSize >= rawSize))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("qbakz 第 %1 块大小与存储模式不匹配。")
                                        .arg(blockIndex + 1);
                }
                return false;
            }
            return true;
        }
    } // namespace

    bool CompressionArchive::isCompressedPath(const QString &path)
    {
        return QFileInfo(path).suffix().compare(QString::fromLatin1(kExtension),
                                                Qt::CaseInsensitive)
               == 0;
    }

    bool CompressionArchive::compressFile(const QString &sourcePath,
                                          const QString &targetPath,
                                          CompressionAlgorithm algorithm,
                                          QString *errorMessage,
                                          ProgressCallback progressCallback)
    {
        if (errorMessage != nullptr)
        {
            errorMessage->clear();
        }

        std::unique_ptr<CompressionStrategy> strategy =
            CompressionStrategyFactory::create(algorithm, errorMessage);
        if (!strategy)
        {
            return false;
        }

        QFile sourceFile(sourcePath);
        if (!sourceFile.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取待压缩文件：%1，原因：%2")
                                    .arg(sourcePath, sourceFile.errorString());
            }
            return false;
        }
        if (sourceFile.size() < 0)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法获取待压缩文件大小：%1").arg(sourcePath);
            }
            return false;
        }

        const quint64 originalSize = static_cast<quint64>(sourceFile.size());
        const quint32 blockSize = kDefaultBlockSize;
        const quint64 blockCount = blockCountFor(originalSize, blockSize);

        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建压缩包输出目录：%1")
                                    .arg(targetInfo.absolutePath());
            }
            return false;
        }

        QSaveFile outputFile(targetPath);
        if (!outputFile.open(QIODevice::WriteOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建压缩包：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }

        if (!writeAll(&outputFile,
                      kMagic.data(),
                      static_cast<qsizetype>(kMagic.size()),
                      QStringLiteral("qbakz 文件头"),
                      errorMessage))
        {
            return false;
        }

        QDataStream stream(&outputFile);
        configureStream(stream);
        stream << kFormatVersion
               << static_cast<quint8>(algorithm)
               << originalSize
               << blockSize
               << blockCount;
        if (stream.status() != QDataStream::Ok)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("写入 qbakz 文件头失败。");
            }
            return false;
        }

        QCryptographicHash sourceHash(QCryptographicHash::Sha256);
        quint64 processedBytes = 0;
        if (progressCallback)
        {
            progressCallback(processedBytes, originalSize);
        }

        for (quint64 blockIndex = 0; blockIndex < blockCount; ++blockIndex)
        {
            const quint32 rawSize = static_cast<quint32>(
                qMin<quint64>(blockSize, originalSize - processedBytes));
            const QByteArray rawBlock = readExact(&sourceFile,
                                                  rawSize,
                                                  QStringLiteral("待压缩文件数据"),
                                                  errorMessage);
            if (rawBlock.size() != static_cast<qsizetype>(rawSize))
            {
                return false;
            }

            sourceHash.addData(rawBlock);
            const QByteArray compressedBlock = strategy->compress(rawBlock, errorMessage);
            if (compressedBlock.isEmpty())
            {
                if (errorMessage != nullptr && errorMessage->isEmpty())
                {
                    *errorMessage = QStringLiteral("第 %1 块压缩失败。").arg(blockIndex + 1);
                }
                return false;
            }

            const bool storeRaw = compressedBlock.size() >= rawBlock.size();
            const quint8 mode = storeRaw ? kRawBlock : kCompressedBlock;
            const QByteArray &storedBlock = storeRaw ? rawBlock : compressedBlock;
            if (storedBlock.size() > static_cast<qsizetype>(std::numeric_limits<quint32>::max()))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("压缩块大小超出格式限制。");
                }
                return false;
            }

            stream << mode
                   << rawSize
                   << static_cast<quint32>(storedBlock.size());
            if (stream.status() != QDataStream::Ok
                || !writeAll(&outputFile,
                             storedBlock,
                             QStringLiteral("qbakz 压缩块"),
                             errorMessage))
            {
                if (stream.status() != QDataStream::Ok && errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("写入 qbakz 块头失败。");
                }
                return false;
            }

            processedBytes += rawSize;
            if (progressCallback)
            {
                progressCallback(processedBytes, originalSize);
            }
        }

        if (!sourceFile.atEnd())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("待压缩文件在压缩过程中发生了大小变化。");
            }
            return false;
        }

        const QByteArray hash = sourceHash.result();
        if (hash.size() != kSha256Size
            || !writeAll(&outputFile,
                         kFooterMagic.data(),
                         static_cast<qsizetype>(kFooterMagic.size()),
                         QStringLiteral("qbakz 文件尾"),
                         errorMessage)
            || !writeAll(&outputFile,
                         hash,
                         QStringLiteral("qbakz SHA-256"),
                         errorMessage))
        {
            return false;
        }

        if (!outputFile.commit())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("保存压缩包失败：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }
        if (progressCallback)
        {
            progressCallback(originalSize, originalSize);
        }
        return true;
    }

    bool CompressionArchive::decompressFile(const QString &sourcePath,
                                            const QString &targetPath,
                                            QString *errorMessage,
                                            ProgressCallback progressCallback)
    {
        if (errorMessage != nullptr)
        {
            errorMessage->clear();
        }

        QFile inputFile(sourcePath);
        if (!inputFile.open(QIODevice::ReadOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法读取压缩包：%1，原因：%2")
                                    .arg(sourcePath, inputFile.errorString());
            }
            return false;
        }

        if (!readAndMatch(&inputFile,
                          kMagic,
                          QStringLiteral("qbakz 文件头"),
                          errorMessage))
        {
            if (errorMessage != nullptr && errorMessage->isEmpty())
            {
                *errorMessage = QStringLiteral("压缩包格式错误或不是新版 qbakz 文件：%1")
                                    .arg(sourcePath);
            }
            return false;
        }

        QDataStream stream(&inputFile);
        configureStream(stream);
        quint32 version = 0;
        quint8 rawAlgorithm = 0;
        quint64 originalSize = 0;
        quint32 blockSize = 0;
        quint64 blockCount = 0;
        stream >> version >> rawAlgorithm >> originalSize >> blockSize >> blockCount;
        if (stream.status() != QDataStream::Ok || version != kFormatVersion)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("不支持的 qbakz 压缩包版本。");
            }
            return false;
        }
        if (blockSize == 0 || blockSize > kMaxBlockSize
            || blockCount != blockCountFor(originalSize, blockSize))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 分块参数异常。");
            }
            return false;
        }

        bool algorithmOk = false;
        const CompressionAlgorithm algorithm = algorithmFromRawValue(rawAlgorithm, &algorithmOk);
        if (!algorithmOk)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 使用了不支持的压缩算法。");
            }
            return false;
        }

        std::unique_ptr<CompressionStrategy> strategy =
            CompressionStrategyFactory::create(algorithm, errorMessage);
        if (!strategy)
        {
            return false;
        }

        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建解压输出目录：%1")
                                    .arg(targetInfo.absolutePath());
            }
            return false;
        }

        QSaveFile outputFile(targetPath);
        if (!outputFile.open(QIODevice::WriteOnly))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建解压输出文件：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }

        QCryptographicHash outputHash(QCryptographicHash::Sha256);
        quint64 processedBytes = 0;
        if (progressCallback)
        {
            progressCallback(processedBytes, originalSize);
        }

        for (quint64 blockIndex = 0; blockIndex < blockCount; ++blockIndex)
        {
            quint8 mode = 0;
            quint32 rawSize = 0;
            quint32 storedSize = 0;
            stream >> mode >> rawSize >> storedSize;
            if (stream.status() != QDataStream::Ok)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("qbakz 第 %1 块头不完整。")
                                        .arg(blockIndex + 1);
                }
                return false;
            }

            const quint32 expectedRawSize = static_cast<quint32>(
                qMin<quint64>(blockSize, originalSize - processedBytes));
            if (!validateBlockHeader(mode,
                                     rawSize,
                                     storedSize,
                                     expectedRawSize,
                                     blockIndex,
                                     errorMessage))
            {
                return false;
            }

            const QByteArray storedBlock = readExact(&inputFile,
                                                     storedSize,
                                                     QStringLiteral("qbakz 压缩块数据"),
                                                     errorMessage);
            if (storedBlock.size() != static_cast<qsizetype>(storedSize))
            {
                return false;
            }

            QByteArray rawBlock;
            if (mode == kRawBlock)
            {
                rawBlock = storedBlock;
            }
            else
            {
                rawBlock = strategy->decompress(storedBlock,
                                                static_cast<qsizetype>(rawSize),
                                                errorMessage);
            }
            if (rawBlock.size() != static_cast<qsizetype>(rawSize))
            {
                if (errorMessage != nullptr && errorMessage->isEmpty())
                {
                    *errorMessage = QStringLiteral("qbakz 第 %1 块解压结果大小不匹配。")
                                        .arg(blockIndex + 1);
                }
                return false;
            }

            outputHash.addData(rawBlock);
            if (!writeAll(&outputFile,
                          rawBlock,
                          QStringLiteral("解压输出数据"),
                          errorMessage))
            {
                return false;
            }

            processedBytes += rawSize;
            if (progressCallback)
            {
                progressCallback(processedBytes, originalSize);
            }
        }

        if (processedBytes != originalSize
            || !readAndMatch(&inputFile,
                             kFooterMagic,
                             QStringLiteral("qbakz 文件尾"),
                             errorMessage))
        {
            if (errorMessage != nullptr && errorMessage->isEmpty())
            {
                *errorMessage = QStringLiteral("qbakz 文件尾不完整或格式错误。");
            }
            return false;
        }

        const QByteArray expectedHash = readExact(&inputFile,
                                                  static_cast<quint32>(kSha256Size),
                                                  QStringLiteral("qbakz SHA-256"),
                                                  errorMessage);
        if (expectedHash.size() != kSha256Size || expectedHash != outputHash.result())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 解压校验失败，压缩包可能已损坏。");
            }
            return false;
        }
        if (!inputFile.atEnd())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 压缩包包含多余数据。");
            }
            return false;
        }

        if (!outputFile.commit())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("保存解压输出文件失败：%1，原因：%2")
                                    .arg(targetPath, outputFile.errorString());
            }
            return false;
        }
        if (progressCallback)
        {
            progressCallback(originalSize, originalSize);
        }
        return true;
    }
} // namespace backup
