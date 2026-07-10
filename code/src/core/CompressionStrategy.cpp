/**
 * @file CompressionStrategy.cpp
 * @brief 压缩算法策略的实现
 *
 * 实现了多种压缩算法：
 * - RLE（游程编码）：简单的无损压缩，适合重复数据
 * - Huffman编码：基于符号频率的压缩
 * - DEFLATE：标准的zlib兼容压缩
 * - LZ4：快速的实时压缩算法
 *
 * 还实现了CompressionArchive，用于创建和解压压缩档案文件(.qbakz格式)。
 */

#include "core/CompressionStrategy.h"

#include <QBuffer>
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
#include <queue>
#include <vector>

#include <lz4.h>

namespace backup
{
    namespace
    {

        /// 压缩档案文件格式版本号
        constexpr quint32 kCompressedFormatVersion = 1;
        /// 读取文件时的缓冲区大小（1MB）
        constexpr qsizetype kReadBufferSize = 1024 * 1024;
        /// 压缩档案文件的魔数（magic number）
        constexpr char kCompressedMagic[] = {'Q', 'B', 'A', 'K', 'Z', '0', '0', '1'};

        using ProgressCallback = CompressionArchive::ProgressCallback;

        void configureStream(QDataStream &stream)
        {
            stream.setVersion(QDataStream::Qt_6_5);
            stream.setByteOrder(QDataStream::LittleEndian);
        }

        bool readMagic(QIODevice *device)
        {
            char magic[sizeof(kCompressedMagic)] = {};
            return device->read(magic, sizeof(kCompressedMagic)) == sizeof(kCompressedMagic) && std::equal(std::begin(kCompressedMagic), std::end(kCompressedMagic), std::begin(magic));
        }

        QString sha256Hex(const QByteArray &data)
        {
            return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        }

        bool canFitInQByteArray(quint64 size);

        void reportStageProgress(const ProgressCallback &progressCallback,
                                 int stageStart,
                                 int stageSpan,
                                 quint64 processed,
                                 quint64 total)
        {
            if (!progressCallback)
            {
                return;
            }
            if (total == 0)
            {
                progressCallback(static_cast<quint64>(stageStart + stageSpan), 100);
                return;
            }

            const quint64 scaled = (processed * static_cast<quint64>(stageSpan)) / total;
            progressCallback(static_cast<quint64>(stageStart) + scaled, 100);
        }

        QByteArray readAllBytes(const QString &path,
                                QString *errorMessage,
                                const ProgressCallback &progressCallback = {},
                                int progressStart = 0,
                                int progressSpan = 100)
        {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法读取文件：%1，原因：%2").arg(path, file.errorString());
                }
                return {};
            }

            QByteArray data;
            const quint64 totalBytes = static_cast<quint64>(QFileInfo(path).size());
            quint64 processedBytes = 0;
            reportStageProgress(progressCallback, progressStart, progressSpan, processedBytes, totalBytes);
            while (!file.atEnd())
            {
                const QByteArray chunk = file.read(kReadBufferSize);
                if (chunk.isEmpty() && file.error() != QFileDevice::NoError)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("读取文件失败：%1，原因：%2").arg(path, file.errorString());
                    }
                    return {};
                }
                data.append(chunk);
                processedBytes += static_cast<quint64>(chunk.size());
                reportStageProgress(progressCallback, progressStart, progressSpan, processedBytes, totalBytes);
            }
            return data;
        }

        QByteArray readBytes(QIODevice *device,
                             quint64 size,
                             QString *errorMessage,
                             const ProgressCallback &progressCallback = {},
                             int progressStart = 0,
                             int progressSpan = 100)
        {
            QByteArray data;
            if (!canFitInQByteArray(size))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("待读取数据过大。");
                }
                return {};
            }
            data.reserve(static_cast<qsizetype>(size));

            quint64 processedBytes = 0;
            reportStageProgress(progressCallback, progressStart, progressSpan, processedBytes, size);
            while (processedBytes < size)
            {
                const qint64 requestedSize = static_cast<qint64>(
                    qMin<quint64>(size - processedBytes, static_cast<quint64>(kReadBufferSize)));
                const QByteArray chunk = device->read(requestedSize);
                if (chunk.isEmpty())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("压缩包数据不完整。");
                    }
                    return {};
                }
                data.append(chunk);
                processedBytes += static_cast<quint64>(chunk.size());
                reportStageProgress(progressCallback, progressStart, progressSpan, processedBytes, size);
            }
            return data;
        }

        bool writeBytes(QIODevice *device,
                        const QByteArray &data,
                        QString *errorMessage,
                        const QString &label,
                        const ProgressCallback &progressCallback = {},
                        int progressStart = 0,
                        int progressSpan = 100)
        {
            quint64 processedBytes = 0;
            const quint64 totalBytes = static_cast<quint64>(data.size());
            reportStageProgress(progressCallback, progressStart, progressSpan, processedBytes, totalBytes);
            while (processedBytes < totalBytes)
            {
                const qsizetype offset = static_cast<qsizetype>(processedBytes);
                const qsizetype chunkSize = static_cast<qsizetype>(
                    qMin<quint64>(totalBytes - processedBytes, static_cast<quint64>(kReadBufferSize)));
                const qint64 written = device->write(data.constData() + offset, chunkSize);
                if (written != chunkSize)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("写入%1失败。").arg(label);
                    }
                    return false;
                }
                processedBytes += static_cast<quint64>(written);
                reportStageProgress(progressCallback, progressStart, progressSpan, processedBytes, totalBytes);
            }
            return true;
        }

        bool canFitInQByteArray(quint64 size)
        {
            return size <= static_cast<quint64>(std::numeric_limits<qsizetype>::max());
        }

        class RleCompressionStrategy final : public CompressionStrategy
        {
        public:
            CompressionAlgorithm algorithm() const override
            {
                return CompressionAlgorithm::Rle;
            }

            QString displayName() const override
            {
                return QStringLiteral("RLE");
            }

            QByteArray compress(const QByteArray &input, QString *errorMessage) const override
            {
                Q_UNUSED(errorMessage);

                QByteArray output;
                output.reserve(input.size());
                qsizetype index = 0;
                while (index < input.size())
                {
                    const char value = input.at(index);
                    quint8 count = 1;
                    while (index + count < input.size() && input.at(index + count) == value && count < std::numeric_limits<quint8>::max())
                    {
                        ++count;
                    }
                    output.append(static_cast<char>(count));
                    output.append(value);
                    index += count;
                }
                return output;
            }

            QByteArray decompress(const QByteArray &input, QString *errorMessage) const override
            {
                if (input.size() % 2 != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("RLE 压缩数据长度非法。");
                    }
                    return {};
                }

                QByteArray output;
                for (qsizetype index = 0; index < input.size(); index += 2)
                {
                    const quint8 count = static_cast<quint8>(input.at(index));
                    if (count == 0)
                    {
                        if (errorMessage != nullptr)
                        {
                            *errorMessage = QStringLiteral("RLE 压缩数据包含 0 长度游程。");
                        }
                        return {};
                    }
                    output.append(QByteArray(static_cast<qsizetype>(count), input.at(index + 1)));
                }
                return output;
            }
        };

        struct HuffmanNode
        {
            quint64 frequency = 0;
            int symbol = -1;
            int left = -1;
            int right = -1;
            int lowestSymbol = 0;
        };

        struct HuffmanQueueItem
        {
            quint64 frequency = 0;
            int nodeIndex = -1;
            int lowestSymbol = 0;
        };

        struct HuffmanQueueCompare
        {
            bool operator()(const HuffmanQueueItem &left, const HuffmanQueueItem &right) const
            {
                if (left.frequency == right.frequency)
                {
                    return left.lowestSymbol > right.lowestSymbol;
                }
                return left.frequency > right.frequency;
            }
        };

        using HuffmanCodeTable = std::array<QVector<bool>, 256>;

        int buildHuffmanTree(const std::array<quint64, 256> &frequencies,
                             std::vector<HuffmanNode> *nodes)
        {
            nodes->clear();
            std::priority_queue<HuffmanQueueItem,
                                std::vector<HuffmanQueueItem>,
                                HuffmanQueueCompare>
                queue;

            for (int symbol = 0; symbol < 256; ++symbol)
            {
                if (frequencies[static_cast<size_t>(symbol)] == 0)
                {
                    continue;
                }

                HuffmanNode node;
                node.frequency = frequencies[static_cast<size_t>(symbol)];
                node.symbol = symbol;
                node.lowestSymbol = symbol;
                nodes->push_back(node);
                queue.push({node.frequency, static_cast<int>(nodes->size() - 1), symbol});
            }

            if (queue.empty())
            {
                return -1;
            }

            while (queue.size() > 1)
            {
                const HuffmanQueueItem left = queue.top();
                queue.pop();
                const HuffmanQueueItem right = queue.top();
                queue.pop();

                HuffmanNode parent;
                parent.frequency = left.frequency + right.frequency;
                parent.left = left.nodeIndex;
                parent.right = right.nodeIndex;
                parent.lowestSymbol = qMin(left.lowestSymbol, right.lowestSymbol);
                nodes->push_back(parent);
                queue.push({parent.frequency,
                            static_cast<int>(nodes->size() - 1),
                            parent.lowestSymbol});
            }

            return queue.top().nodeIndex;
        }

        void buildHuffmanCodes(const std::vector<HuffmanNode> &nodes,
                               int nodeIndex,
                               QVector<bool> *prefix,
                               HuffmanCodeTable *codes)
        {
            const HuffmanNode &node = nodes[static_cast<size_t>(nodeIndex)];
            if (node.symbol >= 0)
            {
                if (prefix->isEmpty())
                {
                    prefix->append(false);
                }
                (*codes)[static_cast<size_t>(node.symbol)] = *prefix;
                return;
            }

            prefix->append(false);
            buildHuffmanCodes(nodes, node.left, prefix, codes);
            prefix->removeLast();

            prefix->append(true);
            buildHuffmanCodes(nodes, node.right, prefix, codes);
            prefix->removeLast();
        }

        class HuffmanCompressionStrategy final : public CompressionStrategy
        {
        public:
            CompressionAlgorithm algorithm() const override
            {
                return CompressionAlgorithm::Huffman;
            }

            QString displayName() const override
            {
                return QStringLiteral("Huffman");
            }

            QByteArray compress(const QByteArray &input, QString *errorMessage) const override
            {
                Q_UNUSED(errorMessage);
                if (input.isEmpty())
                {
                    return {};
                }

                std::array<quint64, 256> frequencies = {};
                for (unsigned char byte : input)
                {
                    ++frequencies[byte];
                }

                std::vector<HuffmanNode> nodes;
                const int root = buildHuffmanTree(frequencies, &nodes);

                HuffmanCodeTable codes;
                QVector<bool> prefix;
                buildHuffmanCodes(nodes, root, &prefix, &codes);

                QByteArray encodedBytes;
                uchar currentByte = 0;
                int bitIndex = 0;
                for (unsigned char byte : input)
                {
                    const QVector<bool> &code = codes[byte];
                    for (bool bit : code)
                    {
                        if (bit)
                        {
                            currentByte |= static_cast<uchar>(1U << (7 - bitIndex));
                        }
                        ++bitIndex;
                        if (bitIndex == 8)
                        {
                            encodedBytes.append(static_cast<char>(currentByte));
                            currentByte = 0;
                            bitIndex = 0;
                        }
                    }
                }
                if (bitIndex > 0)
                {
                    encodedBytes.append(static_cast<char>(currentByte));
                }

                QByteArray output;
                QDataStream stream(&output, QIODevice::WriteOnly);
                configureStream(stream);
                for (quint64 frequency : frequencies)
                {
                    stream << frequency;
                }
                stream << encodedBytes;
                return output;
            }

            QByteArray decompress(const QByteArray &input, QString *errorMessage) const override
            {
                if (input.isEmpty())
                {
                    return {};
                }

                QBuffer buffer;
                buffer.setData(input);
                buffer.open(QIODevice::ReadOnly);
                QDataStream stream(&buffer);
                configureStream(stream);

                std::array<quint64, 256> frequencies = {};
                quint64 totalSymbols = 0;
                for (quint64 &frequency : frequencies)
                {
                    stream >> frequency;
                    if (stream.status() != QDataStream::Ok)
                    {
                        if (errorMessage != nullptr)
                        {
                            *errorMessage = QStringLiteral("Huffman 压缩数据格式错误。");
                        }
                        return {};
                    }
                    if (frequency > std::numeric_limits<quint64>::max() - totalSymbols)
                    {
                        if (errorMessage != nullptr)
                        {
                            *errorMessage = QStringLiteral("Huffman 频率表溢出。");
                        }
                        return {};
                    }
                    totalSymbols += frequency;
                }

                QByteArray encodedBytes;
                stream >> encodedBytes;
                if (stream.status() != QDataStream::Ok)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("Huffman 压缩数据格式错误。");
                    }
                    return {};
                }
                if (!canFitInQByteArray(totalSymbols))
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("Huffman 解压结果过大。");
                    }
                    return {};
                }

                std::vector<HuffmanNode> nodes;
                const int root = buildHuffmanTree(frequencies, &nodes);
                if (root < 0)
                {
                    if (totalSymbols == 0)
                    {
                        return {};
                    }
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("Huffman 频率表无效。");
                    }
                    return {};
                }

                const HuffmanNode &rootNode = nodes[static_cast<size_t>(root)];
                if (rootNode.symbol >= 0)
                {
                    return QByteArray(static_cast<qsizetype>(totalSymbols),
                                      static_cast<char>(rootNode.symbol));
                }

                QByteArray output;
                output.reserve(static_cast<qsizetype>(totalSymbols));
                int currentNode = root;
                for (unsigned char byte : encodedBytes)
                {
                    for (int bitIndex = 0; bitIndex < 8; ++bitIndex)
                    {
                        const bool bit = (byte & static_cast<uchar>(1U << (7 - bitIndex))) != 0;
                        const HuffmanNode &node = nodes[static_cast<size_t>(currentNode)];
                        currentNode = bit ? node.right : node.left;
                        if (currentNode < 0)
                        {
                            if (errorMessage != nullptr)
                            {
                                *errorMessage = QStringLiteral("Huffman 压缩数据包含无效路径。");
                            }
                            return {};
                        }

                        const HuffmanNode &nextNode = nodes[static_cast<size_t>(currentNode)];
                        if (nextNode.symbol >= 0)
                        {
                            output.append(static_cast<char>(nextNode.symbol));
                            if (static_cast<quint64>(output.size()) == totalSymbols)
                            {
                                return output;
                            }
                            currentNode = root;
                        }
                    }
                }

                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("Huffman 压缩数据不完整。");
                }
                return {};
            }
        };

        class DeflateCompressionStrategy final : public CompressionStrategy
        {
        public:
            CompressionAlgorithm algorithm() const override
            {
                return CompressionAlgorithm::Deflate;
            }

            QString displayName() const override
            {
                return QStringLiteral("Deflate");
            }

            QByteArray compress(const QByteArray &input, QString *errorMessage) const override
            {
                Q_UNUSED(errorMessage);
                return qCompress(input, 9);
            }

            QByteArray decompress(const QByteArray &input, QString *errorMessage) const override
            {
                const QByteArray output = qUncompress(input);
                if (output.isEmpty() && !input.isEmpty())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("Deflate 解压失败，压缩数据可能已损坏。");
                    }
                    return {};
                }
                return output;
            }
        };

        class Lz4CompressionStrategy final : public CompressionStrategy
        {
        public:
            CompressionAlgorithm algorithm() const override
            {
                return CompressionAlgorithm::Lz4;
            }

            QString displayName() const override
            {
                return QStringLiteral("LZ4");
            }

            QByteArray compress(const QByteArray &input, QString *errorMessage) const override
            {
                if (input.isEmpty())
                {
                    return {};
                }
                if (input.size() > std::numeric_limits<int>::max())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("LZ4 单块压缩输入过大。");
                    }
                    return {};
                }

                const int sourceSize = static_cast<int>(input.size());
                const int maxCompressedSize = LZ4_compressBound(sourceSize);
                if (maxCompressedSize <= 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("LZ4 计算压缩缓冲区大小失败。");
                    }
                    return {};
                }

                QByteArray output(maxCompressedSize, Qt::Uninitialized);
                const int compressedSize = LZ4_compress_default(input.constData(),
                                                                output.data(),
                                                                sourceSize,
                                                                maxCompressedSize);
                if (compressedSize <= 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("LZ4 压缩失败。");
                    }
                    return {};
                }

                output.resize(compressedSize);
                return output;
            }

            QByteArray decompress(const QByteArray &input, QString *errorMessage) const override
            {
                Q_UNUSED(input);
                Q_UNUSED(errorMessage);
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("LZ4 解压需要原始大小，请通过 CompressionArchive 解压。");
                }
                return {};
            }

            QByteArray decompress(const QByteArray &input,
                                  qsizetype originalSize,
                                  QString *errorMessage) const override
            {
                if (originalSize == 0)
                {
                    return {};
                }
                if (originalSize > std::numeric_limits<int>::max() || input.size() > std::numeric_limits<int>::max())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("LZ4 单块解压数据过大。");
                    }
                    return {};
                }

                QByteArray output(originalSize, Qt::Uninitialized);
                const int decodedSize = LZ4_decompress_safe(input.constData(),
                                                            output.data(),
                                                            static_cast<int>(input.size()),
                                                            static_cast<int>(originalSize));
                if (decodedSize != originalSize)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("LZ4 解压失败，压缩数据可能已损坏。");
                    }
                    return {};
                }
                return output;
            }
        };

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

    } // namespace

    QList<CompressionAlgorithm> CompressionStrategyFactory::supportedAlgorithms()
    {
        return {CompressionAlgorithm::Rle,
                CompressionAlgorithm::Huffman,
                CompressionAlgorithm::Deflate,
                CompressionAlgorithm::Lz4};
    }

    QString CompressionStrategyFactory::displayName(CompressionAlgorithm algorithm)
    {
        switch (algorithm)
        {
        case CompressionAlgorithm::Rle:
            return QStringLiteral("RLE");
        case CompressionAlgorithm::Huffman:
            return QStringLiteral("Huffman");
        case CompressionAlgorithm::Deflate:
            return QStringLiteral("Deflate");
        case CompressionAlgorithm::Lz4:
            return QStringLiteral("LZ4");
        }
        return QStringLiteral("Unknown");
    }

    std::unique_ptr<CompressionStrategy> CompressionStrategyFactory::create(CompressionAlgorithm algorithm,
                                                                            QString *errorMessage)
    {
        switch (algorithm)
        {
        case CompressionAlgorithm::Rle:
            return std::make_unique<RleCompressionStrategy>();
        case CompressionAlgorithm::Huffman:
            return std::make_unique<HuffmanCompressionStrategy>();
        case CompressionAlgorithm::Deflate:
            return std::make_unique<DeflateCompressionStrategy>();
        case CompressionAlgorithm::Lz4:
            return std::make_unique<Lz4CompressionStrategy>();
        }

        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("不支持的压缩算法。");
        }
        return nullptr;
    }

    bool CompressionArchive::isCompressedPath(const QString &path)
    {
        return QFileInfo(path).suffix().compare(QString::fromLatin1(kExtension), Qt::CaseInsensitive) == 0;
    }

    bool CompressionArchive::compressFile(const QString &sourcePath,
                                          const QString &targetPath,
                                          CompressionAlgorithm algorithm,
                                          QString *errorMessage,
                                          ProgressCallback progressCallback)
    {
        if (progressCallback)
        {
            progressCallback(0, 100);
        }

        const QByteArray input = readAllBytes(sourcePath, errorMessage, progressCallback, 0, 40);
        if (input.isEmpty() && QFileInfo(sourcePath).size() != 0)
        {
            return false;
        }

        std::unique_ptr<CompressionStrategy> strategy =
            CompressionStrategyFactory::create(algorithm, errorMessage);
        if (!strategy)
        {
            return false;
        }

        const QByteArray compressed = strategy->compress(input, errorMessage);
        if (compressed.isEmpty() && !input.isEmpty())
        {
            return false;
        }
        if (progressCallback)
        {
            progressCallback(70, 100);
        }

        const QString inputHash = sha256Hex(input);
        if (progressCallback)
        {
            progressCallback(85, 100);
        }

        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建压缩包输出目录：%1").arg(targetInfo.absolutePath());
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

        if (outputFile.write(kCompressedMagic, sizeof(kCompressedMagic)) != sizeof(kCompressedMagic))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("写入压缩包头失败：%1").arg(targetPath);
            }
            return false;
        }

        QDataStream stream(&outputFile);
        configureStream(stream);
        stream << kCompressedFormatVersion
               << static_cast<quint8>(algorithm)
               << static_cast<quint64>(input.size())
               << static_cast<quint64>(compressed.size())
               << inputHash;
        if (stream.status() != QDataStream::Ok)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("写入压缩包索引失败：%1").arg(targetPath);
            }
            return false;
        }

        if (!writeBytes(&outputFile,
                        compressed,
                        errorMessage,
                        QStringLiteral("压缩包数据"),
                        progressCallback,
                        85,
                        15))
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
            progressCallback(100, 100);
        }
        return true;
    }

    bool CompressionArchive::decompressFile(const QString &sourcePath,
                                            const QString &targetPath,
                                            QString *errorMessage,
                                            ProgressCallback progressCallback)
    {
        if (progressCallback)
        {
            progressCallback(0, 100);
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

        if (!readMagic(&inputFile))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("压缩包格式错误或不是 qbakz 文件：%1").arg(sourcePath);
            }
            return false;
        }

        QDataStream stream(&inputFile);
        configureStream(stream);

        quint32 version = 0;
        quint8 rawAlgorithm = 0;
        quint64 originalSize = 0;
        quint64 compressedSize = 0;
        QString expectedHash;
        stream >> version >> rawAlgorithm >> originalSize >> compressedSize >> expectedHash;
        if (stream.status() != QDataStream::Ok || version != kCompressedFormatVersion)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("不支持的 qbakz 压缩包版本。");
            }
            return false;
        }
        if (!canFitInQByteArray(originalSize) || !canFitInQByteArray(compressedSize))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 压缩包数据过大。");
            }
            return false;
        }

        bool algorithmOk = false;
        const CompressionAlgorithm algorithm = algorithmFromRawValue(rawAlgorithm, &algorithmOk);
        if (!algorithmOk)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 压缩包使用了不支持的压缩算法。");
            }
            return false;
        }

        const QByteArray compressed = readBytes(&inputFile,
                                                compressedSize,
                                                errorMessage,
                                                progressCallback,
                                                0,
                                                35);
        if (static_cast<quint64>(compressed.size()) != compressedSize)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 压缩包数据不完整。");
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

        std::unique_ptr<CompressionStrategy> strategy =
            CompressionStrategyFactory::create(algorithm, errorMessage);
        if (!strategy)
        {
            return false;
        }

        const QByteArray decompressed = strategy->decompress(compressed,
                                                             static_cast<qsizetype>(originalSize),
                                                             errorMessage);
        if (static_cast<quint64>(decompressed.size()) != originalSize)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 解压结果大小不匹配。");
            }
            return false;
        }
        if (progressCallback)
        {
            progressCallback(70, 100);
        }

        if (sha256Hex(decompressed) != expectedHash)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("qbakz 解压校验失败，压缩包可能已损坏。");
            }
            return false;
        }
        if (progressCallback)
        {
            progressCallback(85, 100);
        }

        const QFileInfo targetInfo(targetPath);
        if (!QDir().mkpath(targetInfo.absolutePath()))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法创建解压输出目录：%1").arg(targetInfo.absolutePath());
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
        if (!writeBytes(&outputFile,
                        decompressed,
                        errorMessage,
                        QStringLiteral("解压输出文件"),
                        progressCallback,
                        85,
                        15))
        {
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
            progressCallback(100, 100);
        }
        return true;
    }

} // namespace backup
