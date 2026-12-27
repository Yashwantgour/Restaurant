#include "controllers/ReportsController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/ReportRepository.h"
#include "repositories/TenantRepository.h"
#include "services/ReportService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using restaurant::controllers::ReportsController;
using restaurant::middleware::TenantContext;
using restaurant::middleware::TenantMiddleware;
using restaurant::models::CategorySalesRow;
using restaurant::models::InventoryReport;
using restaurant::models::InventoryUsageRow;
using restaurant::models::OrdersReport;
using restaurant::models::PaymentMethodSummaryRow;
using restaurant::models::PaymentReport;
using restaurant::models::ReportDateRange;
using restaurant::models::SalesPeriodBucket;
using restaurant::models::SalesReport;
using restaurant::models::TopSellingItemRow;
using restaurant::repositories::IReportRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::TenantResolutionResult;
using restaurant::repositories::TenantResolutionStatus;
using restaurant::services::ReportErrorCode;
using restaurant::services::ReportService;

namespace perms = restaurant::rbac::Permissions;

TenantContext makeActor(std::uint64_t restaurantId,
                        std::uint64_t userId,
                        std::string role,
                        std::unordered_set<std::string> permissions) {
    TenantContext ctx;
    ctx.userId = userId;
    ctx.restaurantId = restaurantId;
    ctx.memberId = userId * 10;
    ctx.role = std::move(role);
    ctx.restaurantStatus = "ACTIVE";
    ctx.membershipStatus = "ACTIVE";
    ctx.permissions = std::move(permissions);
    return ctx;
}

class InMemoryReportRepo final : public IReportRepository {
public:
    std::unordered_map<std::uint64_t, SalesReport> salesByTenant;
    std::unordered_map<std::uint64_t, PaymentReport> paymentsByTenant;
    std::unordered_map<std::uint64_t, OrdersReport> ordersByTenant;
    std::unordered_map<std::uint64_t, InventoryReport> invByTenant;
    std::unordered_map<std::uint64_t, std::vector<TopSellingItemRow>> topItemsByTenant;
    std::unordered_map<std::uint64_t, std::vector<CategorySalesRow>> catsByTenant;

    SalesReport getSalesReport(std::uint64_t restaurantId,
                               const std::string& granularity,
                               const ReportDateRange& range) override {
        auto rep = salesByTenant[restaurantId];
        rep.granularity = granularity;
        rep.range = range;
        return rep;
    }

    std::vector<TopSellingItemRow> getTopSellingItems(std::uint64_t restaurantId,
                                                      const ReportDateRange&,
                                                      std::uint32_t limit,
                                                      std::string& currencyOut) override {
        currencyOut = "INR";
        auto items = topItemsByTenant[restaurantId];
        if (items.size() > limit) {
            items.resize(limit);
        }
        return items;
    }

    std::vector<CategorySalesRow> getCategorySales(std::uint64_t restaurantId,
                                                   const ReportDateRange&,
                                                   std::string& currencyOut) override {
        currencyOut = "INR";
        return catsByTenant[restaurantId];
    }

    PaymentReport getPaymentReport(std::uint64_t restaurantId,
                                   const ReportDateRange& range) override {
        auto rep = paymentsByTenant[restaurantId];
        rep.range = range;
        return rep;
    }

    OrdersReport getOrdersReport(std::uint64_t restaurantId,
                                 const ReportDateRange& range) override {
        auto rep = ordersByTenant[restaurantId];
        rep.range = range;
        return rep;
    }

    InventoryReport getInventoryReport(std::uint64_t restaurantId,
                                       const ReportDateRange& range) override {
        auto rep = invByTenant[restaurantId];
        rep.range = range;
        return rep;
    }
};

class StaticReportTenantRepo final : public ITenantRepository {
public:
    bool premiumEnabled{true};
    bool planFeatureEnabled(std::uint64_t restaurantId, const std::string&) override {
        return premiumEnabled && restaurantId == 1;
    }

    std::unordered_map<std::uint64_t, TenantContext> users;

    TenantResolutionResult resolveMembership(
        std::uint64_t userId, std::optional<std::uint64_t>) override {
        auto it = users.find(userId);
        if (it == users.end()) {
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        return {TenantResolutionStatus::Resolved, it->second};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const TenantContext&) override {
        return std::nullopt;
    }
};

TEST(ReportsAnalyticsTest, EnforcesDateValidationRbacTenantIsolationAndOverviewEndpoints) {
    auto repo = std::make_shared<InMemoryReportRepo>();
    SalesReport s1;
    s1.currency = "INR";
    s1.totalOrders = 3;
    s1.totalRevenue = "1800.00";
    s1.averageOrderValue = "600.00";
    s1.buckets.push_back({"2026-12-18", 3, 2, "1714.29", "85.71", "0.00", "1800.00", "1200.00", "600.00"});
    repo->salesByTenant[1] = s1;

    OrdersReport o1;
    o1.currency = "INR";
    o1.totalOrders = 4;
    o1.completedOrders = 2;
    o1.cancelledOrders = 1;
    o1.nonCancelledRevenue = "1800.00";
    o1.averageOrderValue = "600.00";
    o1.cancelledAmount = "350.00";
    repo->ordersByTenant[1] = o1;

    PaymentReport p1;
    p1.currency = "INR";
    p1.succeededCount = 2;
    p1.succeededAmount = "1200.00";
    p1.netCollectedAmount = "1200.00";
    p1.breakdown.push_back({"CASH", "SUCCEEDED", 2, "1200.00"});
    repo->paymentsByTenant[1] = p1;

    repo->topItemsByTenant[1] = {
        {101, "Paneer Pizza", "Pizza", 5, 3, "1500.00"},
        {102, "Cold Coffee", "Beverages", 2, 2, "300.00"},
    };
    repo->catsByTenant[1] = {{10, "Pizza", 1, 5, "1500.00"}};

    InventoryReport ir1;
    ir1.activeIngredients = 2;
    ir1.lowStockCount = 1;
    ir1.items.push_back({1, "Mozzarella", "kg", "0.800", "1.000", true, "5.000", "2.000", "0.500", "1.500", "0.200", "0.000"});
    repo->invByTenant[1] = ir1;

    auto svc = std::make_shared<ReportService>(repo);

    auto owner1 = makeActor(1, 10, "OWNER", {std::string(perms::kReportsRead)});
    auto mgr1 = makeActor(1, 11, "MANAGER", {std::string(perms::kReportsRead)});
    auto cashier1 = makeActor(1, 12, "CASHIER", {std::string(perms::kBillingRead)});
    auto owner2 = makeActor(2, 20, "OWNER", {std::string(perms::kReportsRead)});

    // Invalid calendar date (Feb 30), inverted range, >366d span, invalid limit, invalid granularity
    auto badCal = svc->getSalesReport(owner1, "daily", std::string("2026-02-30"), std::string("2026-03-01"));
    EXPECT_FALSE(badCal.ok);
    EXPECT_EQ(badCal.errorCode, ReportErrorCode::ValidationError);

    auto leapOk = svc->getSalesReport(owner1, "daily", std::string("2024-02-29"), std::string("2024-03-01"));
    EXPECT_TRUE(leapOk.ok);

    auto inverted = svc->getOrdersReport(mgr1, std::string("2026-12-18"), std::string("2026-12-01"));
    EXPECT_FALSE(inverted.ok);
    EXPECT_EQ(inverted.errorCode, ReportErrorCode::ValidationError);

    auto tooWide = svc->getPaymentReport(owner1, std::string("2025-01-01"), std::string("2026-12-18"));
    EXPECT_FALSE(tooWide.ok);
    EXPECT_EQ(tooWide.errorCode, ReportErrorCode::ValidationError);

    auto badLimit = svc->getTopItems(owner1, std::nullopt, std::nullopt, 51);
    EXPECT_FALSE(badLimit.ok);

    // RBAC check
    auto denied = svc->getOverview(cashier1, std::nullopt, std::nullopt, std::nullopt, std::nullopt);
    EXPECT_FALSE(denied.ok);
    EXPECT_EQ(denied.errorCode, ReportErrorCode::Forbidden);

    // Tenant 1 vs Tenant 2 isolation
    auto ok1 = svc->getOverview(owner1, std::string("2026-12-01"), std::string("2026-12-18"),
                                std::string("weekly"), 1);
    ASSERT_TRUE(ok1.ok);
    EXPECT_EQ(ok1.data->orders.totalOrders, 4U);
    EXPECT_EQ(ok1.data->topItems.size(), 1U);
    EXPECT_EQ(ok1.data->inventory.lowStockCount, 1U);

    auto ok2 = svc->getOverview(owner2, std::string("2026-12-01"), std::string("2026-12-18"),
                                std::string("daily"), 10);
    ASSERT_TRUE(ok2.ok);
    EXPECT_EQ(ok2.data->orders.totalOrders, 0U);
    EXPECT_TRUE(ok2.data->topItems.empty());

    // HTTP Controller smoke test
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "reports_unit_test_jwt_secret_minimum_32_chars", 15);
    auto tRepo = std::make_shared<StaticReportTenantRepo>();
    tRepo->users[10] = owner1;
    tRepo->users[12] = cashier1;
    auto tMw = std::make_shared<TenantMiddleware>(jwt, tRepo);
    ReportsController::setDependencies(tMw, svc, nullptr);
    ReportsController ctrl;

    const std::string ownerTok = jwt->generateAccessToken(10, "o1@r.test");
    const std::string cashierTok = jwt->generateAccessToken(12, "c1@r.test");

    auto reqOv = drogon::HttpRequest::newHttpRequest();
    reqOv->addHeader("Authorization", "Bearer " + ownerTok);
    reqOv->setParameter("from", "2026-12-01");
    reqOv->setParameter("to", "2026-12-18");
    reqOv->setParameter("granularity", "monthly");
    drogon::HttpResponsePtr respOv;
    ctrl.getOverview(reqOv, [&](const drogon::HttpResponsePtr& r) { respOv = r; });
    ASSERT_EQ(respOv->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*respOv->getJsonObject())["orders"]["nonCancelledRevenue"].asString(), "1800.00");

    tRepo->premiumEnabled = false;
    drogon::HttpResponsePtr locked;
    ctrl.getOverview(reqOv, [&](const drogon::HttpResponsePtr& r) { locked = r; });
    EXPECT_EQ(locked->getStatusCode(), drogon::k403Forbidden);
    EXPECT_EQ((*locked->getJsonObject())["error"]["code"].asString(), "PLAN_FEATURE_REQUIRED");
    tRepo->premiumEnabled = true;

    auto reqDen = drogon::HttpRequest::newHttpRequest();
    reqDen->addHeader("Authorization", "Bearer " + cashierTok);
    drogon::HttpResponsePtr respDen;
    ctrl.getDailySales(reqDen, [&](const drogon::HttpResponsePtr& r) { respDen = r; });
    EXPECT_EQ(respDen->getStatusCode(), drogon::k403Forbidden);
}

}  // namespace
