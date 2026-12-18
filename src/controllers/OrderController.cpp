#include "controllers/OrderController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> OrderController::tenantMiddleware_{nullptr};
std::shared_ptr<services::OrderService> OrderController::orderService_{nullptr};
std::shared_ptr<middleware::RateLimiter> OrderController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapOrderError(services::OrderErrorCode code,
                                      const std::string& message) {
    using services::OrderErrorCode;
    switch (code) {
        case OrderErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case OrderErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case OrderErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "ORDER_NOT_FOUND", message);
        case OrderErrorCode::InvalidTransition:
            return jsonError(drogon::k409Conflict, "INVALID_ORDER_TRANSITION", message);
        case OrderErrorCode::ItemUnavailable:
            return jsonError(drogon::k409Conflict, "ITEM_UNAVAILABLE", message);
        case OrderErrorCode::InsufficientStock:
            return jsonError(drogon::k409Conflict, "INSUFFICIENT_STOCK", message);
        case OrderErrorCode::IdempotencyConflict:
            return jsonError(drogon::k409Conflict, "IDEMPOTENCY_CONFLICT", message);
        case OrderErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected order error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected order error");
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

bool readOptionalPositiveUInt64(const Json::Value& obj,
                                const char* key,
                                std::optional<std::uint64_t>& out,
                                std::string& err) {
    if (!obj.isMember(key) || obj[key].isNull()) {
        return true;
    }
    const auto& v = obj[key];
    if (v.isBool() || !v.isIntegral() || v.asInt64() <= 0) {
        err = std::string("Field '") + key + "' must be a positive integer";
        return false;
    }
    out = static_cast<std::uint64_t>(v.asInt64());
    return true;
}

Json::Value orderToJson(const models::OrderRecord& o) {
    Json::Value j;
    j["orderId"] = static_cast<Json::UInt64>(o.orderId);
    j["restaurantId"] = static_cast<Json::UInt64>(o.restaurantId);
    if (o.customerId.has_value()) {
        j["customerId"] = static_cast<Json::UInt64>(*o.customerId);
    }
    if (o.tableId.has_value()) {
        j["tableId"] = static_cast<Json::UInt64>(*o.tableId);
    }
    if (o.tableName.has_value()) {
        j["tableName"] = *o.tableName;
    }
    if (o.sessionId.has_value()) {
        j["sessionId"] = static_cast<Json::UInt64>(*o.sessionId);
    }
    j["orderNumber"] = o.orderNumber;
    j["orderSource"] = o.orderSource;
    j["status"] = o.status;
    j["paymentStatus"] = o.paymentStatus;
    j["subtotal"] = o.subtotal;
    j["taxAmount"] = o.taxAmount;
    j["discountAmount"] = o.discountAmount;
    j["totalAmount"] = o.totalAmount;
    j["currency"] = o.currency;
    if (o.notes.has_value()) {
        j["notes"] = *o.notes;
    }
    j["createdAt"] = o.createdAt;
    j["updatedAt"] = o.updatedAt;

    Json::Value itemsJson(Json::arrayValue);
    for (const auto& it : o.items) {
        Json::Value ij;
        ij["orderItemId"] = static_cast<Json::UInt64>(it.orderItemId);
        ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
        if (it.variantId.has_value()) {
            ij["variantId"] = static_cast<Json::UInt64>(*it.variantId);
        }
        ij["itemName"] = it.itemNameSnapshot;
        if (it.variantNameSnapshot.has_value()) {
            ij["variantName"] = *it.variantNameSnapshot;
        }
        ij["unitPrice"] = it.unitPriceSnapshot;
        ij["quantity"] = it.quantity;
        ij["lineTotal"] = it.lineTotal;
        if (it.notes.has_value()) {
            ij["notes"] = *it.notes;
        }
        Json::Value addonsJson(Json::arrayValue);
        for (const auto& ad : it.addons) {
            Json::Value aj;
            aj["orderItemAddonId"] = static_cast<Json::UInt64>(ad.orderItemAddonId);
            if (ad.addonId.has_value()) {
                aj["addonId"] = static_cast<Json::UInt64>(*ad.addonId);
            }
            aj["addonName"] = ad.addonNameSnapshot;
            aj["price"] = ad.priceSnapshot;
            addonsJson.append(aj);
        }
        ij["addons"] = addonsJson;
        itemsJson.append(ij);
    }
    j["items"] = itemsJson;

    Json::Value histJson(Json::arrayValue);
    for (const auto& h : o.statusHistory) {
        Json::Value hj;
        hj["historyId"] = static_cast<Json::UInt64>(h.historyId);
        if (h.oldStatus.has_value()) {
            hj["oldStatus"] = *h.oldStatus;
        }
        hj["newStatus"] = h.newStatus;
        if (h.changedByUserId.has_value()) {
            hj["changedByUserId"] = static_cast<Json::UInt64>(*h.changedByUserId);
        }
        if (h.reason.has_value()) {
            hj["reason"] = *h.reason;
        }
        hj["createdAt"] = h.createdAt;
        histJson.append(hj);
    }
    j["statusHistory"] = histJson;
    return j;
}

}  // namespace

void OrderController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::OrderService> orderService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    orderService_ = std::move(orderService);
    rateLimiter_ = std::move(rateLimiter);
}

void OrderController::listOrders(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !orderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Order controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto& ctx = *auth.context;

    std::optional<std::string> statusFilter;
    const std::string rawStatus = req->getParameter("status");
    if (!rawStatus.empty()) {
        statusFilter = rawStatus;
    }

    std::optional<std::uint64_t> tableIdFilter;
    const std::string rawTableId = req->getParameter("tableId");
    if (!rawTableId.empty()) {
        std::uint64_t parsed = 0;
        if (!parsePositiveUInt64(rawTableId, parsed)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "tableId query parameter must be a positive integer"));
            return;
        }
        tableIdFilter = parsed;
    }

    try {
        const auto res = orderService_->listOrders(ctx, statusFilter, tableIdFilter);
        if (!res.ok || !res.data.has_value()) {
            callback(mapOrderError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["orders"] = Json::Value(Json::arrayValue);
        for (const auto& o : *res.data) {
            out["orders"].append(orderToJson(o));
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("OrderController",
                                        std::string("listOrders error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to list orders"));
    }
}

void OrderController::createOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !orderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Order controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersCreate);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto& ctx = *auth.context;

    if (rateLimiter_) {
        const std::string key = "staff_order:" + std::to_string(ctx.restaurantId) + ":" +
                                std::to_string(ctx.userId);
        if (!rateLimiter_->allow(key)) {
            callback(jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                               "Too many order requests. Please slow down."));
            return;
        }
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    services::StaffOrderCreateRequest payload;
    std::string fieldErr;
    if (!readOptionalPositiveUInt64(*json, "tableId", payload.tableId, fieldErr) ||
        !readOptionalPositiveUInt64(*json, "sessionId", payload.sessionId, fieldErr) ||
        !readOptionalString(*json, "orderSource", payload.orderSource, fieldErr) ||
        !readOptionalString(*json, "notes", payload.notes, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    const std::string idemHeader = req->getHeader("idempotency-key");
    if (!idemHeader.empty()) {
        payload.idempotencyKey = idemHeader;
    } else if (!readOptionalString(*json, "idempotencyKey", payload.idempotencyKey, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    if (json->isMember("customer") && !(*json)["customer"].isNull()) {
        const auto& cj = (*json)["customer"];
        if (!cj.isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Field 'customer' must be an object"));
            return;
        }
        models::CustomerContactInput cust;
        std::optional<std::string> nameOpt;
        if (!readOptionalString(cj, "name", nameOpt, fieldErr) ||
            !readOptionalString(cj, "phone", cust.phone, fieldErr) ||
            !readOptionalString(cj, "email", cust.email, fieldErr)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
            return;
        }
        if (!nameOpt.has_value()) {
            if (!readOptionalString(cj, "fullName", nameOpt, fieldErr)) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
                return;
            }
        }
        cust.name = nameOpt.value_or("");
        payload.customer = std::move(cust);
    }

    if (!json->isMember("items") || !(*json)["items"].isArray()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "Field 'items' must be an array"));
        return;
    }

    for (const auto& ij : (*json)["items"]) {
        if (!ij.isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Each entry in 'items' must be an object"));
            return;
        }
        if (!ij.isMember("itemId") || ij["itemId"].isBool() || !ij["itemId"].isIntegral() ||
            ij["itemId"].asInt64() <= 0) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Each item must have a positive integer itemId"));
            return;
        }

        models::PlaceOrderItemInput line;
        line.itemId = static_cast<std::uint64_t>(ij["itemId"].asInt64());

        if (ij.isMember("variantId") && !ij["variantId"].isNull()) {
            if (ij["variantId"].isBool() || !ij["variantId"].isIntegral() ||
                ij["variantId"].asInt64() <= 0) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Field 'variantId' must be a positive integer"));
                return;
            }
            line.variantId = static_cast<std::uint64_t>(ij["variantId"].asInt64());
        }

        if (ij.isMember("quantity")) {
            if (ij["quantity"].isBool() || !ij["quantity"].isIntegral() ||
                ij["quantity"].asInt64() <= 0 || ij["quantity"].asInt64() > 99) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Field 'quantity' must be an integer between 1 and 99"));
                return;
            }
            line.quantity = static_cast<std::uint32_t>(ij["quantity"].asInt64());
        }

        if (ij.isMember("addonIds") && !ij["addonIds"].isNull()) {
            if (!ij["addonIds"].isArray()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "Field 'addonIds' must be an array of integers"));
                return;
            }
            for (const auto& aj : ij["addonIds"]) {
                if (aj.isBool() || !aj.isIntegral() || aj.asInt64() <= 0) {
                    callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                       "Each addonId must be a positive integer"));
                    return;
                }
                line.addonIds.push_back(static_cast<std::uint64_t>(aj.asInt64()));
            }
        }

        if (!readOptionalString(ij, "notes", line.notes, fieldErr)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
            return;
        }
        payload.items.push_back(std::move(line));
    }

    try {
        const auto res = orderService_->createStaffOrder(ctx, payload);
        if (!res.ok || !res.data.has_value()) {
            callback(mapOrderError(res.errorCode, res.message));
            return;
        }
        if (res.data->isReplay) {
            auto resp = drogon::HttpResponse::newHttpResponse();
            resp->setStatusCode(static_cast<drogon::HttpStatusCode>(res.data->replayStatus));
            resp->setContentTypeCode(drogon::CT_APPLICATION_JSON);
            resp->addHeader("Idempotency-Replayed", "true");
            resp->setBody(res.data->replayJson);
            callback(resp);
            return;
        }

        Json::Value out;
        out["order"] = orderToJson(*res.data->order);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(out);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("OrderController",
                                        std::string("createOrder error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to create order"));
    }
}

void OrderController::getOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string orderId) const {
    if (!tenantMiddleware_ || !orderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Order controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto& ctx = *auth.context;

    std::uint64_t parsedOrderId = 0;
    if (!parsePositiveUInt64(orderId, parsedOrderId)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "orderId must be a positive integer"));
        return;
    }

    try {
        const auto res = orderService_->getOrder(ctx, parsedOrderId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapOrderError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["order"] = orderToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("OrderController",
                                        std::string("getOrder error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to fetch order"));
    }
}

void OrderController::updateOrderStatus(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string orderId) const {
    if (!tenantMiddleware_ || !orderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Order controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requireAnyPermission(
        tenantMiddleware_, req,
        {rbac::Permissions::kKitchenUpdate, rbac::Permissions::kOrdersServe,
         rbac::Permissions::kBillingManage, rbac::Permissions::kOrdersCancel});
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto& ctx = *auth.context;

    std::uint64_t parsedOrderId = 0;
    if (!parsePositiveUInt64(orderId, parsedOrderId)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "orderId must be a positive integer"));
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
    const std::string targetStatus = (*json)["status"].asString();

    std::optional<std::string> reason;
    std::string fieldErr;
    if (!readOptionalString(*json, "reason", reason, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res = orderService_->updateOrderStatus(ctx, parsedOrderId, targetStatus, reason);
        if (!res.ok || !res.data.has_value()) {
            callback(mapOrderError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["order"] = orderToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("OrderController",
                                        std::string("updateOrderStatus error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to update order status"));
    }
}

void OrderController::cancelOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string orderId) const {
    if (!tenantMiddleware_ || !orderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Order controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kOrdersCancel);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto& ctx = *auth.context;

    std::uint64_t parsedOrderId = 0;
    if (!parsePositiveUInt64(orderId, parsedOrderId)) {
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
        std::string fieldErr;
        if (!readOptionalString(*json, "reason", reason, fieldErr)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
            return;
        }
    }

    try {
        const auto res = orderService_->cancelOrder(ctx, parsedOrderId, reason);
        if (!res.ok || !res.data.has_value()) {
            callback(mapOrderError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["order"] = orderToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("OrderController",
                                        std::string("cancelOrder error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to cancel order"));
    }
}

}  // namespace restaurant::controllers
