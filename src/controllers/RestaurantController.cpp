#include "controllers/RestaurantController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> RestaurantController::tenantMiddleware_{nullptr};
std::shared_ptr<services::RestaurantService> RestaurantController::restaurantService_{nullptr};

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

drogon::HttpResponsePtr mapServiceError(services::RestaurantErrorCode code,
                                        const std::string& message) {
    switch (code) {
        case services::RestaurantErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case services::RestaurantErrorCode::DuplicateSlug:
            return jsonError(drogon::k409Conflict, "SLUG_EXISTS", message);
        case services::RestaurantErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "RESTAURANT_NOT_FOUND", message);
        case services::RestaurantErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected error");
}

Json::Value profileToJson(const models::RestaurantSummary& r,
                          const middleware::TenantContext& ctx,
                          const std::string& message = "") {
    Json::Value body;
    if (!message.empty()) {
        body["message"] = message;
    }
    body["restaurant"]["restaurantId"] = static_cast<Json::UInt64>(r.restaurantId);
    body["restaurant"]["restaurantName"] = r.restaurantName;
    body["restaurant"]["slug"] = r.slug;
    body["restaurant"]["restaurantType"] = r.restaurantType;
    if (r.address.has_value()) {
        body["restaurant"]["address"] = *r.address;
    }
    if (r.phone.has_value()) {
        body["restaurant"]["phone"] = *r.phone;
    }
    if (r.email.has_value()) {
        body["restaurant"]["email"] = *r.email;
    }
    if (r.logoUrl.has_value()) {
        body["restaurant"]["logoUrl"] = *r.logoUrl;
    }
    body["restaurant"]["timezone"] = r.timezone;
    body["restaurant"]["currency"] = r.currency;
    body["restaurant"]["taxRatePercent"] = r.taxRatePercent;
    if (r.businessHoursJson.has_value()) {
        Json::CharReaderBuilder builder;
        Json::Value parsedHours;
        std::string errs;
        std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
        if (reader->parse(r.businessHoursJson->data(),
                          r.businessHoursJson->data() + r.businessHoursJson->size(),
                          &parsedHours, &errs)) {
            body["restaurant"]["businessHours"] = parsedHours;
        }
    }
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

Json::Value settingsToJson(const std::vector<models::RestaurantSettingItem>& items,
                           std::uint64_t restaurantId,
                           const std::string& message = "") {
    Json::Value body;
    if (!message.empty()) {
        body["message"] = message;
    }
    body["restaurantId"] = static_cast<Json::UInt64>(restaurantId);
    Json::Value settingsObj(Json::objectValue);
    Json::Value list(Json::arrayValue);
    for (const auto& item : items) {
        settingsObj[item.key] = item.value;
        Json::Value row;
        row["key"] = item.key;
        row["value"] = item.value;
        row["updatedAt"] = item.updatedAt;
        list.append(std::move(row));
    }
    body["settings"] = std::move(settingsObj);
    body["items"] = std::move(list);
    return body;
}

std::string serializeCompact(const Json::Value& value) {
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, value);
}

}  // namespace

void RestaurantController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::RestaurantService> restaurantService) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    restaurantService_ = std::move(restaurantService);
}

void RestaurantController::handleGetProfile(
    const drogon::HttpRequestPtr& req,
    const std::optional<std::string>& rawRestId,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !restaurantService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Restaurant service is not configured"));
        return;
    }

    const auto auth = tenantMiddleware_->resolve(req, rawRestId);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto res = restaurantService_->getProfile(*auth.context);
        if (!res.ok || !res.restaurant.has_value()) {
            callback(mapServiceError(res.errorCode, res.message));
            return;
        }
        auto resp = drogon::HttpResponse::newHttpJsonResponse(
            profileToJson(*res.restaurant, *auth.context));
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "RestaurantController",
            std::string("handleGetProfile error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load restaurant workspace"));
    }
}

void RestaurantController::handleUpdateProfile(
    const drogon::HttpRequestPtr& req,
    const std::optional<std::string>& rawRestId,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !restaurantService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Restaurant service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage, rawRestId);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::RestaurantProfilePatch patch;
    if (json->isMember("restaurantName") && (*json)["restaurantName"].isString()) {
        patch.restaurantName = (*json)["restaurantName"].asString();
    } else if (json->isMember("restaurant_name") && (*json)["restaurant_name"].isString()) {
        patch.restaurantName = (*json)["restaurant_name"].asString();
    }
    if (json->isMember("slug") && (*json)["slug"].isString()) {
        patch.slug = (*json)["slug"].asString();
    }
    if (json->isMember("restaurantType") && (*json)["restaurantType"].isString()) {
        patch.restaurantType = (*json)["restaurantType"].asString();
    } else if (json->isMember("restaurant_type") && (*json)["restaurant_type"].isString()) {
        patch.restaurantType = (*json)["restaurant_type"].asString();
    }
    if (json->isMember("address") && (*json)["address"].isString()) {
        patch.address = (*json)["address"].asString();
    }
    if (json->isMember("phone") && (*json)["phone"].isString()) {
        patch.phone = (*json)["phone"].asString();
    }
    if (json->isMember("email") && (*json)["email"].isString()) {
        patch.email = (*json)["email"].asString();
    }
    if (json->isMember("logoUrl") && (*json)["logoUrl"].isString()) {
        patch.logoUrl = (*json)["logoUrl"].asString();
    } else if (json->isMember("logo_url") && (*json)["logo_url"].isString()) {
        patch.logoUrl = (*json)["logo_url"].asString();
    }
    if (json->isMember("timezone") && (*json)["timezone"].isString()) {
        patch.timezone = (*json)["timezone"].asString();
    }
    if (json->isMember("currency") && (*json)["currency"].isString()) {
        patch.currency = (*json)["currency"].asString();
    }
    if (json->isMember("taxRatePercent")) {
        const auto& t = (*json)["taxRatePercent"];
        if (t.isString()) {
            patch.taxRatePercent = t.asString();
        } else if (t.isNumeric()) {
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2) << t.asDouble();
            patch.taxRatePercent = oss.str();
        } else {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "taxRatePercent must be a number or decimal string"));
            return;
        }
    }
    if (json->isMember("businessHours")) {
        if (!(*json)["businessHours"].isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "businessHours must be a JSON object"));
            return;
        }
        patch.businessHoursJson = serializeCompact((*json)["businessHours"]);
    }

    try {
        const auto res = restaurantService_->updateProfile(*auth.context, patch);
        if (!res.ok || !res.restaurant.has_value()) {
            callback(mapServiceError(res.errorCode, res.message));
            return;
        }
        auto resp = drogon::HttpResponse::newHttpJsonResponse(
            profileToJson(*res.restaurant, *auth.context, res.message));
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "RestaurantController",
            std::string("handleUpdateProfile error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update restaurant profile"));
    }
}

void RestaurantController::handleGetSettings(
    const drogon::HttpRequestPtr& req,
    const std::optional<std::string>& rawRestId,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !restaurantService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Restaurant service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage, rawRestId);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto res = restaurantService_->getSettings(*auth.context);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(
            settingsToJson(res.settings, auth.context->restaurantId));
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "RestaurantController",
            std::string("handleGetSettings error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load restaurant settings"));
    }
}

void RestaurantController::handleUpdateSettings(
    const drogon::HttpRequestPtr& req,
    const std::optional<std::string>& rawRestId,
    bool replaceAll,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !restaurantService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Restaurant service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kRestaurantSettingsManage, rawRestId);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    const Json::Value& source =
        (json->isMember("settings") && (*json)["settings"].isObject())
            ? (*json)["settings"]
            : *json;

    std::vector<std::pair<std::string, std::string>> items;
    for (const auto& key : source.getMemberNames()) {
        if (key == "restaurantId" || key == "restaurant_id") {
            continue;
        }
        const auto& val = source[key];
        if (val.isString()) {
            items.emplace_back(key, val.asString());
        } else if (val.isBool()) {
            items.emplace_back(key, val.asBool() ? "true" : "false");
        } else if (val.isInt64()) {
            items.emplace_back(key, std::to_string(val.asInt64()));
        } else if (val.isUInt64()) {
            items.emplace_back(key, std::to_string(val.asUInt64()));
        } else if (val.isDouble()) {
            items.emplace_back(key, std::to_string(val.asDouble()));
        } else {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Setting values must be scalar strings, numbers, or booleans"));
            return;
        }
    }

    try {
        const auto res = restaurantService_->updateSettings(*auth.context, items, replaceAll);
        if (!res.ok) {
            callback(mapServiceError(res.errorCode, res.message));
            return;
        }
        auto resp = drogon::HttpResponse::newHttpJsonResponse(
            settingsToJson(res.settings, auth.context->restaurantId, res.message));
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "RestaurantController",
            std::string("handleUpdateSettings error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update restaurant settings"));
    }
}

void RestaurantController::getCurrent(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleGetProfile(req, std::nullopt, std::move(callback));
}

void RestaurantController::updateCurrent(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleUpdateProfile(req, std::nullopt, std::move(callback));
}

void RestaurantController::getCurrentSettings(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleGetSettings(req, std::nullopt, std::move(callback));
}

void RestaurantController::putCurrentSettings(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleUpdateSettings(req, std::nullopt, true, std::move(callback));
}

void RestaurantController::patchCurrentSettings(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleUpdateSettings(req, std::nullopt, false, std::move(callback));
}

void RestaurantController::getById(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    handleGetProfile(req, restaurantId, std::move(callback));
}

void RestaurantController::updateById(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    handleUpdateProfile(req, restaurantId, std::move(callback));
}

void RestaurantController::getSettingsById(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    handleGetSettings(req, restaurantId, std::move(callback));
}

void RestaurantController::putSettingsById(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    handleUpdateSettings(req, restaurantId, true, std::move(callback));
}

void RestaurantController::patchSettingsById(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string restaurantId) const {
    handleUpdateSettings(req, restaurantId, false, std::move(callback));
}

}  // namespace restaurant::controllers
