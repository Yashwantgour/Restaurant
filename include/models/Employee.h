#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace restaurant::models {

struct EmployeeRecord {
    std::uint64_t memberId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t userId{0};
    std::string name;
    std::string email;
    std::optional<std::string> phone;
    std::string role;
    std::string membershipStatus;
    std::string userStatus;
    std::string createdAt;
    std::string updatedAt;
};

struct InviteEmployeeInput {
    std::string name;
    std::string normalizedEmail;
    std::optional<std::string> phone;
    std::string role;
    std::string passwordHash;
    bool hasInitialPassword{false};
    std::optional<std::string> inviteTokenHash;
    std::uint32_t inviteTtlMinutes{72 * 60};
};

}  // namespace restaurant::models
