/**
 * @file CompressionArchive.h
 * @brief qbakz 分块压缩档案接口
 */

#pragma once

#include "core/BackupTypes.h"

#include <QString>
#include <QtGlobal>

#include <functional>

namespace backup
{
    /**
     * @brief 分块压缩档案读写器。
     *
     * qbakz 将输入文件按固定大小拆分，每块独立调用 CompressionStrategy，
     * 从而将内存占用限制在单块范围内。
     */
    class CompressionArchive
    {
    public:
        using ProgressCallback = std::function<void(quint64, quint64)>;

        static constexpr const char *kExtension = "qbakz";
        static constexpr quint32 kDefaultBlockSize = 4U * 1024U * 1024U;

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
