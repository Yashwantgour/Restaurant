#include "controllers/MenuController.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/MenuRepository.h"
#include "repositories/TenantRepository.h"
#include "services/MenuService.h"
#include "utils/JwtService.h"
#include "validators/MenuValidator.h"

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

using restaurant::models::AddOnRecord;
using restaurant::models::CreateAddOnInput;
using restaurant::models::CreateCategoryInput;
using restaurant::models::CreateMenuItemInput;
using restaurant::models::CreateVariantInput;
using restaurant::models::ItemVariantRecord;
using restaurant::models::MenuCategoryRecord;
using restaurant::models::MenuItemRecord;
using restaurant::models::UpdateAddOnInput;
using restaurant::models::UpdateCategoryInput;
using restaurant::models::UpdateMenuItemInput;
using restaurant::models::UpdateVariantInput;
using restaurant::repositories::IMenuRepository;
using restaurant::repositories::MenuRepoResult;
using restaurant::repositories::MenuRepoStatus;
using restaurant::repositories::MenuStatusResult;

class FakeMenuTenantRepo final : public restaurant::repositories::ITenantRepository {
public:
    void seedMember(std::uint64_t userId, std::uint64_t restaurantId, std::string role) {
        restaurant::middleware::TenantContext ctx;
        ctx.userId = userId;
        ctx.email = "user@test.com";
        ctx.restaurantId = restaurantId;
        ctx.memberId = userId * 10;
        ctx.role = std::move(role);
        ctx.membershipStatus = "ACTIVE";
        ctx.restaurantStatus = "ACTIVE";
        if (ctx.role == "OWNER") {
            ctx.permissions.insert("menu.read");
            ctx.permissions.insert("menu.manage");
        } else if (ctx.role == "WAITER") {
            ctx.permissions.insert("menu.read");
        }
        members_[userId].push_back(ctx);
    }

    restaurant::repositories::TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> requestedRestaurantId) override {
        restaurant::repositories::TenantResolutionResult res;
        const auto it = members_.find(userId);
        if (it == members_.end() || it->second.empty()) {
            res.status = restaurant::repositories::TenantResolutionStatus::AccessDenied;
            return res;
        }
        for (const auto& c : it->second) {
            if (!requestedRestaurantId.has_value() || c.restaurantId == *requestedRestaurantId) {
                res.status = restaurant::repositories::TenantResolutionStatus::Resolved;
                res.context = c;
                return res;
            }
        }
        res.status = restaurant::repositories::TenantResolutionStatus::AccessDenied;
        return res;
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const restaurant::middleware::TenantContext& /*ctx*/) override {
        return std::nullopt;
    }

private:
    std::unordered_map<std::uint64_t, std::vector<restaurant::middleware::TenantContext>> members_;
};

class InMemoryMenuRepository final : public IMenuRepository {
public:
    std::uint32_t maxItemsPerTenant{50};

    std::vector<MenuCategoryRecord> listCategories(std::uint64_t restaurantId) override {
        std::vector<MenuCategoryRecord> out;
        for (const auto& [id, c] : categories_) {
            (void)id;
            if (c.restaurantId == restaurantId) {
                out.push_back(c);
            }
        }
        return out;
    }

    MenuRepoResult<MenuCategoryRecord> createCategory(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        const CreateCategoryInput& input) override {
        for (const auto& [id, c] : categories_) {
            (void)id;
            if (c.restaurantId == restaurantId && c.name == input.name) {
                return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
            }
        }
        MenuCategoryRecord rec;
        rec.categoryId = ++nextCatId_;
        rec.restaurantId = restaurantId;
        rec.name = input.name;
        rec.displayOrder = input.displayOrder;
        rec.isActive = input.isActive;
        rec.createdAt = "2026-12-18T12:00:00Z";
        rec.updatedAt = "2026-12-18T12:00:00Z";
        categories_[rec.categoryId] = rec;
        return {MenuRepoStatus::Ok, rec, 0};
    }

    MenuRepoResult<MenuCategoryRecord> updateCategory(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t categoryId,
        const UpdateCategoryInput& patch) override {
        const auto it = categories_.find(categoryId);
        if (it == categories_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        if (patch.name.has_value()) {
            for (const auto& [id, c] : categories_) {
                if (id != categoryId && c.restaurantId == restaurantId && c.name == *patch.name) {
                    return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
                }
            }
            it->second.name = *patch.name;
        }
        if (patch.displayOrder.has_value()) {
            it->second.displayOrder = *patch.displayOrder;
        }
        if (patch.isActive.has_value()) {
            it->second.isActive = *patch.isActive;
        }
        return {MenuRepoStatus::Ok, it->second, 0};
    }

    MenuStatusResult deleteCategory(std::uint64_t restaurantId,
                                    std::uint64_t /*actorUserId*/,
                                    std::uint64_t categoryId) override {
        const auto it = categories_.find(categoryId);
        if (it == categories_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound};
        }
        for (const auto& [itemId, item] : items_) {
            (void)itemId;
            if (item.restaurantId == restaurantId && item.categoryId == categoryId) {
                return {MenuRepoStatus::Conflict};
            }
        }
        categories_.erase(it);
        return {MenuRepoStatus::Ok};
    }

    std::vector<MenuItemRecord> listItems(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> categoryId,
        const std::optional<std::string>& availabilityStatus,
        const std::optional<std::string>& dietaryLabel) override {
        std::vector<MenuItemRecord> out;
        for (const auto& [id, item] : items_) {
            (void)id;
            if (item.restaurantId != restaurantId) {
                continue;
            }
            if (categoryId.has_value() && item.categoryId != *categoryId) {
                continue;
            }
            if (availabilityStatus.has_value() &&
                item.availabilityStatus != *availabilityStatus) {
                continue;
            }
            if (dietaryLabel.has_value() && item.dietaryLabel != *dietaryLabel) {
                continue;
            }
            out.push_back(hydrateItem(item));
        }
        return out;
    }

    std::optional<MenuItemRecord> findItemById(std::uint64_t restaurantId,
                                               std::uint64_t itemId) override {
        const auto it = items_.find(itemId);
        if (it == items_.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return hydrateItem(it->second);
    }

    MenuRepoResult<MenuItemRecord> createItem(std::uint64_t restaurantId,
                                              std::uint64_t /*actorUserId*/,
                                              const CreateMenuItemInput& input) override {
        std::uint32_t cnt = 0;
        for (const auto& [id, it] : items_) {
            (void)id;
            if (it.restaurantId == restaurantId) {
                ++cnt;
            }
        }
        if (cnt >= maxItemsPerTenant) {
            return {MenuRepoStatus::PlanLimitReached, std::nullopt, maxItemsPerTenant};
        }
        const auto catIt = categories_.find(input.categoryId);
        if (catIt == categories_.end() || catIt->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::CategoryNotFound, std::nullopt, 0};
        }
        MenuItemRecord rec;
        rec.itemId = ++nextItemId_;
        rec.restaurantId = restaurantId;
        rec.categoryId = input.categoryId;
        rec.categoryName = catIt->second.name;
        rec.name = input.name;
        rec.description = input.description;
        rec.price = input.price;
        rec.imageUrl = input.imageUrl;
        rec.availabilityStatus = input.availabilityStatus;
        rec.dietaryLabel = input.dietaryLabel;
        rec.createdAt = "2026-12-18T12:00:00Z";
        rec.updatedAt = "2026-12-18T12:00:00Z";
        items_[rec.itemId] = rec;
        return {MenuRepoStatus::Ok, rec, 0};
    }

    MenuRepoResult<MenuItemRecord> updateItem(std::uint64_t restaurantId,
                                              std::uint64_t /*actorUserId*/,
                                              std::uint64_t itemId,
                                              const UpdateMenuItemInput& patch) override {
        const auto it = items_.find(itemId);
        if (it == items_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        if (patch.categoryId.has_value()) {
            const auto catIt = categories_.find(*patch.categoryId);
            if (catIt == categories_.end() || catIt->second.restaurantId != restaurantId) {
                return {MenuRepoStatus::CategoryNotFound, std::nullopt, 0};
            }
            it->second.categoryId = *patch.categoryId;
            it->second.categoryName = catIt->second.name;
        }
        if (patch.name.has_value()) {
            it->second.name = *patch.name;
        }
        if (patch.description.has_value()) {
            if (patch.description->empty()) {
                it->second.description.reset();
            } else {
                it->second.description = *patch.description;
            }
        }
        if (patch.price.has_value()) {
            it->second.price = *patch.price;
        }
        if (patch.imageUrl.has_value()) {
            if (patch.imageUrl->empty()) {
                it->second.imageUrl.reset();
            } else {
                it->second.imageUrl = *patch.imageUrl;
            }
        }
        if (patch.availabilityStatus.has_value()) {
            it->second.availabilityStatus = *patch.availabilityStatus;
        }
        if (patch.dietaryLabel.has_value()) {
            it->second.dietaryLabel = *patch.dietaryLabel;
        }
        return {MenuRepoStatus::Ok, hydrateItem(it->second), 0};
    }

    MenuRepoResult<MenuItemRecord> updateItemAvailability(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t itemId,
        const std::string& availabilityStatus) override {
        const auto it = items_.find(itemId);
        if (it == items_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        it->second.availabilityStatus = availabilityStatus;
        return {MenuRepoStatus::Ok, hydrateItem(it->second), 0};
    }

    MenuStatusResult deleteItem(std::uint64_t restaurantId,
                                std::uint64_t /*actorUserId*/,
                                std::uint64_t itemId) override {
        const auto it = items_.find(itemId);
        if (it == items_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound};
        }
        items_.erase(it);
        return {MenuRepoStatus::Ok};
    }

    MenuRepoResult<ItemVariantRecord> createVariant(std::uint64_t restaurantId,
                                                    std::uint64_t /*actorUserId*/,
                                                    std::uint64_t itemId,
                                                    const CreateVariantInput& input) override {
        const auto it = items_.find(itemId);
        if (it == items_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        for (const auto& [vid, v] : variants_) {
            (void)vid;
            if (v.restaurantId == restaurantId && v.itemId == itemId && v.name == input.name) {
                return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
            }
        }
        ItemVariantRecord var;
        var.variantId = ++nextVarId_;
        var.restaurantId = restaurantId;
        var.itemId = itemId;
        var.name = input.name;
        var.priceDelta = input.priceDelta;
        var.isActive = input.isActive;
        variants_[var.variantId] = var;
        return {MenuRepoStatus::Ok, var, 0};
    }

    MenuRepoResult<ItemVariantRecord> updateVariant(std::uint64_t restaurantId,
                                                    std::uint64_t /*actorUserId*/,
                                                    std::uint64_t itemId,
                                                    std::uint64_t variantId,
                                                    const UpdateVariantInput& patch) override {
        const auto it = variants_.find(variantId);
        if (it == variants_.end() || it->second.restaurantId != restaurantId ||
            it->second.itemId != itemId) {
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        if (patch.name.has_value()) {
            it->second.name = *patch.name;
        }
        if (patch.priceDelta.has_value()) {
            it->second.priceDelta = *patch.priceDelta;
        }
        if (patch.isActive.has_value()) {
            it->second.isActive = *patch.isActive;
        }
        return {MenuRepoStatus::Ok, it->second, 0};
    }

    MenuStatusResult deleteVariant(std::uint64_t restaurantId,
                                   std::uint64_t /*actorUserId*/,
                                   std::uint64_t itemId,
                                   std::uint64_t variantId) override {
        const auto it = variants_.find(variantId);
        if (it == variants_.end() || it->second.restaurantId != restaurantId ||
            it->second.itemId != itemId) {
            return {MenuRepoStatus::NotFound};
        }
        variants_.erase(it);
        return {MenuRepoStatus::Ok};
    }

    std::vector<AddOnRecord> listAddOns(std::uint64_t restaurantId) override {
        std::vector<AddOnRecord> out;
        for (const auto& [id, a] : addOns_) {
            (void)id;
            if (a.restaurantId == restaurantId) {
                out.push_back(a);
            }
        }
        return out;
    }

    MenuRepoResult<AddOnRecord> createAddOn(std::uint64_t restaurantId,
                                            std::uint64_t /*actorUserId*/,
                                            const CreateAddOnInput& input) override {
        for (const auto& [id, a] : addOns_) {
            (void)id;
            if (a.restaurantId == restaurantId && a.name == input.name) {
                return {MenuRepoStatus::DuplicateEntry, std::nullopt, 0};
            }
        }
        AddOnRecord rec;
        rec.addonId = ++nextAddonId_;
        rec.restaurantId = restaurantId;
        rec.name = input.name;
        rec.price = input.price;
        rec.isActive = input.isActive;
        addOns_[rec.addonId] = rec;
        return {MenuRepoStatus::Ok, rec, 0};
    }

    MenuRepoResult<AddOnRecord> updateAddOn(std::uint64_t restaurantId,
                                            std::uint64_t /*actorUserId*/,
                                            std::uint64_t addonId,
                                            const UpdateAddOnInput& patch) override {
        const auto it = addOns_.find(addonId);
        if (it == addOns_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound, std::nullopt, 0};
        }
        if (patch.name.has_value()) {
            it->second.name = *patch.name;
        }
        if (patch.price.has_value()) {
            it->second.price = *patch.price;
        }
        if (patch.isActive.has_value()) {
            it->second.isActive = *patch.isActive;
        }
        return {MenuRepoStatus::Ok, it->second, 0};
    }

    MenuStatusResult deleteAddOn(std::uint64_t restaurantId,
                                 std::uint64_t /*actorUserId*/,
                                 std::uint64_t addonId) override {
        const auto it = addOns_.find(addonId);
        if (it == addOns_.end() || it->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound};
        }
        addOns_.erase(it);
        return {MenuRepoStatus::Ok};
    }

    MenuStatusResult attachAddOnToItem(std::uint64_t restaurantId,
                                       std::uint64_t /*actorUserId*/,
                                       std::uint64_t itemId,
                                       std::uint64_t addonId) override {
        const auto itemIt = items_.find(itemId);
        const auto addonIt = addOns_.find(addonId);
        if (itemIt == items_.end() || itemIt->second.restaurantId != restaurantId ||
            addonIt == addOns_.end() || addonIt->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound};
        }
        auto& vec = itemAddonLinks_[itemId];
        for (auto existing : vec) {
            if (existing == addonId) {
                return {MenuRepoStatus::Ok};
            }
        }
        vec.push_back(addonId);
        return {MenuRepoStatus::Ok};
    }

    MenuStatusResult detachAddOnFromItem(std::uint64_t restaurantId,
                                         std::uint64_t /*actorUserId*/,
                                         std::uint64_t itemId,
                                         std::uint64_t addonId) override {
        const auto itemIt = items_.find(itemId);
        if (itemIt == items_.end() || itemIt->second.restaurantId != restaurantId) {
            return {MenuRepoStatus::NotFound};
        }
        auto& vec = itemAddonLinks_[itemId];
        for (auto it = vec.begin(); it != vec.end(); ++it) {
            if (*it == addonId) {
                vec.erase(it);
                return {MenuRepoStatus::Ok};
            }
        }
        return {MenuRepoStatus::NotFound};
    }

private:
    MenuItemRecord hydrateItem(MenuItemRecord rec) const {
        for (const auto& [vid, v] : variants_) {
            (void)vid;
            if (v.restaurantId == rec.restaurantId && v.itemId == rec.itemId) {
                rec.variants.push_back(v);
            }
        }
        const auto linkIt = itemAddonLinks_.find(rec.itemId);
        if (linkIt != itemAddonLinks_.end()) {
            for (const auto aid : linkIt->second) {
                const auto aIt = addOns_.find(aid);
                if (aIt != addOns_.end() && aIt->second.restaurantId == rec.restaurantId) {
                    rec.addOns.push_back(aIt->second);
                }
            }
        }
        return rec;
    }

    std::uint64_t nextCatId_{0};
    std::uint64_t nextItemId_{0};
    std::uint64_t nextVarId_{0};
    std::uint64_t nextAddonId_{0};
    std::unordered_map<std::uint64_t, MenuCategoryRecord> categories_;
    std::unordered_map<std::uint64_t, MenuItemRecord> items_;
    std::unordered_map<std::uint64_t, ItemVariantRecord> variants_;
    std::unordered_map<std::uint64_t, AddOnRecord> addOns_;
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> itemAddonLinks_;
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

}  // namespace

TEST(MenuValidatorTest, ValidatesNamesDecimalMoneyDietaryAndUrls) {
    using restaurant::validators::MenuValidator;
    std::string norm;
    std::string err;

    EXPECT_TRUE(MenuValidator::isValidCategoryName("Wood-Fired Pizzas", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("Main Course", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("Appetizers & Sides", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("Chef's Specials", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("24/7 Combos", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("Thali #1 (Veg)", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("Allergy Alert (Nuts)", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("Café & Crêpes", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("बिरयानी & कबाब", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("寿司 & Ramen", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName("AB", err));
    EXPECT_TRUE(MenuValidator::isValidCategoryName(std::string(120, 'A'), err));

    EXPECT_FALSE(MenuValidator::isValidCategoryName("", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("   ", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("A", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName(std::string(121, 'A'), err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("---", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("Bad\nCat", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("Bad\tCat", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("Bad\x7F" "Cat", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("Invalid\xFF\xFE", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("Trunc\xC3", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("Ctrl\xC2\x85Name", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("Bidi\xE2\x80\xAEName", err));

    EXPECT_FALSE(MenuValidator::isValidCategoryName("<script>alert(1)</script>", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("<b>Pizza</b>", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("<img src=x onerror=alert(1)>", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("<svg/onload=alert(1)>", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("\xEF\xBC\x9Cscript\xEF\xBC\x9E", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("&lt;script&gt;alert(1)&lt;/script&gt;", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("&#60;script&#62;", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("&#x3c;script&#x3e;", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("javascript:alert(1)", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("JaVa ScRiPt:alert(1)", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("vbscript:msgbox(1)", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("data:text/html,<script>alert(1)</script>", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("data:text/html;base64,PHNjcmlwdD4=", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("onerror=alert(1)", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("onload = alert(1)", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("eval(document.cookie)", err));
    EXPECT_FALSE(MenuValidator::isValidCategoryName("document.cookie", err));

    EXPECT_TRUE(MenuValidator::isValidItemName("Paneer & Herb Calzone", err));
    EXPECT_FALSE(MenuValidator::isValidItemName("<script>alert(1)</script>", err));
    EXPECT_TRUE(MenuValidator::isValidOptionName("Extra Cheese & Jalapeños", err));
    EXPECT_FALSE(MenuValidator::isValidOptionName("onload=alert(1)", err));
    EXPECT_TRUE(MenuValidator::isValidDescription("Stone-baked pizza with mozzarella & basil.\nServed hot.", err));
    EXPECT_FALSE(MenuValidator::isValidDescription("<img src=x onerror=alert(1)>", err));
    EXPECT_FALSE(MenuValidator::isValidDescription("javascript:alert(1)", err));

    EXPECT_TRUE(MenuValidator::normalizeDecimalMoney("249", false, norm, err));
    EXPECT_EQ(norm, "249.00");
    EXPECT_TRUE(MenuValidator::normalizeDecimalMoney("19.5", false, norm, err));
    EXPECT_EQ(norm, "19.50");
    EXPECT_TRUE(MenuValidator::normalizeDecimalMoney("-15.5", true, norm, err));
    EXPECT_EQ(norm, "-15.50");
    EXPECT_FALSE(MenuValidator::normalizeDecimalMoney("-5", false, norm, err));
    EXPECT_FALSE(MenuValidator::normalizeDecimalMoney("12.345", false, norm, err));
    EXPECT_FALSE(MenuValidator::normalizeDecimalMoney("12.", false, norm, err));

    EXPECT_TRUE(MenuValidator::isValidDietaryLabel("VEG", err));
    EXPECT_FALSE(MenuValidator::isValidDietaryLabel("PALEO", err));
    EXPECT_TRUE(MenuValidator::isValidAvailabilityStatus("OUT_OF_STOCK", err));
    EXPECT_FALSE(MenuValidator::isValidAvailabilityStatus("HIDDEN", err));
    EXPECT_TRUE(MenuValidator::isValidImageUrl("/images/pizza.png", err));
    EXPECT_FALSE(MenuValidator::isValidImageUrl("//evil.com/pizza.png", err));
    EXPECT_FALSE(MenuValidator::isValidImageUrl("javascript:alert(1)", err));
}

TEST(MenuControllerTest, CategoriesItemsVariantsAddOnsPlanLimitsRbacAndTenantIsolation) {
    auto tenantRepo = std::make_shared<FakeMenuTenantRepo>();
    tenantRepo->seedMember(10, 1, "OWNER");
    tenantRepo->seedMember(11, 1, "WAITER");
    tenantRepo->seedMember(20, 2, "OWNER");

    auto menuRepo = std::make_shared<InMemoryMenuRepository>();
    menuRepo->maxItemsPerTenant = 2;

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto tm = std::make_shared<restaurant::middleware::TenantMiddleware>(jwt, tenantRepo);
    auto svc = std::make_shared<restaurant::services::MenuService>(menuRepo);
    restaurant::controllers::MenuController::setDependencies(tm, svc);
    restaurant::controllers::MenuController ctrl;

    const std::string ownerA = jwt->generateAccessToken(10, "ownera@rest.com");
    const std::string waiterA = jwt->generateAccessToken(11, "waiter@rest.com");
    const std::string ownerB = jwt->generateAccessToken(20, "ownerb@rest.com");

    // 1. Waiter blocked from managing menu
    drogon::HttpResponsePtr resp;
    ctrl.createCategory(
        makeJsonReq(drogon::Post, waiterA, R"({"name":"Pizza"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_NE(resp, nullptr);
    EXPECT_EQ(resp->statusCode(), drogon::k403Forbidden);

    // 2. Owner A creates Pizza category -> 201
    ctrl.createCategory(
        makeJsonReq(drogon::Post, ownerA, R"({"name":"Pizza","displayOrder":1})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    const std::string catId =
        std::to_string((*resp->getJsonObject())["category"]["categoryId"].asUInt64());

    // 2b. XSS / HTML / script payloads rejected on category create & update with 400
    ctrl.createCategory(
        makeJsonReq(drogon::Post, ownerA, R"({"name":"<script>alert(1)</script>"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_NE(resp, nullptr);
    EXPECT_EQ(resp->statusCode(), drogon::k400BadRequest);
    EXPECT_EQ(menuRepo->listCategories(1).size(), 1U);

    ctrl.updateCategory(
        makeJsonReq(drogon::Patch, ownerA, R"({"name":"<img src=x onerror=alert(1)>"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, catId);
    ASSERT_NE(resp, nullptr);
    EXPECT_EQ(resp->statusCode(), drogon::k400BadRequest);

    ctrl.updateCategory(
        makeJsonReq(drogon::Patch, ownerA, R"({"name":"Wood-Fired Pizzas & Sides"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, catId);
    ASSERT_NE(resp, nullptr);
    EXPECT_EQ(resp->statusCode(), drogon::k200OK);

    // Revert back to Pizza for duplicate test below
    ctrl.updateCategory(
        makeJsonReq(drogon::Patch, ownerA, R"({"name":"Pizza"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, catId);
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);

    // 3. Duplicate category rejected -> 409
    ctrl.createCategory(
        makeJsonReq(drogon::Post, ownerA, R"({"name":"Pizza"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k409Conflict);

    // 4. Owner A creates two items (up to plan limit = 2) -> 201, 3rd -> 403
    ctrl.createItem(
        makeJsonReq(drogon::Post, ownerA,
                    std::string(R"({"categoryId":)") + catId +
                        R"(,"name":"Margherita","price":"249.5","dietaryLabel":"veg"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    const auto item1Json = *resp->getJsonObject();
    EXPECT_EQ(item1Json["item"]["price"].asString(), "249.50");
    EXPECT_EQ(item1Json["item"]["dietaryLabel"].asString(), "VEG");
    const std::string item1Id =
        std::to_string(item1Json["item"]["itemId"].asUInt64());

    ctrl.createItem(
        makeJsonReq(drogon::Post, ownerA,
                    std::string(R"({"categoryId":)") + catId +
                        R"(,"name":"Farmhouse","price":349,"dietaryLabel":"VEG"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k201Created);

    ctrl.createItem(
        makeJsonReq(drogon::Post, ownerA,
                    std::string(R"({"categoryId":)") + catId +
                        R"(,"name":"Over Limit","price":"199"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k403Forbidden);

    // 5. Variants & Add-ons attached to item 1
    ctrl.createVariant(
        makeJsonReq(drogon::Post, ownerA, R"({"name":"Large","priceDelta":"100"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, item1Id);
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);

    ctrl.createAddOn(
        makeJsonReq(drogon::Post, ownerA, R"({"name":"Extra Cheese","price":"60"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    const std::string addonId =
        std::to_string((*resp->getJsonObject())["addOn"]["addonId"].asUInt64());

    ctrl.attachAddOn(
        makeJsonReq(drogon::Post, ownerA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, item1Id, addonId);
    EXPECT_EQ(resp->statusCode(), drogon::k200OK);

    // 6. Waiter can read menu item with hydrated variants and addOns
    ctrl.getItem(
        makeJsonReq(drogon::Get, waiterA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, item1Id);
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    const auto hydrated = (*resp->getJsonObject())["item"];
    EXPECT_EQ(hydrated["variants"].size(), 1U);
    EXPECT_EQ(hydrated["addOns"].size(), 1U);

    // 7. Toggle availability -> OUT_OF_STOCK
    ctrl.updateAvailability(
        makeJsonReq(drogon::Patch, ownerA, R"({"availabilityStatus":"OUT_OF_STOCK"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, item1Id);
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*resp->getJsonObject())["item"]["availabilityStatus"].asString(), "OUT_OF_STOCK");

    // 8. Cannot delete category with items -> 409
    ctrl.deleteCategory(
        makeJsonReq(drogon::Delete, ownerA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, catId);
    EXPECT_EQ(resp->statusCode(), drogon::k409Conflict);

    // 9. Cross-tenant isolation: Owner B cannot access or mutate Tenant A's item/category
    ctrl.getItem(
        makeJsonReq(drogon::Get, ownerB),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, item1Id);
    EXPECT_EQ(resp->statusCode(), drogon::k404NotFound);

    ctrl.createItem(
        makeJsonReq(drogon::Post, ownerB,
                    std::string(R"({"categoryId":)") + catId +
                        R"(,"name":"Cross Tenant","price":"100"})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k404NotFound);
}
