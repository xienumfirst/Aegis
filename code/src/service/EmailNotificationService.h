#pragma once

#include "core/AutomationTypes.h"

#include <QObject>
#include <QSet>

class QThread;

namespace backup {

struct EmailDeliveryRequest
{
    QString requestId;
    QString taskId;
    QString recipientAddress;
    QString subject;
    QString body;
};

class EmailNotificationService final : public QObject
{
    Q_OBJECT

public:
    explicit EmailNotificationService(QObject *parent = nullptr);
    ~EmailNotificationService() override;

    void setServerSettings(const EmailServerSettings &settings);
    EmailServerSettings serverSettings() const;

    bool savePassword(const QByteArray &password, QString *errorMessage = nullptr);
    bool hasStoredPassword() const;
    bool removePassword(QString *errorMessage = nullptr);
    bool send(const EmailDeliveryRequest &request, QString *errorMessage = nullptr);

    static bool validateServerSettings(const EmailServerSettings &settings,
                                       QString *errorMessage = nullptr);
    static bool validateEmailAddress(const QString &address);
    static QByteArray buildMimeMessage(const EmailServerSettings &settings,
                                       const EmailDeliveryRequest &request);

signals:
    void deliveryFinished(const QString &requestId,
                          const QString &taskId,
                          bool success,
                          const QString &message);

private:
    EmailServerSettings settings_;
    QSet<QThread *> activeThreads_;
};

} // namespace backup
