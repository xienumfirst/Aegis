/**
 * @file BackupArchive.h
 * @brief 备份档案文件操作接口
 *
 * 提供与备份档案文件（.qbak格式）的交互功能，包括从目录创建档案
 * 以及将档案解压到目录。
 */

#pragma once

#include <QString>
#include <QtGlobal>

#include <functional>

namespace backup
{

    /**
     * @class BackupArchive
     * @brief 备份档案文件的创建和提取
     *
     * 提供静态方法来创建未压缩的备份档案文件以及解压这些档案文件。
     * 档案格式为.qbak，内部使用二进制格式存储目录结构和文件数据。
     */
    class BackupArchive
    {
    public:
        /// @brief 进度回调函数类型：(已处理字节数, 总字节数)
        using ProgressCallback = std::function<void(quint64, quint64)>;

        static constexpr const char *kExtension = "qbak"; ///< 档案文件扩展名

        /**
         * @brief 判断指定路径是否为备份档案文件
         * @param path 文件路径
         * @return true 如果文件扩展名为.qbak
         * @return false 否则
         */
        static bool isArchivePath(const QString &path);
        /**
         * @brief 从源目录创建备份档案文件
         *
         * 递归扫描源目录中的所有文件和目录结构，并将其打包为单个档案文件。
         * 档案文件内包含：
         * - 格式版本信息
         * - 条目元数据（路径、大小）
         * - 实际文件数据
         *
         * @param sourceDir 源目录路径
         * @param archivePath 输出档案文件路径
         * @param errorMessage 错误信息（可选）
         * @param progressCallback 进度回调（可选），在处理中定期调用
         * @return true 创建成功
         * @return false 创建失败，errorMessage中包含错误原因
         */
        static bool createFromDirectory(const QString &sourceDir,
                                        const QString &archivePath,
                                        QString *errorMessage,
                                        ProgressCallback progressCallback = {});
        /**
         * @brief 将备份档案文件解压到目标目录
         *
         * 读取档案文件中的所有条目，并将其恢复到目标目录中，保持原有的
         * 目录结构和文件组织。
         *
         * @param archivePath 档案文件路径
         * @param targetDir 目标目录路径
         * @param errorMessage 错误信息（可选）
         * @param progressCallback 进度回调（可选），在处理中定期调用
         * @return true 解压成功
         * @return false 解压失败，errorMessage中包含错误原因
         */
        static bool extractToDirectory(const QString &archivePath,
                                       const QString &targetDir,
                                       QString *errorMessage,
                                       ProgressCallback progressCallback = {});
    };

} // namespace backup
