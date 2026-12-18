#include "repositories/PlatformAdminRepository.h"

#include "repositories/OrderSqlHelper.h"

#include <drogon/orm/Exception.h>
#include <json/json.h>

#include <cstdint>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::repositories {
namespace {

std::map<std::string, bool> parseFeatures(const std::string& rawJson) {
    std::map<std::string, bool> out;
    if (rawJson.empty()) {
        return out;
    }
    Json::CharReaderBuilder builder;
    std::string errs;
    Json::Value root;
    std::istringstream iss(rawJson);
    if (!Json::parseFromStream(builder, iss, &root, &errs) || !root.isObject()) {
        return out;
    }
    for (const auto& k : root.getMemberNames()) {
        if (root[k].isBool()) {
            out[k] = root[k].asBool();
        }
    }
    return out;
}

std::string serializeFeatures(const std::map<std::string, bool>& features) {
    Json::Value root(Json::objectValue);
    for (const auto& [k, v] : features) {
        root[k] = v;
    }
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, root);
}

models::SubscriptionPlanRecord mapAdminPlanRow(const drogon::orm::Row& r) {
    models::SubscriptionPlanRecord p;
    p.planId = r["plan_id"].as<std::uint64_t>();
    p.planCode = r["plan_code"].as<std::string>();
    p.planName = r["plan_name"].as<std::string>();
    p.price = r["price"].as<std::string>();
    p.billingCycle = r["billing_cycle"].as<std::string>();
    p.maxEmployees = r["max_employees"].as<std::uint32_t>();
    p.maxTables = r["max_tables"].as<std::uint32_t>();
    p.maxMenuItems = r["max_menu_items"].as<std::uint32_t>();
    p.features = parseFeatures(r["features_json"].isNull() ? "" : r["features_json"].as<std::string>());
    p.isActive = r["is_active"].as<int>() != 0;
    return p;
}

models::AdminRestaurantSummary mapRestaurantSummaryRow(const drogon::orm::Row& r) {
    models::AdminRestaurantSummary s;
    s.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    s.restaurantName = r["restaurant_name"].as<std::string>();
    s.slug = r["slug"].as<std::string>();
    s.restaurantType = r["restaurant_type"].as<std::string>();
    s.status = r["status"].as<std::string>();
    s.currency = r["currency"].as<std::string>();
    if (!r["owner_name"].isNull()) {
        s.ownerName = r["owner_name"].as<std::string>();
    }
    if (!r["owner_email"].isNull()) {
        s.ownerEmail = r["owner_email"].as<std::string>();
    }
    s.planCode = r["plan_code"].as<std::string>();
    s.planName = r["plan_name"].as<std::string>();
    s.subscriptionStatus = r["subscription_status"].as<std::string>();
    s.employeeCount = r["employee_count"].as<std::uint32_t>();
    s.tableCount = r["table_count"].as<std::uint32_t>();
    s.menuItemCount = r["menu_item_count"].as<std::uint32_t>();
    s.orderCount = r["order_count"].as<std::uint64_t>();
    s.createdAt = r["created_at"].as<std::string>();
    return s;
}

const char* kAdminRestaurantSelect =
    "SELECT r.restaurant_id, r.restaurant_name, r.slug, r.restaurant_type, r.status, r.currency, "
    "DATE_FORMAT(r.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
    "(SELECT u.name FROM restaurant_members rm "
    " INNER JOIN users u ON u.user_id = rm.user_id "
    " WHERE rm.restaurant_id = r.restaurant_id AND rm.role = 'OWNER' AND rm.status <> 'REMOVED' "
    " ORDER BY rm.member_id ASC LIMIT 1) AS owner_name, "
    "(SELECT u.email FROM restaurant_members rm "
    " INNER JOIN users u ON u.user_id = rm.user_id "
    " WHERE rm.restaurant_id = r.restaurant_id AND rm.role = 'OWNER' AND rm.status <> 'REMOVED' "
    " ORDER BY rm.member_id ASC LIMIT 1) AS owner_email, "
    "COALESCE(p.plan_code, 'FREE') AS plan_code, "
    "COALESCE(p.plan_name, 'Free') AS plan_name, "
    "COALESCE(s.status, 'ACTIVE') AS subscription_status, "
    "(SELECT COUNT(*) FROM restaurant_members rm2 "
    " WHERE rm2.restaurant_id = r.restaurant_id AND rm2.status <> 'REMOVED') AS employee_count, "
    "(SELECT COUNT(*) FROM restaurant_tables rt WHERE rt.restaurant_id = r.restaurant_id) AS table_count, "
    "(SELECT COUNT(*) FROM menu_items mi WHERE mi.restaurant_id = r.restaurant_id) AS menu_item_count, "
    "(SELECT COUNT(*) FROM orders o WHERE o.restaurant_id = r.restaurant_id) AS order_count "
    "FROM restaurants r "
    "LEFT JOIN subscriptions s ON s.restaurant_id = r.restaurant_id AND s.is_current = 1 "
    "AND (s.end_date IS NULL OR s.end_date > UTC_TIMESTAMP(3)) "
    "LEFT JOIN plans p ON p.plan_id = s.plan_id ";

bool isDuplicateConstraintError(const std::exception& ex) {
    const std::string msg = ex.what();
    return msg.find("Duplicate entry") != std::string::npos ||
           msg.find("1062") != std::string::npos;
}

models::AdminAuditLogRow mapAuditRow(const drogon::orm::Row& r) {
    models::AdminAuditLogRow row;
    row.auditId = r["audit_id"].as<std::uint64_t>();
    if (!r["restaurant_id"].isNull()) {
        row.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    }
    if (!r["restaurant_name"].isNull()) {
        row.restaurantName = r["restaurant_name"].as<std::string>();
    }
    if (!r["actor_user_id"].isNull()) {
        row.actorUserId = r["actor_user_id"].as<std::uint64_t>();
    }
    if (!r["actor_email"].isNull()) {
        row.actorEmail = r["actor_email"].as<std::string>();
    }
    row.action = r["action"].as<std::string>();
    row.entityType = r["entity_type"].as<std::string>();
    if (!r["entity_id"].isNull()) {
        row.entityId = r["entity_id"].as<std::string>();
    }
    if (!r["metadata_json"].isNull()) {
        row.metadataJson = r["metadata_json"].as<std::string>();
    }
    row.createdAt = r["created_at"].as<std::string>();
    return row;
}

}  // namespace

MySqlPlatformAdminRepository::MySqlPlatformAdminRepository(
    std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument(
            "MySqlPlatformAdminRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlPlatformAdminRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

models::PlatformOverviewRecord MySqlPlatformAdminRepository::getOverview() {
    const auto kpiRows = db()->execSqlSync(
        "SELECT "
        "(SELECT COUNT(*) FROM restaurants) AS total_restaurants, "
        "(SELECT COUNT(*) FROM restaurants WHERE status = 'ACTIVE') AS active_restaurants, "
        "(SELECT COUNT(*) FROM restaurants WHERE status = 'SUSPENDED') AS suspended_restaurants, "
        "(SELECT COUNT(*) FROM users) AS total_users, "
        "(SELECT COUNT(*) FROM users WHERE status = 'ACTIVE') AS active_users, "
        "(SELECT COUNT(*) FROM orders) AS total_orders, "
        "CAST((SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE status <> 'CANCELLED') AS CHAR) AS order_rev, "
        "CAST((SELECT COALESCE(SUM(amount), 0) FROM payments WHERE status = 'SUCCEEDED') AS CHAR) AS pay_rev");

    models::PlatformOverviewRecord ov;
    if (!kpiRows.empty()) {
        const auto& r = kpiRows[0];
        ov.totalRestaurants = r["total_restaurants"].as<std::uint64_t>();
        ov.activeRestaurants = r["active_restaurants"].as<std::uint64_t>();
        ov.suspendedRestaurants = r["suspended_restaurants"].as<std::uint64_t>();
        ov.totalUsers = r["total_users"].as<std::uint64_t>();
        ov.activeUsers = r["active_users"].as<std::uint64_t>();
        ov.totalOrders = r["total_orders"].as<std::uint64_t>();
        ov.nonCancelledOrderRevenue = order_sql::centsToDecimal(
            order_sql::decimalToCents(r["order_rev"].as<std::string>()));
        ov.succeededPaymentsAmount = order_sql::centsToDecimal(
            order_sql::decimalToCents(r["pay_rev"].as<std::string>()));
    }

    const auto subRows = db()->execSqlSync(
        "SELECT p.plan_code, p.plan_name, p.billing_cycle, "
        "SUM(CASE WHEN s.status IN ('ACTIVE', 'TRIAL') AND (s.end_date IS NULL OR s.end_date > UTC_TIMESTAMP(3)) THEN 1 ELSE 0 END) AS active_cnt, "
        "SUM(CASE WHEN s.status = 'EXPIRED' OR (s.status IN ('ACTIVE', 'TRIAL') AND s.end_date IS NOT NULL AND s.end_date <= UTC_TIMESTAMP(3)) THEN 1 ELSE 0 END) AS expired_cnt, "
        "SUM(CASE WHEN s.status = 'CANCELLED' THEN 1 ELSE 0 END) AS cancelled_cnt "
        "FROM plans p "
        "LEFT JOIN subscriptions s ON s.plan_id = p.plan_id "
        "GROUP BY p.plan_id, p.plan_code, p.plan_name, p.billing_cycle "
        "ORDER BY p.price ASC, p.plan_id ASC");
    for (const auto& sr : subRows) {
        models::SubscriptionPlanBreakdownRow row;
        row.planCode = sr["plan_code"].as<std::string>();
        row.planName = sr["plan_name"].as<std::string>();
        row.billingCycle = sr["billing_cycle"].as<std::string>();
        row.activeCount = sr["active_cnt"].isNull() ? 0 : sr["active_cnt"].as<std::uint64_t>();
        row.expiredCount = sr["expired_cnt"].isNull() ? 0 : sr["expired_cnt"].as<std::uint64_t>();
        row.cancelledCount =
            sr["cancelled_cnt"].isNull() ? 0 : sr["cancelled_cnt"].as<std::uint64_t>();
        ov.subscriptionsByPlan.push_back(std::move(row));
    }

    return ov;
}

std::vector<models::AdminRestaurantSummary> MySqlPlatformAdminRepository::listRestaurants(
    const std::optional<std::string>& statusFilter,
    const std::optional<std::string>& search) {
    std::string sql = std::string(kAdminRestaurantSelect) + " WHERE 1=1 ";
    const bool hasStatus = statusFilter.has_value() && !statusFilter->empty();
    const bool hasSearch = search.has_value() && !search->empty();
    std::string likePattern;
    if (hasStatus) {
        sql += "AND r.status = ? ";
    }
    if (hasSearch) {
        sql += "AND (LOWER(r.restaurant_name) LIKE LOWER(?) OR LOWER(r.slug) LIKE LOWER(?)) ";
        likePattern = "%" + *search + "%";
    }
    sql += "ORDER BY r.restaurant_id DESC LIMIT 200";

    drogon::orm::Result rows(nullptr);
    if (hasStatus && hasSearch) {
        rows = db()->execSqlSync(sql, *statusFilter, likePattern, likePattern);
    } else if (hasStatus) {
        rows = db()->execSqlSync(sql, *statusFilter);
    } else if (hasSearch) {
        rows = db()->execSqlSync(sql, likePattern, likePattern);
    } else {
        rows = db()->execSqlSync(sql);
    }

    std::vector<models::AdminRestaurantSummary> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapRestaurantSummaryRow(r));
    }
    return out;
}

std::optional<models::AdminRestaurantDetail> MySqlPlatformAdminRepository::getRestaurantDetail(
    std::uint64_t restaurantId) {
    const auto sumRows = db()->execSqlSync(
        std::string(kAdminRestaurantSelect) + " WHERE r.restaurant_id = ? LIMIT 1",
        restaurantId);
    if (sumRows.empty()) {
        return std::nullopt;
    }

    models::AdminRestaurantDetail detail;
    detail.summary = mapRestaurantSummaryRow(sumRows[0]);

    const auto extraRows = db()->execSqlSync(
        "SELECT address, phone, email, timezone, CAST(tax_rate_percent AS CHAR) AS tax_rate_percent, "
        "CAST((SELECT COALESCE(SUM(total_amount), 0) FROM orders WHERE restaurant_id = ? AND status <> 'CANCELLED') AS CHAR) AS gross_rev, "
        "CAST((SELECT COALESCE(SUM(amount), 0) FROM payments WHERE restaurant_id = ? AND status = 'SUCCEEDED') AS CHAR) AS paid_rev "
        "FROM restaurants WHERE restaurant_id = ? LIMIT 1",
        restaurantId, restaurantId, restaurantId);
    if (!extraRows.empty()) {
        const auto& er = extraRows[0];
        if (!er["address"].isNull()) {
            detail.address = er["address"].as<std::string>();
        }
        if (!er["phone"].isNull()) {
            detail.phone = er["phone"].as<std::string>();
        }
        if (!er["email"].isNull()) {
            detail.email = er["email"].as<std::string>();
        }
        detail.timezone = er["timezone"].as<std::string>();
        detail.taxRatePercent = er["tax_rate_percent"].as<std::string>();
        detail.grossRevenue = order_sql::centsToDecimal(
            order_sql::decimalToCents(er["gross_rev"].as<std::string>()));
        detail.collectedPayments = order_sql::centsToDecimal(
            order_sql::decimalToCents(er["paid_rev"].as<std::string>()));
    }

    detail.subscription.restaurantId = restaurantId;
    detail.subscription.planCode = detail.summary.planCode;
    detail.subscription.planName = detail.summary.planName;
    detail.subscription.status = detail.summary.subscriptionStatus;
    detail.subscription.usage.employeesUsed = detail.summary.employeeCount;
    detail.subscription.usage.tablesUsed = detail.summary.tableCount;
    detail.subscription.usage.menuItemsUsed = detail.summary.menuItemCount;

    detail.recentAuditLogs = listAuditLogs(restaurantId, std::nullopt, 20);
    return detail;
}

AdminRestaurantStatusRepoResult MySqlPlatformAdminRepository::updateRestaurantStatus(
    std::uint64_t actorUserId,
    std::uint64_t restaurantId,
    const std::string& targetStatus,
    const std::optional<std::string>& reason) {
    auto tx = db()->newTransaction();
    try {
        const auto lockRows = tx->execSqlSync(
            "SELECT status FROM restaurants WHERE restaurant_id = ? FOR UPDATE", restaurantId);
        if (lockRows.empty()) {
            tx->rollback();
            return {PlatformAdminRepoStatus::NotFound, std::nullopt};
        }
        const std::string oldStatus = lockRows[0]["status"].as<std::string>();
        tx->execSqlSync(
            "UPDATE restaurants SET status = ? WHERE restaurant_id = ?",
            targetStatus, restaurantId);

        const std::string action =
            (targetStatus == "SUSPENDED") ? "PLATFORM_RESTAURANT_SUSPENDED"
                                          : "PLATFORM_RESTAURANT_STATUS_UPDATED";
        const std::string entType = "restaurants";
        const std::string entId = std::to_string(restaurantId);
        const std::string reasonVal = reason.value_or("");
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, ?, ?, ?, JSON_OBJECT('oldStatus', ?, 'newStatus', ?, 'reason', ?))",
            restaurantId, actorUserId, action, entType, entId, oldStatus, targetStatus, reasonVal);

        const auto sumRows = tx->execSqlSync(
            std::string(kAdminRestaurantSelect) + " WHERE r.restaurant_id = ? LIMIT 1",
            restaurantId);
        order_sql::commitTx(tx);
        return {PlatformAdminRepoStatus::Ok, mapRestaurantSummaryRow(sumRows[0])};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

std::vector<models::SubscriptionPlanRecord> MySqlPlatformAdminRepository::listAllPlans() {
    const auto rows = db()->execSqlSync(
        "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
        "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
        "is_active FROM plans ORDER BY price ASC, plan_id ASC");
    std::vector<models::SubscriptionPlanRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapAdminPlanRow(r));
    }
    return out;
}

AdminPlanRepoResult MySqlPlatformAdminRepository::createPlan(
    std::uint64_t actorUserId,
    const AdminPlanInput& input) {
    auto tx = db()->newTransaction();
    try {
        const std::string featJson = serializeFeatures(input.features);
        const int activeInt = input.isActive ? 1 : 0;
        const auto ins = tx->execSqlSync(
            "INSERT INTO plans (plan_code, plan_name, price, billing_cycle, max_employees, "
            "max_tables, max_menu_items, features_json, is_active) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
            input.planCode, input.planName, input.priceDecimal, input.billingCycle,
            input.maxEmployees, input.maxTables, input.maxMenuItems, featJson, activeInt);
        const auto planId = ins.insertId();

        const std::string action = "PLATFORM_PLAN_CREATED";
        const std::string entType = "plans";
        const std::string entId = std::to_string(planId);
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (NULL, ?, ?, ?, ?, JSON_OBJECT('planCode', ?))",
            actorUserId, action, entType, entId, input.planCode);

        const auto rows = tx->execSqlSync(
            "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
            "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
            "is_active FROM plans WHERE plan_id = ? LIMIT 1",
            planId);
        order_sql::commitTx(tx);
        return {PlatformAdminRepoStatus::Ok, mapAdminPlanRow(rows[0]), ""};
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex.base())) {
            return {PlatformAdminRepoStatus::DuplicatePlanCodeOrName, std::nullopt,
                    "A plan with that code or name already exists"};
        }
        throw;
    } catch (const std::exception& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex)) {
            return {PlatformAdminRepoStatus::DuplicatePlanCodeOrName, std::nullopt,
                    "A plan with that code or name already exists"};
        }
        throw;
    }
}

AdminPlanRepoResult MySqlPlatformAdminRepository::updatePlan(
    std::uint64_t actorUserId,
    std::uint64_t planId,
    const AdminPlanPatchInput& input) {
    auto tx = db()->newTransaction();
    try {
        const auto lockRows = tx->execSqlSync(
            "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
            "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
            "is_active FROM plans WHERE plan_id = ? FOR UPDATE",
            planId);
        if (lockRows.empty()) {
            tx->rollback();
            return {PlatformAdminRepoStatus::NotFound, std::nullopt, "Subscription plan not found"};
        }

        const auto cur = mapAdminPlanRow(lockRows[0]);
        const std::string nextName = input.planName.value_or(cur.planName);
        const std::string nextPrice = input.priceDecimal.value_or(cur.price);
        const std::string nextCycle = input.billingCycle.value_or(cur.billingCycle);
        const std::uint32_t nextEmp = input.maxEmployees.value_or(cur.maxEmployees);
        const std::uint32_t nextTbl = input.maxTables.value_or(cur.maxTables);
        const std::uint32_t nextMenu = input.maxMenuItems.value_or(cur.maxMenuItems);
        const std::string nextFeat =
            serializeFeatures(input.features.value_or(cur.features));
        const int nextActive = input.isActive.value_or(cur.isActive) ? 1 : 0;

        tx->execSqlSync(
            "UPDATE plans SET plan_name = ?, price = ?, billing_cycle = ?, max_employees = ?, "
            "max_tables = ?, max_menu_items = ?, features_json = ?, is_active = ? "
            "WHERE plan_id = ?",
            nextName, nextPrice, nextCycle, nextEmp, nextTbl, nextMenu, nextFeat, nextActive,
            planId);

        const std::string action = "PLATFORM_PLAN_UPDATED";
        const std::string entType = "plans";
        const std::string entId = std::to_string(planId);
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (NULL, ?, ?, ?, ?, JSON_OBJECT('planCode', ?))",
            actorUserId, action, entType, entId, cur.planCode);

        const auto rows = tx->execSqlSync(
            "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
            "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
            "is_active FROM plans WHERE plan_id = ? LIMIT 1",
            planId);
        order_sql::commitTx(tx);
        return {PlatformAdminRepoStatus::Ok, mapAdminPlanRow(rows[0]), ""};
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex.base())) {
            return {PlatformAdminRepoStatus::DuplicatePlanCodeOrName, std::nullopt,
                    "A plan with that name already exists"};
        }
        throw;
    } catch (const std::exception& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex)) {
            return {PlatformAdminRepoStatus::DuplicatePlanCodeOrName, std::nullopt,
                    "A plan with that name already exists"};
        }
        throw;
    }
}

std::vector<models::AdminAuditLogRow> MySqlPlatformAdminRepository::listAuditLogs(
    std::optional<std::uint64_t> restaurantIdFilter,
    const std::optional<std::string>& actionFilter,
    std::uint32_t limit) {
    std::string sql =
        "SELECT al.audit_id, al.restaurant_id, r.restaurant_name, al.actor_user_id, "
        "u.email AS actor_email, al.action, al.entity_type, al.entity_id, "
        "CAST(al.metadata_json AS CHAR) AS metadata_json, "
        "DATE_FORMAT(al.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
        "FROM audit_logs al "
        "LEFT JOIN restaurants r ON r.restaurant_id = al.restaurant_id "
        "LEFT JOIN users u ON u.user_id = al.actor_user_id "
        "WHERE 1=1 ";
    const bool hasRest = restaurantIdFilter.has_value();
    const bool hasAct = actionFilter.has_value() && !actionFilter->empty();
    if (hasRest) {
        sql += "AND al.restaurant_id = ? ";
    }
    if (hasAct) {
        sql += "AND al.action = ? ";
    }
    sql += "ORDER BY al.audit_id DESC LIMIT ?";

    drogon::orm::Result rows(nullptr);
    if (hasRest && hasAct) {
        rows = db()->execSqlSync(sql, *restaurantIdFilter, *actionFilter, limit);
    } else if (hasRest) {
        rows = db()->execSqlSync(sql, *restaurantIdFilter, limit);
    } else if (hasAct) {
        rows = db()->execSqlSync(sql, *actionFilter, limit);
    } else {
        rows = db()->execSqlSync(sql, limit);
    }

    std::vector<models::AdminAuditLogRow> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapAuditRow(r));
    }
    return out;
}

}  // namespace restaurant::repositories
