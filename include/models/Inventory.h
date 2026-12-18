#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct IngredientRecord {
    std::uint64_t ingredientId{0};
    std::uint64_t restaurantId{0};
    std::string name;
    std::optional<std::string> category;
    std::string unit;
    std::string currentQuantity{"0.000"};
    std::string lowStockThreshold{"0.000"};
    bool isLowStock{false};
    bool isActive{true};
    std::string createdAt;
    std::string updatedAt;
};

struct RecipeIngredientRecord {
    std::uint64_t recipeId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t menuItemId{0};
    std::uint64_t ingredientId{0};
    std::string ingredientName;
    std::string unit;
    std::string quantityRequired{"0.000"};
    std::string currentQuantity{"0.000"};
    std::string lowStockThreshold{"0.000"};
    bool isActive{true};
};

struct InventoryTransactionRecord {
    std::uint64_t transactionId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t ingredientId{0};
    std::string ingredientName;
    std::string unit;
    std::string transactionType;
    std::string quantityDelta{"0.000"};
    std::optional<std::string> referenceType;
    std::optional<std::uint64_t> referenceId;
    std::optional<std::string> notes;
    std::optional<std::uint64_t> createdByUserId;
    std::string createdAt;
};

struct SupplierRecord {
    std::uint64_t supplierId{0};
    std::uint64_t restaurantId{0};
    std::string name;
    std::optional<std::string> phone;
    std::optional<std::string> email;
    std::optional<std::string> address;
    std::string createdAt;
};

struct PurchaseOrderItemRecord {
    std::uint64_t purchaseOrderItemId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t purchaseOrderId{0};
    std::uint64_t ingredientId{0};
    std::string ingredientName;
    std::string unit;
    std::string quantity{"0.000"};
    std::string unitCost{"0.00"};
};

struct PurchaseOrderRecord {
    std::uint64_t purchaseOrderId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t supplierId{0};
    std::string supplierName;
    std::string status{"DRAFT"};
    std::string totalAmount{"0.00"};
    std::string createdAt;
    std::optional<std::string> receivedAt;
    std::vector<PurchaseOrderItemRecord> items;
};

struct InventoryOverviewRecord {
    std::string deductionStage{"ACCEPTED"};
    std::vector<IngredientRecord> ingredients;
    std::vector<IngredientRecord> lowStockIngredients;
    std::vector<SupplierRecord> suppliers;
    std::vector<PurchaseOrderRecord> purchaseOrders;
    std::vector<InventoryTransactionRecord> recentTransactions;
};

}  // namespace restaurant::models
