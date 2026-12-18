#pragma once

#include "models/Inventory.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class InventoryRepoStatus {
    Ok,
    NotFound,
    DuplicateName,
    IngredientNotFound,
    MenuItemNotFound,
    SupplierNotFound,
    IngredientInactive,
    InsufficientStock,
    InvalidState
};

struct CreateIngredientInput {
    std::string name;
    std::optional<std::string> category;
    std::string unit;
    std::int64_t initialQuantityMilli{0};
    std::int64_t lowStockThresholdMilli{0};
    bool isActive{true};
};

struct UpdateIngredientInput {
    std::optional<std::string> name;
    std::optional<std::string> category;
    bool clearCategory{false};
    std::optional<std::string> unit;
    std::optional<std::int64_t> lowStockThresholdMilli;
    std::optional<bool> isActive;
};

struct AdjustStockInput {
    std::uint64_t ingredientId{0};
    std::string transactionType;
    std::int64_t quantityDeltaMilli{0};
    std::optional<std::string> referenceType;
    std::optional<std::uint64_t> referenceId;
    std::optional<std::string> notes;
};

struct RecipeEntryInput {
    std::uint64_t ingredientId{0};
    std::int64_t quantityRequiredMilli{0};
};

struct CreateSupplierInput {
    std::string name;
    std::optional<std::string> phone;
    std::optional<std::string> email;
    std::optional<std::string> address;
};

struct UpdateSupplierInput {
    std::optional<std::string> name;
    std::optional<std::string> phone;
    bool clearPhone{false};
    std::optional<std::string> email;
    bool clearEmail{false};
    std::optional<std::string> address;
    bool clearAddress{false};
};

struct PurchaseOrderItemInput {
    std::uint64_t ingredientId{0};
    std::int64_t quantityMilli{0};
    std::int64_t unitCostCents{0};
};

struct CreatePurchaseOrderInput {
    std::uint64_t supplierId{0};
    std::string status{"ORDERED"};
    std::vector<PurchaseOrderItemInput> items;
};

struct IngredientRepoResult {
    InventoryRepoStatus status{InventoryRepoStatus::Ok};
    std::optional<models::IngredientRecord> ingredient;
    std::string detailMessage;
};

struct AdjustStockRepoResult {
    InventoryRepoStatus status{InventoryRepoStatus::Ok};
    std::optional<models::IngredientRecord> ingredient;
    std::optional<models::InventoryTransactionRecord> transaction;
    std::string detailMessage;
};

struct RecipeRepoResult {
    InventoryRepoStatus status{InventoryRepoStatus::Ok};
    std::vector<models::RecipeIngredientRecord> items;
    std::string detailMessage;
};

struct SupplierRepoResult {
    InventoryRepoStatus status{InventoryRepoStatus::Ok};
    std::optional<models::SupplierRecord> supplier;
};

struct PurchaseOrderRepoResult {
    InventoryRepoStatus status{InventoryRepoStatus::Ok};
    std::optional<models::PurchaseOrderRecord> purchaseOrder;
    std::string detailMessage;
};

class IInventoryRepository {
public:
    virtual ~IInventoryRepository() = default;

    virtual std::string getDeductionStage(std::uint64_t restaurantId) = 0;

    virtual bool setDeductionStage(std::uint64_t restaurantId,
                                   std::uint64_t actorUserId,
                                   const std::string& stage) = 0;

    virtual std::vector<models::IngredientRecord> listIngredients(
        std::uint64_t restaurantId,
        bool lowStockOnly,
        bool activeOnly) = 0;

    virtual std::optional<models::IngredientRecord> findIngredientById(
        std::uint64_t restaurantId,
        std::uint64_t ingredientId) = 0;

    virtual IngredientRepoResult createIngredient(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreateIngredientInput& input) = 0;

    virtual IngredientRepoResult updateIngredient(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t ingredientId,
        const UpdateIngredientInput& input) = 0;

    virtual std::vector<models::InventoryTransactionRecord> listTransactions(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> ingredientIdFilter,
        const std::optional<std::string>& typeFilter) = 0;

    virtual AdjustStockRepoResult adjustStock(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const AdjustStockInput& input) = 0;

    virtual RecipeRepoResult getRecipeForMenuItem(
        std::uint64_t restaurantId,
        std::uint64_t menuItemId) = 0;

    virtual RecipeRepoResult upsertRecipe(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t menuItemId,
        const std::vector<RecipeEntryInput>& entries,
        bool replaceAll) = 0;

    virtual InventoryRepoStatus deleteRecipeIngredient(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t menuItemId,
        std::uint64_t ingredientId) = 0;

    virtual std::vector<models::SupplierRecord> listSuppliers(
        std::uint64_t restaurantId) = 0;

    virtual SupplierRepoResult createSupplier(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreateSupplierInput& input) = 0;

    virtual SupplierRepoResult updateSupplier(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t supplierId,
        const UpdateSupplierInput& input) = 0;

    virtual std::vector<models::PurchaseOrderRecord> listPurchaseOrders(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter) = 0;

    virtual PurchaseOrderRepoResult createPurchaseOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreatePurchaseOrderInput& input) = 0;

    virtual PurchaseOrderRepoResult receivePurchaseOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t purchaseOrderId) = 0;

    virtual PurchaseOrderRepoResult cancelPurchaseOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t purchaseOrderId) = 0;
};

class MySqlInventoryRepository final : public IInventoryRepository {
public:
    explicit MySqlInventoryRepository(std::shared_ptr<DrogonDatabase> database);

    std::string getDeductionStage(std::uint64_t restaurantId) override;

    bool setDeductionStage(std::uint64_t restaurantId,
                           std::uint64_t actorUserId,
                           const std::string& stage) override;

    std::vector<models::IngredientRecord> listIngredients(
        std::uint64_t restaurantId,
        bool lowStockOnly,
        bool activeOnly) override;

    std::optional<models::IngredientRecord> findIngredientById(
        std::uint64_t restaurantId,
        std::uint64_t ingredientId) override;

    IngredientRepoResult createIngredient(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreateIngredientInput& input) override;

    IngredientRepoResult updateIngredient(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t ingredientId,
        const UpdateIngredientInput& input) override;

    std::vector<models::InventoryTransactionRecord> listTransactions(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> ingredientIdFilter,
        const std::optional<std::string>& typeFilter) override;

    AdjustStockRepoResult adjustStock(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const AdjustStockInput& input) override;

    RecipeRepoResult getRecipeForMenuItem(
        std::uint64_t restaurantId,
        std::uint64_t menuItemId) override;

    RecipeRepoResult upsertRecipe(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t menuItemId,
        const std::vector<RecipeEntryInput>& entries,
        bool replaceAll) override;

    InventoryRepoStatus deleteRecipeIngredient(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t menuItemId,
        std::uint64_t ingredientId) override;

    std::vector<models::SupplierRecord> listSuppliers(
        std::uint64_t restaurantId) override;

    SupplierRepoResult createSupplier(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreateSupplierInput& input) override;

    SupplierRepoResult updateSupplier(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t supplierId,
        const UpdateSupplierInput& input) override;

    std::vector<models::PurchaseOrderRecord> listPurchaseOrders(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter) override;

    PurchaseOrderRepoResult createPurchaseOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreatePurchaseOrderInput& input) override;

    PurchaseOrderRepoResult receivePurchaseOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t purchaseOrderId) override;

    PurchaseOrderRepoResult cancelPurchaseOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t purchaseOrderId) override;

private:
    drogon::orm::DbClientPtr db() const;

    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
