#include "services/EmailSender.h"

#include "utils/Logger.h"

namespace restaurant::services {

void LoggingEmailSender::sendVerificationEmail(const std::string& recipientEmail,
                                                 const std::string& /*recipientName*/,
                                                 const std::string& /*verificationUrl*/,
                                                 const std::string& /*rawToken*/) {
    utils::Logger::instance().info(
        "EmailSender",
        "Queued email verification message for recipient: " + recipientEmail);
}

void LoggingEmailSender::sendPasswordResetEmail(const std::string& recipientEmail,
                                                  const std::string& /*recipientName*/,
                                                  const std::string& /*resetUrl*/,
                                                  const std::string& /*rawToken*/) {
    utils::Logger::instance().info(
        "EmailSender",
        "Queued password reset message for recipient: " + recipientEmail);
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

}  // namespace restaurant::services
