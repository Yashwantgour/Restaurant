#include "controllers/PlatformAdminController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::PlatformAuthMiddleware> PlatformAdminController::platformAuth_{nullptr};
std::shared_ptr<services::PlatformAdminService> PlatformAdminController::adminService_{nullptr};
std::shared_ptr<middleware::RateLimiter> PlatformAdminController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapAdminError(services::PlatformAdminErrorCode code,
                                      const std::string& message) {
    switch (code) {
        case services::PlatformAdminErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case services::PlatformAdminErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case services::PlatformAdminErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "NOT_FOUND", message);
        case services::PlatformAdminErrorCode::Conflict:
            return jsonError(drogon::k409Conflict, "PLATFORM_CONFLICT", message);
        case services::PlatformAdminErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected platform admin error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                     "Unexpected platform admin error");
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

bool readOptionalUInt32Field(const Json::Value& obj,
                             const char* key,
                             std::optional<std::uint32_t>& out,
                             std::string& err) {
    if (!obj.isMember(key) || obj[key].isNull()) {
        return true;
    }
    const auto& v = obj[key];
    if (v.isBool() || !v.isIntegral()) {
        err = std::string("Field '") + key + "' must be a positive integer";
        return false;
    }
    if (v.isInt64()) {
        const auto val = v.asInt64();
        if (val <= 0 || val > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max())) {
            err = std::string("Field '") + key + "' is out of UInt32 range";
            return false;
        }
        out = static_cast<std::uint32_t>(val);
        return true;
    }
    if (v.isUInt64()) {
        const auto uval = v.asUInt64();
        if (uval == 0 || uval > std::numeric_limits<std::uint32_t>::max()) {
            err = std::string("Field '") + key + "' is out of UInt32 range";
            return false;
        }
        out = static_cast<std::uint32_t>(uval);
        return true;
    }
    err = std::string("Field '") + key + "' must be a positive integer";
    return false;
}

bool readOptionalPriceString(const Json::Value& obj,
                             const char* key,
                             std::optional<std::string>& out,
                             std::string& err) {
    if (!obj.isMember(key) || obj[key].isNull()) {
        return true;
    }
    const auto& v = obj[key];
    if (v.isString()) {
        out = v.asString();
        return true;
    }
    if (v.isBool() || !v.isNumeric()) {
        err = std::string("Field '") + key + "' must be a decimal string or number";
        return false;
    }
    if (v.isInt64()) {
        out = std::to_string(v.asInt64());
        return true;
    }
    if (v.isUInt64()) {
        out = std::to_string(v.asUInt64());
        return true;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << v.asDouble();
    out = oss.str();
    return true;
}

Json::Value summaryToJson(const models::AdminRestaurantSummary& s) {
    Json::Value j;
    j["restaurantId"] = static_cast<Json::UInt64>(s.restaurantId);
    j["restaurantName"] = s.restaurantName;
    j["slug"] = s.slug;
    j["restaurantType"] = s.restaurantType;
    j["status"] = s.status;
    j["currency"] = s.currency;
    j["ownerName"] = s.ownerName.has_value() ? Json::Value(*s.ownerName) : Json::Value(Json::nullValue);
    j["ownerEmail"] = s.ownerEmail.has_value() ? Json::Value(*s.ownerEmail) : Json::Value(Json::nullValue);
    j["planCode"] = s.planCode;
    j["planName"] = s.planName;
    j["subscriptionStatus"] = s.subscriptionStatus;
    j["employeeCount"] = s.employeeCount;
    j["tableCount"] = s.tableCount;
    j["menuItemCount"] = s.menuItemCount;
    j["orderCount"] = static_cast<Json::UInt64>(s.orderCount);
    j["createdAt"] = s.createdAt;
    return j;
}

Json::Value adminPlanToJson(const models::SubscriptionPlanRecord& p) {
    Json::Value j;
    j["planId"] = static_cast<Json::UInt64>(p.planId);
    j["planCode"] = p.planCode;
    j["planName"] = p.planName;
    j["price"] = p.price;
    j["billingCycle"] = p.billingCycle;
    j["limits"]["maxEmployees"] = p.maxEmployees;
    j["limits"]["maxTables"] = p.maxTables;
    j["limits"]["maxMenuItems"] = p.maxMenuItems;
    Json::Value f(Json::objectValue);
    for (const auto& [k, v] : p.features) {
        f[k] = v;
    }
    j["features"] = std::move(f);
    j["isActive"] = p.isActive;
    return j;
}

Json::Value auditLogToJson(const models::AdminAuditLogRow& row) {
    Json::Value j;
    j["auditId"] = static_cast<Json::UInt64>(row.auditId);
    j["restaurantId"] = row.restaurantId.has_value()
                            ? Json::Value(static_cast<Json::UInt64>(*row.restaurantId))
                            : Json::Value(Json::nullValue);
    j["restaurantName"] = row.restaurantName.has_value()
                              ? Json::Value(*row.restaurantName)
                              : Json::Value(Json::nullValue);
    j["actorUserId"] = row.actorUserId.has_value()
                           ? Json::Value(static_cast<Json::UInt64>(*row.actorUserId))
                           : Json::Value(Json::nullValue);
    j["actorEmail"] = row.actorEmail.has_value() ? Json::Value(*row.actorEmail)
                                                 : Json::Value(Json::nullValue);
    j["action"] = row.action;
    j["entityType"] = row.entityType;
    j["entityId"] = row.entityId.has_value() ? Json::Value(*row.entityId)
                                             : Json::Value(Json::nullValue);
    j["metadataJson"] = row.metadataJson.has_value() ? Json::Value(*row.metadataJson)
                                                     : Json::Value(Json::nullValue);
    j["createdAt"] = row.createdAt;
    return j;
}

bool checkRateLimit(const std::shared_ptr<middleware::RateLimiter>& limiter,
                    const drogon::HttpRequestPtr& req,
                    std::uint64_t userId,
                    drogon::HttpResponsePtr& errOut) {
    if (!limiter) {
        return true;
    }
    const std::string key = "adm:" + std::to_string(userId) + ":" + req->getPeerAddr().toIp();
    if (!limiter->allow(key)) {
        errOut = jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                           "Too many platform admin requests. Retry shortly.");
        errOut->addHeader("Retry-After", "60");
        return false;
    }
    return true;
}

}  // namespace

void PlatformAdminController::setDependencies(
    std::shared_ptr<middleware::PlatformAuthMiddleware> platformAuth,
    std::shared_ptr<services::PlatformAdminService> adminService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    platformAuth_ = std::move(platformAuth);
    adminService_ = std::move(adminService);
    rateLimiter_ = std::move(rateLimiter);
}

void PlatformAdminController::getOverview(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformMetricsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }

    try {
        const auto res = adminService_->getOverview(*auth.context);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        const auto& ov = *res.data;
        Json::Value body;
        body["totalRestaurants"] = static_cast<Json::UInt64>(ov.totalRestaurants);
        body["activeRestaurants"] = static_cast<Json::UInt64>(ov.activeRestaurants);
        body["suspendedRestaurants"] = static_cast<Json::UInt64>(ov.suspendedRestaurants);
        body["totalUsers"] = static_cast<Json::UInt64>(ov.totalUsers);
        body["activeUsers"] = static_cast<Json::UInt64>(ov.activeUsers);
        body["totalOrders"] = static_cast<Json::UInt64>(ov.totalOrders);
        body["nonCancelledOrderRevenue"] = ov.nonCancelledOrderRevenue;
        body["succeededPaymentsAmount"] = ov.succeededPaymentsAmount;

        Json::Value subsArr(Json::arrayValue);
        for (const auto& s : ov.subscriptionsByPlan) {
            Json::Value sj;
            sj["planCode"] = s.planCode;
            sj["planName"] = s.planName;
            sj["billingCycle"] = s.billingCycle;
            sj["activeCount"] = static_cast<Json::UInt64>(s.activeCount);
            sj["expiredCount"] = static_cast<Json::UInt64>(s.expiredCount);
            sj["cancelledCount"] = static_cast<Json::UInt64>(s.cancelledCount);
            subsArr.append(std::move(sj));
        }
        body["subscriptionsByPlan"] = std::move(subsArr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PlatformAdminController",
                                        std::string("getOverview failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load platform overview"));
    }
}

void PlatformAdminController::listRestaurants(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformRestaurantsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }

    std::optional<std::string> statusFilter;
    const std::string st = req->getParameter("status");
    if (!st.empty()) {
        statusFilter = st;
    }
    std::optional<std::string> searchFilter;
    const std::string q = req->getParameter("search");
    if (!q.empty()) {
        searchFilter = q;
    }

    try {
        const auto res =
            adminService_->listRestaurants(*auth.context, statusFilter, searchFilter);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& r : *res.data) {
            arr.append(summaryToJson(r));
        }
        Json::Value body;
        body["restaurants"] = std::move(arr);
        body["count"] = static_cast<Json::UInt64>(res.data->size());
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PlatformAdminController",
                                        std::string("listRestaurants failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list restaurants"));
    }
}

void PlatformAdminController::getRestaurantDetail(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformRestaurantsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(restaurantId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_RESTAURANT_ID",
                           "restaurantId must be positive"));
        return;
    }

    try {
        const auto res = adminService_->getRestaurantDetail(*auth.context, parsedId);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        const auto& d = *res.data;
        Json::Value body = summaryToJson(d.summary);
        body["address"] =
            d.address.has_value() ? Json::Value(*d.address) : Json::Value(Json::nullValue);
        body["phone"] = d.phone.has_value() ? Json::Value(*d.phone) : Json::Value(Json::nullValue);
        body["email"] = d.email.has_value() ? Json::Value(*d.email) : Json::Value(Json::nullValue);
        body["timezone"] = d.timezone;
        body["taxRatePercent"] = d.taxRatePercent;
        body["grossRevenue"] = d.grossRevenue;
        body["collectedPayments"] = d.collectedPayments;
        Json::Value logsArr(Json::arrayValue);
        for (const auto& al : d.recentAuditLogs) {
            logsArr.append(auditLogToJson(al));
        }
        body["recentAuditLogs"] = std::move(logsArr);
        Json::Value wrap;
        wrap["restaurant"] = std::move(body);
        callback(drogon::HttpResponse::newHttpJsonResponse(wrap));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PlatformAdminController",
                                        std::string("getRestaurantDetail failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load restaurant detail"));
    }
}

void PlatformAdminController::updateRestaurantStatus(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformRestaurantsManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(restaurantId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_RESTAURANT_ID",
                           "restaurantId must be positive"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject() || !json->isMember("status") ||
        !(*json)["status"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "JSON body with string 'status' (ACTIVE|SUSPENDED) is required"));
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
        const auto res = adminService_->updateRestaurantStatus(
            *auth.context, parsedId, (*json)["status"].asString(), reason);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Restaurant status updated";
        body["restaurant"] = summaryToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "PlatformAdminController", std::string("updateRestaurantStatus failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update restaurant status"));
    }
}

void PlatformAdminController::listPlans(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformPlansManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = adminService_->listAllPlans(*auth.context);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& p : *res.data) {
            arr.append(adminPlanToJson(p));
        }
        Json::Value body;
        body["plans"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PlatformAdminController",
                                        std::string("listPlans failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list platform plans"));
    }
}

void PlatformAdminController::createPlan(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformPlansManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject() || !json->isMember("planCode") ||
        !(*json)["planCode"].isString() || !json->isMember("planName") ||
        !(*json)["planName"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "Fields 'planCode' and 'planName' are required strings"));
        return;
    }

    services::CreatePlatformPlanRequest input;
    input.planCode = (*json)["planCode"].asString();
    input.planName = (*json)["planName"].asString();

    std::optional<std::string> priceOpt;
    std::string err;
    if (!readOptionalPriceString(*json, "price", priceOpt, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (priceOpt.has_value()) {
        input.price = *priceOpt;
    }
    if (json->isMember("billingCycle") && !(*json)["billingCycle"].isNull()) {
        if (!(*json)["billingCycle"].isString()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'billingCycle' must be a string"));
            return;
        }
        input.billingCycle = (*json)["billingCycle"].asString();
    }

    std::optional<std::uint32_t> maxEmp;
    std::optional<std::uint32_t> maxTbl;
    std::optional<std::uint32_t> maxMenu;
    if (!readOptionalUInt32Field(*json, "maxEmployees", maxEmp, err) ||
        !readOptionalUInt32Field(*json, "maxTables", maxTbl, err) ||
        !readOptionalUInt32Field(*json, "maxMenuItems", maxMenu, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (maxEmp.has_value()) input.maxEmployees = *maxEmp;
    if (maxTbl.has_value()) input.maxTables = *maxTbl;
    if (maxMenu.has_value()) input.maxMenuItems = *maxMenu;

    if (json->isMember("features") && !(*json)["features"].isNull()) {
        if (!(*json)["features"].isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'features' must be a JSON object"));
            return;
        }
        for (const auto& k : (*json)["features"].getMemberNames()) {
            if (!(*json)["features"][k].isBool()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Feature flag values must be booleans"));
                return;
            }
            input.features[k] = (*json)["features"][k].asBool();
        }
    }
    if (json->isMember("isActive") && !(*json)["isActive"].isNull()) {
        if (!(*json)["isActive"].isBool()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'isActive' must be a boolean"));
            return;
        }
        input.isActive = (*json)["isActive"].asBool();
    }

    try {
        const auto res = adminService_->createPlan(*auth.context, input);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Platform subscription plan created";
        body["plan"] = adminPlanToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PlatformAdminController",
                                        std::string("createPlan failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create platform plan"));
    }
}

void PlatformAdminController::updatePlan(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string planId) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformPlansManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(planId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_PLAN_ID", "planId must be positive"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    services::UpdatePlatformPlanRequest reqPatch;
    if (json->isMember("planName") && !(*json)["planName"].isNull()) {
        if (!(*json)["planName"].isString()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'planName' must be a string"));
            return;
        }
        reqPatch.planName = (*json)["planName"].asString();
    }
    std::string err;
    if (!readOptionalPriceString(*json, "price", reqPatch.price, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (json->isMember("billingCycle") && !(*json)["billingCycle"].isNull()) {
        if (!(*json)["billingCycle"].isString()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'billingCycle' must be a string"));
            return;
        }
        reqPatch.billingCycle = (*json)["billingCycle"].asString();
    }
    if (!readOptionalUInt32Field(*json, "maxEmployees", reqPatch.maxEmployees, err) ||
        !readOptionalUInt32Field(*json, "maxTables", reqPatch.maxTables, err) ||
        !readOptionalUInt32Field(*json, "maxMenuItems", reqPatch.maxMenuItems, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (json->isMember("features") && !(*json)["features"].isNull()) {
        if (!(*json)["features"].isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'features' must be a JSON object"));
            return;
        }
        std::map<std::string, bool> f;
        for (const auto& k : (*json)["features"].getMemberNames()) {
            if (!(*json)["features"][k].isBool()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Feature flag values must be booleans"));
                return;
            }
            f[k] = (*json)["features"][k].asBool();
        }
        reqPatch.features = std::move(f);
    }
    if (json->isMember("isActive") && !(*json)["isActive"].isNull()) {
        if (!(*json)["isActive"].isBool()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'isActive' must be a boolean"));
            return;
        }
        reqPatch.isActive = (*json)["isActive"].asBool();
    }

    try {
        const auto res = adminService_->updatePlan(*auth.context, parsedId, reqPatch);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Platform subscription plan updated";
        body["plan"] = adminPlanToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PlatformAdminController",
                                        std::string("updatePlan failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update platform plan"));
    }
}

void PlatformAdminController::listAuditLogs(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!platformAuth_ || !adminService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Platform admin controller not initialized"));
        return;
    }
    const auto auth =
        platformAuth_->requirePermission(req, rbac::Permissions::kPlatformMetricsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }

    std::optional<std::uint64_t> restaurantId;
    const std::string ridParam = req->getParameter("restaurantId");
    if (!ridParam.empty()) {
        std::uint64_t parsed = 0;
        if (!parsePositiveUInt64(ridParam, parsed)) {
            callback(jsonError(drogon::k400BadRequest, "INVALID_RESTAURANT_ID",
                               "restaurantId query parameter must be positive"));
            return;
        }
        restaurantId = parsed;
    }
    std::optional<std::string> actionFilter;
    const std::string actParam = req->getParameter("action");
    if (!actParam.empty()) {
        actionFilter = actParam;
    }
    std::optional<std::uint32_t> limit;
    const std::string limParam = req->getParameter("limit");
    if (!limParam.empty()) {
        std::uint64_t parsedLim = 0;
        if (!parsePositiveUInt64(limParam, parsedLim) || parsedLim > 200) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "limit must be between 1 and 200"));
            return;
        }
        limit = static_cast<std::uint32_t>(parsedLim);
    }

    try {
        const auto res =
            adminService_->listAuditLogs(*auth.context, restaurantId, actionFilter, limit);
        if (!res.ok) {
            callback(mapAdminError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& al : *res.data) {
            arr.append(auditLogToJson(al));
        }
        Json::Value body;
        body["auditLogs"] = std::move(arr);
        body["count"] = static_cast<Json::UInt64>(res.data->size());
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PlatformAdminController",
                                        std::string("listAuditLogs failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load platform audit logs"));
    }
}

}  // namespace restaurant::controllers
