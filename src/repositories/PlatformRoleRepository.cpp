#include "repositories/PlatformRoleRepository.h"

#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace restaurant::repositories {

MySqlPlatformRoleRepository::MySqlPlatformRoleRepository(
    std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument(
            "MySqlPlatformRoleRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlPlatformRoleRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::optional<PlatformAdminContext> MySqlPlatformRoleRepository::findActivePlatformAdmin(
    std::uint64_t userId) {
    auto client = db();
    const auto rows = client->execSqlSync(
        "SELECT u.user_id, u.email, pr.role "
        "FROM users u "
        "INNER JOIN platform_roles pr ON pr.user_id = u.user_id "
        "WHERE u.user_id = ? AND u.status = 'ACTIVE' AND pr.role = 'SUPER_ADMIN' "
        "LIMIT 1",
        userId);

    if (rows.empty()) {
        return std::nullopt;
    }

    PlatformAdminContext ctx;
    ctx.userId = rows[0]["user_id"].as<std::uint64_t>();
    ctx.email = rows[0]["email"].as<std::string>();
    ctx.role = rows[0]["role"].as<std::string>();

    const auto permRows = client->execSqlSync(
        "SELECT permission_code FROM role_permissions WHERE role_code = ?", ctx.role);
    for (const auto& pRow : permRows) {
        ctx.permissions.insert(pRow["permission_code"].as<std::string>());
    }
    return ctx;
}

std::vector<RolePermissionSummary> MySqlPlatformRoleRepository::listRoleCatalog() {
    auto client = db();
    const auto roleRows = client->execSqlSync(
        "SELECT role_code, description FROM roles ORDER BY role_code ASC");

    std::vector<RolePermissionSummary> catalog;
    catalog.reserve(roleRows.size());
    std::unordered_map<std::string, std::size_t> indexByRole;
    for (const auto& r : roleRows) {
        RolePermissionSummary entry;
        entry.roleCode = r["role_code"].as<std::string>();
        entry.description = r["description"].as<std::string>();
        indexByRole[entry.roleCode] = catalog.size();
        catalog.push_back(std::move(entry));
    }

    const auto permRows = client->execSqlSync(
        "SELECT role_code, permission_code FROM role_permissions ORDER BY role_code ASC, permission_code ASC");
    for (const auto& p : permRows) {
        const auto roleCode = p["role_code"].as<std::string>();
        if (const auto it = indexByRole.find(roleCode); it != indexByRole.end()) {
            catalog[it->second].permissions.push_back(p["permission_code"].as<std::string>());
        }
    }
    return catalog;
}

PlatformMetricsSnapshot MySqlPlatformRoleRepository::getPlatformMetrics() {
    auto client = db();
    const auto rows = client->execSqlSync(
        "SELECT "
        "(SELECT COUNT(*) FROM restaurants) AS total_restaurants, "
        "(SELECT COUNT(*) FROM restaurants WHERE status = 'ACTIVE') AS active_restaurants, "
        "(SELECT COUNT(*) FROM restaurants WHERE status = 'SUSPENDED') AS suspended_restaurants, "
        "(SELECT COUNT(*) FROM users) AS total_users");

    PlatformMetricsSnapshot snap;
    if (!rows.empty()) {
        snap.totalRestaurants = rows[0]["total_restaurants"].as<std::uint64_t>();
        snap.activeRestaurants = rows[0]["active_restaurants"].as<std::uint64_t>();
        snap.suspendedRestaurants = rows[0]["suspended_restaurants"].as<std::uint64_t>();
        snap.totalUsers = rows[0]["total_users"].as<std::uint64_t>();
    }
    return snap;
}

}  // namespace restaurant::repositories
