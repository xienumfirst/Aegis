#include <QtTest>

#include "service/EmailNotificationService.h"

class EmailNotificationServiceTest : public QObject
{
    Q_OBJECT

private slots:
    void validatesServerSettingsAndAddresses();
    void buildsUtf8MimeMessage();
};

void EmailNotificationServiceTest::validatesServerSettingsAndAddresses()
{
    backup::EmailServerSettings settings;
    settings.host = QStringLiteral("smtp.example.com");
    settings.port = 587;
    settings.securityMode = backup::SmtpSecurityMode::StartTls;
    settings.username = QStringLiteral("sender@example.com");
    settings.senderAddress = QStringLiteral("sender@example.com");

    QString errorMessage;
    QVERIFY2(backup::EmailNotificationService::validateServerSettings(
                 settings, &errorMessage),
             qPrintable(errorMessage));
    QVERIFY(backup::EmailNotificationService::validateEmailAddress(
        QStringLiteral("receiver+backup@example.com")));
    QVERIFY(!backup::EmailNotificationService::validateEmailAddress(
        QStringLiteral("receiver@example")));
    QVERIFY(!backup::EmailNotificationService::validateEmailAddress(
        QStringLiteral("receiver@example.com\r\nBcc: attacker@example.com")));

    settings.host = QStringLiteral("smtp://example.com");
    QVERIFY(!backup::EmailNotificationService::validateServerSettings(
        settings, &errorMessage));
    settings.host = QStringLiteral("smtp.example.com");
    settings.port = 0;
    QVERIFY(!backup::EmailNotificationService::validateServerSettings(
        settings, &errorMessage));
    settings.port = 465;
    settings.senderAddress = QStringLiteral("not-an-email");
    QVERIFY(!backup::EmailNotificationService::validateServerSettings(
        settings, &errorMessage));
}

void EmailNotificationServiceTest::buildsUtf8MimeMessage()
{
    backup::EmailServerSettings settings;
    settings.senderAddress = QStringLiteral("sender@example.com");
    backup::EmailDeliveryRequest request;
    request.recipientAddress = QStringLiteral("receiver@example.com");
    request.subject = QStringLiteral("定时备份成功：课程资料");
    request.body = QStringLiteral("任务名称：课程资料\n执行结果：成功");

    const QByteArray message = backup::EmailNotificationService::buildMimeMessage(
        settings, request);
    QVERIFY(message.contains("From: Aegis <sender@example.com>\r\n"));
    QVERIFY(message.contains("To: <receiver@example.com>\r\n"));
    QVERIFY(message.contains("Subject: =?UTF-8?B?"));
    QVERIFY(message.contains("Content-Type: text/plain; charset=UTF-8\r\n"));
    QVERIFY(message.contains("Content-Transfer-Encoding: base64\r\n"));

    const qsizetype bodyOffset = message.indexOf("\r\n\r\n");
    QVERIFY(bodyOffset >= 0);
    QByteArray encodedBody = message.mid(bodyOffset + 4);
    encodedBody.replace("\r", "");
    encodedBody.replace("\n", "");
    QCOMPARE(QByteArray::fromBase64(encodedBody), request.body.toUtf8());
}

QTEST_MAIN(EmailNotificationServiceTest)

#include "EmailNotificationServiceTest.moc"
