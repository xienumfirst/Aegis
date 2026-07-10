/**
 * @file WindowsLinkHelper.h
 * @brief Windows符号链接创建助手
 *
 * 提供Windows平台上创建符号链接的功能。由于Windows符号链接需要管理员权限，
 * 本类提供了提升权限的机制。
 */

#pragma once

#include <QString>
#include <QStringList>

namespace backup
{

    /**
     * @class WindowsLinkHelper
     * @brief Windows符号链接操作助手
     *
     * 在Windows上创建符号链接通常需要管理员权限。这个类提供了：
     * 1. 直接创建符号链接的方法（如果有足够权限）
     * 2. 提升为管理员权限创建符号链接的方法
     *
     * 使用一个helper进程机制来获取管理员权限。
     */
    class WindowsLinkHelper
    {
    public:
        /**
         * @brief 处理命令行参数（用于提升权限的helper进程）
         *
         * 当应用程序以管理员权限运行时，检查命令行参数是否包含
         * 创建符号链接的请求，如果是则执行链接创建。
         *
         * @param arguments 命令行参数列表
         * @param exitCode 输出退出代码（可选）：
         *        - 0: 成功
         *        - 2: 参数无效
         *        - 3: 创建失败
         *        - 4: 用户取消
         * @return true 命令行包含有效的链接创建请求
         * @return false 命令行不包含链接创建请求
         */
        static bool handleCommandLine(const QStringList &arguments, int *exitCode);
        /**
         * @brief 以提升权限的方式创建符号链接
         *
         * 如果当前进程没有创建符号链接的权限，此方法将：
         * 1. 检查用户是否拥有管理员权限
         * 2. 如果没有，弹出UAC（用户访问控制）对话框请求权限
         * 3. 启动一个提升权限的helper进程来创建链接
         *
         * @param linkPath 要创建的符号链接路径
         * @param targetPath 链接指向的目标路径
         * @param targetIsDirectory 目标是否为目录（影响链接标记）
         * @param errorMessage 错误信息（可选）
         * @return true 创建成功
         * @return false 创建失败或用户取消，errorMessage中包含错误原因
         */
        static bool createLinkWithElevation(const QString &linkPath,
                                            const QString &targetPath,
                                            bool targetIsDirectory,
                                            QString *errorMessage);

    private:
        WindowsLinkHelper() = delete; ///< 不允许实例化，所有成员为静态
    };

} // namespace backup
