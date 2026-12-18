#include "controllers/WaiterController.h"

#include "dto/JsonSerializers.h"
#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> WaiterController::tenantMiddleware_{nullptr};
std::shared_ptr<services::WaiterService> WaiterController::waiterService_{nullptr};
std::shared_ptr<middleware::RateLimiter> WaiterController::rateLimiter_{nullptr};

namespace {

drogon::HttpResponsePtr jsonError(drogon::HttpStatusCode statusCode,
                                  const std::string& code,
                                  const std::string& message) {
    Json::Value body;
    body["error"]["code"] = code;
    body["error"]["message"] = message;
    auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
    resp->setStatusCode(statusCode);
    return resp;
}

drogon::HttpResponsePtr mapWaiterError(services::WaiterErrorCode code,
                                       const std::string& message) {
    using services::WaiterErrorCode;
    switch (code) {
        case WaiterErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case WaiterErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case WaiterErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "WAITER_RESOURCE_NOT_FOUND", message);
        case WaiterErrorCode::InvalidTransition:
            return jsonError(drogon::k409Conflict, "INVALID_ORDER_TRANSITION", message);
        case WaiterErrorCode::Conflict:
            return jsonError(drogon::k409Conflict, "WAITER_CONFLICT", message);
        case WaiterErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected waiter error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected waiter error");
}

}  // namespace

void WaiterController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::WaiterService> waiterService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    waiterService_ = std::move(waiterService);
    rateLimiter_ = std::move(rateLimiter);
}

void WaiterController::getDashboard(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !waiterService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Waiter controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto res = waiterService_->getDashboard(*auth.context);
        if (!res.ok || !res.data.has_value()) {
            callback(mapWaiterError(res.errorCode, res.message));
            return;
        }
        Json::Value out = services::WaiterService::dashboardToJson(*res.data);
        out["restaurantId"] = static_cast<Json::UInt64>(auth.context->restaurantId);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("WaiterController",
                                        std::string("getDashboard error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to load waiter dashboard"));
    }
}

void WaiterController::listTables(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !waiterService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Waiter controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto res = waiterService_->listTables(*auth.context);
        if (!res.ok || !res.data.has_value()) {
            callback(mapWaiterError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["tables"] = Json::Value(Json::arrayValue);
        for (const auto& t : *res.data) {
            out["tables"].append(services::WaiterService::tableSummaryToJson(t));
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("WaiterController",
                                        std::string("listTables error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to list waiter tables"));
    }
}

void WaiterController::updateTableStatus(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !waiterService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Waiter controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "tableId must be a positive integer"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }
    if (!json->isMember("status") || !(*json)["status"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "Field 'status' must be a string"));
        return;
    }

    try {
        const auto res = waiterService_->updateTableStatus(
            *auth.context, *parsedId, (*json)["status"].asString());
        if (!res.ok || !res.data.has_value()) {
            callback(mapWaiterError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["table"] = dto::tableToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("WaiterController",
                                        std::string("updateTableStatus error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to update table status"));
    }
}

void WaiterController::listOrders(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !waiterService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Waiter controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::optional<std::string> statusFilter;
    const std::string rawStatus = req->getParameter("status");
    if (!rawStatus.empty()) {
        statusFilter = rawStatus;
    }

    std::optional<std::uint64_t> tableIdFilter;
    const std::string rawTableId = req->getParameter("tableId");
    if (!rawTableId.empty()) {
        tableIdFilter = middleware::TenantMiddleware::parsePositiveId(rawTableId);
        if (!tableIdFilter.has_value()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "tableId query parameter must be a positive integer"));
            return;
        }
    }

    bool activeOnly = true;
    const std::string rawActive = req->getParameter("active");
    if (rawActive == "false" || rawActive == "0") {
        activeOnly = false;
    }

    try {
        const auto res = waiterService_->listOrders(
            *auth.context, statusFilter, tableIdFilter, activeOnly);
        if (!res.ok || !res.data.has_value()) {
            callback(mapWaiterError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["orders"] = Json::Value(Json::arrayValue);
        for (const auto& o : *res.data) {
            out["orders"].append(dto::orderToJson(o));
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("WaiterController",
                                        std::string("listOrders error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to list waiter orders"));
    }
}

void WaiterController::listReadyOrders(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !waiterService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Waiter controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto res = waiterService_->listReadyOrders(*auth.context);
        if (!res.ok || !res.data.has_value()) {
            callback(mapWaiterError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["orders"] = Json::Value(Json::arrayValue);
        for (const auto& o : *res.data) {
            out["orders"].append(dto::orderToJson(o));
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("WaiterController",
                                        std::string("listReadyOrders error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to list ready orders"));
    }
}

void WaiterController::markOrderServed(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string orderId) const {
    if (!tenantMiddleware_ || !waiterService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Waiter controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersServe);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(orderId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "orderId must be a positive integer"));
        return;
    }

    std::optional<std::string> reason;
    const auto json = req->getJsonObject();
    if (json) {
        if (!json->isObject()) {
            callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                               "Request body must be a JSON object"));
            return;
        }
        if (json->isMember("reason") && !(*json)["reason"].isNull()) {
            if (!(*json)["reason"].isString()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Field 'reason' must be a string"));
                return;
            }
            reason = (*json)["reason"].asString();
        }
    }

    try {
        const auto res = waiterService_->markOrderServed(*auth.context, *parsedId, reason);
        if (!res.ok || !res.data.has_value()) {
            callback(mapWaiterError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["order"] = dto::orderToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("WaiterController",
                                        std::string("markOrderServed error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to mark order served"));
    }
}

}  // namespace restaurant::controllers
