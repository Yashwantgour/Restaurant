#pragma once

#include "middleware/TenantMiddleware.h"
#include "services/KitchenEventHub.h"
#include "services/WaiterService.h"

#include <drogon/WebSocketController.h>

#include <memory>
#include <string>

namespace restaurant::controllers {

class WaiterWebSocketController final
    : public drogon::WebSocketController<WaiterWebSocketController> {
public:
    WS_PATH_LIST_BEGIN
    WS_PATH_ADD("/ws/waiter");
    WS_PATH_ADD("/api/v1/ws/waiter");
    WS_PATH_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::WaiterService> waiterService,
                                std::shared_ptr<services::KitchenEventHub> eventHub);

    void handleNewMessage(const drogon::WebSocketConnectionPtr& wsConnPtr,
                          std::string&& message,
                          const drogon::WebSocketMessageType& type) override;

    void handleNewConnection(const drogon::HttpRequestPtr& req,
                             const drogon::WebSocketConnectionPtr& wsConnPtr) override;

    void handleConnectionClosed(const drogon::WebSocketConnectionPtr& wsConnPtr) override;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::WaiterService> waiterService_;
    static std::shared_ptr<services::KitchenEventHub> eventHub_;
};

}  // namespace restaurant::controllers
