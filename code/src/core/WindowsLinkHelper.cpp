/**
 * @file WindowsLinkHelper.cpp
 * @brief Windows 符号链接（Symbolic Link）创建助手的实现
 *
 * ============================================================================
 * 背景说明
 * ============================================================================
 * 在 Windows 上，创建符号链接（CreateSymbolicLink）默认需要**管理员权限**
 * （SeCreateSymbolicLinkPrivilege）。这是 Windows 安全模型的一部分，类似于
 * Linux 上只有 root 才能创建 symlink 的某些场景。
 *
 * 本模块解决了两个核心问题：
 * 1. **直接创建**：如果当前进程已有管理员权限，直接调用 Win32 API 创建符号链接。
 * 2. **提权创建**：如果当前进程没有管理员权限，通过 ShellExecuteEx + "runas"
 *    动词重新启动自身为管理员进程（触发 UAC 弹窗），由 helper 进程完成创建。
 *
 * ============================================================================
 * 提权工作流程
 * ============================================================================
 * 1. 调用方 → createLinkWithElevation()：生成临时错误文件路径，构造命令行参数
 * 2. ShellExecuteEx("runas") → 触发 UAC，启动 helper 进程（自身 exe）
 * 3. helper 进程 → main() → handleCommandLine()：解析参数，调用 createSymbolicLinkDirect()
 * 4. helper 进程将结果（成功/失败信息）写入临时错误文件，退出
 * 5. 原进程等待 helper 完成 → 读取退出码和错误文件 → 返回结果给调用方
 *
 * @note 本文件仅在 Q_OS_WIN 下编译有效代码；非 Windows 平台返回占位实现。
 */

#include "core/WindowsLinkHelper.h"

#include "core/FileSystemUtils.h"

#include <QCoreApplication> // QCoreApplication::applicationFilePath()
#include <QDir>             // QDir::temp(), QDir::mkpath()
#include <QFile>            // 临时错误文件的读写
#include <QFileInfo>        // QFileInfo::isSymLink(), isDir() 等
#include <QString>

#ifdef Q_OS_WIN
// NOMINMAX 必须在 windows.h 之前定义，防止 Windows SDK 的 min/max 宏与 C++ 标准库冲突
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h> // ShellExecuteExW(), SEE_MASK_NOCLOSEPROCESS
#endif

namespace backup
{
    namespace
    {

        // ---- helper 进程退出码 ----
        // 这些退出码由 helper 进程返回给原进程，用于判断操作结果
        constexpr int kHelperSuccess = 0;          ///< 符号链接创建成功
        constexpr int kHelperInvalidArguments = 2; ///< 命令行参数格式错误
        constexpr int kHelperCreateFailed = 3;     ///< Win32 API 调用失败
        constexpr int kHelperCancelled = 4;        ///< 用户取消 UAC 授权

        // helper 进程识别命令：main() 通过检查命令行中是否包含此字符串来判断是否为 helper 模式
        const QString kHelperCommand = QStringLiteral("--aegis-create-symlink");

#ifdef Q_OS_WIN
        /**
         * @brief 按 Windows 命令行规则对参数进行引号包裹与转义
         *
         * Windows 命令行参数解析规则（与 MSVC/C++ 运行时的 CommandLineToArgvW 一致）：
         * - 参数包含空格或制表符时，必须用双引号包裹整个参数
         * - 参数内部的双引号用反斜杠转义：\" → \\"
         * - **末尾反斜杠特殊规则**：如果参数末尾有反斜杠且紧接着闭合引号，
         *   每个末尾反斜杠都需要加倍（因为闭合引号会"吃掉"前面的反斜杠）。
         *
         * 例如：路径 `C:\foo\bar\` 作为参数被包裹为 `"C:\foo\bar\\"`。
         *
         * @param argument 原始参数（未转义）
         * @return 符合 Windows 命令行解析规则的转义后参数
         */
        QString quoteWindowsArgument(const QString &argument)
        {
            // 如果参数不包含任何特殊字符，直接返回，无需包裹
            if (!argument.isEmpty() && !argument.contains(QLatin1Char(' ')) && !argument.contains(QLatin1Char('\t')) && !argument.contains(QLatin1Char('"')))
            {
                return argument;
            }

            QString quoted = QStringLiteral("\"");
            int pendingBackslashes = 0; // 累积的连续反斜杠数量

            for (const QChar character : argument)
            {
                if (character == QLatin1Char('\\'))
                {
                    // 遇到反斜杠：先不输出，累积计数，等待后续字符决定如何处理
                    ++pendingBackslashes;
                    continue;
                }

                if (character == QLatin1Char('"'))
                {
                    // 遇到双引号：前面的反斜杠需要加倍（因为后面紧跟双引号）
                    quoted += QString(pendingBackslashes * 2 + 1, QLatin1Char('\\'));
                    quoted += character;
                    pendingBackslashes = 0;
                    continue;
                }

                // 普通字符：直接输出累积的反斜杠（不跟随双引号，无需加倍）
                if (pendingBackslashes > 0)
                {
                    quoted += QString(pendingBackslashes, QLatin1Char('\\'));
                    pendingBackslashes = 0;
                }
                quoted += character;
            }

            // 参数末尾的反斜杠：因为紧跟闭合引号 "，所以需要加倍
            if (pendingBackslashes > 0)
            {
                quoted += QString(pendingBackslashes * 2, QLatin1Char('\\'));
            }
            quoted += QLatin1Char('"');
            return quoted;
        }

        /**
         * @brief 将参数列表按 Windows 命令行格式拼接为单个字符串
         *
         * 对每个参数调用 quoteWindowsArgument() 进行转义，然后用空格连接。
         * 这个字符串可以直接传给 ShellExecuteExW 或 CreateProcessW 的 lpParameters。
         *
         * @param arguments 原始参数列表
         * @return 空格分隔的转义后参数字符串
         */
        QString joinWindowsArguments(const QStringList &arguments)
        {
            QStringList quotedArguments;
            for (const QString &argument : arguments)
            {
                quotedArguments.append(quoteWindowsArgument(argument));
            }
            return quotedArguments.join(QLatin1Char(' '));
        }

        /**
         * @brief 将 GetLastError() 返回的 Windows 错误码转为可读的中文消息
         *
         * 使用 FormatMessageW 从系统消息表中查询错误码对应的文本描述。
         * 如果查询失败，则返回 "Windows error <code>" 格式的占位消息。
         *
         * @param errorCode GetLastError() 返回的 DWORD 错误码
         * @return 人类可读的错误描述字符串
         */
        QString windowsErrorMessage(DWORD errorCode)
        {
            wchar_t *messageBuffer = nullptr;
            // FORMAT_MESSAGE_ALLOCATE_BUFFER：系统自动分配缓冲区，调用者通过 LocalFree 释放
            // FORMAT_MESSAGE_FROM_SYSTEM：从系统消息表查询
            // FORMAT_MESSAGE_IGNORE_INSERTS：忽略消息中的 %1 等插入标记
            const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                              nullptr,
                                              errorCode,
                                              MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                              reinterpret_cast<LPWSTR>(&messageBuffer),
                                              0,
                                              nullptr);
            QString message = size > 0
                                  ? QString::fromWCharArray(messageBuffer).trimmed()
                                  : QStringLiteral("Windows error %1").arg(errorCode);
            if (messageBuffer != nullptr)
            {
                LocalFree(messageBuffer); // 释放 FormatMessage 分配的缓冲区
            }
            return message;
        }

        /**
         * @brief 向临时错误文件写入错误信息
         *
         * helper 进程创建符号链接失败时，将详细错误信息写入此文件。
         * 原进程在 helper 退出后读取此文件获取失败原因。
         *
         * @param errorFilePath 错误文件路径
         * @param message 错误信息（UTF-8 编码）
         * @return true 写入成功
         * @return false 无法打开文件
         */
        bool writeErrorFile(const QString &errorFilePath, const QString &message)
        {
            QFile file(errorFilePath);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
            {
                return false;
            }
            file.write(message.toUtf8());
            return true;
        }

        /**
         * @brief 从临时错误文件中读取错误信息
         *
         * 原进程在 helper 进程退出后调用此函数，读取 helper 写入的错误详情。
         *
         * @param errorFilePath 错误文件路径
         * @return 文件内容（已去除首尾空白），如果文件不存在或无法读取则返回空字符串
         */
        QString readErrorFile(const QString &errorFilePath)
        {
            QFile file(errorFilePath);
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            {
                return {};
            }
            return QString::fromUtf8(file.readAll()).trimmed();
        }

        /**
         * @brief 直接调用 Win32 API 创建符号链接（需管理员权限）
         *
         * 这是实际执行符号链接创建的核心函数，包含以下步骤：
         * 1. 确保链接的父目录存在
         * 2. 如果目标路径已存在，安全地删除旧链接/文件
         *    - 普通目录 → 拒绝覆盖（防止误删用户数据）
         *    - 已有符号链接或文件 → 先删除再创建
         * 3. 调用 CreateSymbolicLinkW 创建新链接
         *
         * 兼容性说明：
         * - SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE（值为 0x2）是 Windows 10
         *   Creators Update (1703) 引入的标志，允许在开发者模式下无需管理员权限创建符号链接。
         *   通过 #ifdef 兼容旧版 SDK（旧版 SDK 未定义此常量，直接使用 0x2）。
         *
         * @param linkPath        要创建的符号链接的完整路径
         * @param targetPath      链接指向的目标路径
         * @param targetIsDirectory 目标是否为目录（影响 SYMBOLIC_LINK_FLAG_DIRECTORY 标志）
         * @param errorMessage    输出参数，失败时写入错误详情
         * @return true 创建成功
         * @return false 创建失败，errorMessage 中包含原因
         */
        bool createSymbolicLinkDirect(const QString &linkPath,
                                      const QString &targetPath,
                                      bool targetIsDirectory,
                                      QString *errorMessage)
        {
            const QFileInfo linkInfo(linkPath);

            // 步骤1：确保父目录存在
            if (!QDir().mkpath(linkInfo.absolutePath()))
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法创建链接父目录：%1").arg(linkInfo.absolutePath());
                }
                return false;
            }

            // 步骤2：处理已存在的目标路径
            if (FileSystemUtils::pathExistsOnDisk(linkPath) || linkInfo.isSymLink())
            {
                // 安全检查：拒绝覆盖用户创建的普通目录
                if (linkInfo.isDir() && !linkInfo.isSymLink())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("目标路径是普通目录，无法安全覆盖为链接：%1").arg(linkPath);
                    }
                    return false;
                }

                // 删除已有链接或文件（目录符号链接用 RemoveDirectoryW，文件/文件链接用 DeleteFileW）
                const BOOL removed = linkInfo.isDir() && linkInfo.isSymLink()
                                         ? RemoveDirectoryW(reinterpret_cast<LPCWSTR>(linkPath.utf16()))
                                         : DeleteFileW(reinterpret_cast<LPCWSTR>(linkPath.utf16()));
                if (removed == 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("无法覆盖已有链接或文件：%1，原因：%2")
                                            .arg(linkPath, windowsErrorMessage(GetLastError()));
                    }
                    return false;
                }
            }

            // 步骤3：构造标志并调用 CreateSymbolicLinkW
            DWORD flags = targetIsDirectory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
#ifdef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
            flags |= SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE; // SDK 已定义此常量
#else
            flags |= 0x2; // 兼容旧版 Windows SDK，手动使用该标志值
#endif

            const BOOLEAN created = CreateSymbolicLinkW(reinterpret_cast<LPCWSTR>(linkPath.utf16()),
                                                        reinterpret_cast<LPCWSTR>(targetPath.utf16()),
                                                        flags);
            if (created == 0)
            {
                if (errorMessage != nullptr)
                {
                    *errorMessage = QStringLiteral("无法创建链接：%1 -> %2，原因：%3")
                                        .arg(linkPath, targetPath, windowsErrorMessage(GetLastError()));
                }
                return false;
            }

            return true;
        }

        /**
         * @brief 将 helper 进程退出码映射为人类可读的中文错误描述
         *
         * @param exitCode helper 进程的退出码
         * @return 对应的中文错误描述字符串
         */
        QString helperErrorText(DWORD exitCode)
        {
            switch (exitCode)
            {
            case kHelperInvalidArguments:
                return QStringLiteral("管理员 helper 参数无效。");
            case kHelperCreateFailed:
                return QStringLiteral("管理员 helper 创建符号链接失败。");
            case kHelperCancelled:
                return QStringLiteral("用户取消了管理员授权。");
            default:
                return QStringLiteral("管理员 helper 执行失败，退出码：%1。").arg(exitCode);
            }
        }
#endif

    } // namespace

    bool WindowsLinkHelper::handleCommandLine(const QStringList &arguments, int *exitCode)
    {
#ifdef Q_OS_WIN
        // 确认命令行参数包含 helper 命令标记
        // 格式：<exe> --aegis-create-symlink <linkPath> <targetPath> <isDir> <errorFile>
        if (arguments.size() < 2 || arguments.at(1) != kHelperCommand)
        {
            return false; // 不是 helper 模式，交给正常启动流程处理
        }

        if (exitCode == nullptr)
        {
            return true; // 仅检测是否为 helper 模式，不需要执行
        }

        // 参数个数校验：程序名 + 命令 + 4个参数 = 6
        if (arguments.size() != 6)
        {
            *exitCode = kHelperInvalidArguments;
            return true;
        }

        // 解析参数
        const QString linkPath = arguments.at(2);                              // 符号链接路径
        const QString targetPath = arguments.at(3);                            // 目标路径
        const bool targetIsDirectory = arguments.at(4) == QStringLiteral("1"); // 目标是否为目录
        const QString errorFilePath = arguments.at(5);                         // 错误信息输出文件

        QString errorMessage;
        if (!createSymbolicLinkDirect(linkPath, targetPath, targetIsDirectory, &errorMessage))
        {
            // 失败时写入错误文件，供原进程读取
            writeErrorFile(errorFilePath, errorMessage);
            *exitCode = kHelperCreateFailed;
            return true;
        }

        *exitCode = kHelperSuccess;
        return true;
#else
        Q_UNUSED(arguments);
        Q_UNUSED(exitCode);
        return false;
#endif
    }

    bool WindowsLinkHelper::createLinkWithElevation(const QString &linkPath,
                                                    const QString &targetPath,
                                                    bool targetIsDirectory,
                                                    QString *errorMessage)
    {
#ifdef Q_OS_WIN
        // 步骤1：获取当前 exe 路径，用于启动 helper 进程
        const QString appPath = QCoreApplication::applicationFilePath();
        if (appPath.isEmpty())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("无法定位当前程序路径，不能请求管理员权限。");
            }
            return false;
        }

        // 步骤2：生成唯一的临时错误文件路径
        // 使用进程ID + 系统启动tick数确保唯一性，避免多实例冲突
        const QString errorFilePath = QDir::temp().filePath(
            QStringLiteral("Aegis_link_error_%1_%2.txt")
                .arg(GetCurrentProcessId())
                .arg(GetTickCount64()));
        QFile::remove(errorFilePath); // 清理可能残留的旧文件

        // 步骤3：构造 helper 进程的命令行参数
        const QStringList helperArguments = {
            kHelperCommand,                                                // helper 命令标识
            linkPath,                                                      // 链接路径
            targetPath,                                                    // 目标路径
            targetIsDirectory ? QStringLiteral("1") : QStringLiteral("0"), // 是否目录
            errorFilePath                                                  // 错误文件路径
        };
        const QString parameters = joinWindowsArguments(helperArguments);

        // 步骤4：通过 ShellExecuteEx + "runas" 动词启动提权进程
        // "runas" 会触发 Windows UAC（用户账户控制）弹窗，请求管理员权限
        SHELLEXECUTEINFOW shellInfo = {};
        shellInfo.cbSize = sizeof(shellInfo);
        shellInfo.fMask = SEE_MASK_NOCLOSEPROCESS; // 需要进程句柄以等待完成
        shellInfo.lpVerb = L"runas";               // 以管理员身份运行（触发 UAC）
        shellInfo.lpFile = reinterpret_cast<LPCWSTR>(appPath.utf16());
        shellInfo.lpParameters = reinterpret_cast<LPCWSTR>(parameters.utf16());
        shellInfo.nShow = SW_HIDE; // 隐藏 helper 进程窗口

        if (ShellExecuteExW(&shellInfo) == FALSE)
        {
            const DWORD errorCode = GetLastError();
            if (errorMessage != nullptr)
            {
                // ERROR_CANCELLED (1223)：用户点击了 UAC 弹窗的"否"按钮
                *errorMessage = errorCode == ERROR_CANCELLED
                                    ? QStringLiteral("用户取消了管理员授权，无法恢复符号链接：%1").arg(linkPath)
                                    : QStringLiteral("无法请求管理员权限恢复符号链接：%1，原因：%2")
                                          .arg(linkPath, windowsErrorMessage(errorCode));
            }
            QFile::remove(errorFilePath);
            return false;
        }

        // 步骤5：等待 helper 进程完成（阻塞直到符号链接创建完毕）
        WaitForSingleObject(shellInfo.hProcess, INFINITE);

        // 步骤6：获取 helper 进程退出码
        DWORD helperExitCode = kHelperCreateFailed; // 默认失败
        if (GetExitCodeProcess(shellInfo.hProcess, &helperExitCode) == FALSE)
        {
            helperExitCode = kHelperCreateFailed; // 无法获取退出码，视为失败
        }
        CloseHandle(shellInfo.hProcess); // 释放进程句柄

        // 步骤7：检查结果
        if (helperExitCode != kHelperSuccess)
        {
            // 优先读取错误文件中的详细信息，其次使用退出码对应的默认消息
            QString helperMessage = readErrorFile(errorFilePath);
            if (helperMessage.isEmpty())
            {
                helperMessage = helperErrorText(helperExitCode);
            }
            if (errorMessage != nullptr)
            {
                *errorMessage = helperMessage;
            }
            QFile::remove(errorFilePath);
            return false;
        }

        // 成功：清理临时文件
        QFile::remove(errorFilePath);
        return true;
#else
        Q_UNUSED(linkPath);
        Q_UNUSED(targetPath);
        Q_UNUSED(targetIsDirectory);
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("当前平台不支持 Windows 管理员 helper。");
        }
        return false;
#endif
    }

} // namespace backup
