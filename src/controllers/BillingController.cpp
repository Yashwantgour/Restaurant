#include "controllers/BillingController.h"

#include "dto/JsonSerializers.h"
#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> BillingController::tenantMiddleware_{nullptr};
std::shared_ptr<services::BillingService> BillingController::billingService_{nullptr};
std::shared_ptr<middleware::RateLimiter> BillingController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapBillingError(services::BillingErrorCode code,
                                        const std::string& message) {
    using services::BillingErrorCode;
    switch (code) {
        case BillingErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case BillingErrorCode::Unauthorized:
            return jsonError(drogon::k401Unauthorized, "INVALID_SIGNATURE", message);
        case BillingErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case BillingErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "BILLING_RESOURCE_NOT_FOUND", message);
        case BillingErrorCode::Conflict:
            return jsonError(drogon::k409Conflict, "BILLING_CONFLICT", message);
        case BillingErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected billing error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected billing error");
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

bool readOptionalMoneyField(const Json::Value& obj,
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
    if (v.isIntegral()) {
        out = std::to_string(v.asInt64());
        return true;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << v.asDouble();
    out = oss.str();
    return true;
}

bool readPositiveUInt64Field(const Json::Value& obj,
                             const char* key,
                             std::uint64_t& out,
                             std::string& err) {
    if (!obj.isMember(key) || obj[key].isBool() || !obj[key].isIntegral() ||
        obj[key].asInt64() <= 0) {
        err = std::string("Field '") + key + "' must be a positive integer";
        return false;
    }
    out = static_cast<std::uint64_t>(obj[key].asInt64());
    return true;
}

Json::Value mutationToJson(const services::PaymentMutationPayload& payload,
                           const std::string& message = "") {
    Json::Value out;
    if (!message.empty()) {
        out["message"] = message;
    }
    if (payload.idempotentReplay) {
        out["idempotentReplay"] = true;
    }
    if (!payload.providerEventStatus.empty()) {
        out["providerEventStatus"] = payload.providerEventStatus;
    }
    if (payload.payment.has_value()) {
        out["payment"] = dto::paymentToJson(*payload.payment);
    }
    if (payload.invoice.has_value()) {
        out["invoice"] = dto::invoiceToJson(*payload.invoice);
    }
    if (payload.order.has_value()) {
        out["order"] = dto::orderToJson(*payload.order);
    }
    return out;
}

Json::Value refundRequestJson(const models::RefundRequestRecord& q) {
    Json::Value j;
    j["requestId"]=static_cast<Json::UInt64>(q.requestId);
    j["paymentId"]=static_cast<Json::UInt64>(q.paymentId);
    j["requestedBy"]=static_cast<Json::UInt64>(q.requestedBy);
    if (q.decidedBy) j["decidedBy"]=static_cast<Json::UInt64>(*q.decidedBy);
    j["reason"]=q.reason;
    j["status"]=q.status;
    j["requestedAt"]=q.requestedAt;
    j["decisionNote"]=q.decisionNote;
    j["decidedAt"]=q.decidedAt;
    return j;
}

}  // namespace

void BillingController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::BillingService> billingService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    billingService_ = std::move(billingService);
    rateLimiter_ = std::move(rateLimiter);
}

void BillingController::listBillingOrders(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::optional<std::string> payStatus;
    const std::string rawPayStatus = req->getParameter("paymentStatus");
    if (!rawPayStatus.empty()) {
        payStatus = rawPayStatus;
    }

    try {
        const auto res = billingService_->listBillingOrders(*auth.context, payStatus);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["orders"] = Json::Value(Json::arrayValue);
        for (const auto& o : *res.data) {
            out["orders"].append(dto::orderToJson(o));
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("BillingController",
                                        std::string("listBillingOrders error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to load billing orders"));
    }
}

void BillingController::issueInvoice(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string orderId) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingManage);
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

    std::optional<std::string> discAmt;
    std::optional<std::string> discPct;
    const auto json = req->getJsonObject();
    if (json) {
        if (!json->isObject()) {
            callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                               "Request body must be a JSON object"));
            return;
        }
        std::string fieldErr;
        if (!readOptionalMoneyField(*json, "discountAmount", discAmt, fieldErr) ||
            !readOptionalMoneyField(*json, "discountPercent", discPct, fieldErr)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
            return;
        }
    }

    try {
        const auto res = billingService_->issueInvoice(*auth.context, *parsedId, discAmt, discPct);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["invoice"] = dto::invoiceToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("BillingController",
                                        std::string("issueInvoice error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to generate invoice"));
    }
}

void BillingController::getInvoice(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string orderId) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingRead);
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

    try {
        const auto res = billingService_->getInvoice(*auth.context, *parsedId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["invoice"] = dto::invoiceToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("BillingController",
                                        std::string("getInvoice error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to load invoice"));
    }
}

void BillingController::listPayments(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    std::optional<std::uint64_t> orderIdFilter;
    const std::string rawOrderId = req->getParameter("orderId");
    if (!rawOrderId.empty()) {
        orderIdFilter = middleware::TenantMiddleware::parsePositiveId(rawOrderId);
        if (!orderIdFilter.has_value()) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "orderId query parameter must be a positive integer"));
            return;
        }
    }

    std::optional<std::string> statusFilter;
    const std::string rawStatus = req->getParameter("status");
    if (!rawStatus.empty()) {
        statusFilter = rawStatus;
    }

    try {
        const auto res = billingService_->listPayments(*auth.context, orderIdFilter, statusFilter);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["payments"] = Json::Value(Json::arrayValue);
        for (const auto& p : *res.data) {
            out["payments"].append(dto::paymentToJson(p));
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("BillingController",
                                        std::string("listPayments error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to list payments"));
    }
}

void BillingController::createPayment(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    std::uint64_t orderId = 0;
    std::string fieldErr;
    if (!readPositiveUInt64Field(*json, "orderId", orderId, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    if (!json->isMember("method") || !(*json)["method"].isString()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "Field 'method' must be a string"));
        return;
    }
    const std::string method = (*json)["method"].asString();

    std::optional<std::string> provider;
    std::optional<std::string> amount;
    if (!readOptionalString(*json, "provider", provider, fieldErr) ||
        !readOptionalMoneyField(*json, "amount", amount, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res = billingService_->createPayment(
            *auth.context, orderId, method, provider, amount);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        auto resp = drogon::HttpResponse::newHttpJsonResponse(mutationToJson(*res.data));
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("BillingController",
                                        std::string("createPayment error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to record payment"));
    }
}

void BillingController::verifyPayment(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON",
                           "Request body must be a JSON object"));
        return;
    }

    std::uint64_t paymentId = 0;
    std::string fieldErr;
    if (!readPositiveUInt64Field(*json, "paymentId", paymentId, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    std::optional<std::string> providerEvent;
    std::optional<std::string> signature;
    if (!readOptionalString(*json, "providerEvent", providerEvent, fieldErr) ||
        !readOptionalString(*json, "signature", signature, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    if (!providerEvent || providerEvent->empty() || !signature || signature->empty()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "A signed providerEvent is required"));
        return;
    }

    try {
        const auto res = billingService_->verifyOnlinePayment(
            *auth.context, paymentId, *providerEvent, *signature);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(mutationToJson(*res.data)));
    } catch (const std::exception&) {
        utils::Logger::instance().error("BillingController",
                                        "Provider payment verification transaction failed");
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to verify payment"));
    }
}

void BillingController::webhook(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    if (rateLimiter_) {
        const std::string key = "payment_webhook:" + req->getPeerAddr().toIp();
        if (!rateLimiter_->allow(key)) {
            callback(jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                               "Too many webhook requests"));
            return;
        }
    }

    const std::string rawBody(req->body());
    const std::string sigHeader = req->getHeader("x-payment-signature");

    try {
        const auto res = billingService_->processWebhook(rawBody, sigHeader);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(
            mutationToJson(*res.data, res.message)));
    } catch (const std::exception&) {
        utils::Logger::instance().error("BillingController",
                                        "Provider webhook transaction failed");
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to process webhook"));
    }
}

void BillingController::listRefundRequests(const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError,"SERVER_MISCONFIGURED","Billing unavailable")); return;
    }
    const auto auth=rbac::RbacGuard::requirePermission(tenantMiddleware_,req,rbac::Permissions::kBillingRead);
    if (!auth.ok || !auth.context) { callback(auth.errorResponse); return; }
    try {
        const auto res=billingService_->listRefundRequests(*auth.context);
        if (!res.ok || !res.data) { callback(mapBillingError(res.errorCode,res.message)); return; }
        Json::Value out;
        out["requests"]=Json::Value(Json::arrayValue);
        for (const auto& q:*res.data) out["requests"].append(refundRequestJson(q));
        out["canRequest"]=auth.context->hasPermission(std::string(rbac::Permissions::kRefundRequest));
        out["canApprove"]=auth.context->hasPermission(std::string(rbac::Permissions::kRefundApprove)) &&
            (auth.context->role=="OWNER" || auth.context->role=="MANAGER");
        out["actorId"]=static_cast<Json::UInt64>(auth.context->userId);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception&) {
        callback(jsonError(drogon::k500InternalServerError,"INTERNAL_ERROR","Unable to list refunds"));
    }
}

void BillingController::requestRefund(const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,std::string paymentId) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError,"SERVER_MISCONFIGURED","Billing unavailable")); return;
    }
    const auto auth=rbac::RbacGuard::requirePermission(tenantMiddleware_,req,rbac::Permissions::kRefundRequest);
    if (!auth.ok || !auth.context) { callback(auth.errorResponse); return; }
    const auto id=middleware::TenantMiddleware::parsePositiveId(paymentId);
    const auto json=req->getJsonObject();
    if (!id || !json || !json->isObject() || !(*json)["reason"].isString() || json->isMember("amount")) {
        callback(jsonError(drogon::k400BadRequest,"VALIDATION_ERROR","Payment ID and refund reason required; full offline refunds only")); return;
    }
    try {
        const auto res=billingService_->requestRefund(*auth.context,*id,(*json)["reason"].asString());
        if (!res.ok || !res.data) { callback(mapBillingError(res.errorCode,res.message)); return; }
        Json::Value out; out["request"]=refundRequestJson(*res.data);
        auto response=drogon::HttpResponse::newHttpJsonResponse(out);
        response->setStatusCode(drogon::k201Created); callback(response);
    } catch (const std::exception&) {
        callback(jsonError(drogon::k500InternalServerError,"INTERNAL_ERROR","Unable to request refund"));
    }
}

void BillingController::decideRefund(const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,std::string paymentId,std::string requestId) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError,"SERVER_MISCONFIGURED","Billing unavailable")); return;
    }
    const auto auth=rbac::RbacGuard::requirePermission(tenantMiddleware_,req,rbac::Permissions::kRefundApprove);
    if (!auth.ok || !auth.context) { callback(auth.errorResponse); return; }
    const auto pid=middleware::TenantMiddleware::parsePositiveId(paymentId);
    const auto qid=middleware::TenantMiddleware::parsePositiveId(requestId);
    const auto json=req->getJsonObject();
    if (!pid || !qid || !json || !json->isObject() || !(*json)["decision"].isString() ||
        !(*json)["note"].isString() || json->isMember("amount")) {
        callback(jsonError(drogon::k400BadRequest,"VALIDATION_ERROR","Request ID, decision and note required")); return;
    }
    try {
        const auto res=billingService_->decideRefund(*auth.context,*pid,*qid,(*json)["decision"].asString(),(*json)["note"].asString());
        if (!res.ok || !res.data) { callback(mapBillingError(res.errorCode,res.message)); return; }
        Json::Value out; out["request"]=refundRequestJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception&) {
        callback(jsonError(drogon::k500InternalServerError,"INTERNAL_ERROR","Unable to decide refund"));
    }
}

void BillingController::refundPayment(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string paymentId) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(paymentId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "paymentId must be a positive integer"));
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
        if (json->isMember("amount")) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Local refunds always record the full settled amount"));
            return;
        }
        if (!readOptionalString(*json, "reason", reason, fieldErr)) {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
            return;
        }
    }

    try {
        const auto res = billingService_->refundPayment(*auth.context, *parsedId, reason);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(
            mutationToJson(*res.data, res.message)));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("BillingController",
                                        std::string("refundPayment error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to refund payment"));
    }
}

void BillingController::getPayment(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string paymentId) const {
    if (!tenantMiddleware_ || !billingService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVER_MISCONFIGURED",
                           "Billing controller dependencies are not initialized"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kBillingRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(paymentId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "paymentId must be a positive integer"));
        return;
    }

    try {
        const auto res = billingService_->getPayment(*auth.context, *parsedId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapBillingError(res.errorCode, res.message));
            return;
        }
        Json::Value out;
        out["payment"] = dto::paymentToJson(*res.data);
        callback(drogon::HttpResponse::newHttpJsonResponse(out));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("BillingController",
                                        std::string("getPayment error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to fetch payment"));
    }
}

}  // namespace restaurant::controllers
