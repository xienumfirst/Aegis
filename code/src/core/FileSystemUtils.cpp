#include "core/FileSystemUtils.h"

#include <QDir>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace backup
{
    namespace FileSystemUtils
    {
        bool pathExistsOnDisk(const QString &path)
        {
#ifdef Q_OS_WIN
            return GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16())) != INVALID_FILE_ATTRIBUTES;
#else
            return QFileInfo::exists(path);
#endif
        }

        bool isRegularFileOnDisk(const QString &path)
        {
#ifdef Q_OS_WIN
            const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
            return attributes != INVALID_FILE_ATTRIBUTES
                   && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0
                   && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
#else
            const QFileInfo fileInfo(path);
            return fileInfo.exists() && fileInfo.isFile() && !fileInfo.isSymLink();
#endif
        }

        bool isPathChainSafeForRestore(const QString &rootPath,
                                       const QString &relativePath,
                                       bool includeLeaf,
                                       QString *errorMessage)
        {
            const QString normalized = QDir::cleanPath(
                QDir::fromNativeSeparators(relativePath));
            const QStringList components = normalized.split('/', Qt::SkipEmptyParts);
            const int componentCount = includeLeaf
                                           ? components.size()
                                           : qMax(0, components.size() - 1);
            QString currentPath = QDir(rootPath).absolutePath();

            for (int index = 0; index < componentCount; ++index)
            {
                currentPath = QDir(currentPath).filePath(components.at(index));
#ifdef Q_OS_WIN
                const DWORD attributes = GetFileAttributesW(
                    reinterpret_cast<LPCWSTR>(currentPath.utf16()));
                if (attributes == INVALID_FILE_ATTRIBUTES)
                {
                    const DWORD errorCode = GetLastError();
                    if (errorCode == ERROR_FILE_NOT_FOUND || errorCode == ERROR_PATH_NOT_FOUND)
                    {
                        break;
                    }
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("无法检查恢复路径组件：%1（Windows 错误 %2）")
                                            .arg(currentPath)
                                            .arg(errorCode);
                    }
                    return false;
                }
                if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("恢复路径包含符号链接或目录联接：%1")
                                            .arg(currentPath);
                    }
                    return false;
                }
                if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("恢复路径的父组件不是目录：%1")
                                            .arg(currentPath);
                    }
                    return false;
                }
#else
                const QFileInfo pathInfo(currentPath);
                if (!pathInfo.exists() && !pathInfo.isSymLink())
                {
                    break;
                }
                if (pathInfo.isSymLink())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("恢复路径包含符号链接：%1")
                                            .arg(currentPath);
                    }
                    return false;
                }
                if (!pathInfo.isDir())
                {
                    if (errorMessage != nullptr)
                    {
                        *errorMessage = QStringLiteral("恢复路径的父组件不是目录：%1")
                                            .arg(currentPath);
                    }
                    return false;
                }
#endif
            }
            return true;
        }

        bool isWindowsShortcutFile(const QFileInfo &fileInfo)
        {
#ifdef Q_OS_WIN
            const DWORD attributes = GetFileAttributesW(
                reinterpret_cast<LPCWSTR>(fileInfo.absoluteFilePath().utf16()));
            return fileInfo.suffix().compare(QStringLiteral("lnk"), Qt::CaseInsensitive) == 0
                   && attributes != INVALID_FILE_ATTRIBUTES
                   && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
            Q_UNUSED(fileInfo);
            return false;
#endif
        }
    } // namespace FileSystemUtils
} // namespace backup
