#include "models/PlanFeatures.h"
#include "controllers/RbacController.h"
#include "middleware/PlatformAuthMiddleware.h"
#include "middleware/Rbac.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/PlatformRoleRepository.h"
#include "repositories/TenantRepository.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using restaurant::rbac::Permissions::kBillingManage;
using restaurant::rbac::Permissions::kEmployeesManage;
using restaurant::rbac::Permissions::kInventoryManage;
using restaurant::rbac::Permissions::kKitchenUpdate;
using restaurant::rbac::Permissions::kMenuManage;
using restaurant::rbac::Permissions::kOrdersCreate;
using restaurant::rbac::Permissions::kOrdersServe;
using restaurant::rbac::Permissions::kPlatformMetricsRead;
using restaurant::rbac::Permissions::kReportsRead;
using restaurant::rbac::Permissions::kRestaurantSettingsManage;

std::unordered_set<std::string> permissionsForRole(const std::string& role) {
    if (role == "OWNER") {
        return {std::string(kRestaurantSettingsManage), std::string(kEmployeesManage),
                std::string(kMenuManage), std::string(kOrdersCreate), std::string(kOrdersServe),
                std::string(kKitchenUpdate), std::string(kBillingManage),
                std::string(kInventoryManage), std::string(kReportsRead)};
    }
    if (role == "MANAGER") {
        return {std::string(kEmployeesManage), std::string(kMenuManage),
                std::string(kOrdersCreate), std::string(kOrdersServe),
                std::string(kReportsRead)};
    }
    if (role == "WAITER") {
        return {"menu.read", "tables.read", "tables.manage", "orders.read",
                std::string(kOrdersCreate), std::string(kOrdersServe)};
    }
    if (role == "CHEF") {
        return {"menu.read", "kitchen.read", std::string(kKitchenUpdate)};
    }
    if (role == "CASHIER") {
        return {"menu.read", "tables.read", "orders.read", std::string(kOrdersCreate),
                "billing.read", std::string(kBillingManage)};
    }
    if (role == "INVENTORY_MANAGER") {
        return {"menu.read", "inventory.read", std::string(kInventoryManage)};
    }
    return {};
}

class RbacFakeTenantRepo final : public restaurant::repositories::ITenantRepository {
public:
    bool premiumEnabled{true};
    bool planFeatureEnabled(std::uint64_t restaurantId, const std::string&) override {
        return premiumEnabled && restaurantId == 1;
    }

    void addMember(std::uint64_t userId, std::string role, std::string status = "ACTIVE") {
        roles_[userId] = std::move(role);
        statuses_[userId] = std::move(status);
    }

    restaurant::repositories::TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> /*targetRestaurantId*/) override {
        using restaurant::repositories::TenantResolutionStatus;
        if (roles_.count(userId) == 0) {
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        if (statuses_[userId] != "ACTIVE") {
            return {TenantResolutionStatus::MembershipSuspended, std::nullopt};
        }
        restaurant::middleware::TenantContext ctx;
        ctx.userId = userId;
        ctx.email = "user@test.com";
        ctx.restaurantId = 1;
        ctx.memberId = userId;
        ctx.role = roles_[userId];
        ctx.membershipStatus = "ACTIVE";
        ctx.restaurantStatus = "ACTIVE";
        ctx.permissions = permissionsForRole(ctx.role);
        return {TenantResolutionStatus::Resolved, std::move(ctx)};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const restaurant::middleware::TenantContext& /*ctx*/) override {
        return std::nullopt;
    }

private:
    std::unordered_map<std::uint64_t, std::string> roles_;
    std::unordered_map<std::uint64_t, std::string> statuses_;
};

class FakePlatformRoleRepo final : public restaurant::repositories::IPlatformRoleRepository {
public:
    void grantSuperAdmin(std::uint64_t userId, std::string email) {
        admins_[userId] = std::move(email);
    }

    std::optional<restaurant::repositories::PlatformAdminContext> findActivePlatformAdmin(
        std::uint64_t userId) override {
        const auto it = admins_.find(userId);
        if (it == admins_.end()) {
            return std::nullopt;
        }
        restaurant::repositories::PlatformAdminContext ctx;
        ctx.userId = userId;
        ctx.email = it->second;
        ctx.role = "SUPER_ADMIN";
        ctx.permissions = {"platform.restaurants.manage", "platform.plans.manage",
                           "platform.metrics.read"};
        return ctx;
    }

    std::vector<restaurant::repositories::RolePermissionSummary> listRoleCatalog() override {
        return {{"OWNER", "Owner", {"restaurant.settings.manage"}},
                {"SUPER_ADMIN", "Super Admin", {"platform.metrics.read"}}};
    }

    restaurant::repositories::PlatformMetricsSnapshot getPlatformMetrics() override {
        return {3, 2, 1, 10};
    }

private:
    std::unordered_map<std::uint64_t, std::string> admins_;
};

drogon::HttpRequestPtr authReq(const std::string& token) {
    auto req = drogon::HttpRequest::newHttpRequest();
    if (!token.empty()) {
        req->addHeader("Authorization", "Bearer " + token);
    }
    return req;
}

TEST(RbacTest, EnforcesRoleMatrixAcrossAllRestaurantRoles) {
    auto tenantRepo = std::make_shared<RbacFakeTenantRepo>();
    tenantRepo->addMember(1, "OWNER");
    tenantRepo->addMember(2, "MANAGER");
    tenantRepo->addMember(3, "WAITER");
    tenantRepo->addMember(4, "CHEF");
    tenantRepo->addMember(5, "CASHIER");
    tenantRepo->addMember(6, "INVENTORY_MANAGER");
    tenantRepo->addMember(7, "WAITER", "SUSPENDED");

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto tm = std::make_shared<restaurant::middleware::TenantMiddleware>(jwt, tenantRepo);

    const auto tok = [&](std::uint64_t id) {
        return authReq(jwt->generateAccessToken(id, "u@test.com"));
    };

    // Owner has full restaurant settings & billing access
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(
                    tm, tok(1), kRestaurantSettingsManage).ok);
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(
                    tm, tok(1), kBillingManage).ok);

    // Manager has employee/menu/reports but NOT restaurant settings or billing
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(2), kEmployeesManage).ok);
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(2), kReportsRead).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(
                     tm, tok(2), kRestaurantSettingsManage).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(2), kBillingManage).ok);

    // Waiter has orders.create / orders.serve, NOT kitchen.update or billing.manage
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(3), kOrdersCreate).ok);
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(3), kOrdersServe).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(3), kKitchenUpdate).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(3), kBillingManage).ok);

    // Chef has kitchen.update, NOT orders.create or billing.manage
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(4), kKitchenUpdate).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(4), kOrdersCreate).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(4), kBillingManage).ok);

    // Cashier has billing.manage, NOT kitchen.update or employees.manage
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(5), kBillingManage).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(5), kKitchenUpdate).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(5), kEmployeesManage).ok);

    // Inventory Manager has inventory.manage, NOT orders.create or billing.manage
    EXPECT_TRUE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(6), kInventoryManage).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(6), kOrdersCreate).ok);
    EXPECT_FALSE(restaurant::rbac::RbacGuard::requirePermission(tm, tok(6), kBillingManage).ok);

    // Suspended Waiter blocked
    const auto susp = restaurant::rbac::RbacGuard::requirePermission(tm, tok(7), kOrdersCreate);
    EXPECT_FALSE(susp.ok);
    EXPECT_EQ(susp.errorResponse->statusCode(), drogon::k403Forbidden);

    // Non-member / external customer blocked from restaurant staff permissions
    const auto nonMember = restaurant::rbac::RbacGuard::requirePermission(
        tm, tok(999), kOrdersCreate);
    EXPECT_FALSE(nonMember.ok);
    EXPECT_EQ(nonMember.errorResponse->statusCode(), drogon::k403Forbidden);
}

TEST(RbacTest, SeparatesPlatformSuperAdminFromRestaurantOwner) {
    auto tenantRepo = std::make_shared<RbacFakeTenantRepo>();
    tenantRepo->addMember(1, "OWNER");
    auto platformRepo = std::make_shared<FakePlatformRoleRepo>();
    platformRepo->grantSuperAdmin(99, "superadmin@platform.io");

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto tm = std::make_shared<restaurant::middleware::TenantMiddleware>(jwt, tenantRepo);
    auto pm = std::make_shared<restaurant::middleware::PlatformAuthMiddleware>(jwt, platformRepo);

    restaurant::controllers::RbacController::setDependencies(jwt, tm, pm, platformRepo);
    restaurant::controllers::RbacController controller;

    // Normal Restaurant Owner cannot access /api/v1/platform/metrics
    const std::string ownerTok = jwt->generateAccessToken(1, "owner@rest.com");
    drogon::HttpResponsePtr ownerMetricsResp;
    controller.platformMetrics(
        authReq(ownerTok),
        [&ownerMetricsResp](const drogon::HttpResponsePtr& r) { ownerMetricsResp = r; });
    ASSERT_NE(ownerMetricsResp, nullptr);
    EXPECT_EQ(ownerMetricsResp->statusCode(), drogon::k403Forbidden);
    EXPECT_EQ((*ownerMetricsResp->jsonObject())["error"]["code"].asString(),
              "PLATFORM_ACCESS_DENIED");

    // Super Admin can access /api/v1/platform/metrics
    const std::string adminTok = jwt->generateAccessToken(99, "superadmin@platform.io");
    drogon::HttpResponsePtr adminMetricsResp;
    controller.platformMetrics(
        authReq(adminTok),
        [&adminMetricsResp](const drogon::HttpResponsePtr& r) { adminMetricsResp = r; });
    ASSERT_NE(adminMetricsResp, nullptr);
    EXPECT_EQ(adminMetricsResp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*adminMetricsResp->jsonObject())["totalRestaurants"].asUInt64(), 3U);

    // Super Admin without restaurant membership cannot spoof tenant context
    const auto adminAsTenant = tm->resolve(authReq(adminTok));
    EXPECT_FALSE(adminAsTenant.ok);
}

}  // namespace


TEST(PlanEntitlementPolicyTest, CoreIsIncludedAndReportsDependOnInventory) {
    auto freeFlags = restaurant::models::normalizePlanFeatures({});
    EXPECT_TRUE(freeFlags.at("qr_ordering"));
    EXPECT_TRUE(freeFlags.at("kds"));
    EXPECT_TRUE(freeFlags.at("waiter"));
    EXPECT_TRUE(freeFlags.at("pos_cash"));
    EXPECT_FALSE(freeFlags.at("inventory"));
    EXPECT_FALSE(freeFlags.at("reports"));

    auto starter = restaurant::models::normalizePlanFeatures({{"inventory", true}});
    EXPECT_TRUE(starter.at("inventory"));
    EXPECT_FALSE(starter.at("reports"));

    auto pro = restaurant::models::normalizePlanFeatures({{"inventory", true}, {"reports", true}});
    EXPECT_TRUE(pro.at("reports"));
    auto invalid = restaurant::models::normalizePlanFeatures({{"inventory", false}, {"reports", true}});
    EXPECT_FALSE(invalid.at("reports"));
}
