#include "repositories/ReportRepository.h"

#include "repositories/OrderSqlHelper.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::repositories {
namespace {

std::string toStartTimestamp(const std::string& dateYmd) {
    return dateYmd + " 00:00:00.000";
}

std::string toInclusiveEndBound(const std::string& dateYmd) {
    return dateYmd + " 23:59:59.999";
}

std::string selectBucketExpression(const std::string& granularity) {
    if (granularity == "weekly") {
        return "DATE_FORMAT(DATE_SUB(DATE(created_at), INTERVAL WEEKDAY(created_at) DAY), '%Y-%m-%d')";
    }
    if (granularity == "monthly") {
        return "DATE_FORMAT(created_at, '%Y-%m')";
    }
    return "DATE_FORMAT(created_at, '%Y-%m-%d')";
}

}  // namespace

MySqlReportRepository::MySqlReportRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlReportRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlReportRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::string MySqlReportRepository::fetchRestaurantCurrency(std::uint64_t restaurantId) const {
    const auto rows = db()->execSqlSync(
        "SELECT currency FROM restaurants WHERE restaurant_id = ? LIMIT 1",
        restaurantId);
    if (rows.empty() || rows[0]["currency"].isNull()) {
        return "INR";
    }
    return rows[0]["currency"].as<std::string>();
}

models::SalesReport MySqlReportRepository::getSalesReport(
    std::uint64_t restaurantId,
    const std::string& granularity,
    const models::ReportDateRange& range) {
    const std::string startTs = toStartTimestamp(range.fromDate);
    const std::string endTs = toInclusiveEndBound(range.toDate);
    const std::string bucketExpr = selectBucketExpression(granularity);

    const std::string sql =
        "SELECT " + bucketExpr + " AS bucket_key, "
        "COUNT(*) AS order_count, "
        "SUM(CASE WHEN payment_status = 'PAID' THEN 1 ELSE 0 END) AS paid_order_count, "
        "CAST(COALESCE(SUM(subtotal), 0) AS CHAR) AS subtotal_sum, "
        "CAST(COALESCE(SUM(tax_amount), 0) AS CHAR) AS tax_sum, "
        "CAST(COALESCE(SUM(discount_amount), 0) AS CHAR) AS discount_sum, "
        "CAST(COALESCE(SUM(total_amount), 0) AS CHAR) AS gross_sum, "
        "CAST(COALESCE(SUM(CASE WHEN payment_status = 'PAID' THEN total_amount ELSE 0 END), 0) AS CHAR) AS paid_sum "
        "FROM orders "
        "WHERE restaurant_id = ? AND status <> 'CANCELLED' "
        "AND created_at >= ? AND created_at <= ? "
        "GROUP BY bucket_key "
        "ORDER BY bucket_key ASC";

    const auto rows = db()->execSqlSync(sql, restaurantId, startTs, endTs);

    models::SalesReport report;
    report.granularity = granularity;
    report.range = range;
    report.currency = fetchRestaurantCurrency(restaurantId);

    std::int64_t sumSubCents = 0;
    std::int64_t sumTaxCents = 0;
    std::int64_t sumDiscCents = 0;
    std::int64_t sumGrossCents = 0;
    std::int64_t sumPaidCents = 0;

    for (const auto& r : rows) {
        models::SalesPeriodBucket b;
        b.periodKey = r["bucket_key"].as<std::string>();
        b.orderCount = r["order_count"].as<std::uint64_t>();
        b.paidOrderCount = r["paid_order_count"].as<std::uint64_t>();

        const std::int64_t subC = order_sql::decimalToCents(r["subtotal_sum"].as<std::string>());
        const std::int64_t taxC = order_sql::decimalToCents(r["tax_sum"].as<std::string>());
        const std::int64_t discC = order_sql::decimalToCents(r["discount_sum"].as<std::string>());
        const std::int64_t grossC = order_sql::decimalToCents(r["gross_sum"].as<std::string>());
        const std::int64_t paidC = order_sql::decimalToCents(r["paid_sum"].as<std::string>());

        b.subtotal = order_sql::centsToDecimal(subC);
        b.taxAmount = order_sql::centsToDecimal(taxC);
        b.discountAmount = order_sql::centsToDecimal(discC);
        b.grossRevenue = order_sql::centsToDecimal(grossC);
        b.paidRevenue = order_sql::centsToDecimal(paidC);
        if (b.orderCount > 0) {
            const std::int64_t oc = static_cast<std::int64_t>(b.orderCount);
            b.averageOrderValue = order_sql::centsToDecimal((grossC + oc / 2) / oc);
        }

        report.totalOrders += b.orderCount;
        report.paidOrders += b.paidOrderCount;
        sumSubCents += subC;
        sumTaxCents += taxC;
        sumDiscCents += discC;
        sumGrossCents += grossC;
        sumPaidCents += paidC;

        report.buckets.push_back(std::move(b));
    }

    report.totalSubtotal = order_sql::centsToDecimal(sumSubCents);
    report.totalTax = order_sql::centsToDecimal(sumTaxCents);
    report.totalDiscount = order_sql::centsToDecimal(sumDiscCents);
    report.totalRevenue = order_sql::centsToDecimal(sumGrossCents);
    report.totalPaidRevenue = order_sql::centsToDecimal(sumPaidCents);
    if (report.totalOrders > 0) {
        const std::int64_t oc = static_cast<std::int64_t>(report.totalOrders);
        report.averageOrderValue = order_sql::centsToDecimal((sumGrossCents + oc / 2) / oc);
    }

    return report;
}

std::vector<models::TopSellingItemRow> MySqlReportRepository::getTopSellingItems(
    std::uint64_t restaurantId,
    const models::ReportDateRange& range,
    std::uint32_t limit,
    std::string& currencyOut) {
    currencyOut = fetchRestaurantCurrency(restaurantId);
    const std::string startTs = toStartTimestamp(range.fromDate);
    const std::string endTs = toInclusiveEndBound(range.toDate);

    const auto rows = db()->execSqlSync(
        "SELECT oi.item_id, "
        "COALESCE(MAX(mi.name), MAX(oi.item_name_snapshot)) AS item_name_snapshot, "
        "COALESCE(mc.name, 'Uncategorized') AS category_name, "
        "SUM(oi.quantity) AS units_sold, "
        "COUNT(DISTINCT oi.order_id) AS order_count, "
        "CAST(COALESCE(SUM(oi.line_total), 0) AS CHAR) AS revenue_sum "
        "FROM order_items oi "
        "INNER JOIN orders o ON o.restaurant_id = oi.restaurant_id AND o.order_id = oi.order_id "
        "LEFT JOIN menu_items mi ON mi.restaurant_id = oi.restaurant_id AND mi.item_id = oi.item_id "
        "LEFT JOIN menu_categories mc ON mc.restaurant_id = mi.restaurant_id AND mc.category_id = mi.category_id "
        "WHERE oi.restaurant_id = ? AND o.status <> 'CANCELLED' "
        "AND o.created_at >= ? AND o.created_at <= ? "
        "GROUP BY oi.item_id, category_name "
        "ORDER BY units_sold DESC, SUM(oi.line_total) DESC, oi.item_id ASC "
        "LIMIT ?",
        restaurantId, startTs, endTs, limit);

    std::vector<models::TopSellingItemRow> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        models::TopSellingItemRow row;
        row.itemId = r["item_id"].as<std::uint64_t>();
        row.itemName = r["item_name_snapshot"].as<std::string>();
        row.categoryName = r["category_name"].as<std::string>();
        row.unitsSold = r["units_sold"].as<std::uint64_t>();
        row.orderCount = r["order_count"].as<std::uint64_t>();
        row.revenue = order_sql::centsToDecimal(
            order_sql::decimalToCents(r["revenue_sum"].as<std::string>()));
        out.push_back(std::move(row));
    }
    return out;
}

std::vector<models::CategorySalesRow> MySqlReportRepository::getCategorySales(
    std::uint64_t restaurantId,
    const models::ReportDateRange& range,
    std::string& currencyOut) {
    currencyOut = fetchRestaurantCurrency(restaurantId);
    const std::string startTs = toStartTimestamp(range.fromDate);
    const std::string endTs = toInclusiveEndBound(range.toDate);

    const auto rows = db()->execSqlSync(
        "SELECT COALESCE(mc.category_id, 0) AS category_id, "
        "COALESCE(mc.name, 'Uncategorized') AS category_name, "
        "COUNT(DISTINCT oi.item_id) AS item_count, "
        "SUM(oi.quantity) AS units_sold, "
        "CAST(COALESCE(SUM(oi.line_total), 0) AS CHAR) AS revenue_sum "
        "FROM order_items oi "
        "INNER JOIN orders o ON o.restaurant_id = oi.restaurant_id AND o.order_id = oi.order_id "
        "LEFT JOIN menu_items mi ON mi.restaurant_id = oi.restaurant_id AND mi.item_id = oi.item_id "
        "LEFT JOIN menu_categories mc ON mc.restaurant_id = mi.restaurant_id AND mc.category_id = mi.category_id "
        "WHERE oi.restaurant_id = ? AND o.status <> 'CANCELLED' "
        "AND o.created_at >= ? AND o.created_at <= ? "
        "GROUP BY COALESCE(mc.category_id, 0), category_name "
        "ORDER BY SUM(oi.line_total) DESC, units_sold DESC, category_id ASC",
        restaurantId, startTs, endTs);

    std::vector<models::CategorySalesRow> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        models::CategorySalesRow row;
        row.categoryId = r["category_id"].as<std::uint64_t>();
        row.categoryName = r["category_name"].as<std::string>();
        row.itemCount = r["item_count"].as<std::uint64_t>();
        row.unitsSold = r["units_sold"].as<std::uint64_t>();
        row.revenue = order_sql::centsToDecimal(
            order_sql::decimalToCents(r["revenue_sum"].as<std::string>()));
        out.push_back(std::move(row));
    }
    return out;
}

models::PaymentReport MySqlReportRepository::getPaymentReport(
    std::uint64_t restaurantId,
    const models::ReportDateRange& range) {
    const std::string startTs = toStartTimestamp(range.fromDate);
    const std::string endTs = toInclusiveEndBound(range.toDate);

    const auto rows = db()->execSqlSync(
        "SELECT method, status, COUNT(*) AS tx_count, "
        "CAST(COALESCE(SUM(amount), 0) AS CHAR) AS amount_sum "
        "FROM payments "
        "WHERE restaurant_id = ? AND created_at >= ? AND created_at <= ? "
        "GROUP BY method, status "
        "ORDER BY method ASC, status ASC",
        restaurantId, startTs, endTs);

    models::PaymentReport rep;
    rep.range = range;
    rep.currency = fetchRestaurantCurrency(restaurantId);

    std::int64_t succCents = 0;
    std::int64_t refCents = 0;
    for (const auto& r : rows) {
        models::PaymentMethodSummaryRow row;
        row.method = r["method"].as<std::string>();
        row.status = r["status"].as<std::string>();
        row.transactionCount = r["tx_count"].as<std::uint64_t>();
        const std::int64_t amtC = order_sql::decimalToCents(r["amount_sum"].as<std::string>());
        row.totalAmount = order_sql::centsToDecimal(amtC);

        if (row.status == "SUCCEEDED") {
            rep.succeededCount += row.transactionCount;
            succCents += amtC;
        } else if (row.status == "PENDING") {
            rep.pendingCount += row.transactionCount;
        } else if (row.status == "FAILED") {
            rep.failedCount += row.transactionCount;
        } else if (row.status == "REFUNDED") {
            rep.refundedCount += row.transactionCount;
            refCents += amtC;
        }

        rep.breakdown.push_back(std::move(row));
    }

    rep.succeededAmount = order_sql::centsToDecimal(succCents);
    rep.refundedAmount = order_sql::centsToDecimal(refCents);
    rep.netCollectedAmount = order_sql::centsToDecimal(succCents);
    return rep;
}

models::OrdersReport MySqlReportRepository::getOrdersReport(
    std::uint64_t restaurantId,
    const models::ReportDateRange& range) {
    const std::string startTs = toStartTimestamp(range.fromDate);
    const std::string endTs = toInclusiveEndBound(range.toDate);

    const auto aggRows = db()->execSqlSync(
        "SELECT COUNT(*) AS total_orders, "
        "SUM(CASE WHEN status IN ('PLACED', 'ACCEPTED', 'PREPARING', 'READY', 'SERVED') THEN 1 ELSE 0 END) AS active_orders, "
        "SUM(CASE WHEN status = 'COMPLETED' THEN 1 ELSE 0 END) AS completed_orders, "
        "SUM(CASE WHEN status = 'CANCELLED' THEN 1 ELSE 0 END) AS cancelled_orders, "
        "CAST(COALESCE(SUM(CASE WHEN status <> 'CANCELLED' THEN total_amount ELSE 0 END), 0) AS CHAR) AS non_cancel_sum, "
        "CAST(COALESCE(SUM(CASE WHEN status = 'CANCELLED' THEN total_amount ELSE 0 END), 0) AS CHAR) AS cancel_sum "
        "FROM orders WHERE restaurant_id = ? AND created_at >= ? AND created_at <= ?",
        restaurantId, startTs, endTs);

    models::OrdersReport rep;
    rep.range = range;
    rep.currency = fetchRestaurantCurrency(restaurantId);

    if (!aggRows.empty()) {
        const auto& r = aggRows[0];
        rep.totalOrders = r["total_orders"].as<std::uint64_t>();
        rep.activeOrders = r["active_orders"].isNull() ? 0 : r["active_orders"].as<std::uint64_t>();
        rep.completedOrders =
            r["completed_orders"].isNull() ? 0 : r["completed_orders"].as<std::uint64_t>();
        rep.cancelledOrders =
            r["cancelled_orders"].isNull() ? 0 : r["cancelled_orders"].as<std::uint64_t>();
        const std::int64_t nonCancelCents =
            order_sql::decimalToCents(r["non_cancel_sum"].as<std::string>());
        const std::int64_t cancelCents =
            order_sql::decimalToCents(r["cancel_sum"].as<std::string>());
        rep.nonCancelledRevenue = order_sql::centsToDecimal(nonCancelCents);
        rep.cancelledAmount = order_sql::centsToDecimal(cancelCents);

        const std::uint64_t nonCancelCount =
            rep.totalOrders > rep.cancelledOrders ? (rep.totalOrders - rep.cancelledOrders) : 0;
        if (nonCancelCount > 0) {
            const std::int64_t ncc = static_cast<std::int64_t>(nonCancelCount);
            rep.averageOrderValue =
                order_sql::centsToDecimal((nonCancelCents + ncc / 2) / ncc);
        }
    }

    const auto cancelRows = db()->execSqlSync(
        "SELECT o.order_id, o.order_number, o.order_source, "
        "CAST(o.total_amount AS CHAR) AS total_amount, "
        "(SELECT h.reason FROM order_status_history h "
        " WHERE h.restaurant_id = o.restaurant_id AND h.order_id = o.order_id "
        " AND h.new_status = 'CANCELLED' ORDER BY h.history_id DESC LIMIT 1) AS reason, "
        "DATE_FORMAT(o.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at "
        "FROM orders o "
        "WHERE o.restaurant_id = ? AND o.status = 'CANCELLED' "
        "AND o.created_at >= ? AND o.created_at <= ? "
        "ORDER BY o.order_id DESC LIMIT 50",
        restaurantId, startTs, endTs);

    rep.recentCancelled.reserve(cancelRows.size());
    for (const auto& r : cancelRows) {
        models::CancelledOrderSummaryRow cr;
        cr.orderId = r["order_id"].as<std::uint64_t>();
        cr.orderNumber = r["order_number"].as<std::string>();
        cr.orderSource = r["order_source"].as<std::string>();
        cr.totalAmount = r["total_amount"].as<std::string>();
        if (!r["reason"].isNull()) {
            cr.reason = r["reason"].as<std::string>();
        }
        cr.createdAt = r["created_at"].as<std::string>();
        rep.recentCancelled.push_back(std::move(cr));
    }

    return rep;
}

models::InventoryReport MySqlReportRepository::getInventoryReport(
    std::uint64_t restaurantId,
    const models::ReportDateRange& range) {
    const std::string startTs = toStartTimestamp(range.fromDate);
    const std::string endTs = toInclusiveEndBound(range.toDate);

    const auto rows = db()->execSqlSync(
        "SELECT ing.ingredient_id, ing.name, ing.unit, ing.is_active, "
        "CAST(ing.current_quantity AS CHAR) AS current_quantity, "
        "CAST(ing.low_stock_threshold AS CHAR) AS low_stock_threshold, "
        "CAST(COALESCE(SUM(CASE WHEN it.transaction_type = 'PURCHASE' THEN it.quantity_delta ELSE 0 END), 0) AS CHAR) AS purchased_qty, "
        "CAST(COALESCE(-SUM(CASE WHEN it.transaction_type = 'ORDER_DEDUCTION' THEN it.quantity_delta ELSE 0 END), 0) AS CHAR) AS deducted_qty, "
        "CAST(COALESCE(SUM(CASE WHEN it.transaction_type = 'ADJUSTMENT' AND it.reference_type = 'ORDER_CANCEL' THEN it.quantity_delta ELSE 0 END), 0) AS CHAR) AS restored_qty, "
        "CAST(COALESCE(-SUM(CASE WHEN it.transaction_type = 'WASTAGE' THEN it.quantity_delta ELSE 0 END), 0) AS CHAR) AS wastage_qty, "
        "CAST(COALESCE(SUM(CASE WHEN it.transaction_type = 'ADJUSTMENT' AND COALESCE(it.reference_type, '') <> 'ORDER_CANCEL' THEN it.quantity_delta ELSE 0 END), 0) AS CHAR) AS adj_qty "
        "FROM ingredients ing "
        "LEFT JOIN inventory_transactions it "
        "  ON it.restaurant_id = ing.restaurant_id AND it.ingredient_id = ing.ingredient_id "
        "  AND it.created_at >= ? AND it.created_at <= ? "
        "WHERE ing.restaurant_id = ? "
        "GROUP BY ing.ingredient_id, ing.name, ing.unit, ing.is_active, ing.current_quantity, ing.low_stock_threshold "
        "ORDER BY ing.name ASC, ing.ingredient_id ASC",
        startTs, endTs, restaurantId);

    models::InventoryReport rep;
    rep.range = range;
    rep.items.reserve(rows.size());
    for (const auto& r : rows) {
        models::InventoryUsageRow row;
        row.ingredientId = r["ingredient_id"].as<std::uint64_t>();
        row.ingredientName = r["name"].as<std::string>();
        row.unit = r["unit"].as<std::string>();
        const bool isActive = r["is_active"].as<int>() != 0;
        const std::int64_t currM =
            order_sql::decimalToMilli(r["current_quantity"].as<std::string>());
        const std::int64_t threshM =
            order_sql::decimalToMilli(r["low_stock_threshold"].as<std::string>());
        row.currentQuantity = order_sql::milliToDecimal(currM);
        row.lowStockThreshold = order_sql::milliToDecimal(threshM);
        row.isLowStock = isActive && (currM <= threshM);

        if (isActive) {
            ++rep.activeIngredients;
            if (row.isLowStock) {
                ++rep.lowStockCount;
            }
        }

        const std::int64_t purchasedM =
            order_sql::decimalToMilli(r["purchased_qty"].as<std::string>());
        const std::int64_t deductedM =
            order_sql::decimalToMilli(r["deducted_qty"].as<std::string>());
        const std::int64_t restoredM =
            order_sql::decimalToMilli(r["restored_qty"].as<std::string>());
        const std::int64_t wastageM =
            order_sql::decimalToMilli(r["wastage_qty"].as<std::string>());
        const std::int64_t adjM =
            order_sql::decimalToMilli(r["adj_qty"].as<std::string>());

        const std::int64_t netConsumedM = (deductedM > restoredM) ? (deductedM - restoredM) : 0;

        row.purchasedQuantity = order_sql::milliToDecimal(purchasedM);
        row.orderDeductedQuantity = order_sql::milliToDecimal(deductedM);
        row.cancelRestoredQuantity = order_sql::milliToDecimal(restoredM);
        row.netConsumedQuantity = order_sql::milliToDecimal(netConsumedM);
        row.wastageQuantity = order_sql::milliToDecimal(wastageM);
        row.manualAdjustmentQuantity = order_sql::milliToDecimal(adjM);
        rep.items.push_back(std::move(row));
    }

    return rep;
}

}  // namespace restaurant::repositories
