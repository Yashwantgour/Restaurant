#include "repositories/OrderRepository.h"

#include "repositories/OrderSqlHelper.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace restaurant::repositories {

bool isAllowedOrderTransition(const std::string& currentStatus,
                              const std::string& nextStatus) noexcept {
    if (currentStatus == "PLACED") {
        return nextStatus == "ACCEPTED" || nextStatus == "CANCELLED";
    }
    if (currentStatus == "ACCEPTED") {
        return nextStatus == "PREPARING" || nextStatus == "CANCELLED";
    }
    if (currentStatus == "PREPARING") {
        return nextStatus == "READY";
    }
    if (currentStatus == "READY") {
        return nextStatus == "SERVED";
    }
    if (currentStatus == "SERVED") {
        return nextStatus == "COMPLETED";
    }
    return false;
}

MySqlOrderRepository::MySqlOrderRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlOrderRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlOrderRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::vector<models::OrderRecord> MySqlOrderRepository::listOrders(
    std::uint64_t restaurantId,
    const std::optional<std::string>& statusFilter,
    std::optional<std::uint64_t> tableIdFilter) {
    const auto client = db();
    const std::string st = statusFilter.value_or("");
    const std::uint64_t tid = tableIdFilter.value_or(0);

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
        "WHERE o.restaurant_id = ? "
        "  AND (? = '' OR o.status = ?) "
        "  AND (? = 0 OR o.table_id = ?) "
        "ORDER BY o.order_id DESC LIMIT 200",
        restaurantId, st, st, tid, tid);

    std::vector<models::OrderRecord> out;
    out.reserve(rows.size());
    std::unordered_map<std::uint64_t, std::size_t> orderIdxById;
    orderIdxById.reserve(rows.size());
    std::uint64_t minOrderId = 0;
    std::uint64_t maxOrderId = 0;

    for (const auto& r : rows) {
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

        if (minOrderId == 0 || ord.orderId < minOrderId) {
            minOrderId = ord.orderId;
        }
        maxOrderId = std::max(maxOrderId, ord.orderId);
        orderIdxById[ord.orderId] = out.size();
        out.push_back(std::move(ord));
    }

    if (!out.empty()) {
        const auto itemRows = client->execSqlSync(
            "SELECT order_id, order_item_id, item_id, variant_id, item_name_snapshot, "
            "variant_name_snapshot, CAST(unit_price_snapshot AS CHAR) AS unit_price_snapshot, "
            "quantity, CAST(line_total AS CHAR) AS line_total, notes "
            "FROM order_items "
            "WHERE restaurant_id = ? AND order_id BETWEEN ? AND ? "
            "ORDER BY order_item_id ASC",
            restaurantId, minOrderId, maxOrderId);

        std::unordered_map<std::uint64_t, std::pair<std::size_t, std::size_t>> itemLocById;
        itemLocById.reserve(itemRows.size());
        for (const auto& ir : itemRows) {
            const auto oid = ir["order_id"].as<std::uint64_t>();
            const auto oIt = orderIdxById.find(oid);
            if (oIt == orderIdxById.end()) {
                continue;
            }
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
            const std::size_t ordIdx = oIt->second;
            const std::size_t itemIdx = out[ordIdx].items.size();
            itemLocById[item.orderItemId] = {ordIdx, itemIdx};
            out[ordIdx].items.push_back(std::move(item));
        }

        if (!itemLocById.empty()) {
            const auto addonRows = client->execSqlSync(
                "SELECT oia.order_item_addon_id, oia.order_item_id, oia.addon_id, "
                "oia.addon_name_snapshot, CAST(oia.price_snapshot AS CHAR) AS price_snapshot "
                "FROM order_item_addons oia "
                "INNER JOIN order_items oi ON oi.restaurant_id = oia.restaurant_id "
                "  AND oi.order_item_id = oia.order_item_id "
                "WHERE oia.restaurant_id = ? AND oi.order_id BETWEEN ? AND ? "
                "ORDER BY oia.order_item_addon_id ASC",
                restaurantId, minOrderId, maxOrderId);
            for (const auto& ar : addonRows) {
                const auto oiId = ar["order_item_id"].as<std::uint64_t>();
                const auto locIt = itemLocById.find(oiId);
                if (locIt == itemLocById.end()) {
                    continue;
                }
                models::OrderItemAddonSnapshot snap;
                snap.orderItemAddonId = ar["order_item_addon_id"].as<std::uint64_t>();
                if (!ar["addon_id"].isNull()) {
                    snap.addonId = ar["addon_id"].as<std::uint64_t>();
                }
                snap.addonNameSnapshot = ar["addon_name_snapshot"].as<std::string>();
                snap.priceSnapshot = ar["price_snapshot"].as<std::string>();
                out[locIt->second.first].items[locIt->second.second].addons.push_back(
                    std::move(snap));
            }
        }
    }
    return out;
}

std::optional<models::OrderRecord> MySqlOrderRepository::findOrderById(
    std::uint64_t restaurantId,
    std::uint64_t orderId) {
    return order_sql::fetchOrderHydrated(db(), restaurantId, orderId);
}

CreateStaffOrderRepoResult MySqlOrderRepository::createStaffOrder(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const CreateStaffOrderInput& input,
    const std::string& generatedOrderNumber) {
    const auto client = db();
    const bool hasIdempotencyKey =
        input.idempotencyKey.has_value() && !input.idempotencyKey->empty();
    const std::string idemScope = "staff:order:" + std::to_string(restaurantId);

    if (hasIdempotencyKey) {
        if (const auto pre = order_sql::lookupCommittedIdempotency(
                client, idemScope, *input.idempotencyKey, input.requestHash);
            pre.has_value()) {
            if (pre->status == order_sql::IdempotencyClaimStatus::Conflict) {
                return {OrderRepoStatus::IdempotencyConflict, std::nullopt, 409, ""};
            }
            return {OrderRepoStatus::IdempotencyReplay, std::nullopt,
                    pre->replayStatus, pre->replayJson};
        }
    }

    return executeWithDeadlockRetry([&]() -> CreateStaffOrderRepoResult {
        TransactionScope tx(client);
        try {
            const auto restRows = tx->execSqlSync(
                "SELECT CAST(tax_rate_percent AS CHAR) AS tax_rate_percent "
                "FROM restaurants WHERE restaurant_id = ? LIMIT 1",
                restaurantId);
            if (restRows.empty()) {
                tx.rollback();
                return {OrderRepoStatus::NotFound, std::nullopt, 404, ""};
            }
            const auto taxBps =
                order_sql::decimalToCents(restRows[0]["tax_rate_percent"].as<std::string>());

            if (hasIdempotencyKey) {
                const auto claim = order_sql::claimOrReplayIdempotency(
                    tx, client, idemScope, *input.idempotencyKey, input.requestHash);
                if (claim.status == order_sql::IdempotencyClaimStatus::Conflict) {
                    return {OrderRepoStatus::IdempotencyConflict, std::nullopt, 409, ""};
                }
                if (claim.status == order_sql::IdempotencyClaimStatus::Replay) {
                    return {OrderRepoStatus::IdempotencyReplay, std::nullopt,
                            claim.replayStatus, claim.replayJson};
                }
            }

            if (input.tableId.has_value()) {
                const auto tblRows = tx->execSqlSync(
                    "SELECT status FROM restaurant_tables WHERE restaurant_id = ? AND table_id = ? LIMIT 1",
                    restaurantId, *input.tableId);
                if (tblRows.empty() || tblRows[0]["status"].as<std::string>() == "INACTIVE") {
                    tx.rollback();
                    return {OrderRepoStatus::TableNotFound, std::nullopt, 404, ""};
                }
            }
            if (input.sessionId.has_value()) {
                const auto sRows = tx->execSqlSync(
                    "SELECT table_id, status FROM dining_sessions "
                    "WHERE restaurant_id = ? AND session_id = ? LIMIT 1",
                    restaurantId, *input.sessionId);
                if (sRows.empty() || sRows[0]["status"].as<std::string>() != "OPEN" ||
                    (input.tableId.has_value() &&
                     sRows[0]["table_id"].as<std::uint64_t>() != *input.tableId)) {
                    tx.rollback();
                    return {OrderRepoStatus::SessionInvalid, std::nullopt, 409, ""};
                }
            }

            const auto pricing =
                order_sql::priceOrderItemsLocked(tx.tx(), restaurantId, taxBps, input.items);
            if (pricing.status == order_sql::PricingBuildStatus::InvalidMenuSelection) {
                tx.rollback();
                return {OrderRepoStatus::InvalidMenuSelection, std::nullopt, 400, ""};
            }
            if (pricing.status == order_sql::PricingBuildStatus::ItemUnavailable) {
                tx.rollback();
                return {OrderRepoStatus::ItemUnavailable, std::nullopt, 409, ""};
            }

            std::optional<std::uint64_t> customerId;
            if (input.customer.has_value()) {
                const std::string ph = input.customer->phone.value_or("");
                const std::string em = input.customer->email.value_or("");
                const auto cRes = tx->execSqlSync(
                    "INSERT INTO customers (restaurant_id, name, phone, email) "
                    "VALUES (?, ?, NULLIF(?, ''), NULLIF(?, ''))",
                    restaurantId, input.customer->name, ph, em);
                customerId = cRes.insertId();
            }

            const std::string subDec = order_sql::centsToDecimal(pricing.subtotalCents);
            const std::string taxDec = order_sql::centsToDecimal(pricing.taxCents);
            const std::string discDec = "0.00";
            const std::string totDec = order_sql::centsToDecimal(pricing.totalCents);
            const std::string notesVal = input.notes.value_or("");
            const std::string stPlaced = "PLACED";
            const std::string payUnpaid = "UNPAID";

            const std::uint64_t custParam = customerId.value_or(0);
            const std::uint64_t tblParam = input.tableId.value_or(0);
            const std::uint64_t sessParam = input.sessionId.value_or(0);

            const auto oRes = tx->execSqlSync(
                "INSERT INTO orders (restaurant_id, customer_id, table_id, session_id, order_number, "
                "order_source, status, payment_status, subtotal, tax_amount, discount_amount, total_amount, "
                "notes, created_by_user_id) "
                "VALUES (?, NULLIF(?, 0), NULLIF(?, 0), NULLIF(?, 0), ?, ?, ?, ?, ?, ?, ?, ?, NULLIF(?, ''), ?)",
                restaurantId, custParam, tblParam, sessParam, generatedOrderNumber,
                input.orderSource, stPlaced, payUnpaid, subDec, taxDec, discDec, totDec, notesVal, actorUserId);
            const std::uint64_t orderId = oRes.insertId();

            order_sql::insertOrderLinesAndSnapshots(tx.tx(), restaurantId, orderId, pricing.lines);
            order_sql::createKitchenTicketForOrder(tx.tx(), restaurantId, orderId);

            const auto invRes = order_sql::syncInventoryForOrderLifecycleLocked(
                tx.tx(), restaurantId, orderId, stPlaced, actorUserId);
            if (!invRes.ok) {
                tx.rollback();
                return {OrderRepoStatus::InsufficientStock, std::nullopt, 409, "", invRes.message};
            }

            const std::string histReason = "Staff created order";
            tx->execSqlSync(
                "INSERT INTO order_status_history (restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                "VALUES (?, ?, NULL, ?, ?, ?)",
                restaurantId, orderId, stPlaced, actorUserId, histReason);

            const std::string auditAction = "ORDER_CREATED";
            const std::string entType = "orders";
            const std::string entId = std::to_string(orderId);
            tx->execSqlSync(
                "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
                "VALUES (?, ?, ?, ?, ?, JSON_OBJECT('orderNumber', ?, 'totalAmount', ?))",
                restaurantId, actorUserId, auditAction, entType, entId, generatedOrderNumber, totDec);

            auto hydrated = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, orderId);
            if (!hydrated.has_value()) {
                tx.rollback();
                throw std::runtime_error("Failed to reload created order");
            }

            if (hasIdempotencyKey) {
                const std::uint16_t status201 = 201;
                const std::string respJson =
                    order_sql::serializeOrderSnapshotJson(*hydrated, "Order created");
                order_sql::finalizeIdempotencySlotLocked(
                    tx.tx(), idemScope, *input.idempotencyKey, status201, respJson);
            }

            tx.commit();
            return {OrderRepoStatus::Ok, std::move(hydrated), 201, ""};
        } catch (...) {
            tx.rollback();
            throw;
        }
    });
}

TransitionOrderRepoResult MySqlOrderRepository::transitionOrderStatus(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t orderId,
    const std::string& targetStatus,
    const std::optional<std::string>& reason) {
    const auto client = db();
    return executeWithDeadlockRetry([&]() -> TransitionOrderRepoResult {
        TransactionScope tx(client);
        try {
            const auto rows = tx->execSqlSync(
                "SELECT status, payment_status FROM orders WHERE restaurant_id = ? AND order_id = ? FOR UPDATE",
                restaurantId, orderId);
            if (rows.empty()) {
                tx.rollback();
                return {OrderRepoStatus::NotFound, std::nullopt, "", ""};
            }

            const std::string currentStatus = rows[0]["status"].as<std::string>();
            if (!isAllowedOrderTransition(currentStatus, targetStatus)) {
                tx.rollback();
                return {OrderRepoStatus::InvalidTransition, std::nullopt, currentStatus, ""};
            }

            if (targetStatus == "CANCELLED" && rows[0]["payment_status"].as<std::string>() != "UNPAID") {
                tx.rollback();
                return {OrderRepoStatus::InvalidTransition, std::nullopt, currentStatus,
                        "Only unpaid orders can be cancelled. Use the billing refund workflow for paid orders."};
            }

            tx->execSqlSync(
                "UPDATE orders SET status = ? WHERE restaurant_id = ? AND order_id = ?",
                targetStatus, restaurantId, orderId);
            order_sql::syncKitchenTicketStatus(tx.tx(), restaurantId, orderId, targetStatus);

            const auto invRes = order_sql::syncInventoryForOrderLifecycleLocked(
                tx.tx(), restaurantId, orderId, targetStatus, actorUserId);
            if (!invRes.ok) {
                tx.rollback();
                return {OrderRepoStatus::InsufficientStock, std::nullopt, currentStatus,
                        invRes.message};
            }

            const std::string reasonVal = reason.value_or("");
            tx->execSqlSync(
                "INSERT INTO order_status_history (restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                "VALUES (?, ?, ?, ?, ?, NULLIF(?, ''))",
                restaurantId, orderId, currentStatus, targetStatus, actorUserId, reasonVal);

            const std::string auditAction =
                (targetStatus == "CANCELLED") ? "ORDER_CANCELLED" : "ORDER_STATUS_UPDATED";
            const std::string entType = "orders";
            const std::string entId = std::to_string(orderId);
            tx->execSqlSync(
                "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
                "VALUES (?, ?, ?, ?, ?, JSON_OBJECT('oldStatus', ?, 'newStatus', ?))",
                restaurantId, actorUserId, auditAction, entType, entId, currentStatus, targetStatus);

            auto updated = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, orderId);
            tx.commit();
            return {OrderRepoStatus::Ok, std::move(updated), currentStatus, ""};
        } catch (...) {
            tx.rollback();
            throw;
        }
    });
}

}  // namespace restaurant::repositories
