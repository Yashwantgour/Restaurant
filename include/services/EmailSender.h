#pragma once

#include "config/AppConfig.h"

#include <string>

namespace restaurant::services {

/**
 * Abstraction for transactional onboarding/auth email delivery.
 * Implementations must never expose secret tokens in logs or API responses.
 */
class IEmailSender {
public:
    virtual ~IEmailSender() = default;

    virtual void sendVerificationEmail(const std::string& recipientEmail,
                                       const std::string& recipientName,
                                       const std::string& verificationUrl,
                                       const std::string& rawToken) = 0;

    virtual void sendPasswordResetEmail(const std::string& recipientEmail,
                                        const std::string& recipientName,
                                        const std::string& resetUrl,
                                        const std::string& rawToken) = 0;

    virtual void sendEmployeeInviteEmail(const std::string& recipientEmail,
                                         const std::string& recipientName,
                                         const std::string& role,
                                         const std::string& inviteUrl,
                                         const std::string& rawToken) = 0;
};

/**
 * Default email dispatcher that records dispatch events without logging secret tokens.
 */
class LoggingEmailSender final : public IEmailSender {
public:
    void sendVerificationEmail(const std::string& recipientEmail,
                               const std::string& recipientName,
                               const std::string& verificationUrl,
                               const std::string& rawToken) override;

    void sendPasswordResetEmail(const std::string& recipientEmail,
                                const std::string& recipientName,
                                const std::string& resetUrl,
                                const std::string& rawToken) override;

    void sendEmployeeInviteEmail(const std::string& recipientEmail,
                                 const std::string& recipientName,
                                 const std::string& role,
                                 const std::string& inviteUrl,
                                 const std::string& rawToken) override;
};

class SmtpEmailSender final : public IEmailSender {
public:
    explicit SmtpEmailSender(config::SmtpConfig config);

    void sendVerificationEmail(const std::string&, const std::string&,
                               const std::string&, const std::string&) override;
    void sendPasswordResetEmail(const std::string&, const std::string&,
                                const std::string&, const std::string&) override;
    void sendEmployeeInviteEmail(const std::string&, const std::string&, const std::string&,
                                 const std::string&, const std::string&) override;

private:
    void send(const std::string& recipient, const std::string& subject, const std::string& body) const;

    config::SmtpConfig config_;
};

}  // namespace restaurant::services
