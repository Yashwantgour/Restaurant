#include "services/AuthService.h"

#include "utils/Crypto.h"
#include "utils/Logger.h"
#include "validators/AuthValidator.h"

#include <stdexcept>
#include <utility>

namespace restaurant::services {

namespace {
constexpr std::uint32_t kVerificationTtlMinutes = 24 * 60;
constexpr std::uint32_t kPasswordResetTtlMinutes = 10;

std::string generateResetOtp() {
    // Rejection sampling eliminates modulo bias for all six-digit codes, including leading zeroes.
    std::uint64_t value;
    do {
        value = std::stoull(utils::Crypto::generateRandomTokenHex(4), nullptr, 16);
    } while (value >= 4294000000ULL);
    auto digits = std::to_string(value % 1000000);
    return std::string(6 - digits.size(), '0') + digits;
}

std::string resetOtpDigest(const std::string& key, std::uint64_t userId, const std::string& otp) {
    return utils::Crypto::hmacSha256Hex(key, std::to_string(userId) + ":" + otp);
}

bool isResetOtp(const std::string& value) {
    return value.size() == 6 && value.find_first_not_of("0123456789") == std::string::npos;
}

AuthResult makeError(AuthErrorCode code, std::string message) {
    AuthResult r;
    r.ok = false;
    r.errorCode = code;
    r.message = std::move(message);
    return r;
}
}  // namespace

AuthService::AuthService(std::shared_ptr<repositories::IAuthRepository> repo,
                         std::shared_ptr<utils::IPasswordHasher> hasher,
                         std::shared_ptr<utils::JwtService> jwtService,
                         std::shared_ptr<IEmailSender> emailSender,
                         std::string frontendBaseUrl,
                         std::string otpKeyMaterial,
                         std::uint32_t refreshTokenTtlDays)
    : repo_(std::move(repo)),
      hasher_(std::move(hasher)),
      jwtService_(std::move(jwtService)),
      emailSender_(std::move(emailSender)),
      frontendBaseUrl_(std::move(frontendBaseUrl)),
      refreshTokenTtlDays_(refreshTokenTtlDays),
      otpKey_(utils::Crypto::hmacSha256Hex(otpKeyMaterial, "restaurant-password-reset-otp-v1")) {
    if (otpKeyMaterial.size() < 32) {
        throw std::invalid_argument("Password reset key material must be at least 32 bytes");
    }
    if (!repo_ || !hasher_ || !jwtService_ || !emailSender_) {
        throw std::invalid_argument("AuthService dependencies must not be null");
    }
    while (frontendBaseUrl_.ends_with('/')) frontendBaseUrl_.pop_back();
    dummyPasswordHash_ = hasher_->hash("DummyPassword#12345");
}

bool AuthService::sendOwnerVerification(const std::string& email, const std::string& name,
                                        const std::string& token) {
    try {
        emailSender_->sendVerificationEmail(email, name, frontendBaseUrl_ + "/#verify-token=" + token, token);
        return true;
    } catch (const std::exception&) {
        utils::Logger::instance().warn("AuthService", "Owner verification email delivery failed");
        return false;
    }
}

AuthResult AuthService::registerOwner(const RegisterOwnerRequest& request) {
    using validators::AuthValidator;

    std::string err;
    const std::string cleanedName = AuthValidator::trim(request.name);
    if (!AuthValidator::isValidName(cleanedName, err)) {
        AuthResult r;
        r.errorCode = AuthErrorCode::ValidationError;
        r.message = err;
        return r;
    }

    const std::string normalizedEmail = AuthValidator::normalizeEmail(request.email);
    if (!AuthValidator::isValidEmail(normalizedEmail, err)) {
        AuthResult r;
        r.errorCode = AuthErrorCode::ValidationError;
        r.message = err;
        return r;
    }

    if (!AuthValidator::isValidPassword(request.password, err)) {
        AuthResult r;
        r.errorCode = AuthErrorCode::ValidationError;
        r.message = err;
        return r;
    }

    std::optional<std::string> cleanedPhone;
    if (request.phone.has_value() && !AuthValidator::trim(*request.phone).empty()) {
        cleanedPhone = AuthValidator::trim(*request.phone);
        if (!AuthValidator::isValidPhone(cleanedPhone, err)) {
            AuthResult r;
            r.errorCode = AuthErrorCode::ValidationError;
            r.message = err;
            return r;
        }
    }

    std::string restaurantName;
    if (request.restaurantName.has_value() &&
        !AuthValidator::trim(*request.restaurantName).empty()) {
        restaurantName = AuthValidator::trim(*request.restaurantName);
    } else {
        restaurantName = cleanedName + "'s Restaurant";
        if (restaurantName.size() > 180) {
            restaurantName.resize(180);
        }
    }
    if (!AuthValidator::isValidRestaurantName(restaurantName, err)) {
        AuthResult r;
        r.errorCode = AuthErrorCode::ValidationError;
        r.message = err;
        return r;
    }

    bool explicitSlug = false;
    std::string slug;
    if (request.restaurantSlug.has_value() &&
        !AuthValidator::trim(*request.restaurantSlug).empty()) {
        explicitSlug = true;
        slug = AuthValidator::trim(*request.restaurantSlug);
    } else {
        slug = AuthValidator::slugify(restaurantName);
        if (slug.size() < 2) {
            slug = "restaurant-" + utils::Crypto::generateRandomTokenHex(4);
        }
    }
    if (!AuthValidator::isValidSlug(slug, err)) {
        AuthResult r;
        r.errorCode = AuthErrorCode::ValidationError;
        r.message = err;
        return r;
    }

    const std::string currency =
        request.currency.empty() ? "INR" : AuthValidator::trim(request.currency);
    if (!AuthValidator::isValidCurrency(currency, err)) {
        AuthResult r;
        r.errorCode = AuthErrorCode::ValidationError;
        r.message = err;
        return r;
    }

    const std::string restaurantType = request.restaurantType.empty()
                                           ? "GENERAL"
                                           : AuthValidator::trim(request.restaurantType);
    const std::string timezone =
        request.timezone.empty() ? "UTC" : AuthValidator::trim(request.timezone);

    const std::string passwordHash = hasher_->hash(request.password);
    const std::string rawToken = utils::Crypto::generateRandomTokenHex(32);
    const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);

    repositories::ProvisionOwnerInput input;
    input.ownerName = cleanedName;
    input.normalizedEmail = normalizedEmail;
    input.phone = cleanedPhone;
    input.passwordHash = passwordHash;
    input.verificationTokenHash = tokenHash;
    input.verificationTtlMinutes = kVerificationTtlMinutes;
    input.restaurantName = restaurantName;
    input.restaurantSlug = slug;
    input.explicitSlug = explicitSlug;
    input.restaurantType = restaurantType;
    input.timezone = timezone;
    input.currency = currency;

    const auto prov = repo_->provisionOwnerTenant(input);
    if (prov.status == repositories::ProvisionOwnerStatus::DuplicateEmail) {
        AuthResult r;
        r.errorCode = AuthErrorCode::DuplicateEmail;
        r.message = "An account with this email already exists";
        return r;
    }
    if (prov.status == repositories::ProvisionOwnerStatus::DuplicateSlug) {
        AuthResult r;
        r.errorCode = AuthErrorCode::DuplicateSlug;
        r.message = "A restaurant with this slug already exists";
        return r;
    }
    if (prov.status == repositories::ProvisionOwnerStatus::PlanUnavailable) {
        AuthResult r;
        r.errorCode = AuthErrorCode::InternalError;
        r.message = "Default Free subscription plan is not configured";
        return r;
    }

    const bool emailSent = sendOwnerVerification(normalizedEmail, cleanedName, rawToken);

    models::User createdUser;
    createdUser.userId = prov.userId;
    createdUser.name = cleanedName;
    createdUser.email = normalizedEmail;
    createdUser.phone = cleanedPhone;
    createdUser.status = models::UserStatus::PendingVerification;

    AuthResult result;
    result.ok = true;
    result.message = emailSent
        ? "Workspace created. Check your inbox to verify your email before signing in."
        : "Workspace created. Email delivery failed. Request a new verification email in one minute.";
    result.user = std::move(createdUser);
    result.restaurant = prov.restaurant;
    result.membership = prov.membership;
    return result;
}

AuthResult AuthService::registerUser(const std::string& name,
                                     const std::string& email,
                                     const std::string& password,
                                     const std::optional<std::string>& phone) {
    RegisterOwnerRequest req;
    req.name = name;
    req.email = email;
    req.password = password;
    req.phone = phone;
    return registerOwner(req);
}

AuthResult AuthService::verifyEmail(const std::string& rawToken) {
    std::string err;
    if (!validators::AuthValidator::isValidToken(rawToken, err)) {
        return makeError(AuthErrorCode::ValidationError, err);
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
            return makeError(AuthErrorCode::InvalidOrExpiredToken,
                             "Verification token has expired");
        case repositories::VerifyEmailStatus::InvalidOrUsed:
            return makeError(AuthErrorCode::InvalidOrExpiredToken,
                             "Verification token is invalid or has already been used");
    }
    return makeError(AuthErrorCode::InternalError, "Verification failed");
}

AuthResult AuthService::resendVerificationEmail(const std::string& email) {
    std::string error;
    const auto normalizedEmail = validators::AuthValidator::normalizeEmail(email);
    if (!validators::AuthValidator::isValidEmail(normalizedEmail, error)) {
        return makeError(AuthErrorCode::ValidationError, error);
    }

    const auto rawToken = utils::Crypto::generateRandomTokenHex(32);
    const auto name = repo_->issueOwnerVerificationToken(
        normalizedEmail, utils::Crypto::sha256Hex(rawToken), kVerificationTtlMinutes);
    if (name) sendOwnerVerification(normalizedEmail, *name, rawToken);

    AuthResult result;
    result.ok = true;
    result.message = "If this address belongs to an unverified owner, check your inbox for a verification link. "
                     "Wait at least one minute between requests.";
    return result;
}

AuthResult AuthService::login(const std::string& email, const std::string& password) {
    std::string err;
    const std::string normalizedEmail = validators::AuthValidator::normalizeEmail(email);
    if (!validators::AuthValidator::isValidEmail(normalizedEmail, err) || password.empty()) {
        return makeError(AuthErrorCode::InvalidCredentials, "Invalid email or password");
    }

    const auto userOpt = repo_->findUserByEmail(normalizedEmail);
    if (!userOpt.has_value()) {
        (void)hasher_->verify(password, dummyPasswordHash_);
        return makeError(AuthErrorCode::InvalidCredentials, "Invalid email or password");
    }

    const auto& user = *userOpt;
    if (!hasher_->verify(password, user.passwordHash)) {
        return makeError(AuthErrorCode::InvalidCredentials, "Invalid email or password");
    }

    if (user.status == models::UserStatus::PendingVerification) {
        return makeError(AuthErrorCode::EmailNotVerified,
                         "Please verify your email address before logging in");
    }
    if (user.status == models::UserStatus::Suspended) {
        return makeError(AuthErrorCode::AccountSuspended, "This account has been suspended");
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
        return makeError(AuthErrorCode::Unauthorized, "Invalid refresh token");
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
            return makeError(AuthErrorCode::TokenReused,
                             "Refresh token has already been used; please log in again");
        case repositories::RefreshRotationStatus::Expired:
            return makeError(AuthErrorCode::Unauthorized, "Refresh token has expired");
        case repositories::RefreshRotationStatus::UserInactive:
            return makeError(AuthErrorCode::AccountSuspended, "Account is not active");
        case repositories::RefreshRotationStatus::Invalid:
            return makeError(AuthErrorCode::Unauthorized, "Invalid refresh token");
    }

    return makeError(AuthErrorCode::InternalError, "Unable to refresh session");
}

AuthResult AuthService::logout(const std::string& rawRefreshToken) {
    std::string err;
    if (!validators::AuthValidator::isValidToken(rawRefreshToken, err)) {
        return makeError(AuthErrorCode::ValidationError, err);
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
        return makeError(AuthErrorCode::ValidationError, err);
    }

    const auto userOpt = repo_->findUserByEmail(normalizedEmail);
    if (userOpt && userOpt->status == models::UserStatus::Active && userOpt->emailVerifiedAt) {
        const auto otp = generateResetOtp();
        if (repo_->issuePasswordResetOtp(userOpt->userId,
                resetOtpDigest(otpKey_, userOpt->userId, otp), kPasswordResetTtlMinutes)) {
            try {
                emailSender_->sendPasswordResetEmail(userOpt->email, userOpt->name,
                    frontendBaseUrl_ + "/#forgot-password", otp);
            } catch (const std::exception&) {
                utils::Logger::instance().warn("AuthService", "Password reset OTP email delivery failed");
            }
        }
    }

    AuthResult result;
    result.ok = true;
    result.message = "If your account is eligible and the resend limit permits, a reset code has been sent to your email. Check your inbox.";
    return result;
}

AuthResult AuthService::resetPassword(const std::string& email, const std::string& otp,
                                      const std::string& newPassword) {
    std::string err;
    const auto normalizedEmail = validators::AuthValidator::normalizeEmail(email);
    if (!validators::AuthValidator::isValidEmail(normalizedEmail, err)) {
        return makeError(AuthErrorCode::ValidationError, err);
    }
    if (!isResetOtp(otp)) {
        return makeError(AuthErrorCode::ValidationError, "Enter the six-digit email code");
    }
    if (!validators::AuthValidator::isValidPassword(newPassword, err)) {
        return makeError(AuthErrorCode::ValidationError, err);
    }

    const auto user = repo_->findUserByEmail(normalizedEmail);
    if (user && user->status == models::UserStatus::Active && user->emailVerifiedAt) {
        const auto status = repo_->resetPasswordWithOtp(user->userId,
            resetOtpDigest(otpKey_, user->userId, otp), [&] { return hasher_->hash(newPassword); });
        if (status == repositories::PasswordResetStatus::Reset) {
            AuthResult res;
            res.ok = true;
            res.message = "Password has been reset successfully. Sign in with your new password.";
            return res;
        }
    }
    return makeError(AuthErrorCode::InvalidOrExpiredToken,
        "Invalid, expired or exhausted reset code. Check the code or request a new one.");
}

AuthResult AuthService::getCurrentUser(std::uint64_t userId) {
    const auto userOpt = repo_->findUserById(userId);
    if (!userOpt.has_value()) {
        return makeError(AuthErrorCode::Unauthorized, "User not found");
    }
    if (userOpt->status == models::UserStatus::Suspended) {
        return makeError(AuthErrorCode::AccountSuspended, "This account has been suspended");
    }

    AuthResult result;
    result.ok = true;
    result.user = *userOpt;
    result.memberships = repo_->listUserMemberships(userId);
    return result;
}

AuthResult AuthService::listMyRestaurants(std::uint64_t userId) {
    const auto userOpt = repo_->findUserById(userId);
    if (!userOpt.has_value()) {
        AuthResult r;
        r.errorCode = AuthErrorCode::Unauthorized;
        r.message = "User not found";
        return r;
    }
    if (userOpt->status == models::UserStatus::Suspended) {
        AuthResult r;
        r.errorCode = AuthErrorCode::AccountSuspended;
        r.message = "This account has been suspended";
        return r;
    }

    AuthResult result;
    result.ok = true;
    result.restaurants = repo_->listUserRestaurants(userId);
    return result;
}

}  // namespace restaurant::services
