#pragma once

#include "middleware/RateLimiter.h"
#include "services/PublicOrderService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class PublicOrderController final : public drogon::HttpController<PublicOrderController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(PublicOrderController::getMenu,
                  "/api/v1/public/restaurants/{slug}/menu", drogon::Get);
    ADD_METHOD_TO(PublicOrderController::openTableSession,
                  "/api/v1/public/restaurants/{slug}/table-session", drogon::Post);
    ADD_METHOD_TO(PublicOrderController::placeOrder,
                  "/api/v1/public/restaurants/{slug}/orders", drogon::Post);
    ADD_METHOD_TO(PublicOrderController::getOrder,
                  "/api/v1/public/restaurants/{slug}/orders/{orderId}", drogon::Get);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<services::PublicOrderService> publicOrderService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void getMenu(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string slug) const;
    void openTableSession(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                          std::string slug) const;
    void placeOrder(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string slug) const;
    void getOrder(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string slug,
                  std::string orderId) const;

private:
    static std::shared_ptr<services::PublicOrderService> publicOrderService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
