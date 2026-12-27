#pragma once

#include "models/Restaurant.h"
#include "models/User.h"
#include "repositories/Database.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class CreateUserResultStatus {
    Created,
    DuplicateEmail
};

struct CreateUserResult {
    CreateUserResultStatus status{CreateUserResultStatus::Created};
    std::uint64_t userId{0};
};

enum class ProvisionOwnerStatus {
    Provisioned,
    DuplicateEmail,
    DuplicateSlug,
    PlanUnavailable
};

struct ProvisionOwnerInput {
    std::string ownerName;
    std::string normalizedEmail;
    std::optional<std::string> phone;
    std::string passwordHash;
    std::string verificationTokenHash;
    std::uint32_t verificationTtlMinutes{24 * 60};
    std::string restaurantName;
    std::string restaurantSlug;
    bool explicitSlug{false};
    std::string restaurantType{"GENERAL"};
    std::string timezone{"UTC"};
    std::string currency{"INR"};
};

struct ProvisionOwnerResult {
    ProvisionOwnerStatus status{ProvisionOwnerStatus::Provisioned};
    std::uint64_t userId{0};
    models::RestaurantSummary restaurant;
    models::ProvisionedMembership membership;
};

enum class VerifyEmailStatus {
    Verified,
    InvalidOrUsed,
    Expired
};

enum class RefreshRotationStatus {
    Rotated,
    Invalid,
    Reused,
    Expired,
    UserInactive
};

struct RefreshRotationResult {
    RefreshRotationStatus status{RefreshRotationStatus::Invalid};
    std::optional<models::User> user;
};

enum class PasswordResetStatus {
    Reset,
    InvalidOrUsed,
    Expired
};

/**
 * Repository interface for user authentication, token lifecycle, and memberships.
 */
class IAuthRepository {
public:
    virtual ~IAuthRepository() = default;

    virtual CreateUserResult createUserWithVerificationToken(
        const std::string& name,
        const std::string& normalizedEmail,
        const std::optional<std::string>& phone,
        const std::string& passwordHash,
        const std::string& verificationTokenHash,
        std::uint32_t verificationTtlMinutes) = 0;

    virtual ProvisionOwnerResult provisionOwnerTenant(const ProvisionOwnerInput& input) = 0;

    virtual VerifyEmailStatus verifyEmailWithToken(const std::string& tokenHash) = 0;
    virtual std::optional<std::string> issueOwnerVerificationToken(
        const std::string& normalizedEmail, const std::string& tokenHash,
        std::uint32_t ttlMinutes) = 0;

    virtual std::optional<models::User> findUserByEmail(const std::string& normalizedEmail) = 0;
    virtual std::optional<models::User> findUserById(std::uint64_t userId) = 0;
    virtual std::vector<models::UserMembershipSummary> listUserMemberships(std::uint64_t userId) = 0;
    virtual std::vector<models::RestaurantSummary> listUserRestaurants(std::uint64_t userId) = 0;

    virtual void storeRefreshToken(std::uint64_t userId,
                                   const std::string& tokenHash,
                                   std::uint32_t ttlDays) = 0;

    virtual RefreshRotationResult rotateRefreshToken(const std::string& oldTokenHash,
                                                     const std::string& newTokenHash,
                                                     std::uint32_t ttlDays) = 0;

    virtual bool revokeRefreshToken(const std::string& tokenHash) = 0;

    virtual bool issuePasswordResetOtp(std::uint64_t userId,
                                          const std::string& tokenHash,
                                          std::uint32_t ttlMinutes) = 0;

    virtual PasswordResetStatus resetPasswordWithOtp(std::uint64_t userId, const std::string& tokenHash,
                                                       const std::function<std::string()>& hashNewPassword) = 0;
};

/**
 * MySQL 8 implementation of IAuthRepository using parameterized SQL and ACID transactions.
 */
class MySqlAuthRepository final : public IAuthRepository {
public:
    explicit MySqlAuthRepository(std::shared_ptr<DrogonDatabase> database);

    CreateUserResult createUserWithVerificationToken(
        const std::string& name,
        const std::string& normalizedEmail,
        const std::optional<std::string>& phone,
        const std::string& passwordHash,
        const std::string& verificationTokenHash,
        std::uint32_t verificationTtlMinutes) override;

    ProvisionOwnerResult provisionOwnerTenant(const ProvisionOwnerInput& input) override;

    VerifyEmailStatus verifyEmailWithToken(const std::string& tokenHash) override;
    std::optional<std::string> issueOwnerVerificationToken(
        const std::string& normalizedEmail, const std::string& tokenHash,
        std::uint32_t ttlMinutes) override;

    std::optional<models::User> findUserByEmail(const std::string& normalizedEmail) override;
    std::optional<models::User> findUserById(std::uint64_t userId) override;
    std::vector<models::UserMembershipSummary> listUserMemberships(std::uint64_t userId) override;
    std::vector<models::RestaurantSummary> listUserRestaurants(std::uint64_t userId) override;

    void storeRefreshToken(std::uint64_t userId,
                           const std::string& tokenHash,
                           std::uint32_t ttlDays) override;

    RefreshRotationResult rotateRefreshToken(const std::string& oldTokenHash,
                                             const std::string& newTokenHash,
                                             std::uint32_t ttlDays) override;

    bool revokeRefreshToken(const std::string& tokenHash) override;

    bool issuePasswordResetOtp(std::uint64_t userId,
                                  const std::string& tokenHash,
                                  std::uint32_t ttlMinutes) override;

    PasswordResetStatus resetPasswordWithOtp(std::uint64_t userId, const std::string& tokenHash,
                                               const std::function<std::string()>& hashNewPassword) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
