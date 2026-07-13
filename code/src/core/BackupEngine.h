/**
 * @file BackupEngine.h
 * @brief 备份引擎核心类
 *
 * 定义备份系统的主要引擎类，负责协调备份和恢复操作。
 */

#pragma once

#include "core/BackupManifest.h"
#include "core/BackupTypes.h"

#include <functional>

namespace backup
{

    class BackupEngineProgressRangeGuard; ///< 前向声明

    /**
     * @class BackupEngine
     * @brief 备份和恢复操作的核心引擎
     *
     * 负责执行备份和恢复操作。支持设置日志和进度回调，以便在操作过程中
     * 获取实时反馈。
     */
    class BackupEngine
    {
        /// 友元声明，允许ProgressRangeGuard访问私有成员
        friend class BackupEngineProgressRangeGuard;

    public:
        /// @brief 日志回调函数类型：接收日志消息
        using LogCallback = std::function<void(const QString &)>;
        /// @brief 进度回调函数类型：(已处理项目数, 总项目数)
        using ProgressCallback = std::function<void(int)>;
        /// @brief 字节进度回调函数类型：(已处理字节数, 总字节数)
        using ByteProgressCallback = std::function<void(quint64, quint64)>;

        /**
         * @brief 设置日志回调函数
         * @param callback 日志回调函数，在备份过程中输出日志信息
         */
        void setLogCallback(LogCallback callback);
        /**
         * @brief 设置进度回调函数
         * @param callback 进度回调函数，参数为百分比（0-100）
         */
        void setProgressCallback(ProgressCallback callback);

        /**
         * @brief 执行备份操作
         *
         * 根据备份配置，执行完整的备份操作。可以备份为：
         * - 目录结构（不压缩不加密）
         * - 未压缩的档案包
         * - 压缩包
         * - 加密压缩包
         *
         * @param config 备份配置参数
         * @return OperationResult 操作结果，包含成功状态和统计信息
         */
        OperationResult backupDirectory(const BackupConfig &config);
        /**
         * @brief 执行恢复操作
         *
         * 根据恢复配置，将备份恢复到指定目录。支持恢复来自各种格式的备份：
         * - 备份目录
         * - 档案包(.qbak)
         * - 压缩包(.qbakz)
         * - 加密压缩包(.qbakze)
         *
         * @param config 恢复配置参数
         * @return OperationResult 操作结果，包含成功状态和统计信息
         */
        OperationResult restoreDirectory(const RestoreConfig &config);

    private:
        // ============ 私有辅助方法 ============

        /**
         * @brief 备份为打包格式
         * @param config 备份配置
         * @return OperationResult 操作结果
         */
        OperationResult backupPackage(const BackupConfig &config);

        /**
         * @brief 创建备份目录
         * @param targetRootDir 目标根目录
         * @param errorMessage 错误信息输出
         * @return QString 创建成功时返回备份目录路径，失败返回空字符串
         */
        QString createBackupDir(const QString &targetRootDir, QString *errorMessage) const;

        /**
         * @brief 创建包文件的输出路径
         * @param targetRootDir 目标根目录
         * @param baseName 基础文件名
         * @param extension 文件扩展名
         * @param errorMessage 错误信息输出
         * @return QString 包文件的完整路径
         */
        QString createPackagePath(const QString &targetRootDir,
                                  const QString &baseName,
                                  const QString &extension,
                                  QString *errorMessage) const;

        /**
         * @brief 计算文件的SHA256哈希值
         * @param filePath 文件路径
         * @param errorMessage 错误信息输出
         * @param progressCallback 进度回调（可选）
         * @return QString 成功时返回十六进制哈希值，失败返回空字符串
         */
        QString hashFile(const QString &filePath,
                         QString *errorMessage,
                         const ByteProgressCallback &progressCallback = {}) const;

        /**
         * @brief 复制文件并保持元数据（修改时间）
         * @param sourcePath 源文件路径
         * @param targetPath 目标文件路径
         * @param lastModified 文件最后修改时间
         * @param overwriteExisting 是否覆盖已存在的文件
         * @param expectedSha256 非空时在提交目标文件前校验复制内容
         * @param errorMessage 错误信息输出
         * @param progressCallback 进度回调（可选）
         * @return true 复制成功
         * @return false 复制失败
         */
        bool copyFileWithMetadata(const QString &sourcePath,
                                  const QString &targetPath,
                                  const QDateTime &lastModified,
                                  bool overwriteExisting,
                                  const QString &expectedSha256,
                                  QString *errorMessage,
                                  const ByteProgressCallback &progressCallback = {}) const;

        /**
         * @brief 读取链接的目标路径
         * @param linkPath 链接路径
         * @param errorMessage 错误信息输出
         * @return QString 链接目标路径
         */
        QString readLinkTarget(const QString &linkPath, QString *errorMessage) const;

        /**
         * @brief 创建符号链接
         * @param entry 链接条目信息
         * @param restoreRootDir 恢复根目录
         * @param overwriteExisting 是否覆盖已存在的链接
         * @param errorMessage 错误信息输出
         * @return true 创建成功
         * @return false 创建失败
         */
        bool createLink(const LinkEntry &entry,
                        const QString &restoreRootDir,
                        bool overwriteExisting,
                        QString *errorMessage) const;

        /**
         * @brief 创建硬链接
         * @param entry 硬链接条目信息
         * @param restoreRootDir 恢复根目录
         * @param overwriteExisting 是否覆盖已存在的文件
         * @param errorMessage 错误信息输出
         * @return true 创建成功
         * @return false 创建失败
         */
        bool createHardLink(const HardLinkEntry &entry,
                            const QString &restoreRootDir,
                            bool overwriteExisting,
                            QString *errorMessage) const;

        /**
         * @brief 获取备份目录中存放实际文件的子目录路径
         * @param backupDir 备份目录路径
         * @return QString 文件存储子目录的路径
         */
        QString filesDirForBackup(const QString &backupDir) const;

        // ============ 进度和日志报告方法 ============

        /**
         * @brief 报告处理进度（项目计数方式）
         * @param processed 已处理项目数
         * @param total 总项目数
         */
        void reportProgress(int processed, int total) const;

        /**
         * @brief 报告处理进度（百分比方式）
         * @param percent 进度百分比（0-100）
         */
        void reportProgressPercent(int percent) const;

        /**
         * @brief 报告字节级进度
         * @param processedBytes 已处理字节数
         * @param totalBytes 总字节数
         */
        void reportProgressBytes(quint64 processedBytes, quint64 totalBytes) const;

        /**
         * @brief 输出日志信息
         * @param message 日志消息
         */
        void writeLog(const QString &message) const;

        // ============ 成员变量 ============

        LogCallback logCallback_;           ///< 日志回调函数
        ProgressCallback progressCallback_; ///< 进度回调函数
        int progressBase_ = 0;              ///< 当前进度范围的基准值（0-100）
        int progressSpan_ = 100;            ///< 当前进度范围的跨度（0-100）
    };

} // namespace backup
