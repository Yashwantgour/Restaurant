#pragma once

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

}  // namespace restaurant::services
