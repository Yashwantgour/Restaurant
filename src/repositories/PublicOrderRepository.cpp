#include "repositories/PublicOrderRepository.h"

#include "models/PublicDiningSessionLifetime.h"
#include "repositories/OrderSqlHelper.h"

#include <drogon/orm/Exception.h>
#include <json/json.h>

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace restaurant::repositories {
namespace {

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

std::int64_t taxRateToBasisPoints(const std::string& rateStr) {
    // tax_rate_percent "5.00" means 5.00%, so 100x cents = 500 basis points out of 10000
    return decimalToCents(rateStr);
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

std::string serializeOrderSnapshotJson(const models::OrderRecord& order) {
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
    root["message"] = "Order placed";
    root["order"] = std::move(o);
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, root);
}

std::optional<models::OrderRecord> fetchOrderHydrated(const drogon::orm::DbClientPtr& client,
                                                      std::uint64_t restaurantId,
                                                      std::uint64_t orderId) {
    const auto rows = client->execSqlSync(
        "SELECT o.order_id, o.restaurant_id, o.customer_id, o.table_id, rt.table_name, "
        "o.session_id, o.order_number, o.order_source, o.status, o.payment_status, "
        "CAST(o.subtotal AS CHAR) AS subtotal, CAST(o.tax_amount AS CHAR) AS tax_amount, "
        "CAST(o.discount_amount AS CHAR) AS discount_amount, "
        "CAST(o.total_amount AS CHAR) AS total_amount, r.currency, o.notes, "
        "DATE_FORMAT(o.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(o.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM orders o "
        "INNER JOIN restaurants r ON r.restaurant_id = o.restaurant_id "
        "LEFT JOIN restaurant_tables rt ON rt.restaurant_id = o.restaurant_id AND rt.table_id = o.table_id "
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

// MySQL provides the reference time at its DATETIME(3) precision. Keep the
// duration policy in publicSessionLifetime so all authorization paths agree.
const std::string kSessionLifetimeColumns =
    "ds.status AS session_status, "
    "TIMESTAMPDIFF(MICROSECOND, ds.opened_at, UTC_TIMESTAMP(3)) AS open_age_us, "
    "TIMESTAMPDIFF(MICROSECOND, ds.closed_at, UTC_TIMESTAMP(3)) AS close_age_us ";

models::PublicSessionLifetime sessionLifetime(const drogon::orm::Row& row) {
    using std::chrono::microseconds;
    std::optional<microseconds> ageSinceClose;
    if (!row["close_age_us"].isNull()) {
        ageSinceClose = microseconds{row["close_age_us"].as<std::int64_t>()};
    }
    return models::publicSessionLifetime(row["session_status"].as<std::string>(),
                                        microseconds{row["open_age_us"].as<std::int64_t>()},
                                        ageSinceClose);
}

std::optional<PlacePublicOrderRepoResult> rejectNonOpenSession(const drogon::orm::Row& row) {
    const auto lifetime = sessionLifetime(row);
    if (lifetime == models::PublicSessionLifetime::Open) {
        return std::nullopt;
    }
    if (lifetime == models::PublicSessionLifetime::ClosedGrace) {
        return PlacePublicOrderRepoResult{
            PublicOrderRepoStatus::SessionClosed, std::nullopt, 409, "", false};
    }
    return PlacePublicOrderRepoResult{
        PublicOrderRepoStatus::SessionExpired, std::nullopt, 401, "", false};
}

PlacePublicOrderRepoResult authorizeOrderReplay(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    const models::PlacePublicOrderInput& input,
    const order_sql::IdempotencyClaimResult& replay) {
    const bool usesSession = input.sessionTokenHash.has_value();
    const auto context = usesSession
        ? client->execSqlSync(
            "SELECT t.table_id, t.status AS table_status, ds.session_id, " + kSessionLifetimeColumns +
            "FROM restaurants r JOIN restaurant_tables t ON t.restaurant_id = r.restaurant_id "
            "JOIN dining_sessions ds ON ds.restaurant_id = t.restaurant_id AND ds.table_id = t.table_id "
            "WHERE r.restaurant_id = ? AND r.slug = ? AND r.status = 'ACTIVE' "
            "AND ds.session_token_hash = ? LIMIT 1",
            restaurantId, input.slug, *input.sessionTokenHash)
        : client->execSqlSync(
            "SELECT t.table_id, t.status AS table_status FROM restaurants r "
            "JOIN restaurant_tables t ON t.restaurant_id = r.restaurant_id "
            "WHERE r.restaurant_id = ? AND r.slug = ? AND r.status = 'ACTIVE' "
            "AND t.qr_token_hash = ? LIMIT 1",
            restaurantId, input.slug, input.qrTokenHash.value_or(""));
    if (context.empty()) {
        return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
    }
    if (usesSession) {
        if (const auto rejected = rejectNonOpenSession(context[0])) {
            return *rejected;
        }
    }
    if (context[0]["table_status"].as<std::string>() == "INACTIVE") {
        return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt, 404, "", false};
    }
    if (replay.status == order_sql::IdempotencyClaimStatus::Conflict) {
        return {PublicOrderRepoStatus::IdempotencyConflict, std::nullopt, 409, "", false};
    }
    if (!usesSession && (!input.recoverableQrSession || !input.generatedSessionTokenHash)) {
        return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
    }

    Json::CharReaderBuilder builder;
    const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    Json::Value snapshot;
    const auto& json = replay.replayJson;
    if (!reader->parse(json.data(), json.data() + json.size(), &snapshot, nullptr) ||
        !snapshot.isObject() || !snapshot["order"].isObject()) {
        throw std::runtime_error("Invalid stored public order response");
    }
    const auto& order = snapshot["order"];
    if (!order["orderId"].isUInt64() || !order["tableId"].isUInt64() ||
        !order["sessionId"].isUInt64()) {
        throw std::runtime_error("Stored public order response has no dining context");
    }
    const auto tableId = context[0]["table_id"].as<std::uint64_t>();
    if (order["tableId"].asUInt64() != tableId ||
        (usesSession && order["sessionId"].asUInt64() != context[0]["session_id"].as<std::uint64_t>())) {
        return {PublicOrderRepoStatus::IdempotencyConflict, std::nullopt, 409, "", false};
    }

    if (!usesSession) {
        // Recheck the QR and original order/session together before releasing the credential.
        const auto tracking = client->execSqlSync(
            "SELECT " + kSessionLifetimeColumns +
            "FROM orders o JOIN restaurants r ON r.restaurant_id = o.restaurant_id "
            "JOIN dining_sessions ds ON ds.restaurant_id = o.restaurant_id "
            "AND ds.session_id = o.session_id AND ds.table_id = o.table_id "
            "JOIN restaurant_tables t ON t.restaurant_id = ds.restaurant_id AND t.table_id = ds.table_id "
            "WHERE o.restaurant_id = ? AND o.order_id = ? AND o.table_id = ? AND o.session_id = ? "
            "AND r.slug = ? AND r.status = 'ACTIVE' AND t.status <> 'INACTIVE' "
            "AND t.qr_token_hash = ? AND ds.session_token_hash = ? LIMIT 1",
            restaurantId, order["orderId"].asUInt64(), tableId, order["sessionId"].asUInt64(),
            input.slug, *input.qrTokenHash, *input.generatedSessionTokenHash);
        if (tracking.empty()) {
            return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
        }
        if (const auto rejected = rejectNonOpenSession(tracking[0])) {
            if (rejected->status == PublicOrderRepoStatus::SessionClosed) {
                return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
            }
            return *rejected;
        }
    }
    return {PublicOrderRepoStatus::IdempotencyReplay, std::nullopt,
            replay.replayStatus, replay.replayJson, false, !usesSession};
}

}  // namespace

MySqlPublicOrderRepository::MySqlPublicOrderRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument(
            "MySqlPublicOrderRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlPublicOrderRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::optional<models::PublicMenuPayload> MySqlPublicOrderRepository::getPublicMenuBySlug(
    const std::string& slug) {
    const auto client = db();
    const auto restRows = client->execSqlSync(
        "SELECT restaurant_id, slug, restaurant_name, restaurant_type, logo_url, currency, "
        "CAST(tax_rate_percent AS CHAR) AS tax_rate_percent "
        "FROM restaurants WHERE slug = ? AND status = 'ACTIVE' LIMIT 1",
        slug);
    if (restRows.empty()) {
        return std::nullopt;
    }

    const std::uint64_t restaurantId = restRows[0]["restaurant_id"].as<std::uint64_t>();
    models::PublicMenuPayload payload;
    payload.slug = restRows[0]["slug"].as<std::string>();
    payload.restaurantName = restRows[0]["restaurant_name"].as<std::string>();
    payload.restaurantType = restRows[0]["restaurant_type"].as<std::string>();
    if (!restRows[0]["logo_url"].isNull()) {
        payload.logoUrl = restRows[0]["logo_url"].as<std::string>();
    }
    payload.currency = restRows[0]["currency"].as<std::string>();
    payload.taxRatePercent = restRows[0]["tax_rate_percent"].as<std::string>();

    const auto catRows = client->execSqlSync(
        "SELECT category_id, name, display_order FROM menu_categories "
        "WHERE restaurant_id = ? AND is_active = 1 "
        "ORDER BY display_order ASC, category_id ASC",
        restaurantId);

    std::unordered_map<std::uint64_t, std::size_t> catIdx;
    for (const auto& cr : catRows) {
        models::PublicMenuCategory cat;
        cat.categoryId = cr["category_id"].as<std::uint64_t>();
        cat.name = cr["name"].as<std::string>();
        cat.displayOrder = cr["display_order"].as<int>();
        catIdx[cat.categoryId] = payload.categories.size();
        payload.categories.push_back(std::move(cat));
    }

    const auto itemRows = client->execSqlSync(
        "SELECT mi.item_id, mi.category_id, mc.name AS category_name, mi.name, mi.description, "
        "CAST(mi.price AS CHAR) AS price, mi.image_url, mi.availability_status, mi.dietary_label "
        "FROM menu_items mi "
        "INNER JOIN menu_categories mc ON mc.restaurant_id = mi.restaurant_id AND mc.category_id = mi.category_id "
        "WHERE mi.restaurant_id = ? AND mc.is_active = 1 AND mi.availability_status <> 'UNAVAILABLE' "
        "ORDER BY mc.display_order ASC, mi.item_id ASC",
        restaurantId);

    std::unordered_map<std::uint64_t, std::pair<std::size_t, std::size_t>> itemPos;
    for (const auto& ir : itemRows) {
        const auto cid = ir["category_id"].as<std::uint64_t>();
        const auto cIt = catIdx.find(cid);
        if (cIt == catIdx.end()) {
            continue;
        }
        models::MenuItemRecord item;
        item.itemId = ir["item_id"].as<std::uint64_t>();
        item.categoryId = cid;
        item.categoryName = ir["category_name"].as<std::string>();
        item.name = ir["name"].as<std::string>();
        if (!ir["description"].isNull()) {
            item.description = ir["description"].as<std::string>();
        }
        item.price = ir["price"].as<std::string>();
        if (!ir["image_url"].isNull()) {
            item.imageUrl = ir["image_url"].as<std::string>();
        }
        item.availabilityStatus = ir["availability_status"].as<std::string>();
        item.dietaryLabel = ir["dietary_label"].as<std::string>();

        const std::size_t catSlot = cIt->second;
        const std::size_t itemSlot = payload.categories[catSlot].items.size();
        itemPos[item.itemId] = {catSlot, itemSlot};
        payload.categories[catSlot].items.push_back(std::move(item));
    }

    if (!itemPos.empty()) {
        const auto varRows = client->execSqlSync(
            "SELECT variant_id, item_id, name, CAST(price_delta AS CHAR) AS price_delta "
            "FROM item_variants WHERE restaurant_id = ? AND is_active = 1 ORDER BY variant_id ASC",
            restaurantId);
        for (const auto& vr : varRows) {
            const auto posIt = itemPos.find(vr["item_id"].as<std::uint64_t>());
            if (posIt != itemPos.end()) {
                models::ItemVariantRecord v;
                v.variantId = vr["variant_id"].as<std::uint64_t>();
                v.itemId = vr["item_id"].as<std::uint64_t>();
                v.name = vr["name"].as<std::string>();
                v.priceDelta = vr["price_delta"].as<std::string>();
                v.isActive = true;
                payload.categories[posIt->second.first]
                    .items[posIt->second.second]
                    .variants.push_back(std::move(v));
            }
        }

        const auto addonRows = client->execSqlSync(
            "SELECT ia.item_id, ao.addon_id, ao.name, CAST(ao.price AS CHAR) AS price "
            "FROM item_addons ia "
            "INNER JOIN add_ons ao ON ao.restaurant_id = ia.restaurant_id AND ao.addon_id = ia.addon_id "
            "WHERE ia.restaurant_id = ? AND ao.is_active = 1 ORDER BY ao.name ASC",
            restaurantId);
        for (const auto& ar : addonRows) {
            const auto posIt = itemPos.find(ar["item_id"].as<std::uint64_t>());
            if (posIt != itemPos.end()) {
                models::AddOnRecord a;
                a.addonId = ar["addon_id"].as<std::uint64_t>();
                a.name = ar["name"].as<std::string>();
                a.price = ar["price"].as<std::string>();
                a.isActive = true;
                payload.categories[posIt->second.first]
                    .items[posIt->second.second]
                    .addOns.push_back(std::move(a));
            }
        }
    }

    return payload;
}

PublicSessionOpenRepoResult MySqlPublicOrderRepository::openPublicTableSession(
    const std::string& slug,
    const std::string& qrTokenHash,
    const std::string& sessionTokenHash) {
    const auto client = db();
    return executeWithDeadlockRetry([&]() -> PublicSessionOpenRepoResult {
        TransactionScope tx(client);
        try {
            const auto rows = tx->execSqlSync(
                "SELECT r.restaurant_id, r.status AS rest_status, rt.table_id, rt.table_name, "
                "rt.status AS table_status "
                "FROM restaurants r "
                "INNER JOIN restaurant_tables rt ON rt.restaurant_id = r.restaurant_id "
                "WHERE r.slug = ? AND rt.qr_token_hash = ? LIMIT 1 FOR UPDATE",
                slug, qrTokenHash);
            if (rows.empty()) {
                tx.rollback();
                return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt};
            }
            const std::string restStatus = rows[0]["rest_status"].as<std::string>();
            const std::string tblStatus = rows[0]["table_status"].as<std::string>();
            if (restStatus != "ACTIVE" || tblStatus == "INACTIVE") {
                tx.rollback();
                return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt};
            }

            const auto restaurantId = rows[0]["restaurant_id"].as<std::uint64_t>();
            const auto tableId = rows[0]["table_id"].as<std::uint64_t>();
            const std::string tableName = rows[0]["table_name"].as<std::string>();

            const auto ins = tx->execSqlSync(
                "INSERT INTO dining_sessions (restaurant_id, table_id, session_token_hash, status) "
                "VALUES (?, ?, ?, 'OPEN')",
                restaurantId, tableId, sessionTokenHash);
            const auto sessionId = ins.insertId();

            if (tblStatus != "OCCUPIED") {
                const std::string occ = "OCCUPIED";
                tx->execSqlSync(
                    "UPDATE restaurant_tables SET status = ? WHERE restaurant_id = ? AND table_id = ?",
                    occ, restaurantId, tableId);
            }

            const std::string action = "PUBLIC_DINING_SESSION_OPENED";
            const std::string entType = "dining_sessions";
            const std::string entId = std::to_string(sessionId);
            tx->execSqlSync(
                "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
                "VALUES (?, NULL, ?, ?, ?, JSON_OBJECT('tableId', ?))",
                restaurantId, action, entType, entId, tableId);

            const auto sRow = tx->execSqlSync(
                "SELECT DATE_FORMAT(opened_at, '%Y-%m-%dT%H:%i:%sZ') AS opened_at "
                "FROM dining_sessions WHERE session_id = ? LIMIT 1",
                sessionId);

            models::DiningSessionRecord rec;
            rec.sessionId = sessionId;
            rec.restaurantId = restaurantId;
            rec.tableId = tableId;
            rec.tableName = tableName;
            rec.status = "OPEN";
            rec.openedAt = sRow.empty() ? "" : sRow[0]["opened_at"].as<std::string>();

            tx.commit();
            return {PublicOrderRepoStatus::Ok, std::move(rec)};
        } catch (...) {
            tx.rollback();
            throw;
        }
    });
}

PlacePublicOrderRepoResult MySqlPublicOrderRepository::placePublicOrder(
    const models::PlacePublicOrderInput& input,
    const std::string& generatedOrderNumber) {
    const auto client = db();
    const bool hasIdempotencyKey =
        input.idempotencyKey.has_value() && !input.idempotencyKey->empty();

    if (hasIdempotencyKey) {
        const auto preRestRows = client->execSqlSync(
            "SELECT restaurant_id, status FROM restaurants WHERE slug = ? LIMIT 1",
            input.slug);
        if (preRestRows.empty() || preRestRows[0]["status"].as<std::string>() != "ACTIVE") {
            return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt, 404, "", false};
        }
        const std::string preScope =
            "public:order:" + std::to_string(preRestRows[0]["restaurant_id"].as<std::uint64_t>());
        if (const auto pre = order_sql::lookupCommittedIdempotency(
                client, preScope, *input.idempotencyKey, input.requestHash);
            pre.has_value()) {
            return authorizeOrderReplay(
                client, preRestRows[0]["restaurant_id"].as<std::uint64_t>(), input, *pre);
        }
    }

    return executeWithDeadlockRetry([&]() -> PlacePublicOrderRepoResult {
        TransactionScope tx(client);
        try {
            const auto restRows = tx->execSqlSync(
                "SELECT restaurant_id, status, currency, CAST(tax_rate_percent AS CHAR) AS tax_rate_percent "
                "FROM restaurants WHERE slug = ? LIMIT 1",
                input.slug);
            if (restRows.empty() || restRows[0]["status"].as<std::string>() != "ACTIVE") {
                tx.rollback();
                return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt, 404, "", false};
            }

            const auto restaurantId = restRows[0]["restaurant_id"].as<std::uint64_t>();
            const auto taxBps =
                taxRateToBasisPoints(restRows[0]["tax_rate_percent"].as<std::string>());
            const std::string idemScope = "public:order:" + std::to_string(restaurantId);

            if (hasIdempotencyKey) {
                const auto claim = order_sql::claimOrReplayIdempotency(
                    tx, client, idemScope, *input.idempotencyKey, input.requestHash);
                if (claim.status != order_sql::IdempotencyClaimStatus::Claimed) {
                    return authorizeOrderReplay(client, restaurantId, input, claim);
                }
            }

            std::uint64_t tableId = 0;
            std::uint64_t sessionId = 0;
            bool openedNewSession = false;

            if (input.sessionTokenHash.has_value()) {
                const auto sRows = tx->execSqlSync(
                    "SELECT ds.session_id, ds.table_id, rt.status AS table_status, " +
                    kSessionLifetimeColumns +
                    "FROM dining_sessions ds "
                    "INNER JOIN restaurant_tables rt ON rt.restaurant_id = ds.restaurant_id AND rt.table_id = ds.table_id "
                    "WHERE ds.restaurant_id = ? AND ds.session_token_hash = ? LIMIT 1 FOR UPDATE",
                    restaurantId, *input.sessionTokenHash);
                if (sRows.empty()) {
                    tx.rollback();
                    return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 404, "", false};
                }
                if (const auto rejected = rejectNonOpenSession(sRows[0])) {
                    tx.rollback();
                    return *rejected;
                }
                if (sRows[0]["table_status"].as<std::string>() == "INACTIVE") {
                    tx.rollback();
                    return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt, 404, "", false};
                }
                sessionId = sRows[0]["session_id"].as<std::uint64_t>();
                tableId = sRows[0]["table_id"].as<std::uint64_t>();
            } else if (input.qrTokenHash.has_value() && input.generatedSessionTokenHash.has_value()) {
                const auto tRows = tx->execSqlSync(
                    "SELECT table_id, status FROM restaurant_tables "
                    "WHERE restaurant_id = ? AND qr_token_hash = ? LIMIT 1 FOR UPDATE",
                    restaurantId, *input.qrTokenHash);
                if (tRows.empty()) {
                    tx.rollback();
                    return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 404, "", false};
                }
                const std::string tStatus = tRows[0]["status"].as<std::string>();
                if (tStatus == "INACTIVE") {
                    tx.rollback();
                    return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt, 404, "", false};
                }
                tableId = tRows[0]["table_id"].as<std::uint64_t>();

                const auto insSess = tx->execSqlSync(
                    "INSERT INTO dining_sessions (restaurant_id, table_id, session_token_hash, status) "
                    "VALUES (?, ?, ?, 'OPEN')",
                    restaurantId, tableId, *input.generatedSessionTokenHash);
                sessionId = insSess.insertId();
                openedNewSession = true;

                if (tStatus != "OCCUPIED") {
                    const std::string occ = "OCCUPIED";
                    tx->execSqlSync(
                        "UPDATE restaurant_tables SET status = ? WHERE restaurant_id = ? AND table_id = ?",
                        occ, restaurantId, tableId);
                }
            } else {
                tx.rollback();
                return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 400, "", false};
            }

            std::optional<std::uint64_t> customerId;
            if (input.customer.has_value()) {
                const std::string phoneVal = input.customer->phone.value_or("");
                const std::string emailVal = input.customer->email.value_or("");
                const auto cRes = tx->execSqlSync(
                    "INSERT INTO customers (restaurant_id, name, phone, email) "
                    "VALUES (?, ?, NULLIF(?, ''), NULLIF(?, ''))",
                    restaurantId, input.customer->name, phoneVal, emailVal);
                customerId = cRes.insertId();
            }

            struct ComputedAddon {
                std::uint64_t addonId{0};
                std::string name;
                std::string priceDecimal;
                std::int64_t priceCents{0};
            };
            struct ComputedLine {
                std::uint64_t itemId{0};
                std::optional<std::uint64_t> variantId;
                std::string itemName;
                std::optional<std::string> variantName;
                std::int64_t unitCents{0};
                std::uint32_t quantity{1};
                std::int64_t lineTotalCents{0};
                std::optional<std::string> notes;
                std::vector<ComputedAddon> addons;
            };

            std::vector<ComputedLine> computedLines;
            computedLines.reserve(input.items.size());
            std::int64_t subtotalCents = 0;

            for (const auto& lineReq : input.items) {
                const auto itemRows = tx->execSqlSync(
                    "SELECT item_id, name, CAST(price AS CHAR) AS price, availability_status "
                    "FROM menu_items WHERE restaurant_id = ? AND item_id = ? LIMIT 1",
                    restaurantId, lineReq.itemId);
                if (itemRows.empty()) {
                    tx.rollback();
                    return {PublicOrderRepoStatus::InvalidMenuSelection, std::nullopt, 400, "", false};
                }
                if (itemRows[0]["availability_status"].as<std::string>() != "AVAILABLE") {
                    tx.rollback();
                    return {PublicOrderRepoStatus::ItemUnavailable, std::nullopt, 409, "", false};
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
                        tx.rollback();
                        return {PublicOrderRepoStatus::InvalidMenuSelection, std::nullopt, 400, "", false};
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
                        tx.rollback();
                        return {PublicOrderRepoStatus::InvalidMenuSelection, std::nullopt, 400, "", false};
                    }
                    ComputedAddon ca;
                    ca.addonId = addonId;
                    ca.name = aoRows[0]["name"].as<std::string>();
                    ca.priceDecimal = aoRows[0]["price"].as<std::string>();
                    ca.priceCents = decimalToCents(ca.priceDecimal);
                    addonSumCents += ca.priceCents;
                    line.addons.push_back(std::move(ca));
                }

                line.lineTotalCents =
                    (line.unitCents + addonSumCents) * static_cast<std::int64_t>(line.quantity);
                subtotalCents += line.lineTotalCents;
                computedLines.push_back(std::move(line));
            }

            const std::int64_t taxCents = (subtotalCents * taxBps + 5000) / 10000;
            const std::int64_t totalCents = subtotalCents + taxCents;

            const std::string subtotalDec = centsToDecimal(subtotalCents);
            const std::string taxDec = centsToDecimal(taxCents);
            const std::string discountDec = "0.00";
            const std::string totalDec = centsToDecimal(totalCents);
            const std::string orderNotes = input.notes.value_or("");
            const std::string source = "QR_CUSTOMER";
            const std::string statusPlaced = "PLACED";
            const std::string payUnpaid = "UNPAID";

            std::uint64_t orderId = 0;
            if (customerId.has_value()) {
                const auto oRes = tx->execSqlSync(
                    "INSERT INTO orders (restaurant_id, customer_id, table_id, session_id, order_number, "
                    "order_source, status, payment_status, subtotal, tax_amount, discount_amount, total_amount, notes) "
                    "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, NULLIF(?, ''))",
                    restaurantId, *customerId, tableId, sessionId, generatedOrderNumber,
                    source, statusPlaced, payUnpaid, subtotalDec, taxDec, discountDec, totalDec, orderNotes);
                orderId = oRes.insertId();
            } else {
                const auto oRes = tx->execSqlSync(
                    "INSERT INTO orders (restaurant_id, customer_id, table_id, session_id, order_number, "
                    "order_source, status, payment_status, subtotal, tax_amount, discount_amount, total_amount, notes) "
                    "VALUES (?, NULL, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, NULLIF(?, ''))",
                    restaurantId, tableId, sessionId, generatedOrderNumber,
                    source, statusPlaced, payUnpaid, subtotalDec, taxDec, discountDec, totalDec, orderNotes);
                orderId = oRes.insertId();
            }

            for (const auto& line : computedLines) {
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

            order_sql::createKitchenTicketForOrder(tx.tx(), restaurantId, orderId);

            const auto invRes = order_sql::syncInventoryForOrderLifecycleLocked(
                tx.tx(), restaurantId, orderId, statusPlaced, std::nullopt);
            if (!invRes.ok) {
                tx.rollback();
                return {PublicOrderRepoStatus::ItemUnavailable, std::nullopt, 409, "", false};
            }

            const std::string reason = "Customer placed QR order";
            tx->execSqlSync(
                "INSERT INTO order_status_history (restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                "VALUES (?, ?, NULL, ?, NULL, ?)",
                restaurantId, orderId, statusPlaced, reason);

            const std::string auditAction = "ORDER_PLACED";
            const std::string auditEnt = "orders";
            const std::string auditEntId = std::to_string(orderId);
            tx->execSqlSync(
                "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
                "VALUES (?, NULL, ?, ?, ?, JSON_OBJECT('orderNumber', ?, 'totalAmount', ?))",
                restaurantId, auditAction, auditEnt, auditEntId, generatedOrderNumber, totalDec);

            auto hydrated = fetchOrderHydrated(tx.tx(), restaurantId, orderId);
            if (!hydrated.has_value()) {
                tx.rollback();
                throw std::runtime_error("Failed to reload created order");
            }

            if (hasIdempotencyKey) {
                const std::uint16_t status201 = 201;
                const std::string respJson = serializeOrderSnapshotJson(*hydrated);
                order_sql::finalizeIdempotencySlotLocked(
                    tx.tx(), idemScope, *input.idempotencyKey, status201, respJson);
            }

            // The initial locking read can wait, and pricing/writes take time.
            // Check the existing session against the database clock once more before commit.
            if (!openedNewSession) {
                const auto finalSession = tx->execSqlSync(
                    "SELECT " + kSessionLifetimeColumns +
                    "FROM dining_sessions ds WHERE ds.restaurant_id = ? AND ds.session_id = ? FOR UPDATE",
                    restaurantId, sessionId);
                if (finalSession.empty()) {
                    throw std::runtime_error("Dining session disappeared before order commit");
                }
                if (const auto rejected = rejectNonOpenSession(finalSession[0])) {
                    tx.rollback();
                    return *rejected;
                }
            }
            tx.commit();
            return {PublicOrderRepoStatus::Ok, std::move(hydrated), 201, "", openedNewSession};
        } catch (...) {
            tx.rollback();
            throw;
        }
    });
}

FindPublicOrderRepoResult MySqlPublicOrderRepository::findPublicOrder(
    const std::string& slug,
    std::uint64_t orderId,
    const std::string& sessionTokenHash) {
    const auto client = db();
    const auto rows = client->execSqlSync(
        "SELECT o.restaurant_id, " + kSessionLifetimeColumns +
        "FROM orders o "
        "INNER JOIN restaurants r ON r.restaurant_id = o.restaurant_id "
        "INNER JOIN dining_sessions ds ON ds.restaurant_id = o.restaurant_id AND ds.session_id = o.session_id "
        "WHERE r.slug = ? AND r.status = 'ACTIVE' AND o.order_id = ? "
        "AND ds.session_token_hash = ? LIMIT 1",
        slug, orderId, sessionTokenHash);
    if (rows.empty()) {
        return {};
    }
    if (sessionLifetime(rows[0]) == models::PublicSessionLifetime::Expired) {
        return {PublicOrderRepoStatus::SessionExpired, std::nullopt};
    }
    auto order = fetchOrderHydrated(client, rows[0]["restaurant_id"].as<std::uint64_t>(), orderId);
    if (!order) {
        return {};
    }
    return {PublicOrderRepoStatus::Ok, std::move(order)};
}

}  // namespace restaurant::repositories
