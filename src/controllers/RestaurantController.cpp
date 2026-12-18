#include "controllers/RestaurantController.h"

#include "utils/Logger.h"

#include <exception>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> RestaurantController::tenantMiddleware_{nullptr};
std::shared_ptr<repositories::ITenantRepository> RestaurantController::tenantRepo_{nullptr};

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

Json::Value summaryToJson(const models::RestaurantSummary& r,
                          const middleware::TenantContext& ctx) {
    Json::Value body;
    body["restaurant"]["restaurantId"] = static_cast<Json::UInt64>(r.restaurantId);
    body["restaurant"]["restaurantName"] = r.restaurantName;
    body["restaurant"]["slug"] = r.slug;
    body["restaurant"]["restaurantType"] = r.restaurantType;
    body["restaurant"]["timezone"] = r.timezone;
    body["restaurant"]["currency"] = r.currency;
    body["restaurant"]["status"] = r.status;
    body["restaurant"]["plan"]["code"] = r.planCode;
    body["restaurant"]["plan"]["name"] = r.planName;
    body["restaurant"]["plan"]["subscriptionStatus"] = r.subscriptionStatus;
    body["restaurant"]["plan"]["maxEmployees"] = static_cast<Json::UInt>(r.maxEmployees);
    body["restaurant"]["plan"]["maxTables"] = static_cast<Json::UInt>(r.maxTables);
    body["restaurant"]["plan"]["maxMenuItems"] = static_cast<Json::UInt>(r.maxMenuItems);

    body["tenantContext"]["restaurantId"] = static_cast<Json::UInt64>(ctx.restaurantId);
    body["tenantContext"]["memberId"] = static_cast<Json::UInt64>(ctx.memberId);
    body["tenantContext"]["role"] = ctx.role;

    Json::Value perms(Json::arrayValue);
    for (const auto& p : ctx.permissions) {
        perms.append(p);
    }
    body["tenantContext"]["permissions"] = std::move(perms);
    return body;
}

}  // namespace

void RestaurantController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<repositories::ITenantRepository> tenantRepo) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    tenantRepo_ = std::move(tenantRepo);
}

void RestaurantController::respondWithContext(
    const middleware::TenantAuthOutcome& auth,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto restOpt = tenantRepo_->findRestaurantByContext(*auth.context);
        if (!restOpt.has_value()) {
            callback(jsonError(drogon::k404NotFound, "RESTAURANT_NOT_FOUND",
                               "Restaurant workspace was not found"));
            return;
        }
        auto resp = drogon::HttpResponse::newHttpJsonResponse(
            summaryToJson(*restOpt, *auth.context));
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "RestaurantController",
            std::string("Failed to query tenant restaurant: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load restaurant workspace"));
    }
}

void RestaurantController::getCurrent(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !tenantRepo_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Tenant service is not configured"));
        return;
    }
    respondWithContext(tenantMiddleware_->resolve(req), std::move(callback));
}

void RestaurantController::getById(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    if (!tenantMiddleware_ || !tenantRepo_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Tenant service is not configured"));
        return;
    }
    respondWithContext(tenantMiddleware_->resolve(req, restaurantId), std::move(callback));
}

}  // namespace restaurant::controllers
