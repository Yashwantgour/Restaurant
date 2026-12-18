#pragma once

#include "middleware/PlatformAuthMiddleware.h"
#include "middleware/RateLimiter.h"
#include "services/PlatformAdminService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class PlatformAdminController final : public drogon::HttpController<PlatformAdminController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(PlatformAdminController::getOverview, "/api/v1/admin/overview", drogon::Get);
    ADD_METHOD_TO(PlatformAdminController::getOverview, "/api/v1/platform/overview", drogon::Get);
    ADD_METHOD_TO(PlatformAdminController::listRestaurants, "/api/v1/admin/restaurants",
                  drogon::Get);
    ADD_METHOD_TO(PlatformAdminController::listRestaurants, "/api/v1/platform/restaurants",
                  drogon::Get);
    ADD_METHOD_TO(PlatformAdminController::getRestaurantDetail,
                  "/api/v1/admin/restaurants/{restaurantId}", drogon::Get);
    ADD_METHOD_TO(PlatformAdminController::getRestaurantDetail,
                  "/api/v1/platform/restaurants/{restaurantId}", drogon::Get);
    ADD_METHOD_TO(PlatformAdminController::updateRestaurantStatus,
                  "/api/v1/admin/restaurants/{restaurantId}/status", drogon::Patch);
    ADD_METHOD_TO(PlatformAdminController::updateRestaurantStatus,
                  "/api/v1/platform/restaurants/{restaurantId}/status", drogon::Patch);
    ADD_METHOD_TO(PlatformAdminController::listPlans, "/api/v1/platform/plans", drogon::Get);
    ADD_METHOD_TO(PlatformAdminController::createPlan, "/api/v1/platform/plans", drogon::Post);
    ADD_METHOD_TO(PlatformAdminController::updatePlan, "/api/v1/platform/plans/{planId}",
                  drogon::Patch);
    ADD_METHOD_TO(PlatformAdminController::listAuditLogs, "/api/v1/platform/audit-logs",
                  drogon::Get);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::PlatformAuthMiddleware> platformAuth,
                                std::shared_ptr<services::PlatformAdminService> adminService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void getOverview(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listRestaurants(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getRestaurantDetail(const drogon::HttpRequestPtr& req,
                             std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                             std::string restaurantId) const;
    void updateRestaurantStatus(const drogon::HttpRequestPtr& req,
                                std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                                std::string restaurantId) const;
    void listPlans(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createPlan(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updatePlan(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string planId) const;
    void listAuditLogs(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

private:
    static std::shared_ptr<middleware::PlatformAuthMiddleware> platformAuth_;
    static std::shared_ptr<services::PlatformAdminService> adminService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
