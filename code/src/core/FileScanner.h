/**
 * @file FileScanner.h
 * @brief 文件系统扫描类
 *
 * 提供递归扫描目录树，并按类型（文件、目录、符号链接）分类的功能。
 * 支持按文件扩展名、关键字和大小进行过滤。
 */

#pragma once

#include "core/BackupTypes.h"

#include <QString>
#include <QStringList>

class QFileInfo;

namespace backup
{

    /**
     * @class FileScanner
     * @brief 文件系统扫描和目录遍历
     *
     * 用于从指定源路径递归扫描文件和目录，支持过滤和相对路径转换。
     * 支持对符号链接和Windows快捷方式的特殊处理。
     */
    class FileScanner
    {
    public:
        /**
         * @brief 构造文件扫描器
         *
         * @param sourcePath 扫描源路径（可以是文件或目录）
         */
        explicit FileScanner(const QString &sourcePath);

        /**
         * @brief 获取源路径
         * @return QString 源路径
         */
        QString sourcePath() const;

        /**
         * @brief 扫描源路径中的所有文件（不应用过滤）
         * @param errorMessage 错误信息（可选）
         * @return QStringList 找到的文件绝对路径列表
         */
        QStringList scanFiles(QString *errorMessage) const;

        /**
         * @brief 扫描源路径中的所有文件（应用过滤）
         * @param filter 文件过滤配置
         * @param errorMessage 错误信息（可选）
         * @return QStringList 符合过滤条件的文件绝对路径列表
         */
        QStringList scanFiles(const FilterConfig &filter, QString *errorMessage) const;

        /**
         * @brief 扫描源路径中的所有目录
         *
         * 不返回符号链接目录，仅返回实际目录。
         *
         * @param errorMessage 错误信息（可选）
         * @return QStringList 找到的目录绝对路径列表
         */
        QStringList scanDirectories(QString *errorMessage) const;

        /**
         * @brief 扫描源路径中的所有符号链接（不应用过滤）
         * @param errorMessage 错误信息（可选）
         * @return QStringList 找到的符号链接绝对路径列表
         */
        QStringList scanLinks(QString *errorMessage) const;

        /**
         * @brief 扫描源路径中的所有符号链接（应用过滤）
         * @param filter 文件过滤配置
         * @param errorMessage 错误信息（可选）
         * @return QStringList 符合过滤条件的符号链接绝对路径列表
         */
        QStringList scanLinks(const FilterConfig &filter, QString *errorMessage) const;

        /**
         * @brief 将绝对路径转换为相对于源路径的相对路径
         * @param absolutePath 绝对路径
         * @return QString 相对路径（规范化形式）
         */
        QString relativePathFor(const QString &absolutePath) const;

        // ============ 静态辅助方法 ============

        /**
         * @brief 规范化相对路径
         *
         * 转换路径分隔符为正斜杠，清理路径（移除.和多余分隔符）。
         *
         * @param relativePath 相对路径
         * @return QString 规范化后的相对路径
         */
        static QString normalizeRelativePath(const QString &relativePath);

        /**
         * @brief 判断相对路径是否安全
         *
         * 检查路径是否包含不安全的成分（如..、绝对路径等），
         * 防止路径遍历攻击。
         *
         * @param relativePath 相对路径
         * @return true 路径是安全的
         * @return false 路径包含不安全成分
         */
        static bool isSafeRelativePath(const QString &relativePath);

        /**
         * @brief 判断子路径是否位于父路径内部
         *
         * 检查childPath是否位于parentPath目录树内部。
         * 在Windows上不区分大小写，在Unix/Linux上区分大小写。
         *
         * @param parentPath 父路径
         * @param childPath 子路径
         * @return true 子路径位于父路径内部
         * @return false 否则
         */
        static bool isPathInside(const QString &parentPath, const QString &childPath);

    private:
        /**
         * @brief 判断文件信息是否符合过滤条件
         * @param fileInfo 文件信息
         * @param filter 过滤配置
         * @return true 符合条件
         * @return false 不符合条件
         */
        static bool acceptsFilter(const QFileInfo &fileInfo, const FilterConfig &filter);

        // ============ 私有成员变量 ============

        QString sourcePath_;                 ///< 源路径
        bool sourceIsFile_ = false;          ///< 源是否为文件
        bool sourceIsLink_ = false;          ///< 源是否为符号链接
        bool sourceIsDirectoryLink_ = false; ///< 源是否为目录符号链接
    };

} // namespace backup
