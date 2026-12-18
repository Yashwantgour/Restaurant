#include "controllers/MenuController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> MenuController::tenantMiddleware_{nullptr};
std::shared_ptr<services::MenuService> MenuController::menuService_{nullptr};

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

drogon::HttpResponsePtr mapMenuError(services::MenuErrorCode code,
                                     const std::string& message) {
    using services::MenuErrorCode;
    switch (code) {
        case MenuErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case MenuErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "MENU_RESOURCE_NOT_FOUND", message);
        case MenuErrorCode::DuplicateEntry:
            return jsonError(drogon::k409Conflict, "DUPLICATE_MENU_RESOURCE", message);
        case MenuErrorCode::Conflict:
            return jsonError(drogon::k409Conflict, "MENU_RESOURCE_IN_USE", message);
        case MenuErrorCode::PlanLimitReached:
            return jsonError(drogon::k403Forbidden, "PLAN_LIMIT_EXCEEDED", message);
        case MenuErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected menu error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected menu error");
}

bool readOptionalString(const Json::Value& obj,
                        const char* key,
                        std::optional<std::string>& out,
                        std::string& err) {
    if (!obj.isMember(key)) {
        return true;
    }
    if (obj[key].isNull()) {
        out = "";
        return true;
    }
    if (!obj[key].isString()) {
        err = std::string("Field '") + key + "' must be a string";
        return false;
    }
    out = obj[key].asString();
    return true;
}

bool readRequiredString(const Json::Value& obj,
                        const char* key,
                        std::string& out,
                        std::string& err) {
    if (!obj.isMember(key) || obj[key].isNull()) {
        out.clear();
        return true;
    }
    if (!obj[key].isString()) {
        err = std::string("Field '") + key + "' must be a string";
        return false;
    }
    out = obj[key].asString();
    return true;
}

bool readDecimalString(const Json::Value& obj,
                       const char* key,
                       std::optional<std::string>& out,
                       std::string& err) {
    if (!obj.isMember(key)) {
        return true;
    }
    const auto& v = obj[key];
    if (v.isString()) {
        out = v.asString();
        return true;
    }
    if (v.isIntegral()) {
        out = std::to_string(v.asInt64());
        return true;
    }
    if (v.isNumeric()) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << v.asDouble();
        out = oss.str();
        return true;
    }
    err = std::string("Field '") + key + "' must be a decimal string or number";
    return false;
}

bool readOptionalBool(const Json::Value& obj,
                      const char* key,
                      std::optional<bool>& out,
                      std::string& err) {
    if (!obj.isMember(key)) {
        return true;
    }
    if (!obj[key].isBool()) {
        err = std::string("Field '") + key + "' must be a boolean";
        return false;
    }
    out = obj[key].asBool();
    return true;
}

bool readOptionalInt(const Json::Value& obj,
                     const char* key,
                     std::optional<int>& out,
                     std::string& err) {
    if (!obj.isMember(key)) {
        return true;
    }
    if (!obj[key].isInt()) {
        err = std::string("Field '") + key + "' must be an integer";
        return false;
    }
    out = obj[key].asInt();
    return true;
}

Json::Value categoryToJson(const models::MenuCategoryRecord& c) {
    Json::Value j;
    j["categoryId"] = static_cast<Json::UInt64>(c.categoryId);
    j["restaurantId"] = static_cast<Json::UInt64>(c.restaurantId);
    j["name"] = c.name;
    j["displayOrder"] = c.displayOrder;
    j["isActive"] = c.isActive;
    j["createdAt"] = c.createdAt;
    j["updatedAt"] = c.updatedAt;
    return j;
}

Json::Value variantToJson(const models::ItemVariantRecord& v) {
    Json::Value j;
    j["variantId"] = static_cast<Json::UInt64>(v.variantId);
    j["itemId"] = static_cast<Json::UInt64>(v.itemId);
    j["name"] = v.name;
    j["priceDelta"] = v.priceDelta;
    j["isActive"] = v.isActive;
    return j;
}

Json::Value addOnToJson(const models::AddOnRecord& a) {
    Json::Value j;
    j["addonId"] = static_cast<Json::UInt64>(a.addonId);
    j["restaurantId"] = static_cast<Json::UInt64>(a.restaurantId);
    j["name"] = a.name;
    j["price"] = a.price;
    j["isActive"] = a.isActive;
    return j;
}

Json::Value itemToJson(const models::MenuItemRecord& item) {
    Json::Value j;
    j["itemId"] = static_cast<Json::UInt64>(item.itemId);
    j["restaurantId"] = static_cast<Json::UInt64>(item.restaurantId);
    j["categoryId"] = static_cast<Json::UInt64>(item.categoryId);
    j["categoryName"] = item.categoryName;
    j["name"] = item.name;
    if (item.description.has_value()) {
        j["description"] = *item.description;
    }
    j["price"] = item.price;
    if (item.imageUrl.has_value()) {
        j["imageUrl"] = *item.imageUrl;
    }
    j["availabilityStatus"] = item.availabilityStatus;
    j["dietaryLabel"] = item.dietaryLabel;
    j["createdAt"] = item.createdAt;
    j["updatedAt"] = item.updatedAt;

    Json::Value variantsArr(Json::arrayValue);
    for (const auto& v : item.variants) {
        variantsArr.append(variantToJson(v));
    }
    j["variants"] = std::move(variantsArr);

    Json::Value addonsArr(Json::arrayValue);
    for (const auto& a : item.addOns) {
        addonsArr.append(addOnToJson(a));
    }
    j["addOns"] = std::move(addonsArr);
    return j;
}

}  // namespace

void MenuController::setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                     std::shared_ptr<services::MenuService> menuService) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    menuService_ = std::move(menuService);
}

void MenuController::getFullMenu(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto categories = menuService_->listCategories(*auth.context);
        const auto itemsRes = menuService_->listItems(
            *auth.context, std::nullopt, std::nullopt, std::nullopt);
        const auto addons = menuService_->listAddOns(*auth.context);

        std::unordered_map<std::uint64_t, std::vector<const models::MenuItemRecord*>> itemsByCat;
        if (itemsRes.data.has_value()) {
            for (const auto& it : *itemsRes.data) {
                itemsByCat[it.categoryId].push_back(&it);
            }
        }

        Json::Value catArr(Json::arrayValue);
        for (const auto& cat : categories) {
            Json::Value cJson = categoryToJson(cat);
            Json::Value cItems(Json::arrayValue);
            const auto found = itemsByCat.find(cat.categoryId);
            if (found != itemsByCat.end()) {
                for (const auto* itemPtr : found->second) {
                    cItems.append(itemToJson(*itemPtr));
                }
            }
            cJson["items"] = std::move(cItems);
            catArr.append(std::move(cJson));
        }

        Json::Value addonArr(Json::arrayValue);
        for (const auto& a : addons) {
            addonArr.append(addOnToJson(a));
        }

        Json::Value body;
        body["restaurantId"] = static_cast<Json::UInt64>(auth.context->restaurantId);
        body["categories"] = std::move(catArr);
        body["addOns"] = std::move(addonArr);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("getFullMenu error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load menu"));
    }
}

void MenuController::listCategories(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto cats = menuService_->listCategories(*auth.context);
        Json::Value arr(Json::arrayValue);
        for (const auto& c : cats) {
            arr.append(categoryToJson(c));
        }
        Json::Value body;
        body["categories"] = std::move(arr);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("listCategories error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list menu categories"));
    }
}

void MenuController::createCategory(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::CreateCategoryInput input;
    std::optional<int> orderOpt;
    std::optional<bool> activeOpt;
    std::string fieldErr;
    if (!readRequiredString(*json, "name", input.name, fieldErr) ||
        !readOptionalInt(*json, "displayOrder", orderOpt, fieldErr) ||
        !readOptionalBool(*json, "isActive", activeOpt, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    input.displayOrder = orderOpt.value_or(0);
    input.isActive = activeOpt.value_or(true);

    try {
        const auto res = menuService_->createCategory(*auth.context, input);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["category"] = categoryToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("createCategory error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create menu category"));
    }
}

void MenuController::updateCategory(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string categoryId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(categoryId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_CATEGORY_ID",
                           "Category ID must be a positive integer"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::UpdateCategoryInput patch;
    std::string fieldErr;
    if (!readOptionalString(*json, "name", patch.name, fieldErr) ||
        !readOptionalInt(*json, "displayOrder", patch.displayOrder, fieldErr) ||
        !readOptionalBool(*json, "isActive", patch.isActive, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res = menuService_->updateCategory(*auth.context, *parsedId, patch);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["category"] = categoryToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("updateCategory error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update menu category"));
    }
}

void MenuController::deleteCategory(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string categoryId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(categoryId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_CATEGORY_ID",
                           "Category ID must be a positive integer"));
        return;
    }

    try {
        const auto res = menuService_->deleteCategory(*auth.context, *parsedId);
        if (!res.ok) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("deleteCategory error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to delete menu category"));
    }
}

void MenuController::listItems(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::optional<std::uint64_t> categoryId;
    const std::string rawCat = req->getParameter("categoryId");
    if (!rawCat.empty()) {
        categoryId = middleware::TenantMiddleware::parsePositiveId(rawCat);
        if (!categoryId.has_value()) {
            callback(jsonError(drogon::k400BadRequest, "INVALID_CATEGORY_ID",
                               "categoryId query parameter must be a positive integer"));
            return;
        }
    }

    std::optional<std::string> availFilter;
    const std::string rawAvail = req->getParameter("availability");
    if (!rawAvail.empty()) {
        availFilter = rawAvail;
    }
    std::optional<std::string> dietFilter;
    const std::string rawDiet = req->getParameter("dietary");
    if (!rawDiet.empty()) {
        dietFilter = rawDiet;
    }

    try {
        const auto res = menuService_->listItems(*auth.context, categoryId, availFilter, dietFilter);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& it : *res.data) {
            arr.append(itemToJson(it));
        }
        Json::Value body;
        body["items"] = std::move(arr);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("listItems error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list menu items"));
    }
}

void MenuController::createItem(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    if (!json->isMember("categoryId") || (*json)["categoryId"].isBool() ||
        !(*json)["categoryId"].isIntegral() || (*json)["categoryId"].asInt64() <= 0) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "categoryId must be a positive integer"));
        return;
    }

    models::CreateMenuItemInput input;
    input.categoryId = static_cast<std::uint64_t>((*json)["categoryId"].asInt64());
    std::optional<std::string> priceOpt;
    std::string fieldErr;
    if (!readRequiredString(*json, "name", input.name, fieldErr) ||
        !readOptionalString(*json, "description", input.description, fieldErr) ||
        !readDecimalString(*json, "price", priceOpt, fieldErr) ||
        !readOptionalString(*json, "imageUrl", input.imageUrl, fieldErr) ||
        !readRequiredString(*json, "availabilityStatus", input.availabilityStatus, fieldErr) ||
        !readRequiredString(*json, "dietaryLabel", input.dietaryLabel, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    if (!priceOpt.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", "price is required"));
        return;
    }
    input.price = *priceOpt;

    try {
        const auto res = menuService_->createItem(*auth.context, input);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["item"] = itemToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("createItem error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create menu item"));
    }
}

void MenuController::getItem(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(itemId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ITEM_ID",
                           "Item ID must be a positive integer"));
        return;
    }

    try {
        const auto res = menuService_->getItem(*auth.context, *parsedId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["item"] = itemToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("getItem error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load menu item"));
    }
}

void MenuController::updateItem(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(itemId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ITEM_ID",
                           "Item ID must be a positive integer"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::UpdateMenuItemInput patch;
    if (json->isMember("categoryId")) {
        const auto& catVal = (*json)["categoryId"];
        if (catVal.isBool() || !catVal.isIntegral() || catVal.asInt64() <= 0) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "categoryId must be a positive integer"));
            return;
        }
        patch.categoryId = static_cast<std::uint64_t>(catVal.asInt64());
    }

    std::string fieldErr;
    if (!readOptionalString(*json, "name", patch.name, fieldErr) ||
        !readOptionalString(*json, "description", patch.description, fieldErr) ||
        !readDecimalString(*json, "price", patch.price, fieldErr) ||
        !readOptionalString(*json, "imageUrl", patch.imageUrl, fieldErr) ||
        !readOptionalString(*json, "availabilityStatus", patch.availabilityStatus, fieldErr) ||
        !readOptionalString(*json, "dietaryLabel", patch.dietaryLabel, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res = menuService_->updateItem(*auth.context, *parsedId, patch);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["item"] = itemToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("updateItem error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update menu item"));
    }
}

void MenuController::updateAvailability(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(itemId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ITEM_ID",
                           "Item ID must be a positive integer"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string status;
    std::string fieldErr;
    if (!readRequiredString(*json, "availabilityStatus", status, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res =
            menuService_->updateItemAvailability(*auth.context, *parsedId, status);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["item"] = itemToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("updateAvailability error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update item availability"));
    }
}

void MenuController::deleteItem(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(itemId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ITEM_ID",
                           "Item ID must be a positive integer"));
        return;
    }

    try {
        const auto res = menuService_->deleteItem(*auth.context, *parsedId);
        if (!res.ok) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("deleteItem error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to delete menu item"));
    }
}

void MenuController::createVariant(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedItemId = middleware::TenantMiddleware::parsePositiveId(itemId);
    if (!parsedItemId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ITEM_ID",
                           "Item ID must be a positive integer"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::CreateVariantInput input;
    std::optional<std::string> deltaOpt;
    std::optional<bool> activeOpt;
    std::string fieldErr;
    if (!readRequiredString(*json, "name", input.name, fieldErr) ||
        !readDecimalString(*json, "priceDelta", deltaOpt, fieldErr) ||
        !readOptionalBool(*json, "isActive", activeOpt, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    input.priceDelta = deltaOpt.value_or("0.00");
    input.isActive = activeOpt.value_or(true);

    try {
        const auto res = menuService_->createVariant(*auth.context, *parsedItemId, input);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["variant"] = variantToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("createVariant error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create variant"));
    }
}

void MenuController::updateVariant(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId,
    std::string variantId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedItemId = middleware::TenantMiddleware::parsePositiveId(itemId);
    const auto parsedVarId = middleware::TenantMiddleware::parsePositiveId(variantId);
    if (!parsedItemId.has_value() || !parsedVarId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ID",
                           "Item ID and variant ID must be positive integers"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::UpdateVariantInput patch;
    std::string fieldErr;
    if (!readOptionalString(*json, "name", patch.name, fieldErr) ||
        !readDecimalString(*json, "priceDelta", patch.priceDelta, fieldErr) ||
        !readOptionalBool(*json, "isActive", patch.isActive, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res =
            menuService_->updateVariant(*auth.context, *parsedItemId, *parsedVarId, patch);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["variant"] = variantToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("updateVariant error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update variant"));
    }
}

void MenuController::deleteVariant(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId,
    std::string variantId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedItemId = middleware::TenantMiddleware::parsePositiveId(itemId);
    const auto parsedVarId = middleware::TenantMiddleware::parsePositiveId(variantId);
    if (!parsedItemId.has_value() || !parsedVarId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ID",
                           "Item ID and variant ID must be positive integers"));
        return;
    }

    try {
        const auto res =
            menuService_->deleteVariant(*auth.context, *parsedItemId, *parsedVarId);
        if (!res.ok) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("deleteVariant error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to delete variant"));
    }
}

void MenuController::listAddOns(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto addons = menuService_->listAddOns(*auth.context);
        Json::Value arr(Json::arrayValue);
        for (const auto& a : addons) {
            arr.append(addOnToJson(a));
        }
        Json::Value body;
        body["addOns"] = std::move(arr);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("listAddOns error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list add-ons"));
    }
}

void MenuController::createAddOn(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::CreateAddOnInput input;
    std::optional<std::string> priceOpt;
    std::optional<bool> activeOpt;
    std::string fieldErr;
    if (!readRequiredString(*json, "name", input.name, fieldErr) ||
        !readDecimalString(*json, "price", priceOpt, fieldErr) ||
        !readOptionalBool(*json, "isActive", activeOpt, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    input.price = priceOpt.value_or("0.00");
    input.isActive = activeOpt.value_or(true);

    try {
        const auto res = menuService_->createAddOn(*auth.context, input);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["addOn"] = addOnToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("createAddOn error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create add-on"));
    }
}

void MenuController::updateAddOn(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string addonId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(addonId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ADDON_ID",
                           "Add-on ID must be a positive integer"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::UpdateAddOnInput patch;
    std::string fieldErr;
    if (!readOptionalString(*json, "name", patch.name, fieldErr) ||
        !readDecimalString(*json, "price", patch.price, fieldErr) ||
        !readOptionalBool(*json, "isActive", patch.isActive, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res = menuService_->updateAddOn(*auth.context, *parsedId, patch);
        if (!res.ok || !res.data.has_value()) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["addOn"] = addOnToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("updateAddOn error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update add-on"));
    }
}

void MenuController::deleteAddOn(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string addonId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(addonId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ADDON_ID",
                           "Add-on ID must be a positive integer"));
        return;
    }

    try {
        const auto res = menuService_->deleteAddOn(*auth.context, *parsedId);
        if (!res.ok) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("deleteAddOn error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to delete add-on"));
    }
}

void MenuController::attachAddOn(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId,
    std::string addonId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedItemId = middleware::TenantMiddleware::parsePositiveId(itemId);
    const auto parsedAddonId = middleware::TenantMiddleware::parsePositiveId(addonId);
    if (!parsedItemId.has_value() || !parsedAddonId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ID",
                           "Item ID and add-on ID must be positive integers"));
        return;
    }

    try {
        const auto res =
            menuService_->attachAddOnToItem(*auth.context, *parsedItemId, *parsedAddonId);
        if (!res.ok) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("attachAddOn error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to link add-on"));
    }
}

void MenuController::detachAddOn(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string itemId,
    std::string addonId) const {
    if (!tenantMiddleware_ || !menuService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Menu service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kMenuManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedItemId = middleware::TenantMiddleware::parsePositiveId(itemId);
    const auto parsedAddonId = middleware::TenantMiddleware::parsePositiveId(addonId);
    if (!parsedItemId.has_value() || !parsedAddonId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_ID",
                           "Item ID and add-on ID must be positive integers"));
        return;
    }

    try {
        const auto res =
            menuService_->detachAddOnFromItem(*auth.context, *parsedItemId, *parsedAddonId);
        if (!res.ok) {
            callback(mapMenuError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("MenuController",
                                        std::string("detachAddOn error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to unlink add-on"));
    }
}

}  // namespace restaurant::controllers
