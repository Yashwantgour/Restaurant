#include "repositories/RestaurantRepository.h"

#include <drogon/orm/Exception.h>

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::repositories {

namespace {

bool isDuplicateKeyException(const drogon::orm::DrogonDbException& ex) {
    if (const auto* sqlErr = dynamic_cast<const drogon::orm::SqlError*>(&ex.base())) {
        if (sqlErr->errcode() == 1062) {
            return true;
        }
    }
    std::string msg = ex.base().what();
    std::transform(msg.begin(), msg.end(), msg.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return msg.find("duplicate entry") != std::string::npos;
}

models::RestaurantSummary mapRestaurantRow(const drogon::orm::Row& row) {
    models::RestaurantSummary item;
    item.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    item.restaurantName = row["restaurant_name"].as<std::string>();
    item.slug = row["slug"].as<std::string>();
    item.restaurantType = row["restaurant_type"].as<std::string>();
    if (!row["address"].isNull()) {
        item.address = row["address"].as<std::string>();
    }
    if (!row["phone"].isNull()) {
        item.phone = row["phone"].as<std::string>();
    }
    if (!row["email"].isNull()) {
        item.email = row["email"].as<std::string>();
    }
    if (!row["logo_url"].isNull()) {
        item.logoUrl = row["logo_url"].as<std::string>();
    }
    item.timezone = row["timezone"].as<std::string>();
    item.currency = row["currency"].as<std::string>();
    item.taxRatePercent = row["tax_rate_percent"].as<std::string>();
    if (!row["business_hours_json"].isNull()) {
        item.businessHoursJson = row["business_hours_json"].as<std::string>();
    }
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

std::optional<models::RestaurantSummary> fetchProfile(
    const drogon::orm::DbClientPtr& client,
    const middleware::TenantContext& ctx) {
    const auto rows = client->execSqlSync(
        "SELECT r.restaurant_id, r.restaurant_name, r.slug, r.restaurant_type, "
        "r.address, r.phone, r.email, r.logo_url, r.timezone, r.currency, "
        "CAST(r.tax_rate_percent AS CHAR) AS tax_rate_percent, "
        "CAST(r.business_hours_json AS CHAR) AS business_hours_json, "
        "r.status, rm.role, rm.status AS membership_status, "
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
    return mapRestaurantRow(rows[0]);
}

std::vector<models::RestaurantSettingItem> fetchSettings(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId) {
    const auto rows = client->execSqlSync(
        "SELECT setting_key, setting_value, "
        "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM restaurant_settings "
        "WHERE restaurant_id = ? "
        "ORDER BY setting_key ASC",
        restaurantId);

    std::vector<models::RestaurantSettingItem> out;
    out.reserve(rows.size());
    for (const auto& row : rows) {
        models::RestaurantSettingItem item;
        item.key = row["setting_key"].as<std::string>();
        item.value = row["setting_value"].as<std::string>();
        item.updatedAt = row["updated_at"].as<std::string>();
        out.push_back(std::move(item));
    }
    return out;
}

}  // namespace

MySqlRestaurantRepository::MySqlRestaurantRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument(
            "MySqlRestaurantRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlRestaurantRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::optional<models::RestaurantSummary> MySqlRestaurantRepository::getProfile(
    const middleware::TenantContext& ctx) {
    return fetchProfile(db(), ctx);
}

UpdateProfileResult MySqlRestaurantRepository::updateProfile(
    const middleware::TenantContext& ctx,
    const models::RestaurantProfilePatch& patch) {
    TransactionScope tx(db());
    try {
        const auto currentOpt = fetchProfile(tx.tx(), ctx);
        if (!currentOpt.has_value()) {
            tx.rollback();
            return {UpdateProfileStatus::NotFound, std::nullopt};
        }

        const auto& current = *currentOpt;
        const std::string nextName = patch.restaurantName.value_or(current.restaurantName);
        const std::string nextSlug = patch.slug.value_or(current.slug);
        const std::string nextType = patch.restaurantType.value_or(current.restaurantType);
        const std::string nextTimezone = patch.timezone.value_or(current.timezone);
        const std::string nextCurrency = patch.currency.value_or(current.currency);
        const std::string nextTaxRate = patch.taxRatePercent.value_or(current.taxRatePercent);

        const auto nextAddress = patch.address.has_value() ? patch.address : current.address;
        const auto nextPhone = patch.phone.has_value() ? patch.phone : current.phone;
        const auto nextEmail = patch.email.has_value() ? patch.email : current.email;
        const auto nextLogo = patch.logoUrl.has_value() ? patch.logoUrl : current.logoUrl;
        const auto nextHours =
            patch.businessHoursJson.has_value() ? patch.businessHoursJson : current.businessHoursJson;

        const std::string addrVal = nextAddress.value_or("");
        const std::string phoneVal = nextPhone.value_or("");
        const std::string emailVal = nextEmail.value_or("");
        const std::string logoVal = nextLogo.value_or("");
        const std::string hoursVal = nextHours.value_or("{}");

        tx->execSqlSync(
            "UPDATE restaurants "
            "SET restaurant_name = ?, slug = ?, restaurant_type = ?, "
            "    address = ?, phone = ?, email = ?, logo_url = ?, "
            "    timezone = ?, currency = ?, tax_rate_percent = ?, "
            "    business_hours_json = ? "
            "WHERE restaurant_id = ?",
            nextName,
            nextSlug,
            nextType,
            addrVal,
            phoneVal,
            emailVal,
            logoVal,
            nextTimezone,
            nextCurrency,
            nextTaxRate,
            hoursVal,
            ctx.restaurantId);

        // Preserve SQL NULLs for explicitly unset optional fields when empty
        if (!nextAddress.has_value()) {
            tx->execSqlSync("UPDATE restaurants SET address = NULL WHERE restaurant_id = ?",
                            ctx.restaurantId);
        }
        if (!nextPhone.has_value()) {
            tx->execSqlSync("UPDATE restaurants SET phone = NULL WHERE restaurant_id = ?",
                            ctx.restaurantId);
        }
        if (!nextEmail.has_value()) {
            tx->execSqlSync("UPDATE restaurants SET email = NULL WHERE restaurant_id = ?",
                            ctx.restaurantId);
        }
        if (!nextLogo.has_value()) {
            tx->execSqlSync("UPDATE restaurants SET logo_url = NULL WHERE restaurant_id = ?",
                            ctx.restaurantId);
        }
        if (!nextHours.has_value()) {
            tx->execSqlSync(
                "UPDATE restaurants SET business_hours_json = NULL WHERE restaurant_id = ?",
                ctx.restaurantId);
        }

        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id) "
            "VALUES (?, ?, 'RESTAURANT_PROFILE_UPDATED', 'restaurant', ?)",
            ctx.restaurantId, ctx.userId, std::to_string(ctx.restaurantId));

        const auto updated = fetchProfile(tx.tx(), ctx);
        tx.commit();
        return {UpdateProfileStatus::Updated, updated};
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx.rollback();
        if (isDuplicateKeyException(ex)) {
            return {UpdateProfileStatus::DuplicateSlug, std::nullopt};
        }
        throw;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

std::vector<models::RestaurantSettingItem> MySqlRestaurantRepository::getSettings(
    const middleware::TenantContext& ctx) {
    return fetchSettings(db(), ctx.restaurantId);
}

std::vector<models::RestaurantSettingItem> MySqlRestaurantRepository::upsertSettings(
    const middleware::TenantContext& ctx,
    const std::vector<std::pair<std::string, std::string>>& items,
    bool replaceAll) {
    TransactionScope tx(db());
    try {
        if (replaceAll) {
            tx->execSqlSync("DELETE FROM restaurant_settings WHERE restaurant_id = ?",
                            ctx.restaurantId);
        }

        for (const auto& [key, val] : items) {
            tx->execSqlSync(
                "INSERT INTO restaurant_settings (restaurant_id, setting_key, setting_value) "
                "VALUES (?, ?, ?) "
                "ON DUPLICATE KEY UPDATE setting_value = VALUES(setting_value)",
                ctx.restaurantId, key, val);
        }

        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, 'RESTAURANT_SETTINGS_UPDATED', 'restaurant_settings', ?, "
            "JSON_OBJECT('replaceAll', ?, 'keyCount', ?))",
            ctx.restaurantId, ctx.userId, std::to_string(ctx.restaurantId),
            replaceAll ? 1 : 0, static_cast<std::uint64_t>(items.size()));

        auto out = fetchSettings(tx.tx(), ctx.restaurantId);
        tx.commit();
        return out;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
