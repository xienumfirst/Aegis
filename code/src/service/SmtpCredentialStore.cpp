#include "service/SmtpCredentialStore.h"

#include <cstring>
#include <limits>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#endif

namespace backup {
namespace {

#ifdef Q_OS_WIN
QString windowsErrorMessage(DWORD errorCode)
{
    wchar_t *buffer = nullptr;
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER
                                            | FORMAT_MESSAGE_FROM_SYSTEM
                                            | FORMAT_MESSAGE_IGNORE_INSERTS,
                                        nullptr,
                                        errorCode,
                                        0,
                                        reinterpret_cast<wchar_t *>(&buffer),
                                        0,
                                        nullptr);
    QString message = length > 0 && buffer != nullptr
                          ? QString::fromWCharArray(buffer, static_cast<qsizetype>(length)).trimmed()
                          : QStringLiteral("Windows 错误 %1").arg(errorCode);
    if (buffer != nullptr) {
        LocalFree(buffer);
    }
    return message;
}

void clearSecret(QByteArray *secret)
{
    if (secret != nullptr && !secret->isEmpty()) {
        SecureZeroMemory(secret->data(), static_cast<SIZE_T>(secret->size()));
        secret->clear();
    }
}
#endif

} // namespace

const wchar_t *SmtpCredentialStore::credentialTarget()
{
    return L"Aegis/SMTP";
}

bool SmtpCredentialStore::savePassword(const QString &username,
                                       QByteArray password,
                                       QString *errorMessage)
{
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
    if (password.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("SMTP 授权码不能为空。");
        }
        return false;
    }

#ifdef Q_OS_WIN
    if (password.size() > static_cast<qsizetype>(CRED_MAX_CREDENTIAL_BLOB_SIZE)
        || password.size() > static_cast<qsizetype>(std::numeric_limits<DWORD>::max())) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("SMTP 授权码长度超过 Windows 凭据管理器限制。");
        }
        clearSecret(&password);
        return false;
    }

    std::wstring target(credentialTarget());
    std::wstring userName = username.toStdWString();
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = target.data();
    credential.CredentialBlobSize = static_cast<DWORD>(password.size());
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(password.data());
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.UserName = userName.empty() ? nullptr : userName.data();

    const BOOL written = CredWriteW(&credential, 0);
    const DWORD errorCode = written ? ERROR_SUCCESS : GetLastError();
    if (!written) {
        clearSecret(&password);
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("保存 SMTP 授权码失败：%1")
                                .arg(windowsErrorMessage(errorCode));
        }
        return false;
    }

    PCREDENTIALW storedCredential = nullptr;
    const BOOL readBack = CredReadW(credentialTarget(),
                                    CRED_TYPE_GENERIC,
                                    0,
                                    &storedCredential);
    const DWORD readBackError = readBack ? ERROR_SUCCESS : GetLastError();
    const bool matches = readBack
                         && storedCredential != nullptr
                         && storedCredential->CredentialBlobSize
                                == static_cast<DWORD>(password.size())
                         && storedCredential->CredentialBlob != nullptr
                         && std::memcmp(storedCredential->CredentialBlob,
                                        password.constData(),
                                        static_cast<std::size_t>(password.size())) == 0;
    if (storedCredential != nullptr) {
        if (storedCredential->CredentialBlob != nullptr
            && storedCredential->CredentialBlobSize > 0) {
            SecureZeroMemory(storedCredential->CredentialBlob,
                             storedCredential->CredentialBlobSize);
        }
        CredFree(storedCredential);
    }
    clearSecret(&password);
    if (!matches) {
        CredDeleteW(credentialTarget(), CRED_TYPE_GENERIC, 0);
        if (errorMessage != nullptr) {
            *errorMessage = readBack
                                ? QStringLiteral("SMTP 授权码写入后校验不一致，已删除无效凭据。")
                                : QStringLiteral("SMTP 授权码写入后无法回读：%1")
                                      .arg(windowsErrorMessage(readBackError));
        }
        return false;
    }
    return true;
#else
    Q_UNUSED(username)
    password.fill('\0');
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("当前系统不支持 Windows 凭据管理器。");
    }
    return false;
#endif
}

QByteArray SmtpCredentialStore::loadPassword(QString *errorMessage)
{
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
#ifdef Q_OS_WIN
    PCREDENTIALW credential = nullptr;
    if (!CredReadW(credentialTarget(), CRED_TYPE_GENERIC, 0, &credential)) {
        if (errorMessage != nullptr) {
            const DWORD errorCode = GetLastError();
            *errorMessage = errorCode == ERROR_NOT_FOUND
                                ? QStringLiteral("尚未保存 SMTP 授权码。")
                                : QStringLiteral("读取 SMTP 授权码失败：%1")
                                      .arg(windowsErrorMessage(errorCode));
        }
        return {};
    }

    QByteArray password(reinterpret_cast<const char *>(credential->CredentialBlob),
                        static_cast<qsizetype>(credential->CredentialBlobSize));
    if (credential->CredentialBlob != nullptr && credential->CredentialBlobSize > 0) {
        SecureZeroMemory(credential->CredentialBlob, credential->CredentialBlobSize);
    }
    CredFree(credential);
    return password;
#else
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("当前系统不支持 Windows 凭据管理器。");
    }
    return {};
#endif
}

bool SmtpCredentialStore::hasPassword()
{
#ifdef Q_OS_WIN
    PCREDENTIALW credential = nullptr;
    if (!CredReadW(credentialTarget(), CRED_TYPE_GENERIC, 0, &credential)) {
        return false;
    }
    if (credential->CredentialBlob != nullptr && credential->CredentialBlobSize > 0) {
        SecureZeroMemory(credential->CredentialBlob, credential->CredentialBlobSize);
    }
    CredFree(credential);
    return true;
#else
    return false;
#endif
}

bool SmtpCredentialStore::removePassword(QString *errorMessage)
{
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
#ifdef Q_OS_WIN
    if (CredDeleteW(credentialTarget(), CRED_TYPE_GENERIC, 0)) {
        return true;
    }
    const DWORD errorCode = GetLastError();
    if (errorCode == ERROR_NOT_FOUND) {
        return true;
    }
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("删除 SMTP 授权码失败：%1")
                            .arg(windowsErrorMessage(errorCode));
    }
    return false;
#else
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("当前系统不支持 Windows 凭据管理器。");
    }
    return false;
#endif
}

} // namespace backup
