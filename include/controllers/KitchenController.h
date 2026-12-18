#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/KitchenService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class KitchenController final : public drogon::HttpController<KitchenController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(KitchenController::listTickets, "/api/v1/kitchen/tickets", drogon::Get);
    ADD_METHOD_TO(KitchenController::listTickets, "/api/v1/kitchen/orders", drogon::Get);
    ADD_METHOD_TO(KitchenController::getTicket, "/api/v1/kitchen/tickets/{ticketId}", drogon::Get);
    ADD_METHOD_TO(KitchenController::startTicket, "/api/v1/kitchen/tickets/{ticketId}/start",
                  drogon::Post);
    ADD_METHOD_TO(KitchenController::readyTicket, "/api/v1/kitchen/tickets/{ticketId}/ready",
                  drogon::Post);
    ADD_METHOD_TO(KitchenController::updateTicketStatus,
                  "/api/v1/kitchen/tickets/{ticketId}/status", drogon::Patch);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::KitchenService> kitchenService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void listTickets(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getTicket(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   std::string ticketId) const;
    void startTicket(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string ticketId) const;
    void readyTicket(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string ticketId) const;
    void updateTicketStatus(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                            std::string ticketId) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::KitchenService> kitchenService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
