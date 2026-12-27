#include "repositories/OrderSqlHelper.h"
#include "models/PlanFeatures.h"

#include <json/json.h>

#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace restaurant::repositories::order_sql {

bool effectivePlanFeatureEnabled(const drogon::orm::DbClientPtr& client,
                                 std::uint64_t restaurantId,
                                 const std::string& feature) {
    const auto rows = client->execSqlSync(
        "SELECT CAST(features_json AS CHAR) AS features_json FROM plans "
        "WHERE plan_id = COALESCE((SELECT plan_id FROM subscriptions "
        "WHERE restaurant_id = ? AND is_current = 1 "
        "AND (end_date IS NULL OR end_date > UTC_TIMESTAMP(3)) LIMIT 1), "
        "(SELECT plan_id FROM plans WHERE plan_code = 'FREE' LIMIT 1))",
        restaurantId);
    if (rows.empty() || rows[0]["features_json"].isNull()) return false;
    Json::CharReaderBuilder builder;
    Json::Value root;
    std::string errors;
    std::istringstream input(rows[0]["features_json"].as<std::string>());
    if (!Json::parseFromStream(builder, input, &root, &errors) || !root.isObject()) return false;
    std::map<std::string, bool> features;
    for (const auto& key : root.getMemberNames()) {
        if (root[key].isBool()) features[key] = root[key].asBool();
    }
    const auto effective = models::normalizePlanFeatures(std::move(features));
    const auto it = effective.find(feature);
    return it != effective.end() && it->second;
}

std::int64_t decimalToCents(const std::string& val) {
    if (val.empty()) {
        return 0;
    }
    bool neg = false;
    std::size_t idx = 0;
    if (val[0] == '-') {
        neg = true;
        idx = 1;
    }
    const std::size_t dot = val.find('.', idx);
    const std::string wholeStr =
        (dot == std::string::npos) ? val.substr(idx) : val.substr(idx, dot - idx);
    const std::string fracStr =
        (dot == std::string::npos) ? "" : val.substr(dot + 1);

    const std::int64_t whole = wholeStr.empty() ? 0 : std::stoll(wholeStr);
    std::int64_t cents = 0;
    if (fracStr.size() == 1) {
        cents = std::stoll(fracStr) * 10;
    } else if (fracStr.size() >= 2) {
        cents = std::stoll(fracStr.substr(0, 2));
    }
    const std::int64_t total = whole * 100 + cents;
    return neg ? -total : total;
}

std::string centsToDecimal(std::int64_t cents) {
    const bool neg = cents < 0;
    const std::int64_t absVal = neg ? -cents : cents;
    std::ostringstream oss;
    if (neg) {
        oss << '-';
    }
    oss << (absVal / 100) << '.' << std::setw(2) << std::setfill('0') << (absVal % 100);
    return oss.str();
}

std::int64_t decimalToMilli(const std::string& val) {
    if (val.empty()) {
        return 0;
    }
    bool neg = false;
    std::size_t idx = 0;
    if (val[0] == '-') {
        neg = true;
        idx = 1;
    } else if (val[0] == '+') {
        idx = 1;
    }
    const std::size_t dot = val.find('.', idx);
    const std::string wholeStr =
        (dot == std::string::npos) ? val.substr(idx) : val.substr(idx, dot - idx);
    const std::string fracStr =
        (dot == std::string::npos) ? "" : val.substr(dot + 1);

    const std::int64_t whole = wholeStr.empty() ? 0 : std::stoll(wholeStr);
    std::int64_t milli = 0;
    if (fracStr.size() == 1) {
        milli = std::stoll(fracStr) * 100;
    } else if (fracStr.size() == 2) {
        milli = std::stoll(fracStr) * 10;
    } else if (fracStr.size() >= 3) {
        milli = std::stoll(fracStr.substr(0, 3));
    }
    const std::int64_t total = whole * 1000 + milli;
    return neg ? -total : total;
}

std::string milliToDecimal(std::int64_t milli) {
    const bool neg = milli < 0;
    const std::int64_t absVal = neg ? -milli : milli;
    std::ostringstream oss;
    if (neg) {
        oss << '-';
    }
    oss << (absVal / 1000) << '.' << std::setw(3) << std::setfill('0') << (absVal % 1000);
    return oss.str();
}

namespace {

int stageRank(const std::string& stage) noexcept {
    if (stage == "PLACED") {
        return 1;
    }
    if (stage == "ACCEPTED") {
        return 2;
    }
    if (stage == "PREPARING") {
        return 3;
    }
    if (stage == "READY") {
        return 4;
    }
    if (stage == "SERVED") {
        return 5;
    }
    if (stage == "COMPLETED") {
        return 6;
    }
    return 0;
}

std::string normalizeUpper(std::string s) {
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return s;
}

void insertOrderInventoryTx(const drogon::orm::DbClientPtr& tx,
                            std::uint64_t restaurantId,
                            std::uint64_t ingredientId,
                            const std::string& txType,
                            const std::string& deltaDecimal,
                            const std::string& refType,
                            std::uint64_t refId,
                            const std::string& notes,
                            std::optional<std::uint64_t> actorUserId) {
    if (actorUserId.has_value() && *actorUserId > 0) {
        tx->execSqlSync(
            "INSERT INTO inventory_transactions "
            "(restaurant_id, ingredient_id, transaction_type, quantity_delta, reference_type, "
            "reference_id, notes, created_by_user_id) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
            restaurantId, ingredientId, txType, deltaDecimal, refType, refId, notes, *actorUserId);
    } else {
        tx->execSqlSync(
            "INSERT INTO inventory_transactions "
            "(restaurant_id, ingredient_id, transaction_type, quantity_delta, reference_type, "
            "reference_id, notes, created_by_user_id) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, NULL)",
            restaurantId, ingredientId, txType, deltaDecimal, refType, refId, notes);
    }
}

}  // namespace

InventoryLifecycleSyncResult syncInventoryForOrderLifecycleLocked(
    const drogon::orm::DbClientPtr& tx,
    std::uint64_t restaurantId,
    std::uint64_t orderId,
    const std::string& newOrderStatus,
    std::optional<std::uint64_t> actorUserId) {
    if (newOrderStatus == "CANCELLED") {
        const auto cancelRows = tx->execSqlSync(
            "SELECT COUNT(*) AS cnt FROM inventory_transactions "
            "WHERE restaurant_id = ? AND reference_type = 'ORDER_CANCEL' AND reference_id = ?",
            restaurantId, orderId);
        if (!cancelRows.empty() && cancelRows[0]["cnt"].as<std::int64_t>() > 0) {
            return {true, false, ""};
        }

        const auto deductedRows = tx->execSqlSync(
            "SELECT ingredient_id, CAST(-SUM(quantity_delta) AS CHAR) AS deducted_qty "
            "FROM inventory_transactions "
            "WHERE restaurant_id = ? AND reference_type = 'ORDER' AND reference_id = ? "
            "AND transaction_type = 'ORDER_DEDUCTION' "
            "GROUP BY ingredient_id ORDER BY ingredient_id ASC",
            restaurantId, orderId);
        if (deductedRows.empty()) {
            return {true, false, ""};
        }

        const std::string refCancel = "ORDER_CANCEL";
        const std::string adjType = "ADJUSTMENT";
        const std::string restoreNotes = "Stock restored on order cancellation";
        for (const auto& dr : deductedRows) {
            const auto ingId = dr["ingredient_id"].as<std::uint64_t>();
            const auto restoreMilli = decimalToMilli(dr["deducted_qty"].as<std::string>());
            if (restoreMilli <= 0) {
                continue;
            }
            const auto lockRows = tx->execSqlSync(
                "SELECT CAST(current_quantity AS CHAR) AS current_quantity "
                "FROM ingredients WHERE restaurant_id = ? AND ingredient_id = ? FOR UPDATE",
                restaurantId, ingId);
            if (lockRows.empty()) {
                continue;
            }
            const auto currMilli = decimalToMilli(lockRows[0]["current_quantity"].as<std::string>());
            const std::string updatedDec = milliToDecimal(currMilli + restoreMilli);
            tx->execSqlSync(
                "UPDATE ingredients SET current_quantity = ? "
                "WHERE restaurant_id = ? AND ingredient_id = ?",
                updatedDec, restaurantId, ingId);
            insertOrderInventoryTx(tx, restaurantId, ingId, adjType,
                                   milliToDecimal(restoreMilli), refCancel, orderId,
                                   restoreNotes, actorUserId);
        }
        return {true, false, ""};
    }

    // Preserve cancellation restoration above, even after a downgrade.
    // New automatic consumption is a paid inventory entitlement.
    if (!effectivePlanFeatureEnabled(tx, restaurantId, "inventory")) {
        return {true, false, ""};
    }

    const auto existingDeductions = tx->execSqlSync(
        "SELECT COUNT(*) AS cnt FROM inventory_transactions "
        "WHERE restaurant_id = ? AND reference_type = 'ORDER' AND reference_id = ? "
        "AND transaction_type = 'ORDER_DEDUCTION'",
        restaurantId, orderId);
    if (!existingDeductions.empty() && existingDeductions[0]["cnt"].as<std::int64_t>() > 0) {
        return {true, false, ""};
    }

    std::string configuredStage = "ACCEPTED";
    const auto settingRows = tx->execSqlSync(
        "SELECT setting_value FROM restaurant_settings "
        "WHERE restaurant_id = ? AND setting_key = 'inventory_deduction_stage' LIMIT 1",
        restaurantId);
    if (!settingRows.empty()) {
        const std::string raw = normalizeUpper(settingRows[0]["setting_value"].as<std::string>());
        if (raw == "DISABLED" || raw == "OFF" || raw == "MANUAL") {
            return {true, false, ""};
        }
        if (stageRank(raw) > 0) {
            configuredStage = raw;
        }
    }

    if (stageRank(newOrderStatus) < stageRank(configuredStage)) {
        return {true, false, ""};
    }

    const auto needRows = tx->execSqlSync(
        "SELECT r.ingredient_id, CAST(SUM(r.quantity_required * oi.quantity) AS CHAR) AS qty_needed "
        "FROM order_items oi "
        "INNER JOIN recipes r ON r.restaurant_id = oi.restaurant_id AND r.menu_item_id = oi.item_id "
        "INNER JOIN ingredients ing ON ing.restaurant_id = r.restaurant_id AND ing.ingredient_id = r.ingredient_id "
        "WHERE oi.restaurant_id = ? AND oi.order_id = ? AND ing.is_active = 1 "
        "GROUP BY r.ingredient_id "
        "ORDER BY r.ingredient_id ASC",
        restaurantId, orderId);
    if (needRows.empty()) {
        return {true, false, ""};
    }

    const std::string txType = "ORDER_DEDUCTION";
    const std::string refType = "ORDER";
    const std::string notes = "Auto deduction at order stage " + newOrderStatus;

    struct PlannedDeduction {
        std::uint64_t ingId{0};
        std::int64_t haveMilli{0};
        std::int64_t needMilli{0};
    };
    std::vector<PlannedDeduction> planned;
    planned.reserve(needRows.size());

    // Pass 1: Lock and validate every ingredient in ascending ID order BEFORE any mutation
    for (const auto& nr : needRows) {
        const auto ingId = nr["ingredient_id"].as<std::uint64_t>();
        const std::int64_t needMilli = decimalToMilli(nr["qty_needed"].as<std::string>());
        if (needMilli <= 0) {
            continue;
        }

        const auto ingRows = tx->execSqlSync(
            "SELECT name, unit, CAST(current_quantity AS CHAR) AS current_quantity "
            "FROM ingredients WHERE restaurant_id = ? AND ingredient_id = ? FOR UPDATE",
            restaurantId, ingId);
        if (ingRows.empty()) {
            continue;
        }
        const std::string ingName = ingRows[0]["name"].as<std::string>();
        const std::string unit = ingRows[0]["unit"].as<std::string>();
        const std::int64_t haveMilli =
            decimalToMilli(ingRows[0]["current_quantity"].as<std::string>());
        if (haveMilli < needMilli) {
            return {false, true,
                    "Insufficient stock for '" + ingName + "' (need " +
                        milliToDecimal(needMilli) + " " + unit + ", available " +
                        milliToDecimal(haveMilli) + " " + unit + ")"};
        }
        planned.push_back({ingId, haveMilli, needMilli});
    }

    // Pass 2: Apply all validated deductions and ledger rows atomically
    for (const auto& plan : planned) {
        const std::string needDec = milliToDecimal(plan.needMilli);
        const std::string newDec = milliToDecimal(plan.haveMilli - plan.needMilli);
        tx->execSqlSync(
            "UPDATE ingredients SET current_quantity = ? "
            "WHERE restaurant_id = ? AND ingredient_id = ? AND current_quantity >= ?",
            newDec, restaurantId, plan.ingId, needDec);

        insertOrderInventoryTx(tx, restaurantId, plan.ingId, txType,
                               milliToDecimal(-plan.needMilli), refType, orderId, notes,
                               actorUserId);
    }

    const std::string auditAction = "INVENTORY_ORDER_DEDUCTED";
    const std::string entType = "orders";
    const std::string entId = std::to_string(orderId);
    if (actorUserId.has_value() && *actorUserId > 0) {
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, ?, ?, ?, JSON_OBJECT('stage', ?, 'ingredientCount', ?))",
            restaurantId, *actorUserId, auditAction, entType, entId, newOrderStatus,
            static_cast<std::uint64_t>(needRows.size()));
    } else {
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, NULL, ?, ?, ?, JSON_OBJECT('stage', ?, 'ingredientCount', ?))",
            restaurantId, auditAction, entType, entId, newOrderStatus,
            static_cast<std::uint64_t>(needRows.size()));
    }
    return {true, false, ""};
}

ComputedOrderTotals priceOrderItemsLocked(
    const drogon::orm::DbClientPtr& tx,
    std::uint64_t restaurantId,
    std::int64_t taxRateBasisPoints,
    const std::vector<models::PlaceOrderItemInput>& items) {
    ComputedOrderTotals out;
    out.lines.reserve(items.size());

    for (const auto& lineReq : items) {
        const auto itemRows = tx->execSqlSync(
            "SELECT item_id, name, CAST(price AS CHAR) AS price, availability_status "
            "FROM menu_items WHERE restaurant_id = ? AND item_id = ? LIMIT 1",
            restaurantId, lineReq.itemId);
        if (itemRows.empty()) {
            out.status = PricingBuildStatus::InvalidMenuSelection;
            return out;
        }
        if (itemRows[0]["availability_status"].as<std::string>() != "AVAILABLE") {
            out.status = PricingBuildStatus::ItemUnavailable;
            return out;
        }

        ComputedLine line;
        line.itemId = lineReq.itemId;
        line.itemName = itemRows[0]["name"].as<std::string>();
        line.unitCents = decimalToCents(itemRows[0]["price"].as<std::string>());
        line.quantity = lineReq.quantity;
        line.notes = lineReq.notes;

        if (lineReq.variantId.has_value()) {
            const auto varRows = tx->execSqlSync(
                "SELECT variant_id, name, CAST(price_delta AS CHAR) AS price_delta "
                "FROM item_variants "
                "WHERE restaurant_id = ? AND item_id = ? AND variant_id = ? AND is_active = 1 "
                "LIMIT 1",
                restaurantId, lineReq.itemId, *lineReq.variantId);
            if (varRows.empty()) {
                out.status = PricingBuildStatus::InvalidMenuSelection;
                return out;
            }
            line.variantId = *lineReq.variantId;
            line.variantName = varRows[0]["name"].as<std::string>();
            line.unitCents += decimalToCents(varRows[0]["price_delta"].as<std::string>());
        }

        if (line.unitCents < 0) {
            line.unitCents = 0;
        }

        std::int64_t addonSumCents = 0;
        for (const auto addonId : lineReq.addonIds) {
            const auto aoRows = tx->execSqlSync(
                "SELECT ao.addon_id, ao.name, CAST(ao.price AS CHAR) AS price "
                "FROM item_addons ia "
                "INNER JOIN add_ons ao ON ao.restaurant_id = ia.restaurant_id AND ao.addon_id = ia.addon_id "
                "WHERE ia.restaurant_id = ? AND ia.item_id = ? AND ia.addon_id = ? AND ao.is_active = 1 "
                "LIMIT 1",
                restaurantId, lineReq.itemId, addonId);
            if (aoRows.empty()) {
                out.status = PricingBuildStatus::InvalidMenuSelection;
                return out;
            }
            ComputedAddon ca;
            ca.addonId = addonId;
            ca.name = aoRows[0]["name"].as<std::string>();
            ca.priceDecimal = aoRows[0]["price"].as<std::string>();
            addonSumCents += decimalToCents(ca.priceDecimal);
            line.addons.push_back(std::move(ca));
        }

        line.lineTotalCents =
            (line.unitCents + addonSumCents) * static_cast<std::int64_t>(line.quantity);
        out.subtotalCents += line.lineTotalCents;
        out.lines.push_back(std::move(line));
    }

    out.taxCents = (out.subtotalCents * taxRateBasisPoints + 5000) / 10000;
    out.totalCents = out.subtotalCents + out.taxCents;
    return out;
}

void insertOrderLinesAndSnapshots(const drogon::orm::DbClientPtr& tx,
                                  std::uint64_t restaurantId,
                                  std::uint64_t orderId,
                                  const std::vector<ComputedLine>& lines) {
    for (const auto& line : lines) {
        const std::string unitPriceDec = centsToDecimal(line.unitCents);
        const std::string lineTotalDec = centsToDecimal(line.lineTotalCents);
        const std::string varNameVal = line.variantName.value_or("");
        const std::string lineNotesVal = line.notes.value_or("");

        std::uint64_t orderItemId = 0;
        if (line.variantId.has_value()) {
            const auto oiRes = tx->execSqlSync(
                "INSERT INTO order_items (restaurant_id, order_id, item_id, variant_id, "
                "item_name_snapshot, variant_name_snapshot, unit_price_snapshot, quantity, line_total, notes) "
                "VALUES (?, ?, ?, ?, ?, NULLIF(?, ''), ?, ?, ?, NULLIF(?, ''))",
                restaurantId, orderId, line.itemId, *line.variantId,
                line.itemName, varNameVal, unitPriceDec, line.quantity, lineTotalDec, lineNotesVal);
            orderItemId = oiRes.insertId();
        } else {
            const auto oiRes = tx->execSqlSync(
                "INSERT INTO order_items (restaurant_id, order_id, item_id, variant_id, "
                "item_name_snapshot, variant_name_snapshot, unit_price_snapshot, quantity, line_total, notes) "
                "VALUES (?, ?, ?, NULL, ?, NULL, ?, ?, ?, NULLIF(?, ''))",
                restaurantId, orderId, line.itemId,
                line.itemName, unitPriceDec, line.quantity, lineTotalDec, lineNotesVal);
            orderItemId = oiRes.insertId();
        }

        for (const auto& a : line.addons) {
            tx->execSqlSync(
                "INSERT INTO order_item_addons (restaurant_id, order_item_id, addon_id, "
                "addon_name_snapshot, price_snapshot) "
                "VALUES (?, ?, ?, ?, ?)",
                restaurantId, orderItemId, a.addonId, a.name, a.priceDecimal);
        }
    }
}

std::optional<models::OrderRecord> fetchOrderHydrated(const drogon::orm::DbClientPtr& client,
                                                      std::uint64_t restaurantId,
                                                      std::uint64_t orderId) {
    const auto rows = client->execSqlSync(
        "SELECT o.order_id, o.restaurant_id, o.customer_id, o.table_id, rt.table_name, "
        "o.session_id, o.order_number, o.order_source, o.status, o.payment_status, "
        "inv.invoice_id, "
        "CAST(o.subtotal AS CHAR) AS subtotal, CAST(o.tax_amount AS CHAR) AS tax_amount, "
        "CAST(o.discount_amount AS CHAR) AS discount_amount, "
        "CAST(o.total_amount AS CHAR) AS total_amount, r.currency, o.notes, "
        "DATE_FORMAT(o.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(o.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM orders o "
        "INNER JOIN restaurants r ON r.restaurant_id = o.restaurant_id "
        "LEFT JOIN restaurant_tables rt ON rt.restaurant_id = o.restaurant_id AND rt.table_id = o.table_id "
        "LEFT JOIN invoices inv ON inv.restaurant_id = o.restaurant_id AND inv.order_id = o.order_id "
        "WHERE o.restaurant_id = ? AND o.order_id = ? LIMIT 1",
        restaurantId, orderId);
    if (rows.empty()) {
        return std::nullopt;
    }

    const auto& r = rows[0];
    models::OrderRecord ord;
    ord.orderId = r["order_id"].as<std::uint64_t>();
    ord.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    if (!r["customer_id"].isNull()) {
        ord.customerId = r["customer_id"].as<std::uint64_t>();
    }
    if (!r["table_id"].isNull()) {
        ord.tableId = r["table_id"].as<std::uint64_t>();
    }
    if (!r["table_name"].isNull()) {
        ord.tableName = r["table_name"].as<std::string>();
    }
    if (!r["session_id"].isNull()) {
        ord.sessionId = r["session_id"].as<std::uint64_t>();
    }
    ord.orderNumber = r["order_number"].as<std::string>();
    ord.orderSource = r["order_source"].as<std::string>();
    ord.status = r["status"].as<std::string>();
    ord.paymentStatus = r["payment_status"].as<std::string>();
    ord.hasInvoice = !r["invoice_id"].isNull();
    ord.subtotal = r["subtotal"].as<std::string>();
    ord.taxAmount = r["tax_amount"].as<std::string>();
    ord.discountAmount = r["discount_amount"].as<std::string>();
    ord.totalAmount = r["total_amount"].as<std::string>();
    ord.currency = r["currency"].as<std::string>();
    if (!r["notes"].isNull()) {
        ord.notes = r["notes"].as<std::string>();
    }
    ord.createdAt = r["created_at"].as<std::string>();
    ord.updatedAt = r["updated_at"].as<std::string>();

    const auto itemRows = client->execSqlSync(
        "SELECT order_item_id, item_id, variant_id, item_name_snapshot, variant_name_snapshot, "
        "CAST(unit_price_snapshot AS CHAR) AS unit_price_snapshot, quantity, "
        "CAST(line_total AS CHAR) AS line_total, notes "
        "FROM order_items WHERE restaurant_id = ? AND order_id = ? ORDER BY order_item_id ASC",
        restaurantId, orderId);

    std::unordered_map<std::uint64_t, std::size_t> itemIndex;
    for (const auto& ir : itemRows) {
        models::OrderItemRecord item;
        item.orderItemId = ir["order_item_id"].as<std::uint64_t>();
        item.itemId = ir["item_id"].as<std::uint64_t>();
        if (!ir["variant_id"].isNull()) {
            item.variantId = ir["variant_id"].as<std::uint64_t>();
        }
        item.itemNameSnapshot = ir["item_name_snapshot"].as<std::string>();
        if (!ir["variant_name_snapshot"].isNull()) {
            item.variantNameSnapshot = ir["variant_name_snapshot"].as<std::string>();
        }
        item.unitPriceSnapshot = ir["unit_price_snapshot"].as<std::string>();
        item.quantity = ir["quantity"].as<std::uint32_t>();
        item.lineTotal = ir["line_total"].as<std::string>();
        if (!ir["notes"].isNull()) {
            item.notes = ir["notes"].as<std::string>();
        }
        itemIndex[item.orderItemId] = ord.items.size();
        ord.items.push_back(std::move(item));
    }

    const auto addonRows = client->execSqlSync(
        "SELECT oia.order_item_addon_id, oia.order_item_id, oia.addon_id, "
        "oia.addon_name_snapshot, CAST(oia.price_snapshot AS CHAR) AS price_snapshot "
        "FROM order_item_addons oia "
        "INNER JOIN order_items oi ON oi.restaurant_id = oia.restaurant_id AND oi.order_item_id = oia.order_item_id "
        "WHERE oia.restaurant_id = ? AND oi.order_id = ? ORDER BY oia.order_item_addon_id ASC",
        restaurantId, orderId);
    for (const auto& ar : addonRows) {
        const auto oiId = ar["order_item_id"].as<std::uint64_t>();
        const auto idxIt = itemIndex.find(oiId);
        if (idxIt != itemIndex.end()) {
            models::OrderItemAddonSnapshot snap;
            snap.orderItemAddonId = ar["order_item_addon_id"].as<std::uint64_t>();
            if (!ar["addon_id"].isNull()) {
                snap.addonId = ar["addon_id"].as<std::uint64_t>();
            }
            snap.addonNameSnapshot = ar["addon_name_snapshot"].as<std::string>();
            snap.priceSnapshot = ar["price_snapshot"].as<std::string>();
            ord.items[idxIt->second].addons.push_back(std::move(snap));
        }
    }

    const auto histRows = client->execSqlSync(
        "SELECT history_id, old_status, new_status, changed_by_user_id, reason, "
        "DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
        "FROM order_status_history WHERE restaurant_id = ? AND order_id = ? "
        "ORDER BY history_id ASC",
        restaurantId, orderId);
    for (const auto& hr : histRows) {
        models::OrderStatusHistoryRecord h;
        h.historyId = hr["history_id"].as<std::uint64_t>();
        if (!hr["old_status"].isNull()) {
            h.oldStatus = hr["old_status"].as<std::string>();
        }
        h.newStatus = hr["new_status"].as<std::string>();
        if (!hr["changed_by_user_id"].isNull()) {
            h.changedByUserId = hr["changed_by_user_id"].as<std::uint64_t>();
        }
        if (!hr["reason"].isNull()) {
            h.reason = hr["reason"].as<std::string>();
        }
        h.createdAt = hr["created_at"].as<std::string>();
        ord.statusHistory.push_back(std::move(h));
    }

    return ord;
}

std::string serializeOrderSnapshotJson(const models::OrderRecord& order,
                                       const std::string& message) {
    Json::Value o;
    o["orderId"] = static_cast<Json::UInt64>(order.orderId);
    o["restaurantId"] = static_cast<Json::UInt64>(order.restaurantId);
    if (order.tableId.has_value()) {
        o["tableId"] = static_cast<Json::UInt64>(*order.tableId);
    }
    if (order.tableName.has_value()) {
        o["tableName"] = *order.tableName;
    }
    if (order.sessionId.has_value()) {
        o["sessionId"] = static_cast<Json::UInt64>(*order.sessionId);
    }
    o["orderNumber"] = order.orderNumber;
    o["orderSource"] = order.orderSource;
    o["status"] = order.status;
    o["paymentStatus"] = order.paymentStatus;
    o["subtotal"] = order.subtotal;
    o["taxAmount"] = order.taxAmount;
    o["discountAmount"] = order.discountAmount;
    o["totalAmount"] = order.totalAmount;
    o["currency"] = order.currency;
    if (order.notes.has_value()) {
        o["notes"] = *order.notes;
    }
    o["createdAt"] = order.createdAt;
    o["updatedAt"] = order.updatedAt;

    Json::Value itemsArr(Json::arrayValue);
    for (const auto& it : order.items) {
        Json::Value ij;
        ij["orderItemId"] = static_cast<Json::UInt64>(it.orderItemId);
        ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
        if (it.variantId.has_value()) {
            ij["variantId"] = static_cast<Json::UInt64>(*it.variantId);
        }
        ij["itemName"] = it.itemNameSnapshot;
        if (it.variantNameSnapshot.has_value()) {
            ij["variantName"] = *it.variantNameSnapshot;
        }
        ij["unitPrice"] = it.unitPriceSnapshot;
        ij["quantity"] = it.quantity;
        ij["lineTotal"] = it.lineTotal;
        if (it.notes.has_value()) {
            ij["notes"] = *it.notes;
        }
        Json::Value addonsArr(Json::arrayValue);
        for (const auto& a : it.addons) {
            Json::Value aj;
            if (a.addonId.has_value()) {
                aj["addonId"] = static_cast<Json::UInt64>(*a.addonId);
            }
            aj["addonName"] = a.addonNameSnapshot;
            aj["price"] = a.priceSnapshot;
            addonsArr.append(std::move(aj));
        }
        ij["addons"] = std::move(addonsArr);
        itemsArr.append(std::move(ij));
    }
    o["items"] = std::move(itemsArr);

    Json::Value root;
    root["message"] = message;
    root["order"] = std::move(o);
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, root);
}

std::uint64_t createKitchenTicketForOrder(const drogon::orm::DbClientPtr& tx,
                                          std::uint64_t restaurantId,
                                          std::uint64_t orderId) {
    const std::string statusPending = "PENDING";
    const auto tkRes = tx->execSqlSync(
        "INSERT INTO kitchen_tickets (restaurant_id, order_id, status, priority) "
        "VALUES (?, ?, ?, 0)",
        restaurantId, orderId, statusPending);
    const std::uint64_t ticketId = tkRes.insertId();

    tx->execSqlSync(
        "INSERT INTO kitchen_ticket_items "
        "(restaurant_id, ticket_id, order_item_id, quantity, status, notes) "
        "SELECT restaurant_id, ?, order_item_id, quantity, ?, notes "
        "FROM order_items WHERE restaurant_id = ? AND order_id = ? "
        "ORDER BY order_item_id ASC",
        ticketId, statusPending, restaurantId, orderId);

    return ticketId;
}

void syncKitchenTicketStatus(const drogon::orm::DbClientPtr& tx,
                             std::uint64_t restaurantId,
                             std::uint64_t orderId,
                             const std::string& newOrderStatus) {
    if (newOrderStatus != "ACCEPTED" && newOrderStatus != "PREPARING" &&
        newOrderStatus != "READY" && newOrderStatus != "CANCELLED") {
        return;
    }

    if (newOrderStatus == "PREPARING") {
        tx->execSqlSync(
            "UPDATE kitchen_tickets SET status = 'PREPARING', "
            "started_at = COALESCE(started_at, UTC_TIMESTAMP(3)) "
            "WHERE restaurant_id = ? AND order_id = ?",
            restaurantId, orderId);
    } else if (newOrderStatus == "READY") {
        tx->execSqlSync(
            "UPDATE kitchen_tickets SET status = 'READY', "
            "ready_at = COALESCE(ready_at, UTC_TIMESTAMP(3)) "
            "WHERE restaurant_id = ? AND order_id = ?",
            restaurantId, orderId);
    } else {
        tx->execSqlSync(
            "UPDATE kitchen_tickets SET status = ? "
            "WHERE restaurant_id = ? AND order_id = ?",
            newOrderStatus, restaurantId, orderId);
    }

    if (newOrderStatus == "PREPARING" || newOrderStatus == "READY" ||
        newOrderStatus == "CANCELLED") {
        tx->execSqlSync(
            "UPDATE kitchen_ticket_items kti "
            "INNER JOIN kitchen_tickets kt ON kt.restaurant_id = kti.restaurant_id AND kt.ticket_id = kti.ticket_id "
            "SET kti.status = ? "
            "WHERE kt.restaurant_id = ? AND kt.order_id = ?",
            newOrderStatus, restaurantId, orderId);
    }
}

std::optional<IdempotencyClaimResult> lookupCommittedIdempotency(
    const drogon::orm::DbClientPtr& client,
    const std::string& scope,
    const std::string& idempotencyKey,
    const std::string& requestHash) {
    const auto rows = client->execSqlSync(
        "SELECT request_hash, response_status, response_json "
        "FROM idempotency_keys "
        "WHERE scope = ? AND idempotency_key = ? AND response_status > 0 LIMIT 1",
        scope, idempotencyKey);
    if (rows.empty()) {
        return std::nullopt;
    }

    IdempotencyClaimResult res;
    if (rows[0]["request_hash"].as<std::string>() != requestHash) {
        res.status = IdempotencyClaimStatus::Conflict;
        res.replayStatus = 409;
        return res;
    }

    res.status = IdempotencyClaimStatus::Replay;
    res.replayStatus = rows[0]["response_status"].as<std::uint16_t>();
    res.replayJson = rows[0]["response_json"].as<std::string>();
    return res;
}

IdempotencyClaimResult claimOrReplayIdempotency(
    TransactionScope& tx,
    const drogon::orm::DbClientPtr& client,
    const std::string& scope,
    const std::string& idempotencyKey,
    const std::string& requestHash) {
    try {
        tx->execSqlSync(
            "INSERT INTO idempotency_keys "
            "(scope, idempotency_key, request_hash, response_status, response_json) "
            "VALUES (?, ?, ?, 0, JSON_OBJECT())",
            scope, idempotencyKey, requestHash);
        return {IdempotencyClaimStatus::Claimed, 0, ""};
    } catch (const drogon::orm::DrogonDbException& ex) {
        const auto* sqlError = dynamic_cast<const drogon::orm::SqlError*>(&ex.base());
        if (sqlError == nullptr || sqlError->errcode() != 1062) {
            throw;
        }
    }

    // Avoid reading via the old repeatable-read snapshot after the winner commits.
    tx.rollback();
    if (auto existing = lookupCommittedIdempotency(client, scope, idempotencyKey, requestHash)) {
        return std::move(*existing);
    }
    throw std::runtime_error("Duplicate idempotency key has no committed response");
}

void finalizeIdempotencySlotLocked(
    const drogon::orm::DbClientPtr& tx,
    const std::string& scope,
    const std::string& idempotencyKey,
    std::uint16_t responseStatus,
    const std::string& responseJson) {
    const auto result = tx->execSqlSync(
        "UPDATE idempotency_keys SET response_status = ?, response_json = ? "
        "WHERE scope = ? AND idempotency_key = ? AND response_status = 0",
        responseStatus, responseJson, scope, idempotencyKey);
    if (result.affectedRows() != 1) {
        throw std::runtime_error("Failed to finalize claimed idempotency key");
    }
}

}  // namespace restaurant::repositories::order_sql
