#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace restaurant::models {

enum class UserStatus {
    PendingVerification,
    Active,
    Suspended
};

inline std::string toString(UserStatus status) {
    switch (status) {
        case UserStatus::PendingVerification:
            return "PENDING_VERIFICATION";
        case UserStatus::Active:
            return "ACTIVE";
        case UserStatus::Suspended:
            return "SUSPENDED";
    }
    return "PENDING_VERIFICATION";
}

inline UserStatus parseUserStatus(const std::string& raw) {
    if (raw == "ACTIVE") {
        return UserStatus::Active;
    }
    if (raw == "SUSPENDED") {
        return UserStatus::Suspended;
    }
    return UserStatus::PendingVerification;
}

struct User {
    std::uint64_t userId{0};
    std::string name;
    std::string email;
    std::optional<std::string> phone;
    std::string passwordHash;
    std::optional<std::string> emailVerifiedAt;
    UserStatus status{UserStatus::PendingVerification};
    std::string createdAt;
    std::string updatedAt;
};

struct UserMembershipSummary {
    std::uint64_t memberId{0};
    std::uint64_t restaurantId{0};
    std::string restaurantName;
    std::string restaurantSlug;
    std::string role;
    std::string status;
};

}  // namespace restaurant::models
