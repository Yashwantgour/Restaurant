#pragma once

#include "middleware/TenantContext.h"
#include "models/Inventory.h"
#include "repositories/InventoryRepository.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class InventoryErrorCode {
    None,
    ValidationError,
    Forbidden,
    NotFound,
    Conflict,
    InsufficientStock
};

template <typename T>
struct InventoryServiceResult {
    bool ok{false};
    InventoryErrorCode errorCode{InventoryErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct CreateIngredientRequest {
    std::string name;
    std::optional<std::string> category;
    std::string unit;
    std::optional<std::string> currentQuantity;
    std::optional<std::string> lowStockThreshold;
    std::optional<bool> isActive;
};

struct UpdateIngredientRequest {
    std::optional<std::string> name;
    std::optional<std::string> category;
    bool clearCategory{false};
    std::optional<std::string> unit;
    std::optional<std::string> lowStockThreshold;
    std::optional<bool> isActive;
};

struct StockTransactionRequest {
    std::uint64_t ingredientId{0};
    std::string transactionType;
    std::optional<std::string> quantityDelta;
    std::optional<std::string> quantity;
    std::optional<std::string> referenceType;
    std::optional<std::uint64_t> referenceId;
    std::optional<std::string> notes;
};

struct RecipeEntryRequest {
    std::uint64_t ingredientId{0};
    std::string quantityRequired;
};

struct CreateSupplierRequest {
    std::string name;
    std::optional<std::string> phone;
    std::optional<std::string> email;
    std::optional<std::string> address;
};

struct UpdateSupplierRequest {
    std::optional<std::string> name;
    std::optional<std::string> phone;
    bool clearPhone{false};
    std::optional<std::string> email;
    bool clearEmail{false};
    std::optional<std::string> address;
    bool clearAddress{false};
};

struct PurchaseOrderItemRequest {
    std::uint64_t ingredientId{0};
    std::string quantity;
    std::string unitCost;
};

struct CreatePurchaseOrderRequest {
    std::uint64_t supplierId{0};
    std::optional<std::string> status;
    std::vector<PurchaseOrderItemRequest> items;
};

struct StockAdjustmentPayload {
    models::IngredientRecord ingredient;
    models::InventoryTransactionRecord transaction;
};

class InventoryService {
public:
    explicit InventoryService(std::shared_ptr<repositories::IInventoryRepository> repo);

    InventoryServiceResult<models::InventoryOverviewRecord> getOverview(
        const middleware::TenantContext& ctx);

    InventoryServiceResult<std::string> setDeductionStage(
        const middleware::TenantContext& ctx,
        const std::string& rawStage);

    InventoryServiceResult<std::vector<models::IngredientRecord>> listIngredients(
        const middleware::TenantContext& ctx,
        bool lowStockOnly,
        bool activeOnly);

    InventoryServiceResult<models::IngredientRecord> createIngredient(
        const middleware::TenantContext& ctx,
        const CreateIngredientRequest& req);

    InventoryServiceResult<models::IngredientRecord> updateIngredient(
        const middleware::TenantContext& ctx,
        std::uint64_t ingredientId,
        const UpdateIngredientRequest& req);

    InventoryServiceResult<std::vector<models::InventoryTransactionRecord>> listTransactions(
        const middleware::TenantContext& ctx,
        std::optional<std::uint64_t> ingredientId,
        const std::optional<std::string>& rawType);

    InventoryServiceResult<StockAdjustmentPayload> adjustStock(
        const middleware::TenantContext& ctx,
        const StockTransactionRequest& req);

    InventoryServiceResult<std::vector<models::RecipeIngredientRecord>> getRecipe(
        const middleware::TenantContext& ctx,
        std::uint64_t menuItemId);

    InventoryServiceResult<std::vector<models::RecipeIngredientRecord>> upsertRecipe(
        const middleware::TenantContext& ctx,
        std::uint64_t menuItemId,
        const std::vector<RecipeEntryRequest>& entries,
        bool replaceAll);

    InventoryServiceResult<bool> deleteRecipeIngredient(
        const middleware::TenantContext& ctx,
        std::uint64_t menuItemId,
        std::uint64_t ingredientId);

    InventoryServiceResult<std::vector<models::SupplierRecord>> listSuppliers(
        const middleware::TenantContext& ctx);

    InventoryServiceResult<models::SupplierRecord> createSupplier(
        const middleware::TenantContext& ctx,
        const CreateSupplierRequest& req);

    InventoryServiceResult<models::SupplierRecord> updateSupplier(
        const middleware::TenantContext& ctx,
        std::uint64_t supplierId,
        const UpdateSupplierRequest& req);

    InventoryServiceResult<std::vector<models::PurchaseOrderRecord>> listPurchaseOrders(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawStatus);

    InventoryServiceResult<models::PurchaseOrderRecord> createPurchaseOrder(
        const middleware::TenantContext& ctx,
        const CreatePurchaseOrderRequest& req);

    InventoryServiceResult<models::PurchaseOrderRecord> receivePurchaseOrder(
        const middleware::TenantContext& ctx,
        std::uint64_t purchaseOrderId);

    InventoryServiceResult<models::PurchaseOrderRecord> cancelPurchaseOrder(
        const middleware::TenantContext& ctx,
        std::uint64_t purchaseOrderId);

private:
    std::shared_ptr<repositories::IInventoryRepository> repo_;
};

}  // namespace restaurant::services
