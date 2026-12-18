#include "controllers/RestaurantController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/RestaurantRepository.h"
#include "repositories/TenantRepository.h"
#include "services/RestaurantService.h"
#include "utils/JwtService.h"
#include "validators/RestaurantValidator.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

class InMemoryRestaurantRepo final : public restaurant::repositories::IRestaurantRepository,
                                     public restaurant::repositories::ITenantRepository {
public:
    void seedRestaurant(std::uint64_t id, std::string name, std::string slug) {
        restaurant::models::RestaurantSummary r;
        r.restaurantId = id;
        r.restaurantName = std::move(name);
        r.slug = std::move(slug);
        r.status = "ACTIVE";
        restaurants_[id] = std::move(r);
    }

    void seedMember(std::uint64_t userId, std::uint64_t restId, std::string role) {
        members_[userId] = {restId, std::move(role)};
    }

    restaurant::repositories::TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> targetRestaurantId) override {
        using restaurant::repositories::TenantResolutionStatus;
        if (members_.count(userId) == 0) {
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        const auto& [restId, role] = members_.at(userId);
        if (targetRestaurantId.has_value() && *targetRestaurantId != restId) {
            return {TenantResolutionStatus::AccessDenied, std::nullopt};
        }
        restaurant::middleware::TenantContext ctx;
        ctx.userId = userId;
        ctx.email = "user@test.com";
        ctx.restaurantId = restId;
        ctx.memberId = userId;
        ctx.role = role;
        ctx.membershipStatus = "ACTIVE";
        ctx.restaurantStatus = "ACTIVE";
        if (role == "OWNER") {
            ctx.permissions = {std::string(restaurant::rbac::Permissions::kRestaurantSettingsManage)};
        } else if (role == "MANAGER") {
            ctx.permissions = {std::string(restaurant::rbac::Permissions::kEmployeesManage),
                               std::string(restaurant::rbac::Permissions::kMenuManage)};
        }
        return {TenantResolutionStatus::Resolved, std::move(ctx)};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const restaurant::middleware::TenantContext& ctx) override {
        return getProfile(ctx);
    }

    std::optional<restaurant::models::RestaurantSummary> getProfile(
        const restaurant::middleware::TenantContext& ctx) override {
        const auto it = restaurants_.find(ctx.restaurantId);
        if (it == restaurants_.end()) {
            return std::nullopt;
        }
        auto copy = it->second;
        copy.role = ctx.role;
        return copy;
    }

    restaurant::repositories::UpdateProfileResult updateProfile(
        const restaurant::middleware::TenantContext& ctx,
        const restaurant::models::RestaurantProfilePatch& patch) override {
        const auto it = restaurants_.find(ctx.restaurantId);
        if (it == restaurants_.end()) {
            return {restaurant::repositories::UpdateProfileStatus::NotFound, std::nullopt};
        }
        if (patch.slug.has_value()) {
            for (const auto& [otherId, otherRest] : restaurants_) {
                if (otherId != ctx.restaurantId && otherRest.slug == *patch.slug) {
                    return {restaurant::repositories::UpdateProfileStatus::DuplicateSlug,
                            std::nullopt};
                }
            }
            it->second.slug = *patch.slug;
        }
        if (patch.restaurantName.has_value()) {
            it->second.restaurantName = *patch.restaurantName;
        }
        if (patch.restaurantType.has_value()) {
            it->second.restaurantType = *patch.restaurantType;
        }
        if (patch.address.has_value()) {
            it->second.address = *patch.address;
        }
        if (patch.phone.has_value()) {
            it->second.phone = *patch.phone;
        }
        if (patch.email.has_value()) {
            it->second.email = *patch.email;
        }
        if (patch.logoUrl.has_value()) {
            it->second.logoUrl = *patch.logoUrl;
        }
        if (patch.timezone.has_value()) {
            it->second.timezone = *patch.timezone;
        }
        if (patch.currency.has_value()) {
            it->second.currency = *patch.currency;
        }
        if (patch.taxRatePercent.has_value()) {
            it->second.taxRatePercent = *patch.taxRatePercent;
        }
        if (patch.businessHoursJson.has_value()) {
            it->second.businessHoursJson = *patch.businessHoursJson;
        }
        return {restaurant::repositories::UpdateProfileStatus::Updated, it->second};
    }

    std::vector<restaurant::models::RestaurantSettingItem> getSettings(
        const restaurant::middleware::TenantContext& ctx) override {
        std::vector<restaurant::models::RestaurantSettingItem> out;
        for (const auto& [k, v] : settings_[ctx.restaurantId]) {
            out.push_back({k, v, "2026-12-18T14:00:00Z"});
        }
        return out;
    }

    std::vector<restaurant::models::RestaurantSettingItem> upsertSettings(
        const restaurant::middleware::TenantContext& ctx,
        const std::vector<std::pair<std::string, std::string>>& items,
        bool replaceAll) override {
        if (replaceAll) {
            settings_[ctx.restaurantId].clear();
        }
        for (const auto& [k, v] : items) {
            settings_[ctx.restaurantId][k] = v;
        }
        return getSettings(ctx);
    }

private:
    std::unordered_map<std::uint64_t, restaurant::models::RestaurantSummary> restaurants_;
    std::unordered_map<std::uint64_t, std::pair<std::uint64_t, std::string>> members_;
    std::unordered_map<std::uint64_t, std::map<std::string, std::string>> settings_;
};

drogon::HttpRequestPtr makeJsonReq(drogon::HttpMethod method,
                                   const std::string& token,
                                   const std::string& body = "") {
    auto req = drogon::HttpRequest::newHttpRequest();
    req->setMethod(method);
    req->addHeader("Authorization", "Bearer " + token);
    if (!body.empty()) {
        req->setContentTypeCode(drogon::CT_APPLICATION_JSON);
        req->setBody(body);
    }
    return req;
}

TEST(RestaurantValidatorTest, ValidatesTaxRatesLogoUrlsAndSettingKeys) {
    std::string norm;
    std::string err;
    EXPECT_TRUE(restaurant::validators::RestaurantValidator::normalizeAndValidateTaxRate(
        "5", norm, err));
    EXPECT_EQ(norm, "5.00");
    EXPECT_TRUE(restaurant::validators::RestaurantValidator::normalizeAndValidateTaxRate(
        "18.5", norm, err));
    EXPECT_EQ(norm, "18.50");
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::normalizeAndValidateTaxRate(
        "-1", norm, err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::normalizeAndValidateTaxRate(
        "100.01", norm, err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::normalizeAndValidateTaxRate(
        "12.345", norm, err));

    EXPECT_TRUE(restaurant::validators::RestaurantValidator::isValidLogoUrl(
        "https://cdn.example.com/logo.png", err));
    EXPECT_TRUE(restaurant::validators::RestaurantValidator::isValidLogoUrl(
        "/assets/logo.png", err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::isValidLogoUrl(
        "//evil.example.com/logo.png", err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::isValidLogoUrl(
        "/assets\\logo.png", err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::isValidLogoUrl(
        "javascript:alert(1)", err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::isValidRestaurantType(
        "Fine\nDining", err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::isValidSettingValue(
        std::string("bad\0val", 7), err));

    EXPECT_TRUE(restaurant::validators::RestaurantValidator::isValidSettingKey(
        "pos.auto_print_receipt", err));
    EXPECT_FALSE(restaurant::validators::RestaurantValidator::isValidSettingKey(
        "bad key with spaces", err));
}

TEST(RestaurantControllerTest, OwnerUpdatesProfileAndSettingsWhileNonOwnerAndCrossTenantBlocked) {
    auto repo = std::make_shared<InMemoryRestaurantRepo>();
    repo->seedRestaurant(1, "Sharma Restaurant", "sharma-restaurant");
    repo->seedRestaurant(2, "Royal Kitchen", "royal-kitchen");
    repo->seedMember(10, 1, "OWNER");
    repo->seedMember(11, 1, "MANAGER");

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto tm = std::make_shared<restaurant::middleware::TenantMiddleware>(jwt, repo);
    auto svc = std::make_shared<restaurant::services::RestaurantService>(repo);
    restaurant::controllers::RestaurantController::setDependencies(tm, svc);
    restaurant::controllers::RestaurantController ctrl;

    const std::string ownerTok = jwt->generateAccessToken(10, "owner@sharma.in");
    const std::string managerTok = jwt->generateAccessToken(11, "mgr@sharma.in");

    // 1. Owner updates profile via PATCH /restaurants/current
    drogon::HttpResponsePtr updResp;
    ctrl.updateCurrent(
        makeJsonReq(drogon::Patch, ownerTok,
                    R"({"restaurantName":"Sharma Fine Dine","currency":"USD","taxRatePercent":"12.5","address":"MG Road","logoUrl":"https://cdn.example.com/s.png","businessHours":{"mon":{"open":"09:00","close":"22:00"}}})"),
        [&updResp](const drogon::HttpResponsePtr& r) { updResp = r; });
    ASSERT_NE(updResp, nullptr);
    EXPECT_EQ(updResp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*updResp->jsonObject())["restaurant"]["restaurantName"].asString(),
              "Sharma Fine Dine");
    EXPECT_EQ((*updResp->jsonObject())["restaurant"]["taxRatePercent"].asString(), "12.50");
    EXPECT_EQ((*updResp->jsonObject())["restaurant"]["currency"].asString(), "USD");

    // 2. Duplicate slug rejected with 409 Conflict
    drogon::HttpResponsePtr slugResp;
    ctrl.updateCurrent(
        makeJsonReq(drogon::Patch, ownerTok, R"({"slug":"royal-kitchen"})"),
        [&slugResp](const drogon::HttpResponsePtr& r) { slugResp = r; });
    ASSERT_NE(slugResp, nullptr);
    EXPECT_EQ(slugResp->statusCode(), drogon::k409Conflict);

    // 3. Manager blocked from settings management (403 PERMISSION_DENIED)
    drogon::HttpResponsePtr mgrResp;
    ctrl.updateCurrent(
        makeJsonReq(drogon::Patch, managerTok, R"({"currency":"EUR"})"),
        [&mgrResp](const drogon::HttpResponsePtr& r) { mgrResp = r; });
    ASSERT_NE(mgrResp, nullptr);
    EXPECT_EQ(mgrResp->statusCode(), drogon::k403Forbidden);

    // 4. Owner A blocked from updating Restaurant 2 (403 TENANT_ACCESS_DENIED)
    drogon::HttpResponsePtr crossResp;
    ctrl.updateById(
        makeJsonReq(drogon::Patch, ownerTok, R"({"currency":"EUR"})"),
        [&crossResp](const drogon::HttpResponsePtr& r) { crossResp = r; }, "2");
    ASSERT_NE(crossResp, nullptr);
    EXPECT_EQ(crossResp->statusCode(), drogon::k403Forbidden);

    // 5. Settings PATCH (merge) vs PUT (replaceAll)
    drogon::HttpResponsePtr patchSet;
    ctrl.patchCurrentSettings(
        makeJsonReq(drogon::Patch, ownerTok,
                    R"({"settings":{"receipt.footer":"Thank you!","kds.auto_accept":false}})"),
        [&patchSet](const drogon::HttpResponsePtr& r) { patchSet = r; });
    ASSERT_NE(patchSet, nullptr);
    EXPECT_EQ(patchSet->statusCode(), drogon::k200OK);
    EXPECT_EQ((*patchSet->jsonObject())["settings"]["receipt.footer"].asString(), "Thank you!");
    EXPECT_EQ((*patchSet->jsonObject())["settings"]["kds.auto_accept"].asString(), "false");

    drogon::HttpResponsePtr putSet;
    ctrl.putCurrentSettings(
        makeJsonReq(drogon::Put, ownerTok, R"({"settings":{"service_charge":"5.00"}})"),
        [&putSet](const drogon::HttpResponsePtr& r) { putSet = r; });
    ASSERT_NE(putSet, nullptr);
    EXPECT_EQ(putSet->statusCode(), drogon::k200OK);
    EXPECT_FALSE((*putSet->jsonObject())["settings"].isMember("receipt.footer"));
    EXPECT_EQ((*putSet->jsonObject())["settings"]["service_charge"].asString(), "5.00");
}

}  // namespace
