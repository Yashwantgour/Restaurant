#include "controllers/KitchenController.h"

#include "middleware/Rbac.h"
#include "services/KitchenEventHub.h"
#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> KitchenController::tenantMiddleware_{nullptr};
std::shared_ptr<services::KitchenService> KitchenController::kitchenService_{nullptr};
std::shared_ptr<middleware::RateLimiter> KitchenController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapKitchenError(services::KitchenErrorCode code,
                                        const std::string& message) {
    using services::KitchenErrorCode;
    switch (code) {
        case KitchenErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case KitchenErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case KitchenErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "KITCHEN_TICKET_NOT_FOUND", message);
        case KitchenErrorCode::InvalidTransition:
            return jsonError(drogon::k409Conflict, "INVALID_TICKET_TRANSITION", message);
        case KitchenErrorCode::InsufficientStock:
            return jsonError(drogon::k409Conflict, "INSUFFICIENT_STOCK", message);
        case KitchenErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected kitchen error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected kitchen error");
}

bool parsePositiveUInt64(const std::string& raw, std::uint64_t& out) {
    if (raw.empty() || raw.size() > 19) {
        return false;
    }
    for (unsigned char ch : raw) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    try {
        out = std::stoull(raw);
    } catch (...) {
        return false;
    }
    return out > 0;
}

bool readOptionalReason(const drogon::HttpRequestPtr& req,
                        std::optional<std::string>& reason,
                        drogon::HttpResponsePtr& errorOut) {
    const auto json = req->getJsonObject();
    if (!json) {
        return true;
    }
    if (!json->isObject()) {
        errorOut = jsonError(drogon::k400BadRequest, "INVALID_JSON",
                             "Request body must be a JSON object");
        return false;
    }
    if (!json->isMember("reason") || (*json)["reason"].isNull()) {
        return true;
    }
    if (!(*json)["reason"].isString()) {
        errorOut = jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                             "Field 'reason' must be a string");
        return false;
    }
    reason = (*json)["reason"].asString();
    return true;
}

}  // namespace

void KitchenController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::KitchenService> kitchenService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    kitchenService_ = std::move(kitchenService);
    rateLimiter_ = std::move(rateLimiter);
}

void KitchenController::listTickets(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !kitchenService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Kitchen controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kKitchenRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::optional<std::string> statusFilter;
    const std::string rawStatus = req->getParameter("status");
    if (!rawStatus.empty()) {
        statusFilter = rawStatus;
    }

    bool activeOnly = true;
    const std::string rawActive = req->getParameter("active");
    if (rawActive == "false" || rawActive == "0") {
        activeOnly = false;
    }

    try {
        const auto res = kitchenService_->listTickets(*auth.context, statusFilter, activeOnly);
        if (!res.ok || !res.data.has_value()) {
            callback(mapKitchenError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["tickets"] = Json::Value(Json::arrayValue);
        for (const auto& t : *res.data) {
            out["tickets"].append(services::KitchenEventHub::ticketToJson(t));
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("KitchenController",
                                        std::string("listTickets error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to list kitchen tickets"));
    }
}

void KitchenController::getTicket(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string ticketId) const {
    if (!tenantMiddleware_ || !kitchenService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Kitchen controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kKitchenRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(ticketId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "ticketId must be a positive integer"));
        return;
    }

    try {
        const auto res = kitchenService_->getTicket(*auth.context, parsedId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapKitchenError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["ticket"] = services::KitchenEventHub::ticketToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("KitchenController",
                                        std::string("getTicket error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to fetch kitchen ticket"));
    }
}

void KitchenController::startTicket(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string ticketId) const {
    if (!tenantMiddleware_ || !kitchenService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Kitchen controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kKitchenUpdate);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(ticketId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "ticketId must be a positive integer"));
        return;
    }

    std::optional<std::string> reason;
    drogon::HttpResponsePtr parseErr;
    if (!readOptionalReason(req, reason, parseErr)) {
        callback(parseErr);
        return;
    }

    try {
        const auto res = kitchenService_->startTicket(*auth.context, parsedId, reason);
        if (!res.ok || !res.data.has_value()) {
            callback(mapKitchenError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["ticket"] = services::KitchenEventHub::ticketToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("KitchenController",
                                        std::string("startTicket error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to start kitchen ticket"));
    }
}

void KitchenController::readyTicket(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string ticketId) const {
    if (!tenantMiddleware_ || !kitchenService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Kitchen controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kKitchenUpdate);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(ticketId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "ticketId must be a positive integer"));
        return;
    }

    std::optional<std::string> reason;
    drogon::HttpResponsePtr parseErr;
    if (!readOptionalReason(req, reason, parseErr)) {
        callback(parseErr);
        return;
    }

    try {
        const auto res = kitchenService_->readyTicket(*auth.context, parsedId, reason);
        if (!res.ok || !res.data.has_value()) {
            callback(mapKitchenError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["ticket"] = services::KitchenEventHub::ticketToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("KitchenController",
                                        std::string("readyTicket error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to mark kitchen ticket ready"));
    }
}

void KitchenController::updateTicketStatus(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string ticketId) const {
    if (!tenantMiddleware_ || !kitchenService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Kitchen controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requireAnyPermission(
        tenantMiddleware_, req,
        {rbac::Permissions::kKitchenUpdate, rbac::Permissions::kOrdersCancel});
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(ticketId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "ticketId must be a positive integer"));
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

    std::optional<std::string> reason;
    if (json->isMember("reason") && !(*json)["reason"].isNull()) {
        if (!(*json)["reason"].isString()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'reason' must be a string"));
            return;
        }
        reason = (*json)["reason"].asString();
    }

    try {
        const auto res = kitchenService_->updateTicketStatus(
            *auth.context, parsedId, (*json)["status"].asString(), reason);
        if (!res.ok || !res.data.has_value()) {
            callback(mapKitchenError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["ticket"] = services::KitchenEventHub::ticketToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("KitchenController",
                                        std::string("updateTicketStatus error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to update kitchen ticket status"));
    }
}

}  // namespace restaurant::controllers
