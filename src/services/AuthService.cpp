#include "services/AuthService.h"

#include "utils/Crypto.h"
#include "utils/Logger.h"
#include "validators/AuthValidator.h"

#include <stdexcept>
#include <utility>

namespace restaurant::services {

namespace {
constexpr std::uint32_t kVerificationTtlMinutes = 24 * 60;
constexpr std::uint32_t kPasswordResetTtlMinutes = 60;
}  // namespace

AuthService::AuthService(std::shared_ptr<repositories::IAuthRepository> repo,
                         std::shared_ptr<utils::IPasswordHasher> hasher,
                         std::shared_ptr<utils::JwtService> jwtService,
                         std::shared_ptr<IEmailSender> emailSender,
                         std::string frontendBaseUrl,
                         std::uint32_t refreshTokenTtlDays)
    : repo_(std::move(repo)),
      hasher_(std::move(hasher)),
      jwtService_(std::move(jwtService)),
      emailSender_(std::move(emailSender)),
      frontendBaseUrl_(std::move(frontendBaseUrl)),
      refreshTokenTtlDays_(refreshTokenTtlDays) {
    if (!repo_ || !hasher_ || !jwtService_ || !emailSender_) {
        throw std::invalid_argument("AuthService dependencies must not be null");
    }
    dummyPasswordHash_ = hasher_->hash("DummyPassword#12345");
}

AuthResult AuthService::registerUser(const std::string& name,
                                     const std::string& email,
                                     const std::string& password,
                                     const std::optional<std::string>& phone) {
    using validators::AuthValidator;

    std::string err;
    const std::string cleanedName = AuthValidator::trim(name);
    if (!AuthValidator::isValidName(cleanedName, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }

    const std::string normalizedEmail = AuthValidator::normalizeEmail(email);
    if (!AuthValidator::isValidEmail(normalizedEmail, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }

    if (!AuthValidator::isValidPassword(password, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }

    std::optional<std::string> cleanedPhone;
    if (phone.has_value() && !AuthValidator::trim(*phone).empty()) {
        cleanedPhone = AuthValidator::trim(*phone);
        if (!AuthValidator::isValidPhone(cleanedPhone, err)) {
            return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
        }
    }

    const std::string passwordHash = hasher_->hash(password);
    const std::string rawToken = utils::Crypto::generateRandomTokenHex(32);
    const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);

    const auto createRes = repo_->createUserWithVerificationToken(
        cleanedName, normalizedEmail, cleanedPhone, passwordHash, tokenHash,
        kVerificationTtlMinutes);

    if (createRes.status == repositories::CreateUserResultStatus::DuplicateEmail) {
        return {false, AuthErrorCode::DuplicateEmail, "An account with this email already exists",
                std::nullopt, {}, "", "", 0};
    }

    const std::string verifyUrl = frontendBaseUrl_ + "/verify-email?token=" + rawToken;
    emailSender_->sendVerificationEmail(normalizedEmail, cleanedName, verifyUrl, rawToken);

    models::User createdUser;
    createdUser.userId = createRes.userId;
    createdUser.name = cleanedName;
    createdUser.email = normalizedEmail;
    createdUser.phone = cleanedPhone;
    createdUser.status = models::UserStatus::PendingVerification;

    AuthResult result;
    result.ok = true;
    result.message = "Registration successful. Please verify your email.";
    result.user = std::move(createdUser);
    return result;
}

AuthResult AuthService::verifyEmail(const std::string& rawToken) {
    std::string err;
    if (!validators::AuthValidator::isValidToken(rawToken, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }

    const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);
    const auto status = repo_->verifyEmailWithToken(tokenHash);
    switch (status) {
        case repositories::VerifyEmailStatus::Verified: {
            AuthResult res;
            res.ok = true;
            res.message = "Email verified successfully";
            return res;
        }
        case repositories::VerifyEmailStatus::Expired:
            return {false, AuthErrorCode::InvalidOrExpiredToken,
                    "Verification token has expired", std::nullopt, {}, "", "", 0};
        case repositories::VerifyEmailStatus::InvalidOrUsed:
            return {false, AuthErrorCode::InvalidOrExpiredToken,
                    "Verification token is invalid or has already been used",
                    std::nullopt, {}, "", "", 0};
    }
    return {false, AuthErrorCode::InternalError, "Verification failed",
            std::nullopt, {}, "", "", 0};
}

AuthResult AuthService::login(const std::string& email, const std::string& password) {
    std::string err;
    const std::string normalizedEmail = validators::AuthValidator::normalizeEmail(email);
    if (!validators::AuthValidator::isValidEmail(normalizedEmail, err) || password.empty()) {
        return {false, AuthErrorCode::InvalidCredentials, "Invalid email or password",
                std::nullopt, {}, "", "", 0};
    }

    const auto userOpt = repo_->findUserByEmail(normalizedEmail);
    if (!userOpt.has_value()) {
        (void)hasher_->verify(password, dummyPasswordHash_);
        return {false, AuthErrorCode::InvalidCredentials, "Invalid email or password",
                std::nullopt, {}, "", "", 0};
    }

    const auto& user = *userOpt;
    if (!hasher_->verify(password, user.passwordHash)) {
        return {false, AuthErrorCode::InvalidCredentials, "Invalid email or password",
                std::nullopt, {}, "", "", 0};
    }

    if (user.status == models::UserStatus::PendingVerification) {
        return {false, AuthErrorCode::EmailNotVerified,
                "Please verify your email address before logging in",
                std::nullopt, {}, "", "", 0};
    }
    if (user.status == models::UserStatus::Suspended) {
        return {false, AuthErrorCode::AccountSuspended,
                "This account has been suspended", std::nullopt, {}, "", "", 0};
    }

    const std::string accessToken = jwtService_->generateAccessToken(user.userId, user.email);
    const std::string rawRefreshToken = utils::Crypto::generateRandomTokenHex(32);
    const std::string refreshTokenHash = utils::Crypto::sha256Hex(rawRefreshToken);
    repo_->storeRefreshToken(user.userId, refreshTokenHash, refreshTokenTtlDays_);

    AuthResult result;
    result.ok = true;
    result.message = "Login successful";
    result.user = user;
    result.memberships = repo_->listUserMemberships(user.userId);
    result.accessToken = accessToken;
    result.refreshToken = rawRefreshToken;
    result.expiresInSeconds = jwtService_->accessTtlSeconds();
    return result;
}

AuthResult AuthService::refreshSession(const std::string& rawRefreshToken) {
    std::string err;
    if (!validators::AuthValidator::isValidToken(rawRefreshToken, err)) {
        return {false, AuthErrorCode::Unauthorized, "Invalid refresh token",
                std::nullopt, {}, "", "", 0};
    }

    const std::string oldHash = utils::Crypto::sha256Hex(rawRefreshToken);
    const std::string newRawRefresh = utils::Crypto::generateRandomTokenHex(32);
    const std::string newHash = utils::Crypto::sha256Hex(newRawRefresh);

    const auto rotation =
        repo_->rotateRefreshToken(oldHash, newHash, refreshTokenTtlDays_);

    switch (rotation.status) {
        case repositories::RefreshRotationStatus::Rotated: {
            const auto& user = *rotation.user;
            AuthResult result;
            result.ok = true;
            result.message = "Session refreshed";
            result.user = user;
            result.accessToken = jwtService_->generateAccessToken(user.userId, user.email);
            result.refreshToken = newRawRefresh;
            result.expiresInSeconds = jwtService_->accessTtlSeconds();
            return result;
        }
        case repositories::RefreshRotationStatus::Reused:
            utils::Logger::instance().warn(
                "AuthService", "Refresh token reuse detected; active sessions revoked");
            return {false, AuthErrorCode::TokenReused,
                    "Refresh token has already been used; please log in again",
                    std::nullopt, {}, "", "", 0};
        case repositories::RefreshRotationStatus::Expired:
            return {false, AuthErrorCode::Unauthorized, "Refresh token has expired",
                    std::nullopt, {}, "", "", 0};
        case repositories::RefreshRotationStatus::UserInactive:
            return {false, AuthErrorCode::AccountSuspended, "Account is not active",
                    std::nullopt, {}, "", "", 0};
        case repositories::RefreshRotationStatus::Invalid:
            return {false, AuthErrorCode::Unauthorized, "Invalid refresh token",
                    std::nullopt, {}, "", "", 0};
    }

    return {false, AuthErrorCode::InternalError, "Unable to refresh session",
            std::nullopt, {}, "", "", 0};
}

AuthResult AuthService::logout(const std::string& rawRefreshToken) {
    std::string err;
    if (!validators::AuthValidator::isValidToken(rawRefreshToken, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }

    const std::string tokenHash = utils::Crypto::sha256Hex(rawRefreshToken);
    (void)repo_->revokeRefreshToken(tokenHash);

    AuthResult result;
    result.ok = true;
    result.message = "Logged out successfully";
    return result;
}

AuthResult AuthService::forgotPassword(const std::string& email) {
    std::string err;
    const std::string normalizedEmail = validators::AuthValidator::normalizeEmail(email);
    if (!validators::AuthValidator::isValidEmail(normalizedEmail, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }

    const auto userOpt = repo_->findUserByEmail(normalizedEmail);
    if (userOpt.has_value() && userOpt->status != models::UserStatus::Suspended) {
        const std::string rawToken = utils::Crypto::generateRandomTokenHex(32);
        const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);
        repo_->createPasswordResetToken(userOpt->userId, tokenHash, kPasswordResetTtlMinutes);

        const std::string resetUrl = frontendBaseUrl_ + "/reset-password?token=" + rawToken;
        emailSender_->sendPasswordResetEmail(userOpt->email, userOpt->name, resetUrl, rawToken);
    }

    AuthResult result;
    result.ok = true;
    result.message = "If an account with that email exists, password reset instructions have been sent";
    return result;
}

AuthResult AuthService::resetPassword(const std::string& rawToken,
                                      const std::string& newPassword) {
    std::string err;
    if (!validators::AuthValidator::isValidToken(rawToken, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }
    if (!validators::AuthValidator::isValidPassword(newPassword, err)) {
        return {false, AuthErrorCode::ValidationError, err, std::nullopt, {}, "", "", 0};
    }

    const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);
    const std::string newHash = hasher_->hash(newPassword);
    const auto status = repo_->resetPasswordWithToken(tokenHash, newHash);

    switch (status) {
        case repositories::PasswordResetStatus::Reset: {
            AuthResult res;
            res.ok = true;
            res.message = "Password has been reset successfully";
            return res;
        }
        case repositories::PasswordResetStatus::Expired:
            return {false, AuthErrorCode::InvalidOrExpiredToken,
                    "Password reset token has expired", std::nullopt, {}, "", "", 0};
        case repositories::PasswordResetStatus::InvalidOrUsed:
            return {false, AuthErrorCode::InvalidOrExpiredToken,
                    "Password reset token is invalid or has already been used",
                    std::nullopt, {}, "", "", 0};
    }
    return {false, AuthErrorCode::InternalError, "Password reset failed",
            std::nullopt, {}, "", "", 0};
}

AuthResult AuthService::getCurrentUser(std::uint64_t userId) {
    const auto userOpt = repo_->findUserById(userId);
    if (!userOpt.has_value()) {
        return {false, AuthErrorCode::Unauthorized, "User not found",
                std::nullopt, {}, "", "", 0};
    }
    if (userOpt->status == models::UserStatus::Suspended) {
        return {false, AuthErrorCode::AccountSuspended, "This account has been suspended",
                std::nullopt, {}, "", "", 0};
    }

    AuthResult result;
    result.ok = true;
    result.user = *userOpt;
    result.memberships = repo_->listUserMemberships(userId);
    return result;
}

}  // namespace restaurant::services
