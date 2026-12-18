#include "repositories/InventoryRepository.h"

#include "repositories/OrderSqlHelper.h"

#include <drogon/orm/Exception.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace restaurant::repositories {
namespace {

models::IngredientRecord mapIngredientRow(const drogon::orm::Row& r) {
    models::IngredientRecord rec;
    rec.ingredientId = r["ingredient_id"].as<std::uint64_t>();
    rec.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    rec.name = r["name"].as<std::string>();
    if (!r["category"].isNull()) {
        rec.category = r["category"].as<std::string>();
    }
    rec.unit = r["unit"].as<std::string>();
    rec.currentQuantity = r["current_quantity"].as<std::string>();
    rec.lowStockThreshold = r["low_stock_threshold"].as<std::string>();
    rec.isLowStock =
        order_sql::decimalToMilli(rec.currentQuantity) <=
        order_sql::decimalToMilli(rec.lowStockThreshold);
    rec.isActive = r["is_active"].as<int>() != 0;
    rec.createdAt = r["created_at"].as<std::string>();
    rec.updatedAt = r["updated_at"].as<std::string>();
    return rec;
}

models::InventoryTransactionRecord mapTxRow(const drogon::orm::Row& r) {
    models::InventoryTransactionRecord txRec;
    txRec.transactionId = r["transaction_id"].as<std::uint64_t>();
    txRec.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    txRec.ingredientId = r["ingredient_id"].as<std::uint64_t>();
    txRec.ingredientName = r["ingredient_name"].as<std::string>();
    txRec.unit = r["unit"].as<std::string>();
    txRec.transactionType = r["transaction_type"].as<std::string>();
    txRec.quantityDelta = r["quantity_delta"].as<std::string>();
    if (!r["reference_type"].isNull()) {
        txRec.referenceType = r["reference_type"].as<std::string>();
    }
    if (!r["reference_id"].isNull()) {
        txRec.referenceId = r["reference_id"].as<std::uint64_t>();
    }
    if (!r["notes"].isNull()) {
        txRec.notes = r["notes"].as<std::string>();
    }
    if (!r["created_by_user_id"].isNull()) {
        txRec.createdByUserId = r["created_by_user_id"].as<std::uint64_t>();
    }
    txRec.createdAt = r["created_at"].as<std::string>();
    return txRec;
}

models::SupplierRecord mapSupplierRow(const drogon::orm::Row& r) {
    models::SupplierRecord s;
    s.supplierId = r["supplier_id"].as<std::uint64_t>();
    s.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    s.name = r["name"].as<std::string>();
    if (!r["phone"].isNull()) {
        s.phone = r["phone"].as<std::string>();
    }
    if (!r["email"].isNull()) {
        s.email = r["email"].as<std::string>();
    }
    if (!r["address"].isNull()) {
        s.address = r["address"].as<std::string>();
    }
    s.createdAt = r["created_at"].as<std::string>();
    return s;
}

std::optional<models::IngredientRecord> fetchIngredientByIdInternal(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t ingredientId) {
    const auto rows = client->execSqlSync(
        "SELECT ingredient_id, restaurant_id, name, category, unit, "
        "CAST(current_quantity AS CHAR) AS current_quantity, "
        "CAST(low_stock_threshold AS CHAR) AS low_stock_threshold, "
        "is_active, "
        "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM ingredients WHERE restaurant_id = ? AND ingredient_id = ? LIMIT 1",
        restaurantId, ingredientId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapIngredientRow(rows[0]);
}

std::optional<models::InventoryTransactionRecord> fetchTxByIdInternal(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t transactionId) {
    const auto rows = client->execSqlSync(
        "SELECT it.transaction_id, it.restaurant_id, it.ingredient_id, "
        "ing.name AS ingredient_name, ing.unit, it.transaction_type, "
        "CAST(it.quantity_delta AS CHAR) AS quantity_delta, "
        "it.reference_type, it.reference_id, it.notes, it.created_by_user_id, "
        "DATE_FORMAT(it.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
        "FROM inventory_transactions it "
        "INNER JOIN ingredients ing "
        "  ON ing.restaurant_id = it.restaurant_id AND ing.ingredient_id = it.ingredient_id "
        "WHERE it.restaurant_id = ? AND it.transaction_id = ? LIMIT 1",
        restaurantId, transactionId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapTxRow(rows[0]);
}

std::vector<models::RecipeIngredientRecord> fetchRecipeInternal(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t menuItemId) {
    const auto rows = client->execSqlSync(
        "SELECT r.recipe_id, r.restaurant_id, r.menu_item_id, r.ingredient_id, "
        "ing.name AS ingredient_name, ing.unit, "
        "CAST(r.quantity_required AS CHAR) AS quantity_required, "
        "CAST(ing.current_quantity AS CHAR) AS current_quantity, "
        "CAST(ing.low_stock_threshold AS CHAR) AS low_stock_threshold, ing.is_active "
        "FROM recipes r "
        "INNER JOIN ingredients ing "
        "  ON ing.restaurant_id = r.restaurant_id AND ing.ingredient_id = r.ingredient_id "
        "WHERE r.restaurant_id = ? AND r.menu_item_id = ? "
        "ORDER BY ing.name ASC, r.recipe_id ASC",
        restaurantId, menuItemId);

    std::vector<models::RecipeIngredientRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        models::RecipeIngredientRecord rec;
        rec.recipeId = r["recipe_id"].as<std::uint64_t>();
        rec.restaurantId = r["restaurant_id"].as<std::uint64_t>();
        rec.menuItemId = r["menu_item_id"].as<std::uint64_t>();
        rec.ingredientId = r["ingredient_id"].as<std::uint64_t>();
        rec.ingredientName = r["ingredient_name"].as<std::string>();
        rec.unit = r["unit"].as<std::string>();
        rec.quantityRequired = r["quantity_required"].as<std::string>();
        rec.currentQuantity = r["current_quantity"].as<std::string>();
        rec.lowStockThreshold = r["low_stock_threshold"].as<std::string>();
        rec.isActive = r["is_active"].as<int>() != 0;
        out.push_back(std::move(rec));
    }
    return out;
}

std::optional<models::PurchaseOrderRecord> fetchPurchaseOrderHydrated(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t purchaseOrderId) {
    const auto poRows = client->execSqlSync(
        "SELECT po.purchase_order_id, po.restaurant_id, po.supplier_id, "
        "s.name AS supplier_name, po.status, CAST(po.total_amount AS CHAR) AS total_amount, "
        "DATE_FORMAT(po.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(po.received_at, '%Y-%m-%dT%H:%i:%sZ') AS received_at "
        "FROM purchase_orders po "
        "INNER JOIN suppliers s ON s.restaurant_id = po.restaurant_id AND s.supplier_id = po.supplier_id "
        "WHERE po.restaurant_id = ? AND po.purchase_order_id = ? LIMIT 1",
        restaurantId, purchaseOrderId);
    if (poRows.empty()) {
        return std::nullopt;
    }

    const auto& r = poRows[0];
    models::PurchaseOrderRecord po;
    po.purchaseOrderId = r["purchase_order_id"].as<std::uint64_t>();
    po.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    po.supplierId = r["supplier_id"].as<std::uint64_t>();
    po.supplierName = r["supplier_name"].as<std::string>();
    po.status = r["status"].as<std::string>();
    po.totalAmount = r["total_amount"].as<std::string>();
    po.createdAt = r["created_at"].as<std::string>();
    if (!r["received_at"].isNull()) {
        po.receivedAt = r["received_at"].as<std::string>();
    }

    const auto itemRows = client->execSqlSync(
        "SELECT poi.purchase_order_item_id, poi.restaurant_id, poi.purchase_order_id, "
        "poi.ingredient_id, ing.name AS ingredient_name, ing.unit, "
        "CAST(poi.quantity AS CHAR) AS quantity, CAST(poi.unit_cost AS CHAR) AS unit_cost "
        "FROM purchase_order_items poi "
        "INNER JOIN ingredients ing "
        "  ON ing.restaurant_id = poi.restaurant_id AND ing.ingredient_id = poi.ingredient_id "
        "WHERE poi.restaurant_id = ? AND poi.purchase_order_id = ? "
        "ORDER BY poi.purchase_order_item_id ASC",
        restaurantId, purchaseOrderId);
    for (const auto& ir : itemRows) {
        models::PurchaseOrderItemRecord item;
        item.purchaseOrderItemId = ir["purchase_order_item_id"].as<std::uint64_t>();
        item.restaurantId = ir["restaurant_id"].as<std::uint64_t>();
        item.purchaseOrderId = ir["purchase_order_id"].as<std::uint64_t>();
        item.ingredientId = ir["ingredient_id"].as<std::uint64_t>();
        item.ingredientName = ir["ingredient_name"].as<std::string>();
        item.unit = ir["unit"].as<std::string>();
        item.quantity = ir["quantity"].as<std::string>();
        item.unitCost = ir["unit_cost"].as<std::string>();
        po.items.push_back(std::move(item));
    }
    return po;
}

void writeInventoryAudit(const drogon::orm::DbClientPtr& tx,
                         std::uint64_t restaurantId,
                         std::uint64_t actorUserId,
                         const std::string& action,
                         const std::string& entityType,
                         std::uint64_t entityId,
                         const std::string& key,
                         const std::string& value) {
    const std::string entId = std::to_string(entityId);
    tx->execSqlSync(
        "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
        "VALUES (?, ?, ?, ?, ?, JSON_OBJECT(?, ?))",
        restaurantId, actorUserId, action, entityType, entId, key, value);
}

bool isDuplicateConstraintError(const std::exception& ex) {
    const std::string msg = ex.what();
    return msg.find("Duplicate entry") != std::string::npos ||
           msg.find("1062") != std::string::npos;
}

}  // namespace

MySqlInventoryRepository::MySqlInventoryRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlInventoryRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlInventoryRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::string MySqlInventoryRepository::getDeductionStage(std::uint64_t restaurantId) {
    const auto rows = db()->execSqlSync(
        "SELECT setting_value FROM restaurant_settings "
        "WHERE restaurant_id = ? AND setting_key = 'inventory_deduction_stage' LIMIT 1",
        restaurantId);
    if (rows.empty()) {
        return "ACCEPTED";
    }
    std::string stage = rows[0]["setting_value"].as<std::string>();
    for (char& ch : stage) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return stage.empty() ? "ACCEPTED" : stage;
}

bool MySqlInventoryRepository::setDeductionStage(std::uint64_t restaurantId,
                                                 std::uint64_t actorUserId,
                                                 const std::string& stage) {
    auto tx = db()->newTransaction();
    try {
        const std::string key = "inventory_deduction_stage";
        tx->execSqlSync(
            "INSERT INTO restaurant_settings (restaurant_id, setting_key, setting_value) "
            "VALUES (?, ?, ?) "
            "ON DUPLICATE KEY UPDATE setting_value = VALUES(setting_value)",
            restaurantId, key, stage);
        writeInventoryAudit(tx, restaurantId, actorUserId, "INVENTORY_POLICY_UPDATED",
                            "restaurant_settings", restaurantId, "deductionStage", stage);
        order_sql::commitTx(tx);
        return true;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

std::vector<models::IngredientRecord> MySqlInventoryRepository::listIngredients(
    std::uint64_t restaurantId,
    bool lowStockOnly,
    bool activeOnly) {
    std::string sql =
        "SELECT ingredient_id, restaurant_id, name, category, unit, "
        "CAST(current_quantity AS CHAR) AS current_quantity, "
        "CAST(low_stock_threshold AS CHAR) AS low_stock_threshold, "
        "is_active, "
        "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM ingredients WHERE restaurant_id = ? ";
    if (activeOnly || lowStockOnly) {
        sql += "AND is_active = 1 ";
    }
    if (lowStockOnly) {
        sql += "AND current_quantity <= low_stock_threshold ";
    }
    sql += "ORDER BY name ASC, ingredient_id ASC";

    const auto rows = db()->execSqlSync(sql, restaurantId);
    std::vector<models::IngredientRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapIngredientRow(r));
    }
    return out;
}

std::optional<models::IngredientRecord> MySqlInventoryRepository::findIngredientById(
    std::uint64_t restaurantId,
    std::uint64_t ingredientId) {
    return fetchIngredientByIdInternal(db(), restaurantId, ingredientId);
}

IngredientRepoResult MySqlInventoryRepository::createIngredient(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const CreateIngredientInput& input) {
    auto tx = db()->newTransaction();
    try {
        const std::string catVal = input.category.value_or("");
        const std::string initDec = order_sql::milliToDecimal(input.initialQuantityMilli);
        const std::string threshDec = order_sql::milliToDecimal(input.lowStockThresholdMilli);
        const int activeInt = input.isActive ? 1 : 0;

        const auto res = tx->execSqlSync(
            "INSERT INTO ingredients (restaurant_id, name, category, unit, current_quantity, "
            "low_stock_threshold, is_active) "
            "VALUES (?, ?, NULLIF(?, ''), ?, ?, ?, ?)",
            restaurantId, input.name, catVal, input.unit, initDec, threshDec, activeInt);
        const auto ingId = res.insertId();

        if (input.initialQuantityMilli > 0) {
            const std::string txType = "ADJUSTMENT";
            const std::string refType = "OPENING_STOCK";
            const std::string notes = "Opening stock balance";
            tx->execSqlSync(
                "INSERT INTO inventory_transactions "
                "(restaurant_id, ingredient_id, transaction_type, quantity_delta, reference_type, "
                "reference_id, notes, created_by_user_id) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                restaurantId, ingId, txType, initDec, refType, ingId, notes, actorUserId);
        }

        writeInventoryAudit(tx, restaurantId, actorUserId, "INGREDIENT_CREATED", "ingredients",
                            ingId, "name", input.name);

        auto hydrated = fetchIngredientByIdInternal(tx, restaurantId, ingId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, std::move(hydrated), ""};
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex.base())) {
            return {InventoryRepoStatus::DuplicateName, std::nullopt, ""};
        }
        throw;
    } catch (const std::exception& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex)) {
            return {InventoryRepoStatus::DuplicateName, std::nullopt, ""};
        }
        throw;
    }
}

IngredientRepoResult MySqlInventoryRepository::updateIngredient(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t ingredientId,
    const UpdateIngredientInput& input) {
    auto tx = db()->newTransaction();
    try {
        const auto lockRows = tx->execSqlSync(
            "SELECT name, category, unit, CAST(current_quantity AS CHAR) AS current_quantity, "
            "CAST(low_stock_threshold AS CHAR) AS low_stock_threshold, is_active "
            "FROM ingredients WHERE restaurant_id = ? AND ingredient_id = ? FOR UPDATE",
            restaurantId, ingredientId);
        if (lockRows.empty()) {
            tx->rollback();
            return {InventoryRepoStatus::NotFound, std::nullopt, ""};
        }

        const std::string currUnit = lockRows[0]["unit"].as<std::string>();
        const std::string nextUnit = input.unit.has_value() ? *input.unit : currUnit;
        if (nextUnit != currUnit) {
            const bool hasStock =
                order_sql::decimalToMilli(lockRows[0]["current_quantity"].as<std::string>()) != 0;
            const auto recCnt = tx->execSqlSync(
                "SELECT COUNT(*) AS cnt FROM recipes WHERE restaurant_id = ? AND ingredient_id = ?",
                restaurantId, ingredientId);
            const auto txCnt = tx->execSqlSync(
                "SELECT COUNT(*) AS cnt FROM inventory_transactions WHERE restaurant_id = ? AND ingredient_id = ?",
                restaurantId, ingredientId);
            const auto poCnt = tx->execSqlSync(
                "SELECT COUNT(*) AS cnt FROM purchase_order_items WHERE restaurant_id = ? AND ingredient_id = ?",
                restaurantId, ingredientId);
            if (hasStock || recCnt[0]["cnt"].as<std::int64_t>() > 0 ||
                txCnt[0]["cnt"].as<std::int64_t>() > 0 || poCnt[0]["cnt"].as<std::int64_t>() > 0) {
                tx->rollback();
                return {InventoryRepoStatus::InvalidState, std::nullopt,
                        "Cannot change ingredient unit while stock, recipes, transactions, or purchase orders exist"};
            }
        }

        const std::string nextName =
            input.name.has_value() ? *input.name : lockRows[0]["name"].as<std::string>();
        std::string nextCat;
        if (input.clearCategory) {
            nextCat.clear();
        } else if (input.category.has_value()) {
            nextCat = *input.category;
        } else if (!lockRows[0]["category"].isNull()) {
            nextCat = lockRows[0]["category"].as<std::string>();
        }
        const std::string nextThresh =
            input.lowStockThresholdMilli.has_value()
                ? order_sql::milliToDecimal(*input.lowStockThresholdMilli)
                : lockRows[0]["low_stock_threshold"].as<std::string>();
        const int nextActive =
            input.isActive.has_value() ? (*input.isActive ? 1 : 0) : lockRows[0]["is_active"].as<int>();

        tx->execSqlSync(
            "UPDATE ingredients SET name = ?, category = NULLIF(?, ''), unit = ?, "
            "low_stock_threshold = ?, is_active = ? "
            "WHERE restaurant_id = ? AND ingredient_id = ?",
            nextName, nextCat, nextUnit, nextThresh, nextActive, restaurantId, ingredientId);

        writeInventoryAudit(tx, restaurantId, actorUserId, "INGREDIENT_UPDATED", "ingredients",
                            ingredientId, "name", nextName);

        auto hydrated = fetchIngredientByIdInternal(tx, restaurantId, ingredientId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, std::move(hydrated), ""};
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex.base())) {
            return {InventoryRepoStatus::DuplicateName, std::nullopt, ""};
        }
        throw;
    } catch (const std::exception& ex) {
        tx->rollback();
        if (isDuplicateConstraintError(ex)) {
            return {InventoryRepoStatus::DuplicateName, std::nullopt, ""};
        }
        throw;
    }
}

std::vector<models::InventoryTransactionRecord> MySqlInventoryRepository::listTransactions(
    std::uint64_t restaurantId,
    std::optional<std::uint64_t> ingredientIdFilter,
    const std::optional<std::string>& typeFilter) {
    std::string sql =
        "SELECT it.transaction_id, it.restaurant_id, it.ingredient_id, "
        "ing.name AS ingredient_name, ing.unit, it.transaction_type, "
        "CAST(it.quantity_delta AS CHAR) AS quantity_delta, "
        "it.reference_type, it.reference_id, it.notes, it.created_by_user_id, "
        "DATE_FORMAT(it.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
        "FROM inventory_transactions it "
        "INNER JOIN ingredients ing "
        "  ON ing.restaurant_id = it.restaurant_id AND ing.ingredient_id = it.ingredient_id "
        "WHERE it.restaurant_id = ? ";
    drogon::orm::Result rows(nullptr);
    if (ingredientIdFilter.has_value() && typeFilter.has_value()) {
        sql += "AND it.ingredient_id = ? AND it.transaction_type = ? "
               "ORDER BY it.transaction_id DESC LIMIT 200";
        rows = db()->execSqlSync(sql, restaurantId, *ingredientIdFilter, *typeFilter);
    } else if (ingredientIdFilter.has_value()) {
        sql += "AND it.ingredient_id = ? ORDER BY it.transaction_id DESC LIMIT 200";
        rows = db()->execSqlSync(sql, restaurantId, *ingredientIdFilter);
    } else if (typeFilter.has_value()) {
        sql += "AND it.transaction_type = ? ORDER BY it.transaction_id DESC LIMIT 200";
        rows = db()->execSqlSync(sql, restaurantId, *typeFilter);
    } else {
        sql += "ORDER BY it.transaction_id DESC LIMIT 200";
        rows = db()->execSqlSync(sql, restaurantId);
    }

    std::vector<models::InventoryTransactionRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapTxRow(r));
    }
    return out;
}

AdjustStockRepoResult MySqlInventoryRepository::adjustStock(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const AdjustStockInput& input) {
    auto tx = db()->newTransaction();
    try {
        const auto lockRows = tx->execSqlSync(
            "SELECT name, unit, CAST(current_quantity AS CHAR) AS current_quantity, is_active "
            "FROM ingredients WHERE restaurant_id = ? AND ingredient_id = ? FOR UPDATE",
            restaurantId, input.ingredientId);
        if (lockRows.empty()) {
            tx->rollback();
            return {InventoryRepoStatus::IngredientNotFound, std::nullopt, std::nullopt, ""};
        }

        if (lockRows[0]["is_active"].as<int>() == 0) {
            tx->rollback();
            return {InventoryRepoStatus::IngredientInactive, std::nullopt, std::nullopt,
                    "Ingredient is inactive"};
        }

        const std::string ingName = lockRows[0]["name"].as<std::string>();
        const std::string unit = lockRows[0]["unit"].as<std::string>();
        const std::int64_t currMilli =
            order_sql::decimalToMilli(lockRows[0]["current_quantity"].as<std::string>());
        const std::int64_t nextMilli = currMilli + input.quantityDeltaMilli;
        if (nextMilli < 0) {
            tx->rollback();
            return {InventoryRepoStatus::InsufficientStock, std::nullopt, std::nullopt,
                    "Insufficient stock for '" + ingName + "' (available " +
                        order_sql::milliToDecimal(currMilli) + " " + unit + ")"};
        }

        const std::string nextDec = order_sql::milliToDecimal(nextMilli);
        const std::string deltaDec = order_sql::milliToDecimal(input.quantityDeltaMilli);
        if (input.quantityDeltaMilli < 0) {
            const std::string needDec = order_sql::milliToDecimal(-input.quantityDeltaMilli);
            const auto upd = tx->execSqlSync(
                "UPDATE ingredients SET current_quantity = ? "
                "WHERE restaurant_id = ? AND ingredient_id = ? AND current_quantity >= ?",
                nextDec, restaurantId, input.ingredientId, needDec);
            if (upd.affectedRows() == 0) {
                tx->rollback();
                return {InventoryRepoStatus::InsufficientStock, std::nullopt, std::nullopt,
                        "Insufficient stock for '" + ingName + "'"};
            }
        } else {
            tx->execSqlSync(
                "UPDATE ingredients SET current_quantity = ? "
                "WHERE restaurant_id = ? AND ingredient_id = ?",
                nextDec, restaurantId, input.ingredientId);
        }

        const std::string refTypeVal = input.referenceType.value_or("MANUAL");
        const std::string notesVal = input.notes.value_or("");
        std::uint64_t txId = 0;
        if (input.referenceId.has_value() && *input.referenceId > 0) {
            const auto ins = tx->execSqlSync(
                "INSERT INTO inventory_transactions "
                "(restaurant_id, ingredient_id, transaction_type, quantity_delta, reference_type, "
                "reference_id, notes, created_by_user_id) "
                "VALUES (?, ?, ?, ?, ?, ?, NULLIF(?, ''), ?)",
                restaurantId, input.ingredientId, input.transactionType, deltaDec, refTypeVal,
                *input.referenceId, notesVal, actorUserId);
            txId = ins.insertId();
        } else {
            const auto ins = tx->execSqlSync(
                "INSERT INTO inventory_transactions "
                "(restaurant_id, ingredient_id, transaction_type, quantity_delta, reference_type, "
                "reference_id, notes, created_by_user_id) "
                "VALUES (?, ?, ?, ?, ?, NULL, NULLIF(?, ''), ?)",
                restaurantId, input.ingredientId, input.transactionType, deltaDec, refTypeVal,
                notesVal, actorUserId);
            txId = ins.insertId();
        }

        writeInventoryAudit(tx, restaurantId, actorUserId, "INVENTORY_ADJUSTED",
                            "ingredients", input.ingredientId, "delta", deltaDec);

        auto updatedIng = fetchIngredientByIdInternal(tx, restaurantId, input.ingredientId);
        auto txRec = fetchTxByIdInternal(tx, restaurantId, txId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, std::move(updatedIng), std::move(txRec), ""};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

RecipeRepoResult MySqlInventoryRepository::getRecipeForMenuItem(
    std::uint64_t restaurantId,
    std::uint64_t menuItemId) {
    const auto itemRows = db()->execSqlSync(
        "SELECT item_id FROM menu_items WHERE restaurant_id = ? AND item_id = ? LIMIT 1",
        restaurantId, menuItemId);
    if (itemRows.empty()) {
        return {InventoryRepoStatus::MenuItemNotFound, {}, ""};
    }
    return {InventoryRepoStatus::Ok, fetchRecipeInternal(db(), restaurantId, menuItemId), ""};
}

RecipeRepoResult MySqlInventoryRepository::upsertRecipe(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t menuItemId,
    const std::vector<RecipeEntryInput>& entries,
    bool replaceAll) {
    auto tx = db()->newTransaction();
    try {
        const auto itemRows = tx->execSqlSync(
            "SELECT item_id FROM menu_items WHERE restaurant_id = ? AND item_id = ? FOR UPDATE",
            restaurantId, menuItemId);
        if (itemRows.empty()) {
            tx->rollback();
            return {InventoryRepoStatus::MenuItemNotFound, {}, ""};
        }

        // Validate every referenced ingredient belongs to this restaurant
        for (const auto& entry : entries) {
            const auto ingRows = tx->execSqlSync(
                "SELECT ingredient_id FROM ingredients "
                "WHERE restaurant_id = ? AND ingredient_id = ? LIMIT 1",
                restaurantId, entry.ingredientId);
            if (ingRows.empty()) {
                tx->rollback();
                return {InventoryRepoStatus::IngredientNotFound, {}, ""};
            }
        }

        if (!replaceAll) {
            const auto existingRows = tx->execSqlSync(
                "SELECT ingredient_id FROM recipes WHERE restaurant_id = ? AND menu_item_id = ? FOR UPDATE",
                restaurantId, menuItemId);
            std::size_t totalAfterMerge = existingRows.size();
            for (const auto& entry : entries) {
                bool exists = false;
                for (const auto& r : existingRows) {
                    if (r["ingredient_id"].as<std::uint64_t>() == entry.ingredientId) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    ++totalAfterMerge;
                }
            }
            if (totalAfterMerge > 100) {
                tx->rollback();
                return {InventoryRepoStatus::InvalidState, {},
                        "At most 100 recipe ingredients allowed per menu item"};
            }
        }

        if (replaceAll) {
            tx->execSqlSync(
                "DELETE FROM recipes WHERE restaurant_id = ? AND menu_item_id = ?",
                restaurantId, menuItemId);
        }

        for (const auto& entry : entries) {
            const std::string qtyDec = order_sql::milliToDecimal(entry.quantityRequiredMilli);
            tx->execSqlSync(
                "INSERT INTO recipes (restaurant_id, menu_item_id, ingredient_id, quantity_required) "
                "VALUES (?, ?, ?, ?) "
                "ON DUPLICATE KEY UPDATE quantity_required = VALUES(quantity_required)",
                restaurantId, menuItemId, entry.ingredientId, qtyDec);
        }

        writeInventoryAudit(tx, restaurantId, actorUserId, "RECIPE_UPDATED", "menu_items",
                            menuItemId, "ingredientCount", std::to_string(entries.size()));

        auto recipe = fetchRecipeInternal(tx, restaurantId, menuItemId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, std::move(recipe), ""};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

InventoryRepoStatus MySqlInventoryRepository::deleteRecipeIngredient(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t menuItemId,
    std::uint64_t ingredientId) {
    auto tx = db()->newTransaction();
    try {
        const auto del = tx->execSqlSync(
            "DELETE FROM recipes WHERE restaurant_id = ? AND menu_item_id = ? AND ingredient_id = ?",
            restaurantId, menuItemId, ingredientId);
        if (del.affectedRows() == 0) {
            tx->rollback();
            return InventoryRepoStatus::NotFound;
        }
        writeInventoryAudit(tx, restaurantId, actorUserId, "RECIPE_INGREDIENT_REMOVED",
                            "menu_items", menuItemId, "ingredientId",
                            std::to_string(ingredientId));
        order_sql::commitTx(tx);
        return InventoryRepoStatus::Ok;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

std::vector<models::SupplierRecord> MySqlInventoryRepository::listSuppliers(
    std::uint64_t restaurantId) {
    const auto rows = db()->execSqlSync(
        "SELECT supplier_id, restaurant_id, name, phone, email, address, "
        "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
        "FROM suppliers WHERE restaurant_id = ? ORDER BY name ASC, supplier_id ASC",
        restaurantId);
    std::vector<models::SupplierRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapSupplierRow(r));
    }
    return out;
}

SupplierRepoResult MySqlInventoryRepository::createSupplier(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const CreateSupplierInput& input) {
    auto tx = db()->newTransaction();
    try {
        const std::string phoneVal = input.phone.value_or("");
        const std::string emailVal = input.email.value_or("");
        const std::string addrVal = input.address.value_or("");
        const auto res = tx->execSqlSync(
            "INSERT INTO suppliers (restaurant_id, name, phone, email, address) "
            "VALUES (?, ?, NULLIF(?, ''), NULLIF(?, ''), NULLIF(?, ''))",
            restaurantId, input.name, phoneVal, emailVal, addrVal);
        const auto supId = res.insertId();

        writeInventoryAudit(tx, restaurantId, actorUserId, "SUPPLIER_CREATED", "suppliers",
                            supId, "name", input.name);

        const auto rows = tx->execSqlSync(
            "SELECT supplier_id, restaurant_id, name, phone, email, address, "
            "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
            "FROM suppliers WHERE restaurant_id = ? AND supplier_id = ? LIMIT 1",
            restaurantId, supId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, mapSupplierRow(rows[0])};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

SupplierRepoResult MySqlInventoryRepository::updateSupplier(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t supplierId,
    const UpdateSupplierInput& input) {
    auto tx = db()->newTransaction();
    try {
        const auto rows = tx->execSqlSync(
            "SELECT name, phone, email, address FROM suppliers "
            "WHERE restaurant_id = ? AND supplier_id = ? FOR UPDATE",
            restaurantId, supplierId);
        if (rows.empty()) {
            tx->rollback();
            return {InventoryRepoStatus::NotFound, std::nullopt};
        }

        const std::string nextName =
            input.name.has_value() ? *input.name : rows[0]["name"].as<std::string>();
        std::string nextPhone;
        if (input.clearPhone) {
            nextPhone.clear();
        } else if (input.phone.has_value()) {
            nextPhone = *input.phone;
        } else if (!rows[0]["phone"].isNull()) {
            nextPhone = rows[0]["phone"].as<std::string>();
        }
        std::string nextEmail;
        if (input.clearEmail) {
            nextEmail.clear();
        } else if (input.email.has_value()) {
            nextEmail = *input.email;
        } else if (!rows[0]["email"].isNull()) {
            nextEmail = rows[0]["email"].as<std::string>();
        }
        std::string nextAddr;
        if (input.clearAddress) {
            nextAddr.clear();
        } else if (input.address.has_value()) {
            nextAddr = *input.address;
        } else if (!rows[0]["address"].isNull()) {
            nextAddr = rows[0]["address"].as<std::string>();
        }

        tx->execSqlSync(
            "UPDATE suppliers SET name = ?, phone = NULLIF(?, ''), email = NULLIF(?, ''), "
            "address = NULLIF(?, '') WHERE restaurant_id = ? AND supplier_id = ?",
            nextName, nextPhone, nextEmail, nextAddr, restaurantId, supplierId);

        writeInventoryAudit(tx, restaurantId, actorUserId, "SUPPLIER_UPDATED", "suppliers",
                            supplierId, "name", nextName);

        const auto updated = tx->execSqlSync(
            "SELECT supplier_id, restaurant_id, name, phone, email, address, "
            "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
            "FROM suppliers WHERE restaurant_id = ? AND supplier_id = ? LIMIT 1",
            restaurantId, supplierId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, mapSupplierRow(updated[0])};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

std::vector<models::PurchaseOrderRecord> MySqlInventoryRepository::listPurchaseOrders(
    std::uint64_t restaurantId,
    const std::optional<std::string>& statusFilter) {
    drogon::orm::Result poRows(nullptr);
    if (statusFilter.has_value() && !statusFilter->empty()) {
        poRows = db()->execSqlSync(
            "SELECT po.purchase_order_id "
            "FROM purchase_orders po WHERE po.restaurant_id = ? AND po.status = ? "
            "ORDER BY po.purchase_order_id DESC LIMIT 100",
            restaurantId, *statusFilter);
    } else {
        poRows = db()->execSqlSync(
            "SELECT po.purchase_order_id "
            "FROM purchase_orders po WHERE po.restaurant_id = ? "
            "ORDER BY po.purchase_order_id DESC LIMIT 100",
            restaurantId);
    }

    std::vector<models::PurchaseOrderRecord> out;
    out.reserve(poRows.size());
    for (const auto& r : poRows) {
        auto hydrated =
            fetchPurchaseOrderHydrated(db(), restaurantId, r["purchase_order_id"].as<std::uint64_t>());
        if (hydrated.has_value()) {
            out.push_back(std::move(*hydrated));
        }
    }
    return out;
}

PurchaseOrderRepoResult MySqlInventoryRepository::createPurchaseOrder(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const CreatePurchaseOrderInput& input) {
    auto tx = db()->newTransaction();
    try {
        const auto supRows = tx->execSqlSync(
            "SELECT supplier_id FROM suppliers WHERE restaurant_id = ? AND supplier_id = ? LIMIT 1",
            restaurantId, input.supplierId);
        if (supRows.empty()) {
            tx->rollback();
            return {InventoryRepoStatus::SupplierNotFound, std::nullopt, "Supplier not found"};
        }

        constexpr std::int64_t kMaxDecimal12_2Cents = 999999999999LL;  // 9999999999.99
        std::int64_t totalCents = 0;
        for (const auto& it : input.items) {
            const auto ingRows = tx->execSqlSync(
                "SELECT ingredient_id FROM ingredients "
                "WHERE restaurant_id = ? AND ingredient_id = ? LIMIT 1",
                restaurantId, it.ingredientId);
            if (ingRows.empty()) {
                tx->rollback();
                return {InventoryRepoStatus::IngredientNotFound, std::nullopt,
                        "Ingredient not found"};
            }
            const std::int64_t qWhole = it.quantityMilli / 1000;
            const std::int64_t qRem = it.quantityMilli % 1000;
            if (it.unitCostCents > 0 &&
                (qWhole > kMaxDecimal12_2Cents / it.unitCostCents ||
                 it.unitCostCents > (std::numeric_limits<std::int64_t>::max() - 500) / 1000)) {
                tx->rollback();
                return {InventoryRepoStatus::InvalidState, std::nullopt,
                        "Purchase order line total exceeds supported currency range"};
            }
            const std::int64_t wholeCents = qWhole * it.unitCostCents;
            const std::int64_t remCents = (qRem * it.unitCostCents + 500) / 1000;
            if (wholeCents > kMaxDecimal12_2Cents - remCents) {
                tx->rollback();
                return {InventoryRepoStatus::InvalidState, std::nullopt,
                        "Purchase order line total exceeds supported currency range"};
            }
            const std::int64_t lineCents = wholeCents + remCents;
            if (totalCents > kMaxDecimal12_2Cents - lineCents) {
                tx->rollback();
                return {InventoryRepoStatus::InvalidState, std::nullopt,
                        "Purchase order total exceeds supported DECIMAL(12,2) storage range"};
            }
            totalCents += lineCents;
        }

        const std::string totalDec = order_sql::centsToDecimal(totalCents);
        const auto poRes = tx->execSqlSync(
            "INSERT INTO purchase_orders (restaurant_id, supplier_id, status, total_amount) "
            "VALUES (?, ?, ?, ?)",
            restaurantId, input.supplierId, input.status, totalDec);
        const auto poId = poRes.insertId();

        for (const auto& it : input.items) {
            const std::string qtyDec = order_sql::milliToDecimal(it.quantityMilli);
            const std::string costDec = order_sql::centsToDecimal(it.unitCostCents);
            tx->execSqlSync(
                "INSERT INTO purchase_order_items "
                "(restaurant_id, purchase_order_id, ingredient_id, quantity, unit_cost) "
                "VALUES (?, ?, ?, ?, ?)",
                restaurantId, poId, it.ingredientId, qtyDec, costDec);
        }

        writeInventoryAudit(tx, restaurantId, actorUserId, "PURCHASE_ORDER_CREATED",
                            "purchase_orders", poId, "totalAmount", totalDec);

        auto po = fetchPurchaseOrderHydrated(tx, restaurantId, poId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, std::move(po), ""};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

PurchaseOrderRepoResult MySqlInventoryRepository::receivePurchaseOrder(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t purchaseOrderId) {
    auto tx = db()->newTransaction();
    try {
        const auto poRows = tx->execSqlSync(
            "SELECT status FROM purchase_orders "
            "WHERE restaurant_id = ? AND purchase_order_id = ? FOR UPDATE",
            restaurantId, purchaseOrderId);
        if (poRows.empty()) {
            tx->rollback();
            return {InventoryRepoStatus::NotFound, std::nullopt, "Purchase order not found"};
        }
        const std::string status = poRows[0]["status"].as<std::string>();
        if (status != "DRAFT" && status != "ORDERED") {
            tx->rollback();
            return {InventoryRepoStatus::InvalidState, std::nullopt,
                    "Purchase order with status '" + status + "' cannot be received"};
        }

        // Aggregate per ingredient ordered ascending by ingredient_id to prevent deadlocks
        const auto itemRows = tx->execSqlSync(
            "SELECT ingredient_id, CAST(SUM(quantity) AS CHAR) AS qty_total "
            "FROM purchase_order_items "
            "WHERE restaurant_id = ? AND purchase_order_id = ? "
            "GROUP BY ingredient_id ORDER BY ingredient_id ASC",
            restaurantId, purchaseOrderId);

        const std::string txType = "PURCHASE";
        const std::string refType = "PURCHASE_ORDER";
        const std::string notes =
            "Received purchase order #" + std::to_string(purchaseOrderId);
        for (const auto& ir : itemRows) {
            const auto ingId = ir["ingredient_id"].as<std::uint64_t>();
            const auto qtyMilli =
                order_sql::decimalToMilli(ir["qty_total"].as<std::string>());
            if (qtyMilli <= 0) {
                continue;
            }
            const auto lockIng = tx->execSqlSync(
                "SELECT CAST(current_quantity AS CHAR) AS current_quantity "
                "FROM ingredients WHERE restaurant_id = ? AND ingredient_id = ? FOR UPDATE",
                restaurantId, ingId);
            if (lockIng.empty()) {
                tx->rollback();
                return {InventoryRepoStatus::IngredientNotFound, std::nullopt,
                        "Referenced ingredient missing"};
            }
            const auto currMilli =
                order_sql::decimalToMilli(lockIng[0]["current_quantity"].as<std::string>());
            const std::string nextDec = order_sql::milliToDecimal(currMilli + qtyMilli);
            tx->execSqlSync(
                "UPDATE ingredients SET current_quantity = ? "
                "WHERE restaurant_id = ? AND ingredient_id = ?",
                nextDec, restaurantId, ingId);

            const std::string deltaDec = order_sql::milliToDecimal(qtyMilli);
            tx->execSqlSync(
                "INSERT INTO inventory_transactions "
                "(restaurant_id, ingredient_id, transaction_type, quantity_delta, reference_type, "
                "reference_id, notes, created_by_user_id) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                restaurantId, ingId, txType, deltaDec, refType, purchaseOrderId, notes,
                actorUserId);
        }

        const std::string recStatus = "RECEIVED";
        tx->execSqlSync(
            "UPDATE purchase_orders SET status = ?, received_at = UTC_TIMESTAMP(3) "
            "WHERE restaurant_id = ? AND purchase_order_id = ?",
            recStatus, restaurantId, purchaseOrderId);

        writeInventoryAudit(tx, restaurantId, actorUserId, "PURCHASE_ORDER_RECEIVED",
                            "purchase_orders", purchaseOrderId, "status", recStatus);

        auto po = fetchPurchaseOrderHydrated(tx, restaurantId, purchaseOrderId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, std::move(po), ""};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

PurchaseOrderRepoResult MySqlInventoryRepository::cancelPurchaseOrder(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t purchaseOrderId) {
    auto tx = db()->newTransaction();
    try {
        const auto poRows = tx->execSqlSync(
            "SELECT status FROM purchase_orders "
            "WHERE restaurant_id = ? AND purchase_order_id = ? FOR UPDATE",
            restaurantId, purchaseOrderId);
        if (poRows.empty()) {
            tx->rollback();
            return {InventoryRepoStatus::NotFound, std::nullopt, "Purchase order not found"};
        }
        const std::string status = poRows[0]["status"].as<std::string>();
        if (status != "DRAFT" && status != "ORDERED") {
            tx->rollback();
            return {InventoryRepoStatus::InvalidState, std::nullopt,
                    "Purchase order with status '" + status + "' cannot be cancelled"};
        }

        const std::string canc = "CANCELLED";
        tx->execSqlSync(
            "UPDATE purchase_orders SET status = ? WHERE restaurant_id = ? AND purchase_order_id = ?",
            canc, restaurantId, purchaseOrderId);

        writeInventoryAudit(tx, restaurantId, actorUserId, "PURCHASE_ORDER_CANCELLED",
                            "purchase_orders", purchaseOrderId, "status", canc);

        auto po = fetchPurchaseOrderHydrated(tx, restaurantId, purchaseOrderId);
        order_sql::commitTx(tx);
        return {InventoryRepoStatus::Ok, std::move(po), ""};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
