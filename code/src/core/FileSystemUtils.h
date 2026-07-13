#pragma once

#include <QFileInfo>
#include <QString>

namespace backup
{
    namespace FileSystemUtils
    {
        /**
         * @brief 判断路径是否真实存在于磁盘上。
         *
         * Windows 下直接使用 Win32 API，避免 QFileInfo::exists() 在部分链接场景下
         * 跟随目标后给出不符合预期的结果。
         */
        bool pathExistsOnDisk(const QString &path);

        /**
         * @brief 判断路径是否为真实普通文件。
         *
         * 硬链接只能指向普通文件，因此该函数会排除目录、符号链接、junction 等
         * 文件系统重解析点。
         */
        bool isRegularFileOnDisk(const QString &path);

        /**
         * @brief 检查根目录下相对路径的已有路径链是否可安全用于恢复。
         *
         * 该函数逐级检查已经存在的路径组件，拒绝 Windows 重解析点以及其他平台的
         * 符号链接，防止恢复写入经由目录链接逃逸到恢复根目录之外。不存在的后续
         * 组件由恢复流程自行创建，因此视为安全。
         *
         * @param rootPath 恢复根目录
         * @param relativePath 相对于根目录的路径
         * @param includeLeaf 是否连同最后一个路径组件一起检查
         * @param errorMessage 失败原因
         * @return true 路径链安全
         * @return false 路径链包含链接、非目录父组件或无法检查
         */
        bool isPathChainSafeForRestore(const QString &rootPath,
                                       const QString &relativePath,
                                       bool includeLeaf,
                                       QString *errorMessage);

        /**
         * @brief 判断文件是否为 Windows .lnk 快捷方式文件。
         *
         * .lnk 是 Shell 层面的快捷方式，不是文件系统符号链接，备份时应作为
         * 普通文件处理。
         */
        bool isWindowsShortcutFile(const QFileInfo &fileInfo);
    } // namespace FileSystemUtils
} // namespace backup
