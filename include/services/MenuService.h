#pragma once

#include "middleware/TenantContext.h"
#include "models/Menu.h"
#include "repositories/MenuRepository.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class MenuErrorCode {
    None,
    ValidationError,
    NotFound,
    DuplicateEntry,
    Conflict,
    PlanLimitReached
};

template <typename T>
struct MenuResult {
    bool ok{false};
    MenuErrorCode errorCode{MenuErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct MenuActionResult {
    bool ok{false};
    MenuErrorCode errorCode{MenuErrorCode::None};
    std::string message;
};

class MenuService {
public:
    explicit MenuService(std::shared_ptr<repositories::IMenuRepository> menuRepo);

    // Categories
    std::vector<models::MenuCategoryRecord> listCategories(const middleware::TenantContext& ctx);
    MenuResult<models::MenuCategoryRecord> createCategory(const middleware::TenantContext& ctx,
                                                          const models::CreateCategoryInput& raw);
    MenuResult<models::MenuCategoryRecord> updateCategory(const middleware::TenantContext& ctx,
                                                          std::uint64_t categoryId,
                                                          const models::UpdateCategoryInput& raw);
    MenuActionResult deleteCategory(const middleware::TenantContext& ctx, std::uint64_t categoryId);

    // Items
    MenuResult<std::vector<models::MenuItemRecord>> listItems(
        const middleware::TenantContext& ctx,
        std::optional<std::uint64_t> categoryId,
        const std::optional<std::string>& availabilityStatus,
        const std::optional<std::string>& dietaryLabel);
    MenuResult<models::MenuItemRecord> getItem(const middleware::TenantContext& ctx,
                                               std::uint64_t itemId);
    MenuResult<models::MenuItemRecord> createItem(const middleware::TenantContext& ctx,
                                                  const models::CreateMenuItemInput& raw);
    MenuResult<models::MenuItemRecord> updateItem(const middleware::TenantContext& ctx,
                                                  std::uint64_t itemId,
                                                  const models::UpdateMenuItemInput& raw);
    MenuResult<models::MenuItemRecord> updateItemAvailability(const middleware::TenantContext& ctx,
                                                              std::uint64_t itemId,
                                                              const std::string& rawStatus);
    MenuActionResult deleteItem(const middleware::TenantContext& ctx, std::uint64_t itemId);

    // Variants
    MenuResult<models::ItemVariantRecord> createVariant(const middleware::TenantContext& ctx,
                                                        std::uint64_t itemId,
                                                        const models::CreateVariantInput& raw);
    MenuResult<models::ItemVariantRecord> updateVariant(const middleware::TenantContext& ctx,
                                                        std::uint64_t itemId,
                                                        std::uint64_t variantId,
                                                        const models::UpdateVariantInput& raw);
    MenuActionResult deleteVariant(const middleware::TenantContext& ctx,
                                   std::uint64_t itemId,
                                   std::uint64_t variantId);

    // Add-ons
    std::vector<models::AddOnRecord> listAddOns(const middleware::TenantContext& ctx);
    MenuResult<models::AddOnRecord> createAddOn(const middleware::TenantContext& ctx,
                                                const models::CreateAddOnInput& raw);
    MenuResult<models::AddOnRecord> updateAddOn(const middleware::TenantContext& ctx,
                                                std::uint64_t addonId,
                                                const models::UpdateAddOnInput& raw);
    MenuActionResult deleteAddOn(const middleware::TenantContext& ctx, std::uint64_t addonId);
    MenuActionResult attachAddOnToItem(const middleware::TenantContext& ctx,
                                         std::uint64_t itemId,
                                         std::uint64_t addonId);
    MenuActionResult detachAddOnFromItem(const middleware::TenantContext& ctx,
                                           std::uint64_t itemId,
                                           std::uint64_t addonId);

private:
    std::shared_ptr<repositories::IMenuRepository> menuRepo_;
};

}  // namespace restaurant::services
