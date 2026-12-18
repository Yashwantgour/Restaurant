#include "controllers/InventoryController.h"

#include "dto/JsonSerializers.h"
#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> InventoryController::tenantMiddleware_{nullptr};
std::shared_ptr<services::InventoryService> InventoryController::inventoryService_{nullptr};
std::shared_ptr<middleware::RateLimiter> InventoryController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapInventoryError(services::InventoryErrorCode code,
                                          const std::string& message) {
    using services::InventoryErrorCode;
    switch (code) {
        case InventoryErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case InventoryErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case InventoryErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "INVENTORY_NOT_FOUND", message);
        case InventoryErrorCode::InsufficientStock:
            return jsonError(drogon::k409Conflict, "INSUFFICIENT_STOCK", message);
        case InventoryErrorCode::Conflict:
            return jsonError(drogon::k409Conflict, "INVENTORY_CONFLICT", message);
        case InventoryErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected inventory error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                     "Unexpected inventory error");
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

bool readOptionalString(const Json::Value& obj,
                        const char* key,
                        std::optional<std::string>& out,
                        std::string& err) {
    if (!obj.isMember(key) || obj[key].isNull()) {
        return true;
    }
    if (!obj[key].isString()) {
        err = std::string("Field '") + key + "' must be a string";
        return false;
    }
    out = obj[key].asString();
    return true;
}

bool readOptionalDecimalString(const Json::Value& obj,
                               const char* key,
                               int scale,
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
    oss << std::fixed << std::setprecision(scale) << v.asDouble();
    out = oss.str();
    return true;
}

bool readPositiveUInt64Field(const Json::Value& obj,
                             const char* key,
                             std::uint64_t& out,
                             std::string& err) {
    if (!obj.isMember(key) || obj[key].isBool() || !obj[key].isIntegral()) {
        err = std::string("Field '") + key + "' must be a positive integer";
        return false;
    }
    const auto& v = obj[key];
    if (v.isInt64()) {
        const auto val = v.asInt64();
        if (val <= 0) {
            err = std::string("Field '") + key + "' must be a positive integer";
            return false;
        }
        out = static_cast<std::uint64_t>(val);
        return true;
    }
    if (v.isUInt64()) {
        const auto uval = v.asUInt64();
        if (uval == 0) {
            err = std::string("Field '") + key + "' must be a positive integer";
            return false;
        }
        out = uval;
        return true;
    }
    err = std::string("Field '") + key + "' must be a positive integer";
    return false;
}

bool checkRateLimit(const std::shared_ptr<middleware::RateLimiter>& rateLimiter,
                    const drogon::HttpRequestPtr& req,
                    std::uint64_t restaurantId,
                    std::uint64_t userId,
                    drogon::HttpResponsePtr& outErr) {
    if (!rateLimiter) {
        return true;
    }
    const std::string key = "inv:" + std::to_string(restaurantId) + ":" +
                            std::to_string(userId) + ":" + req->getPeerAddr().toIp();
    if (!rateLimiter->allow(key)) {
        outErr = jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                           "Too many inventory requests. Retry shortly.");
        outErr->addHeader("Retry-After", "60");
        return false;
    }
    return true;
}

}  // namespace

void InventoryController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::InventoryService> inventoryService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    inventoryService_ = std::move(inventoryService);
    rateLimiter_ = std::move(rateLimiter);
}

void InventoryController::getOverview(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    try {
        const auto res = inventoryService_->getOverview(*auth.context);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        const auto& ov = *res.data;
        Json::Value body;
        body["deductionStage"] = ov.deductionStage;
        Json::Value ings(Json::arrayValue);
        for (const auto& i : ov.ingredients) {
            ings.append(dto::ingredientToJson(i));
        }
        Json::Value low(Json::arrayValue);
        for (const auto& i : ov.lowStockIngredients) {
            low.append(dto::ingredientToJson(i));
        }
        Json::Value sups(Json::arrayValue);
        for (const auto& s : ov.suppliers) {
            sups.append(dto::supplierToJson(s));
        }
        Json::Value pos(Json::arrayValue);
        for (const auto& p : ov.purchaseOrders) {
            pos.append(dto::purchaseOrderToJson(p));
        }
        Json::Value txs(Json::arrayValue);
        for (const auto& t : ov.recentTransactions) {
            txs.append(dto::inventoryTxToJson(t));
        }
        body["ingredients"] = std::move(ings);
        body["lowStockIngredients"] = std::move(low);
        body["suppliers"] = std::move(sups);
        body["purchaseOrders"] = std::move(pos);
        body["recentTransactions"] = std::move(txs);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("getOverview failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load inventory overview"));
    }
}

void InventoryController::updateSettings(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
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
    if (!json || !json->isObject() || !json->isMember("deductionStage") ||
        !(*json)["deductionStage"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "JSON body with string 'deductionStage' is required"));
        return;
    }

    try {
        const auto res = inventoryService_->setDeductionStage(
            *auth.context, (*json)["deductionStage"].asString());
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Inventory deduction policy updated";
        body["deductionStage"] = *res.data;
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("updateSettings failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update inventory settings"));
    }
}

void InventoryController::listIngredients(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }

    const std::string lowQ = req->getParameter("lowStockOnly");
    const std::string actQ = req->getParameter("activeOnly");
    const bool lowOnly = (lowQ == "true" || lowQ == "1");
    const bool activeOnly = (actQ == "true" || actQ == "1");

    try {
        const auto res = inventoryService_->listIngredients(*auth.context, lowOnly, activeOnly);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& ing : *res.data) {
            arr.append(dto::ingredientToJson(ing));
        }
        Json::Value body;
        body["ingredients"] = std::move(arr);
        body["count"] = static_cast<Json::UInt64>(res.data->size());
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("listIngredients failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list ingredients"));
    }
}

void InventoryController::createIngredient(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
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
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    services::CreateIngredientRequest input;
    if (!json->isMember("name") || !(*json)["name"].isString() ||
        !json->isMember("unit") || !(*json)["unit"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "Fields 'name' and 'unit' are required strings"));
        return;
    }
    input.name = (*json)["name"].asString();
    input.unit = (*json)["unit"].asString();

    std::string err;
    if (!readOptionalString(*json, "category", input.category, err) ||
        !readOptionalDecimalString(*json, "currentQuantity", 3, input.currentQuantity, err) ||
        !readOptionalDecimalString(*json, "lowStockThreshold", 3, input.lowStockThreshold, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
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
        const auto res = inventoryService_->createIngredient(*auth.context, input);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Ingredient created";
        body["ingredient"] = dto::ingredientToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("createIngredient failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create ingredient"));
    }
}

void InventoryController::updateIngredient(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string ingredientId) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(ingredientId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_INGREDIENT_ID",
                           "ingredientId must be a positive integer"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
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
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    services::UpdateIngredientRequest input;
    std::string err;
    if (!readOptionalString(*json, "name", input.name, err) ||
        !readOptionalString(*json, "unit", input.unit, err) ||
        !readOptionalDecimalString(*json, "lowStockThreshold", 3, input.lowStockThreshold, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (json->isMember("category")) {
        if ((*json)["category"].isNull()) {
            input.clearCategory = true;
        } else if ((*json)["category"].isString()) {
            input.category = (*json)["category"].asString();
        } else {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'category' must be a string or null"));
            return;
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
        const auto res = inventoryService_->updateIngredient(*auth.context, parsedId, input);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Ingredient updated";
        body["ingredient"] = dto::ingredientToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("updateIngredient failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update ingredient"));
    }
}

void InventoryController::listLowStock(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    try {
        const auto res = inventoryService_->listIngredients(*auth.context, true, true);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& ing : *res.data) {
            arr.append(dto::ingredientToJson(ing));
        }
        Json::Value body;
        body["ingredients"] = std::move(arr);
        body["count"] = static_cast<Json::UInt64>(res.data->size());
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("listLowStock failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list low-stock ingredients"));
    }
}

void InventoryController::listTransactions(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }

    std::optional<std::uint64_t> ingredientId;
    const std::string ingParam = req->getParameter("ingredientId");
    if (!ingParam.empty()) {
        std::uint64_t parsed = 0;
        if (!parsePositiveUInt64(ingParam, parsed)) {
            callback(jsonError(drogon::k400BadRequest, "INVALID_INGREDIENT_ID",
                               "ingredientId query parameter must be positive"));
            return;
        }
        ingredientId = parsed;
    }
    std::optional<std::string> txType;
    const std::string typeParam = req->getParameter("type");
    if (!typeParam.empty()) {
        txType = typeParam;
    }

    try {
        const auto res = inventoryService_->listTransactions(*auth.context, ingredientId, txType);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& t : *res.data) {
            arr.append(dto::inventoryTxToJson(t));
        }
        Json::Value body;
        body["transactions"] = std::move(arr);
        body["count"] = static_cast<Json::UInt64>(res.data->size());
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("listTransactions failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list inventory transactions"));
    }
}

void InventoryController::adjustStock(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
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
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    services::StockTransactionRequest input;
    std::string err;
    if (!readPositiveUInt64Field(*json, "ingredientId", input.ingredientId, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (!json->isMember("transactionType") || !(*json)["transactionType"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "Field 'transactionType' must be a string"));
        return;
    }
    input.transactionType = (*json)["transactionType"].asString();

    if (!readOptionalDecimalString(*json, "quantityDelta", 3, input.quantityDelta, err) ||
        !readOptionalDecimalString(*json, "quantity", 3, input.quantity, err) ||
        !readOptionalString(*json, "referenceType", input.referenceType, err) ||
        !readOptionalString(*json, "notes", input.notes, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (json->isMember("referenceId") && !(*json)["referenceId"].isNull()) {
        std::uint64_t refId = 0;
        if (!readPositiveUInt64Field(*json, "referenceId", refId, err)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
            return;
        }
        input.referenceId = refId;
    }

    try {
        const auto res = inventoryService_->adjustStock(*auth.context, input);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Stock transaction recorded";
        body["ingredient"] = dto::ingredientToJson(res.data->ingredient);
        body["transaction"] = dto::inventoryTxToJson(res.data->transaction);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("adjustStock failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to record stock transaction"));
    }
}

void InventoryController::upsertRecipe(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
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
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    std::uint64_t menuItemId = 0;
    std::string err;
    if (!readPositiveUInt64Field(*json, "menuItemId", menuItemId, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }

    std::vector<services::RecipeEntryRequest> entries;
    bool replaceAll = false;
    if (json->isMember("ingredients")) {
        if (!(*json)["ingredients"].isArray()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'ingredients' must be an array"));
            return;
        }
        replaceAll = true;
        if (json->isMember("replace") && (*json)["replace"].isBool()) {
            replaceAll = (*json)["replace"].asBool();
        }
        for (const auto& item : (*json)["ingredients"]) {
            if (!item.isObject()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Each recipe entry must be a JSON object"));
                return;
            }
            services::RecipeEntryRequest entry;
            if (!readPositiveUInt64Field(item, "ingredientId", entry.ingredientId, err)) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
                return;
            }
            std::optional<std::string> qtyStr;
            if (!readOptionalDecimalString(item, "quantityRequired", 3, qtyStr, err) ||
                !qtyStr.has_value()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   err.empty() ? "Field 'quantityRequired' is required" : err));
                return;
            }
            entry.quantityRequired = *qtyStr;
            entries.push_back(std::move(entry));
        }
    } else {
        services::RecipeEntryRequest single;
        if (!readPositiveUInt64Field(*json, "ingredientId", single.ingredientId, err)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
            return;
        }
        std::optional<std::string> qtyStr;
        if (!readOptionalDecimalString(*json, "quantityRequired", 3, qtyStr, err) ||
            !qtyStr.has_value()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               err.empty() ? "Field 'quantityRequired' is required" : err));
            return;
        }
        single.quantityRequired = *qtyStr;
        entries.push_back(std::move(single));
    }

    try {
        const auto res =
            inventoryService_->upsertRecipe(*auth.context, menuItemId, entries, replaceAll);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& r : *res.data) {
            arr.append(dto::recipeIngredientToJson(r));
        }
        Json::Value body;
        body["message"] = "Recipe saved";
        body["menuItemId"] = static_cast<Json::UInt64>(menuItemId);
        body["ingredients"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("upsertRecipe failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to save recipe"));
    }
}

void InventoryController::getRecipe(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string menuItemId) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    std::uint64_t parsedItemId = 0;
    if (!parsePositiveUInt64(menuItemId, parsedItemId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_MENU_ITEM_ID",
                           "menuItemId must be positive"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    try {
        const auto res = inventoryService_->getRecipe(*auth.context, parsedItemId);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& r : *res.data) {
            arr.append(dto::recipeIngredientToJson(r));
        }
        Json::Value body;
        body["menuItemId"] = static_cast<Json::UInt64>(parsedItemId);
        body["ingredients"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("getRecipe failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to fetch recipe"));
    }
}

void InventoryController::replaceRecipe(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string menuItemId) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    std::uint64_t parsedItemId = 0;
    if (!parsePositiveUInt64(menuItemId, parsedItemId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_MENU_ITEM_ID",
                           "menuItemId must be positive"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject() || !json->isMember("ingredients") ||
        !(*json)["ingredients"].isArray()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "JSON body must include an 'ingredients' array"));
        return;
    }

    std::vector<services::RecipeEntryRequest> entries;
    std::string err;
    for (const auto& item : (*json)["ingredients"]) {
        if (!item.isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Each recipe entry must be a JSON object"));
            return;
        }
        services::RecipeEntryRequest entry;
        if (!readPositiveUInt64Field(item, "ingredientId", entry.ingredientId, err)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
            return;
        }
        std::optional<std::string> qtyStr;
        if (!readOptionalDecimalString(item, "quantityRequired", 3, qtyStr, err) ||
            !qtyStr.has_value()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               err.empty() ? "Field 'quantityRequired' is required" : err));
            return;
        }
        entry.quantityRequired = *qtyStr;
        entries.push_back(std::move(entry));
    }

    try {
        const auto res = inventoryService_->upsertRecipe(*auth.context, parsedItemId, entries, true);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& r : *res.data) {
            arr.append(dto::recipeIngredientToJson(r));
        }
        Json::Value body;
        body["message"] = "Recipe replaced";
        body["menuItemId"] = static_cast<Json::UInt64>(parsedItemId);
        body["ingredients"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("replaceRecipe failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to replace recipe"));
    }
}

void InventoryController::deleteRecipeIngredient(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string menuItemId,
    std::string ingredientId) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    std::uint64_t parsedItemId = 0;
    std::uint64_t parsedIngId = 0;
    if (!parsePositiveUInt64(menuItemId, parsedItemId) ||
        !parsePositiveUInt64(ingredientId, parsedIngId)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "menuItemId and ingredientId must be positive integers"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto res = inventoryService_->deleteRecipeIngredient(*auth.context, parsedItemId,
                                                                   parsedIngId);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Recipe ingredient removed";
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "InventoryController", std::string("deleteRecipeIngredient failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to delete recipe ingredient"));
    }
}

void InventoryController::listSuppliers(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    try {
        const auto res = inventoryService_->listSuppliers(*auth.context);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& s : *res.data) {
            arr.append(dto::supplierToJson(s));
        }
        Json::Value body;
        body["suppliers"] = std::move(arr);
        body["count"] = static_cast<Json::UInt64>(res.data->size());
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("listSuppliers failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list suppliers"));
    }
}

void InventoryController::createSupplier(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject() || !json->isMember("name") || !(*json)["name"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "JSON body with string 'name' is required"));
        return;
    }
    services::CreateSupplierRequest input;
    input.name = (*json)["name"].asString();
    std::string err;
    if (!readOptionalString(*json, "phone", input.phone, err) ||
        !readOptionalString(*json, "email", input.email, err) ||
        !readOptionalString(*json, "address", input.address, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    try {
        const auto res = inventoryService_->createSupplier(*auth.context, input);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Supplier created";
        body["supplier"] = dto::supplierToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("createSupplier failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create supplier"));
    }
}

void InventoryController::updateSupplier(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string supplierId) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(supplierId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_SUPPLIER_ID",
                           "supplierId must be positive"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }
    services::UpdateSupplierRequest input;
    std::string err;
    if (!readOptionalString(*json, "name", input.name, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (json->isMember("phone")) {
        if ((*json)["phone"].isNull()) {
            input.clearPhone = true;
        } else if ((*json)["phone"].isString()) {
            input.phone = (*json)["phone"].asString();
        } else {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'phone' must be a string or null"));
            return;
        }
    }
    if (json->isMember("email")) {
        if ((*json)["email"].isNull()) {
            input.clearEmail = true;
        } else if ((*json)["email"].isString()) {
            input.email = (*json)["email"].asString();
        } else {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'email' must be a string or null"));
            return;
        }
    }
    if (json->isMember("address")) {
        if ((*json)["address"].isNull()) {
            input.clearAddress = true;
        } else if ((*json)["address"].isString()) {
            input.address = (*json)["address"].asString();
        } else {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'address' must be a string or null"));
            return;
        }
    }
    try {
        const auto res = inventoryService_->updateSupplier(*auth.context, parsedId, input);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Supplier updated";
        body["supplier"] = dto::supplierToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("updateSupplier failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update supplier"));
    }
}

void InventoryController::listPurchaseOrders(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    std::optional<std::string> status;
    const std::string stParam = req->getParameter("status");
    if (!stParam.empty()) {
        status = stParam;
    }
    try {
        const auto res = inventoryService_->listPurchaseOrders(*auth.context, status);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& po : *res.data) {
            arr.append(dto::purchaseOrderToJson(po));
        }
        Json::Value body;
        body["purchaseOrders"] = std::move(arr);
        body["count"] = static_cast<Json::UInt64>(res.data->size());
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("listPurchaseOrders failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list purchase orders"));
    }
}

void InventoryController::createPurchaseOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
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
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    services::CreatePurchaseOrderRequest input;
    std::string err;
    if (!readPositiveUInt64Field(*json, "supplierId", input.supplierId, err) ||
        !readOptionalString(*json, "status", input.status, err)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
        return;
    }
    if (!json->isMember("items") || !(*json)["items"].isArray()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "Field 'items' array is required"));
        return;
    }
    for (const auto& item : (*json)["items"]) {
        if (!item.isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Each purchase order item must be an object"));
            return;
        }
        services::PurchaseOrderItemRequest poItem;
        if (!readPositiveUInt64Field(item, "ingredientId", poItem.ingredientId, err)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", err));
            return;
        }
        std::optional<std::string> qtyStr;
        std::optional<std::string> costStr;
        if (!readOptionalDecimalString(item, "quantity", 3, qtyStr, err) || !qtyStr.has_value()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               err.empty() ? "Field 'quantity' is required" : err));
            return;
        }
        if (!readOptionalDecimalString(item, "unitCost", 2, costStr, err) || !costStr.has_value()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               err.empty() ? "Field 'unitCost' is required" : err));
            return;
        }
        poItem.quantity = *qtyStr;
        poItem.unitCost = *costStr;
        input.items.push_back(std::move(poItem));
    }

    try {
        const auto res = inventoryService_->createPurchaseOrder(*auth.context, input);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Purchase order created";
        body["purchaseOrder"] = dto::purchaseOrderToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("createPurchaseOrder failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create purchase order"));
    }
}

void InventoryController::receivePurchaseOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string poId) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(poId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_PO_ID",
                           "purchaseOrderId must be positive"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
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
        const auto res = inventoryService_->receivePurchaseOrder(*auth.context, parsedId);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Purchase order received and stock updated";
        body["purchaseOrder"] = dto::purchaseOrderToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("receivePurchaseOrder failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to receive purchase order"));
    }
}

void InventoryController::cancelPurchaseOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string poId) const {
    if (!tenantMiddleware_ || !inventoryService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Inventory controller not initialized"));
        return;
    }
    std::uint64_t parsedId = 0;
    if (!parsePositiveUInt64(poId, parsedId)) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_PO_ID",
                           "purchaseOrderId must be positive"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kInventoryManage);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    try {
        const auto res = inventoryService_->cancelPurchaseOrder(*auth.context, parsedId);
        if (!res.ok) {
            callback(mapInventoryError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = "Purchase order cancelled";
        body["purchaseOrder"] = dto::purchaseOrderToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("InventoryController",
                                        std::string("cancelPurchaseOrder failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to cancel purchase order"));
    }
}

}  // namespace restaurant::controllers
