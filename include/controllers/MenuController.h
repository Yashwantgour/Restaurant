#pragma once

#include "middleware/TenantMiddleware.h"
#include "services/MenuService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class MenuController final : public drogon::HttpController<MenuController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(MenuController::getFullMenu, "/api/v1/menu", drogon::Get);
    ADD_METHOD_TO(MenuController::listCategories, "/api/v1/menu/categories", drogon::Get);
    ADD_METHOD_TO(MenuController::createCategory, "/api/v1/menu/categories", drogon::Post);
    ADD_METHOD_TO(MenuController::updateCategory, "/api/v1/menu/categories/{categoryId}",
                  drogon::Patch);
    ADD_METHOD_TO(MenuController::deleteCategory, "/api/v1/menu/categories/{categoryId}",
                  drogon::Delete);

    ADD_METHOD_TO(MenuController::listItems, "/api/v1/menu/items", drogon::Get);
    ADD_METHOD_TO(MenuController::createItem, "/api/v1/menu/items", drogon::Post);
    ADD_METHOD_TO(MenuController::getItem, "/api/v1/menu/items/{itemId}", drogon::Get);
    ADD_METHOD_TO(MenuController::updateItem, "/api/v1/menu/items/{itemId}", drogon::Patch);
    ADD_METHOD_TO(MenuController::updateAvailability, "/api/v1/menu/items/{itemId}/availability",
                  drogon::Patch);
    ADD_METHOD_TO(MenuController::deleteItem, "/api/v1/menu/items/{itemId}", drogon::Delete);

    ADD_METHOD_TO(MenuController::createVariant, "/api/v1/menu/items/{itemId}/variants",
                  drogon::Post);
    ADD_METHOD_TO(MenuController::updateVariant,
                  "/api/v1/menu/items/{itemId}/variants/{variantId}", drogon::Patch);
    ADD_METHOD_TO(MenuController::deleteVariant,
                  "/api/v1/menu/items/{itemId}/variants/{variantId}", drogon::Delete);

    ADD_METHOD_TO(MenuController::listAddOns, "/api/v1/menu/addons", drogon::Get);
    ADD_METHOD_TO(MenuController::createAddOn, "/api/v1/menu/addons", drogon::Post);
    ADD_METHOD_TO(MenuController::updateAddOn, "/api/v1/menu/addons/{addonId}", drogon::Patch);
    ADD_METHOD_TO(MenuController::deleteAddOn, "/api/v1/menu/addons/{addonId}", drogon::Delete);

    ADD_METHOD_TO(MenuController::attachAddOn, "/api/v1/menu/items/{itemId}/addons/{addonId}",
                  drogon::Post);
    ADD_METHOD_TO(MenuController::detachAddOn, "/api/v1/menu/items/{itemId}/addons/{addonId}",
                  drogon::Delete);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::MenuService> menuService);

    void getFullMenu(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listCategories(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createCategory(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updateCategory(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                        std::string categoryId) const;
    void deleteCategory(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                        std::string categoryId) const;

    void listItems(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createItem(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getItem(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string itemId) const;
    void updateItem(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string itemId) const;
    void updateAvailability(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                            std::string itemId) const;
    void deleteItem(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string itemId) const;

    void createVariant(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                       std::string itemId) const;
    void updateVariant(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                       std::string itemId,
                       std::string variantId) const;
    void deleteVariant(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                       std::string itemId,
                       std::string variantId) const;

    void listAddOns(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createAddOn(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updateAddOn(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string addonId) const;
    void deleteAddOn(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string addonId) const;
    void attachAddOn(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string itemId,
                     std::string addonId) const;
    void detachAddOn(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string itemId,
                     std::string addonId) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::MenuService> menuService_;
};

}  // namespace restaurant::controllers
