/**
 * @file EncryptionStrategy.h
 * @brief 加密算法策略接口和实现
 *
 * 定义加密算法的抽象接口，提供加密档案处理功能，以及支持的加密算法工厂。
 */

#pragma once

#include "core/BackupTypes.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <functional>
#include <memory>

namespace backup
{

    /**
     * @class EncryptionStrategy
     * @brief 加密算法的抽象基类
     *
     * 定义了加密算法实现需要遵循的接口。基于AEAD（认证加密）模式。
     */
    class EncryptionStrategy
    {
    public:
        virtual ~EncryptionStrategy() = default;

        /**
         * @brief 获取此策略支持的加密算法类型
         * @return EncryptionAlgorithm 算法类型
         */
        virtual EncryptionAlgorithm algorithm() const = 0;

        /**
         * @brief 获取算法的显示名称
         * @return QString 算法名称（用于UI显示）
         */
        virtual QString displayName() const = 0;

        /**
         * @brief 获取加密密钥的字节长度
         * @return qsizetype 密钥字节长度
         */
        virtual qsizetype keyBytes() const = 0;

        /**
         * @brief 获取随机数（nonce）的字节长度
         * @return qsizetype 随机数字节长度
         */
        virtual qsizetype nonceBytes() const = 0;

        /**
         * @brief 获取消息认证码（MAC）的字节长度
         * @return qsizetype MAC字节长度
         */
        virtual qsizetype macBytes() const = 0;

        /**
         * @brief 加密数据
         *
         * 使用AEAD模式加密明文数据。
         *
         * @param plainText 明文数据
         * @param associatedData 相关数据（认证但不加密）
         * @param key 加密密钥（字节长度必须等于keyBytes()）
         * @param nonce 随机数（字节长度必须等于nonceBytes()）
         * @param cipherText 输出密文数据（包含MAC）
         * @param errorMessage 错误信息（可选）
         * @return true 加密成功
         * @return false 加密失败
         */
        virtual bool encrypt(const QByteArray &plainText,
                             const QByteArray &associatedData,
                             const QByteArray &key,
                             const QByteArray &nonce,
                             QByteArray *cipherText,
                             QString *errorMessage) const = 0;

        /**
         * @brief 解密数据
         *
         * 使用AEAD模式解密密文数据并验证认证码。
         *
         * @param cipherText 密文数据（包含MAC）
         * @param associatedData 相关数据（必须与加密时的相同）
         * @param key 解密密钥（必须与加密时的相同）
         * @param nonce 随机数（必须与加密时的相同）
         * @param plainText 输出明文数据
         * @param errorMessage 错误信息（可选）
         * @return true 解密成功且认证通过
         * @return false 解密失败或认证失败
         */
        virtual bool decrypt(const QByteArray &cipherText,
                             const QByteArray &associatedData,
                             const QByteArray &key,
                             const QByteArray &nonce,
                             QByteArray *plainText,
                             QString *errorMessage) const = 0;
    };

    /**
     * @class EncryptionStrategyFactory
     * @brief 加密算法工厂类
     *
     * 提供支持的加密算法列表、显示名称和创建相应策略的工厂方法。
     */
    class EncryptionStrategyFactory
    {
    public:
        /**
         * @brief 获取所有支持的加密算法列表
         * @return QList<EncryptionAlgorithm> 支持的算法列表
         */
        static QList<EncryptionAlgorithm> supportedAlgorithms();

        /**
         * @brief 获取指定算法的显示名称
         * @param algorithm 加密算法类型
         * @return QString 算法显示名称
         */
        static QString displayName(EncryptionAlgorithm algorithm);

        /**
         * @brief 创建指定算法的加密策略实例
         * @param algorithm 加密算法类型
         * @param errorMessage 错误信息（可选）
         * @return std::unique_ptr<EncryptionStrategy> 策略实例；失败时返回nullptr
         */
        static std::unique_ptr<EncryptionStrategy> create(EncryptionAlgorithm algorithm,
                                                          QString *errorMessage);
    };

    /**
     * @class EncryptionArchive
     * @brief 加密档案文件操作
     *
     * 提供加密文件的创建和解密功能。加密档案格式为.qbakze。
     * 使用密码导出密钥（使用Argon2id KDF）来加密档案。
     */
    class EncryptionArchive
    {
    public:
        /// @brief 进度回调函数类型：(已处理字节数, 总字节数)
        using ProgressCallback = std::function<void(quint64, quint64)>;

        static constexpr const char *kExtension = "qbakze"; ///< 加密档案文件扩展名

        /**
         * @brief 判断指定路径是否为加密档案文件
         * @param path 文件路径
         * @return true 如果文件扩展名为.qbakze
         * @return false 否则
         */
        static bool isEncryptedPath(const QString &path);

        /**
         * @brief 加密文件
         *
         * 使用密码加密源文件为加密档案文件。内部使用Argon2id从密码生成密钥。
         *
         * @param sourcePath 源文件路径
         * @param targetPath 输出加密档案文件路径
         * @param password 加密密码
         * @param algorithm 使用的加密算法
         * @param errorMessage 错误信息（可选）
         * @param progressCallback 进度回调（可选）
         * @return true 加密成功
         * @return false 加密失败，errorMessage中包含错误原因
         */
        static bool encryptFile(const QString &sourcePath,
                                const QString &targetPath,
                                const QByteArray &password,
                                EncryptionAlgorithm algorithm,
                                QString *errorMessage,
                                ProgressCallback progressCallback = {});

        /**
         * @brief 解密文件
         *
         * 读取加密档案文件并使用密码解密为原始文件。
         *
         * @param sourcePath 加密档案文件路径
         * @param targetPath 输出文件路径
         * @param password 解密密码
         * @param errorMessage 错误信息（可选）
         * @param progressCallback 进度回调（可选）
         * @return true 解密成功
         * @return false 解密失败，errorMessage中包含错误原因
         */
        static bool decryptFile(const QString &sourcePath,
                                const QString &targetPath,
                                const QByteArray &password,
                                QString *errorMessage,
                                ProgressCallback progressCallback = {});
    };

} // namespace backup
