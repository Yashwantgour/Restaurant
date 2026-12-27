#include "controllers/SubscriptionController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/SubscriptionRepository.h"
#include "repositories/TenantRepository.h"
#include "services/SubscriptionService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using restaurant::controllers::SubscriptionController;
using restaurant::middleware::TenantContext;
using restaurant::middleware::TenantMiddleware;
using restaurant::models::SubscriptionHistoryItem;
using restaurant::models::SubscriptionPlanRecord;
using restaurant::models::SubscriptionRecord;
using restaurant::models::SubscriptionUsageRecord;
using restaurant::repositories::ISubscriptionRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::SubscriptionMutationRepoResult;
using restaurant::repositories::SubscriptionRepoStatus;
using restaurant::repositories::TenantResolutionResult;
using restaurant::repositories::TenantResolutionStatus;
using restaurant::services::SubscriptionErrorCode;
using restaurant::services::SubscriptionService;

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

class InMemorySubscriptionRepo final : public ISubscriptionRepository {
public:
    std::vector<SubscriptionPlanRecord> plans;
    std::unordered_map<std::uint64_t, SubscriptionRecord> currentByTenant;
    std::unordered_map<std::uint64_t, SubscriptionUsageRecord> usageByTenant;
    std::unordered_map<std::uint64_t, std::vector<SubscriptionHistoryItem>> historyByTenant;
    std::uint64_t nextSubId{100};

    std::vector<SubscriptionPlanRecord> listActivePlans() override {
        std::vector<SubscriptionPlanRecord> out;
        for (const auto& p : plans) {
            if (p.isActive) {
                out.push_back(p);
            }
        }
        return out;
    }

    std::optional<SubscriptionPlanRecord> findPlanByCode(const std::string& planCode) override {
        for (const auto& p : plans) {
            if (p.planCode == planCode) {
                return p;
            }
        }
        return std::nullopt;
    }

    SubscriptionRecord getCurrentSubscription(std::uint64_t restaurantId) override {
        auto rec = currentByTenant[restaurantId];
        const auto& u = usageByTenant[restaurantId];
        rec.usage.employeesUsed = u.employeesUsed;
        rec.usage.tablesUsed = u.tablesUsed;
        rec.usage.menuItemsUsed = u.menuItemsUsed;
        rec.usage.employeesAtLimit = (rec.usage.employeesUsed >= rec.usage.maxEmployees);
        rec.usage.tablesAtLimit = (rec.usage.tablesUsed >= rec.usage.maxTables);
        rec.usage.menuItemsAtLimit = (rec.usage.menuItemsUsed >= rec.usage.maxMenuItems);
        return rec;
    }

    SubscriptionUsageRecord getUsage(std::uint64_t restaurantId) override {
        return getCurrentSubscription(restaurantId).usage;
    }

    std::vector<SubscriptionHistoryItem> listHistory(std::uint64_t restaurantId) override {
        return historyByTenant[restaurantId];
    }

    SubscriptionMutationRepoResult changePlan(std::uint64_t restaurantId,
                                              std::uint64_t,
                                              const std::string& targetPlanCode) override {
        const auto planOpt = findPlanByCode(targetPlanCode);
        if (!planOpt.has_value()) {
            return {SubscriptionRepoStatus::PlanNotFound, std::nullopt, "Plan not found"};
        }
        if (!planOpt->isActive) {
            return {SubscriptionRepoStatus::PlanInactive, std::nullopt, "Plan is inactive"};
        }
        const auto& u = usageByTenant[restaurantId];
        if (u.employeesUsed > planOpt->maxEmployees || u.tablesUsed > planOpt->maxTables ||
            u.menuItemsUsed > planOpt->maxMenuItems) {
            return {SubscriptionRepoStatus::DowngradeUsageExceeded, std::nullopt,
                    "Current usage exceeds target plan limits"};
        }

        SubscriptionRecord next;
        next.subscriptionId = nextSubId++;
        next.restaurantId = restaurantId;
        next.planId = planOpt->planId;
        next.planCode = planOpt->planCode;
        next.planName = planOpt->planName;
        next.price = planOpt->price;
        next.billingCycle = planOpt->billingCycle;
        next.status = "ACTIVE";
        next.isExpired = false;
        next.effectivePlanCode = planOpt->planCode;
        next.features = planOpt->features;
        next.startDate = "2026-12-18T20:00:00Z";
        if (planOpt->billingCycle != "FREE") {
            next.endDate = "2027-01-17T20:00:00Z";
            next.daysRemaining = 30;
        }
        next.usage.maxEmployees = planOpt->maxEmployees;
        next.usage.maxTables = planOpt->maxTables;
        next.usage.maxMenuItems = planOpt->maxMenuItems;
        currentByTenant[restaurantId] = next;
        historyByTenant[restaurantId].push_back(
            {next.subscriptionId, next.planCode, next.planName, next.price, next.billingCycle,
             next.status, next.startDate, next.endDate, next.startDate});
        return {SubscriptionRepoStatus::Ok, getCurrentSubscription(restaurantId), ""};
    }

    SubscriptionMutationRepoResult renewSubscription(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const std::optional<std::string>& optionalPlanCode) override {
        const auto& cur = currentByTenant[restaurantId];
        const std::string target = optionalPlanCode.value_or(cur.planCode);
        const auto planOpt = findPlanByCode(target);
        if (!planOpt.has_value()) {
            return {SubscriptionRepoStatus::PlanNotFound, std::nullopt, "Plan not found"};
        }
        if (planOpt->billingCycle == "FREE") {
            return {SubscriptionRepoStatus::FreePlanNoRenewal, std::nullopt,
                    "Free plan cannot be renewed"};
        }
        return changePlan(restaurantId, actorUserId, target);
    }

    SubscriptionMutationRepoResult cancelPaidSubscription(std::uint64_t restaurantId,
                                                          std::uint64_t actorUserId) override {
        const auto& cur = currentByTenant[restaurantId];
        if (cur.billingCycle == "FREE" || cur.status == "CANCELLED") {
            return {SubscriptionRepoStatus::AlreadyCancelledOrInactive, std::nullopt,
                    "No active paid subscription to cancel"};
        }
        return changePlan(restaurantId, actorUserId, "FREE");
    }
};

class StaticSubTenantRepo final : public ITenantRepository {
public:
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

TEST(SubscriptionManagementTest, EnforcesUsageLimitsUpgradesDowngradesRenewalsExpiryAndRbac) {
    auto repo = std::make_shared<InMemorySubscriptionRepo>();
    repo->plans = {
        {1, "FREE", "Free", "0.00", "FREE", 5, 10, 50,
         {{"qr_ordering", true}, {"kds", true}, {"priority_support", false}}, true},
        {2, "PRO", "Pro", "29.00", "MONTHLY", 50, 100, 1000,
         {{"qr_ordering", true}, {"kds", true}, {"priority_support", true}}, true},
    };

    SubscriptionRecord freeInitial;
    freeInitial.subscriptionId = 1;
    freeInitial.restaurantId = 1;
    freeInitial.planId = 1;
    freeInitial.planCode = "FREE";
    freeInitial.planName = "Free";
    freeInitial.billingCycle = "FREE";
    freeInitial.effectivePlanCode = "FREE";
    freeInitial.features = repo->plans[0].features;
    freeInitial.usage = {5, 5, 2, 10, 12, 50, true, false, false};
    repo->currentByTenant[1] = freeInitial;
    repo->usageByTenant[1] = {5, 5, 2, 10, 12, 50, true, false, false};

    auto svc = std::make_shared<SubscriptionService>(repo);

    auto owner1 = makeActor(1, 10, "OWNER", {std::string(perms::kRestaurantSettingsManage)});
    auto mgr1 = makeActor(1, 11, "MANAGER", {std::string(perms::kEmployeesRead)});

    // Free plan limits & feature restriction check
    auto curFree = svc->getCurrentOverview(owner1);
    ASSERT_TRUE(curFree.ok);
    EXPECT_TRUE(curFree.data->current.usage.employeesAtLimit);
    auto featFree = svc->checkFeatureEnabled(owner1, "priority_support");
    ASSERT_TRUE(featFree.ok);
    EXPECT_FALSE(*featFree.data);

    // Manager denied 403 on subscription overview & upgrade
    auto mgrDen = svc->getCurrentOverview(mgr1);
    EXPECT_FALSE(mgrDen.ok);
    EXPECT_EQ(mgrDen.errorCode, SubscriptionErrorCode::Forbidden);

    // Renewing FREE plan rejected
    auto renewFree = svc->renewSubscription(owner1, std::nullopt);
    EXPECT_FALSE(renewFree.ok);
    EXPECT_EQ(renewFree.errorCode, SubscriptionErrorCode::Conflict);

    // Upgrade to PRO expands limits & enables priority_support
    auto upPro = svc->changePlan(owner1, "pro");
    ASSERT_TRUE(upPro.ok);
    EXPECT_EQ(upPro.data->planCode, "PRO");
    EXPECT_EQ(upPro.data->usage.maxEmployees, 50U);
    EXPECT_FALSE(upPro.data->usage.employeesAtLimit);
    EXPECT_TRUE(upPro.data->features.at("priority_support"));

    // Grow usage above FREE plan (8 employees) -> downgrade blocked with 409 Conflict
    repo->usageByTenant[1].employeesUsed = 8;
    auto downFail = svc->changePlan(owner1, "FREE");
    EXPECT_FALSE(downFail.ok);
    EXPECT_EQ(downFail.errorCode, SubscriptionErrorCode::Conflict);

    // Cancel-to-Free must not bypass the downgrade usage check.
    const auto historyBeforeCancel = repo->historyByTenant[1].size();
    auto cancelOverQuota = svc->cancelPaidSubscription(owner1);
    EXPECT_FALSE(cancelOverQuota.ok);
    EXPECT_EQ(cancelOverQuota.errorCode, SubscriptionErrorCode::Conflict);
    EXPECT_EQ(repo->getCurrentSubscription(1).planCode, "PRO");
    EXPECT_EQ(repo->historyByTenant[1].size(), historyBeforeCancel);

    // Reduce usage back under FREE limit -> cancel succeeds and reverts to FREE
    repo->usageByTenant[1].employeesUsed = 4;
    auto cancRes = svc->cancelPaidSubscription(owner1);
    ASSERT_TRUE(cancRes.ok);
    EXPECT_EQ(cancRes.data->effectivePlanCode, "FREE");

    // Controller smoke test
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "subscriptions_unit_test_secret_min_32_chars", 15);
    auto tRepo = std::make_shared<StaticSubTenantRepo>();
    tRepo->users[10] = owner1;
    tRepo->users[11] = mgr1;
    auto tMw = std::make_shared<TenantMiddleware>(jwt, tRepo);
    SubscriptionController::setDependencies(tMw, svc, nullptr);
    SubscriptionController ctrl;

    auto reqPlans = drogon::HttpRequest::newHttpRequest();
    drogon::HttpResponsePtr respPlans;
    ctrl.listPlans(reqPlans, [&](const drogon::HttpResponsePtr& r) { respPlans = r; });
    ASSERT_EQ(respPlans->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*respPlans->getJsonObject())["plans"].size(), 2U);

    const std::string ownerTok = jwt->generateAccessToken(10, "o1@r.test");
    Json::Value upBody;
    upBody["planCode"] = "PRO";
    auto reqUp = drogon::HttpRequest::newHttpJsonRequest(upBody);
    reqUp->addHeader("Authorization", "Bearer " + ownerTok);
    drogon::HttpResponsePtr respUp;
    ctrl.upgradePlan(reqUp, [&](const drogon::HttpResponsePtr& r) { respUp = r; });
    ASSERT_EQ(respUp->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*respUp->getJsonObject())["subscription"]["planCode"].asString(), "PRO");

    // Malformed non-object body rejected on /renew (400)
    auto reqBadRenew = drogon::HttpRequest::newHttpRequest();
    reqBadRenew->addHeader("Authorization", "Bearer " + ownerTok);
    reqBadRenew->setBody("[]");
    reqBadRenew->setContentTypeCode(drogon::CT_APPLICATION_JSON);
    drogon::HttpResponsePtr respBadRenew;
    ctrl.renewPlan(reqBadRenew, [&](const drogon::HttpResponsePtr& r) { respBadRenew = r; });
    EXPECT_EQ(respBadRenew->getStatusCode(), drogon::k400BadRequest);
}

}  // namespace
