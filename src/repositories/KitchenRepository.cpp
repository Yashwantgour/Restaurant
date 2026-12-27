#include "repositories/KitchenRepository.h"

#include "repositories/OrderSqlHelper.h"

#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace restaurant::repositories {
namespace {

models::KitchenTicketRecord mapTicketHeader(const drogon::orm::Row& row) {
    models::KitchenTicketRecord t;
    t.ticketId = row["ticket_id"].as<std::uint64_t>();
    t.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    t.orderId = row["order_id"].as<std::uint64_t>();
    t.orderNumber = row["order_number"].as<std::string>();
    t.orderSource = row["order_source"].as<std::string>();
    if (!row["table_id"].isNull()) {
        t.tableId = row["table_id"].as<std::uint64_t>();
    }
    if (!row["table_name"].isNull()) {
        t.tableName = row["table_name"].as<std::string>();
    }
    t.orderStatus = row["order_status"].as<std::string>();
    t.status = row["status"].as<std::string>();
    t.priority = row["priority"].as<int>();
    if (!row["notes"].isNull()) {
        t.notes = row["notes"].as<std::string>();
    }
    t.createdAt = row["created_at"].as<std::string>();
    if (!row["started_at"].isNull()) {
        t.startedAt = row["started_at"].as<std::string>();
    }
    if (!row["ready_at"].isNull()) {
        t.readyAt = row["ready_at"].as<std::string>();
    }
    return t;
}

void hydrateTicketItems(const drogon::orm::DbClientPtr& client,
                        std::uint64_t restaurantId,
                        models::KitchenTicketRecord& ticket) {
    const auto itemRows = client->execSqlSync(
        "SELECT kti.ticket_item_id, kti.order_item_id, oi.item_id, "
        "oi.item_name_snapshot, oi.variant_name_snapshot, kti.quantity, kti.status, "
        "COALESCE(kti.notes, oi.notes) AS notes "
        "FROM kitchen_ticket_items kti "
        "INNER JOIN order_items oi ON oi.restaurant_id = kti.restaurant_id AND oi.order_item_id = kti.order_item_id "
        "WHERE kti.restaurant_id = ? AND kti.ticket_id = ? "
        "ORDER BY kti.ticket_item_id ASC",
        restaurantId, ticket.ticketId);

    std::unordered_map<std::uint64_t, std::size_t> byOrderItem;
    for (const auto& ir : itemRows) {
        models::KitchenTicketItemRecord item;
        item.ticketItemId = ir["ticket_item_id"].as<std::uint64_t>();
        item.orderItemId = ir["order_item_id"].as<std::uint64_t>();
        item.itemId = ir["item_id"].as<std::uint64_t>();
        item.itemNameSnapshot = ir["item_name_snapshot"].as<std::string>();
        if (!ir["variant_name_snapshot"].isNull()) {
            item.variantNameSnapshot = ir["variant_name_snapshot"].as<std::string>();
        }
        item.quantity = ir["quantity"].as<std::uint32_t>();
        item.status = ir["status"].as<std::string>();
        if (!ir["notes"].isNull()) {
            item.notes = ir["notes"].as<std::string>();
        }
        byOrderItem[item.orderItemId] = ticket.items.size();
        ticket.items.push_back(std::move(item));
    }

    if (ticket.items.empty()) {
        return;
    }

    const auto addonRows = client->execSqlSync(
        "SELECT oia.order_item_addon_id, oia.order_item_id, oia.addon_id, "
        "oia.addon_name_snapshot, CAST(oia.price_snapshot AS CHAR) AS price_snapshot "
        "FROM order_item_addons oia "
        "INNER JOIN order_items oi ON oi.restaurant_id = oia.restaurant_id AND oi.order_item_id = oia.order_item_id "
        "WHERE oia.restaurant_id = ? AND oi.order_id = ? "
        "ORDER BY oia.order_item_addon_id ASC",
        restaurantId, ticket.orderId);
    for (const auto& ar : addonRows) {
        const auto oid = ar["order_item_id"].as<std::uint64_t>();
        const auto posIt = byOrderItem.find(oid);
        if (posIt == byOrderItem.end()) {
            continue;
        }
        models::OrderItemAddonSnapshot addon;
        addon.orderItemAddonId = ar["order_item_addon_id"].as<std::uint64_t>();
        if (!ar["addon_id"].isNull()) {
            addon.addonId = ar["addon_id"].as<std::uint64_t>();
        }
        addon.addonNameSnapshot = ar["addon_name_snapshot"].as<std::string>();
        addon.priceSnapshot = ar["price_snapshot"].as<std::string>();
        ticket.items[posIt->second].addons.push_back(std::move(addon));
    }
}

const char* kTicketSelectPrefix =
    "SELECT kt.ticket_id, kt.restaurant_id, kt.order_id, kt.status, kt.priority, "
    "DATE_FORMAT(kt.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
    "DATE_FORMAT(kt.started_at, '%Y-%m-%dT%H:%i:%sZ') AS started_at, "
    "DATE_FORMAT(kt.ready_at, '%Y-%m-%dT%H:%i:%sZ') AS ready_at, "
    "o.order_number, o.order_source, o.status AS order_status, o.table_id, rt.table_name, o.notes "
    "FROM kitchen_tickets kt "
    "INNER JOIN orders o ON o.restaurant_id = kt.restaurant_id AND o.order_id = kt.order_id "
    "LEFT JOIN restaurant_tables rt ON rt.restaurant_id = o.restaurant_id AND rt.table_id = o.table_id ";

std::optional<models::KitchenTicketRecord> fetchOneTicket(const drogon::orm::DbClientPtr& client,
                                                          std::uint64_t restaurantId,
                                                          const std::string& whereColumn,
                                                          std::uint64_t lookupId) {
    const auto rows = client->execSqlSync(
        std::string(kTicketSelectPrefix) + "WHERE kt.restaurant_id = ? AND " + whereColumn +
            " = ? LIMIT 1",
        restaurantId, lookupId);
    if (rows.empty()) {
        return std::nullopt;
    }
    auto ticket = mapTicketHeader(rows[0]);
    hydrateTicketItems(client, restaurantId, ticket);
    return ticket;
}

}  // namespace

bool isAllowedTicketTransition(const std::string& currentStatus,
                               const std::string& targetStatus) noexcept {
    if (currentStatus == "PENDING") {
        return targetStatus == "ACCEPTED" || targetStatus == "PREPARING" ||
               targetStatus == "CANCELLED";
    }
    if (currentStatus == "ACCEPTED") {
        return targetStatus == "PREPARING" || targetStatus == "CANCELLED";
    }
    if (currentStatus == "PREPARING") {
        return targetStatus == "READY";
    }
    return false;
}

MySqlKitchenRepository::MySqlKitchenRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlKitchenRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlKitchenRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::vector<models::KitchenTicketRecord> MySqlKitchenRepository::listTickets(
    std::uint64_t restaurantId,
    const std::optional<std::string>& statusFilter,
    bool activeOnly) {
    const auto client = db();
    // A READY ticket is retained as kitchen history after the waiter serves its order.
    // Active boards must consider both the ticket and its parent order lifecycle.
    const std::string activePredicate = activeOnly
        ? "AND kt.status IN ('PENDING', 'ACCEPTED', 'PREPARING', 'READY') "
          "AND o.status IN ('PLACED', 'ACCEPTED', 'PREPARING', 'READY') "
        : "";
    drogon::orm::Result rows(nullptr);
    if (statusFilter.has_value() && !statusFilter->empty()) {
        rows = client->execSqlSync(
            std::string(kTicketSelectPrefix) +
                "WHERE kt.restaurant_id = ? AND kt.status = ? " + activePredicate +
                "ORDER BY kt.priority DESC, kt.created_at ASC, kt.ticket_id ASC",
            restaurantId, *statusFilter);
    } else {
        rows = client->execSqlSync(
            std::string(kTicketSelectPrefix) +
                "WHERE kt.restaurant_id = ? " + activePredicate +
                "ORDER BY kt.priority DESC, kt.created_at ASC, kt.ticket_id ASC",
            restaurantId);
    }

    std::vector<models::KitchenTicketRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        auto ticket = mapTicketHeader(r);
        hydrateTicketItems(client, restaurantId, ticket);
        out.push_back(std::move(ticket));
    }
    return out;
}

std::optional<models::KitchenTicketRecord> MySqlKitchenRepository::findTicketById(
    std::uint64_t restaurantId,
    std::uint64_t ticketId) {
    return fetchOneTicket(db(), restaurantId, "kt.ticket_id", ticketId);
}

std::optional<models::KitchenTicketRecord> MySqlKitchenRepository::findTicketByOrderId(
    std::uint64_t restaurantId,
    std::uint64_t orderId) {
    return fetchOneTicket(db(), restaurantId, "kt.order_id", orderId);
}

TransitionTicketRepoResult MySqlKitchenRepository::transitionTicketStatus(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t ticketId,
    const std::string& targetStatus,
    const std::optional<std::string>& reason) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT kt.order_id, kt.status AS ticket_status, o.status AS order_status "
            "FROM kitchen_tickets kt "
            "INNER JOIN orders o ON o.restaurant_id = kt.restaurant_id AND o.order_id = kt.order_id "
            "WHERE kt.restaurant_id = ? AND kt.ticket_id = ? FOR UPDATE",
            restaurantId, ticketId);
        if (rows.empty()) {
            tx.rollback();
            return {KitchenRepoStatus::NotFound, std::nullopt, "", ""};
        }

        const std::uint64_t orderId = rows[0]["order_id"].as<std::uint64_t>();
        const std::string currentTicketStatus = rows[0]["ticket_status"].as<std::string>();
        const std::string currentOrderStatus = rows[0]["order_status"].as<std::string>();

        if (!isAllowedTicketTransition(currentTicketStatus, targetStatus) ||
            (currentOrderStatus != "PLACED" && currentOrderStatus != "ACCEPTED" &&
             currentOrderStatus != "PREPARING")) {
            tx.rollback();
            return {KitchenRepoStatus::InvalidTransition, std::nullopt, currentTicketStatus, ""};
        }

        tx->execSqlSync(
            "UPDATE orders SET status = ? WHERE restaurant_id = ? AND order_id = ?",
            targetStatus, restaurantId, orderId);

        const std::string histReason = reason.value_or("");
        if (currentTicketStatus == "PENDING" && targetStatus == "PREPARING" &&
            currentOrderStatus == "PLACED") {
            const std::string acc = "ACCEPTED";
            const std::string autoReason = "Accepted on kitchen preparation start";
            tx->execSqlSync(
                "INSERT INTO order_status_history (restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                "VALUES (?, ?, ?, ?, ?, ?)",
                restaurantId, orderId, currentOrderStatus, acc, actorUserId, autoReason);
            tx->execSqlSync(
                "INSERT INTO order_status_history (restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                "VALUES (?, ?, ?, ?, ?, NULLIF(?, ''))",
                restaurantId, orderId, acc, targetStatus, actorUserId, histReason);
        } else {
            tx->execSqlSync(
                "INSERT INTO order_status_history (restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                "VALUES (?, ?, ?, ?, ?, NULLIF(?, ''))",
                restaurantId, orderId, currentOrderStatus, targetStatus, actorUserId, histReason);
        }

        order_sql::syncKitchenTicketStatus(tx.tx(), restaurantId, orderId, targetStatus);

        const auto invRes = order_sql::syncInventoryForOrderLifecycleLocked(
            tx.tx(), restaurantId, orderId, targetStatus, actorUserId);
        if (!invRes.ok) {
            tx.rollback();
            return {KitchenRepoStatus::InsufficientStock, std::nullopt, currentTicketStatus,
                    invRes.message};
        }

        const std::string auditAction =
            (targetStatus == "CANCELLED") ? "KITCHEN_TICKET_CANCELLED" : "KITCHEN_TICKET_UPDATED";
        const std::string entType = "kitchen_tickets";
        const std::string entId = std::to_string(ticketId);
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, ?, ?, ?, JSON_OBJECT('orderId', ?, 'oldStatus', ?, 'newStatus', ?))",
            restaurantId, actorUserId, auditAction, entType, entId, orderId, currentTicketStatus,
            targetStatus);

        auto updated = fetchOneTicket(tx.tx(), restaurantId, "kt.ticket_id", ticketId);
        tx.commit();
        return {KitchenRepoStatus::Ok, std::move(updated), targetStatus, ""};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
