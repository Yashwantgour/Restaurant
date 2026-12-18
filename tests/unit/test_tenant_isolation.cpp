#include "controllers/RestaurantController.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/RestaurantRepository.h"
#include "repositories/TenantRepository.h"
#include "services/RestaurantService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

class FakeTenantRepository final : public restaurant::repositories::ITenantRepository {
public:
    struct MembershipRecord {
        std::uint64_t memberId{0};
        std::uint64_t restaurantId{0};
        std::uint64_t userId{0};
        std::string role;
        std::string membershipStatus{"ACTIVE"};
    };

    void addUser(std::uint64_t userId, std::string email, std::string status = "ACTIVE") {
        userEmails_[userId] = std::move(email);
        userStatuses_[userId] = std::move(status);
    }

    void addRestaurant(std::uint64_t id, std::string name, std::string slug,
                       std::string status = "ACTIVE") {
        restaurant::models::RestaurantSummary r;
        r.restaurantId = id;
        r.restaurantName = std::move(name);
        r.slug = std::move(slug);
        r.status = std::move(status);
        restaurants_[id] = std::move(r);
    }

    void addMembership(std::uint64_t memberId, std::uint64_t restaurantId,
                       std::uint64_t userId, std::string role,
                       std::string status = "ACTIVE") {
        memberships_.push_back({memberId, restaurantId, userId, std::move(role), std::move(status)});
    }

    restaurant::repositories::TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> targetRestaurantId) override {
        using restaurant::repositories::TenantResolutionStatus;
        if (userStatuses_.count(userId) == 0 || userStatuses_.at(userId) != "ACTIVE") {
            return {TenantResolutionStatus::UserInactive, std::nullopt};
        }

        std::vector<MembershipRecord> matches;
        for (const auto& m : memberships_) {
            if (m.userId != userId || m.membershipStatus == "REMOVED") {
                continue;
            }
            if (targetRestaurantId.has_value()) {
                if (m.restaurantId == *targetRestaurantId) {
                    matches.push_back(m);
                    break;
                }
            } else {
                const auto rStatus = restaurants_.at(m.restaurantId).status;
                if (m.membershipStatus == "ACTIVE" && rStatus == "ACTIVE") {
                    matches.push_back(m);
                }
            }
        }

        if (matches.empty()) {
            if (targetRestaurantId.has_value()) {
                return {TenantResolutionStatus::AccessDenied, std::nullopt};
            }
            for (const auto& m : memberships_) {
                if (m.userId == userId && m.membershipStatus != "REMOVED") {
                    if (m.membershipStatus != "ACTIVE") {
                        return {TenantResolutionStatus::MembershipSuspended, std::nullopt};
                    }
                    if (restaurants_.at(m.restaurantId).status != "ACTIVE") {
                        return {TenantResolutionStatus::TenantSuspended, std::nullopt};
                    }
                }
            }
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }

        if (!targetRestaurantId.has_value() && matches.size() > 1) {
            return {TenantResolutionStatus::AmbiguousWorkspace, std::nullopt};
        }

        const auto& m = matches.front();
        const auto& r = restaurants_.at(m.restaurantId);
        if (m.membershipStatus != "ACTIVE") {
            return {TenantResolutionStatus::MembershipSuspended, std::nullopt};
        }
        if (r.status != "ACTIVE") {
            return {TenantResolutionStatus::TenantSuspended, std::nullopt};
        }

        restaurant::middleware::TenantContext ctx;
        ctx.userId = userId;
        ctx.email = userEmails_.at(userId);
        ctx.restaurantId = m.restaurantId;
        ctx.memberId = m.memberId;
        ctx.role = m.role;
        ctx.membershipStatus = m.membershipStatus;
        ctx.restaurantStatus = r.status;
        if (m.role == "OWNER") {
            ctx.permissions = {"restaurant.settings.manage", "orders.read"};
        } else if (m.role == "WAITER") {
            ctx.permissions = {"orders.read", "orders.create"};
        }
        return {TenantResolutionStatus::Resolved, std::move(ctx)};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const restaurant::middleware::TenantContext& ctx) override {
        const auto it = restaurants_.find(ctx.restaurantId);
        if (it == restaurants_.end()) {
            return std::nullopt;
        }
        auto out = it->second;
        out.role = ctx.role;
        out.membershipStatus = ctx.membershipStatus;
        return out;
    }

private:
    std::unordered_map<std::uint64_t, std::string> userEmails_;
    std::unordered_map<std::uint64_t, std::string> userStatuses_;
    std::unordered_map<std::uint64_t, restaurant::models::RestaurantSummary> restaurants_;
    std::vector<MembershipRecord> memberships_;
};

class TenantTestRestaurantRepo final : public restaurant::repositories::IRestaurantRepository {
public:
    explicit TenantTestRestaurantRepo(std::shared_ptr<FakeTenantRepository> tenantRepo)
        : tenantRepo_(std::move(tenantRepo)) {}

    std::optional<restaurant::models::RestaurantSummary> getProfile(
        const restaurant::middleware::TenantContext& ctx) override {
        return tenantRepo_->findRestaurantByContext(ctx);
    }

    restaurant::repositories::UpdateProfileResult updateProfile(
        const restaurant::middleware::TenantContext& /*ctx*/,
        const restaurant::models::RestaurantProfilePatch& /*patch*/) override {
        return {restaurant::repositories::UpdateProfileStatus::NotFound, std::nullopt};
    }

    std::vector<restaurant::models::RestaurantSettingItem> getSettings(
        const restaurant::middleware::TenantContext& /*ctx*/) override {
        return {};
    }

    std::vector<restaurant::models::RestaurantSettingItem> upsertSettings(
        const restaurant::middleware::TenantContext& /*ctx*/,
        const std::vector<std::pair<std::string, std::string>>& /*items*/,
        bool /*replaceAll*/) override {
        return {};
    }

private:
    std::shared_ptr<FakeTenantRepository> tenantRepo_;
};

drogon::HttpRequestPtr makeRequest(const std::string& token,
                                  const std::string& headerRestId = "",
                                  const std::string& jsonBody = "") {
    auto req = drogon::HttpRequest::newHttpRequest();
    if (!token.empty()) {
        req->addHeader("Authorization", "Bearer " + token);
    }
    if (!headerRestId.empty()) {
        req->addHeader("X-Restaurant-Id", headerRestId);
    }
    if (!jsonBody.empty()) {
        req->setMethod(drogon::Post);
        req->setContentTypeCode(drogon::CT_APPLICATION_JSON);
        req->setBody(jsonBody);
    }
    return req;
}

TEST(TenantIsolationTest, AllowsTenantAButBlocksCrossTenantAndTampering) {
    auto repo = std::make_shared<FakeTenantRepository>();
    repo->addUser(10, "ownera@test.com");
    repo->addUser(11, "waitera@test.com");
    repo->addUser(20, "ownerb@test.com");
    repo->addRestaurant(1, "Restaurant A", "rest-a", "ACTIVE");
    repo->addRestaurant(2, "Restaurant B", "rest-b", "ACTIVE");
    repo->addMembership(100, 1, 10, "OWNER", "ACTIVE");
    repo->addMembership(101, 1, 11, "WAITER", "ACTIVE");
    repo->addMembership(200, 2, 20, "OWNER", "ACTIVE");

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto mw = std::make_shared<restaurant::middleware::TenantMiddleware>(jwt, repo);
    auto restService = std::make_shared<restaurant::services::RestaurantService>(
        std::make_shared<TenantTestRestaurantRepo>(repo));
    restaurant::controllers::RestaurantController::setDependencies(mw, restService);

    const std::string tokenA = jwt->generateAccessToken(10, "ownera@test.com");
    const std::string waiterTokenA = jwt->generateAccessToken(11, "waitera@test.com");

    // 1. A can access A (current & explicit URL ID 1)
    const auto okCurrent = mw->resolve(makeRequest(tokenA));
    ASSERT_TRUE(okCurrent.ok);
    EXPECT_EQ(okCurrent.context->restaurantId, 1U);
    EXPECT_EQ(okCurrent.context->role, "OWNER");

    const auto okById = mw->resolve(makeRequest(tokenA), "1");
    ASSERT_TRUE(okById.ok);
    EXPECT_EQ(okById.context->restaurantId, 1U);

    // 2. A cannot access B via URL /restaurants/2
    const auto crossUrl = mw->resolve(makeRequest(tokenA), "2");
    EXPECT_FALSE(crossUrl.ok);
    EXPECT_EQ(crossUrl.errorResponse->statusCode(), drogon::k403Forbidden);

    // 3. A cannot access B via X-Restaurant-Id: 2
    const auto crossHeader = mw->resolve(makeRequest(tokenA, "2"));
    EXPECT_FALSE(crossHeader.ok);
    EXPECT_EQ(crossHeader.errorResponse->statusCode(), drogon::k403Forbidden);

    // 4. Mismatched URL (1) vs X-Restaurant-Id (2) rejected
    const auto mismatchHeader = mw->resolve(makeRequest(tokenA, "2"), "1");
    EXPECT_FALSE(mismatchHeader.ok);
    EXPECT_EQ(mismatchHeader.errorResponse->statusCode(), drogon::k403Forbidden);

    // 5. Body restaurantId / restaurant_id tampering blocked
    const auto bodyTamper1 = mw->resolve(
        makeRequest(tokenA, "", R"({"restaurantId":2})"));
    EXPECT_FALSE(bodyTamper1.ok);
    EXPECT_EQ(bodyTamper1.errorResponse->statusCode(), drogon::k403Forbidden);

    const auto bodyTamper2 = mw->resolve(
        makeRequest(tokenA, "", R"({"restaurant_id":2})"), "1");
    EXPECT_FALSE(bodyTamper2.ok);
    EXPECT_EQ(bodyTamper2.errorResponse->statusCode(), drogon::k403Forbidden);

    // 6. Employee from A cannot access B
    const auto empCross = mw->resolve(makeRequest(waiterTokenA), "2");
    EXPECT_FALSE(empCross.ok);
    EXPECT_EQ(empCross.errorResponse->statusCode(), drogon::k403Forbidden);

    // 7. Controller GET /restaurants/1 succeeds for A, GET /restaurants/2 fails 403
    restaurant::controllers::RestaurantController controller;
    drogon::HttpResponsePtr respA;
    controller.getById(makeRequest(tokenA),
                       [&respA](const drogon::HttpResponsePtr& r) { respA = r; }, "1");
    ASSERT_NE(respA, nullptr);
    EXPECT_EQ(respA->statusCode(), drogon::k200OK);
    EXPECT_EQ((*respA->jsonObject())["restaurant"]["slug"].asString(), "rest-a");

    drogon::HttpResponsePtr respB;
    controller.getById(makeRequest(tokenA),
                       [&respB](const drogon::HttpResponsePtr& r) { respB = r; }, "2");
    ASSERT_NE(respB, nullptr);
    EXPECT_EQ(respB->statusCode(), drogon::k403Forbidden);
}

TEST(TenantIsolationTest, BlocksSuspendedMembershipAndSuspendedRestaurant) {
    auto repo = std::make_shared<FakeTenantRepository>();
    repo->addUser(1, "suspended-member@test.com");
    repo->addUser(2, "suspended-rest-owner@test.com");
    repo->addRestaurant(1, "Active Rest", "active-rest", "ACTIVE");
    repo->addRestaurant(2, "Suspended Rest", "suspended-rest", "SUSPENDED");
    repo->addMembership(1, 1, 1, "WAITER", "SUSPENDED");
    repo->addMembership(2, 2, 2, "OWNER", "ACTIVE");

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    restaurant::middleware::TenantMiddleware mw(jwt, repo);

    const auto resMember = mw.resolve(
        makeRequest(jwt->generateAccessToken(1, "suspended-member@test.com")));
    EXPECT_FALSE(resMember.ok);
    EXPECT_EQ(resMember.errorResponse->statusCode(), drogon::k403Forbidden);
    EXPECT_EQ((*resMember.errorResponse->jsonObject())["error"]["code"].asString(),
              "MEMBERSHIP_SUSPENDED");

    const auto resTenant = mw.resolve(
        makeRequest(jwt->generateAccessToken(2, "suspended-rest-owner@test.com")));
    EXPECT_FALSE(resTenant.ok);
    EXPECT_EQ(resTenant.errorResponse->statusCode(), drogon::k403Forbidden);
    EXPECT_EQ((*resTenant.errorResponse->jsonObject())["error"]["code"].asString(),
              "RESTAURANT_SUSPENDED");
}

TEST(TenantIsolationTest, RequiresExplicitSelectionWhenUserHasMultipleRestaurants) {
    auto repo = std::make_shared<FakeTenantRepository>();
    repo->addUser(1, "multi@test.com");
    repo->addRestaurant(1, "Rest One", "rest-one", "ACTIVE");
    repo->addRestaurant(2, "Rest Two", "rest-two", "ACTIVE");
    repo->addMembership(1, 1, 1, "OWNER", "ACTIVE");
    repo->addMembership(2, 2, 1, "MANAGER", "ACTIVE");

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    restaurant::middleware::TenantMiddleware mw(jwt, repo);
    const std::string tok = jwt->generateAccessToken(1, "multi@test.com");

    const auto ambiguous = mw.resolve(makeRequest(tok));
    EXPECT_FALSE(ambiguous.ok);
    EXPECT_EQ(ambiguous.errorResponse->statusCode(), drogon::k400BadRequest);
    EXPECT_EQ((*ambiguous.errorResponse->jsonObject())["error"]["code"].asString(),
              "RESTAURANT_SELECTION_REQUIRED");

    const auto selected = mw.resolve(makeRequest(tok, "2"));
    ASSERT_TRUE(selected.ok);
    EXPECT_EQ(selected.context->restaurantId, 2U);
    EXPECT_EQ(selected.context->role, "MANAGER");
}

}  // namespace
