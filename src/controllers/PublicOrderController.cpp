#include "controllers/PublicOrderController.h"

#include "middleware/TenantMiddleware.h"
#include "utils/Logger.h"

#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<services::PublicOrderService> PublicOrderController::publicOrderService_{nullptr};
std::shared_ptr<middleware::RateLimiter> PublicOrderController::rateLimiter_{nullptr};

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

bool checkRateLimit(const drogon::HttpRequestPtr& req,
                    const std::shared_ptr<middleware::RateLimiter>& limiter,
                    const std::string& bucket,
                    std::function<void(const drogon::HttpResponsePtr&)>& callback) {
    if (!limiter) {
        return true;
    }
    const std::string key = bucket + ":" + req->getPeerAddr().toIp();
    if (!limiter->allow(key)) {
        callback(jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                           "Too many requests. Please slow down."));
        return false;
    }
    return true;
}

drogon::HttpResponsePtr mapPublicOrderError(services::PublicOrderErrorCode code,
                                            const std::string& message) {
    using services::PublicOrderErrorCode;
    switch (code) {
        case PublicOrderErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case PublicOrderErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "NOT_FOUND", message);
        case PublicOrderErrorCode::InvalidQrOrSession:
            return jsonError(drogon::k401Unauthorized, "INVALID_QR_OR_SESSION", message);
        case PublicOrderErrorCode::SessionExpired:
            return jsonError(drogon::k401Unauthorized, "SESSION_EXPIRED", message);
        case PublicOrderErrorCode::SessionClosed:
            return jsonError(drogon::k409Conflict, "SESSION_CLOSED", message);
        case PublicOrderErrorCode::ItemUnavailable:
            return jsonError(drogon::k409Conflict, "ITEM_UNAVAILABLE", message);
        case PublicOrderErrorCode::IdempotencyConflict:
            return jsonError(drogon::k409Conflict, "IDEMPOTENCY_CONFLICT", message);
        case PublicOrderErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected order error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected order error");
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

Json::Value orderToJson(const models::OrderRecord& o) {
    Json::Value j;
    j["orderId"] = static_cast<Json::UInt64>(o.orderId);
    j["restaurantId"] = static_cast<Json::UInt64>(o.restaurantId);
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

    Json::Value itemsArr(Json::arrayValue);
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
        Json::Value addonsArr(Json::arrayValue);
        for (const auto& a : it.addons) {
            Json::Value aj;
            if (a.addonId.has_value()) {
                aj["addonId"] = static_cast<Json::UInt64>(*a.addonId);
            }
            aj["addonName"] = a.addonNameSnapshot;
            aj["price"] = a.priceSnapshot;
            addonsArr.append(std::move(aj));
        }
        ij["addons"] = std::move(addonsArr);
        itemsArr.append(std::move(ij));
    }
    j["items"] = std::move(itemsArr);

    Json::Value histArr(Json::arrayValue);
    for (const auto& h : o.statusHistory) {
        Json::Value hj;
        if (h.oldStatus.has_value()) {
            hj["oldStatus"] = *h.oldStatus;
        }
        hj["newStatus"] = h.newStatus;
        if (h.reason.has_value()) {
            hj["reason"] = *h.reason;
        }
        hj["createdAt"] = h.createdAt;
        histArr.append(std::move(hj));
    }
    j["statusHistory"] = std::move(histArr);
    return j;
}

}  // namespace

void PublicOrderController::setDependencies(
    std::shared_ptr<services::PublicOrderService> publicOrderService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    publicOrderService_ = std::move(publicOrderService);
    rateLimiter_ = std::move(rateLimiter);
}

void PublicOrderController::getMenu(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string slug) const {
    if (!checkRateLimit(req, rateLimiter_, "public:menu", callback)) {
        return;
    }
    if (!publicOrderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Public order service is not configured"));
        return;
    }

    try {
        const auto res = publicOrderService_->getPublicMenu(slug);
        if (!res.ok || !res.data.has_value()) {
            callback(mapPublicOrderError(res.errorCode, res.message));
            return;
        }

        const auto& m = *res.data;
        Json::Value body;
        body["restaurant"]["slug"] = m.slug;
        body["restaurant"]["restaurantName"] = m.restaurantName;
        body["restaurant"]["restaurantType"] = m.restaurantType;
        if (m.logoUrl.has_value()) {
            body["restaurant"]["logoUrl"] = *m.logoUrl;
        }
        body["restaurant"]["currency"] = m.currency;
        body["restaurant"]["taxRatePercent"] = m.taxRatePercent;

        Json::Value cats(Json::arrayValue);
        for (const auto& c : m.categories) {
            Json::Value cj;
            cj["categoryId"] = static_cast<Json::UInt64>(c.categoryId);
            cj["name"] = c.name;
            cj["displayOrder"] = c.displayOrder;
            Json::Value itemsArr(Json::arrayValue);
            for (const auto& it : c.items) {
                Json::Value ij;
                ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
                ij["name"] = it.name;
                if (it.description.has_value()) {
                    ij["description"] = *it.description;
                }
                ij["price"] = it.price;
                if (it.imageUrl.has_value()) {
                    ij["imageUrl"] = *it.imageUrl;
                }
                ij["availabilityStatus"] = it.availabilityStatus;
                ij["dietaryLabel"] = it.dietaryLabel;

                Json::Value vars(Json::arrayValue);
                for (const auto& v : it.variants) {
                    Json::Value vj;
                    vj["variantId"] = static_cast<Json::UInt64>(v.variantId);
                    vj["name"] = v.name;
                    vj["priceDelta"] = v.priceDelta;
                    vars.append(std::move(vj));
                }
                ij["variants"] = std::move(vars);

                Json::Value addons(Json::arrayValue);
                for (const auto& a : it.addOns) {
                    Json::Value aj;
                    aj["addonId"] = static_cast<Json::UInt64>(a.addonId);
                    aj["name"] = a.name;
                    aj["price"] = a.price;
                    addons.append(std::move(aj));
                }
                ij["addOns"] = std::move(addons);
                itemsArr.append(std::move(ij));
            }
            cj["items"] = std::move(itemsArr);
            cats.append(std::move(cj));
        }
        body["categories"] = std::move(cats);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PublicOrderController",
                                        std::string("getMenu error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load public menu"));
    }
}

void PublicOrderController::openTableSession(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string slug) const {
    if (!checkRateLimit(req, rateLimiter_, "public:session", callback)) {
        return;
    }
    if (!publicOrderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Public order service is not configured"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }
    std::optional<std::string> qrToken;
    std::string fieldErr;
    if (!readOptionalString(*json, "qrToken", qrToken, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto headerQr = req->getHeader("X-QR-Token");
        const auto res = publicOrderService_->openTableSession(
            slug, headerQr.empty() ? qrToken.value_or("") : headerQr);
        if (!res.ok || !res.data.has_value()) {
            callback(mapPublicOrderError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["sessionToken"] = res.data->sessionToken;
        body["session"]["sessionId"] = static_cast<Json::UInt64>(res.data->session.sessionId);
        body["session"]["tableId"] = static_cast<Json::UInt64>(res.data->session.tableId);
        body["session"]["tableName"] = res.data->session.tableName;
        body["session"]["status"] = res.data->session.status;
        body["session"]["openedAt"] = res.data->session.openedAt;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PublicOrderController",
                                        std::string("openTableSession error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to open dining session"));
    }
}

void PublicOrderController::placeOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string slug) const {
    if (!checkRateLimit(req, rateLimiter_, "public:order", callback)) {
        return;
    }
    if (!publicOrderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Public order service is not configured"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    services::PublicOrderPlaceRequest orderReq;
    orderReq.slug = slug;

    const std::string headerSession = req->getHeader("X-Session-Token");
    if (!headerSession.empty()) {
        orderReq.sessionToken = headerSession;
    }
    const std::string recoveryToken = req->getHeader("X-Order-Recovery-Token");
    if (!recoveryToken.empty()) {
        orderReq.recoveryToken = recoveryToken;
    }
    const std::string headerIdem = req->getHeader("Idempotency-Key");
    if (!headerIdem.empty()) {
        orderReq.idempotencyKey = headerIdem;
    }

    std::string fieldErr;
    if (!readOptionalString(*json, "sessionToken", orderReq.sessionToken, fieldErr) ||
        !readOptionalString(*json, "qrToken", orderReq.qrToken, fieldErr) ||
        !readOptionalString(*json, "idempotencyKey", orderReq.idempotencyKey, fieldErr) ||
        !readOptionalString(*json, "notes", orderReq.notes, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    const auto headerQr = req->getHeader("X-QR-Token");
    if (!headerQr.empty()) {
        orderReq.qrToken = headerQr;
    }

    if (json->isMember("customer") && !(*json)["customer"].isNull()) {
        const auto& cj = (*json)["customer"];
        if (!cj.isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "customer must be an object"));
            return;
        }
        models::CustomerContactInput cust;
        std::optional<std::string> cname;
        if (!readOptionalString(cj, "name", cname, fieldErr) ||
            !readOptionalString(cj, "phone", cust.phone, fieldErr) ||
            !readOptionalString(cj, "email", cust.email, fieldErr)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
            return;
        }
        cust.name = cname.value_or("");
        orderReq.customer = std::move(cust);
    }

    if (!json->isMember("items") || !(*json)["items"].isArray()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "items array is required"));
        return;
    }

    for (const auto& ij : (*json)["items"]) {
        if (!ij.isObject()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Each item entry must be an object"));
            return;
        }
        if (!ij.isMember("itemId") || ij["itemId"].isBool() ||
            !ij["itemId"].isIntegral() || ij["itemId"].asInt64() <= 0) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "itemId must be a positive integer"));
            return;
        }
        if (!ij.isMember("quantity") || ij["quantity"].isBool() ||
            !ij["quantity"].isIntegral() || ij["quantity"].asInt64() <= 0) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "quantity must be a positive integer"));
            return;
        }
        models::PlaceOrderItemInput itemIn;
        itemIn.itemId = static_cast<std::uint64_t>(ij["itemId"].asInt64());
        itemIn.quantity = static_cast<std::uint32_t>(ij["quantity"].asInt64());
        if (ij.isMember("variantId") && !ij["variantId"].isNull()) {
            if (ij["variantId"].isBool() || !ij["variantId"].isIntegral() ||
                ij["variantId"].asInt64() <= 0) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "variantId must be a positive integer"));
                return;
            }
            itemIn.variantId = static_cast<std::uint64_t>(ij["variantId"].asInt64());
        }
        if (ij.isMember("addonIds") && !ij["addonIds"].isNull()) {
            if (!ij["addonIds"].isArray()) {
                callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                   "addonIds must be an array"));
                return;
            }
            for (const auto& aj : ij["addonIds"]) {
                if (aj.isBool() || !aj.isIntegral() || aj.asInt64() <= 0) {
                    callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                                       "Each addonId must be a positive integer"));
                    return;
                }
                itemIn.addonIds.push_back(static_cast<std::uint64_t>(aj.asInt64()));
            }
        }
        if (!readOptionalString(ij, "notes", itemIn.notes, fieldErr)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
            return;
        }
        orderReq.items.push_back(std::move(itemIn));
    }

    try {
        const auto res = publicOrderService_->placeOrder(orderReq);
        if (!res.ok || !res.data.has_value()) {
            callback(mapPublicOrderError(res.errorCode, res.message));
            return;
        }
        if (res.data->isReplay) {
            Json::CharReaderBuilder builder;
            const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
            Json::Value body;
            const auto& json = res.data->replayJson;
            if (!reader->parse(json.data(), json.data() + json.size(), &body, nullptr) ||
                !body.isObject()) {
                throw std::runtime_error("Invalid stored public order response");
            }
            if (res.data->sessionToken) {
                body["sessionToken"] = *res.data->sessionToken;
            }
            auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
            resp->setStatusCode(static_cast<drogon::HttpStatusCode>(res.data->replayStatus));
            resp->addHeader("Cache-Control", "no-store");
            resp->addHeader("Idempotency-Replayed", "true");
            callback(resp);
            return;
        }

        Json::Value body;
        body["message"] = res.message;
        if (res.data->sessionToken.has_value()) {
            body["sessionToken"] = *res.data->sessionToken;
        }
        body["order"] = orderToJson(*res.data->order);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PublicOrderController",
                                        std::string("placeOrder error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to place order"));
    }
}

void PublicOrderController::getOrder(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string slug,
    std::string orderId) const {
    callback = [deliver = std::move(callback)](const drogon::HttpResponsePtr& response) {
        response->addHeader("Cache-Control", "no-store");
        deliver(response);
    };
    const auto& params = req->getParameters();
    if (params.contains("sessionToken") || params.contains("token") ||
        params.contains("qr") || params.contains("qrToken")) {
        callback(jsonError(drogon::k400BadRequest, "CREDENTIAL_IN_QUERY",
                           "Use the X-Session-Token header for tracking credentials"));
        return;
    }
    if (!checkRateLimit(req, rateLimiter_, "public:order_read", callback)) {
        return;
    }
    if (!publicOrderService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Public order service is not configured"));
        return;
    }

    const auto parsedOrderId = middleware::TenantMiddleware::parsePositiveId(orderId);
    if (!parsedOrderId.has_value()) {
        callback(jsonError(drogon::k404NotFound, "NOT_FOUND", "Order not found"));
        return;
    }

    const auto& sessionToken = req->getHeader("X-Session-Token");

    try {
        const auto res =
            publicOrderService_->getOrder(slug, *parsedOrderId, sessionToken);
        if (!res.ok || !res.data.has_value()) {
            callback(mapPublicOrderError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["order"] = orderToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("PublicOrderController",
                                        std::string("getOrder error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load order"));
    }
}

}  // namespace restaurant::controllers
