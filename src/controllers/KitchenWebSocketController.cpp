#include "controllers/KitchenWebSocketController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <json/json.h>

#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> KitchenWebSocketController::tenantMiddleware_{nullptr};
std::shared_ptr<services::KitchenService> KitchenWebSocketController::kitchenService_{nullptr};
std::shared_ptr<services::KitchenEventHub> KitchenWebSocketController::eventHub_{nullptr};

namespace {

struct WsClientState {
    middleware::TenantContext context;
};

Json::Value buildSnapshotPayload(const std::string& type,
                                 std::uint64_t restaurantId,
                                 const std::vector<models::KitchenTicketRecord>& tickets) {
    Json::Value root;
    root["type"] = type;
    root["restaurantId"] = static_cast<Json::UInt64>(restaurantId);
    Json::Value arr(Json::arrayValue);
    for (const auto& t : tickets) {
        arr.append(services::KitchenEventHub::ticketToJson(t));
    }
    root["tickets"] = std::move(arr);
    return root;
}

void rejectAndClose(const drogon::WebSocketConnectionPtr& conn,
                    const std::string& code,
                    const std::string& message) {
    Json::Value err;
    err["type"] = "ERROR";
    err["error"]["code"] = code;
    err["error"]["message"] = message;
    try {
        conn->send(services::KitchenEventHub::serializeCompactJson(err));
        conn->shutdown(drogon::CloseCode::kViolation, message);
    } catch (...) {
        conn->forceClose();
    }
}

}  // namespace

void KitchenWebSocketController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::KitchenService> kitchenService,
    std::shared_ptr<services::KitchenEventHub> eventHub) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    kitchenService_ = std::move(kitchenService);
    eventHub_ = std::move(eventHub);
}

void KitchenWebSocketController::handleNewConnection(
    const drogon::HttpRequestPtr& req,
    const drogon::WebSocketConnectionPtr& wsConnPtr) {
    if (!tenantMiddleware_ || !kitchenService_ || !eventHub_) {
        rejectAndClose(wsConnPtr, "SERVER_MISCONFIGURED",
                       "Kitchen WebSocket dependencies are not initialized");
        return;
    }

    const auto auth = tenantMiddleware_->resolve(req, std::nullopt, true);
    if (!auth.ok || !auth.context.has_value()) {
        rejectAndClose(wsConnPtr, "UNAUTHORIZED",
                       "Valid Bearer token (or ?token=) and active restaurant membership required");
        return;
    }
    const auto& ctx = *auth.context;

    if (!ctx.hasPermission(std::string(rbac::Permissions::kKitchenRead))) {
        rejectAndClose(wsConnPtr, "FORBIDDEN", "Missing required permission: kitchen.read");
        return;
    }

    auto state = std::make_shared<WsClientState>();
    state->context = ctx;
    wsConnPtr->setContext(state);

    eventHub_->subscribe(ctx.restaurantId, wsConnPtr);

    try {
        const auto res = kitchenService_->listTickets(ctx, std::nullopt, true);
        if (res.ok && res.data.has_value()) {
            const auto snap = buildSnapshotPayload("CONNECTED", ctx.restaurantId, *res.data);
            wsConnPtr->send(services::KitchenEventHub::serializeCompactJson(snap));
        } else {
            const auto snap = buildSnapshotPayload("CONNECTED", ctx.restaurantId, {});
            wsConnPtr->send(services::KitchenEventHub::serializeCompactJson(snap));
        }
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "KitchenWebSocketController",
            std::string("handleNewConnection snapshot error: ") + ex.what());
    }
}

void KitchenWebSocketController::handleNewMessage(
    const drogon::WebSocketConnectionPtr& wsConnPtr,
    std::string&& message,
    const drogon::WebSocketMessageType& type) {
    if (type == drogon::WebSocketMessageType::Close ||
        type == drogon::WebSocketMessageType::Pong ||
        type == drogon::WebSocketMessageType::Ping ||
        type == drogon::WebSocketMessageType::Binary) {
        return;
    }

    const auto state = wsConnPtr->getContext<WsClientState>();
    if (!state || !kitchenService_) {
        rejectAndClose(wsConnPtr, "UNAUTHORIZED", "Unauthenticated WebSocket connection");
        return;
    }

    Json::Value reqJson;
    Json::CharReaderBuilder rbuilder;
    std::string errs;
    std::istringstream iss(message);
    if (!Json::parseFromStream(rbuilder, iss, &reqJson, &errs) || !reqJson.isObject()) {
        Json::Value err;
        err["type"] = "ERROR";
        err["error"]["code"] = "INVALID_JSON";
        err["error"]["message"] = "Expected JSON object message";
        wsConnPtr->send(services::KitchenEventHub::serializeCompactJson(err));
        return;
    }

    const std::string action =
        reqJson.isMember("action") && reqJson["action"].isString()
            ? reqJson["action"].asString()
            : "";

    if (action == "PING") {
        Json::Value pong;
        pong["type"] = "PONG";
        pong["restaurantId"] = static_cast<Json::UInt64>(state->context.restaurantId);
        wsConnPtr->send(services::KitchenEventHub::serializeCompactJson(pong));
        return;
    }

    if (action == "SYNC") {
        try {
            const auto res = kitchenService_->listTickets(state->context, std::nullopt, true);
            if (res.ok && res.data.has_value()) {
                const auto snap = buildSnapshotPayload(
                    "SYNC_SNAPSHOT", state->context.restaurantId, *res.data);
                wsConnPtr->send(services::KitchenEventHub::serializeCompactJson(snap));
            }
        } catch (const std::exception& ex) {
            utils::Logger::instance().error(
                "KitchenWebSocketController",
                std::string("SYNC error: ") + ex.what());
        }
        return;
    }

    Json::Value err;
    err["type"] = "ERROR";
    err["error"]["code"] = "UNKNOWN_ACTION";
    err["error"]["message"] = "Supported actions: PING, SYNC";
    wsConnPtr->send(services::KitchenEventHub::serializeCompactJson(err));
}

void KitchenWebSocketController::handleConnectionClosed(
    const drogon::WebSocketConnectionPtr& wsConnPtr) {
    if (!eventHub_) {
        return;
    }
    const auto state = wsConnPtr->getContext<WsClientState>();
    if (state) {
        eventHub_->unsubscribe(state->context.restaurantId, wsConnPtr);
    }
}

}  // namespace restaurant::controllers
