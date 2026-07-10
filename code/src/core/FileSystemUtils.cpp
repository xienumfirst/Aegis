#include "core/FileSystemUtils.h"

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
