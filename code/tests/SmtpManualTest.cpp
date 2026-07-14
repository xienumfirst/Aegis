#include <curl/curl.h>

#if __has_include("SmtpManualConfig.local.h")
#include "SmtpManualConfig.local.h"
#else
#include "SmtpManualConfig.example.h"
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <string_view>

namespace {

struct UploadState
{
    std::string payload;
    std::size_t offset = 0;
};

struct SmtpTrace
{
    bool connected = false;
    bool authenticated = false;
    bool dataAccepted = false;
    std::string lastErrorResponse;
};

bool containsPlaceholder(std::string_view value)
{
    return value.empty() || value.find("YOUR_") != std::string_view::npos
           || value.find("RECIPIENT") != std::string_view::npos;
}

std::size_t readPayload(char *buffer, std::size_t size, std::size_t count, void *userData)
{
    if (buffer == nullptr || userData == nullptr || size == 0 || count == 0) {
        return 0;
    }

    auto *state = static_cast<UploadState *>(userData);
    const std::size_t capacity = size > std::numeric_limits<std::size_t>::max() / count
                                     ? std::numeric_limits<std::size_t>::max()
                                     : size * count;
    const std::size_t remaining = state->payload.size() - state->offset;
    const std::size_t amount = std::min(capacity, remaining);
    if (amount == 0) {
        return 0;
    }

    std::memcpy(buffer, state->payload.data() + state->offset, amount);
    state->offset += amount;
    return amount;
}

void inspectServerLine(const std::string &line, SmtpTrace *trace)
{
    if (line.size() < 3 || trace == nullptr) {
        return;
    }
    if (line.rfind("220", 0) == 0) {
        trace->connected = true;
    } else if (line.rfind("235", 0) == 0) {
        trace->authenticated = true;
    } else if (line.rfind("354", 0) == 0) {
        trace->dataAccepted = true;
    } else if (line.front() == '4' || line.front() == '5') {
        trace->lastErrorResponse = line;
    }
}

int debugCallback(CURL *, curl_infotype type, char *data, std::size_t size, void *userData)
{
    // Only server-to-client protocol lines are printed. Client AUTH payloads,
    // including the Base64 encoded username and authorization code, are ignored.
    if ((type != CURLINFO_HEADER_IN && type != CURLINFO_DATA_IN)
        || data == nullptr || userData == nullptr || size == 0) {
        return 0;
    }

    auto *trace = static_cast<SmtpTrace *>(userData);
    std::string response(data, size);
    std::size_t offset = 0;
    while (offset < response.size()) {
        const std::size_t end = response.find('\n', offset);
        std::string line = response.substr(
            offset, end == std::string::npos ? std::string::npos : end - offset);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        if (!line.empty()) {
            std::cout << "S: " << line << '\n';
            inspectServerLine(line, trace);
        }
        if (end == std::string::npos) {
            break;
        }
        offset = end + 1;
    }
    return 0;
}

std::string buildPayload()
{
    using namespace smtp_manual_config;
    return std::string("From: Aegis SMTP Test <") + kSender
           + ">\r\nTo: <" + kRecipient
           + ">\r\nSubject: Aegis SMTP manual test\r\n"
             "MIME-Version: 1.0\r\n"
             "Content-Type: text/plain; charset=UTF-8\r\n\r\n"
             "This email was sent by the standalone Aegis SMTP diagnostic.\r\n";
}

} // namespace

int main()
{
    using namespace smtp_manual_config;
    if (containsPlaceholder(kUsername) || containsPlaceholder(kAuthorizationCode)
        || containsPlaceholder(kSender) || containsPlaceholder(kRecipient)) {
        std::cerr << "Edit code/tests/SmtpManualConfig.local.h before running this test.\n";
        return 2;
    }

    std::cout << "SMTP server: " << kServer << ':' << kPort << '\n'
              << "Username: " << kUsername << '\n'
              << "Sender: " << kSender << '\n'
              << "Recipient: " << kRecipient << '\n'
              << "Authorization code length: " << std::strlen(kAuthorizationCode)
              << " (value hidden)\n"
              << "Authentication mechanism: AUTH LOGIN\n\n";

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        std::cerr << "curl_global_init failed.\n";
        return 1;
    }

    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(
        curl_easy_init(), &curl_easy_cleanup);
    if (!curl) {
        std::cerr << "curl_easy_init failed.\n";
        curl_global_cleanup();
        return 1;
    }

    const std::string url = std::string("smtps://") + kServer + ':'
                            + std::to_string(kPort);
    const std::string sender = std::string("<") + kSender + '>';
    const std::string recipient = std::string("<") + kRecipient + '>';
    UploadState upload{buildPayload(), 0};
    SmtpTrace trace;
    std::array<char, CURL_ERROR_SIZE> errorBuffer{};
    curl_slist *rawRecipients = curl_slist_append(nullptr, recipient.c_str());
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> recipients(
        rawRecipients, &curl_slist_free_all);
    if (!recipients) {
        std::cerr << "Could not allocate the recipient list.\n";
        curl.reset();
        curl_global_cleanup();
        return 1;
    }

    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "smtp,smtps");
    curl_easy_setopt(curl.get(), CURLOPT_USERNAME, kUsername);
    curl_easy_setopt(curl.get(), CURLOPT_PASSWORD, kAuthorizationCode);
    curl_easy_setopt(curl.get(), CURLOPT_LOGIN_OPTIONS, "AUTH=LOGIN");
    curl_easy_setopt(curl.get(), CURLOPT_MAIL_FROM, sender.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_MAIL_RCPT, recipients.get());
    curl_easy_setopt(curl.get(), CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_READFUNCTION, &readPayload);
    curl_easy_setopt(curl.get(), CURLOPT_READDATA, &upload);
    curl_easy_setopt(curl.get(), CURLOPT_INFILESIZE_LARGE,
                     static_cast<curl_off_t>(upload.payload.size()));
    curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_ERRORBUFFER, errorBuffer.data());
    curl_easy_setopt(curl.get(), CURLOPT_VERBOSE, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_DEBUGFUNCTION, &debugCallback);
    curl_easy_setopt(curl.get(), CURLOPT_DEBUGDATA, &trace);

    const CURLcode result = curl_easy_perform(curl.get());
    if (result != CURLE_OK) {
        const char *detail = errorBuffer.front() != '\0'
                                 ? errorBuffer.data()
                                 : curl_easy_strerror(result);
        std::cerr << "\nFAILED: " << detail << '\n';
        if (!trace.lastErrorResponse.empty()) {
            std::cerr << "Last SMTP error: " << trace.lastErrorResponse << '\n';
        }
        std::cerr << "Connected: " << (trace.connected ? "yes" : "no") << '\n'
                  << "Authenticated: " << (trace.authenticated ? "yes" : "no") << '\n'
                  << "Server accepted DATA: " << (trace.dataAccepted ? "yes" : "no")
                  << '\n';
        recipients.reset();
        curl.reset();
        curl_global_cleanup();
        return 1;
    }

    std::cout << "\nSUCCESS: the SMTP server accepted the email.\n"
              << "Connected: " << (trace.connected ? "yes" : "no") << '\n'
              << "Authenticated: " << (trace.authenticated ? "yes" : "no") << '\n'
              << "Server accepted DATA: " << (trace.dataAccepted ? "yes" : "no")
              << '\n';
    recipients.reset();
    curl.reset();
    curl_global_cleanup();
    return 0;
}
