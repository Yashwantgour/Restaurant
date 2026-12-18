#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/InventoryService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class InventoryController final : public drogon::HttpController<InventoryController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(InventoryController::getOverview, "/api/v1/inventory", drogon::Get);
    ADD_METHOD_TO(InventoryController::updateSettings, "/api/v1/inventory/settings", drogon::Patch);
    ADD_METHOD_TO(InventoryController::listIngredients, "/api/v1/inventory/ingredients",
                  drogon::Get);
    ADD_METHOD_TO(InventoryController::createIngredient, "/api/v1/inventory/ingredients",
                  drogon::Post);
    ADD_METHOD_TO(InventoryController::updateIngredient,
                  "/api/v1/inventory/ingredients/{ingredientId}", drogon::Patch);
    ADD_METHOD_TO(InventoryController::listLowStock, "/api/v1/inventory/low-stock", drogon::Get);
    ADD_METHOD_TO(InventoryController::listTransactions, "/api/v1/inventory/transactions",
                  drogon::Get);
    ADD_METHOD_TO(InventoryController::adjustStock, "/api/v1/inventory/transactions",
                  drogon::Post);
    ADD_METHOD_TO(InventoryController::upsertRecipe, "/api/v1/inventory/recipes", drogon::Post);
    ADD_METHOD_TO(InventoryController::getRecipe, "/api/v1/inventory/recipes/{menuItemId}",
                  drogon::Get);
    ADD_METHOD_TO(InventoryController::replaceRecipe, "/api/v1/inventory/recipes/{menuItemId}",
                  drogon::Put);
    ADD_METHOD_TO(InventoryController::deleteRecipeIngredient,
                  "/api/v1/inventory/recipes/{menuItemId}/{ingredientId}", drogon::Delete);
    ADD_METHOD_TO(InventoryController::listSuppliers, "/api/v1/inventory/suppliers", drogon::Get);
    ADD_METHOD_TO(InventoryController::createSupplier, "/api/v1/inventory/suppliers",
                  drogon::Post);
    ADD_METHOD_TO(InventoryController::updateSupplier,
                  "/api/v1/inventory/suppliers/{supplierId}", drogon::Patch);
    ADD_METHOD_TO(InventoryController::listPurchaseOrders, "/api/v1/inventory/purchase-orders",
                  drogon::Get);
    ADD_METHOD_TO(InventoryController::createPurchaseOrder, "/api/v1/inventory/purchase-orders",
                  drogon::Post);
    ADD_METHOD_TO(InventoryController::receivePurchaseOrder,
                  "/api/v1/inventory/purchase-orders/{poId}/receive", drogon::Post);
    ADD_METHOD_TO(InventoryController::cancelPurchaseOrder,
                  "/api/v1/inventory/purchase-orders/{poId}/cancel", drogon::Post);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::InventoryService> inventoryService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void getOverview(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updateSettings(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listIngredients(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createIngredient(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updateIngredient(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                          std::string ingredientId) const;
    void listLowStock(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listTransactions(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void adjustStock(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void upsertRecipe(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getRecipe(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string menuItemId) const;
    void replaceRecipe(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                       std::string menuItemId) const;
    void deleteRecipeIngredient(const drogon::HttpRequestPtr& req,
                                std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                                std::string menuItemId,
                                std::string ingredientId) const;
    void listSuppliers(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createSupplier(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updateSupplier(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                        std::string supplierId) const;
    void listPurchaseOrders(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createPurchaseOrder(const drogon::HttpRequestPtr& req,
                             std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void receivePurchaseOrder(const drogon::HttpRequestPtr& req,
                              std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                              std::string poId) const;
    void cancelPurchaseOrder(const drogon::HttpRequestPtr& req,
                             std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                             std::string poId) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::InventoryService> inventoryService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
