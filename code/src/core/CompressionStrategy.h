/**
 * @file CompressionStrategy.h
 * @brief 压缩算法策略接口和实现
 *
 * 定义压缩算法的抽象接口，提供压缩档案处理功能，以及支持的压缩算法工厂。
 */

#pragma once

#include "core/BackupTypes.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <memory>
#include <functional>

namespace backup
{

    /**
     * @class CompressionStrategy
     * @brief 压缩算法的抽象基类
     *
     * 定义了压缩算法实现需要遵循的接口。子类实现具体的压缩/解压逻辑。
     */
    class CompressionStrategy
    {
    public:
        virtual ~CompressionStrategy() = default;

        /**
         * @brief 获取此策略支持的压缩算法类型
         * @return CompressionAlgorithm 算法类型
         */
        virtual CompressionAlgorithm algorithm() const = 0;

        /**
         * @brief 获取算法的显示名称
         * @return QString 算法名称（用于UI显示）
         */
        virtual QString displayName() const = 0;

        /**
         * @brief 压缩数据
         * @param input 输入未压缩数据
         * @param errorMessage 错误信息（可选）
         * @return QByteArray 压缩后的数据；失败时返回空数据
         */
        virtual QByteArray compress(const QByteArray &input, QString *errorMessage) const = 0;

        /**
         * @brief 解压数据（通用版本）
         * @param input 输入压缩数据
         * @param errorMessage 错误信息（可选）
         * @return QByteArray 解压后的数据；失败时返回空数据
         */
        virtual QByteArray decompress(const QByteArray &input, QString *errorMessage) const = 0;

        /**
         * @brief 解压数据（带原始大小提示）
         *
         * 某些压缩算法可能需要原始数据大小来优化解压过程。
         *
         * @param input 输入压缩数据
         * @param originalSize 原始未压缩数据的大小（字节）
         * @param errorMessage 错误信息（可选）
         * @return QByteArray 解压后的数据；失败时返回空数据
         */
        virtual QByteArray decompress(const QByteArray &input,
                                      qsizetype originalSize,
                                      QString *errorMessage) const
        {
            (void)originalSize;
            return decompress(input, errorMessage);
        }
    };

    /**
     * @class CompressionStrategyFactory
     * @brief 压缩算法工厂类
     *
     * 提供支持的压缩算法列表、显示名称和创建相应策略的工厂方法。
     */
    class CompressionStrategyFactory
    {
    public:
        /**
         * @brief 获取所有支持的压缩算法列表
         * @return QList<CompressionAlgorithm> 支持的算法列表
         */
        static QList<CompressionAlgorithm> supportedAlgorithms();

        /**
         * @brief 获取指定算法的显示名称
         * @param algorithm 压缩算法类型
         * @return QString 算法显示名称
         */
        static QString displayName(CompressionAlgorithm algorithm);

        /**
         * @brief 创建指定算法的压缩策略实例
         * @param algorithm 压缩算法类型
         * @param errorMessage 错误信息（可选）
         * @return std::unique_ptr<CompressionStrategy> 策略实例；失败时返回nullptr
         */
        static std::unique_ptr<CompressionStrategy> create(CompressionAlgorithm algorithm,
                                                           QString *errorMessage);
    };

    /**
     * @class CompressionArchive
     * @brief 压缩档案文件操作
     *
     * 提供压缩文件的创建和解压功能。压缩档案格式为.qbakz。
     */
    class CompressionArchive
    {
    public:
        /// @brief 进度回调函数类型：(已处理字节数, 总字节数)
        using ProgressCallback = std::function<void(quint64, quint64)>;

        static constexpr const char *kExtension = "qbakz"; ///< 压缩档案文件扩展名

        /**
         * @brief 判断指定路径是否为压缩档案文件
         * @param path 文件路径
         * @return true 如果文件扩展名为.qbakz
         * @return false 否则
         */
        static bool isCompressedPath(const QString &path);

        /**
         * @brief 压缩文件
         *
         * 使用指定的压缩算法将源文件压缩为档案文件。
         *
         * @param sourcePath 源文件路径
         * @param targetPath 输出档案文件路径
         * @param algorithm 使用的压缩算法
         * @param errorMessage 错误信息（可选）
         * @param progressCallback 进度回调（可选）
         * @return true 压缩成功
         * @return false 压缩失败，errorMessage中包含错误原因
         */
        static bool compressFile(const QString &sourcePath,
                                 const QString &targetPath,
                                 CompressionAlgorithm algorithm,
                                 QString *errorMessage,
                                 ProgressCallback progressCallback = {});

        /**
         * @brief 解压文件
         *
         * 读取压缩档案文件并解压为原始文件。
         *
         * @param sourcePath 压缩档案文件路径
         * @param targetPath 输出文件路径
         * @param errorMessage 错误信息（可选）
         * @param progressCallback 进度回调（可选）
         * @return true 解压成功
         * @return false 解压失败，errorMessage中包含错误原因
         */
        static bool decompressFile(const QString &sourcePath,
                                   const QString &targetPath,
                                   QString *errorMessage,
                                   ProgressCallback progressCallback = {});
    };

} // namespace backup
