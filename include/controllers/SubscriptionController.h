#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/SubscriptionService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>

namespace restaurant::controllers {

class SubscriptionController final : public drogon::HttpController<SubscriptionController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(SubscriptionController::listPlans, "/api/v1/subscription-plans", drogon::Get);
    ADD_METHOD_TO(SubscriptionController::listPlans, "/api/v1/subscriptions/plans", drogon::Get);
    ADD_METHOD_TO(SubscriptionController::getCurrent, "/api/v1/subscriptions/current", drogon::Get);
    ADD_METHOD_TO(SubscriptionController::getUsage, "/api/v1/subscriptions/usage", drogon::Get);
    ADD_METHOD_TO(SubscriptionController::upgradePlan, "/api/v1/subscriptions/upgrade",
                  drogon::Post);
    ADD_METHOD_TO(SubscriptionController::renewPlan, "/api/v1/subscriptions/renew", drogon::Post);
    ADD_METHOD_TO(SubscriptionController::cancelPlan, "/api/v1/subscriptions/cancel",
                  drogon::Post);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::SubscriptionService> subscriptionService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void listPlans(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getCurrent(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getUsage(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void upgradePlan(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void renewPlan(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void cancelPlan(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::SubscriptionService> subscriptionService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
