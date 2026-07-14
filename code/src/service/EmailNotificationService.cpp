#include "service/EmailNotificationService.h"

#include "service/SmtpCredentialStore.h"

#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QThread>
#include <QUrl>

#include <curl/curl.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>

namespace backup {
namespace {

constexpr long kConnectTimeoutSeconds = 15;
constexpr long kTransferTimeoutSeconds = 45;

struct UploadState
{
    QByteArray payload;
    qsizetype offset = 0;
};

struct DeliveryResult
{
    bool success = false;
    QString message;
};

struct SmtpTrace
{
    QByteArray lastErrorResponse;
};

size_t readPayload(char *buffer, size_t size, size_t itemCount, void *userData)
{
    if (buffer == nullptr || userData == nullptr || size == 0 || itemCount == 0) {
        return 0;
    }
    auto *state = static_cast<UploadState *>(userData);
    const size_t capacity = size > std::numeric_limits<size_t>::max() / itemCount
                                ? std::numeric_limits<size_t>::max()
                                : size * itemCount;
    const qsizetype remaining = state->payload.size() - state->offset;
    const size_t amount = std::min(capacity, static_cast<size_t>(qMax<qsizetype>(0, remaining)));
    if (amount == 0) {
        return 0;
    }
    std::memcpy(buffer, state->payload.constData() + state->offset, amount);
    state->offset += static_cast<qsizetype>(amount);
    return amount;
}

int transferProgress(void *, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return QThread::currentThread()->isInterruptionRequested() ? 1 : 0;
}

int captureServerResponse(CURL *, curl_infotype type, char *data, size_t size, void *userData)
{
    if ((type != CURLINFO_HEADER_IN && type != CURLINFO_DATA_IN)
        || data == nullptr || userData == nullptr || size == 0) {
        return 0;
    }

    auto *trace = static_cast<SmtpTrace *>(userData);
    const QList<QByteArray> lines = QByteArray(data, static_cast<qsizetype>(size)).split('\n');
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.size() >= 3
            && (line.front() == '4' || line.front() == '5')
            && line.at(1) >= '0' && line.at(1) <= '9'
            && line.at(2) >= '0' && line.at(2) <= '9') {
            trace->lastErrorResponse = line;
        }
    }
    return 0;
}

QByteArray foldedBase64(const QByteArray &input)
{
    const QByteArray encoded = input.toBase64();
    QByteArray folded;
    folded.reserve(encoded.size() + encoded.size() / 76 * 2 + 2);
    for (qsizetype offset = 0; offset < encoded.size(); offset += 76) {
        folded.append(encoded.mid(offset, 76));
        folded.append("\r\n");
    }
    if (encoded.isEmpty()) {
        folded.append("\r\n");
    }
    return folded;
}

QByteArray encodedHeader(const QString &text)
{
    return QByteArrayLiteral("=?UTF-8?B?") + text.toUtf8().toBase64() + QByteArrayLiteral("?=");
}

QString normalizedHost(const QString &host)
{
    return host.trimmed().toLower();
}

QString smtpUrl(const EmailServerSettings &settings)
{
    QUrl url;
    url.setScheme(settings.securityMode == SmtpSecurityMode::ImplicitTls
                      ? QStringLiteral("smtps")
                      : QStringLiteral("smtp"));
    url.setHost(normalizedHost(settings.host));
    url.setPort(settings.port);
    return QString::fromUtf8(url.toEncoded(QUrl::FullyEncoded));
}

bool initializeCurl(QString *errorMessage)
{
    static std::once_flag flag;
    static CURLcode initializationResult = CURLE_FAILED_INIT;
    std::call_once(flag, []() {
        initializationResult = curl_global_init(CURL_GLOBAL_DEFAULT);
    });
    if (initializationResult == CURLE_OK) {
        return true;
    }
    if (errorMessage != nullptr) {
        *errorMessage = QStringLiteral("初始化 libcurl 失败：%1")
                            .arg(QString::fromLatin1(curl_easy_strerror(initializationResult)));
    }
    return false;
}

DeliveryResult deliver(const EmailServerSettings &settings,
                       const EmailDeliveryRequest &request,
                       QByteArray password)
{
    DeliveryResult result;
    QString initializationError;
    if (!initializeCurl(&initializationError)) {
        result.message = initializationError;
        password.fill('\0');
        return result;
    }

    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), &curl_easy_cleanup);
    if (!curl) {
        result.message = QStringLiteral("创建 libcurl SMTP 会话失败。");
        password.fill('\0');
        return result;
    }

    const QByteArray url = smtpUrl(settings).toUtf8();
    const QByteArray username = settings.username.toUtf8();
    const QByteArray sender = QByteArrayLiteral("<") + settings.senderAddress.toUtf8()
                              + QByteArrayLiteral(">");
    const QByteArray recipient = QByteArrayLiteral("<") + request.recipientAddress.toUtf8()
                                 + QByteArrayLiteral(">");
    UploadState upload{EmailNotificationService::buildMimeMessage(settings, request), 0};
    SmtpTrace trace;
    std::array<char, CURL_ERROR_SIZE> errorBuffer{};
    curl_slist *recipientList = nullptr;
    recipientList = curl_slist_append(recipientList, recipient.constData());
    if (recipientList == nullptr) {
        result.message = QStringLiteral("创建 SMTP 收件人列表失败。");
        password.fill('\0');
        return result;
    }
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> recipients(
        recipientList, &curl_slist_free_all);

    auto setOption = [&result, &curl](CURLoption option, auto value) {
        const CURLcode code = curl_easy_setopt(curl.get(), option, value);
        if (code == CURLE_OK) {
            return true;
        }
        result.message = QStringLiteral("设置 libcurl SMTP 参数失败：%1")
                             .arg(QString::fromLatin1(curl_easy_strerror(code)));
        return false;
    };

    const bool optionsOk = setOption(CURLOPT_URL, url.constData())
                           && setOption(CURLOPT_PROTOCOLS_STR, "smtp,smtps")
                           && setOption(CURLOPT_USERNAME, username.constData())
                           && setOption(CURLOPT_PASSWORD, password.constData())
                           && setOption(CURLOPT_LOGIN_OPTIONS, "AUTH=LOGIN")
                           && setOption(CURLOPT_MAIL_FROM, sender.constData())
                           && setOption(CURLOPT_MAIL_RCPT, recipients.get())
                           && setOption(CURLOPT_UPLOAD, 1L)
                           && setOption(CURLOPT_READFUNCTION, &readPayload)
                           && setOption(CURLOPT_READDATA, &upload)
                           && setOption(CURLOPT_INFILESIZE_LARGE,
                                        static_cast<curl_off_t>(upload.payload.size()))
                           && setOption(CURLOPT_CONNECTTIMEOUT, kConnectTimeoutSeconds)
                           && setOption(CURLOPT_TIMEOUT, kTransferTimeoutSeconds)
                           && setOption(CURLOPT_NOSIGNAL, 1L)
                           && setOption(CURLOPT_VERBOSE, 1L)
                           && setOption(CURLOPT_DEBUGFUNCTION, &captureServerResponse)
                           && setOption(CURLOPT_DEBUGDATA, &trace)
                           && setOption(CURLOPT_NOPROGRESS, 0L)
                           && setOption(CURLOPT_XFERINFOFUNCTION, &transferProgress)
                           && setOption(CURLOPT_SSL_VERIFYPEER, 1L)
                           && setOption(CURLOPT_SSL_VERIFYHOST, 2L)
                           && setOption(CURLOPT_ERRORBUFFER, errorBuffer.data());
    if (!optionsOk) {
        password.fill('\0');
        return result;
    }
    if (settings.securityMode == SmtpSecurityMode::StartTls
        && !setOption(CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL))) {
        password.fill('\0');
        return result;
    }

    const CURLcode performResult = curl_easy_perform(curl.get());
    password.fill('\0');
    if (performResult != CURLE_OK) {
        if (performResult == CURLE_ABORTED_BY_CALLBACK
            && QThread::currentThread()->isInterruptionRequested()) {
            result.message = QStringLiteral("邮件发送已取消。");
            return result;
        }
        const QString detail = !trace.lastErrorResponse.isEmpty()
                                   ? QString::fromUtf8(trace.lastErrorResponse)
                                   : errorBuffer.front() != '\0'
                                         ? QString::fromLocal8Bit(errorBuffer.data())
                                         : QString::fromLatin1(
                                               curl_easy_strerror(performResult));
        result.message = performResult == CURLE_LOGIN_DENIED
                             ? QStringLiteral("SMTP 服务器拒绝登录：%1。请检查登录账号与授权码是否对应。")
                                   .arg(detail)
                             : QStringLiteral("邮件发送失败：%1").arg(detail);
        return result;
    }

    result.success = true;
    result.message = QStringLiteral("邮件已发送至 %1。").arg(request.recipientAddress);
    return result;
}

} // namespace

EmailNotificationService::EmailNotificationService(QObject *parent)
    : QObject(parent)
{
}

EmailNotificationService::~EmailNotificationService()
{
    const QList<QThread *> threads = activeThreads_.values();
    for (QThread *thread : threads) {
        disconnect(thread, nullptr, this, nullptr);
        thread->requestInterruption();
        thread->wait();
        delete thread;
    }
    activeThreads_.clear();
}

void EmailNotificationService::setServerSettings(const EmailServerSettings &settings)
{
    settings_ = settings;
}

EmailServerSettings EmailNotificationService::serverSettings() const
{
    return settings_;
}

bool EmailNotificationService::savePassword(const QByteArray &password, QString *errorMessage)
{
    return SmtpCredentialStore::savePassword(settings_.username, password, errorMessage);
}

bool EmailNotificationService::hasStoredPassword() const
{
    return SmtpCredentialStore::hasPassword();
}

bool EmailNotificationService::removePassword(QString *errorMessage)
{
    return SmtpCredentialStore::removePassword(errorMessage);
}

bool EmailNotificationService::send(const EmailDeliveryRequest &request,
                                    QString *errorMessage)
{
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
    if (!validateServerSettings(settings_, errorMessage)) {
        return false;
    }
    if (!validateEmailAddress(request.recipientAddress)) {
        if (errorMessage != nullptr) {
            *errorMessage = QStringLiteral("收件邮箱格式无效。");
        }
        return false;
    }

    QString credentialError;
    QByteArray password = SmtpCredentialStore::loadPassword(&credentialError);
    if (password.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = credentialError;
        }
        return false;
    }

    const EmailServerSettings settings = settings_;
    auto result = std::make_shared<DeliveryResult>();
    QThread *thread = QThread::create(
        [settings, request, password = std::move(password), result]() mutable {
            *result = deliver(settings, request, std::move(password));
        });
    activeThreads_.insert(thread);
    connect(thread, &QThread::finished, this,
            [this, thread, request, result]() {
                activeThreads_.remove(thread);
                emit deliveryFinished(request.requestId,
                                      request.taskId,
                                      result->success,
                                      result->message);
                thread->deleteLater();
            });
    thread->start();
    return true;
}

bool EmailNotificationService::validateServerSettings(const EmailServerSettings &settings,
                                                       QString *errorMessage)
{
    QString error;
    const QString host = settings.host.trimmed();
    if (host.isEmpty() || host.contains(QRegularExpression(QStringLiteral("[\\s/:]")))) {
        error = QStringLiteral("SMTP 服务器地址无效，请填写类似 smtp.example.com 的主机名。");
    } else if (settings.port == 0) {
        error = QStringLiteral("SMTP 端口必须在 1 到 65535 之间。");
    } else if (settings.securityMode != SmtpSecurityMode::StartTls
               && settings.securityMode != SmtpSecurityMode::ImplicitTls) {
        error = QStringLiteral("SMTP 加密连接模式无效。");
    } else if (settings.username.trimmed().isEmpty()) {
        error = QStringLiteral("SMTP 登录账号不能为空。");
    } else if (!validateEmailAddress(settings.senderAddress)) {
        error = QStringLiteral("发件邮箱格式无效。");
    }

    if (!error.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = error;
        }
        return false;
    }
    if (errorMessage != nullptr) {
        errorMessage->clear();
    }
    return true;
}

bool EmailNotificationService::validateEmailAddress(const QString &address)
{
    const QString value = address.trimmed();
    if (value.size() > 254 || value.contains('\r') || value.contains('\n')) {
        return false;
    }
    static const QRegularExpression pattern(
        QStringLiteral("^[A-Za-z0-9.!#$%&'*+/=?^_`{|}~-]+@"
                       "[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?"
                       "(?:\\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)+$"));
    return pattern.match(value).hasMatch();
}

QByteArray EmailNotificationService::buildMimeMessage(const EmailServerSettings &settings,
                                                       const EmailDeliveryRequest &request)
{
    const QString date = QLocale::c().toString(QDateTime::currentDateTimeUtc(),
                                               QStringLiteral("ddd, dd MMM yyyy HH:mm:ss 'GMT'"));
    QByteArray message;
    message.append("Date: ");
    message.append(date.toLatin1());
    message.append("\r\nFrom: Aegis <");
    message.append(settings.senderAddress.toUtf8());
    message.append(">\r\nTo: <");
    message.append(request.recipientAddress.toUtf8());
    message.append(">\r\nSubject: ");
    message.append(encodedHeader(request.subject));
    message.append("\r\nMIME-Version: 1.0\r\n");
    message.append("Content-Type: text/plain; charset=UTF-8\r\n");
    message.append("Content-Transfer-Encoding: base64\r\n\r\n");
    message.append(foldedBase64(request.body.toUtf8()));
    return message;
}

} // namespace backup
