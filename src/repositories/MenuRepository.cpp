#include "repositories/MenuRepository.h"

#include <drogon/orm/Exception.h>
#include <json/json.h>

#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace restaurant::repositories {
namespace {

bool isDuplicateKey(const drogon::orm::SqlError& ex) {
    if (ex.errcode() == 1062) {
        return true;
    }
    const std::string msg(ex.what());
    return msg.find("Duplicate entry") != std::string::npos ||
           msg.find("1062") != std::string::npos;
}

bool isForeignKeyRestrict(const drogon::orm::SqlError& ex) {
    if (ex.errcode() == 1451) {
        return true;
    }
    const std::string msg(ex.what());
    return msg.find("foreign key constraint fails") != std::string::npos ||
           msg.find("1451") != std::string::npos;
}

std::string serializeDetail(const std::string& key, const std::string& val) {
    Json::Value obj;
    obj[key] = val;
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, obj);
}

void writeMenuAudit(const drogon::orm::DbClientPtr& tx,
                    std::uint64_t restaurantId,
                    std::uint64_t actorUserId,
                    const std::string& action,
                    const std::string& entityType,
                    std::uint64_t entityId,
                    const std::string& metadataJson) {
    const std::string entityIdStr = std::to_string(entityId);
    tx->execSqlSync(
        "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, "
        "entity_type, entity_id, metadata_json) "
        "VALUES (?, ?, ?, ?, ?, ?)",
        restaurantId, actorUserId, action, entityType, entityIdStr, metadataJson);
}

models::MenuCategoryRecord mapCategoryRow(const drogon::orm::Row& row) {
    models::MenuCategoryRecord cat;
    cat.categoryId = row["category_id"].as<std::uint64_t>();
    cat.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    cat.name = row["name"].as<std::string>();
    cat.displayOrder = row["display_order"].as<int>();
    cat.isActive = row["is_active"].as<int>() != 0;
    cat.createdAt = row["created_at"].as<std::string>();
    cat.updatedAt = row["updated_at"].as<std::string>();
    return cat;
}

std::optional<models::MenuCategoryRecord> fetchCategoryById(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t categoryId) {
    const auto rows = client->execSqlSync(
        "SELECT category_id, restaurant_id, name, display_order, is_active, "
        "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM menu_categories "
        "WHERE restaurant_id = ? AND category_id = ? LIMIT 1",
        restaurantId, categoryId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapCategoryRow(rows[0]);
}

models::ItemVariantRecord mapVariantRow(const drogon::orm::Row& row) {
    models::ItemVariantRecord v;
    v.variantId = row["variant_id"].as<std::uint64_t>();
    v.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    v.itemId = row["item_id"].as<std::uint64_t>();
    v.name = row["name"].as<std::string>();
    v.priceDelta = row["price_delta"].as<std::string>();
    v.isActive = row["is_active"].as<int>() != 0;
    return v;
}

std::optional<models::ItemVariantRecord> fetchVariantById(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t itemId,
    std::uint64_t variantId) {
    const auto rows = client->execSqlSync(
        "SELECT variant_id, restaurant_id, item_id, name, "
        "CAST(price_delta AS CHAR) AS price_delta, is_active "
        "FROM item_variants "
        "WHERE restaurant_id = ? AND item_id = ? AND variant_id = ? LIMIT 1",
        restaurantId, itemId, variantId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapVariantRow(rows[0]);
}

models::AddOnRecord mapAddOnRow(const drogon::orm::Row& row) {
    models::AddOnRecord a;
    a.addonId = row["addon_id"].as<std::uint64_t>();
    a.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    a.name = row["name"].as<std::string>();
    a.price = row["price"].as<std::string>();
    a.isActive = row["is_active"].as<int>() != 0;
    return a;
}

std::optional<models::AddOnRecord> fetchAddOnById(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t addonId) {
    const auto rows = client->execSqlSync(
        "SELECT addon_id, restaurant_id, name, CAST(price AS CHAR) AS price, is_active "
        "FROM add_ons WHERE restaurant_id = ? AND addon_id = ? LIMIT 1",
        restaurantId, addonId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapAddOnRow(rows[0]);
}

models::MenuItemRecord mapItemRow(const drogon::orm::Row& row) {
    models::MenuItemRecord item;
    item.itemId = row["item_id"].as<std::uint64_t>();
    item.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    item.categoryId = row["category_id"].as<std::uint64_t>();
    item.categoryName = row["category_name"].as<std::string>();
    item.name = row["name"].as<std::string>();
    if (!row["description"].isNull()) {
        item.description = row["description"].as<std::string>();
    }
    item.price = row["price"].as<std::string>();
    if (!row["image_url"].isNull()) {
        item.imageUrl = row["image_url"].as<std::string>();
    }
    item.availabilityStatus = row["availability_status"].as<std::string>();
    item.dietaryLabel = row["dietary_label"].as<std::string>();
    item.createdAt = row["created_at"].as<std::string>();
    item.updatedAt = row["updated_at"].as<std::string>();
    return item;
}

void attachVariantsAndAddOns(const drogon::orm::DbClientPtr& client,
                             std::uint64_t restaurantId,
                             std::vector<models::MenuItemRecord>& items) {
    if (items.empty()) {
        return;
    }

    std::unordered_map<std::uint64_t, std::size_t> indexById;
    indexById.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        indexById[items[i].itemId] = i;
    }

    const auto varRows = client->execSqlSync(
        "SELECT variant_id, restaurant_id, item_id, name, "
        "CAST(price_delta AS CHAR) AS price_delta, is_active "
        "FROM item_variants "
        "WHERE restaurant_id = ? "
        "ORDER BY item_id ASC, variant_id ASC",
        restaurantId);
    for (const auto& r : varRows) {
        const auto itemId = r["item_id"].as<std::uint64_t>();
        const auto it = indexById.find(itemId);
        if (it != indexById.end()) {
            items[it->second].variants.push_back(mapVariantRow(r));
        }
    }

    const auto addonRows = client->execSqlSync(
        "SELECT ia.item_id, ao.addon_id, ao.restaurant_id, ao.name, "
        "CAST(ao.price AS CHAR) AS price, ao.is_active "
        "FROM item_addons ia "
        "INNER JOIN add_ons ao ON ao.restaurant_id = ia.restaurant_id AND ao.addon_id = ia.addon_id "
        "WHERE ia.restaurant_id = ? "
        "ORDER BY ia.item_id ASC, ao.name ASC",
        restaurantId);
    for (const auto& r : addonRows) {
        const auto itemId = r["item_id"].as<std::uint64_t>();
        const auto it = indexById.find(itemId);
        if (it != indexById.end()) {
            items[it->second].addOns.push_back(mapAddOnRow(r));
        }
    }
}

std::optional<models::MenuItemRecord> fetchItemById(const drogon::orm::DbClientPtr& client,
                                                    std::uint64_t restaurantId,
                                                    std::uint64_t itemId) {
    const auto rows = client->execSqlSync(
        "SELECT mi.item_id, mi.restaurant_id, mi.category_id, mc.name AS category_name, "
        "mi.name, mi.description, CAST(mi.price AS CHAR) AS price, mi.image_url, "
        "mi.availability_status, mi.dietary_label, "
        "DATE_FORMAT(mi.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(mi.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM menu_items mi "
        "INNER JOIN menu_categories mc ON mc.restaurant_id = mi.restaurant_id AND mc.category_id = mi.category_id "
        "WHERE mi.restaurant_id = ? AND mi.item_id = ? LIMIT 1",
        restaurantId, itemId);
    if (rows.empty()) {
        return std::nullopt;
    }
    std::vector<models::MenuItemRecord> one;
    one.push_back(mapItemRow(rows[0]));
    attachVariantsAndAddOns(client, restaurantId, one);
    return one.front();
}

std::uint32_t loadPlanMaxMenuItems(const drogon::orm::DbClientPtr& tx,
                                     std::uint64_t restaurantId) {
    const auto rows = tx->execSqlSync(
        "SELECT COALESCE(p.max_menu_items, 50) AS max_menu_items "
        "FROM subscriptions s "
        "INNER JOIN plans p ON p.plan_id = s.plan_id "
        "WHERE s.restaurant_id = ? AND s.is_current = 1 "
        "AND (s.end_date IS NULL OR s.end_date > UTC_TIMESTAMP(3)) LIMIT 1",
        restaurantId);
    if (rows.empty()) {
        return 50U;
    }
    return rows[0]["max_menu_items"].as<std::uint32_t>();
}

}  // namespace

MySqlMenuRepository::MySqlMenuRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlMenuRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlMenuRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::vector<models::MenuCategoryRecord> MySqlMenuRepository::listCategories(
    std::uint64_t restaurantId) {
    const auto rows = db()->execSqlSync(
        "SELECT category_id, restaurant_id, name, display_order, is_active, "
        "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM menu_categories "
        "WHERE restaurant_id = ? "
        "ORDER BY display_order ASC, category_id ASC",
        restaurantId);
    std::vector<models::MenuCategoryRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapCategoryRow(r));
    }
    return out;
}

MenuRepoResult<models::MenuCategoryRecord> MySqlMenuRepository::createCategory(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const models::CreateCategoryInput& input) {
    auto tx = db()->newTransaction();
    try {
        const int activeInt = input.isActive ? 1 : 0;
        const auto res = tx->execSqlSync(
            "INSERT INTO menu_categories (restaurant_id, name, display_order, is_active) "
            "VALUES (?, ?, ?, ?)",
            restaurantId, input.name, input.displayOrder, activeInt);
        const std::uint64_t categoryId = res.insertId();
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_CATEGORY_CREATED",
                       "menu_categories", categoryId, serializeDetail("name", input.name));
        auto created = fetchCategoryById(tx, restaurantId, categoryId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(created), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isDuplicateKey(ex)) {
            return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuRepoResult<models::MenuCategoryRecord> MySqlMenuRepository::updateCategory(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t categoryId,
    const models::UpdateCategoryInput& patch) {
    auto tx = db()->newTransaction();
    try {
        const auto currentOpt = fetchCategoryById(tx, restaurantId, categoryId);
        if (!currentOpt.has_value()) {
            tx->rollback();
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        const std::string nextName = patch.name.value_or(currentOpt->name);
        const int nextOrder = patch.displayOrder.value_or(currentOpt->displayOrder);
        const int nextActive = patch.isActive.value_or(currentOpt->isActive) ? 1 : 0;

        tx->execSqlSync(
            "UPDATE menu_categories "
            "SET name = ?, display_order = ?, is_active = ? "
            "WHERE restaurant_id = ? AND category_id = ?",
            nextName, nextOrder, nextActive, restaurantId, categoryId);
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_CATEGORY_UPDATED",
                       "menu_categories", categoryId, serializeDetail("name", nextName));
        auto updated = fetchCategoryById(tx, restaurantId, categoryId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(updated), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isDuplicateKey(ex)) {
            return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuStatusResult MySqlMenuRepository::deleteCategory(std::uint64_t restaurantId,
                                                     std::uint64_t actorUserId,
                                                     std::uint64_t categoryId) {
    auto tx = db()->newTransaction();
    try {
        const auto res = tx->execSqlSync(
            "DELETE FROM menu_categories WHERE restaurant_id = ? AND category_id = ?",
            restaurantId, categoryId);
        if (res.affectedRows() == 0) {
            tx->rollback();
            return {MenuRepoStatus::NotFound};
        }
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_CATEGORY_DELETED",
                       "menu_categories", categoryId, "{}");
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isForeignKeyRestrict(ex)) {
            return {MenuRepoStatus::Conflict};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

std::vector<models::MenuItemRecord> MySqlMenuRepository::listItems(
    std::uint64_t restaurantId,
    std::optional<std::uint64_t> categoryId,
    const std::optional<std::string>& availabilityStatus,
    const std::optional<std::string>& dietaryLabel) {
    const auto client = db();
    const std::uint64_t catFilter = categoryId.value_or(0);
    const std::string availFilter = availabilityStatus.value_or("");
    const std::string dietFilter = dietaryLabel.value_or("");

    const auto rows = client->execSqlSync(
        "SELECT mi.item_id, mi.restaurant_id, mi.category_id, mc.name AS category_name, "
        "mi.name, mi.description, CAST(mi.price AS CHAR) AS price, mi.image_url, "
        "mi.availability_status, mi.dietary_label, "
        "DATE_FORMAT(mi.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(mi.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM menu_items mi "
        "INNER JOIN menu_categories mc ON mc.restaurant_id = mi.restaurant_id AND mc.category_id = mi.category_id "
        "WHERE mi.restaurant_id = ? "
        "  AND (? = 0 OR mi.category_id = ?) "
        "  AND (? = '' OR mi.availability_status = ?) "
        "  AND (? = '' OR mi.dietary_label = ?) "
        "ORDER BY mc.display_order ASC, mi.item_id ASC",
        restaurantId, catFilter, catFilter, availFilter, availFilter, dietFilter, dietFilter);

    std::vector<models::MenuItemRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapItemRow(r));
    }
    attachVariantsAndAddOns(client, restaurantId, out);
    return out;
}

std::optional<models::MenuItemRecord> MySqlMenuRepository::findItemById(
    std::uint64_t restaurantId,
    std::uint64_t itemId) {
    return fetchItemById(db(), restaurantId, itemId);
}

MenuRepoResult<models::MenuItemRecord> MySqlMenuRepository::createItem(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const models::CreateMenuItemInput& input) {
    auto tx = db()->newTransaction();
    try {
        const auto maxItems = loadPlanMaxMenuItems(tx, restaurantId);
        const auto lockedItems = tx->execSqlSync(
            "SELECT item_id FROM menu_items WHERE restaurant_id = ? FOR UPDATE",
            restaurantId);
        if (lockedItems.size() >= maxItems) {
            tx->rollback();
            return {MenuRepoStatus::PlanLimitReached, std::nullopt, maxItems};
        }

        if (!fetchCategoryById(tx, restaurantId, input.categoryId).has_value()) {
            tx->rollback();
            return {MenuRepoStatus::CategoryNotFound, std::nullopt, 0};
        }

        const std::string descVal = input.description.value_or("");
        const std::string imgVal = input.imageUrl.value_or("");

        const auto res = tx->execSqlSync(
            "INSERT INTO menu_items (restaurant_id, category_id, name, description, price, "
            "image_url, availability_status, dietary_label) "
            "VALUES (?, ?, ?, NULLIF(?, ''), ?, NULLIF(?, ''), ?, ?)",
            restaurantId, input.categoryId, input.name, descVal, input.price,
            imgVal, input.availabilityStatus, input.dietaryLabel);
        const std::uint64_t itemId = res.insertId();
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ITEM_CREATED",
                       "menu_items", itemId, serializeDetail("name", input.name));
        auto created = fetchItemById(tx, restaurantId, itemId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(created), 0};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuRepoResult<models::MenuItemRecord> MySqlMenuRepository::updateItem(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t itemId,
    const models::UpdateMenuItemInput& patch) {
    auto tx = db()->newTransaction();
    try {
        const auto currentOpt = fetchItemById(tx, restaurantId, itemId);
        if (!currentOpt.has_value()) {
            tx->rollback();
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }

        const std::uint64_t nextCatId = patch.categoryId.value_or(currentOpt->categoryId);
        if (nextCatId != currentOpt->categoryId &&
            !fetchCategoryById(tx, restaurantId, nextCatId).has_value()) {
            tx->rollback();
            return {MenuRepoStatus::CategoryNotFound, std::nullopt, 0};
        }

        const std::string nextName = patch.name.value_or(currentOpt->name);
        const std::string nextDesc = patch.description.has_value()
                                         ? *patch.description
                                         : currentOpt->description.value_or("");
        const std::string nextPrice = patch.price.value_or(currentOpt->price);
        const std::string nextImg = patch.imageUrl.has_value()
                                        ? *patch.imageUrl
                                        : currentOpt->imageUrl.value_or("");
        const std::string nextAvail =
            patch.availabilityStatus.value_or(currentOpt->availabilityStatus);
        const std::string nextDiet = patch.dietaryLabel.value_or(currentOpt->dietaryLabel);

        tx->execSqlSync(
            "UPDATE menu_items "
            "SET category_id = ?, name = ?, description = NULLIF(?, ''), price = ?, "
            "    image_url = NULLIF(?, ''), availability_status = ?, dietary_label = ? "
            "WHERE restaurant_id = ? AND item_id = ?",
            nextCatId, nextName, nextDesc, nextPrice, nextImg, nextAvail, nextDiet,
            restaurantId, itemId);

        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ITEM_UPDATED",
                       "menu_items", itemId, serializeDetail("name", nextName));
        auto updated = fetchItemById(tx, restaurantId, itemId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(updated), 0};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuRepoResult<models::MenuItemRecord> MySqlMenuRepository::updateItemAvailability(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t itemId,
    const std::string& availabilityStatus) {
    auto tx = db()->newTransaction();
    try {
        const auto res = tx->execSqlSync(
            "UPDATE menu_items SET availability_status = ? "
            "WHERE restaurant_id = ? AND item_id = ?",
            availabilityStatus, restaurantId, itemId);
        if (res.affectedRows() == 0) {
            // Distinguish unchanged status from missing item
            if (!fetchItemById(tx, restaurantId, itemId).has_value()) {
                tx->rollback();
                return {MenuRepoStatus::NotFound, std::nullopt, 0};
            }
        }
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ITEM_AVAILABILITY_UPDATED",
                       "menu_items", itemId,
                       serializeDetail("availabilityStatus", availabilityStatus));
        auto updated = fetchItemById(tx, restaurantId, itemId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(updated), 0};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuStatusResult MySqlMenuRepository::deleteItem(std::uint64_t restaurantId,
                                                 std::uint64_t actorUserId,
                                                 std::uint64_t itemId) {
    auto tx = db()->newTransaction();
    try {
        const auto res = tx->execSqlSync(
            "DELETE FROM menu_items WHERE restaurant_id = ? AND item_id = ?",
            restaurantId, itemId);
        if (res.affectedRows() == 0) {
            tx->rollback();
            return {MenuRepoStatus::NotFound};
        }
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ITEM_DELETED",
                       "menu_items", itemId, "{}");
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isForeignKeyRestrict(ex)) {
            return {MenuRepoStatus::Conflict};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuRepoResult<models::ItemVariantRecord> MySqlMenuRepository::createVariant(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t itemId,
    const models::CreateVariantInput& input) {
    auto tx = db()->newTransaction();
    try {
        if (!fetchItemById(tx, restaurantId, itemId).has_value()) {
            tx->rollback();
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        const int activeInt = input.isActive ? 1 : 0;
        const auto res = tx->execSqlSync(
            "INSERT INTO item_variants (restaurant_id, item_id, name, price_delta, is_active) "
            "VALUES (?, ?, ?, ?, ?)",
            restaurantId, itemId, input.name, input.priceDelta, activeInt);
        const std::uint64_t variantId = res.insertId();
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_VARIANT_CREATED",
                       "item_variants", variantId, serializeDetail("name", input.name));
        auto created = fetchVariantById(tx, restaurantId, itemId, variantId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(created), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isDuplicateKey(ex)) {
            return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuRepoResult<models::ItemVariantRecord> MySqlMenuRepository::updateVariant(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t itemId,
    std::uint64_t variantId,
    const models::UpdateVariantInput& patch) {
    auto tx = db()->newTransaction();
    try {
        const auto cur = fetchVariantById(tx, restaurantId, itemId, variantId);
        if (!cur.has_value()) {
            tx->rollback();
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        const std::string nextName = patch.name.value_or(cur->name);
        const std::string nextDelta = patch.priceDelta.value_or(cur->priceDelta);
        const int nextActive = patch.isActive.value_or(cur->isActive) ? 1 : 0;

        tx->execSqlSync(
            "UPDATE item_variants SET name = ?, price_delta = ?, is_active = ? "
            "WHERE restaurant_id = ? AND item_id = ? AND variant_id = ?",
            nextName, nextDelta, nextActive, restaurantId, itemId, variantId);
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_VARIANT_UPDATED",
                       "item_variants", variantId, serializeDetail("name", nextName));
        auto updated = fetchVariantById(tx, restaurantId, itemId, variantId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(updated), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isDuplicateKey(ex)) {
            return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuStatusResult MySqlMenuRepository::deleteVariant(std::uint64_t restaurantId,
                                                    std::uint64_t actorUserId,
                                                    std::uint64_t itemId,
                                                    std::uint64_t variantId) {
    auto tx = db()->newTransaction();
    try {
        const auto res = tx->execSqlSync(
            "DELETE FROM item_variants "
            "WHERE restaurant_id = ? AND item_id = ? AND variant_id = ?",
            restaurantId, itemId, variantId);
        if (res.affectedRows() == 0) {
            tx->rollback();
            return {MenuRepoStatus::NotFound};
        }
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_VARIANT_DELETED",
                       "item_variants", variantId, "{}");
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isForeignKeyRestrict(ex)) {
            return {MenuRepoStatus::Conflict};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

std::vector<models::AddOnRecord> MySqlMenuRepository::listAddOns(std::uint64_t restaurantId) {
    const auto rows = db()->execSqlSync(
        "SELECT addon_id, restaurant_id, name, CAST(price AS CHAR) AS price, is_active "
        "FROM add_ons WHERE restaurant_id = ? ORDER BY name ASC, addon_id ASC",
        restaurantId);
    std::vector<models::AddOnRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapAddOnRow(r));
    }
    return out;
}

MenuRepoResult<models::AddOnRecord> MySqlMenuRepository::createAddOn(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const models::CreateAddOnInput& input) {
    auto tx = db()->newTransaction();
    try {
        const int activeInt = input.isActive ? 1 : 0;
        const auto res = tx->execSqlSync(
            "INSERT INTO add_ons (restaurant_id, name, price, is_active) "
            "VALUES (?, ?, ?, ?)",
            restaurantId, input.name, input.price, activeInt);
        const std::uint64_t addonId = res.insertId();
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ADDON_CREATED",
                       "add_ons", addonId, serializeDetail("name", input.name));
        auto created = fetchAddOnById(tx, restaurantId, addonId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(created), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isDuplicateKey(ex)) {
            return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuRepoResult<models::AddOnRecord> MySqlMenuRepository::updateAddOn(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t addonId,
    const models::UpdateAddOnInput& patch) {
    auto tx = db()->newTransaction();
    try {
        const auto cur = fetchAddOnById(tx, restaurantId, addonId);
        if (!cur.has_value()) {
            tx->rollback();
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        const std::string nextName = patch.name.value_or(cur->name);
        const std::string nextPrice = patch.price.value_or(cur->price);
        const int nextActive = patch.isActive.value_or(cur->isActive) ? 1 : 0;

        tx->execSqlSync(
            "UPDATE add_ons SET name = ?, price = ?, is_active = ? "
            "WHERE restaurant_id = ? AND addon_id = ?",
            nextName, nextPrice, nextActive, restaurantId, addonId);
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ADDON_UPDATED",
                       "add_ons", addonId, serializeDetail("name", nextName));
        auto updated = fetchAddOnById(tx, restaurantId, addonId);
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok, std::move(updated), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isDuplicateKey(ex)) {
            return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuStatusResult MySqlMenuRepository::deleteAddOn(std::uint64_t restaurantId,
                                                  std::uint64_t actorUserId,
                                                  std::uint64_t addonId) {
    auto tx = db()->newTransaction();
    try {
        const auto res = tx->execSqlSync(
            "DELETE FROM add_ons WHERE restaurant_id = ? AND addon_id = ?",
            restaurantId, addonId);
        if (res.affectedRows() == 0) {
            tx->rollback();
            return {MenuRepoStatus::NotFound};
        }
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ADDON_DELETED",
                       "add_ons", addonId, "{}");
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok};
    } catch (const drogon::orm::SqlError& ex) {
        tx->rollback();
        if (isForeignKeyRestrict(ex)) {
            return {MenuRepoStatus::Conflict};
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuStatusResult MySqlMenuRepository::attachAddOnToItem(std::uint64_t restaurantId,
                                                          std::uint64_t actorUserId,
                                                          std::uint64_t itemId,
                                                          std::uint64_t addonId) {
    auto tx = db()->newTransaction();
    try {
        if (!fetchItemById(tx, restaurantId, itemId).has_value() ||
            !fetchAddOnById(tx, restaurantId, addonId).has_value()) {
            tx->rollback();
            return {MenuRepoStatus::NotFound};
        }
        tx->execSqlSync(
            "INSERT IGNORE INTO item_addons (restaurant_id, item_id, addon_id) "
            "VALUES (?, ?, ?)",
            restaurantId, itemId, addonId);
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ITEM_ADDON_ATTACHED",
                       "item_addons", itemId,
                       serializeDetail("addonId", std::to_string(addonId)));
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

MenuStatusResult MySqlMenuRepository::detachAddOnFromItem(std::uint64_t restaurantId,
                                                            std::uint64_t actorUserId,
                                                            std::uint64_t itemId,
                                                            std::uint64_t addonId) {
    auto tx = db()->newTransaction();
    try {
        const auto res = tx->execSqlSync(
            "DELETE FROM item_addons "
            "WHERE restaurant_id = ? AND item_id = ? AND addon_id = ?",
            restaurantId, itemId, addonId);
        if (res.affectedRows() == 0) {
            tx->rollback();
            return {MenuRepoStatus::NotFound};
        }
        writeMenuAudit(tx, restaurantId, actorUserId, "MENU_ITEM_ADDON_DETACHED",
                       "item_addons", itemId,
                       serializeDetail("addonId", std::to_string(addonId)));
        tx->execSqlSync("COMMIT");
        return {MenuRepoStatus::Ok};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
