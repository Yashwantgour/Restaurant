#include "services/MenuService.h"

#include "validators/AuthValidator.h"
#include "validators/MenuValidator.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::services {
namespace {

std::string toUpperAscii(std::string_view input) {
    std::string out = validators::AuthValidator::trim(input);
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return out;
}

template <typename T>
MenuResult<T> mapRepoError(const repositories::MenuRepoResult<T>& res,
                           const std::string& notFoundMsg,
                           const std::string& dupMsg) {
    using repositories::MenuRepoStatus;
    switch (res.status) {
        case MenuRepoStatus::Ok:
            return {true, MenuErrorCode::None, "OK", res.value};
        case MenuRepoStatus::NotFound:
            return {false, MenuErrorCode::NotFound, notFoundMsg, std::nullopt};
        case MenuRepoStatus::CategoryNotFound:
            return {false, MenuErrorCode::NotFound, "Menu category not found", std::nullopt};
        case MenuRepoStatus::DuplicateEntry:
            return {false, MenuErrorCode::DuplicateEntry, dupMsg, std::nullopt};
        case MenuRepoStatus::Conflict:
            return {false, MenuErrorCode::Conflict,
                    "Resource is referenced and cannot be deleted", std::nullopt};
        case MenuRepoStatus::PlanLimitReached:
            return {false, MenuErrorCode::PlanLimitReached,
                    "Subscription plan menu item limit reached (max: " +
                        std::to_string(res.planLimit) + ")",
                    std::nullopt};
    }
    return {false, MenuErrorCode::ValidationError, "Invalid menu operation", std::nullopt};
}

MenuActionResult mapRepoStatus(repositories::MenuRepoStatus status,
                               const std::string& okMsg,
                               const std::string& notFoundMsg,
                               const std::string& conflictMsg) {
    using repositories::MenuRepoStatus;
    switch (status) {
        case MenuRepoStatus::Ok:
            return {true, MenuErrorCode::None, okMsg};
        case MenuRepoStatus::NotFound:
        case MenuRepoStatus::CategoryNotFound:
            return {false, MenuErrorCode::NotFound, notFoundMsg};
        case MenuRepoStatus::DuplicateEntry:
            return {false, MenuErrorCode::DuplicateEntry, "Duplicate menu resource"};
        case MenuRepoStatus::Conflict:
            return {false, MenuErrorCode::Conflict, conflictMsg};
        case MenuRepoStatus::PlanLimitReached:
            return {false, MenuErrorCode::PlanLimitReached, "Plan limit reached"};
    }
    return {false, MenuErrorCode::ValidationError, "Invalid menu operation"};
}

}  // namespace

MenuService::MenuService(std::shared_ptr<repositories::IMenuRepository> menuRepo)
    : menuRepo_(std::move(menuRepo)) {
    if (!menuRepo_) {
        throw std::invalid_argument("MenuService requires a non-null IMenuRepository");
    }
}

std::vector<models::MenuCategoryRecord> MenuService::listCategories(
    const middleware::TenantContext& ctx) {
    return menuRepo_->listCategories(ctx.restaurantId);
}

MenuResult<models::MenuCategoryRecord> MenuService::createCategory(
    const middleware::TenantContext& ctx,
    const models::CreateCategoryInput& raw) {
    std::string err;
    const std::string cleanedName = validators::AuthValidator::trim(raw.name);
    if (!validators::MenuValidator::isValidCategoryName(cleanedName, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }
    models::CreateCategoryInput input = raw;
    input.name = cleanedName;
    const auto res = menuRepo_->createCategory(ctx.restaurantId, ctx.userId, input);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Category created", res.value};
    }
    return mapRepoError(res, "Category not found", "A category with this name already exists");
}

MenuResult<models::MenuCategoryRecord> MenuService::updateCategory(
    const middleware::TenantContext& ctx,
    std::uint64_t categoryId,
    const models::UpdateCategoryInput& raw) {
    if (!raw.name.has_value() && !raw.displayOrder.has_value() && !raw.isActive.has_value()) {
        return {false, MenuErrorCode::ValidationError, "No category fields provided", std::nullopt};
    }
    models::UpdateCategoryInput patch = raw;
    if (patch.name.has_value()) {
        std::string err;
        const std::string cleaned = validators::AuthValidator::trim(*patch.name);
        if (!validators::MenuValidator::isValidCategoryName(cleaned, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.name = cleaned;
    }
    const auto res =
        menuRepo_->updateCategory(ctx.restaurantId, ctx.userId, categoryId, patch);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Category updated", res.value};
    }
    return mapRepoError(res, "Menu category not found",
                        "A category with this name already exists");
}

MenuActionResult MenuService::deleteCategory(const middleware::TenantContext& ctx,
                                             std::uint64_t categoryId) {
    const auto res = menuRepo_->deleteCategory(ctx.restaurantId, ctx.userId, categoryId);
    return mapRepoStatus(res.status, "Category deleted", "Menu category not found",
                         "Cannot delete a category that still contains menu items");
}

MenuResult<std::vector<models::MenuItemRecord>> MenuService::listItems(
    const middleware::TenantContext& ctx,
    std::optional<std::uint64_t> categoryId,
    const std::optional<std::string>& availabilityStatus,
    const std::optional<std::string>& dietaryLabel) {
    std::optional<std::string> normAvail;
    if (availabilityStatus.has_value() &&
        !validators::AuthValidator::trim(*availabilityStatus).empty()) {
        const std::string val = toUpperAscii(*availabilityStatus);
        std::string err;
        if (!validators::MenuValidator::isValidAvailabilityStatus(val, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        normAvail = val;
    }
    std::optional<std::string> normDiet;
    if (dietaryLabel.has_value() &&
        !validators::AuthValidator::trim(*dietaryLabel).empty()) {
        const std::string val = toUpperAscii(*dietaryLabel);
        std::string err;
        if (!validators::MenuValidator::isValidDietaryLabel(val, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        normDiet = val;
    }
    auto items = menuRepo_->listItems(ctx.restaurantId, categoryId, normAvail, normDiet);
    return {true, MenuErrorCode::None, "OK", std::move(items)};
}

MenuResult<models::MenuItemRecord> MenuService::getItem(const middleware::TenantContext& ctx,
                                                        std::uint64_t itemId) {
    auto item = menuRepo_->findItemById(ctx.restaurantId, itemId);
    if (!item.has_value()) {
        return {false, MenuErrorCode::NotFound, "Menu item not found", std::nullopt};
    }
    return {true, MenuErrorCode::None, "OK", std::move(item)};
}

MenuResult<models::MenuItemRecord> MenuService::createItem(const middleware::TenantContext& ctx,
                                                           const models::CreateMenuItemInput& raw) {
    if (raw.categoryId == 0) {
        return {false, MenuErrorCode::ValidationError, "categoryId must be a positive integer",
                std::nullopt};
    }
    std::string err;
    const std::string cleanedName = validators::AuthValidator::trim(raw.name);
    if (!validators::MenuValidator::isValidItemName(cleanedName, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }

    std::string normPrice;
    if (!validators::MenuValidator::normalizeDecimalMoney(raw.price, false, normPrice, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }

    std::string avail = raw.availabilityStatus.empty() ? "AVAILABLE" : toUpperAscii(raw.availabilityStatus);
    if (!validators::MenuValidator::isValidAvailabilityStatus(avail, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }

    std::string diet = raw.dietaryLabel.empty() ? "VEG" : toUpperAscii(raw.dietaryLabel);
    if (!validators::MenuValidator::isValidDietaryLabel(diet, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }

    models::CreateMenuItemInput input;
    input.categoryId = raw.categoryId;
    input.name = cleanedName;
    input.price = normPrice;
    input.availabilityStatus = avail;
    input.dietaryLabel = diet;

    if (raw.description.has_value()) {
        const std::string cleanedDesc = validators::AuthValidator::trim(*raw.description);
        if (!validators::MenuValidator::isValidDescription(cleanedDesc, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        if (!cleanedDesc.empty()) {
            input.description = cleanedDesc;
        }
    }
    if (raw.imageUrl.has_value()) {
        const std::string cleanedUrl = validators::AuthValidator::trim(*raw.imageUrl);
        if (!validators::MenuValidator::isValidImageUrl(cleanedUrl, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        if (!cleanedUrl.empty()) {
            input.imageUrl = cleanedUrl;
        }
    }

    const auto res = menuRepo_->createItem(ctx.restaurantId, ctx.userId, input);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Menu item created", res.value};
    }
    return mapRepoError(res, "Menu item not found", "Duplicate menu item");
}

MenuResult<models::MenuItemRecord> MenuService::updateItem(const middleware::TenantContext& ctx,
                                                           std::uint64_t itemId,
                                                           const models::UpdateMenuItemInput& raw) {
    if (!raw.categoryId.has_value() && !raw.name.has_value() && !raw.description.has_value() &&
        !raw.price.has_value() && !raw.imageUrl.has_value() &&
        !raw.availabilityStatus.has_value() && !raw.dietaryLabel.has_value()) {
        return {false, MenuErrorCode::ValidationError, "No menu item fields provided",
                std::nullopt};
    }

    models::UpdateMenuItemInput patch;
    std::string err;

    if (raw.categoryId.has_value()) {
        if (*raw.categoryId == 0) {
            return {false, MenuErrorCode::ValidationError,
                    "categoryId must be a positive integer", std::nullopt};
        }
        patch.categoryId = *raw.categoryId;
    }
    if (raw.name.has_value()) {
        const std::string cleaned = validators::AuthValidator::trim(*raw.name);
        if (!validators::MenuValidator::isValidItemName(cleaned, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.name = cleaned;
    }
    if (raw.description.has_value()) {
        const std::string cleaned = validators::AuthValidator::trim(*raw.description);
        if (!validators::MenuValidator::isValidDescription(cleaned, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.description = cleaned;
    }
    if (raw.price.has_value()) {
        std::string normPrice;
        if (!validators::MenuValidator::normalizeDecimalMoney(*raw.price, false, normPrice, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.price = normPrice;
    }
    if (raw.imageUrl.has_value()) {
        const std::string cleaned = validators::AuthValidator::trim(*raw.imageUrl);
        if (!validators::MenuValidator::isValidImageUrl(cleaned, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.imageUrl = cleaned;
    }
    if (raw.availabilityStatus.has_value()) {
        const std::string avail = toUpperAscii(*raw.availabilityStatus);
        if (!validators::MenuValidator::isValidAvailabilityStatus(avail, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.availabilityStatus = avail;
    }
    if (raw.dietaryLabel.has_value()) {
        const std::string diet = toUpperAscii(*raw.dietaryLabel);
        if (!validators::MenuValidator::isValidDietaryLabel(diet, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.dietaryLabel = diet;
    }

    const auto res = menuRepo_->updateItem(ctx.restaurantId, ctx.userId, itemId, patch);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Menu item updated", res.value};
    }
    return mapRepoError(res, "Menu item not found", "Duplicate menu item");
}

MenuResult<models::MenuItemRecord> MenuService::updateItemAvailability(
    const middleware::TenantContext& ctx,
    std::uint64_t itemId,
    const std::string& rawStatus) {
    const std::string status = toUpperAscii(rawStatus);
    std::string err;
    if (!validators::MenuValidator::isValidAvailabilityStatus(status, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }
    const auto res =
        menuRepo_->updateItemAvailability(ctx.restaurantId, ctx.userId, itemId, status);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Menu item availability updated", res.value};
    }
    return mapRepoError(res, "Menu item not found", "Duplicate menu item");
}

MenuActionResult MenuService::deleteItem(const middleware::TenantContext& ctx,
                                         std::uint64_t itemId) {
    const auto res = menuRepo_->deleteItem(ctx.restaurantId, ctx.userId, itemId);
    return mapRepoStatus(res.status, "Menu item deleted", "Menu item not found",
                         "Cannot delete a menu item referenced by existing orders");
}

MenuResult<models::ItemVariantRecord> MenuService::createVariant(
    const middleware::TenantContext& ctx,
    std::uint64_t itemId,
    const models::CreateVariantInput& raw) {
    std::string err;
    const std::string cleanedName = validators::AuthValidator::trim(raw.name);
    if (!validators::MenuValidator::isValidOptionName(cleanedName, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }
    std::string normDelta;
    if (!validators::MenuValidator::normalizeDecimalMoney(raw.priceDelta, true, normDelta, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }
    models::CreateVariantInput input;
    input.name = cleanedName;
    input.priceDelta = normDelta;
    input.isActive = raw.isActive;
    const auto res = menuRepo_->createVariant(ctx.restaurantId, ctx.userId, itemId, input);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Variant created", res.value};
    }
    return mapRepoError(res, "Menu item not found", "Variant with this name already exists");
}

MenuResult<models::ItemVariantRecord> MenuService::updateVariant(
    const middleware::TenantContext& ctx,
    std::uint64_t itemId,
    std::uint64_t variantId,
    const models::UpdateVariantInput& raw) {
    if (!raw.name.has_value() && !raw.priceDelta.has_value() && !raw.isActive.has_value()) {
        return {false, MenuErrorCode::ValidationError, "No variant fields provided", std::nullopt};
    }
    models::UpdateVariantInput patch = raw;
    std::string err;
    if (patch.name.has_value()) {
        const std::string cleaned = validators::AuthValidator::trim(*patch.name);
        if (!validators::MenuValidator::isValidOptionName(cleaned, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.name = cleaned;
    }
    if (patch.priceDelta.has_value()) {
        std::string normDelta;
        if (!validators::MenuValidator::normalizeDecimalMoney(*patch.priceDelta, true, normDelta, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.priceDelta = normDelta;
    }
    const auto res =
        menuRepo_->updateVariant(ctx.restaurantId, ctx.userId, itemId, variantId, patch);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Variant updated", res.value};
    }
    return mapRepoError(res, "Variant not found", "Variant with this name already exists");
}

MenuActionResult MenuService::deleteVariant(const middleware::TenantContext& ctx,
                                            std::uint64_t itemId,
                                            std::uint64_t variantId) {
    const auto res = menuRepo_->deleteVariant(ctx.restaurantId, ctx.userId, itemId, variantId);
    return mapRepoStatus(res.status, "Variant deleted", "Variant not found",
                         "Cannot delete variant referenced by orders");
}

std::vector<models::AddOnRecord> MenuService::listAddOns(const middleware::TenantContext& ctx) {
    return menuRepo_->listAddOns(ctx.restaurantId);
}

MenuResult<models::AddOnRecord> MenuService::createAddOn(const middleware::TenantContext& ctx,
                                                         const models::CreateAddOnInput& raw) {
    std::string err;
    const std::string cleanedName = validators::AuthValidator::trim(raw.name);
    if (!validators::MenuValidator::isValidOptionName(cleanedName, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }
    std::string normPrice;
    if (!validators::MenuValidator::normalizeDecimalMoney(raw.price, false, normPrice, err)) {
        return {false, MenuErrorCode::ValidationError, err, std::nullopt};
    }
    models::CreateAddOnInput input;
    input.name = cleanedName;
    input.price = normPrice;
    input.isActive = raw.isActive;
    const auto res = menuRepo_->createAddOn(ctx.restaurantId, ctx.userId, input);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Add-on created", res.value};
    }
    return mapRepoError(res, "Add-on not found", "An add-on with this name already exists");
}

MenuResult<models::AddOnRecord> MenuService::updateAddOn(const middleware::TenantContext& ctx,
                                                         std::uint64_t addonId,
                                                         const models::UpdateAddOnInput& raw) {
    if (!raw.name.has_value() && !raw.price.has_value() && !raw.isActive.has_value()) {
        return {false, MenuErrorCode::ValidationError, "No add-on fields provided", std::nullopt};
    }
    models::UpdateAddOnInput patch = raw;
    std::string err;
    if (patch.name.has_value()) {
        const std::string cleaned = validators::AuthValidator::trim(*patch.name);
        if (!validators::MenuValidator::isValidOptionName(cleaned, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.name = cleaned;
    }
    if (patch.price.has_value()) {
        std::string normPrice;
        if (!validators::MenuValidator::normalizeDecimalMoney(*patch.price, false, normPrice, err)) {
            return {false, MenuErrorCode::ValidationError, err, std::nullopt};
        }
        patch.price = normPrice;
    }
    const auto res = menuRepo_->updateAddOn(ctx.restaurantId, ctx.userId, addonId, patch);
    if (res.status == repositories::MenuRepoStatus::Ok) {
        return {true, MenuErrorCode::None, "Add-on updated", res.value};
    }
    return mapRepoError(res, "Add-on not found", "An add-on with this name already exists");
}

MenuActionResult MenuService::deleteAddOn(const middleware::TenantContext& ctx,
                                          std::uint64_t addonId) {
    const auto res = menuRepo_->deleteAddOn(ctx.restaurantId, ctx.userId, addonId);
    return mapRepoStatus(res.status, "Add-on deleted", "Add-on not found",
                         "Cannot delete add-on referenced by orders");
}

MenuActionResult MenuService::attachAddOnToItem(const middleware::TenantContext& ctx,
                                                std::uint64_t itemId,
                                                std::uint64_t addonId) {
    const auto res = menuRepo_->attachAddOnToItem(ctx.restaurantId, ctx.userId, itemId, addonId);
    return mapRepoStatus(res.status, "Add-on linked to menu item",
                         "Menu item or add-on not found", "Cannot attach add-on");
}

MenuActionResult MenuService::detachAddOnFromItem(const middleware::TenantContext& ctx,
                                                  std::uint64_t itemId,
                                                  std::uint64_t addonId) {
    const auto res = menuRepo_->detachAddOnFromItem(ctx.restaurantId, ctx.userId, itemId, addonId);
    return mapRepoStatus(res.status, "Add-on unlinked from menu item",
                         "Menu item add-on link not found", "Cannot detach add-on");
}

}  // namespace restaurant::services
