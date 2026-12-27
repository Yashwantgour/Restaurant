#pragma once

#include "models/Restaurant.h"
#include "models/User.h"
#include "repositories/AuthRepository.h"
#include "services/EmailSender.h"
#include "utils/JwtService.h"
#include "utils/PasswordHasher.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class AuthErrorCode {
    None,
    ValidationError,
    DuplicateEmail,
    DuplicateSlug,
    InvalidCredentials,
    EmailNotVerified,
    AccountSuspended,
    InvalidOrExpiredToken,
    TokenReused,
    Unauthorized,
    InternalError
};

struct RegisterOwnerRequest {
    std::string name;
    std::string email;
    std::string password;
    std::optional<std::string> phone;
    std::optional<std::string> restaurantName;
    std::optional<std::string> restaurantSlug;
    std::string restaurantType{"GENERAL"};
    std::string timezone{"UTC"};
    std::string currency{"INR"};
};

struct AuthResult {
    bool ok{false};
    AuthErrorCode errorCode{AuthErrorCode::None};
    std::string message;

    std::optional<models::User> user;
    std::optional<models::RestaurantSummary> restaurant;
    std::optional<models::ProvisionedMembership> membership;
    std::vector<models::UserMembershipSummary> memberships;
    std::vector<models::RestaurantSummary> restaurants;
    std::string accessToken;
    std::string refreshToken;
    std::uint32_t expiresInSeconds{0};
};

/**
 * Application service encapsulating registration, verification, login, refresh rotation,
 * logout, password reset, and current-user lookup.
 */
class AuthService {
public:
    AuthService(std::shared_ptr<repositories::IAuthRepository> repo,
                std::shared_ptr<utils::IPasswordHasher> hasher,
                std::shared_ptr<utils::JwtService> jwtService,
                std::shared_ptr<IEmailSender> emailSender,
                std::string frontendBaseUrl,
                std::string otpKeyMaterial,
                std::uint32_t refreshTokenTtlDays = 30);

    AuthResult registerOwner(const RegisterOwnerRequest& request);

    AuthResult registerUser(const std::string& name,
                            const std::string& email,
                            const std::string& password,
                            const std::optional<std::string>& phone = std::nullopt);

    AuthResult verifyEmail(const std::string& rawToken);
    AuthResult resendVerificationEmail(const std::string& email);

    AuthResult login(const std::string& email, const std::string& password);

    AuthResult refreshSession(const std::string& rawRefreshToken);

    AuthResult logout(const std::string& rawRefreshToken);

    AuthResult forgotPassword(const std::string& email);

    AuthResult resetPassword(const std::string& email, const std::string& otp, const std::string& newPassword);

    AuthResult getCurrentUser(std::uint64_t userId);

    AuthResult listMyRestaurants(std::uint64_t userId);

private:
    bool sendOwnerVerification(const std::string& email, const std::string& name, const std::string& token);

    std::shared_ptr<repositories::IAuthRepository> repo_;
    std::shared_ptr<utils::IPasswordHasher> hasher_;
    std::shared_ptr<utils::JwtService> jwtService_;
    std::shared_ptr<IEmailSender> emailSender_;
    std::string frontendBaseUrl_;
    std::uint32_t refreshTokenTtlDays_;
    std::string dummyPasswordHash_;
    std::string otpKey_;
};

}  // namespace restaurant::services
