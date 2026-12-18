#pragma once

#include "middleware/TenantMiddleware.h"
#include "services/RestaurantService.h"

#include <drogon/HttpController.h>

#include <memory>
#include <optional>
#include <string>

namespace restaurant::controllers {

/**
 * Tenant-scoped restaurant profile and settings endpoints.
 */
class RestaurantController final : public drogon::HttpController<RestaurantController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(RestaurantController::getCurrent, "/api/v1/restaurants/current", drogon::Get);
    ADD_METHOD_TO(RestaurantController::updateCurrent, "/api/v1/restaurants/current", drogon::Patch);
    ADD_METHOD_TO(RestaurantController::getCurrentSettings, "/api/v1/restaurants/current/settings", drogon::Get);
    ADD_METHOD_TO(RestaurantController::putCurrentSettings, "/api/v1/restaurants/current/settings", drogon::Put);
    ADD_METHOD_TO(RestaurantController::patchCurrentSettings, "/api/v1/restaurants/current/settings", drogon::Patch);

    ADD_METHOD_TO(RestaurantController::getById, "/api/v1/restaurants/{restaurantId}", drogon::Get);
    ADD_METHOD_TO(RestaurantController::updateById, "/api/v1/restaurants/{restaurantId}", drogon::Patch);
    ADD_METHOD_TO(RestaurantController::getSettingsById, "/api/v1/restaurants/{restaurantId}/settings", drogon::Get);
    ADD_METHOD_TO(RestaurantController::putSettingsById, "/api/v1/restaurants/{restaurantId}/settings", drogon::Put);
    ADD_METHOD_TO(RestaurantController::patchSettingsById, "/api/v1/restaurants/{restaurantId}/settings", drogon::Patch);
    METHOD_LIST_END

    void getCurrent(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updateCurrent(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getCurrentSettings(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void putCurrentSettings(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void patchCurrentSettings(const drogon::HttpRequestPtr& req,
                              std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    void getById(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string restaurantId) const;
    void updateById(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string restaurantId) const;
    void getSettingsById(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                         std::string restaurantId) const;
    void putSettingsById(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                         std::string restaurantId) const;
    void patchSettingsById(const drogon::HttpRequestPtr& req,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                           std::string restaurantId) const;

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::RestaurantService> restaurantService);

private:
    void handleGetProfile(const drogon::HttpRequestPtr& req,
                          const std::optional<std::string>& rawRestId,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void handleUpdateProfile(const drogon::HttpRequestPtr& req,
                             const std::optional<std::string>& rawRestId,
                             std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void handleGetSettings(const drogon::HttpRequestPtr& req,
                           const std::optional<std::string>& rawRestId,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void handleUpdateSettings(const drogon::HttpRequestPtr& req,
                              const std::optional<std::string>& rawRestId,
                              bool replaceAll,
                              std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::RestaurantService> restaurantService_;
};

}  // namespace restaurant::controllers
