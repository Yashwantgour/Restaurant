#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/OrderService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class OrderController final : public drogon::HttpController<OrderController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(OrderController::listOrders, "/api/v1/orders", drogon::Get);
    ADD_METHOD_TO(OrderController::createOrder, "/api/v1/orders", drogon::Post);
    ADD_METHOD_TO(OrderController::getOrder, "/api/v1/orders/{orderId}", drogon::Get);
    ADD_METHOD_TO(OrderController::updateOrderStatus, "/api/v1/orders/{orderId}/status",
                  drogon::Patch);
    ADD_METHOD_TO(OrderController::cancelOrder, "/api/v1/orders/{orderId}/cancel", drogon::Post);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::OrderService> orderService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void listOrders(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createOrder(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getOrder(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string orderId) const;
    void updateOrderStatus(const drogon::HttpRequestPtr& req,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                           std::string orderId) const;
    void cancelOrder(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string orderId) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::OrderService> orderService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
