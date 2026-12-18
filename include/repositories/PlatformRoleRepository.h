#pragma once

#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace restaurant::repositories {

struct PlatformAdminContext {
    std::uint64_t userId{0};
    std::string email;
    std::string role{"SUPER_ADMIN"};
    std::unordered_set<std::string> permissions;

    bool hasPermission(const std::string& perm) const {
        return permissions.find(perm) != permissions.end();
    }
};

struct RolePermissionSummary {
    std::string roleCode;
    std::string description;
    std::vector<std::string> permissions;
};

struct PlatformMetricsSnapshot {
    std::uint64_t totalRestaurants{0};
    std::uint64_t activeRestaurants{0};
    std::uint64_t suspendedRestaurants{0};
    std::uint64_t totalUsers{0};
};

/**
 * Repository interface for platform-level Super Admin authorization and RBAC catalog lookup.
 * Strictly separated from tenant restaurant_members roles.
 */
class IPlatformRoleRepository {
public:
    virtual ~IPlatformRoleRepository() = default;

    virtual std::optional<PlatformAdminContext> findActivePlatformAdmin(std::uint64_t userId) = 0;
    virtual std::vector<RolePermissionSummary> listRoleCatalog() = 0;
    virtual PlatformMetricsSnapshot getPlatformMetrics() = 0;
};

class MySqlPlatformRoleRepository final : public IPlatformRoleRepository {
public:
    explicit MySqlPlatformRoleRepository(std::shared_ptr<DrogonDatabase> database);

    std::optional<PlatformAdminContext> findActivePlatformAdmin(std::uint64_t userId) override;
    std::vector<RolePermissionSummary> listRoleCatalog() override;
    PlatformMetricsSnapshot getPlatformMetrics() override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
