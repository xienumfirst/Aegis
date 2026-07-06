#include "core/FileScanner.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace backup {
namespace {

Qt::CaseSensitivity fileSystemCaseSensitivity()
{
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

QString cleanAbsolutePath(const QString &path)
{
    return QDir::fromNativeSeparators(QDir(path).absolutePath());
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

} // namespace

FileScanner::FileScanner(const QString &sourcePath)
{
    const QFileInfo sourceInfo(sourcePath);
    const bool sourceIsShortcut = isWindowsShortcutFile(sourceInfo);
    sourceIsLink_ = sourceInfo.isSymLink() && !sourceIsShortcut;
    sourceIsDirectoryLink_ = sourceIsLink_ && sourceInfo.isDir();
    sourcePath_ = (sourceIsLink_ || sourceIsShortcut)
                      ? sourceInfo.absoluteFilePath()
                      : sourceInfo.canonicalFilePath();
    sourceIsFile_ = (sourceInfo.isFile() || sourceIsShortcut) && !sourceIsLink_;
}

QString FileScanner::sourcePath() const
{
    return sourcePath_;
}

QStringList FileScanner::scanFiles(QString *errorMessage) const
{
    return scanFiles(FilterConfig{}, errorMessage);
}

QStringList FileScanner::scanFiles(const FilterConfig &filter, QString *errorMessage) const
{
    const QFileInfo sourceInfo(sourcePath_);
    if (sourcePath_.isEmpty() || (!sourceInfo.exists() && !isWindowsShortcutFile(sourceInfo))) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("备份源不存在。");
        }
        return {};
    }

    if (sourceIsLink_ && !sourceIsDirectoryLink_) {
        return {};
    }

    if (sourceIsFile_) {
        return acceptsFilter(sourceInfo, filter) ? QStringList{sourcePath_} : QStringList{};
    }

    if (!sourceInfo.isDir()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("备份源不是普通文件或目录。");
        }
        return {};
    }

    QStringList files;
    QDirIterator iterator(sourcePath_,
                          QDir::Files | QDir::NoDotAndDotDot,
                          QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString filePath = iterator.next();
        const QFileInfo fileInfo(filePath);
        if ((!fileInfo.isSymLink() || isWindowsShortcutFile(fileInfo)) && acceptsFilter(fileInfo, filter)) {
            files.append(filePath);
        }
    }
    return files;
}

QStringList FileScanner::scanDirectories(QString *errorMessage) const
{
    const QFileInfo sourceInfo(sourcePath_);
    if (sourcePath_.isEmpty() || (!sourceInfo.exists() && !isWindowsShortcutFile(sourceInfo))) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("备份源不存在。");
        }
        return {};
    }

    if ((sourceIsLink_ && !sourceIsDirectoryLink_) || sourceIsFile_) {
        return {};
    }

    if (!sourceInfo.isDir()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("备份源不是普通文件或目录。");
        }
        return {};
    }

    QStringList directories;
    QDirIterator iterator(sourcePath_,
                          QDir::Dirs | QDir::NoDotAndDotDot,
                          QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString directoryPath = iterator.next();
        if (!QFileInfo(directoryPath).isSymLink()) {
            directories.append(directoryPath);
        }
    }
    return directories;
}

QStringList FileScanner::scanLinks(QString *errorMessage) const
{
    return scanLinks(FilterConfig{}, errorMessage);
}

QStringList FileScanner::scanLinks(const FilterConfig &filter, QString *errorMessage) const
{
    const QFileInfo sourceInfo(sourcePath_);
    if (sourcePath_.isEmpty() || (!sourceInfo.exists() && !isWindowsShortcutFile(sourceInfo))) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("备份源不存在。");
        }
        return {};
    }

    if (sourceIsLink_ && !sourceIsDirectoryLink_) {
        return acceptsFilter(sourceInfo, filter) ? QStringList{sourcePath_} : QStringList{};
    }

    if (sourceIsFile_) {
        return {};
    }

    if (!sourceInfo.isDir()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("备份源不是普通文件或目录。");
        }
        return {};
    }

    QStringList links;
    QDirIterator iterator(sourcePath_,
                          QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System,
                          QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        const QFileInfo fileInfo(path);
        if (fileInfo.isSymLink() && !isWindowsShortcutFile(fileInfo) && acceptsFilter(fileInfo, filter)) {
            links.append(path);
        }
    }
    return links;
}

QString FileScanner::relativePathFor(const QString &absolutePath) const
{
    if (sourceIsFile_ || (sourceIsLink_ && !sourceIsDirectoryLink_)) {
        return normalizeRelativePath(QFileInfo(absolutePath).fileName());
    }
    return normalizeRelativePath(QDir(sourcePath_).relativeFilePath(absolutePath));
}

QString FileScanner::normalizeRelativePath(const QString &relativePath)
{
    return QDir::fromNativeSeparators(QDir::cleanPath(relativePath));
}

bool FileScanner::isSafeRelativePath(const QString &relativePath)
{
    const QString normalized = normalizeRelativePath(relativePath);
    if (normalized.isEmpty() || normalized == QStringLiteral(".")) {
        return false;
    }
    if (QFileInfo(normalized).isAbsolute()) {
        return false;
    }

    const QStringList parts = normalized.split('/');
    return std::none_of(parts.cbegin(), parts.cend(), [](const QString &part) {
        return part.isEmpty() || part == QStringLiteral("..");
    });
}

bool FileScanner::isPathInside(const QString &parentPath, const QString &childPath)
{
    const QString parent = cleanAbsolutePath(parentPath);
    const QString child = cleanAbsolutePath(childPath);
    const Qt::CaseSensitivity sensitivity = fileSystemCaseSensitivity();

    if (child.compare(parent, sensitivity) == 0) {
        return true;
    }
    return child.startsWith(parent + '/', sensitivity);
}

bool FileScanner::acceptsFilter(const QFileInfo &fileInfo, const FilterConfig &filter)
{
    if (!filter.nameKeyword.trimmed().isEmpty()
            && !fileInfo.fileName().contains(filter.nameKeyword.trimmed(), Qt::CaseInsensitive)) {
        return false;
    }

    if (!filter.extensions.isEmpty()) {
        const QString suffix = fileInfo.suffix().toLower();
        bool matched = false;
        for (QString extension : filter.extensions) {
            extension = extension.trimmed().toLower();
            if (extension.startsWith("*.")) {
                extension.remove(0, 2);
            } else if (extension.startsWith('.')) {
                extension.remove(0, 1);
            }
            if (!extension.isEmpty() && extension == suffix) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            return false;
        }
    }

    const qint64 size = fileInfo.size();
    if (filter.minSizeBytes >= 0 && size < filter.minSizeBytes) {
        return false;
    }
    if (filter.maxSizeBytes >= 0 && size > filter.maxSizeBytes) {
        return false;
    }

    return true;
}

} // namespace backup
