#include "controllers/PlatformAdminController.h"
#include "middleware/PlatformAuthMiddleware.h"
#include "middleware/Rbac.h"
#include "repositories/PlatformAdminRepository.h"
#include "repositories/PlatformRoleRepository.h"
#include "services/PlatformAdminService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using restaurant::controllers::PlatformAdminController;
using restaurant::middleware::PlatformAuthMiddleware;
using restaurant::models::AdminAuditLogRow;
using restaurant::models::AdminRestaurantDetail;
using restaurant::models::AdminRestaurantSummary;
using restaurant::models::PlatformOverviewRecord;
using restaurant::models::SubscriptionPlanRecord;
using restaurant::repositories::AdminPlanInput;
using restaurant::repositories::AdminPlanPatchInput;
using restaurant::repositories::AdminPlanRepoResult;
using restaurant::repositories::AdminRestaurantStatusRepoResult;
using restaurant::repositories::IPlatformAdminRepository;
using restaurant::repositories::IPlatformRoleRepository;
using restaurant::repositories::PlatformAdminContext;
using restaurant::repositories::PlatformAdminRepoStatus;
using restaurant::repositories::PlatformMetricsSnapshot;
using restaurant::repositories::RolePermissionSummary;
using restaurant::services::PlatformAdminErrorCode;
using restaurant::services::PlatformAdminService;

namespace perms = restaurant::rbac::Permissions;

class InMemoryPlatformRoleRepo final : public IPlatformRoleRepository {
public:
    std::unordered_map<std::uint64_t, PlatformAdminContext> admins;

    std::optional<PlatformAdminContext> findActivePlatformAdmin(std::uint64_t userId) override {
        auto it = admins.find(userId);
        if (it == admins.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::vector<RolePermissionSummary> listRoleCatalog() override { return {}; }
    PlatformMetricsSnapshot getPlatformMetrics() override { return {}; }
};

class InMemoryPlatformAdminRepo final : public IPlatformAdminRepository {
public:
    std::unordered_map<std::uint64_t, AdminRestaurantSummary> restaurants;
    std::unordered_map<std::uint64_t, SubscriptionPlanRecord> plans;
    std::vector<AdminAuditLogRow> auditLogs;
    std::uint64_t nextPlanId{3};
    std::uint64_t nextAuditId{1};

    PlatformOverviewRecord getOverview() override {
        PlatformOverviewRecord ov;
        for (const auto& [_, r] : restaurants) {
            ++ov.totalRestaurants;
            if (r.status == "ACTIVE") ++ov.activeRestaurants;
            if (r.status == "SUSPENDED") ++ov.suspendedRestaurants;
            ov.totalOrders += r.orderCount;
        }
        ov.totalUsers = 12;
        ov.activeUsers = 11;
        ov.nonCancelledOrderRevenue = "4500.00";
        ov.succeededPaymentsAmount = "3900.00";
        return ov;
    }

    std::vector<AdminRestaurantSummary> listRestaurants(
        const std::optional<std::string>& statusFilter,
        const std::optional<std::string>& search) override {
        std::vector<AdminRestaurantSummary> out;
        for (const auto& [_, r] : restaurants) {
            if (statusFilter.has_value() && r.status != *statusFilter) {
                continue;
            }
            if (search.has_value() &&
                r.restaurantName.find(*search) == std::string::npos &&
                r.slug.find(*search) == std::string::npos) {
                continue;
            }
            out.push_back(r);
        }
        return out;
    }

    std::optional<AdminRestaurantDetail> getRestaurantDetail(std::uint64_t restaurantId) override {
        auto it = restaurants.find(restaurantId);
        if (it == restaurants.end()) {
            return std::nullopt;
        }
        AdminRestaurantDetail detail;
        detail.summary = it->second;
        detail.grossRevenue = "2500.00";
        detail.collectedPayments = "2500.00";
        return detail;
    }

    AdminRestaurantStatusRepoResult updateRestaurantStatus(
        std::uint64_t actorUserId,
        std::uint64_t restaurantId,
        const std::string& targetStatus,
        const std::optional<std::string>&) override {
        auto it = restaurants.find(restaurantId);
        if (it == restaurants.end()) {
            return {PlatformAdminRepoStatus::NotFound, std::nullopt};
        }
        it->second.status = targetStatus;
        auditLogs.push_back({nextAuditId++, restaurantId, it->second.restaurantName, actorUserId,
                             "sa@platform.test", "PLATFORM_RESTAURANT_UPDATED", "restaurants",
                             std::to_string(restaurantId), std::nullopt, "2026-12-18T20:30:00Z"});
        return {PlatformAdminRepoStatus::Ok, it->second};
    }

    std::vector<SubscriptionPlanRecord> listAllPlans() override {
        std::vector<SubscriptionPlanRecord> out;
        for (const auto& [_, p] : plans) {
            out.push_back(p);
        }
        return out;
    }

    AdminPlanRepoResult createPlan(std::uint64_t, const AdminPlanInput& input) override {
        for (const auto& [_, p] : plans) {
            if (p.planCode == input.planCode || p.planName == input.planName) {
                return {PlatformAdminRepoStatus::DuplicatePlanCodeOrName, std::nullopt,
                        "Duplicate plan code or name"};
            }
        }
        SubscriptionPlanRecord p;
        p.planId = nextPlanId++;
        p.planCode = input.planCode;
        p.planName = input.planName;
        p.price = input.priceDecimal;
        p.billingCycle = input.billingCycle;
        p.maxEmployees = input.maxEmployees;
        p.maxTables = input.maxTables;
        p.maxMenuItems = input.maxMenuItems;
        p.features = input.features;
        p.isActive = input.isActive;
        plans[p.planId] = p;
        return {PlatformAdminRepoStatus::Ok, p, ""};
    }

    AdminPlanRepoResult updatePlan(std::uint64_t,
                                   std::uint64_t planId,
                                   const AdminPlanPatchInput& input) override {
        auto it = plans.find(planId);
        if (it == plans.end()) {
            return {PlatformAdminRepoStatus::NotFound, std::nullopt, "Plan not found"};
        }
        if (input.planName.has_value()) it->second.planName = *input.planName;
        if (input.priceDecimal.has_value()) it->second.price = *input.priceDecimal;
        if (input.billingCycle.has_value()) it->second.billingCycle = *input.billingCycle;
        if (input.maxEmployees.has_value()) it->second.maxEmployees = *input.maxEmployees;
        if (input.maxTables.has_value()) it->second.maxTables = *input.maxTables;
        if (input.maxMenuItems.has_value()) it->second.maxMenuItems = *input.maxMenuItems;
        if (input.isActive.has_value()) it->second.isActive = *input.isActive;
        return {PlatformAdminRepoStatus::Ok, it->second, ""};
    }

    std::vector<AdminAuditLogRow> listAuditLogs(
        std::optional<std::uint64_t> restaurantIdFilter,
        const std::optional<std::string>& actionFilter,
        std::uint32_t limit) override {
        std::vector<AdminAuditLogRow> out;
        for (const auto& al : auditLogs) {
            if (restaurantIdFilter.has_value() && al.restaurantId != *restaurantIdFilter) {
                continue;
            }
            if (actionFilter.has_value() && al.action != *actionFilter) {
                continue;
            }
            out.push_back(al);
            if (out.size() >= limit) {
                break;
            }
        }
        return out;
    }
};

TEST(SuperAdminDashboardTest, EnforcesPlatformAuthorizationSeparationTenantSuspensionAndPlanManagement) {
    auto roleRepo = std::make_shared<InMemoryPlatformRoleRepo>();
    PlatformAdminContext sa;
    sa.userId = 1;
    sa.email = "sa@platform.test";
    sa.role = "SUPER_ADMIN";
    sa.permissions = {std::string(perms::kPlatformMetricsRead),
                      std::string(perms::kPlatformRestaurantsManage),
                      std::string(perms::kPlatformPlansManage)};
    roleRepo->admins[1] = sa;

    auto adminRepo = std::make_shared<InMemoryPlatformAdminRepo>();
    adminRepo->restaurants[10] = {10, "Sharma Kitchen", "sharma-kitchen", "DINE_IN", "ACTIVE", "INR",
                                  "Owner A", "oa@r.test", "FREE", "Free", "ACTIVE", 3, 4, 8, 12,
                                  "2026-12-18T10:00:00Z"};
    adminRepo->restaurants[11] = {11, "Royal Dining", "royal-dining", "DINE_IN", "SUSPENDED", "INR",
                                  "Owner B", "ob@r.test", "PRO", "Pro", "ACTIVE", 10, 20, 40, 30,
                                  "2026-12-18T11:00:00Z"};

    auto svc = std::make_shared<PlatformAdminService>(adminRepo);

    // Unauthorized context without platform permissions rejected
    PlatformAdminContext noPerms;
    noPerms.userId = 99;
    auto denied = svc->getOverview(noPerms);
    EXPECT_FALSE(denied.ok);
    EXPECT_EQ(denied.errorCode, PlatformAdminErrorCode::Forbidden);

    // Overview metrics & restaurant listing
    auto ov = svc->getOverview(sa);
    ASSERT_TRUE(ov.ok);
    EXPECT_EQ(ov.data->totalRestaurants, 2U);
    EXPECT_EQ(ov.data->activeRestaurants, 1U);
    EXPECT_EQ(ov.data->suspendedRestaurants, 1U);

    auto susp = svc->updateRestaurantStatus(sa, 10, "SUSPENDED", "Policy violation");
    ASSERT_TRUE(susp.ok);
    EXPECT_EQ(susp.data->status, "SUSPENDED");

    // Plan creation & duplicate rejection
    auto planOk = svc->createPlan(sa, {"ENTERPRISE", "Enterprise", "199.00", "YEARLY",
                                       200, 300, 5000, {{"priority_support", true}}, true});
    ASSERT_TRUE(planOk.ok);
    EXPECT_EQ(planOk.data->planCode, "ENTERPRISE");

    auto dupPlan = svc->createPlan(sa, {"ENTERPRISE", "Other Name", "99.00", "MONTHLY",
                                        10, 20, 100, {}, true});
    EXPECT_FALSE(dupPlan.ok);
    EXPECT_EQ(dupPlan.errorCode, PlatformAdminErrorCode::Conflict);

    // HTTP controller + PlatformAuthMiddleware separation check (regular restaurant Owner UID 2 denied 403!)
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "platform_admin_unit_test_secret_min_32_ch", 15);
    auto platformAuth = std::make_shared<PlatformAuthMiddleware>(jwt, roleRepo);
    PlatformAdminController::setDependencies(platformAuth, svc, nullptr);
    PlatformAdminController ctrl;

    const std::string saTok = jwt->generateAccessToken(1, "sa@platform.test");
    const std::string ownerTok = jwt->generateAccessToken(2, "owner@restaurant.test");

    auto reqOwner = drogon::HttpRequest::newHttpRequest();
    reqOwner->addHeader("Authorization", "Bearer " + ownerTok);
    drogon::HttpResponsePtr respOwner;
    ctrl.getOverview(reqOwner, [&](const drogon::HttpResponsePtr& r) { respOwner = r; });
    EXPECT_EQ(respOwner->getStatusCode(), drogon::k403Forbidden);

    auto reqSa = drogon::HttpRequest::newHttpRequest();
    reqSa->addHeader("Authorization", "Bearer " + saTok);
    drogon::HttpResponsePtr respSa;
    ctrl.getOverview(reqSa, [&](const drogon::HttpResponsePtr& r) { respSa = r; });
    ASSERT_EQ(respSa->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*respSa->getJsonObject())["suspendedRestaurants"].asUInt64(), 2U);
}

}  // namespace
