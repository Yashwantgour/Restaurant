#include "repositories/SubscriptionRepository.h"

#include "repositories/OrderSqlHelper.h"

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

std::map<std::string, bool> parseFeaturesJson(const std::string& rawJson) {
    std::map<std::string, bool> features;
    if (rawJson.empty()) {
        return features;
    }
    Json::CharReaderBuilder builder;
    std::string errs;
    Json::Value root;
    std::istringstream iss(rawJson);
    if (!Json::parseFromStream(builder, iss, &root, &errs) || !root.isObject()) {
        return features;
    }
    for (const auto& key : root.getMemberNames()) {
        if (root[key].isBool()) {
            features[key] = root[key].asBool();
        }
    }
    return features;
}

models::SubscriptionPlanRecord mapPlanRow(const drogon::orm::Row& r) {
    models::SubscriptionPlanRecord p;
    p.planId = r["plan_id"].as<std::uint64_t>();
    p.planCode = r["plan_code"].as<std::string>();
    p.planName = r["plan_name"].as<std::string>();
    p.price = r["price"].as<std::string>();
    p.billingCycle = r["billing_cycle"].as<std::string>();
    p.maxEmployees = r["max_employees"].as<std::uint32_t>();
    p.maxTables = r["max_tables"].as<std::uint32_t>();
    p.maxMenuItems = r["max_menu_items"].as<std::uint32_t>();
    p.features = parseFeaturesJson(r["features_json"].isNull() ? "" : r["features_json"].as<std::string>());
    p.isActive = r["is_active"].as<int>() != 0;
    return p;
}

models::SubscriptionUsageRecord countUsageInternal(const drogon::orm::DbClientPtr& client,
                                                   std::uint64_t restaurantId,
                                                   std::uint32_t maxEmp,
                                                   std::uint32_t maxTbl,
                                                   std::uint32_t maxMenu) {
    models::SubscriptionUsageRecord u;
    u.maxEmployees = maxEmp;
    u.maxTables = maxTbl;
    u.maxMenuItems = maxMenu;

    const auto empRows = client->execSqlSync(
        "SELECT COUNT(*) AS cnt FROM restaurant_members "
        "WHERE restaurant_id = ? AND status <> 'REMOVED'",
        restaurantId);
    u.employeesUsed = empRows.empty() ? 0U : empRows[0]["cnt"].as<std::uint32_t>();

    const auto tblRows = client->execSqlSync(
        "SELECT COUNT(*) AS cnt FROM restaurant_tables WHERE restaurant_id = ?",
        restaurantId);
    u.tablesUsed = tblRows.empty() ? 0U : tblRows[0]["cnt"].as<std::uint32_t>();

    const auto itemRows = client->execSqlSync(
        "SELECT COUNT(*) AS cnt FROM menu_items WHERE restaurant_id = ?",
        restaurantId);
    u.menuItemsUsed = itemRows.empty() ? 0U : itemRows[0]["cnt"].as<std::uint32_t>();

    u.employeesAtLimit = (u.employeesUsed >= u.maxEmployees);
    u.tablesAtLimit = (u.tablesUsed >= u.maxTables);
    u.menuItemsAtLimit = (u.menuItemsUsed >= u.maxMenuItems);
    return u;
}

std::optional<models::SubscriptionPlanRecord> loadFreePlanDefaults(
    const drogon::orm::DbClientPtr& client) {
    const auto rows = client->execSqlSync(
        "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
        "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
        "is_active FROM plans WHERE plan_code = 'FREE' LIMIT 1");
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapPlanRow(rows[0]);
}

void writeSubscriptionAudit(const drogon::orm::DbClientPtr& tx,
                            std::uint64_t restaurantId,
                            std::optional<std::uint64_t> actorUserId,
                            const std::string& action,
                            std::uint64_t subscriptionId,
                            const std::string& key,
                            const std::string& val) {
    const std::string entType = "subscriptions";
    const std::string entId = std::to_string(subscriptionId);
    if (actorUserId.has_value() && *actorUserId > 0) {
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, ?, ?, ?, JSON_OBJECT(?, ?))",
            restaurantId, *actorUserId, action, entType, entId, key, val);
    } else {
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, NULL, ?, ?, ?, JSON_OBJECT(?, ?))",
            restaurantId, action, entType, entId, key, val);
    }
}

int billingDurationDays(const std::string& billingCycle) noexcept {
    if (billingCycle == "YEARLY") {
        return 365;
    }
    if (billingCycle == "MONTHLY") {
        return 30;
    }
    return 0;
}

models::SubscriptionRecord buildSubscriptionRecordLocked(
    const drogon::orm::DbClientPtr& tx,
    std::uint64_t restaurantId) {
    // Lazily expire any current ACTIVE/TRIAL subscription whose end_date has elapsed
    const auto expiredRows = tx->execSqlSync(
        "SELECT subscription_id FROM subscriptions "
        "WHERE restaurant_id = ? AND is_current = 1 "
        "AND end_date IS NOT NULL AND end_date <= UTC_TIMESTAMP(3) FOR UPDATE",
        restaurantId);
    for (const auto& er : expiredRows) {
        const auto expId = er["subscription_id"].as<std::uint64_t>();
        const std::string stExp = "EXPIRED";
        tx->execSqlSync(
            "UPDATE subscriptions SET status = ? "
            "WHERE restaurant_id = ? AND subscription_id = ?",
            stExp, restaurantId, expId);
        writeSubscriptionAudit(tx, restaurantId, std::nullopt, "SUBSCRIPTION_EXPIRED", expId,
                               "status", stExp);
    }

    const auto rows = tx->execSqlSync(
        "SELECT s.subscription_id, s.restaurant_id, s.plan_id, s.status, "
        "DATE_FORMAT(s.start_date, '%Y-%m-%dT%H:%i:%sZ') AS start_date, "
        "DATE_FORMAT(s.end_date, '%Y-%m-%dT%H:%i:%sZ') AS end_date, "
        "TIMESTAMPDIFF(DAY, UTC_TIMESTAMP(3), s.end_date) AS days_remaining, "
        "p.plan_code, p.plan_name, CAST(p.price AS CHAR) AS price, p.billing_cycle, "
        "p.max_employees, p.max_tables, p.max_menu_items, "
        "CAST(p.features_json AS CHAR) AS features_json "
        "FROM subscriptions s "
        "INNER JOIN plans p ON p.plan_id = s.plan_id "
        "WHERE s.restaurant_id = ? "
        "ORDER BY (s.is_current IS NOT NULL) DESC, s.subscription_id DESC LIMIT 1",
        restaurantId);

    const auto freePlan = loadFreePlanDefaults(tx);
    const std::uint32_t freeEmp = freePlan ? freePlan->maxEmployees : 5U;
    const std::uint32_t freeTbl = freePlan ? freePlan->maxTables : 10U;
    const std::uint32_t freeMenu = freePlan ? freePlan->maxMenuItems : 50U;
    const std::map<std::string, bool> freeFeatures =
        freePlan ? freePlan->features
                 : std::map<std::string, bool>{{"qr_ordering", true}, {"kds", true},
                                               {"pos_cash", true}, {"inventory", true},
                                               {"reports", true}};

    models::SubscriptionRecord rec;
    rec.restaurantId = restaurantId;
    if (rows.empty()) {
        rec.planId = freePlan ? freePlan->planId : 0;
        rec.planCode = "FREE";
        rec.planName = freePlan ? freePlan->planName : "Free";
        rec.price = "0.00";
        rec.billingCycle = "FREE";
        rec.status = "ACTIVE";
        rec.effectivePlanCode = "FREE";
        rec.features = freeFeatures;
        rec.usage = countUsageInternal(tx, restaurantId, freeEmp, freeTbl, freeMenu);
        return rec;
    }

    const auto& r = rows[0];
    rec.subscriptionId = r["subscription_id"].as<std::uint64_t>();
    rec.planId = r["plan_id"].as<std::uint64_t>();
    rec.planCode = r["plan_code"].as<std::string>();
    rec.planName = r["plan_name"].as<std::string>();
    rec.price = r["price"].as<std::string>();
    rec.billingCycle = r["billing_cycle"].as<std::string>();
    rec.status = r["status"].as<std::string>();
    rec.startDate = r["start_date"].as<std::string>();
    if (!r["end_date"].isNull()) {
        rec.endDate = r["end_date"].as<std::string>();
    }
    if (!r["days_remaining"].isNull()) {
        rec.daysRemaining = r["days_remaining"].as<std::int64_t>();
    }

    const bool activeCurrent = (rec.status == "ACTIVE" || rec.status == "TRIAL");
    rec.isExpired = (rec.status == "EXPIRED");
    if (activeCurrent) {
        rec.effectivePlanCode = rec.planCode;
        rec.features = parseFeaturesJson(
            r["features_json"].isNull() ? "" : r["features_json"].as<std::string>());
        rec.usage = countUsageInternal(tx, restaurantId, r["max_employees"].as<std::uint32_t>(),
                                       r["max_tables"].as<std::uint32_t>(),
                                       r["max_menu_items"].as<std::uint32_t>());
    } else {
        rec.effectivePlanCode = "FREE";
        rec.features = freeFeatures;
        rec.usage = countUsageInternal(tx, restaurantId, freeEmp, freeTbl, freeMenu);
    }
    return rec;
}

}  // namespace

MySqlSubscriptionRepository::MySqlSubscriptionRepository(
    std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument(
            "MySqlSubscriptionRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlSubscriptionRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::vector<models::SubscriptionPlanRecord> MySqlSubscriptionRepository::listActivePlans() {
    const auto rows = db()->execSqlSync(
        "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
        "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
        "is_active FROM plans WHERE is_active = 1 ORDER BY price ASC, plan_id ASC");
    std::vector<models::SubscriptionPlanRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapPlanRow(r));
    }
    return out;
}

std::optional<models::SubscriptionPlanRecord> MySqlSubscriptionRepository::findPlanByCode(
    const std::string& planCode) {
    const auto rows = db()->execSqlSync(
        "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
        "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
        "is_active FROM plans WHERE plan_code = ? LIMIT 1",
        planCode);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapPlanRow(rows[0]);
}

models::SubscriptionRecord MySqlSubscriptionRepository::getCurrentSubscription(
    std::uint64_t restaurantId) {
    TransactionScope tx(db());
    try {
        auto rec = buildSubscriptionRecordLocked(tx.tx(), restaurantId);
        tx.commit();
        return rec;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

models::SubscriptionUsageRecord MySqlSubscriptionRepository::getUsage(
    std::uint64_t restaurantId) {
    return getCurrentSubscription(restaurantId).usage;
}

std::vector<models::SubscriptionHistoryItem> MySqlSubscriptionRepository::listHistory(
    std::uint64_t restaurantId) {
    const auto rows = db()->execSqlSync(
        "SELECT s.subscription_id, p.plan_code, p.plan_name, CAST(p.price AS CHAR) AS price, "
        "p.billing_cycle, s.status, "
        "DATE_FORMAT(s.start_date, '%Y-%m-%dT%H:%i:%sZ') AS start_date, "
        "DATE_FORMAT(s.end_date, '%Y-%m-%dT%H:%i:%sZ') AS end_date, "
        "DATE_FORMAT(s.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
        "FROM subscriptions s "
        "INNER JOIN plans p ON p.plan_id = s.plan_id "
        "WHERE s.restaurant_id = ? ORDER BY s.subscription_id DESC LIMIT 50",
        restaurantId);
    std::vector<models::SubscriptionHistoryItem> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        models::SubscriptionHistoryItem h;
        h.subscriptionId = r["subscription_id"].as<std::uint64_t>();
        h.planCode = r["plan_code"].as<std::string>();
        h.planName = r["plan_name"].as<std::string>();
        h.price = r["price"].as<std::string>();
        h.billingCycle = r["billing_cycle"].as<std::string>();
        h.status = r["status"].as<std::string>();
        h.startDate = r["start_date"].as<std::string>();
        if (!r["end_date"].isNull()) {
            h.endDate = r["end_date"].as<std::string>();
        }
        h.createdAt = r["created_at"].as<std::string>();
        out.push_back(std::move(h));
    }
    return out;
}

SubscriptionMutationRepoResult MySqlSubscriptionRepository::changePlan(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const std::string& targetPlanCode) {
    TransactionScope tx(db());
    try {
        // Lock existing subscriptions for this restaurant first
        const auto curRows = tx->execSqlSync(
            "SELECT subscription_id, status FROM subscriptions "
            "WHERE restaurant_id = ? AND is_current = 1 FOR UPDATE",
            restaurantId);

        const auto planRows = tx->execSqlSync(
            "SELECT plan_id, plan_code, plan_name, CAST(price AS CHAR) AS price, billing_cycle, "
            "max_employees, max_tables, max_menu_items, CAST(features_json AS CHAR) AS features_json, "
            "is_active FROM plans WHERE plan_code = ? LIMIT 1",
            targetPlanCode);
        if (planRows.empty()) {
            tx.rollback();
            return {SubscriptionRepoStatus::PlanNotFound, std::nullopt,
                    "Subscription plan not found"};
        }
        const auto targetPlan = mapPlanRow(planRows[0]);
        if (!targetPlan.isActive) {
            tx.rollback();
            return {SubscriptionRepoStatus::PlanInactive, std::nullopt,
                    "Target subscription plan is inactive"};
        }

        // Check current resource usage so downgrades cannot bypass active counts
        const auto currentUsage = countUsageInternal(tx.tx(), restaurantId, targetPlan.maxEmployees,
                                                     targetPlan.maxTables, targetPlan.maxMenuItems);
        if (currentUsage.employeesUsed > targetPlan.maxEmployees ||
            currentUsage.tablesUsed > targetPlan.maxTables ||
            currentUsage.menuItemsUsed > targetPlan.maxMenuItems) {
            tx.rollback();
            return {SubscriptionRepoStatus::DowngradeUsageExceeded, std::nullopt,
                    "Current workspace usage exceeds target plan limits (" +
                        std::to_string(currentUsage.employeesUsed) + "/" +
                        std::to_string(targetPlan.maxEmployees) + " employees, " +
                        std::to_string(currentUsage.tablesUsed) + "/" +
                        std::to_string(targetPlan.maxTables) + " tables, " +
                        std::to_string(currentUsage.menuItemsUsed) + "/" +
                        std::to_string(targetPlan.maxMenuItems) + " menu items)"};
        }

        for (const auto& cr : curRows) {
            const auto oldId = cr["subscription_id"].as<std::uint64_t>();
            const std::string stCanc = "CANCELLED";
            tx->execSqlSync(
                "UPDATE subscriptions SET status = ? "
                "WHERE restaurant_id = ? AND subscription_id = ?",
                stCanc, restaurantId, oldId);
        }

        const int days = billingDurationDays(targetPlan.billingCycle);
        const std::string activeSt = "ACTIVE";
        std::uint64_t newSubId = 0;
        if (days > 0) {
            const auto ins = tx->execSqlSync(
                "INSERT INTO subscriptions (restaurant_id, plan_id, status, start_date, end_date) "
                "VALUES (?, ?, ?, UTC_TIMESTAMP(3), DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? DAY))",
                restaurantId, targetPlan.planId, activeSt, days);
            newSubId = ins.insertId();
        } else {
            const auto ins = tx->execSqlSync(
                "INSERT INTO subscriptions (restaurant_id, plan_id, status, start_date, end_date) "
                "VALUES (?, ?, ?, UTC_TIMESTAMP(3), NULL)",
                restaurantId, targetPlan.planId, activeSt);
            newSubId = ins.insertId();
        }

        writeSubscriptionAudit(tx.tx(), restaurantId, actorUserId, "SUBSCRIPTION_PLAN_CHANGED",
                               newSubId, "planCode", targetPlan.planCode);

        auto updated = buildSubscriptionRecordLocked(tx.tx(), restaurantId);
        tx.commit();
        return {SubscriptionRepoStatus::Ok, std::move(updated), ""};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

SubscriptionMutationRepoResult MySqlSubscriptionRepository::renewSubscription(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const std::optional<std::string>& optionalPlanCode) {
    if (optionalPlanCode.has_value() && !optionalPlanCode->empty()) {
        const auto planOpt = findPlanByCode(*optionalPlanCode);
        if (!planOpt.has_value()) {
            return {SubscriptionRepoStatus::PlanNotFound, std::nullopt,
                    "Subscription plan not found"};
        }
        if (planOpt->billingCycle == "FREE") {
            return {SubscriptionRepoStatus::FreePlanNoRenewal, std::nullopt,
                    "Free plan does not require renewal"};
        }
    }

    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            // Lock only subscription rows. The runtime account must not have
            // write/locking privileges on the global plans catalog.
            "SELECT s.subscription_id, s.plan_id, s.status, s.is_current, "
            "CASE WHEN s.end_date IS NOT NULL AND s.end_date > UTC_TIMESTAMP(3) THEN 1 ELSE 0 END AS future_end "
            "FROM subscriptions s WHERE s.restaurant_id = ? "
            "ORDER BY (s.is_current IS NOT NULL) DESC, s.subscription_id DESC LIMIT 1 FOR UPDATE",
            restaurantId);

        if (rows.empty()) {
            tx.rollback();
            return {SubscriptionRepoStatus::NoSubscription, std::nullopt,
                    "No subscription found for workspace"};
        }

        std::uint64_t targetPlanId = rows[0]["plan_id"].as<std::uint64_t>();
        const auto currentPlanRows = tx->execSqlSync(
            "SELECT plan_code, billing_cycle, max_employees, max_tables, max_menu_items, is_active "
            "FROM plans WHERE plan_id = ? LIMIT 1", targetPlanId);
        if (currentPlanRows.empty()) {
            tx.rollback();
            return {SubscriptionRepoStatus::PlanNotFound, std::nullopt, "Subscription plan not found"};
        }
        const auto& currentPlan = currentPlanRows[0];
        std::string targetPlanCode = currentPlan["plan_code"].as<std::string>();
        std::string targetCycle = currentPlan["billing_cycle"].as<std::string>();
        bool targetPlanActive = currentPlan["is_active"].as<int>() != 0;
        std::uint32_t targetMaxEmp = currentPlan["max_employees"].as<std::uint32_t>();
        std::uint32_t targetMaxTbl = currentPlan["max_tables"].as<std::uint32_t>();
        std::uint32_t targetMaxMenu = currentPlan["max_menu_items"].as<std::uint32_t>();

        if (optionalPlanCode.has_value() && !optionalPlanCode->empty()) {
            const auto pRows = tx->execSqlSync(
                "SELECT plan_id, plan_code, billing_cycle, max_employees, max_tables, "
                "max_menu_items, is_active FROM plans WHERE plan_code = ? LIMIT 1",
                *optionalPlanCode);
            if (pRows.empty()) {
                tx.rollback();
                return {SubscriptionRepoStatus::PlanNotFound, std::nullopt,
                        "Subscription plan not found"};
            }
            targetPlanId = pRows[0]["plan_id"].as<std::uint64_t>();
            targetPlanCode = pRows[0]["plan_code"].as<std::string>();
            targetCycle = pRows[0]["billing_cycle"].as<std::string>();
            targetMaxEmp = pRows[0]["max_employees"].as<std::uint32_t>();
            targetMaxTbl = pRows[0]["max_tables"].as<std::uint32_t>();
            targetMaxMenu = pRows[0]["max_menu_items"].as<std::uint32_t>();
            targetPlanActive = pRows[0]["is_active"].as<int>() != 0;
        }

        if (!targetPlanActive) {
            tx.rollback();
            return {SubscriptionRepoStatus::PlanInactive, std::nullopt,
                    "Subscription plan is inactive"};
        }
        const int days = billingDurationDays(targetCycle);
        if (days <= 0) {
            tx.rollback();
            return {SubscriptionRepoStatus::FreePlanNoRenewal, std::nullopt,
                    "Free plan does not expire and cannot be renewed"};
        }

        const auto latestSubId = rows[0]["subscription_id"].as<std::uint64_t>();
        const bool samePlan = (targetPlanId == rows[0]["plan_id"].as<std::uint64_t>());
        if (!samePlan) {
            const auto currentUsage =
                countUsageInternal(tx.tx(), restaurantId, targetMaxEmp, targetMaxTbl, targetMaxMenu);
            if (currentUsage.employeesUsed > targetMaxEmp ||
                currentUsage.tablesUsed > targetMaxTbl ||
                currentUsage.menuItemsUsed > targetMaxMenu) {
                tx.rollback();
                return {SubscriptionRepoStatus::DowngradeUsageExceeded, std::nullopt,
                        "Current workspace usage exceeds target plan limits"};
            }
        }
        const bool futureEnd = rows[0]["future_end"].as<int>() != 0;
        const bool wasCurrent = !rows[0]["is_current"].isNull();

        std::uint64_t renewedId = latestSubId;
        if (samePlan && wasCurrent && futureEnd) {
            // Extend remaining active paid subscription
            tx->execSqlSync(
                "UPDATE subscriptions SET end_date = DATE_ADD(end_date, INTERVAL ? DAY) "
                "WHERE restaurant_id = ? AND subscription_id = ?",
                days, restaurantId, latestSubId);
        } else {
            // Deactivate any current active/trial row before creating the new ACTIVE cycle
            const auto activeRows = tx->execSqlSync(
                "SELECT subscription_id FROM subscriptions "
                "WHERE restaurant_id = ? AND is_current = 1 FOR UPDATE",
                restaurantId);
            for (const auto& ar : activeRows) {
                const std::string expSt = "EXPIRED";
                tx->execSqlSync(
                    "UPDATE subscriptions SET status = ? "
                    "WHERE restaurant_id = ? AND subscription_id = ?",
                    expSt, restaurantId, ar["subscription_id"].as<std::uint64_t>());
            }
            const std::string activeSt = "ACTIVE";
            const auto ins = tx->execSqlSync(
                "INSERT INTO subscriptions (restaurant_id, plan_id, status, start_date, end_date) "
                "VALUES (?, ?, ?, UTC_TIMESTAMP(3), DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? DAY))",
                restaurantId, targetPlanId, activeSt, days);
            renewedId = ins.insertId();
        }

        writeSubscriptionAudit(tx.tx(), restaurantId, actorUserId, "SUBSCRIPTION_RENEWED", renewedId,
                               "planCode", targetPlanCode);

        auto updated = buildSubscriptionRecordLocked(tx.tx(), restaurantId);
        tx.commit();
        return {SubscriptionRepoStatus::Ok, std::move(updated), ""};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

SubscriptionMutationRepoResult MySqlSubscriptionRepository::cancelPaidSubscription(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId) {
    TransactionScope tx(db());
    try {
        // Lock the current subscription, not the read-only global plans table.
        const auto rows = tx->execSqlSync(
            "SELECT subscription_id, plan_id FROM subscriptions "
            "WHERE restaurant_id = ? AND is_current = 1 "
            "AND (end_date IS NULL OR end_date > UTC_TIMESTAMP(3)) "
            "LIMIT 1 FOR UPDATE",
            restaurantId);
        if (rows.empty()) {
            tx.rollback();
            return {SubscriptionRepoStatus::AlreadyCancelledOrInactive, std::nullopt,
                    "No active paid subscription to cancel"};
        }

        const auto currentPlan = tx->execSqlSync(
            "SELECT plan_code, billing_cycle FROM plans WHERE plan_id = ? LIMIT 1",
            rows[0]["plan_id"].as<std::uint64_t>());
        if (currentPlan.empty() || currentPlan[0]["billing_cycle"].as<std::string>() == "FREE") {
            tx.rollback();
            return {SubscriptionRepoStatus::AlreadyCancelledOrInactive, std::nullopt,
                    "No active paid subscription to cancel"};
        }

        // Cancel-to-Free must enforce the same quotas as Switch-to-Free.
        // Check before mutating either the subscription or audit history.
        const auto freePlan = loadFreePlanDefaults(tx.tx());
        if (!freePlan.has_value()) {
            tx.rollback();
            return {SubscriptionRepoStatus::PlanNotFound, std::nullopt, "Free plan not found"};
        }
        if (!freePlan->isActive || freePlan->billingCycle != "FREE") {
            tx.rollback();
            return {SubscriptionRepoStatus::PlanInactive, std::nullopt,
                    "Free plan is unavailable"};
        }
        const auto currentUsage = countUsageInternal(tx.tx(), restaurantId, freePlan->maxEmployees,
                                                     freePlan->maxTables, freePlan->maxMenuItems);
        if (currentUsage.employeesUsed > freePlan->maxEmployees ||
            currentUsage.tablesUsed > freePlan->maxTables ||
            currentUsage.menuItemsUsed > freePlan->maxMenuItems) {
            tx.rollback();
            return {SubscriptionRepoStatus::DowngradeUsageExceeded, std::nullopt,
                    "Current workspace usage exceeds target plan limits (" +
                        std::to_string(currentUsage.employeesUsed) + "/" +
                        std::to_string(freePlan->maxEmployees) + " employees, " +
                        std::to_string(currentUsage.tablesUsed) + "/" +
                        std::to_string(freePlan->maxTables) + " tables, " +
                        std::to_string(currentUsage.menuItemsUsed) + "/" +
                        std::to_string(freePlan->maxMenuItems) + " menu items)"};
        }

        const auto subId = rows[0]["subscription_id"].as<std::uint64_t>();
        const std::string canc = "CANCELLED";
        tx->execSqlSync(
            "UPDATE subscriptions SET status = ? "
            "WHERE restaurant_id = ? AND subscription_id = ?",
            canc, restaurantId, subId);

        const std::string activeSt = "ACTIVE";
        tx->execSqlSync(
            "INSERT INTO subscriptions (restaurant_id, plan_id, status, start_date, end_date) "
            "VALUES (?, ?, ?, UTC_TIMESTAMP(3), NULL)",
            restaurantId, freePlan->planId, activeSt);

        writeSubscriptionAudit(tx.tx(), restaurantId, actorUserId, "SUBSCRIPTION_CANCELLED", subId,
                               "previousPlan", currentPlan[0]["plan_code"].as<std::string>());

        auto updated = buildSubscriptionRecordLocked(tx.tx(), restaurantId);
        tx.commit();
        return {SubscriptionRepoStatus::Ok, std::move(updated), ""};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
