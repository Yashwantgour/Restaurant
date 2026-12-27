#include "repositories/TenantRepository.h"
#include "repositories/OrderSqlHelper.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::repositories {

MySqlTenantRepository::MySqlTenantRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlTenantRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlTenantRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

bool MySqlTenantRepository::planFeatureEnabled(std::uint64_t restaurantId,
                                                const std::string& feature) {
    return order_sql::effectivePlanFeatureEnabled(db(), restaurantId, feature);
}

TenantResolutionResult MySqlTenantRepository::resolveMembership(
    std::uint64_t userId,
    std::optional<std::uint64_t> targetRestaurantId) {
    auto client = db();

    const auto userRows = client->execSqlSync(
        "SELECT email, status FROM users WHERE user_id = ? LIMIT 1", userId);
    if (userRows.empty() || userRows[0]["status"].as<std::string>() != "ACTIVE") {
        return {TenantResolutionStatus::UserInactive, std::nullopt};
    }
    const std::string email = userRows[0]["email"].as<std::string>();

    drogon::orm::Result memberRows(nullptr);
    if (targetRestaurantId.has_value()) {
        memberRows = client->execSqlSync(
            "SELECT rm.member_id, rm.restaurant_id, rm.role, rm.status AS membership_status, "
            "r.status AS restaurant_status "
            "FROM restaurant_members rm "
            "INNER JOIN restaurants r ON r.restaurant_id = rm.restaurant_id "
            "WHERE rm.user_id = ? AND rm.restaurant_id = ? AND rm.status <> 'REMOVED' "
            "LIMIT 1",
            userId, *targetRestaurantId);
        if (memberRows.empty()) {
            return {TenantResolutionStatus::AccessDenied, std::nullopt};
        }
    } else {
        memberRows = client->execSqlSync(
            "SELECT rm.member_id, rm.restaurant_id, rm.role, rm.status AS membership_status, "
            "r.status AS restaurant_status "
            "FROM restaurant_members rm "
            "INNER JOIN restaurants r ON r.restaurant_id = rm.restaurant_id "
            "WHERE rm.user_id = ? AND rm.status = 'ACTIVE' AND r.status = 'ACTIVE' "
            "ORDER BY rm.created_at ASC LIMIT 2",
            userId);
        if (memberRows.empty()) {
            // Check if user has a suspended membership or suspended restaurant to give accurate denial
            const auto anyRows = client->execSqlSync(
                "SELECT rm.status AS membership_status, r.status AS restaurant_status "
                "FROM restaurant_members rm "
                "INNER JOIN restaurants r ON r.restaurant_id = rm.restaurant_id "
                "WHERE rm.user_id = ? AND rm.status <> 'REMOVED' LIMIT 1",
                userId);
            if (!anyRows.empty()) {
                if (anyRows[0]["membership_status"].as<std::string>() != "ACTIVE") {
                    return {TenantResolutionStatus::MembershipSuspended, std::nullopt};
                }
                if (anyRows[0]["restaurant_status"].as<std::string>() != "ACTIVE") {
                    return {TenantResolutionStatus::TenantSuspended, std::nullopt};
                }
            }
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        if (memberRows.size() > 1) {
            return {TenantResolutionStatus::AmbiguousWorkspace, std::nullopt};
        }
    }

    const auto& row = memberRows[0];
    const std::string membershipStatus = row["membership_status"].as<std::string>();
    const std::string restaurantStatus = row["restaurant_status"].as<std::string>();

    if (membershipStatus != "ACTIVE") {
        return {TenantResolutionStatus::MembershipSuspended, std::nullopt};
    }
    if (restaurantStatus != "ACTIVE") {
        return {TenantResolutionStatus::TenantSuspended, std::nullopt};
    }

    middleware::TenantContext ctx;
    ctx.userId = userId;
    ctx.email = email;
    ctx.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    ctx.memberId = row["member_id"].as<std::uint64_t>();
    ctx.role = row["role"].as<std::string>();
    ctx.restaurantStatus = restaurantStatus;
    ctx.membershipStatus = membershipStatus;

    const auto permRows = client->execSqlSync(
        "SELECT permission_code FROM role_permissions WHERE role_code = ?", ctx.role);
    for (const auto& pRow : permRows) {
        ctx.permissions.insert(pRow["permission_code"].as<std::string>());
    }

    return {TenantResolutionStatus::Resolved, std::move(ctx)};
}

std::optional<models::RestaurantSummary> MySqlTenantRepository::findRestaurantByContext(
    const middleware::TenantContext& ctx) {
    const auto rows = db()->execSqlSync(
        "SELECT r.restaurant_id, r.restaurant_name, r.slug, r.restaurant_type, r.timezone, "
        "r.currency, r.status, rm.role, rm.status AS membership_status, "
        "COALESCE(p.plan_code, 'FREE') AS plan_code, "
        "COALESCE(p.plan_name, 'Free') AS plan_name, "
        "COALESCE(s.status, 'ACTIVE') AS subscription_status, "
        "COALESCE(p.max_employees, 5) AS max_employees, "
        "COALESCE(p.max_tables, 10) AS max_tables, "
        "COALESCE(p.max_menu_items, 50) AS max_menu_items "
        "FROM restaurants r "
        "INNER JOIN restaurant_members rm ON rm.restaurant_id = r.restaurant_id "
        "LEFT JOIN subscriptions s ON s.restaurant_id = r.restaurant_id AND s.is_current = 1 "
        "AND (s.end_date IS NULL OR s.end_date > UTC_TIMESTAMP(3)) "
        "LEFT JOIN plans p ON p.plan_id = s.plan_id "
        "WHERE r.restaurant_id = ? AND rm.user_id = ? AND rm.status = 'ACTIVE' "
        "LIMIT 1",
        ctx.restaurantId, ctx.userId);

    if (rows.empty()) {
        return std::nullopt;
    }

    const auto& row = rows[0];
    models::RestaurantSummary item;
    item.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    item.restaurantName = row["restaurant_name"].as<std::string>();
    item.slug = row["slug"].as<std::string>();
    item.restaurantType = row["restaurant_type"].as<std::string>();
    item.timezone = row["timezone"].as<std::string>();
    item.currency = row["currency"].as<std::string>();
    item.status = row["status"].as<std::string>();
    item.role = row["role"].as<std::string>();
    item.membershipStatus = row["membership_status"].as<std::string>();
    item.planCode = row["plan_code"].as<std::string>();
    item.planName = row["plan_name"].as<std::string>();
    item.subscriptionStatus = row["subscription_status"].as<std::string>();
    item.maxEmployees = row["max_employees"].as<std::uint32_t>();
    item.maxTables = row["max_tables"].as<std::uint32_t>();
    item.maxMenuItems = row["max_menu_items"].as<std::uint32_t>();
    return item;
}

}  // namespace restaurant::repositories
