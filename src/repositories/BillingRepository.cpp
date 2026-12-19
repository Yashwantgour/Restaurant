#include "repositories/BillingRepository.h"

#include "repositories/OrderSqlHelper.h"

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::repositories {
namespace {

models::InvoiceRecord mapInvoiceRow(const drogon::orm::Row& r) {
    models::InvoiceRecord inv;
    inv.invoiceId = r["invoice_id"].as<std::uint64_t>();
    inv.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    inv.orderId = r["order_id"].as<std::uint64_t>();
    inv.orderNumber = r["order_number"].as<std::string>();
    inv.orderStatus = r["order_status"].as<std::string>();
    inv.paymentStatus = r["payment_status"].as<std::string>();
    if (!r["table_name"].isNull()) {
        inv.tableName = r["table_name"].as<std::string>();
    }
    inv.invoiceNumber = r["invoice_number"].as<std::string>();
    inv.subtotal = r["subtotal"].as<std::string>();
    inv.taxAmount = r["tax_amount"].as<std::string>();
    inv.discountAmount = r["discount_amount"].as<std::string>();
    inv.totalAmount = r["total_amount"].as<std::string>();
    inv.currency = r["currency"].as<std::string>();
    inv.status = r["status"].as<std::string>();
    inv.issuedAt = r["issued_at"].as<std::string>();
    if (!r["receipt_footer"].isNull()) {
        std::string rf = r["receipt_footer"].as<std::string>();
        if (!rf.empty()) {
            inv.receiptFooter = std::move(rf);
        }
    }
    return inv;
}

std::optional<models::InvoiceRecord> fetchInvoiceHydrated(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t orderId) {
    const auto rows = client->execSqlSync(
        "SELECT inv.invoice_id, inv.restaurant_id, inv.order_id, inv.invoice_number, "
        "CAST(inv.subtotal AS CHAR) AS subtotal, CAST(inv.tax_amount AS CHAR) AS tax_amount, "
        "CAST(inv.discount_amount AS CHAR) AS discount_amount, "
        "CAST(inv.total_amount AS CHAR) AS total_amount, inv.status, "
        "DATE_FORMAT(inv.issued_at, '%Y-%m-%dT%H:%i:%sZ') AS issued_at, "
        "o.order_number, o.status AS order_status, o.payment_status, r.currency, rt.table_name, "
        "rs.setting_value AS receipt_footer "
        "FROM invoices inv "
        "INNER JOIN orders o ON o.restaurant_id = inv.restaurant_id AND o.order_id = inv.order_id "
        "INNER JOIN restaurants r ON r.restaurant_id = inv.restaurant_id "
        "LEFT JOIN restaurant_tables rt ON rt.restaurant_id = o.restaurant_id AND rt.table_id = o.table_id "
        "LEFT JOIN restaurant_settings rs ON rs.restaurant_id = inv.restaurant_id "
        "  AND rs.setting_key = 'receipt_footer' "
        "WHERE inv.restaurant_id = ? AND inv.order_id = ? LIMIT 1",
        restaurantId, orderId);
    if (rows.empty()) {
        return std::nullopt;
    }

    auto inv = mapInvoiceRow(rows[0]);
    const auto hydratedOrder = order_sql::fetchOrderHydrated(client, restaurantId, orderId);
    if (hydratedOrder.has_value()) {
        inv.items = hydratedOrder->items;
    }
    return inv;
}

models::PaymentRecord mapPaymentRow(const drogon::orm::Row& r) {
    models::PaymentRecord p;
    p.paymentId = r["payment_id"].as<std::uint64_t>();
    p.restaurantId = r["restaurant_id"].as<std::uint64_t>();
    p.orderId = r["order_id"].as<std::uint64_t>();
    if (!r["invoice_id"].isNull()) {
        p.invoiceId = r["invoice_id"].as<std::uint64_t>();
    }
    p.orderNumber = r["order_number"].as<std::string>();
    p.method = r["method"].as<std::string>();
    p.provider = r["provider"].as<std::string>();
    if (!r["provider_order_id"].isNull()) {
        p.providerOrderId = r["provider_order_id"].as<std::string>();
    }
    if (!r["provider_payment_id"].isNull()) {
        p.providerPaymentId = r["provider_payment_id"].as<std::string>();
    }
    p.amount = r["amount"].as<std::string>();
    p.currency = r["currency"].as<std::string>();
    p.status = r["status"].as<std::string>();
    p.createdAt = r["created_at"].as<std::string>();
    p.updatedAt = r["updated_at"].as<std::string>();
    return p;
}

void hydratePaymentEvents(const drogon::orm::DbClientPtr& client,
                          std::uint64_t restaurantId,
                          models::PaymentRecord& p) {
    const auto rows = client->execSqlSync(
        "SELECT event_id, restaurant_id, payment_id, provider_event_id, event_type, "
        "CAST(payload_json AS CHAR) AS payload_json, "
        "DATE_FORMAT(processed_at, '%Y-%m-%dT%H:%i:%sZ') AS processed_at "
        "FROM payment_events WHERE restaurant_id = ? AND payment_id = ? "
        "ORDER BY event_id ASC",
        restaurantId, p.paymentId);
    for (const auto& r : rows) {
        models::PaymentEventRecord ev;
        ev.eventId = r["event_id"].as<std::uint64_t>();
        ev.restaurantId = r["restaurant_id"].as<std::uint64_t>();
        ev.paymentId = r["payment_id"].as<std::uint64_t>();
        ev.providerEventId = r["provider_event_id"].as<std::string>();
        ev.eventType = r["event_type"].as<std::string>();
        if (!r["payload_json"].isNull()) {
            ev.payloadJson = r["payload_json"].as<std::string>();
        }
        ev.processedAt = r["processed_at"].as<std::string>();
        p.events.push_back(std::move(ev));
    }
}

std::optional<models::PaymentRecord> fetchPaymentHydrated(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t paymentId) {
    const auto rows = client->execSqlSync(
        "SELECT p.payment_id, p.restaurant_id, p.order_id, p.invoice_id, o.order_number, "
        "p.method, p.provider, p.provider_order_id, p.provider_payment_id, "
        "CAST(p.amount AS CHAR) AS amount, p.currency, p.status, "
        "DATE_FORMAT(p.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(p.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM payments p "
        "INNER JOIN orders o ON o.restaurant_id = p.restaurant_id AND o.order_id = p.order_id "
        "WHERE p.restaurant_id = ? AND p.payment_id = ? LIMIT 1",
        restaurantId, paymentId);
    if (rows.empty()) {
        return std::nullopt;
    }
    auto rec = mapPaymentRow(rows[0]);
    hydratePaymentEvents(client, restaurantId, rec);
    return rec;
}

void writeBillingAudit(const drogon::orm::DbClientPtr& tx,
                       std::uint64_t restaurantId,
                       std::optional<std::uint64_t> actorUserId,
                       const std::string& action,
                       const std::string& entityType,
                       std::uint64_t entityId,
                       const std::string& detailKey,
                       const std::string& detailVal) {
    const std::string entId = std::to_string(entityId);
    if (actorUserId.has_value() && *actorUserId > 0) {
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, ?, ?, ?, JSON_OBJECT(?, ?))",
            restaurantId, *actorUserId, action, entityType, entId, detailKey, detailVal);
    } else {
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, NULL, ?, ?, ?, JSON_OBJECT(?, ?))",
            restaurantId, action, entityType, entId, detailKey, detailVal);
    }
}

InvoiceRepoResult ensureInvoiceLocked(const drogon::orm::DbClientPtr& tx,
                                        std::uint64_t restaurantId,
                                        std::uint64_t actorUserId,
                                        std::uint64_t orderId,
                                        const std::string& generatedInvoiceNumber,
                                        std::optional<std::int64_t> discountAmountCents,
                                        std::optional<std::int64_t> discountBasisPoints) {
    const auto ordRows = tx->execSqlSync(
        "SELECT o.status, o.payment_status, CAST(o.subtotal AS CHAR) AS subtotal, "
        "CAST(o.tax_amount AS CHAR) AS tax_amount, "
        "CAST(o.discount_amount AS CHAR) AS discount_amount, "
        "CAST(o.total_amount AS CHAR) AS total_amount, "
        "CAST(ROUND(r.tax_rate_percent * 100) AS SIGNED) AS tax_bps "
        "FROM orders o "
        "INNER JOIN restaurants r ON r.restaurant_id = o.restaurant_id "
        "WHERE o.restaurant_id = ? AND o.order_id = ? FOR UPDATE",
        restaurantId, orderId);
    if (ordRows.empty()) {
        return {BillingRepoStatus::NotFound, std::nullopt};
    }

    const std::string orderStatus = ordRows[0]["status"].as<std::string>();
    const std::string payStatus = ordRows[0]["payment_status"].as<std::string>();
    if (orderStatus == "CANCELLED") {
        return {BillingRepoStatus::OrderCancelled, std::nullopt};
    }

    const auto existingRows = tx->execSqlSync(
        "SELECT invoice_id, status FROM invoices WHERE restaurant_id = ? AND order_id = ? FOR UPDATE",
        restaurantId, orderId);

    const bool hasDiscountOverride =
        discountAmountCents.has_value() || discountBasisPoints.has_value();

    if (!existingRows.empty() && !hasDiscountOverride) {
        return {BillingRepoStatus::Ok, fetchInvoiceHydrated(tx, restaurantId, orderId)};
    }

    if (payStatus == "PAID" && hasDiscountOverride) {
        return {BillingRepoStatus::AlreadyPaid, std::nullopt};
    }

    const std::int64_t subtotalCents =
        order_sql::decimalToCents(ordRows[0]["subtotal"].as<std::string>());
    const std::int64_t taxBps = ordRows[0]["tax_bps"].as<std::int64_t>();
    std::int64_t discountCents =
        order_sql::decimalToCents(ordRows[0]["discount_amount"].as<std::string>());

    if (discountAmountCents.has_value()) {
        discountCents = *discountAmountCents;
    } else if (discountBasisPoints.has_value()) {
        discountCents = (subtotalCents * *discountBasisPoints + 5000) / 10000;
    }

    if (discountCents < 0 || discountCents > subtotalCents) {
        return {BillingRepoStatus::DiscountExceedsSubtotal, std::nullopt};
    }

    const std::int64_t taxableCents = subtotalCents - discountCents;
    const std::int64_t taxCents = (taxableCents * taxBps + 5000) / 10000;
    const std::int64_t totalCents = taxableCents + taxCents;

    const std::string subDec = order_sql::centsToDecimal(subtotalCents);
    const std::string discDec = order_sql::centsToDecimal(discountCents);
    const std::string taxDec = order_sql::centsToDecimal(taxCents);
    const std::string totDec = order_sql::centsToDecimal(totalCents);

    tx->execSqlSync(
        "UPDATE orders SET discount_amount = ?, tax_amount = ?, total_amount = ? "
        "WHERE restaurant_id = ? AND order_id = ?",
        discDec, taxDec, totDec, restaurantId, orderId);

    if (existingRows.empty()) {
        const std::string stIssued = "ISSUED";
        const auto ins = tx->execSqlSync(
            "INSERT INTO invoices (restaurant_id, order_id, invoice_number, subtotal, "
            "tax_amount, discount_amount, total_amount, status) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
            restaurantId, orderId, generatedInvoiceNumber, subDec, taxDec, discDec, totDec,
            stIssued);
        writeBillingAudit(tx, restaurantId, actorUserId, "INVOICE_ISSUED", "invoices",
                          ins.insertId(), "invoiceNumber", generatedInvoiceNumber);
    } else {
        const auto invId = existingRows[0]["invoice_id"].as<std::uint64_t>();
        tx->execSqlSync(
            "UPDATE invoices SET tax_amount = ?, discount_amount = ?, total_amount = ? "
            "WHERE restaurant_id = ? AND invoice_id = ?",
            taxDec, discDec, totDec, restaurantId, invId);
        writeBillingAudit(tx, restaurantId, actorUserId, "INVOICE_UPDATED", "invoices", invId,
                          "totalAmount", totDec);
    }

    return {BillingRepoStatus::Ok, fetchInvoiceHydrated(tx, restaurantId, orderId)};
}

void settleOrderAndInvoiceLocked(const drogon::orm::DbClientPtr& tx,
                                 std::uint64_t restaurantId,
                                 std::uint64_t orderId,
                                 std::optional<std::uint64_t> invoiceId,
                                 const std::string& currentOrderStatus,
                                 std::optional<std::uint64_t> actorUserId) {
    if (invoiceId.has_value()) {
        tx->execSqlSync(
            "UPDATE invoices SET status = 'PAID' WHERE restaurant_id = ? AND invoice_id = ?",
            restaurantId, *invoiceId);
    } else {
        tx->execSqlSync(
            "UPDATE invoices SET status = 'PAID' WHERE restaurant_id = ? AND order_id = ?",
            restaurantId, orderId);
    }

    if (currentOrderStatus == "SERVED") {
        const std::string completed = "COMPLETED";
        const auto invRes = order_sql::syncInventoryForOrderLifecycleLocked(
            tx, restaurantId, orderId, completed, actorUserId);
        if (invRes.ok) {
            tx->execSqlSync(
                "UPDATE orders SET payment_status = 'PAID', status = 'COMPLETED' "
                "WHERE restaurant_id = ? AND order_id = ?",
                restaurantId, orderId);
            const std::string oldServed = "SERVED";
            const std::string reason = "Completed upon full payment settlement";
            if (actorUserId.has_value() && *actorUserId > 0) {
                tx->execSqlSync(
                    "INSERT INTO order_status_history "
                    "(restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                    "VALUES (?, ?, ?, ?, ?, ?)",
                    restaurantId, orderId, oldServed, completed, *actorUserId, reason);
            } else {
                tx->execSqlSync(
                    "INSERT INTO order_status_history "
                    "(restaurant_id, order_id, old_status, new_status, changed_by_user_id, reason) "
                    "VALUES (?, ?, ?, ?, NULL, ?)",
                    restaurantId, orderId, oldServed, completed, reason);
            }
        } else {
            tx->execSqlSync(
                "UPDATE orders SET payment_status = 'PAID' WHERE restaurant_id = ? AND order_id = ?",
                restaurantId, orderId);
            writeBillingAudit(tx, restaurantId, actorUserId, "ORDER_COMPLETION_DEFERRED",
                              "orders", orderId, "reason", invRes.message);
        }
    } else {
        tx->execSqlSync(
            "UPDATE orders SET payment_status = 'PAID' WHERE restaurant_id = ? AND order_id = ?",
            restaurantId, orderId);
    }
}

}  // namespace

MySqlBillingRepository::MySqlBillingRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlBillingRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlBillingRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

InvoiceRepoResult MySqlBillingRepository::issueOrGetInvoice(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t orderId,
    const std::string& generatedInvoiceNumber,
    std::optional<std::int64_t> discountAmountCents,
    std::optional<std::int64_t> discountBasisPoints) {
    TransactionScope tx(db());
    try {
        auto res = ensureInvoiceLocked(
            tx.tx(), restaurantId, actorUserId, orderId, generatedInvoiceNumber,
            discountAmountCents, discountBasisPoints);
        if (res.status != BillingRepoStatus::Ok) {
            tx.rollback();
            return res;
        }
        tx.commit();
        return res;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

std::optional<models::InvoiceRecord> MySqlBillingRepository::findInvoiceByOrderId(
    std::uint64_t restaurantId,
    std::uint64_t orderId) {
    return fetchInvoiceHydrated(db(), restaurantId, orderId);
}

std::vector<models::PaymentRecord> MySqlBillingRepository::listPayments(
    std::uint64_t restaurantId,
    std::optional<std::uint64_t> orderIdFilter,
    const std::optional<std::string>& statusFilter) {
    const auto client = db();
    std::string sql =
        "SELECT p.payment_id, p.restaurant_id, p.order_id, p.invoice_id, o.order_number, "
        "p.method, p.provider, p.provider_order_id, p.provider_payment_id, "
        "CAST(p.amount AS CHAR) AS amount, p.currency, p.status, "
        "DATE_FORMAT(p.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(p.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM payments p "
        "INNER JOIN orders o ON o.restaurant_id = p.restaurant_id AND o.order_id = p.order_id "
        "WHERE p.restaurant_id = ?";

    drogon::orm::Result rows(nullptr);
    if (orderIdFilter.has_value() && statusFilter.has_value()) {
        sql += " AND p.order_id = ? AND p.status = ? ORDER BY p.payment_id DESC";
        rows = client->execSqlSync(sql, restaurantId, *orderIdFilter, *statusFilter);
    } else if (orderIdFilter.has_value()) {
        sql += " AND p.order_id = ? ORDER BY p.payment_id DESC";
        rows = client->execSqlSync(sql, restaurantId, *orderIdFilter);
    } else if (statusFilter.has_value()) {
        sql += " AND p.status = ? ORDER BY p.payment_id DESC";
        rows = client->execSqlSync(sql, restaurantId, *statusFilter);
    } else {
        sql += " ORDER BY p.payment_id DESC";
        rows = client->execSqlSync(sql, restaurantId);
    }

    std::vector<models::PaymentRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapPaymentRow(r));
    }
    return out;
}

std::optional<models::PaymentRecord> MySqlBillingRepository::findPaymentById(
    std::uint64_t restaurantId,
    std::uint64_t paymentId) {
    return fetchPaymentHydrated(db(), restaurantId, paymentId);
}

PaymentRepoResult MySqlBillingRepository::createPayment(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const CreatePaymentInput& input,
    const std::string& generatedInvoiceNumber) {
    TransactionScope tx(db());
    try {
        auto invRes = ensureInvoiceLocked(
            tx.tx(), restaurantId, actorUserId, input.orderId, generatedInvoiceNumber,
            std::nullopt, std::nullopt);
        if (invRes.status != BillingRepoStatus::Ok || !invRes.invoice.has_value()) {
            tx.rollback();
            return {invRes.status, std::nullopt, std::nullopt, std::nullopt};
        }

        const auto& inv = *invRes.invoice;
        if (inv.paymentStatus == "PAID" || inv.status == "PAID") {
            tx.rollback();
            return {BillingRepoStatus::AlreadyPaid, std::nullopt, std::nullopt, std::nullopt};
        }

        const std::int64_t dueCents = order_sql::decimalToCents(inv.totalAmount);
        if (dueCents <= 0) {
            tx.rollback();
            return {BillingRepoStatus::InvalidState, std::nullopt, std::nullopt, std::nullopt};
        }
        if (input.expectedAmountCents.has_value() && *input.expectedAmountCents != dueCents) {
            tx.rollback();
            return {BillingRepoStatus::AmountMismatch, std::nullopt, std::nullopt, std::nullopt};
        }

        const bool isOnline = (input.method == "ONLINE");
        const std::string initialPayStatus = isOnline ? "PENDING" : "SUCCEEDED";
        const std::string pordVal = input.generatedProviderOrderId.value_or("");

        const auto ins = tx->execSqlSync(
            "INSERT INTO payments (restaurant_id, order_id, invoice_id, method, provider, "
            "provider_order_id, amount, currency, status) "
            "VALUES (?, ?, ?, ?, ?, NULLIF(?, ''), ?, ?, ?)",
            restaurantId, input.orderId, inv.invoiceId, input.method, input.provider,
            pordVal, inv.totalAmount, inv.currency, initialPayStatus);
        const std::uint64_t paymentId = ins.insertId();

        if (!isOnline) {
            settleOrderAndInvoiceLocked(tx.tx(), restaurantId, input.orderId, inv.invoiceId,
                                        inv.orderStatus, actorUserId);
            writeBillingAudit(tx.tx(), restaurantId, actorUserId, "PAYMENT_SETTLED", "payments",
                              paymentId, "method", input.method);
        } else {
            writeBillingAudit(tx.tx(), restaurantId, actorUserId, "PAYMENT_INITIATED", "payments",
                              paymentId, "providerOrderId", pordVal);
        }

        auto payment = fetchPaymentHydrated(tx.tx(), restaurantId, paymentId);
        auto updatedInv = fetchInvoiceHydrated(tx.tx(), restaurantId, input.orderId);
        auto updatedOrd = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, input.orderId);
        tx.commit();
        return {BillingRepoStatus::Ok, std::move(payment), std::move(updatedInv),
                std::move(updatedOrd)};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

PaymentRepoResult MySqlBillingRepository::verifyOnlinePayment(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t paymentId,
    const std::string& providerOrderId,
    const std::string& providerPaymentId,
    const std::string& rawEventJson) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT p.order_id, p.invoice_id, p.method, p.provider_order_id, p.status, o.status AS order_status "
            "FROM payments p "
            "INNER JOIN orders o ON o.restaurant_id = p.restaurant_id AND o.order_id = p.order_id "
            "WHERE p.restaurant_id = ? AND p.payment_id = ? FOR UPDATE",
            restaurantId, paymentId);
        if (rows.empty()) {
            tx.rollback();
            return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
        }

        const std::string curStatus = rows[0]["status"].as<std::string>();
        const std::string storedProvOrder =
            rows[0]["provider_order_id"].isNull() ? "" : rows[0]["provider_order_id"].as<std::string>();
        if (storedProvOrder.empty() || storedProvOrder != providerOrderId) {
            tx.rollback();
            return {BillingRepoStatus::InvalidState, std::nullopt, std::nullopt, std::nullopt};
        }

        const std::uint64_t orderId = rows[0]["order_id"].as<std::uint64_t>();
        std::optional<std::uint64_t> invoiceId;
        if (!rows[0]["invoice_id"].isNull()) {
            invoiceId = rows[0]["invoice_id"].as<std::uint64_t>();
        }
        const std::string orderStatus = rows[0]["order_status"].as<std::string>();

        if (curStatus == "SUCCEEDED") {
            auto payment = fetchPaymentHydrated(tx.tx(), restaurantId, paymentId);
            auto inv = fetchInvoiceHydrated(tx.tx(), restaurantId, orderId);
            auto ord = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, orderId);
            tx.commit();
            return {BillingRepoStatus::Ok, std::move(payment), std::move(inv), std::move(ord)};
        }

        if (curStatus != "PENDING") {
            tx.rollback();
            return {BillingRepoStatus::InvalidState, std::nullopt, std::nullopt, std::nullopt};
        }

        tx->execSqlSync(
            "UPDATE payments SET status = 'SUCCEEDED', provider_payment_id = ? "
            "WHERE restaurant_id = ? AND payment_id = ?",
            providerPaymentId, restaurantId, paymentId);

        const std::string evId = "verify:" + providerPaymentId;
        const std::string evType = "payment.verified";
        tx->execSqlSync(
            "INSERT IGNORE INTO payment_events (restaurant_id, payment_id, provider_event_id, event_type, payload_json) "
            "VALUES (?, ?, ?, ?, ?)",
            restaurantId, paymentId, evId, evType, rawEventJson);

        settleOrderAndInvoiceLocked(tx.tx(), restaurantId, orderId, invoiceId, orderStatus, actorUserId);
        writeBillingAudit(tx.tx(), restaurantId, actorUserId, "PAYMENT_VERIFIED", "payments", paymentId,
                          "providerPaymentId", providerPaymentId);

        auto payment = fetchPaymentHydrated(tx.tx(), restaurantId, paymentId);
        auto inv = fetchInvoiceHydrated(tx.tx(), restaurantId, orderId);
        auto ord = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, orderId);
        tx.commit();
        return {BillingRepoStatus::Ok, std::move(payment), std::move(inv), std::move(ord)};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

PaymentRepoResult MySqlBillingRepository::processWebhookEvent(
    const std::string& providerEventId,
    const std::string& eventType,
    const std::optional<std::string>& providerOrderId,
    const std::optional<std::string>& providerPaymentId,
    const std::string& rawPayloadJson) {
    TransactionScope tx(db());
    try {
        // Idempotent event check
        const auto existingEv = tx->execSqlSync(
            "SELECT restaurant_id, payment_id FROM payment_events WHERE provider_event_id = ? LIMIT 1",
            providerEventId);
        if (!existingEv.empty()) {
            const auto rid = existingEv[0]["restaurant_id"].as<std::uint64_t>();
            const auto pid = existingEv[0]["payment_id"].as<std::uint64_t>();
            auto payment = fetchPaymentHydrated(tx.tx(), rid, pid);
            tx.commit();
            return {BillingRepoStatus::WebhookReplay, std::move(payment), std::nullopt,
                    std::nullopt};
        }

        const std::string pord = providerOrderId.value_or("");
        const std::string ppay = providerPaymentId.value_or("");
        const auto rows = tx->execSqlSync(
            "SELECT p.payment_id, p.restaurant_id, p.order_id, p.invoice_id, p.status, o.status AS order_status "
            "FROM payments p "
            "INNER JOIN orders o ON o.restaurant_id = p.restaurant_id AND o.order_id = p.order_id "
            "WHERE (? <> '' AND p.provider_order_id = ?) OR (? <> '' AND p.provider_payment_id = ?) "
            "LIMIT 1 FOR UPDATE",
            pord, pord, ppay, ppay);
        if (rows.empty()) {
            tx.rollback();
            return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
        }

        const auto paymentId = rows[0]["payment_id"].as<std::uint64_t>();
        const auto restaurantId = rows[0]["restaurant_id"].as<std::uint64_t>();
        const auto orderId = rows[0]["order_id"].as<std::uint64_t>();
        std::optional<std::uint64_t> invoiceId;
        if (!rows[0]["invoice_id"].isNull()) {
            invoiceId = rows[0]["invoice_id"].as<std::uint64_t>();
        }
        const std::string curStatus = rows[0]["status"].as<std::string>();
        const std::string orderStatus = rows[0]["order_status"].as<std::string>();

        tx->execSqlSync(
            "INSERT INTO payment_events (restaurant_id, payment_id, provider_event_id, event_type, payload_json) "
            "VALUES (?, ?, ?, ?, ?)",
            restaurantId, paymentId, providerEventId, eventType, rawPayloadJson);

        if (eventType == "payment.succeeded" || eventType == "payment.captured") {
            if (curStatus == "PENDING") {
                if (!ppay.empty()) {
                    tx->execSqlSync(
                        "UPDATE payments SET status = 'SUCCEEDED', provider_payment_id = ? "
                        "WHERE restaurant_id = ? AND payment_id = ?",
                        ppay, restaurantId, paymentId);
                } else {
                    tx->execSqlSync(
                        "UPDATE payments SET status = 'SUCCEEDED' "
                        "WHERE restaurant_id = ? AND payment_id = ?",
                        restaurantId, paymentId);
                }
                settleOrderAndInvoiceLocked(
                    tx.tx(), restaurantId, orderId, invoiceId, orderStatus, std::nullopt);
            }
        } else if (eventType == "payment.failed") {
            if (curStatus == "PENDING") {
                tx->execSqlSync(
                    "UPDATE payments SET status = 'FAILED' WHERE restaurant_id = ? AND payment_id = ?",
                    restaurantId, paymentId);
            }
        } else if (eventType == "payment.refunded" || eventType == "refund.processed") {
            if (curStatus == "SUCCEEDED") {
                tx->execSqlSync(
                    "UPDATE payments SET status = 'REFUNDED' WHERE restaurant_id = ? AND payment_id = ?",
                    restaurantId, paymentId);
                tx->execSqlSync(
                    "UPDATE orders SET payment_status = 'REFUNDED' WHERE restaurant_id = ? AND order_id = ?",
                    restaurantId, orderId);
                if (invoiceId.has_value()) {
                    tx->execSqlSync(
                        "UPDATE invoices SET status = 'VOID' WHERE restaurant_id = ? AND invoice_id = ?",
                        restaurantId, *invoiceId);
                }
            }
        }

        writeBillingAudit(tx.tx(), restaurantId, std::nullopt, "PAYMENT_WEBHOOK_PROCESSED", "payments",
                          paymentId, "eventType", eventType);

        auto payment = fetchPaymentHydrated(tx.tx(), restaurantId, paymentId);
        auto inv = fetchInvoiceHydrated(tx.tx(), restaurantId, orderId);
        auto ord = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, orderId);
        tx.commit();
        return {BillingRepoStatus::Ok, std::move(payment), std::move(inv), std::move(ord)};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

PaymentRepoResult MySqlBillingRepository::refundPayment(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t paymentId,
    const std::string& refundEventId,
    const std::optional<std::string>& reason) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT order_id, invoice_id, status FROM payments "
            "WHERE restaurant_id = ? AND payment_id = ? FOR UPDATE",
            restaurantId, paymentId);
        if (rows.empty()) {
            tx.rollback();
            return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
        }

        const auto orderId = rows[0]["order_id"].as<std::uint64_t>();
        std::optional<std::uint64_t> invoiceId;
        if (!rows[0]["invoice_id"].isNull()) {
            invoiceId = rows[0]["invoice_id"].as<std::uint64_t>();
        }
        const std::string curStatus = rows[0]["status"].as<std::string>();
        if (curStatus != "SUCCEEDED") {
            tx.rollback();
            return {BillingRepoStatus::InvalidState, std::nullopt, std::nullopt, std::nullopt};
        }

        tx->execSqlSync(
            "UPDATE payments SET status = 'REFUNDED' WHERE restaurant_id = ? AND payment_id = ?",
            restaurantId, paymentId);
        tx->execSqlSync(
            "UPDATE orders SET payment_status = 'REFUNDED' WHERE restaurant_id = ? AND order_id = ?",
            restaurantId, orderId);
        if (invoiceId.has_value()) {
            tx->execSqlSync(
                "UPDATE invoices SET status = 'VOID' WHERE restaurant_id = ? AND invoice_id = ?",
                restaurantId, *invoiceId);
        }

        const std::string evType = "payment.refunded";
        const std::string reasonStr = reason.value_or("Cashier initiated refund");
        tx->execSqlSync(
            "INSERT INTO payment_events (restaurant_id, payment_id, provider_event_id, event_type, payload_json) "
            "VALUES (?, ?, ?, ?, JSON_OBJECT('reason', ?))",
            restaurantId, paymentId, refundEventId, evType, reasonStr);

        writeBillingAudit(tx.tx(), restaurantId, actorUserId, "PAYMENT_REFUNDED", "payments", paymentId,
                          "reason", reasonStr);

        auto payment = fetchPaymentHydrated(tx.tx(), restaurantId, paymentId);
        auto inv = fetchInvoiceHydrated(tx.tx(), restaurantId, orderId);
        auto ord = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, orderId);
        tx.commit();
        return {BillingRepoStatus::Ok, std::move(payment), std::move(inv), std::move(ord)};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
