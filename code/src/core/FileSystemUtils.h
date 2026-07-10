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
         * @brief 判断文件是否为 Windows .lnk 快捷方式文件。
         *
         * .lnk 是 Shell 层面的快捷方式，不是文件系统符号链接，备份时应作为
         * 普通文件处理。
         */
        bool isWindowsShortcutFile(const QFileInfo &fileInfo);
    } // namespace FileSystemUtils
} // namespace backup
