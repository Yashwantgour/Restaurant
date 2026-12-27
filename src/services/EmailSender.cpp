#include "services/EmailSender.h"

#include "utils/Logger.h"
#include "validators/AuthValidator.h"

#include <curl/curl.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace restaurant::services {

namespace {

struct CurlRuntime {
    CurlRuntime() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw std::runtime_error("SMTP transport initialization failed");
        }
    }

    ~CurlRuntime() { curl_global_cleanup(); }
};

std::size_t readMessage(char* buffer, std::size_t size, std::size_t count, void* data) {
    auto& remaining = *static_cast<std::string_view*>(data);
    const auto bytes = std::min(remaining.size(), size * count);
    std::memcpy(buffer, remaining.data(), bytes);
    remaining.remove_prefix(bytes);
    return bytes;
}

bool isMailbox(const std::string& address) {
    std::string error;
    return validators::AuthValidator::isValidEmail(address, error);
}

}  // namespace

void LoggingEmailSender::sendVerificationEmail(const std::string& /*recipientEmail*/,
                                                 const std::string& /*recipientName*/,
                                                 const std::string& /*verificationUrl*/,
                                                 const std::string& /*rawToken*/) {
    throw std::runtime_error("SMTP transport is not configured");
}

void LoggingEmailSender::sendPasswordResetEmail(const std::string& /*recipientEmail*/,
                                                  const std::string& /*recipientName*/,
                                                  const std::string& /*resetUrl*/,
                                                  const std::string& /*rawToken*/) {
    throw std::runtime_error("SMTP transport is not configured");
}

void LoggingEmailSender::sendEmployeeInviteEmail(const std::string& recipientEmail,
                                                   const std::string& /*recipientName*/,
                                                   const std::string& role,
                                                   const std::string& /*inviteUrl*/,
                                                   const std::string& /*rawToken*/) {
    utils::Logger::instance().info(
        "EmailSender",
        "Queued employee invitation (" + role + ") for recipient: " + recipientEmail);
}

SmtpEmailSender::SmtpEmailSender(config::SmtpConfig config) : config_(std::move(config)) {
    if (!isMailbox(config_.fromAddress)) {
        throw std::invalid_argument("SMTP_FROM_ADDRESS must be a valid mailbox");
    }
    static const CurlRuntime curlRuntime;
}

void SmtpEmailSender::sendVerificationEmail(const std::string& recipientEmail,
                                            const std::string& /*recipientName*/,
                                            const std::string& verificationUrl,
                                            const std::string& /*rawToken*/) {
    send(recipientEmail, "Verify your Restaurant SaaS email",
         "Open this link and select Verify email to activate your owner account.\r\n\r\n" +
             verificationUrl + "\r\n\r\nThis link expires in 24 hours.\r\n");
}

void SmtpEmailSender::sendPasswordResetEmail(const std::string& recipientEmail,
                                             const std::string& /*recipientName*/,
                                             const std::string& resetUrl,
                                             const std::string& rawToken) {
    send(recipientEmail, "Restaurant SaaS password reset OTP",
         "Your password reset code is: " + rawToken +
         "\r\n\r\nIt expires in 10 minutes and can only be used once. Do not share this code.\r\n"
         "Open the password reset form: " + resetUrl +
         "\r\nIf you did not request this code, ignore this email.\r\n");
}

void SmtpEmailSender::sendEmployeeInviteEmail(const std::string& recipientEmail,
                                              const std::string& /*recipientName*/,
                                              const std::string& /*role*/,
                                              const std::string& inviteUrl,
                                              const std::string& /*rawToken*/) {
    send(recipientEmail, "Your Restaurant SaaS invitation",
         "Open this link to accept your invitation.\r\n\r\n" + inviteUrl + "\r\n");
}

void SmtpEmailSender::send(const std::string& recipient, const std::string& subject,
                          const std::string& body) const {
    if (!isMailbox(recipient)) {
        throw std::invalid_argument("SMTP recipient is invalid");
    }
    const std::string envelopeFrom = "<" + config_.fromAddress + ">";
    const std::string envelopeTo = "<" + recipient + ">";
    const std::string message = "From: " + envelopeFrom + "\r\nTo: " + envelopeTo +
        "\r\nSubject: " + subject +
        "\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=UTF-8\r\n"
        "Content-Transfer-Encoding: 8bit\r\n\r\n" + body;
    std::string_view remaining{message};
    const std::string url = (config_.tlsMode == "implicit" ? "smtps://" : "smtp://") +
        config_.host + ":" + std::to_string(config_.port);
    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> recipients(
        curl_slist_append(nullptr, envelopeTo.c_str()), curl_slist_free_all);
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> connection(curl_easy_init(), curl_easy_cleanup);
    if (!connection || !recipients) {
        throw std::runtime_error("SMTP transport could not create a session");
    }
    auto set = [&connection](CURLoption option, auto value) {
        if (curl_easy_setopt(connection.get(), option, value) != CURLE_OK) {
            throw std::runtime_error("SMTP transport configuration failed");
        }
    };
    set(CURLOPT_URL, url.c_str());
    set(CURLOPT_NOPROXY, "*");
    set(CURLOPT_USE_SSL, config_.tlsMode == "none" ? static_cast<long>(CURLUSESSL_NONE)
                                                  : static_cast<long>(CURLUSESSL_ALL));
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_CONNECTTIMEOUT, 3L);
    set(CURLOPT_TIMEOUT, 5L);
    if (!config_.username.empty()) {
        set(CURLOPT_USERNAME, config_.username.c_str());
        set(CURLOPT_PASSWORD, config_.password.c_str());
    }
    set(CURLOPT_MAIL_FROM, envelopeFrom.c_str());
    set(CURLOPT_MAIL_RCPT, recipients.get());
    set(CURLOPT_READFUNCTION, &readMessage);
    set(CURLOPT_READDATA, &remaining);
    set(CURLOPT_UPLOAD, 1L);
    if (curl_easy_perform(connection.get()) != CURLE_OK) {
        throw std::runtime_error("SMTP delivery failed");
    }
}

}  // namespace restaurant::services
