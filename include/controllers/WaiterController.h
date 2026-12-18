#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/WaiterService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class WaiterController final : public drogon::HttpController<WaiterController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(WaiterController::getDashboard, "/api/v1/waiter/dashboard", drogon::Get);
    ADD_METHOD_TO(WaiterController::listTables, "/api/v1/waiter/tables", drogon::Get);
    ADD_METHOD_TO(WaiterController::updateTableStatus,
                  "/api/v1/waiter/tables/{tableId}/status", drogon::Patch);
    ADD_METHOD_TO(WaiterController::listOrders, "/api/v1/waiter/orders", drogon::Get);
    ADD_METHOD_TO(WaiterController::listReadyOrders, "/api/v1/waiter/orders/ready", drogon::Get);
    ADD_METHOD_TO(WaiterController::markOrderServed,
                  "/api/v1/waiter/orders/{orderId}/serve", drogon::Post);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::WaiterService> waiterService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void getDashboard(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listTables(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void updateTableStatus(const drogon::HttpRequestPtr& req,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                           std::string tableId) const;
    void listOrders(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listReadyOrders(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void markOrderServed(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                         std::string orderId) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::WaiterService> waiterService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
