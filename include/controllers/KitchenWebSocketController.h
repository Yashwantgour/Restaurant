#pragma once

#include "middleware/TenantMiddleware.h"
#include "services/KitchenEventHub.h"
#include "services/KitchenService.h"

#include <drogon/WebSocketController.h>

#include <memory>
#include <string>

namespace restaurant::controllers {

class KitchenWebSocketController final
    : public drogon::WebSocketController<KitchenWebSocketController> {
public:
    WS_PATH_LIST_BEGIN
    WS_PATH_ADD("/ws/kitchen");
    WS_PATH_ADD("/api/v1/ws/kitchen");
    WS_PATH_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::KitchenService> kitchenService,
                                std::shared_ptr<services::KitchenEventHub> eventHub);

    void handleNewMessage(const drogon::WebSocketConnectionPtr& wsConnPtr,
                          std::string&& message,
                          const drogon::WebSocketMessageType& type) override;

    void handleNewConnection(const drogon::HttpRequestPtr& req,
                             const drogon::WebSocketConnectionPtr& wsConnPtr) override;

    void handleConnectionClosed(const drogon::WebSocketConnectionPtr& wsConnPtr) override;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::KitchenService> kitchenService_;
    static std::shared_ptr<services::KitchenEventHub> eventHub_;
};

}  // namespace restaurant::controllers
