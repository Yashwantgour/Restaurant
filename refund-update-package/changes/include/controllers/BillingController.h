#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/BillingService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class BillingController final : public drogon::HttpController<BillingController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(BillingController::listBillingOrders, "/api/v1/billing/orders", drogon::Get);
    ADD_METHOD_TO(BillingController::issueInvoice,
                  "/api/v1/billing/orders/{orderId}/invoice", drogon::Post);
    ADD_METHOD_TO(BillingController::getInvoice,
                  "/api/v1/billing/orders/{orderId}/invoice", drogon::Get);
    ADD_METHOD_TO(BillingController::listPayments, "/api/v1/payments", drogon::Get);
    ADD_METHOD_TO(BillingController::createPayment, "/api/v1/payments/create", drogon::Post);
    ADD_METHOD_TO(BillingController::verifyPayment, "/api/v1/payments/verify", drogon::Post);
    ADD_METHOD_TO(BillingController::webhook, "/api/v1/payments/webhook", drogon::Post);
    ADD_METHOD_TO(BillingController::listRefundRequests, "/api/v1/billing/refund-requests", drogon::Get);
    ADD_METHOD_TO(BillingController::requestRefund, "/api/v1/payments/{paymentId}/refund-requests", drogon::Post);
    ADD_METHOD_TO(BillingController::decideRefund, "/api/v1/payments/{paymentId}/refund-requests/{requestId}/decision", drogon::Post);
    ADD_METHOD_TO(BillingController::refundPayment,
                  "/api/v1/payments/{paymentId}/refund", drogon::Post);
    ADD_METHOD_TO(BillingController::getPayment, "/api/v1/payments/{paymentId}", drogon::Get);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::BillingService> billingService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void listBillingOrders(const drogon::HttpRequestPtr& req,
                           std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void issueInvoice(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string orderId) const;
    void getInvoice(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string orderId) const;
    void listPayments(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createPayment(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void verifyPayment(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void webhook(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listRefundRequests(const drogon::HttpRequestPtr& req,
        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void requestRefund(const drogon::HttpRequestPtr& req,
        std::function<void(const drogon::HttpResponsePtr&)>&& callback,std::string paymentId) const;
    void decideRefund(const drogon::HttpRequestPtr& req,
        std::function<void(const drogon::HttpResponsePtr&)>&& callback,std::string paymentId,std::string requestId) const;
    void refundPayment(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                       std::string paymentId) const;
    void getPayment(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string paymentId) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::BillingService> billingService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
