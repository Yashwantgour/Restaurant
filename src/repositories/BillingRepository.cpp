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
    if (!r["currency"].isNull()) {
        inv.currency = r["currency"].as<std::string>();
    }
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
        "o.order_number, o.status AS order_status, o.payment_status, inv.currency, rt.table_name, "
        "rs.setting_value AS receipt_footer "
        "FROM invoices inv "
        "INNER JOIN orders o ON o.restaurant_id = inv.restaurant_id AND o.order_id = inv.order_id "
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
    tx->execSqlSync("CALL billing010_lock(?, ?, 0)", restaurantId, orderId);
    const auto ordRows = tx->execSqlSync(
        "SELECT o.status, o.payment_status, CAST(o.subtotal AS CHAR) AS subtotal, "
        "CAST(o.tax_amount AS CHAR) AS tax_amount, "
        "CAST(o.discount_amount AS CHAR) AS discount_amount, "
        "CAST(o.total_amount AS CHAR) AS total_amount, "
        " (SELECT CAST(ROUND(r.tax_rate_percent * 100) AS SIGNED) "
        " FROM restaurants r WHERE r.restaurant_id = o.restaurant_id) AS tax_bps, "
        " (SELECT r.currency FROM restaurants r WHERE r.restaurant_id = o.restaurant_id) AS currency "
        "FROM orders o "
        "WHERE o.restaurant_id = ? AND o.order_id = ? FOR SHARE",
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
        "SELECT invoice_id, currency FROM invoices WHERE restaurant_id = ? AND order_id = ? FOR SHARE",
        restaurantId, orderId);

    const bool hasDiscountOverride =
        discountAmountCents.has_value() || discountBasisPoints.has_value();

    if (!existingRows.empty() && !hasDiscountOverride) {
        return {BillingRepoStatus::Ok, fetchInvoiceHydrated(tx, restaurantId, orderId)};
    }

    if (payStatus != "UNPAID" && hasDiscountOverride) {
        return {BillingRepoStatus::AlreadyPaid, std::nullopt};
    }
    if (!existingRows.empty() && existingRows[0]["currency"].isNull()) {
        return {BillingRepoStatus::InvoiceCurrencyUnknown, std::nullopt};
    }
    if (hasDiscountOverride && !tx->execSqlSync(
            "SELECT payment_id FROM payments WHERE restaurant_id = ? AND order_id = ? "
            "AND method = 'ONLINE' AND status = 'PENDING' LIMIT 1 FOR SHARE", restaurantId, orderId).empty()) {
        return {BillingRepoStatus::OnlineAttemptPending, std::nullopt};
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

    tx->execSqlSync("CALL billing010_price(?, ?, ?, ?, ?, ?, ?, ?)", restaurantId, orderId,
                    generatedInvoiceNumber, subDec, discDec, taxDec, totDec,
                    ordRows[0]["currency"].as<std::string>());
    auto invoice = fetchInvoiceHydrated(tx, restaurantId, orderId);
    writeBillingAudit(tx, restaurantId, actorUserId, existingRows.empty() ? "INVOICE_ISSUED" : "INVOICE_UPDATED",
                      "invoices", invoice->invoiceId, existingRows.empty() ? "invoiceNumber" : "totalAmount",
                      existingRows.empty() ? generatedInvoiceNumber : totDec);
    return {BillingRepoStatus::Ok, std::move(invoice)};
}

void completeSettledOrderLocked(const drogon::orm::DbClientPtr& tx,
                                 std::uint64_t restaurantId,
                                 std::uint64_t orderId,
                                 const std::string& currentOrderStatus,
                                 std::optional<std::uint64_t> actorUserId) {
    if (currentOrderStatus == "SERVED") {
        const std::string completed = "COMPLETED";
        const auto invRes = order_sql::syncInventoryForOrderLifecycleLocked(
            tx, restaurantId, orderId, completed, actorUserId);
        if (invRes.ok) {
            tx->execSqlSync(
                "UPDATE orders SET status = 'COMPLETED' "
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
            writeBillingAudit(tx, restaurantId, actorUserId, "ORDER_COMPLETION_DEFERRED",
                              "orders", orderId, "reason", invRes.message);
        }
    }
}

struct LockedPayment {
    std::uint64_t invoiceId;
    std::string orderStatus;
    std::string orderPaymentStatus;
    std::string invoiceStatus;
    std::int64_t orderTotal;
    std::int64_t invoiceTotal;
    std::int64_t paymentAmount;
    std::optional<std::string> invoiceCurrency;
    std::string paymentCurrency;
    std::string status;
    std::string method;
    std::string provider;
    std::string providerAccountId;
    std::string providerOrderId;
    std::string providerPaymentId;
};

std::optional<LockedPayment> lockPaymentContext(const drogon::orm::DbClientPtr& tx,
                                                std::uint64_t restaurantId,
                                                std::uint64_t orderId,
                                                std::uint64_t paymentId) {
    // The definer routine takes order, invoice, then payment write locks.
    tx->execSqlSync("CALL billing010_lock(?, ?, ?)", restaurantId, orderId, paymentId);
    const auto order = tx->execSqlSync(
        "SELECT status, payment_status, CAST(total_amount AS CHAR) AS total "
        "FROM orders WHERE restaurant_id = ? AND order_id = ? FOR SHARE",
        restaurantId, orderId);
    if (order.empty()) {
        return std::nullopt;
    }
    const auto invoice = tx->execSqlSync(
        "SELECT invoice_id, status, CAST(total_amount AS CHAR) AS total, currency "
        "FROM invoices WHERE restaurant_id = ? AND order_id = ? FOR SHARE", restaurantId, orderId);
    if (invoice.empty()) {
        return std::nullopt;
    }
    const auto invoiceId = invoice[0]["invoice_id"].as<std::uint64_t>();
    const auto payment = tx->execSqlSync(
        "SELECT status, method, provider, provider_account_id, provider_order_id, "
        "provider_payment_id, CAST(amount AS CHAR) AS amount, currency "
        "FROM payments WHERE restaurant_id = ? AND order_id = ? AND payment_id = ? "
        "AND invoice_id = ? FOR SHARE",
        restaurantId, orderId, paymentId, invoiceId);
    if (payment.empty()) {
        return std::nullopt;
    }
    const auto cents = [](const auto& field) {
        return order_sql::decimalToCents(field.template as<std::string>());
    };
    return LockedPayment{
        invoiceId, order[0]["status"].as<std::string>(), order[0]["payment_status"].as<std::string>(),
        invoice[0]["status"].as<std::string>(), cents(order[0]["total"]), cents(invoice[0]["total"]),
        cents(payment[0]["amount"]),
        invoice[0]["currency"].isNull() ? std::nullopt
                                       : std::optional{invoice[0]["currency"].as<std::string>()},
        payment[0]["currency"].as<std::string>(), payment[0]["status"].as<std::string>(),
        payment[0]["method"].as<std::string>(), payment[0]["provider"].as<std::string>(),
        payment[0]["provider_account_id"].as<std::string>(), payment[0]["provider_order_id"].as<std::string>(),
        payment[0]["provider_payment_id"].as<std::string>()};
}

bool hasSettlementLocked(const drogon::orm::DbClientPtr& tx,
                         std::uint64_t restaurantId, std::uint64_t orderId) {
    return !tx->execSqlSync(
        "SELECT payment_id FROM payments WHERE restaurant_id = ? AND order_id = ? "
        "AND status IN ('SUCCEEDED', 'REFUNDED') LIMIT 1 FOR SHARE", restaurantId, orderId).empty();
}

bool canRefundLocked(const drogon::orm::DbClientPtr& tx, const LockedPayment& payment,
                     std::uint64_t restaurantId, std::uint64_t orderId, std::uint64_t paymentId) {
    if (payment.status != "SUCCEEDED" || payment.orderPaymentStatus != "PAID" ||
        payment.invoiceStatus != "PAID" || payment.paymentAmount <= 0 ||
        payment.paymentAmount != payment.orderTotal || payment.paymentAmount != payment.invoiceTotal ||
        payment.paymentCurrency != payment.invoiceCurrency) {
        return false;
    }
    return tx->execSqlSync(
        "SELECT payment_id FROM payments WHERE restaurant_id = ? AND order_id = ? "
        "AND status IN ('SUCCEEDED', 'REFUNDED') AND payment_id <> ? LIMIT 1 FOR SHARE",
        restaurantId, orderId, paymentId).empty();
}

PaymentRepoResult finishPaymentMutation(TransactionScope& tx, BillingRepoStatus status,
                                        std::uint64_t restaurantId, std::uint64_t orderId,
                                        std::uint64_t paymentId) {
    auto payment = fetchPaymentHydrated(tx.tx(), restaurantId, paymentId);
    auto invoice = fetchInvoiceHydrated(tx.tx(), restaurantId, orderId);
    auto order = order_sql::fetchOrderHydrated(tx.tx(), restaurantId, orderId);
    tx.commit();
    return {status, std::move(payment), std::move(invoice), std::move(order)};
}

BillingRepoStatus providerEventResult(const std::string& state, bool replay) {
    if (state == "REQUIRES_COMPENSATION") return BillingRepoStatus::CompensationRequired;
    if (state == "INVALID_AMOUNT") return BillingRepoStatus::AmountMismatch;
    if (state == "INVALID_CURRENCY") return BillingRepoStatus::CurrencyMismatch;
    if (state == "UNKNOWN_CURRENCY") return BillingRepoStatus::InvoiceCurrencyUnknown;
    if (state == "BINDING_CONFLICT") return BillingRepoStatus::ProviderEventConflict;
    return replay || state == "DUPLICATE" ? BillingRepoStatus::WebhookReplay : BillingRepoStatus::Ok;
}

void recordPaymentReview(const drogon::orm::DbClientPtr& tx, const ProviderPaymentEvent& event,
                         std::uint64_t eventId, const std::string& reason) {
    // A bound review points to the immutable attempt through the authenticated event receipt.
    // An unknown provider order is kept for account-level manual triage without assigning a tenant.
    tx->execSqlSync(
        "CALL billing010_review(?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        eventId, event.provider, event.accountId, event.providerOrderId, event.providerPaymentId,
        event.id, event.payloadDigest, order_sql::centsToDecimal(event.amountCents), event.currency, reason);
}

std::string reconcileProviderPayment(const drogon::orm::DbClientPtr& tx, const LockedPayment& payment,
                                     const ProviderPaymentEvent& event, bool capture,
                                     std::uint64_t eventId, std::uint64_t restaurantId,
                                     std::uint64_t orderId, std::uint64_t paymentId,
                                     std::optional<std::uint64_t> actor) {
    // Preserve existing provider bindings even when there was no importable historical event.
    const auto bound = tx->execSqlSync(
        "SELECT payment_id, provider_payment_id FROM payments WHERE provider = ? AND provider_account_id = ? "
        "AND provider_payment_id = ? FOR SHARE", event.provider, event.accountId, event.providerPaymentId);
    if (!bound.empty() && (bound[0]["payment_id"].as<std::uint64_t>() != paymentId ||
                           bound[0]["provider_payment_id"].as<std::string>() != event.providerPaymentId)) {
        return "BINDING_CONFLICT";
    }
    if (!capture && !payment.providerPaymentId.empty() && payment.providerPaymentId != event.providerPaymentId &&
        tx->execSqlSync("SELECT reconciliation_id FROM payment_reconciliations WHERE restaurant_id = ? "
                       "AND payment_id = ? AND provider = ? AND provider_account_id = ? AND provider_payment_id = ? "
                       "AND capture_event_id IS NOT NULL FOR SHARE",
                       restaurantId, paymentId, event.provider, event.accountId, event.providerPaymentId).empty()) {
        return "BINDING_CONFLICT";
    }
    // Reserve the external capture identity before changing any local financial state.
    tx->execSqlSync(
        "CALL billing010_reconcile(?, ?, ?, ?, ?, ?, 0, 0, 0, '', '', '')",
        restaurantId, orderId, paymentId, event.provider, event.accountId, event.providerPaymentId);
    const auto item = tx->execSqlSync(
        "SELECT reconciliation_id, restaurant_id, order_id, payment_id, capture_event_id, refund_event_id, status "
        "FROM payment_reconciliations WHERE provider = ? AND provider_account_id = ? AND provider_payment_id = ? FOR SHARE",
        event.provider, event.accountId, event.providerPaymentId);
    if (item[0]["restaurant_id"].as<std::uint64_t>() != restaurantId ||
        item[0]["order_id"].as<std::uint64_t>() != orderId ||
        item[0]["payment_id"].as<std::uint64_t>() != paymentId) {
        return "BINDING_CONFLICT";
    }
    const auto reconciliationId = item[0]["reconciliation_id"].as<std::uint64_t>();
    const std::string previous = item[0]["status"].as<std::string>();
    const bool captured = !item[0]["capture_event_id"].isNull();
    const bool refunded = !item[0]["refund_event_id"].isNull();

    if (capture && captured) {
        return previous == "REQUIRES_COMPENSATION" || previous == "COMPENSATION_PENDING"
            ? "REQUIRES_COMPENSATION" : "DUPLICATE";
    }
    if (!capture && refunded) {
        return "DUPLICATE";
    }

    std::string state = "PENDING";
    std::string error;
    if (capture) {
        const bool invoiceMatches = payment.invoiceCurrency == payment.paymentCurrency &&
            payment.invoiceTotal == payment.paymentAmount && payment.orderTotal == payment.paymentAmount;
        const bool payable = invoiceMatches && bound.empty() && payment.providerPaymentId.empty() &&
            (payment.status == "PENDING" || payment.status == "FAILED") &&
            payment.orderStatus != "CANCELLED" && payment.orderPaymentStatus == "UNPAID" &&
            payment.invoiceStatus == "ISSUED" && !hasSettlementLocked(tx, restaurantId, orderId);
        std::string reason;
        if (!bound.empty()) {
            reason = "HISTORICAL_CAPTURE";
            state = "MANUAL_REVIEW";
            if (payment.status == "REFUNDED" && refunded) {
                state = "RESOLVED";
            } else if (payment.status == "SUCCEEDED" && !refunded) {
                state = "SETTLED";
            } else if (refunded && canRefundLocked(tx, payment, restaurantId, orderId, paymentId)) {
                tx->execSqlSync("CALL billing010_finance(?, ?, ?, ?, ?, 'REFUND', 0, ?, 0, '', '')",
                               restaurantId, orderId, paymentId, payment.invoiceId, event.providerPaymentId,
                               item[0]["refund_event_id"].as<std::uint64_t>());
                state = "RESOLVED";
            }
            if (state == "MANUAL_REVIEW") error = "LOCAL_STATE_INCONSISTENT";
        } else if (payable) {
            tx->execSqlSync("CALL billing010_finance(?, ?, ?, ?, ?, ?, ?, ?, 0, '', '')",
                           restaurantId, orderId, paymentId, payment.invoiceId, event.providerPaymentId,
                           std::string(refunded ? "EARLY_REFUND" : "CAPTURE"), eventId,
                           refunded ? item[0]["refund_event_id"].as<std::uint64_t>() : 0);
            if (!refunded) {
                completeSettledOrderLocked(tx, restaurantId, orderId, payment.orderStatus, actor);
            }
            state = refunded ? "RESOLVED" : "SETTLED";
            reason = refunded ? "REFUND_BEFORE_CAPTURE" : "ORDER_SETTLEMENT";
        } else {
            state = refunded ? "RESOLVED" : "REQUIRES_COMPENSATION";
            reason = payment.orderStatus == "CANCELLED" ? "CANCELLED_ORDER_CAPTURE" :
                !invoiceMatches ? "INVOICE_SNAPSHOT_CHANGED" : "LOSING_CAPTURE";
        }
        tx->execSqlSync("CALL billing010_reconcile(?, ?, ?, ?, ?, ?, ?, ?, 0, ?, ?, ?)",
                       restaurantId, orderId, paymentId, event.provider, event.accountId, event.providerPaymentId,
                       reconciliationId, eventId, state, reason, error);
        return state;
    }

    if (captured) {
        if (previous == "SETTLED" && payment.providerPaymentId == event.providerPaymentId &&
            canRefundLocked(tx, payment, restaurantId, orderId, paymentId)) {
            tx->execSqlSync("CALL billing010_finance(?, ?, ?, ?, ?, 'REFUND', 0, ?, 0, '', '')",
                           restaurantId, orderId, paymentId, payment.invoiceId, event.providerPaymentId, eventId);
            state = "RESOLVED";
        } else if (previous == "REQUIRES_COMPENSATION" || previous == "COMPENSATION_PENDING") {
            state = "RESOLVED";
        } else {
            state = "MANUAL_REVIEW";
            error = "LOCAL_STATE_INCONSISTENT";
        }
    }
    tx->execSqlSync("CALL billing010_reconcile(?, ?, ?, ?, ?, ?, ?, 0, ?, ?, '', ?)",
                   restaurantId, orderId, paymentId, event.provider, event.accountId, event.providerPaymentId,
                   reconciliationId, eventId, state, error);
    return state;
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
    const auto client = db();
    return executeWithDeadlockRetry([&]() -> InvoiceRepoResult {
        TransactionScope tx(client);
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
    });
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
    const auto client = db();
    return executeWithDeadlockRetry([&]() -> PaymentRepoResult {
        TransactionScope tx(client);
        try {
            auto invRes = ensureInvoiceLocked(
                tx.tx(), restaurantId, actorUserId, input.orderId, generatedInvoiceNumber,
                std::nullopt, std::nullopt);
            if (invRes.status != BillingRepoStatus::Ok || !invRes.invoice.has_value()) {
                tx.rollback();
                return {invRes.status, std::nullopt, std::nullopt, std::nullopt};
            }

            const auto& inv = *invRes.invoice;
            if (inv.paymentStatus != "UNPAID" || inv.status != "ISSUED" ||
                hasSettlementLocked(tx.tx(), restaurantId, input.orderId)) {
                tx.rollback();
                return {BillingRepoStatus::AlreadyPaid, std::nullopt, std::nullopt, std::nullopt};
            }
            if (!inv.currency) {
                tx.rollback();
                return {BillingRepoStatus::InvoiceCurrencyUnknown, std::nullopt, std::nullopt, std::nullopt};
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
            if (isOnline && (input.provider != "RAZORPAY" || input.providerAccountId.empty() ||
                             !input.generatedProviderOrderId || input.generatedProviderOrderId->empty())) {
                tx.rollback();
                return {BillingRepoStatus::InvalidState, std::nullopt, std::nullopt, std::nullopt};
            }
            const std::string pordVal = input.generatedProviderOrderId.value_or("");
            tx.tx()->execSqlSync("CALL billing010_start(?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                               restaurantId, input.orderId, actorUserId, inv.invoiceId, input.method, input.provider,
                               input.providerAccountId, pordVal, inv.totalAmount, *inv.currency);
            const auto paymentRow = isOnline
                ? tx.tx()->execSqlSync("SELECT payment_id FROM payments WHERE restaurant_id = ? AND order_id = ? "
                                      "AND provider = ? AND provider_account_id = ? AND provider_order_id = ? FOR SHARE",
                                      restaurantId, input.orderId, input.provider, input.providerAccountId, pordVal)
                : tx.tx()->execSqlSync("SELECT payment_id FROM billing_order_settlement_claims "
                                      "WHERE restaurant_id = ? AND order_id = ? FOR SHARE", restaurantId, input.orderId);
            const auto paymentId = paymentRow[0]["payment_id"].as<std::uint64_t>();

            if (!isOnline) {
                completeSettledOrderLocked(tx.tx(), restaurantId, input.orderId, inv.orderStatus, actorUserId);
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
    });
}

PaymentRepoResult MySqlBillingRepository::processWebhookEvent(
    const ProviderPaymentEvent& event,
    const std::optional<PaymentVerificationTarget>& target) {
    const auto client = db();
    const bool capture = event.type == "payment.succeeded" || event.type == "payment.captured";
    const bool refund = event.type == "payment.refunded" || event.type == "refund.processed";
    // Resolve the candidate without taking payment locks. Recheck the binding under the order lock.
    const auto candidate = client->execSqlSync(
        "SELECT restaurant_id, order_id, payment_id FROM payments "
        "WHERE provider = ? AND provider_account_id = ? AND provider_order_id = ?",
        event.provider, event.accountId, event.providerOrderId);
    if (candidate.size() != 1) {
        if (!target && (capture || refund)) {
            executeWithDeadlockRetry([&] {
                TransactionScope tx(client);
                recordPaymentReview(tx.tx(), event, 0, "UNKNOWN_PROVIDER_ORDER");
                tx.commit();
            });
        }
        return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
    }
    const auto restaurantId = candidate[0]["restaurant_id"].as<std::uint64_t>();
    const auto orderId = candidate[0]["order_id"].as<std::uint64_t>();
    const auto paymentId = candidate[0]["payment_id"].as<std::uint64_t>();
    if (target && (target->restaurantId != restaurantId || target->paymentId != paymentId)) {
        return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
    }
    const std::optional<std::uint64_t> actor = target ? std::optional{target->userId} : std::nullopt;
    return executeWithDeadlockRetry([&]() -> PaymentRepoResult {
        TransactionScope tx(client);
        const auto payment = lockPaymentContext(tx.tx(), restaurantId, orderId, paymentId);
        if (!payment || payment->method != "ONLINE" || payment->provider != event.provider ||
            payment->providerAccountId != event.accountId || payment->providerOrderId != event.providerOrderId) {
            return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
        }

        const auto& db = tx.tx();
        db->execSqlSync("CALL billing013_receive(?, ?, ?)",
                        restaurantId, paymentId, event.authenticatedBody);
        const auto receipt = db->execSqlSync(
            "SELECT event_id, restaurant_id, payment_id, event_type, payload_sha256, processing_status "
            "FROM payment_events WHERE provider = ? AND provider_account_id = ? AND event_key = ? FOR SHARE",
            event.provider, event.accountId, event.id);
        if (receipt.size() != 1) {
            throw std::runtime_error("Provider receipt identity differs from the authenticated request");
        }
        const auto eventId = receipt[0]["event_id"].as<std::uint64_t>();
        const std::string previous = receipt[0]["processing_status"].as<std::string>();
        const bool legacy = previous == "LEGACY";
        const bool samePayload = !receipt[0]["payload_sha256"].isNull() &&
            receipt[0]["payload_sha256"].as<std::string>() == event.payloadDigest;
        if (!samePayload || receipt[0]["restaurant_id"].as<std::uint64_t>() != restaurantId ||
            receipt[0]["payment_id"].as<std::uint64_t>() != paymentId) {
            db->execSqlSync(
                "CALL billing010_conflict(?, ?, ?, ?)", eventId, restaurantId, paymentId, event.payloadDigest);
            if (capture || refund) {
                recordPaymentReview(db, event, eventId, "EVENT_IDENTITY_CONFLICT");
            }
            tx.commit();
            return {BillingRepoStatus::ProviderEventConflict, std::nullopt, std::nullopt, std::nullopt};
        }

        const bool replay = previous != "RECEIVED";
        std::string state = previous;
        if (legacy) {
            state = receipt[0]["event_type"].as<std::string>() == "payment.capture_conflict"
                ? "REQUIRES_COMPENSATION" : "APPLIED";
        } else if (!replay) {
            if (payment->paymentCurrency != event.currency) {
                state = "INVALID_CURRENCY";
            } else if (event.amountCents != payment->paymentAmount) {
                state = "INVALID_AMOUNT";
            } else if (capture || refund) {
                state = reconcileProviderPayment(db, *payment, event, capture, eventId, restaurantId, orderId,
                                                 paymentId, actor);
            } else {
                state = payment->status == "PENDING" ? "APPLIED" : "DUPLICATE";
            }

            if ((capture || refund) && (state == "INVALID_AMOUNT" || state == "INVALID_CURRENCY" ||
                                        state == "BINDING_CONFLICT")) {
                recordPaymentReview(db, event, eventId, state);
            }

            db->execSqlSync("CALL billing013_event_state(?, ?)", eventId, state);
            writeBillingAudit(db, restaurantId, actor, "PAYMENT_PROVIDER_EVENT", "payments", paymentId,
                              "eventStatus", state);
        }

        const auto result = providerEventResult(state, replay);
        if (result != BillingRepoStatus::Ok && result != BillingRepoStatus::WebhookReplay) {
            tx.commit();
            return {result, std::nullopt, std::nullopt, std::nullopt, state};
        }
        auto response = finishPaymentMutation(tx, result, restaurantId, orderId, paymentId);
        response.providerEventStatus = state;
        return response;
    });
}

namespace {
models::RefundRequestRecord refundRequestRow(const drogon::orm::Row& r) {
    models::RefundRequestRecord q;
    q.requestId = r["request_id"].as<std::uint64_t>();
    q.paymentId = r["payment_id"].as<std::uint64_t>();
    q.requestedBy = r["requested_by"].as<std::uint64_t>();
    if (!r["decided_by"].isNull()) q.decidedBy = r["decided_by"].as<std::uint64_t>();
    q.reason = r["reason"].as<std::string>();
    q.status = r["status"].as<std::string>();
    q.requestedAt = r["requested_at"].as<std::string>();
    if (!r["decision_note"].isNull()) q.decisionNote = r["decision_note"].as<std::string>();
    if (!r["decided_at"].isNull()) q.decidedAt = r["decided_at"].as<std::string>();
    return q;
}
} // namespace

std::vector<models::RefundRequestRecord> MySqlBillingRepository::listRefundRequests(std::uint64_t restaurantId) {
    const auto rows = db()->execSqlSync(
        "SELECT * FROM refund_requests WHERE restaurant_id=? ORDER BY (status='PENDING') DESC,request_id DESC LIMIT 500",
        restaurantId);
    std::vector<models::RefundRequestRecord> out;
    for (const auto& r : rows) out.push_back(refundRequestRow(r));
    return out;
}

RefundRequestRepoResult MySqlBillingRepository::requestRefund(
    std::uint64_t restaurantId, std::uint64_t actor, std::uint64_t paymentId, const std::string& reason) {
    const auto client = db();
    if (client->execSqlSync("SELECT payment_id FROM payments WHERE restaurant_id=? AND payment_id=?",
        restaurantId,paymentId).empty()) return {BillingRepoStatus::NotFound,std::nullopt};
    // The definer procedure owns the transaction and all financial locks. Do not nest it in TransactionScope.
    return executeWithDeadlockRetry([&]() -> RefundRequestRepoResult {
        try {
            const auto rows=client->execSqlSync("CALL billing015_refund_request(?,?,?,?)",restaurantId,paymentId,actor,reason);
            if (rows.empty()) return {BillingRepoStatus::InvalidState,std::nullopt};
            return {BillingRepoStatus::Ok,refundRequestRow(rows[0])};
        } catch (const drogon::orm::DrogonDbException& ex) {
            const auto* sqlError=dynamic_cast<const drogon::orm::SqlError*>(&ex.base());
            if (sqlError && sqlError->errcode()==1644) return {BillingRepoStatus::InvalidState,std::nullopt};
            throw;
        }
    });
}

RefundRequestRepoResult MySqlBillingRepository::decideRefund(
    std::uint64_t restaurantId, std::uint64_t actor, std::uint64_t paymentId, std::uint64_t requestId,
    const std::string& decision, const std::string& note, const std::string& eventId) {
    const auto client = db();
    if (client->execSqlSync("SELECT request_id FROM refund_requests WHERE restaurant_id=? AND payment_id=? AND request_id=?",
        restaurantId,paymentId,requestId).empty()) return {BillingRepoStatus::NotFound,std::nullopt};
    return executeWithDeadlockRetry([&]() -> RefundRequestRepoResult {
        try {
            const auto rows=client->execSqlSync("CALL billing015_refund_decide(?,?,?,?,?,?,?)",
                restaurantId,paymentId,requestId,actor,decision,note,eventId);
            if (rows.empty()) return {BillingRepoStatus::InvalidState,std::nullopt};
            return {BillingRepoStatus::Ok,refundRequestRow(rows[0])};
        } catch (const drogon::orm::DrogonDbException& ex) {
            const auto* sqlError=dynamic_cast<const drogon::orm::SqlError*>(&ex.base());
            if (sqlError && sqlError->errcode()==1644) return {BillingRepoStatus::InvalidState,std::nullopt};
            throw;
        }
    });
}

PaymentRepoResult MySqlBillingRepository::refundPayment(
    std::uint64_t, std::uint64_t, std::uint64_t, const std::string&, const std::optional<std::string>&) {
    // Direct refunds are retired. Only the approved request path can settle an offline refund.
    return {BillingRepoStatus::InvalidState,std::nullopt,std::nullopt,std::nullopt};
}

}  // namespace restaurant::repositories
