#include "controllers/SubscriptionController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> SubscriptionController::tenantMiddleware_{nullptr};
std::shared_ptr<services::SubscriptionService> SubscriptionController::subscriptionService_{nullptr};
std::shared_ptr<middleware::RateLimiter> SubscriptionController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapSubError(services::SubscriptionErrorCode code,
                                    const std::string& message) {
    switch (code) {
        case services::SubscriptionErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case services::SubscriptionErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case services::SubscriptionErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "SUBSCRIPTION_NOT_FOUND", message);
        case services::SubscriptionErrorCode::Conflict:
            return jsonError(drogon::k409Conflict, "SUBSCRIPTION_CONFLICT", message);
        case services::SubscriptionErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected subscription error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                     "Unexpected subscription error");
}

Json::Value featuresToJson(const std::map<std::string, bool>& features) {
    Json::Value j(Json::objectValue);
    for (const auto& [k, v] : features) {
        j[k] = v;
    }
    return j;
}

Json::Value planToJson(const models::SubscriptionPlanRecord& p) {
    Json::Value j;
    j["planId"] = static_cast<Json::UInt64>(p.planId);
    j["planCode"] = p.planCode;
    j["planName"] = p.planName;
    j["price"] = p.price;
    j["billingCycle"] = p.billingCycle;
    j["limits"]["maxEmployees"] = p.maxEmployees;
    j["limits"]["maxTables"] = p.maxTables;
    j["limits"]["maxMenuItems"] = p.maxMenuItems;
    j["features"] = featuresToJson(p.features);
    j["isActive"] = p.isActive;
    return j;
}

Json::Value usageToJson(const models::SubscriptionUsageRecord& u) {
    Json::Value j;
    j["employeesUsed"] = u.employeesUsed;
    j["maxEmployees"] = u.maxEmployees;
    j["employeesAtLimit"] = u.employeesAtLimit;
    j["tablesUsed"] = u.tablesUsed;
    j["maxTables"] = u.maxTables;
    j["tablesAtLimit"] = u.tablesAtLimit;
    j["menuItemsUsed"] = u.menuItemsUsed;
    j["maxMenuItems"] = u.maxMenuItems;
    j["menuItemsAtLimit"] = u.menuItemsAtLimit;
    return j;
}

Json::Value subscriptionToJson(const models::SubscriptionRecord& s) {
    Json::Value j;
    j["subscriptionId"] = static_cast<Json::UInt64>(s.subscriptionId);
    j["restaurantId"] = static_cast<Json::UInt64>(s.restaurantId);
    j["planId"] = static_cast<Json::UInt64>(s.planId);
    j["planCode"] = s.planCode;
    j["planName"] = s.planName;
    j["price"] = s.price;
    j["billingCycle"] = s.billingCycle;
    j["status"] = s.status;
    j["isExpired"] = s.isExpired;
    j["effectivePlanCode"] = s.effectivePlanCode;
    j["startDate"] = s.startDate;
    j["endDate"] = s.endDate.has_value() ? Json::Value(*s.endDate) : Json::Value(Json::nullValue);
    j["daysRemaining"] = s.daysRemaining.has_value()
                             ? Json::Value(static_cast<Json::Int64>(*s.daysRemaining))
                             : Json::Value(Json::nullValue);
    j["features"] = featuresToJson(s.features);
    j["usage"] = usageToJson(s.usage);
    return j;
}

bool checkRateLimit(const std::shared_ptr<middleware::RateLimiter>& limiter,
                    const drogon::HttpRequestPtr& req,
                    std::uint64_t restaurantId,
                    std::uint64_t userId,
                    drogon::HttpResponsePtr& outErr) {
    if (!limiter) {
        return true;
    }
    const std::string key = "sub:" + std::to_string(restaurantId) + ":" +
                            std::to_string(userId) + ":" + req->getPeerAddr().toIp();
    if (!limiter->allow(key)) {
        outErr = jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                           "Too many subscription requests. Retry shortly.");
        outErr->addHeader("Retry-After", "60");
        return false;
    }
    return true;
}

}  // namespace

void SubscriptionController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::SubscriptionService> subscriptionService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    subscriptionService_ = std::move(subscriptionService);
    rateLimiter_ = std::move(rateLimiter);
}

void SubscriptionController::listPlans(
    const drogon::HttpRequestPtr&,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!subscriptionService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Subscription controller not initialized"));
        return;
    }
    try {
        const auto plans = subscriptionService_->listPlans();
        Json::Value arr(Json::arrayValue);
        for (const auto& p : plans) {
            arr.append(planToJson(p));
        }
        Json::Value body;
        body["plans"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("SubscriptionController",
                                        std::string("listPlans failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to fetch subscription plans"));
    }
}

void SubscriptionController::getCurrent(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !subscriptionService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Subscription controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = subscriptionService_->getCurrentOverview(*auth.context);
        if (!res.ok) {
            callback(mapSubError(res.errorCode, res.message));
            return;
        }
        const auto& ov = *res.data;
        Json::Value body;
        body["subscription"] = subscriptionToJson(ov.current);
        Json::Value plansArr(Json::arrayValue);
        for (const auto& p : ov.availablePlans) {
            plansArr.append(planToJson(p));
        }
        body["availablePlans"] = std::move(plansArr);
        Json::Value histArr(Json::arrayValue);
        for (const auto& h : ov.history) {
            Json::Value hj;
            hj["subscriptionId"] = static_cast<Json::UInt64>(h.subscriptionId);
            hj["planCode"] = h.planCode;
            hj["planName"] = h.planName;
            hj["price"] = h.price;
            hj["billingCycle"] = h.billingCycle;
            hj["status"] = h.status;
            hj["startDate"] = h.startDate;
            hj["endDate"] = h.endDate.has_value() ? Json::Value(*h.endDate)
                                                  : Json::Value(Json::nullValue);
            hj["createdAt"] = h.createdAt;
            histArr.append(std::move(hj));
        }
        body["history"] = std::move(histArr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("SubscriptionController",
                                        std::string("getCurrent failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load current subscription"));
    }
}

void SubscriptionController::getUsage(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !subscriptionService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Subscription controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = subscriptionService_->getUsage(*auth.context);
        if (!res.ok) {
            callback(mapSubError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["usage"] = usageToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("SubscriptionController",
                                        std::string("getUsage failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load subscription usage"));
    }
}

void SubscriptionController::upgradePlan(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !subscriptionService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Subscription controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject() || !json->isMember("planCode") ||
        !(*json)["planCode"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "JSON body with string 'planCode' is required"));
        return;
    }

    try {
        const auto res =
            subscriptionService_->changePlan(*auth.context, (*json)["planCode"].asString());
        if (!res.ok) {
            callback(mapSubError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Subscription plan updated";
        body["subscription"] = subscriptionToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("SubscriptionController",
                                        std::string("upgradePlan failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update subscription plan"));
    }
}

void SubscriptionController::renewPlan(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !subscriptionService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Subscription controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }

    std::optional<std::string> planCode;
    const auto json = req->getJsonObject();
    if (!req->body().empty()) {
        if (!json || !json->isObject()) {
            callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                               "Request body must be a JSON object"));
            return;
        }
        if (json->isMember("planCode") && !(*json)["planCode"].isNull()) {
            if (!(*json)["planCode"].isString()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Field 'planCode' must be a string"));
                return;
            }
            planCode = (*json)["planCode"].asString();
        }
    }

    try {
        const auto res = subscriptionService_->renewSubscription(*auth.context, planCode);
        if (!res.ok) {
            callback(mapSubError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Subscription renewed";
        body["subscription"] = subscriptionToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("SubscriptionController",
                                        std::string("renewPlan failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to renew subscription"));
    }
}

void SubscriptionController::cancelPlan(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !subscriptionService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Subscription controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }

    try {
        const auto res = subscriptionService_->cancelPaidSubscription(*auth.context);
        if (!res.ok) {
            callback(mapSubError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Paid subscription cancelled; reverted to Free plan";
        body["subscription"] = subscriptionToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("SubscriptionController",
                                        std::string("cancelPlan failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to cancel subscription"));
    }
}

}  // namespace restaurant::controllers
