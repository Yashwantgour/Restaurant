#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct ReportDateRange {
    std::string fromDate;
    std::string toDate;
};

struct SalesPeriodBucket {
    std::string periodKey;
    std::uint64_t orderCount{0};
    std::uint64_t paidOrderCount{0};
    std::string subtotal{"0.00"};
    std::string taxAmount{"0.00"};
    std::string discountAmount{"0.00"};
    std::string grossRevenue{"0.00"};
    std::string paidRevenue{"0.00"};
    std::string averageOrderValue{"0.00"};
};

struct SalesReport {
    std::string granularity{"daily"};
    ReportDateRange range;
    std::string currency{"INR"};
    std::uint64_t totalOrders{0};
    std::uint64_t paidOrders{0};
    std::string totalSubtotal{"0.00"};
    std::string totalTax{"0.00"};
    std::string totalDiscount{"0.00"};
    std::string totalRevenue{"0.00"};
    std::string totalPaidRevenue{"0.00"};
    std::string averageOrderValue{"0.00"};
    std::vector<SalesPeriodBucket> buckets;
};

struct TopSellingItemRow {
    std::uint64_t itemId{0};
    std::string itemName;
    std::string categoryName;
    std::uint64_t unitsSold{0};
    std::uint64_t orderCount{0};
    std::string revenue{"0.00"};
};

struct CategorySalesRow {
    std::uint64_t categoryId{0};
    std::string categoryName;
    std::uint64_t itemCount{0};
    std::uint64_t unitsSold{0};
    std::string revenue{"0.00"};
};

struct PaymentMethodSummaryRow {
    std::string method;
    std::string status;
    std::uint64_t transactionCount{0};
    std::string totalAmount{"0.00"};
};

struct PaymentReport {
    ReportDateRange range;
    std::string currency{"INR"};
    std::uint64_t succeededCount{0};
    std::uint64_t pendingCount{0};
    std::uint64_t failedCount{0};
    std::uint64_t refundedCount{0};
    std::string succeededAmount{"0.00"};
    std::string refundedAmount{"0.00"};
    std::string netCollectedAmount{"0.00"};
    std::vector<PaymentMethodSummaryRow> breakdown;
};

struct CancelledOrderSummaryRow {
    std::uint64_t orderId{0};
    std::string orderNumber;
    std::string orderSource;
    std::string totalAmount{"0.00"};
    std::optional<std::string> reason;
    std::string createdAt;
};

struct OrdersReport {
    ReportDateRange range;
    std::string currency{"INR"};
    std::uint64_t totalOrders{0};
    std::uint64_t activeOrders{0};
    std::uint64_t completedOrders{0};
    std::uint64_t cancelledOrders{0};
    std::string nonCancelledRevenue{"0.00"};
    std::string averageOrderValue{"0.00"};
    std::string cancelledAmount{"0.00"};
    std::vector<CancelledOrderSummaryRow> recentCancelled;
};

struct InventoryUsageRow {
    std::uint64_t ingredientId{0};
    std::string ingredientName;
    std::string unit;
    std::string currentQuantity{"0.000"};
    std::string lowStockThreshold{"0.000"};
    bool isLowStock{false};
    std::string purchasedQuantity{"0.000"};
    std::string orderDeductedQuantity{"0.000"};
    std::string cancelRestoredQuantity{"0.000"};
    std::string netConsumedQuantity{"0.000"};
    std::string wastageQuantity{"0.000"};
    std::string manualAdjustmentQuantity{"0.000"};
};

struct InventoryReport {
    ReportDateRange range;
    std::uint64_t activeIngredients{0};
    std::uint64_t lowStockCount{0};
    std::vector<InventoryUsageRow> items;
};

struct ReportsOverview {
    ReportDateRange range;
    std::string currency{"INR"};
    OrdersReport orders;
    PaymentReport payments;
    std::vector<SalesPeriodBucket> dailySales;
    std::vector<TopSellingItemRow> topItems;
    std::vector<CategorySalesRow> categories;
    InventoryReport inventory;
};

}  // namespace restaurant::models
