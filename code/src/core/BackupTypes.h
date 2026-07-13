/**
 * @file BackupTypes.h
 * @brief 定义备份系统的核心数据类型和配置结构体
 *
 * 本文件包含了备份系统使用的各种枚举和数据结构定义，包括：
 * - 压缩和加密算法枚举
 * - 备份配置结构（BackupConfig）
 * - 恢复配置结构（RestoreConfig）
 * - 各种文件、目录、链接条目结构
 * - 操作结果结构体
 */

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>

namespace backup
{

    /**
     * @enum CompressionAlgorithm
     * @brief 支持的压缩算法枚举
     * - Rle: 游程编码压缩
     * - Huffman: 霍夫曼编码压缩
     * - Deflate: DEFLATE压缩算法（zlib兼容）
     * - Lz4: LZ4快速压缩算法
     */
    enum class CompressionAlgorithm
    {
        Rle = 1,     ///< 游程编码
        Huffman = 2, ///< 霍夫曼编码
        Deflate = 3, ///< DEFLATE算法（默认）
        Lz4 = 4      ///< LZ4压缩
    };

    /**
     * @enum EncryptionAlgorithm
     * @brief 支持的加密算法枚举
     * - XChaCha20Poly1305Ietf: 现代化的认证加密算法，基于libsodium库
     * - Aes256Gcm: AES-256-GCM认证加密算法，需要CPU硬件支持
     * - Aegis256: AEGIS-256认证加密算法，优先用于支持AES硬件加速的平台
     */
    enum class EncryptionAlgorithm
    {
        XChaCha20Poly1305Ietf = 1, ///< XChaCha20 + Poly1305 AEAD加密
        Aes256Gcm = 2,             ///< AES-256-GCM AEAD加密
        Aegis256 = 3               ///< AEGIS-256 AEAD加密
    };

    /**
     * @struct FilterConfig
     * @brief 备份文件过滤配置
     *
     * 用于在备份过程中选择性地包含或排除特定的文件。
     * 所有过滤条件都是可选的，未指定的条件不会进行过滤。
     */
    struct FilterConfig
    {
        QStringList extensions;   ///< 文件扩展名列表（如 "txt", "jpg"）
        QString nameKeyword;      ///< 文件名关键字（模糊匹配，不区分大小写）
        qint64 minSizeBytes = -1; ///< 最小文件大小（字节），-1表示不限制
        qint64 maxSizeBytes = -1; ///< 最大文件大小（字节），-1表示不限制

        /**
         * @brief 判断过滤配置是否被启用（是否有任何过滤条件）
         * @return true 如果至少有一个过滤条件被设置
         * @return false 如果所有过滤条件都未设置
         */
        bool isEnabled() const
        {
            return !extensions.isEmpty() || !nameKeyword.trimmed().isEmpty() || minSizeBytes >= 0 || maxSizeBytes >= 0;
        }
    };

    /**
     * @struct BackupConfig
     * @brief 备份操作配置
     *
     * 包含备份时所需的所有参数，如源路径、目标路径、压缩/加密算法等。
     */
    struct BackupConfig
    {
        /**
         * @enum OutputMode
         * @brief 备份输出模式
         * - Directory: 备份为目录结构（不压缩不加密）
         * - Package: 备份为未压缩的打包文件(.qbak)
         * - CompressedPackage: 备份为压缩包(.qbakz)
         * - EncryptedCompressedPackage: 备份为加密压缩包(.qbakze)
         */
        enum class OutputMode
        {
            Directory,                 ///< 目录模式
            Package,                   ///< 打包模式
            CompressedPackage,         ///< 压缩包模式
            EncryptedCompressedPackage ///< 加密压缩包模式
        };

        QString sourcePath;                                                                   ///< 备份源路径（文件或目录）
        QString targetRootDir;                                                                ///< 备份目标根目录
        OutputMode outputMode = OutputMode::Directory;                                        ///< 输出模式，默认为目录模式
        CompressionAlgorithm compressionAlgorithm = CompressionAlgorithm::Deflate;            ///< 压缩算法，默认DEFLATE
        EncryptionAlgorithm encryptionAlgorithm = EncryptionAlgorithm::XChaCha20Poly1305Ietf; ///< 加密算法
        QByteArray encryptionPassword;                                                        ///< 加密密码（当使用加密模式时）
        FilterConfig filter;                                                                  ///< 文件过滤配置
    };

    /**
     * @struct RestoreConfig
     * @brief 恢复操作配置
     *
     * 包含恢复备份时所需的参数。
     */
    struct RestoreConfig
    {
        QString backupDir;              ///< 备份文件或目录的路径
        QString restoreDir;             ///< 恢复目标目录
        bool overwriteExisting = false; ///< 是否覆盖已存在的文件和目录
        QByteArray encryptionPassword;  ///< 解密密码（用于加密备份）
    };

    /**
     * @struct FileEntry
     * @brief 备份中的文件条目信息
     *
     * 记录备份中一个普通文件的元数据。
     */
    struct FileEntry
    {
        QString relativePath;   ///< 相对于备份根目录的路径
        qint64 size = 0;        ///< 文件大小（字节）
        QDateTime lastModified; ///< 文件最后修改时间（UTC）
        QString sha256;         ///< 文件SHA256哈希值（十六进制字符串）
    };

    /**
     * @struct DirectoryEntry
     * @brief 备份中的目录条目信息
     *
     * 记录备份中一个目录的元数据。
     */
    struct DirectoryEntry
    {
        QString relativePath;   ///< 相对于备份根目录的目录路径
        QDateTime lastModified; ///< 目录最后修改时间（UTC）
    };

    /**
     * @struct LinkEntry
     * @brief 备份中的符号链接条目信息
     *
     * 记录备份中一个符号链接的信息，包括其目标路径。
     * 如果链接指向备份范围内的文件，会记录相对路径用于恢复。
     */
    struct LinkEntry
    {
        QString relativePath;               ///< 符号链接的相对路径
        QString targetPath;                 ///< 链接的目标路径（原始形式）
        QString internalTargetRelativePath; ///< 如果目标在备份范围内，存储相对路径；否则为空
        bool targetIsDirectory = false;     ///< 目标是否为目录
        QDateTime lastModified;             ///< 链接的最后修改时间（UTC）
    };

    /**
     * @struct HardLinkEntry
     * @brief 备份中的硬链接条目信息
     *
     * 记录备份中一个硬链接的信息。硬链接通常指向同一备份中的另一个文件，
     * 在恢复时会创建指向源文件的硬链接。
     */
    struct HardLinkEntry
    {
        QString relativePath;       ///< 硬链接的相对路径
        QString sourceRelativePath; ///< 硬链接指向的原文件的相对路径
        QDateTime lastModified;     ///< 硬链接的最后修改时间（UTC）
    };

    /**
     * @struct OperationResult
     * @brief 备份或恢复操作的结果
     *
     * 包含操作是否成功、错误信息和统计数据等。
     */
    struct OperationResult
    {
        bool success = false;         ///< 操作是否成功
        QString message;              ///< 结果消息或错误描述
        QString outputPath;           ///< 输出路径（成功时有效）
        int processedFiles = 0;       ///< 处理的普通文件数
        int processedDirectories = 0; ///< 处理的目录数
        int processedLinks = 0;       ///< 处理的符号链接数
        int processedHardLinks = 0;   ///< 处理的硬链接数
        int skippedFiles = 0;         ///< 跳过的文件数
        qint64 processedBytes = 0;    ///< 处理的字节数
    };

} // namespace backup
