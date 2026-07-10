/**
 * @file BackupManifest.h
 * @brief 备份清单管理类
 *
 * 定义备份清单（manifest）的结构和序列化接口。清单记录了备份中的
 * 所有条目（文件、目录、链接）的元数据，用于恢复过程中验证和恢复数据。
 */

#pragma once

#include "core/BackupTypes.h"

#include <QList>
#include <QString>

namespace backup
{

    /**
     * @class BackupManifest
     * @brief 备份清单管理
     *
     * 用于构建、保存和加载备份清单。清单以JSON格式存储，包含备份源信息
     * 和所有备份项的元数据。
     */
    class BackupManifest
    {
    public:
        static constexpr const char *kFileName = "manifest.json"; ///< 清单文件名

        /**
         * @brief 构造一个新的备份清单
         *
         * 初始化清单，创建时间被设置为当前UTC时间。
         */
        BackupManifest();

        /**
         * @brief 设置备份源路径
         * @param sourcePath 源路径（通常为用户备份操作的源目录或文件路径）
         */
        void setSourcePath(const QString &sourcePath);

        /**
         * @brief 添加一个文件条目到清单
         * @param entry 文件条目
         */
        void addFile(const FileEntry &entry);

        /**
         * @brief 添加一个目录条目到清单
         * @param entry 目录条目
         */
        void addDirectory(const DirectoryEntry &entry);

        /**
         * @brief 添加一个符号链接条目到清单
         * @param entry 链接条目
         */
        void addLink(const LinkEntry &entry);

        /**
         * @brief 添加一个硬链接条目到清单
         * @param entry 硬链接条目
         */
        void addHardLink(const HardLinkEntry &entry);

        // ============ 查询方法 ============

        /**
         * @brief 获取备份源路径
         * @return const QString& 源路径
         */
        const QString &sourcePath() const;

        /**
         * @brief 获取清单的创建时间
         * @return const QDateTime& 创建时间（UTC）
         */
        const QDateTime &createdAt() const;

        /**
         * @brief 获取所有文件条目
         * @return const QList<FileEntry>& 文件条目列表
         */
        const QList<FileEntry> &files() const;

        /**
         * @brief 获取所有目录条目
         * @return const QList<DirectoryEntry>& 目录条目列表
         */
        const QList<DirectoryEntry> &directories() const;

        /**
         * @brief 获取所有符号链接条目
         * @return const QList<LinkEntry>& 链接条目列表
         */
        const QList<LinkEntry> &links() const;

        /**
         * @brief 获取所有硬链接条目
         * @return const QList<HardLinkEntry>& 硬链接条目列表
         */
        const QList<HardLinkEntry> &hardLinks() const;

        // ============ 持久化方法 ============

        /**
         * @brief 将清单保存为JSON文件
         *
         * 将清单中的所有信息序列化为JSON格式并写入文件。
         *
         * @param filePath 输出文件路径
         * @param errorMessage 错误信息（可选）
         * @return true 保存成功
         * @return false 保存失败，errorMessage中包含错误原因
         */
        bool saveTo(const QString &filePath, QString *errorMessage) const;
        /**
         * @brief 从JSON文件加载清单
         *
         * 读取JSON清单文件并反序列化为清单对象。
         *
         * @param filePath 输入文件路径
         * @param manifest 输出清单对象（指针）
         * @param errorMessage 错误信息（可选）
         * @return true 加载成功，manifest包含加载的数据
         * @return false 加载失败，errorMessage中包含错误原因
         */
        static bool loadFrom(const QString &filePath,
                             BackupManifest *manifest,
                             QString *errorMessage);

    private:
        // ============ 私有成员变量 ============

        QString sourcePath_;                ///< 备份源路径
        QDateTime createdAt_;               ///< 清单创建时间
        QList<FileEntry> files_;            ///< 文件条目列表
        QList<DirectoryEntry> directories_; ///< 目录条目列表
        QList<LinkEntry> links_;            ///< 符号链接条目列表
        QList<HardLinkEntry> hardLinks_;    ///< 硬链接条目列表
    };

} // namespace backup
