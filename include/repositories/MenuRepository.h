#pragma once

#include "models/Menu.h"
#include "repositories/Database.h"

#include <drogon/orm/DbClient.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class MenuRepoStatus {
    Ok,
    NotFound,
    CategoryNotFound,
    DuplicateEntry,
    Conflict,
    PlanLimitReached
};

template <typename T>
struct MenuRepoResult {
    MenuRepoStatus status{MenuRepoStatus::Ok};
    std::optional<T> value;
    std::uint32_t planLimit{0};
};

struct MenuStatusResult {
    MenuRepoStatus status{MenuRepoStatus::Ok};
};

class IMenuRepository {
public:
    virtual ~IMenuRepository() = default;

    // Categories
    virtual std::vector<models::MenuCategoryRecord> listCategories(std::uint64_t restaurantId) = 0;
    virtual MenuRepoResult<models::MenuCategoryRecord> createCategory(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateCategoryInput& input) = 0;
    virtual MenuRepoResult<models::MenuCategoryRecord> updateCategory(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t categoryId,
        const models::UpdateCategoryInput& patch) = 0;
    virtual MenuStatusResult deleteCategory(std::uint64_t restaurantId,
                                            std::uint64_t actorUserId,
                                            std::uint64_t categoryId) = 0;

    // Menu Items
    virtual std::vector<models::MenuItemRecord> listItems(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> categoryId,
        const std::optional<std::string>& availabilityStatus,
        const std::optional<std::string>& dietaryLabel) = 0;
    virtual std::optional<models::MenuItemRecord> findItemById(std::uint64_t restaurantId,
                                                               std::uint64_t itemId) = 0;
    virtual MenuRepoResult<models::MenuItemRecord> createItem(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateMenuItemInput& input) = 0;
    virtual MenuRepoResult<models::MenuItemRecord> updateItem(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        const models::UpdateMenuItemInput& patch) = 0;
    virtual MenuRepoResult<models::MenuItemRecord> updateItemAvailability(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        const std::string& availabilityStatus) = 0;
    virtual MenuStatusResult deleteItem(std::uint64_t restaurantId,
                                        std::uint64_t actorUserId,
                                        std::uint64_t itemId) = 0;

    // Variants
    virtual MenuRepoResult<models::ItemVariantRecord> createVariant(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        const models::CreateVariantInput& input) = 0;
    virtual MenuRepoResult<models::ItemVariantRecord> updateVariant(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        std::uint64_t variantId,
        const models::UpdateVariantInput& patch) = 0;
    virtual MenuStatusResult deleteVariant(std::uint64_t restaurantId,
                                           std::uint64_t actorUserId,
                                           std::uint64_t itemId,
                                           std::uint64_t variantId) = 0;

    // Add-ons & Item Links
    virtual std::vector<models::AddOnRecord> listAddOns(std::uint64_t restaurantId) = 0;
    virtual MenuRepoResult<models::AddOnRecord> createAddOn(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateAddOnInput& input) = 0;
    virtual MenuRepoResult<models::AddOnRecord> updateAddOn(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t addonId,
        const models::UpdateAddOnInput& patch) = 0;
    virtual MenuStatusResult deleteAddOn(std::uint64_t restaurantId,
                                         std::uint64_t actorUserId,
                                         std::uint64_t addonId) = 0;
    virtual MenuStatusResult attachAddOnToItem(std::uint64_t restaurantId,
                                               std::uint64_t actorUserId,
                                               std::uint64_t itemId,
                                               std::uint64_t addonId) = 0;
    virtual MenuStatusResult detachAddOnFromItem(std::uint64_t restaurantId,
                                                 std::uint64_t actorUserId,
                                                 std::uint64_t itemId,
                                                 std::uint64_t addonId) = 0;
};

class MySqlMenuRepository final : public IMenuRepository {
public:
    explicit MySqlMenuRepository(std::shared_ptr<DrogonDatabase> database);

    std::vector<models::MenuCategoryRecord> listCategories(std::uint64_t restaurantId) override;
    MenuRepoResult<models::MenuCategoryRecord> createCategory(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateCategoryInput& input) override;
    MenuRepoResult<models::MenuCategoryRecord> updateCategory(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t categoryId,
        const models::UpdateCategoryInput& patch) override;
    MenuStatusResult deleteCategory(std::uint64_t restaurantId,
                                    std::uint64_t actorUserId,
                                    std::uint64_t categoryId) override;

    std::vector<models::MenuItemRecord> listItems(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> categoryId,
        const std::optional<std::string>& availabilityStatus,
        const std::optional<std::string>& dietaryLabel) override;
    std::optional<models::MenuItemRecord> findItemById(std::uint64_t restaurantId,
                                                       std::uint64_t itemId) override;
    MenuRepoResult<models::MenuItemRecord> createItem(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateMenuItemInput& input) override;
    MenuRepoResult<models::MenuItemRecord> updateItem(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        const models::UpdateMenuItemInput& patch) override;
    MenuRepoResult<models::MenuItemRecord> updateItemAvailability(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        const std::string& availabilityStatus) override;
    MenuStatusResult deleteItem(std::uint64_t restaurantId,
                                std::uint64_t actorUserId,
                                std::uint64_t itemId) override;

    MenuRepoResult<models::ItemVariantRecord> createVariant(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        const models::CreateVariantInput& input) override;
    MenuRepoResult<models::ItemVariantRecord> updateVariant(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t itemId,
        std::uint64_t variantId,
        const models::UpdateVariantInput& patch) override;
    MenuStatusResult deleteVariant(std::uint64_t restaurantId,
                                   std::uint64_t actorUserId,
                                   std::uint64_t itemId,
                                   std::uint64_t variantId) override;

    std::vector<models::AddOnRecord> listAddOns(std::uint64_t restaurantId) override;
    MenuRepoResult<models::AddOnRecord> createAddOn(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateAddOnInput& input) override;
    MenuRepoResult<models::AddOnRecord> updateAddOn(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t addonId,
        const models::UpdateAddOnInput& patch) override;
    MenuStatusResult deleteAddOn(std::uint64_t restaurantId,
                                 std::uint64_t actorUserId,
                                 std::uint64_t addonId) override;
    MenuStatusResult attachAddOnToItem(std::uint64_t restaurantId,
                                       std::uint64_t actorUserId,
                                       std::uint64_t itemId,
                                       std::uint64_t addonId) override;
    MenuStatusResult detachAddOnFromItem(std::uint64_t restaurantId,
                                         std::uint64_t actorUserId,
                                         std::uint64_t itemId,
                                         std::uint64_t addonId) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
