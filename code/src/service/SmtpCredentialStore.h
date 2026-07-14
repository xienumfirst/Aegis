#pragma once

#include <QByteArray>
#include <QString>

namespace backup {

class SmtpCredentialStore final
{
public:
    static bool savePassword(const QString &username,
                             QByteArray password,
                             QString *errorMessage = nullptr);
    static QByteArray loadPassword(QString *errorMessage = nullptr);
    static bool hasPassword();
    static bool removePassword(QString *errorMessage = nullptr);

private:
    static const wchar_t *credentialTarget();
};

} // namespace backup
