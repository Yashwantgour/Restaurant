#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>

namespace restaurant::middleware {

/**
 * Trusted server-resolved tenant context.
 * Constructed strictly from validated JWT + active DB membership + active restaurant.
 * Tenant-scoped repositories require a const TenantContext& so no query can bypass tenant scope.
 */
struct TenantContext {
    std::uint64_t userId{0};
    std::string email;
    std::uint64_t restaurantId{0};
    std::uint64_t memberId{0};
    std::string role;
    std::string restaurantStatus;
    std::string membershipStatus;
    std::unordered_set<std::string> permissions;

    bool hasPermission(const std::string& permissionCode) const {
        return permissions.find(permissionCode) != permissions.end();
    }
};

}  // namespace restaurant::middleware
