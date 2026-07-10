/**
 * @file FileScanner.cpp
 * @brief 文件系统扫描器的实现
 *
 * ============================================================================
 * 核心职责
 * ============================================================================
 * FileScanner 负责递归遍历备份源路径，按类型（文件、目录、符号链接）分类
 * 收集所有条目。它是备份流程的第一步——"发现需要备份的内容"。
 *
 * 主要功能：
 * 1. scanFiles()      —— 收集普通文件（排除符号链接，但包含 Windows .lnk 快捷方式）
 * 2. scanDirectories() —— 收集真实目录（排除符号链接目录）
 * 3. scanLinks()      —— 收集符号链接（排除 Windows .lnk 快捷方式）
 * 4. 支持 FilterConfig 过滤（扩展名、关键字、文件大小）
 * 5. 绝对路径 ↔ 相对路径转换
 *
 * ============================================================================
 * 关于符号链接与 Windows 快捷方式的处理
 * ============================================================================
 * 备份程序需要处理两类"链接"：
 * - **符号链接（Symlink）**：文件系统级别的链接，QFileInfo::isSymLink() 可检测。
 *   备份时需特殊处理（记录链接目标而非复制内容）。
 * - **Windows 快捷方式（.lnk）**：Shell 层面的快捷方式，对文件系统而言是普通文件。
 *   本程序将其视为普通文件处理（备份 .lnk 文件本身）。
 *
 * 因此在扫描时：
 * - scanFiles()：排除 symlink，但 .lnk 文件（非 symlink）会被正常收集
 * - scanLinks()：收集 symlink，但排除 .lnk 文件（它们不是 symlink）
 *
 * ============================================================================
 * 大小写敏感性
 * ============================================================================
 * Windows 文件系统不区分大小写（NTFS 默认），Linux/macOS 区分大小写。
 * 路径比较时需要考虑平台差异，通过 fileSystemCaseSensitivity() 动态判断。
 *
 * @note 部分路径操作使用 Win32 API 以确保正确处理 Windows 特有文件类型。
 */

#include "core/FileScanner.h"

#include "core/FileSystemUtils.h"

#include <QDir>         // QDir::fromNativeSeparators(), cleanPath(), relativeFilePath()
#include <QDirIterator> // 高效的递归目录遍历器
#include <QFile>        // QFile（虽然未直接使用，但 QFileInfo 依赖它）
#include <QFileInfo>    // 文件元信息：isSymLink(), isDir(), isFile(), suffix(), size()

#include <algorithm> // std::none_of

namespace backup
{
    namespace
    {

        /**
         * @brief 获取当前平台的文件系统大小写敏感性
         *
         * Windows（NTFS/FAT）默认不区分大小写，Linux/macOS 默认区分大小写。
         * 路径比较操作（如 startsWith、compare）需要根据平台选择正确的比较方式。
         *
         * @return Qt::CaseInsensitive（Windows）或 Qt::CaseSensitive（其他平台）
         */
        Qt::CaseSensitivity fileSystemCaseSensitivity()
        {
#ifdef Q_OS_WIN
            return Qt::CaseInsensitive;
#else
            return Qt::CaseSensitive;
#endif
        }

        /**
         * @brief 将路径清理为统一格式的绝对路径
         *
         * 执行两个操作：
         * 1. QDir(path).absolutePath() —— 将相对路径转为绝对路径
         * 2. QDir::fromNativeSeparators() —— 将 Windows 反斜杠 `\` 统一转为正斜杠 `/`
         *
         * 这样可以确保路径比较时不会因为分隔符不同而导致误判。
         *
         * @param path 输入路径（可以是相对路径或绝对路径）
         * @return 清理后的绝对路径（使用正斜杠分隔符）
         */
        QString cleanAbsolutePath(const QString &path)
        {
            return QDir::fromNativeSeparators(QDir(path).absolutePath());
        }

    } // namespace

    // ============================================================================
    // 构造函数
    // ============================================================================

    FileScanner::FileScanner(const QString &sourcePath)
    {
        const QFileInfo sourceInfo(sourcePath);

        // 判断源是否为 Windows .lnk 快捷方式（需要特殊处理）
        const bool sourceIsShortcut = FileSystemUtils::isWindowsShortcutFile(sourceInfo);

        // 是否为符号链接（排除 .lnk 快捷方式，因为 .lnk 不是文件系统级别的 symlink）
        sourceIsLink_ = sourceInfo.isSymLink() && !sourceIsShortcut;

        // 是否为指向目录的符号链接
        sourceIsDirectoryLink_ = sourceIsLink_ && sourceInfo.isDir();

        // 确定源路径：
        // - 符号链接或快捷方式 → 使用 absoluteFilePath() 保留链接路径本身
        // - 普通文件/目录 → 使用 canonicalFilePath() 解析所有符号链接得到真实路径
        sourcePath_ = (sourceIsLink_ || sourceIsShortcut)
                          ? sourceInfo.absoluteFilePath()
                          : sourceInfo.canonicalFilePath();

        // 是否为普通文件（包括 .lnk 快捷方式，但不包括符号链接）
        sourceIsFile_ = (sourceInfo.isFile() || sourceIsShortcut) && !sourceIsLink_;
    }

    QString FileScanner::sourcePath() const
    {
        return sourcePath_;
    }

    // ============================================================================
    // scanFiles —— 扫描普通文件
    // ============================================================================

    /**
     * scanFiles() 的两个重载：
     * - 无参版本：扫描所有文件，不应用过滤
     * - 带 FilterConfig 版本：扫描并过滤
     *
     * 扫描逻辑：
     * 1. 源不存在 → 返回空列表
     * 2. 源是文件符号链接（非目录链接） → 返回空列表（不备份链接指向的文件内容）
     * 3. 源是普通文件 → 返回该文件自身（如果通过过滤）
     * 4. 源是目录 → 递归遍历所有普通文件，排除符号链接，但包含 .lnk 快捷方式
     */

    QStringList FileScanner::scanFiles(QString *errorMessage) const
    {
        return scanFiles(FilterConfig{}, errorMessage);
    }

    QStringList FileScanner::scanFiles(const FilterConfig &filter, QString *errorMessage) const
    {
        const QFileInfo sourceInfo(sourcePath_);

        // 情况1：源路径不存在
        if (sourcePath_.isEmpty() || (!sourceInfo.exists() && !FileSystemUtils::isWindowsShortcutFile(sourceInfo)))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份源不存在。");
            }
            return {};
        }

        // 情况2：源是文件符号链接（非目录链接）—— 不备份链接指向的文件内容
        if (sourceIsLink_ && !sourceIsDirectoryLink_)
        {
            return {};
        }

        // 情况3：源是普通文件（包括 .lnk 快捷方式）
        if (sourceIsFile_)
        {
            return acceptsFilter(sourceInfo, filter) ? QStringList{sourcePath_} : QStringList{};
        }

        // 情况4：源是目录 —— 递归遍历
        if (!sourceInfo.isDir())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份源不是普通文件或目录。");
            }
            return {};
        }

        QStringList files;
        // QDirIterator::Subdirectories 自动递归遍历所有子目录
        QDirIterator iterator(sourcePath_,
                              QDir::Files | QDir::NoDotAndDotDot,
                              QDirIterator::Subdirectories);
        while (iterator.hasNext())
        {
            const QString filePath = iterator.next();
            const QFileInfo fileInfo(filePath);
            // 收集条件：不是符号链接（或为 .lnk 快捷方式）且通过过滤
            if ((!fileInfo.isSymLink() || FileSystemUtils::isWindowsShortcutFile(fileInfo)) && acceptsFilter(fileInfo, filter))
            {
                files.append(filePath);
            }
        }
        return files;
    }

    // ============================================================================
    // scanDirectories —— 扫描真实目录
    // ============================================================================

    /**
     * 扫描源路径下的所有真实目录（排除符号链接目录）。
     * 符号链接目录由 scanLinks() 单独处理，因为备份时需要记录链接目标而非递归内容。
     *
     * 扫描逻辑：
     * 1. 源不存在 → 返回空列表
     * 2. 源是文件符号链接（非目录链接）或普通文件 → 返回空列表（无目录可扫描）
     * 3. 源是目录 → 递归遍历所有子目录，排除符号链接目录
     */
    QStringList FileScanner::scanDirectories(QString *errorMessage) const
    {
        const QFileInfo sourceInfo(sourcePath_);
        if (sourcePath_.isEmpty() || (!sourceInfo.exists() && !FileSystemUtils::isWindowsShortcutFile(sourceInfo)))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份源不存在。");
            }
            return {};
        }

        // 文件符号链接或普通文件：没有目录可扫描
        if ((sourceIsLink_ && !sourceIsDirectoryLink_) || sourceIsFile_)
        {
            return {};
        }

        if (!sourceInfo.isDir())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份源不是普通文件或目录。");
            }
            return {};
        }

        QStringList directories;
        // QDir::Dirs 只遍历目录，不遍历文件
        QDirIterator iterator(sourcePath_,
                              QDir::Dirs | QDir::NoDotAndDotDot,
                              QDirIterator::Subdirectories);
        while (iterator.hasNext())
        {
            const QString directoryPath = iterator.next();
            // 排除符号链接目录（它们由 scanLinks() 负责）
            if (!QFileInfo(directoryPath).isSymLink())
            {
                directories.append(directoryPath);
            }
        }
        return directories;
    }

    // ============================================================================
    // scanLinks —— 扫描符号链接
    // ============================================================================

    /**
     * scanLinks() 的两个重载：
     * - 无参版本：扫描所有符号链接，不应用过滤
     * - 带 FilterConfig 版本：扫描并过滤
     *
     * 注意：Windows .lnk 快捷方式**不**被视为符号链接，它们由 scanFiles() 收集。
     * 符号链接的备份处理方式不同于普通文件：备份时记录链接目标路径，而非复制目标内容。
     *
     * 扫描标志：QDir::AllEntries | QDir::System 确保能发现隐藏文件和系统文件中的符号链接。
     *
     * 扫描逻辑：
     * 1. 源不存在 → 返回空列表
     * 2. 源是文件符号链接（非目录链接） → 返回该链接自身（如果通过过滤）
     * 3. 源是普通文件 → 返回空列表
     * 4. 源是目录 → 递归遍历所有条目，收集符号链接（排除 .lnk 快捷方式）
     */
    QStringList FileScanner::scanLinks(QString *errorMessage) const
    {
        return scanLinks(FilterConfig{}, errorMessage);
    }

    QStringList FileScanner::scanLinks(const FilterConfig &filter, QString *errorMessage) const
    {
        const QFileInfo sourceInfo(sourcePath_);
        if (sourcePath_.isEmpty() || (!sourceInfo.exists() && !FileSystemUtils::isWindowsShortcutFile(sourceInfo)))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份源不存在。");
            }
            return {};
        }

        // 情况2：源是文件符号链接 —— 返回该链接自身
        if (sourceIsLink_ && !sourceIsDirectoryLink_)
        {
            return acceptsFilter(sourceInfo, filter) ? QStringList{sourcePath_} : QStringList{};
        }

        // 情况3：源是普通文件 —— 无符号链接可收集
        if (sourceIsFile_)
        {
            return {};
        }

        if (!sourceInfo.isDir())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("备份源不是普通文件或目录。");
            }
            return {};
        }

        QStringList links;
        // AllEntries：同时遍历文件和目录；System：包含系统文件（确保不遗漏系统目录中的链接）
        QDirIterator iterator(sourcePath_,
                              QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System,
                              QDirIterator::Subdirectories);
        while (iterator.hasNext())
        {
            const QString path = iterator.next();
            const QFileInfo fileInfo(path);
            // 收集条件：是符号链接，不是 .lnk 快捷方式，且通过过滤
            if (fileInfo.isSymLink() && !FileSystemUtils::isWindowsShortcutFile(fileInfo) && acceptsFilter(fileInfo, filter))
            {
                links.append(path);
            }
        }
        return links;
    }

    // ============================================================================
    // 路径转换与安全检查
    // ============================================================================

    /**
     * @brief 将绝对路径转换为相对于源路径的相对路径
     *
     * 用于在备份清单中存储相对路径（而非绝对路径），使备份可移植到不同位置恢复。
     *
     * 转换规则：
     * - 源是文件（或文件符号链接） → 相对路径 = 文件名
     * - 源是目录（或目录符号链接） → 相对路径 = 相对于源目录的路径
     *
     * 例如：源路径 = /home/user/docs，文件 = /home/user/docs/report/ch1.txt
     *       → 相对路径 = report/ch1.txt
     *
     * @param absolutePath 要转换的绝对路径
     * @return 规范化后的相对路径
     */
    QString FileScanner::relativePathFor(const QString &absolutePath) const
    {
        if (sourceIsFile_ || (sourceIsLink_ && !sourceIsDirectoryLink_))
        {
            // 单文件备份：相对路径就是文件名
            return normalizeRelativePath(QFileInfo(absolutePath).fileName());
        }
        // 目录备份：计算相对于源目录的路径
        return normalizeRelativePath(QDir(sourcePath_).relativeFilePath(absolutePath));
    }

    /**
     * @brief 规范化相对路径
     *
     * 执行两个操作：
     * 1. QDir::cleanPath() —— 消除路径中的 `.` 和 `..`，合并多余分隔符
     * 2. QDir::fromNativeSeparators() —— 将 Windows 反斜杠统一转为正斜杠
     *
     * 例如：
     * - `a/b/../c`      → `a/c`
     * - `a\\b\\c`       → `a/b/c`
     * - `./a/b/`        → `a/b`
     *
     * @param relativePath 待规范化的相对路径
     * @return 规范化后的路径（使用正斜杠）
     */
    QString FileScanner::normalizeRelativePath(const QString &relativePath)
    {
        return QDir::fromNativeSeparators(QDir::cleanPath(relativePath));
    }

    /**
     * @brief 判断相对路径是否安全（防止路径遍历攻击）
     *
     * 路径遍历攻击（Path Traversal）是指攻击者通过构造包含 `..` 的路径
     * 来访问备份目标目录之外的文件。例如：
     * - `../../etc/passwd` —— 试图访问系统文件
     * - `/absolute/path` —— 试图绕过相对路径限制
     *
     * 安全检查规则：
     * 1. 路径不能为空或 `.`
     * 2. 路径不能是绝对路径
     * 3. 路径的任何部分不能为空或 `..`
     *
     * @param relativePath 需要检查的相对路径
     * @return true 路径安全
     * @return false 包含不安全成分
     */
    bool FileScanner::isSafeRelativePath(const QString &relativePath)
    {
        const QString normalized = normalizeRelativePath(relativePath);

        // 规则1：拒绝空路径和 `.`
        if (normalized.isEmpty() || normalized == QStringLiteral("."))
        {
            return false;
        }

        // 规则2：拒绝绝对路径
        if (QFileInfo(normalized).isAbsolute())
        {
            return false;
        }

        // 规则3：拒绝包含 `..` 或空路径段的路径
        const QStringList parts = normalized.split('/');
        return std::none_of(parts.cbegin(), parts.cend(), [](const QString &part)
                            { return part.isEmpty() || part == QStringLiteral(".."); });
    }

    /**
     * @brief 检查子路径是否位于父路径内部
     *
     * 判断逻辑：childPath == parentPath 或 childPath 以 parentPath/ 开头。
     * 用于验证备份恢复时目标路径是否在允许的范围内，防止路径遍历攻击。
     *
     * 大小写处理：Windows 使用不区分大小写比较，Unix 使用区分大小写比较。
     *
     * @param parentPath 父路径（如备份目标根目录）
     * @param childPath  子路径（如要恢复的文件路径）
     * @return true 子路径在父路径内部
     * @return false 否则
     */
    bool FileScanner::isPathInside(const QString &parentPath, const QString &childPath)
    {
        const QString parent = cleanAbsolutePath(parentPath);
        const QString child = cleanAbsolutePath(childPath);
        const Qt::CaseSensitivity sensitivity = fileSystemCaseSensitivity();

        // 完全相等
        if (child.compare(parent, sensitivity) == 0)
        {
            return true;
        }
        // 子路径以 父路径/ 开头（注意加上 '/' 防止 /home/user 匹配 /home/user2）
        return child.startsWith(parent + '/', sensitivity);
    }

    // ============================================================================
    // 文件过滤
    // ============================================================================

    /**
     * @brief 判断文件是否符合过滤条件
     *
     * 过滤条件按以下顺序依次检查（AND 逻辑，所有条件必须同时满足）：
     * 1. **文件名关键字**：文件名包含关键字（不区分大小写，模糊匹配）
     * 2. **扩展名**：文件扩展名在允许列表中（不区分大小写）
     * 3. **文件大小**：文件大小在 [minSizeBytes, maxSizeBytes] 范围内
     *
     * 扩展名支持多种输入格式，均会自动规范化：
     * - `"txt"`   → 匹配 .txt
     * - `".txt"`  → 匹配 .txt
     * - `"*.txt"` → 匹配 .txt
     *
     * 如果某个过滤条件未设置（空字符串或 -1），则跳过该条件的检查。
     * 如果所有过滤条件都未设置，则所有文件都通过。
     *
     * @param fileInfo 文件信息
     * @param filter   过滤配置
     * @return true 文件符合所有过滤条件
     * @return false 文件不符合至少一个过滤条件
     */
    bool FileScanner::acceptsFilter(const QFileInfo &fileInfo, const FilterConfig &filter)
    {
        // ---- 条件1：文件名关键字过滤 ----
        // 文件名中包含关键字（不区分大小写），未设置关键字则跳过
        if (!filter.nameKeyword.trimmed().isEmpty() && !fileInfo.fileName().contains(filter.nameKeyword.trimmed(), Qt::CaseInsensitive))
        {
            return false;
        }

        // ---- 条件2：扩展名过滤 ----
        if (!filter.extensions.isEmpty())
        {
            const QString suffix = fileInfo.suffix().toLower();
            bool matched = false;
            for (QString extension : filter.extensions)
            {
                extension = extension.trimmed().toLower();
                // 规范化扩展名格式：移除 "*.txt" 中的 "*." 或 ".txt" 中的 "."
                if (extension.startsWith("*."))
                {
                    extension.remove(0, 2); // 移除 "*."
                }
                else if (extension.startsWith('.'))
                {
                    extension.remove(0, 1); // 移除 "."
                }
                if (!extension.isEmpty() && extension == suffix)
                {
                    matched = true;
                    break;
                }
            }
            if (!matched)
            {
                return false;
            }
        }

        // ---- 条件3：文件大小过滤 ----
        const qint64 size = fileInfo.size();
        // minSizeBytes >= 0 表示设置了最小大小限制，-1 表示不限制
        if (filter.minSizeBytes >= 0 && size < filter.minSizeBytes)
        {
            return false;
        }
        // maxSizeBytes >= 0 表示设置了最大大小限制，-1 表示不限制
        if (filter.maxSizeBytes >= 0 && size > filter.maxSizeBytes)
        {
            return false;
        }

        return true;
    }

} // namespace backup
