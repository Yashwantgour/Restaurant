#include "controllers/InventoryController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/InventoryRepository.h"
#include "repositories/OrderSqlHelper.h"
#include "repositories/TenantRepository.h"
#include "services/InventoryService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using restaurant::controllers::InventoryController;
using restaurant::middleware::TenantContext;
using restaurant::middleware::TenantMiddleware;
using restaurant::models::IngredientRecord;
using restaurant::models::InventoryTransactionRecord;
using restaurant::models::PurchaseOrderItemRecord;
using restaurant::models::PurchaseOrderRecord;
using restaurant::models::RecipeIngredientRecord;
using restaurant::models::SupplierRecord;
using restaurant::repositories::AdjustStockInput;
using restaurant::repositories::AdjustStockRepoResult;
using restaurant::repositories::CreateIngredientInput;
using restaurant::repositories::CreatePurchaseOrderInput;
using restaurant::repositories::CreateSupplierInput;
using restaurant::repositories::IInventoryRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::IngredientRepoResult;
using restaurant::repositories::InventoryRepoStatus;
using restaurant::repositories::PurchaseOrderRepoResult;
using restaurant::repositories::RecipeEntryInput;
using restaurant::repositories::RecipeRepoResult;
using restaurant::repositories::SupplierRepoResult;
using restaurant::repositories::TenantResolutionResult;
using restaurant::repositories::TenantResolutionStatus;
using restaurant::repositories::UpdateIngredientInput;
using restaurant::repositories::UpdateSupplierInput;
using restaurant::repositories::order_sql::centsToDecimal;
using restaurant::repositories::order_sql::decimalToMilli;
using restaurant::repositories::order_sql::milliToDecimal;
using restaurant::services::InventoryService;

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

class InMemoryInventoryRepo final : public IInventoryRepository {
public:
    std::unordered_map<std::uint64_t, std::string> deductionStageByTenant;
    std::unordered_map<std::uint64_t, IngredientRecord> ingredients;
    std::unordered_map<std::uint64_t, std::uint64_t> menuItemsTenant;
    std::vector<InventoryTransactionRecord> transactions;
    std::vector<RecipeIngredientRecord> recipes;
    std::unordered_map<std::uint64_t, SupplierRecord> suppliers;
    std::unordered_map<std::uint64_t, PurchaseOrderRecord> purchaseOrders;

    std::uint64_t nextIngId{1};
    std::uint64_t nextTxId{1};
    std::uint64_t nextRecipeId{1};
    std::uint64_t nextSupplierId{1};
    std::uint64_t nextPoId{1};
    std::uint64_t nextPoItemId{1};

    std::string getDeductionStage(std::uint64_t restaurantId) override {
        auto it = deductionStageByTenant.find(restaurantId);
        return (it == deductionStageByTenant.end()) ? "ACCEPTED" : it->second;
    }

    bool setDeductionStage(std::uint64_t restaurantId,
                           std::uint64_t,
                           const std::string& stage) override {
        deductionStageByTenant[restaurantId] = stage;
        return true;
    }

    std::vector<IngredientRecord> listIngredients(std::uint64_t restaurantId,
                                                  bool lowStockOnly,
                                                  bool activeOnly) override {
        std::vector<IngredientRecord> out;
        for (const auto& [_, ing] : ingredients) {
            if (ing.restaurantId != restaurantId) {
                continue;
            }
            if ((activeOnly || lowStockOnly) && !ing.isActive) {
                continue;
            }
            if (lowStockOnly && !ing.isLowStock) {
                continue;
            }
            out.push_back(ing);
        }
        std::sort(out.begin(), out.end(),
                  [](const IngredientRecord& a, const IngredientRecord& b) {
                      return a.ingredientId < b.ingredientId;
                  });
        return out;
    }

    std::optional<IngredientRecord> findIngredientById(std::uint64_t restaurantId,
                                                         std::uint64_t ingredientId) override {
        auto it = ingredients.find(ingredientId);
        if (it == ingredients.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return it->second;
    }

    IngredientRepoResult createIngredient(std::uint64_t restaurantId,
                                          std::uint64_t actorUserId,
                                          const CreateIngredientInput& input) override {
        for (const auto& [_, existing] : ingredients) {
            if (existing.restaurantId == restaurantId && existing.name == input.name) {
                return {InventoryRepoStatus::DuplicateName, std::nullopt, ""};
            }
        }
        IngredientRecord ing;
        ing.ingredientId = nextIngId++;
        ing.restaurantId = restaurantId;
        ing.name = input.name;
        ing.category = input.category;
        ing.unit = input.unit;
        ing.currentQuantity = milliToDecimal(input.initialQuantityMilli);
        ing.lowStockThreshold = milliToDecimal(input.lowStockThresholdMilli);
        ing.isLowStock = input.initialQuantityMilli <= input.lowStockThresholdMilli;
        ing.isActive = input.isActive;
        ing.createdAt = "2026-12-18T19:00:00Z";
        ing.updatedAt = ing.createdAt;
        ingredients[ing.ingredientId] = ing;

        if (input.initialQuantityMilli > 0) {
            InventoryTransactionRecord tx;
            tx.transactionId = nextTxId++;
            tx.restaurantId = restaurantId;
            tx.ingredientId = ing.ingredientId;
            tx.ingredientName = ing.name;
            tx.unit = ing.unit;
            tx.transactionType = "ADJUSTMENT";
            tx.quantityDelta = ing.currentQuantity;
            tx.referenceType = "OPENING_STOCK";
            tx.referenceId = ing.ingredientId;
            tx.notes = "Opening stock balance";
            tx.createdByUserId = actorUserId;
            tx.createdAt = ing.createdAt;
            transactions.push_back(tx);
        }
        return {InventoryRepoStatus::Ok, ing, ""};
    }

    IngredientRepoResult updateIngredient(std::uint64_t restaurantId,
                                          std::uint64_t,
                                          std::uint64_t ingredientId,
                                          const UpdateIngredientInput& input) override {
        auto it = ingredients.find(ingredientId);
        if (it == ingredients.end() || it->second.restaurantId != restaurantId) {
            return {InventoryRepoStatus::NotFound, std::nullopt, ""};
        }
        if (input.name.has_value()) {
            for (const auto& [id, other] : ingredients) {
                if (id != ingredientId && other.restaurantId == restaurantId &&
                    other.name == *input.name) {
                    return {InventoryRepoStatus::DuplicateName, std::nullopt, ""};
                }
            }
            it->second.name = *input.name;
        }
        if (input.unit.has_value() && *input.unit != it->second.unit) {
            const bool hasStock = decimalToMilli(it->second.currentQuantity) != 0;
            bool hasRefs = false;
            for (const auto& r : recipes) {
                if (r.restaurantId == restaurantId && r.ingredientId == ingredientId) {
                    hasRefs = true;
                    break;
                }
            }
            for (const auto& t : transactions) {
                if (t.restaurantId == restaurantId && t.ingredientId == ingredientId) {
                    hasRefs = true;
                    break;
                }
            }
            if (hasStock || hasRefs) {
                return {InventoryRepoStatus::InvalidState, std::nullopt,
                        "Cannot change unit while stock or ledger records exist"};
            }
            it->second.unit = *input.unit;
        }
        if (input.clearCategory) {
            it->second.category.reset();
        } else if (input.category.has_value()) {
            it->second.category = input.category;
        }
        if (input.lowStockThresholdMilli.has_value()) {
            it->second.lowStockThreshold = milliToDecimal(*input.lowStockThresholdMilli);
        }
        if (input.isActive.has_value()) {
            it->second.isActive = *input.isActive;
        }
        it->second.isLowStock =
            decimalToMilli(it->second.currentQuantity) <=
            decimalToMilli(it->second.lowStockThreshold);
        return {InventoryRepoStatus::Ok, it->second, ""};
    }

    std::vector<InventoryTransactionRecord> listTransactions(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> ingredientIdFilter,
        const std::optional<std::string>& typeFilter) override {
        std::vector<InventoryTransactionRecord> out;
        for (const auto& tx : transactions) {
            if (tx.restaurantId != restaurantId) {
                continue;
            }
            if (ingredientIdFilter.has_value() && tx.ingredientId != *ingredientIdFilter) {
                continue;
            }
            if (typeFilter.has_value() && tx.transactionType != *typeFilter) {
                continue;
            }
            out.push_back(tx);
        }
        return out;
    }

    AdjustStockRepoResult adjustStock(std::uint64_t restaurantId,
                                      std::uint64_t actorUserId,
                                      const AdjustStockInput& input) override {
        auto it = ingredients.find(input.ingredientId);
        if (it == ingredients.end() || it->second.restaurantId != restaurantId) {
            return {InventoryRepoStatus::IngredientNotFound, std::nullopt, std::nullopt, ""};
        }
        if (!it->second.isActive) {
            return {InventoryRepoStatus::IngredientInactive, std::nullopt, std::nullopt,
                    "Ingredient is inactive"};
        }
        const std::int64_t curr = decimalToMilli(it->second.currentQuantity);
        const std::int64_t next = curr + input.quantityDeltaMilli;
        if (next < 0) {
            return {InventoryRepoStatus::InsufficientStock, std::nullopt, std::nullopt,
                    "Insufficient stock for '" + it->second.name + "'"};
        }
        it->second.currentQuantity = milliToDecimal(next);
        it->second.isLowStock =
            next <= decimalToMilli(it->second.lowStockThreshold);

        InventoryTransactionRecord tx;
        tx.transactionId = nextTxId++;
        tx.restaurantId = restaurantId;
        tx.ingredientId = input.ingredientId;
        tx.ingredientName = it->second.name;
        tx.unit = it->second.unit;
        tx.transactionType = input.transactionType;
        tx.quantityDelta = milliToDecimal(input.quantityDeltaMilli);
        tx.referenceType = input.referenceType.value_or("MANUAL");
        tx.referenceId = input.referenceId;
        tx.notes = input.notes;
        tx.createdByUserId = actorUserId;
        tx.createdAt = "2026-12-18T19:01:00Z";
        transactions.push_back(tx);
        return {InventoryRepoStatus::Ok, it->second, tx, ""};
    }

    RecipeRepoResult getRecipeForMenuItem(std::uint64_t restaurantId,
                                          std::uint64_t menuItemId) override {
        auto mit = menuItemsTenant.find(menuItemId);
        if (mit == menuItemsTenant.end() || mit->second != restaurantId) {
            return {InventoryRepoStatus::MenuItemNotFound, {}, ""};
        }
        std::vector<RecipeIngredientRecord> out;
        for (const auto& r : recipes) {
            if (r.restaurantId == restaurantId && r.menuItemId == menuItemId) {
                out.push_back(r);
            }
        }
        return {InventoryRepoStatus::Ok, out, ""};
    }

    RecipeRepoResult upsertRecipe(std::uint64_t restaurantId,
                                  std::uint64_t,
                                  std::uint64_t menuItemId,
                                  const std::vector<RecipeEntryInput>& entries,
                                  bool replaceAll) override {
        auto mit = menuItemsTenant.find(menuItemId);
        if (mit == menuItemsTenant.end() || mit->second != restaurantId) {
            return {InventoryRepoStatus::MenuItemNotFound, {}, ""};
        }
        for (const auto& e : entries) {
            auto iit = ingredients.find(e.ingredientId);
            if (iit == ingredients.end() || iit->second.restaurantId != restaurantId) {
                return {InventoryRepoStatus::IngredientNotFound, {}, ""};
            }
        }
        if (replaceAll) {
            recipes.erase(std::remove_if(recipes.begin(), recipes.end(),
                                         [&](const RecipeIngredientRecord& r) {
                                             return r.restaurantId == restaurantId &&
                                                    r.menuItemId == menuItemId;
                                         }),
                          recipes.end());
        } else {
            std::size_t afterCount = 0;
            for (const auto& r : recipes) {
                if (r.restaurantId == restaurantId && r.menuItemId == menuItemId) {
                    ++afterCount;
                }
            }
            for (const auto& e : entries) {
                bool exists = false;
                for (const auto& r : recipes) {
                    if (r.restaurantId == restaurantId && r.menuItemId == menuItemId &&
                        r.ingredientId == e.ingredientId) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    ++afterCount;
                }
            }
            if (afterCount > 100) {
                return {InventoryRepoStatus::InvalidState, {},
                        "At most 100 recipe ingredients allowed per menu item"};
            }
        }
        for (const auto& e : entries) {
            const auto& ing = ingredients.at(e.ingredientId);
            bool updated = false;
            for (auto& r : recipes) {
                if (r.restaurantId == restaurantId && r.menuItemId == menuItemId &&
                    r.ingredientId == e.ingredientId) {
                    r.quantityRequired = milliToDecimal(e.quantityRequiredMilli);
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                RecipeIngredientRecord r;
                r.recipeId = nextRecipeId++;
                r.restaurantId = restaurantId;
                r.menuItemId = menuItemId;
                r.ingredientId = e.ingredientId;
                r.ingredientName = ing.name;
                r.unit = ing.unit;
                r.quantityRequired = milliToDecimal(e.quantityRequiredMilli);
                r.currentQuantity = ing.currentQuantity;
                r.lowStockThreshold = ing.lowStockThreshold;
                r.isActive = ing.isActive;
                recipes.push_back(std::move(r));
            }
        }
        return getRecipeForMenuItem(restaurantId, menuItemId);
    }

    InventoryRepoStatus deleteRecipeIngredient(std::uint64_t restaurantId,
                                               std::uint64_t,
                                               std::uint64_t menuItemId,
                                               std::uint64_t ingredientId) override {
        const auto oldSize = recipes.size();
        recipes.erase(std::remove_if(recipes.begin(), recipes.end(),
                                     [&](const RecipeIngredientRecord& r) {
                                         return r.restaurantId == restaurantId &&
                                                r.menuItemId == menuItemId &&
                                                r.ingredientId == ingredientId;
                                     }),
                      recipes.end());
        return (recipes.size() < oldSize) ? InventoryRepoStatus::Ok
                                          : InventoryRepoStatus::NotFound;
    }

    std::vector<SupplierRecord> listSuppliers(std::uint64_t restaurantId) override {
        std::vector<SupplierRecord> out;
        for (const auto& [_, s] : suppliers) {
            if (s.restaurantId == restaurantId) {
                out.push_back(s);
            }
        }
        return out;
    }

    SupplierRepoResult createSupplier(std::uint64_t restaurantId,
                                      std::uint64_t,
                                      const CreateSupplierInput& input) override {
        SupplierRecord s;
        s.supplierId = nextSupplierId++;
        s.restaurantId = restaurantId;
        s.name = input.name;
        s.phone = input.phone;
        s.email = input.email;
        s.address = input.address;
        s.createdAt = "2026-12-18T19:00:00Z";
        suppliers[s.supplierId] = s;
        return {InventoryRepoStatus::Ok, s};
    }

    SupplierRepoResult updateSupplier(std::uint64_t restaurantId,
                                      std::uint64_t,
                                      std::uint64_t supplierId,
                                      const UpdateSupplierInput& input) override {
        auto it = suppliers.find(supplierId);
        if (it == suppliers.end() || it->second.restaurantId != restaurantId) {
            return {InventoryRepoStatus::NotFound, std::nullopt};
        }
        if (input.name.has_value()) {
            it->second.name = *input.name;
        }
        if (input.clearPhone) {
            it->second.phone.reset();
        } else if (input.phone.has_value()) {
            it->second.phone = input.phone;
        }
        return {InventoryRepoStatus::Ok, it->second};
    }

    std::vector<PurchaseOrderRecord> listPurchaseOrders(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter) override {
        std::vector<PurchaseOrderRecord> out;
        for (const auto& [_, po] : purchaseOrders) {
            if (po.restaurantId != restaurantId) {
                continue;
            }
            if (statusFilter.has_value() && po.status != *statusFilter) {
                continue;
            }
            out.push_back(po);
        }
        return out;
    }

    PurchaseOrderRepoResult createPurchaseOrder(std::uint64_t restaurantId,
                                                std::uint64_t,
                                                const CreatePurchaseOrderInput& input) override {
        auto sit = suppliers.find(input.supplierId);
        if (sit == suppliers.end() || sit->second.restaurantId != restaurantId) {
            return {InventoryRepoStatus::SupplierNotFound, std::nullopt, "Supplier not found"};
        }
        std::int64_t totalCents = 0;
        PurchaseOrderRecord po;
        po.purchaseOrderId = nextPoId++;
        po.restaurantId = restaurantId;
        po.supplierId = input.supplierId;
        po.supplierName = sit->second.name;
        po.status = input.status;
        po.createdAt = "2026-12-18T19:00:00Z";

        for (const auto& item : input.items) {
            auto iit = ingredients.find(item.ingredientId);
            if (iit == ingredients.end() || iit->second.restaurantId != restaurantId) {
                return {InventoryRepoStatus::IngredientNotFound, std::nullopt,
                        "Ingredient not found"};
            }
            totalCents += (item.quantityMilli * item.unitCostCents + 500) / 1000;
            PurchaseOrderItemRecord poi;
            poi.purchaseOrderItemId = nextPoItemId++;
            poi.restaurantId = restaurantId;
            poi.purchaseOrderId = po.purchaseOrderId;
            poi.ingredientId = item.ingredientId;
            poi.ingredientName = iit->second.name;
            poi.unit = iit->second.unit;
            poi.quantity = milliToDecimal(item.quantityMilli);
            poi.unitCost = centsToDecimal(item.unitCostCents);
            po.items.push_back(std::move(poi));
        }
        po.totalAmount = centsToDecimal(totalCents);
        purchaseOrders[po.purchaseOrderId] = po;
        return {InventoryRepoStatus::Ok, po, ""};
    }

    PurchaseOrderRepoResult receivePurchaseOrder(std::uint64_t restaurantId,
                                                 std::uint64_t actorUserId,
                                                 std::uint64_t purchaseOrderId) override {
        auto it = purchaseOrders.find(purchaseOrderId);
        if (it == purchaseOrders.end() || it->second.restaurantId != restaurantId) {
            return {InventoryRepoStatus::NotFound, std::nullopt, "Purchase order not found"};
        }
        if (it->second.status != "DRAFT" && it->second.status != "ORDERED") {
            return {InventoryRepoStatus::InvalidState, std::nullopt,
                    "Purchase order already processed"};
        }
        for (const auto& item : it->second.items) {
            adjustStock(restaurantId, actorUserId,
                        {item.ingredientId, "PURCHASE", decimalToMilli(item.quantity),
                         "PURCHASE_ORDER", purchaseOrderId, "Received PO"});
        }
        it->second.status = "RECEIVED";
        it->second.receivedAt = "2026-12-18T19:05:00Z";
        return {InventoryRepoStatus::Ok, it->second, ""};
    }

    PurchaseOrderRepoResult cancelPurchaseOrder(std::uint64_t restaurantId,
                                                std::uint64_t,
                                                std::uint64_t purchaseOrderId) override {
        auto it = purchaseOrders.find(purchaseOrderId);
        if (it == purchaseOrders.end() || it->second.restaurantId != restaurantId) {
            return {InventoryRepoStatus::NotFound, std::nullopt, "Purchase order not found"};
        }
        if (it->second.status != "DRAFT" && it->second.status != "ORDERED") {
            return {InventoryRepoStatus::InvalidState, std::nullopt,
                    "Purchase order cannot be cancelled"};
        }
        it->second.status = "CANCELLED";
        return {InventoryRepoStatus::Ok, it->second, ""};
    }
};

class StaticTenantRepo final : public ITenantRepository {
public:
    bool premiumEnabled{true};
    bool planFeatureEnabled(std::uint64_t restaurantId, const std::string&) override {
        return premiumEnabled && restaurantId == 1;
    }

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

drogon::HttpResponsePtr dispatchSync(
    const std::function<void(std::function<void(const drogon::HttpResponsePtr&)>&&)>& fn) {
    drogon::HttpResponsePtr out;
    fn([&](const drogon::HttpResponsePtr& r) { out = r; });
    return out;
}

TEST(InventoryManagementTest, EnforcesDecimalStockMathRecipesPurchaseOrdersLowStockAndRbac) {
    EXPECT_EQ(decimalToMilli("12.5"), 12500);
    EXPECT_EQ(decimalToMilli("-0.250"), -250);
    EXPECT_EQ(milliToDecimal(-250), "-0.250");
    EXPECT_EQ(milliToDecimal(10000), "10.000");

    auto repo = std::make_shared<InMemoryInventoryRepo>();
    repo->menuItemsTenant[501] = 1;
    repo->menuItemsTenant[502] = 2;
    auto svc = std::make_shared<InventoryService>(repo);

    auto invMgr = makeActor(1, 10, "INVENTORY_MANAGER",
                            {std::string(perms::kInventoryRead),
                             std::string(perms::kInventoryManage)});
    auto mgrReadOnly = makeActor(1, 11, "MANAGER", {std::string(perms::kInventoryRead)});
    auto waiter = makeActor(1, 12, "WAITER", {std::string(perms::kOrdersRead)});
    auto tenantB = makeActor(2, 20, "OWNER",
                             {std::string(perms::kInventoryRead),
                              std::string(perms::kInventoryManage)});

    // Create ingredients with exact 3dp quantity & threshold
    auto flourRes = svc->createIngredient(
        invMgr, {"Pizza Flour", "Dry Goods", "kg", "10.000", "3.000", true});
    ASSERT_TRUE(flourRes.ok);
    EXPECT_FALSE(flourRes.data->isLowStock);

    auto cheeseRes = svc->createIngredient(
        invMgr, {"Mozzarella", "Dairy", "kg", "2.000", "2.500", true});
    ASSERT_TRUE(cheeseRes.ok);
    EXPECT_TRUE(cheeseRes.data->isLowStock);

    // Waiter forbidden from reading inventory; Manager cannot mutate inventory
    auto waitList = svc->listIngredients(waiter, false, false);
    EXPECT_FALSE(waitList.ok);
    EXPECT_EQ(waitList.errorCode, restaurant::services::InventoryErrorCode::Forbidden);

    auto mgrCreate = svc->createIngredient(
        mgrReadOnly, {"Basil", std::nullopt, "kg", "1.000", "0.200", true});
    EXPECT_FALSE(mgrCreate.ok);
    EXPECT_EQ(mgrCreate.errorCode, restaurant::services::InventoryErrorCode::Forbidden);

    // Wastage exceeding available stock fails cleanly
    auto overWaste = svc->adjustStock(
        invMgr, {cheeseRes.data->ingredientId, "WASTAGE", std::nullopt, "3.000",
                 std::nullopt, std::nullopt, "Spoiled"});
    EXPECT_FALSE(overWaste.ok);
    EXPECT_EQ(overWaste.errorCode,
              restaurant::services::InventoryErrorCode::InsufficientStock);

    // Valid wastage updates stock to 1.250 kg
    auto wasteOk = svc->adjustStock(
        invMgr, {cheeseRes.data->ingredientId, "WASTAGE", std::nullopt, "0.750",
                 std::nullopt, std::nullopt, "Expired pack"});
    ASSERT_TRUE(wasteOk.ok);
    EXPECT_EQ(wasteOk.data->ingredient.currentQuantity, "1.250");
    EXPECT_EQ(wasteOk.data->transaction.quantityDelta, "-0.750");

    // Recipe mapping enforces same-tenant menu item & ingredients
    auto crossRecipe = svc->upsertRecipe(
        invMgr, 502, {{flourRes.data->ingredientId, "0.250"}}, true);
    EXPECT_FALSE(crossRecipe.ok);
    EXPECT_EQ(crossRecipe.errorCode, restaurant::services::InventoryErrorCode::NotFound);

    auto recipeOk = svc->upsertRecipe(
        invMgr, 501,
        {{flourRes.data->ingredientId, "0.250"}, {cheeseRes.data->ingredientId, "0.150"}},
        true);
    ASSERT_TRUE(recipeOk.ok);
    EXPECT_EQ(recipeOk.data->size(), 2U);

    // Supplier + Purchase Order + Receive atomically increments stock & blocks double receive
    auto supRes = svc->createSupplier(
        invMgr, {"Metro Wholesale", "+919999999999", "supply@metro.test", "Delhi"});
    ASSERT_TRUE(supRes.ok);

    auto poRes = svc->createPurchaseOrder(
        invMgr, {supRes.data->supplierId, "ORDERED",
                 {{cheeseRes.data->ingredientId, "4.000", "450.50"}}});
    ASSERT_TRUE(poRes.ok);
    EXPECT_EQ(poRes.data->totalAmount, "1802.00");

    auto recRes = svc->receivePurchaseOrder(invMgr, poRes.data->purchaseOrderId);
    ASSERT_TRUE(recRes.ok);
    EXPECT_EQ(recRes.data->status, "RECEIVED");
    auto refreshedCheese = repo->findIngredientById(1, cheeseRes.data->ingredientId);
    ASSERT_TRUE(refreshedCheese.has_value());
    EXPECT_EQ(refreshedCheese->currentQuantity, "5.250");
    EXPECT_FALSE(refreshedCheese->isLowStock);

    auto secondReceive = svc->receivePurchaseOrder(invMgr, poRes.data->purchaseOrderId);
    EXPECT_FALSE(secondReceive.ok);
    EXPECT_EQ(secondReceive.errorCode,
              restaurant::services::InventoryErrorCode::Conflict);

    // Tenant B sees 0 ingredients & 0 suppliers
    auto tenantBIngs = svc->listIngredients(tenantB, false, false);
    ASSERT_TRUE(tenantBIngs.ok);
    EXPECT_TRUE(tenantBIngs.data->empty());

    // HTTP controller smoke test
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "inventory_unit_test_jwt_secret_minimum_32_chars", 15);
    auto tRepo = std::make_shared<StaticTenantRepo>();
    tRepo->users[10] = invMgr;
    tRepo->users[12] = waiter;
    auto tMw = std::make_shared<TenantMiddleware>(jwt, tRepo);
    InventoryController::setDependencies(tMw, svc, nullptr);
    InventoryController ctrl;

    const std::string mgrJwt = jwt->generateAccessToken(10, "m@r.test");
    const std::string waiterJwt = jwt->generateAccessToken(12, "w@r.test");

    Json::Value policyJson;
    policyJson["deductionStage"] = "PREPARING";
    auto reqPolicy = drogon::HttpRequest::newHttpJsonRequest(policyJson);
    reqPolicy->addHeader("Authorization", "Bearer " + mgrJwt);
    auto respPolicy = dispatchSync([&](auto cb) {
        ctrl.updateSettings(reqPolicy, std::move(cb));
    });
    EXPECT_EQ(respPolicy->getStatusCode(), drogon::k200OK);
    EXPECT_EQ(repo->getDeductionStage(1), "PREPARING");

    tRepo->premiumEnabled = false;
    auto lockedRead = drogon::HttpRequest::newHttpRequest();
    lockedRead->addHeader("Authorization", "Bearer " + mgrJwt);
    auto lockedReadResp = dispatchSync([&](auto cb) { ctrl.getOverview(lockedRead, std::move(cb)); });
    EXPECT_EQ(lockedReadResp->getStatusCode(), drogon::k403Forbidden);
    EXPECT_EQ((*lockedReadResp->getJsonObject())["error"]["code"].asString(), "PLAN_FEATURE_REQUIRED");
    auto lockedWrite = drogon::HttpRequest::newHttpJsonRequest(policyJson);
    lockedWrite->addHeader("Authorization", "Bearer " + mgrJwt);
    auto lockedWriteResp = dispatchSync([&](auto cb) { ctrl.updateSettings(lockedWrite, std::move(cb)); });
    EXPECT_EQ(lockedWriteResp->getStatusCode(), drogon::k403Forbidden);
    tRepo->premiumEnabled = true;

    auto reqForbidden = drogon::HttpRequest::newHttpRequest();
    reqForbidden->addHeader("Authorization", "Bearer " + waiterJwt);
    auto respForbidden = dispatchSync([&](auto cb) {
        ctrl.listLowStock(reqForbidden, std::move(cb));
    });
    EXPECT_EQ(respForbidden->getStatusCode(), drogon::k403Forbidden);

    // CodeRabbit validations: reserved referenceType, unit change lock, and out-of-range uint64
    auto reservedRef = svc->adjustStock(
        invMgr, {cheeseRes.data->ingredientId, "ADJUSTMENT", "1.000", std::nullopt,
                 "ORDER_CANCEL", 99, "spoofed"});
    EXPECT_FALSE(reservedRef.ok);
    EXPECT_EQ(reservedRef.errorCode,
              restaurant::services::InventoryErrorCode::ValidationError);

    auto unitChangeBlocked = svc->updateIngredient(
        invMgr, cheeseRes.data->ingredientId,
        {std::nullopt, std::nullopt, false, "g", std::nullopt, std::nullopt});
    EXPECT_FALSE(unitChangeBlocked.ok);
    EXPECT_EQ(unitChangeBlocked.errorCode,
              restaurant::services::InventoryErrorCode::Conflict);

    Json::Value hugeJson;
    hugeJson["ingredientId"] = Json::UInt64{9223372036854775808ULL};
    hugeJson["transactionType"] = "PURCHASE";
    hugeJson["quantity"] = "1.000";
    auto hugeBody = drogon::HttpRequest::newHttpJsonRequest(hugeJson);
    hugeBody->addHeader("Authorization", "Bearer " + mgrJwt);
    auto respHuge = dispatchSync([&](auto cb) {
        ctrl.adjustStock(hugeBody, std::move(cb));
    });
    EXPECT_EQ(respHuge->getStatusCode(), drogon::k404NotFound);
}

}  // namespace
