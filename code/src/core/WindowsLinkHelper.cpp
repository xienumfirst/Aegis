#include "core/WindowsLinkHelper.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace backup {
namespace {

constexpr int kHelperSuccess = 0;
constexpr int kHelperInvalidArguments = 2;
constexpr int kHelperCreateFailed = 3;
constexpr int kHelperCancelled = 4;

const QString kHelperCommand = QStringLiteral("--backupmaster-create-symlink");

#ifdef Q_OS_WIN
QString quoteWindowsArgument(const QString &argument)
{
    if (!argument.isEmpty()
            && !argument.contains(QLatin1Char(' '))
            && !argument.contains(QLatin1Char('\t'))
            && !argument.contains(QLatin1Char('"'))) {
        return argument;
    }

    QString quoted = QStringLiteral("\"");
    int pendingBackslashes = 0;
    for (const QChar character : argument) {
        if (character == QLatin1Char('\\')) {
            ++pendingBackslashes;
            continue;
        }

        if (character == QLatin1Char('"')) {
            quoted += QString(pendingBackslashes * 2 + 1, QLatin1Char('\\'));
            quoted += character;
            pendingBackslashes = 0;
            continue;
        }

        if (pendingBackslashes > 0) {
            quoted += QString(pendingBackslashes, QLatin1Char('\\'));
            pendingBackslashes = 0;
        }
        quoted += character;
    }

    if (pendingBackslashes > 0) {
        quoted += QString(pendingBackslashes * 2, QLatin1Char('\\'));
    }
    quoted += QLatin1Char('"');
    return quoted;
}

QString joinWindowsArguments(const QStringList &arguments)
{
    QStringList quotedArguments;
    for (const QString &argument : arguments) {
        quotedArguments.append(quoteWindowsArgument(argument));
    }
    return quotedArguments.join(QLatin1Char(' '));
}

QString windowsErrorMessage(DWORD errorCode)
{
    wchar_t *messageBuffer = nullptr;
    const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER
                                          | FORMAT_MESSAGE_FROM_SYSTEM
                                          | FORMAT_MESSAGE_IGNORE_INSERTS,
                                      nullptr,
                                      errorCode,
                                      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                      reinterpret_cast<LPWSTR>(&messageBuffer),
                                      0,
                                      nullptr);
    QString message = size > 0
                          ? QString::fromWCharArray(messageBuffer).trimmed()
                          : QStringLiteral("Windows error %1").arg(errorCode);
    if (messageBuffer != nullptr) {
        LocalFree(messageBuffer);
    }
    return message;
}

bool pathExistsOnDisk(const QString &path)
{
    return GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16())) != INVALID_FILE_ATTRIBUTES;
}

bool writeErrorFile(const QString &errorFilePath, const QString &message)
{
    QFile file(errorFilePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return false;
    }
    file.write(message.toUtf8());
    return true;
}

QString readErrorFile(const QString &errorFilePath)
{
    QFile file(errorFilePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readAll()).trimmed();
}

bool createSymbolicLinkDirect(const QString &linkPath,
                              const QString &targetPath,
                              bool targetIsDirectory,
                              QString *errorMessage)
{
    const QFileInfo linkInfo(linkPath);
    if (!QDir().mkpath(linkInfo.absolutePath())) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法创建链接父目录：%1").arg(linkInfo.absolutePath());
        }
        return false;
    }

    if (pathExistsOnDisk(linkPath) || linkInfo.isSymLink()) {
        if (linkInfo.isDir() && !linkInfo.isSymLink()) {
            if (errorMessage != nullptr) {
                *errorMessage = QStringLiteral("目标路径是普通目录，无法安全覆盖为链接：%1").arg(linkPath);
            }
            return false;
        }

        const BOOL removed = linkInfo.isDir() && linkInfo.isSymLink()
                                 ? RemoveDirectoryW(reinterpret_cast<LPCWSTR>(linkPath.utf16()))
                                 : DeleteFileW(reinterpret_cast<LPCWSTR>(linkPath.utf16()));
        if (removed == 0) {
            if (errorMessage != nullptr) {
                *errorMessage = QStringLiteral("无法覆盖已有链接或文件：%1，原因：%2")
                                    .arg(linkPath, windowsErrorMessage(GetLastError()));
            }
            return false;
        }
    }

    DWORD flags = targetIsDirectory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
#ifdef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
    flags |= SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
#else
    flags |= 0x2;
#endif

    const BOOLEAN created = CreateSymbolicLinkW(reinterpret_cast<LPCWSTR>(linkPath.utf16()),
                                                reinterpret_cast<LPCWSTR>(targetPath.utf16()),
                                                flags);
    if (created == 0) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法创建链接：%1 -> %2，原因：%3")
                                .arg(linkPath, targetPath, windowsErrorMessage(GetLastError()));
        }
        return false;
    }

    return true;
}

QString helperErrorText(DWORD exitCode)
{
    switch (exitCode) {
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
    if (arguments.size() < 2 || arguments.at(1) != kHelperCommand) {
        return false;
    }

    if (exitCode == nullptr) {
        return true;
    }

    if (arguments.size() != 6) {
        *exitCode = kHelperInvalidArguments;
        return true;
    }

    const QString linkPath = arguments.at(2);
    const QString targetPath = arguments.at(3);
    const bool targetIsDirectory = arguments.at(4) == QStringLiteral("1");
    const QString errorFilePath = arguments.at(5);

    QString errorMessage;
    if (!createSymbolicLinkDirect(linkPath, targetPath, targetIsDirectory, &errorMessage)) {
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
    const QString appPath = QCoreApplication::applicationFilePath();
    if (appPath.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("无法定位当前程序路径，不能请求管理员权限。");
        }
        return false;
    }

    const QString errorFilePath = QDir::temp().filePath(
        QStringLiteral("BackupMaster_link_error_%1_%2.txt")
            .arg(GetCurrentProcessId())
            .arg(GetTickCount64()));
    QFile::remove(errorFilePath);

    const QStringList helperArguments = {
        kHelperCommand,
        linkPath,
        targetPath,
        targetIsDirectory ? QStringLiteral("1") : QStringLiteral("0"),
        errorFilePath
    };
    const QString parameters = joinWindowsArguments(helperArguments);

    SHELLEXECUTEINFOW shellInfo = {};
    shellInfo.cbSize = sizeof(shellInfo);
    shellInfo.fMask = SEE_MASK_NOCLOSEPROCESS;
    shellInfo.lpVerb = L"runas";
    shellInfo.lpFile = reinterpret_cast<LPCWSTR>(appPath.utf16());
    shellInfo.lpParameters = reinterpret_cast<LPCWSTR>(parameters.utf16());
    shellInfo.nShow = SW_HIDE;

    if (ShellExecuteExW(&shellInfo) == FALSE) {
        const DWORD errorCode = GetLastError();
        if (errorMessage != nullptr) {
            *errorMessage = errorCode == ERROR_CANCELLED
                                ? QStringLiteral("用户取消了管理员授权，无法恢复符号链接：%1").arg(linkPath)
                                : QStringLiteral("无法请求管理员权限恢复符号链接：%1，原因：%2")
                                      .arg(linkPath, windowsErrorMessage(errorCode));
        }
        QFile::remove(errorFilePath);
        return false;
    }

    WaitForSingleObject(shellInfo.hProcess, INFINITE);

    DWORD helperExitCode = kHelperCreateFailed;
    if (GetExitCodeProcess(shellInfo.hProcess, &helperExitCode) == FALSE) {
        helperExitCode = kHelperCreateFailed;
    }
    CloseHandle(shellInfo.hProcess);

    if (helperExitCode != kHelperSuccess) {
        QString helperMessage = readErrorFile(errorFilePath);
        if (helperMessage.isEmpty()) {
            helperMessage = helperErrorText(helperExitCode);
        }
        if (errorMessage != nullptr) {
            *errorMessage = helperMessage;
        }
        QFile::remove(errorFilePath);
        return false;
    }

    QFile::remove(errorFilePath);
    return true;
#else
    Q_UNUSED(linkPath);
    Q_UNUSED(targetPath);
    Q_UNUSED(targetIsDirectory);
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("当前平台不支持 Windows 管理员 helper。");
    }
    return false;
#endif
}

} // namespace backup
