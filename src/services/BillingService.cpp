#include "services/BillingService.h"
#include "config/AppConfig.h"

#include "middleware/Rbac.h"
#include "utils/Crypto.h"
#include "validators/AuthValidator.h"

#include <json/json.h>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::services {
namespace {

std::string toUpperAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return s;
}

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

bool parseNonNegativeHundredths(const std::string& raw, std::int64_t& out) {
    const std::string s = validators::AuthValidator::trim(raw);
    if (s.empty() || s.size() > 14) {
        return false;
    }
    std::size_t dotPos = std::string::npos;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '.') {
            if (dotPos != std::string::npos || i == 0 || i + 1 == s.size()) {
                return false;
            }
            dotPos = i;
        } else if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }

    const std::string wholeStr = (dotPos == std::string::npos) ? s : s.substr(0, dotPos);
    const std::string fracStr = (dotPos == std::string::npos) ? "" : s.substr(dotPos + 1);
    if (fracStr.size() > 2) {
        return false;
    }

    try {
        const std::int64_t whole = std::stoll(wholeStr);
        std::int64_t frac = 0;
        if (fracStr.size() == 1) {
            frac = std::stoll(fracStr) * 10;
        } else if (fracStr.size() == 2) {
            frac = std::stoll(fracStr);
        }
        if (whole > 100000000LL) {
            return false;
        }
        out = whole * 100 + frac;
        return out >= 0;
    } catch (...) {
        return false;
    }
}

bool isValidPaymentMethod(const std::string& method) noexcept {
    return method == "CASH" || method == "CARD" || method == "UPI" || method == "ONLINE";
}

bool isValidPaymentStatus(const std::string& st) noexcept {
    return st == "PENDING" || st == "SUCCEEDED" || st == "FAILED" || st == "REFUNDED";
}

bool hasControlChars(std::string_view text) noexcept {
    for (unsigned char ch : text) {
        if (ch == 0x7FU) {
            return true;
        }
        if (ch < 0x20U && ch != '\n' && ch != '\r' && ch != '\t') {
            return true;
        }
    }
    return false;
}

bool isProviderIdentifier(std::string_view text, std::size_t limit) {
    return !text.empty() && text.size() <= limit &&
           std::all_of(text.begin(), text.end(), [](unsigned char ch) {
               return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                      (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.';
           });
}

BillingErrorCode mapRepoErr(repositories::BillingRepoStatus status, std::string& msgOut) {
    using repositories::BillingRepoStatus;
    switch (status) {
        case BillingRepoStatus::NotFound:
            msgOut = "Order, invoice, or payment not found";
            return BillingErrorCode::NotFound;
        case BillingRepoStatus::OrderCancelled:
            msgOut = "Cannot bill or pay for a cancelled order";
            return BillingErrorCode::Conflict;
        case BillingRepoStatus::AlreadyPaid:
            msgOut = "Order is already paid";
            return BillingErrorCode::Conflict;
        case BillingRepoStatus::DiscountExceedsSubtotal:
            msgOut = "Discount cannot exceed order subtotal";
            return BillingErrorCode::ValidationError;
        case BillingRepoStatus::AmountMismatch:
            msgOut = "Payment amount does not match invoice total";
            return BillingErrorCode::ValidationError;
        case BillingRepoStatus::CurrencyMismatch:
            msgOut = "Payment currency does not match invoice currency";
            return BillingErrorCode::ValidationError;
        case BillingRepoStatus::InvoiceCurrencyUnknown:
            msgOut = "Historical invoice currency is unavailable";
            return BillingErrorCode::Conflict;
        case BillingRepoStatus::OnlineAttemptPending:
            msgOut = "Invoice pricing is frozen while an online payment attempt is pending";
            return BillingErrorCode::Conflict;
        case BillingRepoStatus::ProviderEventConflict:
            msgOut = "Provider event identity conflicts with previously recorded evidence";
            return BillingErrorCode::Conflict;
        case BillingRepoStatus::CompensationRequired:
            msgOut = "Provider capture recorded and requires compensation";
            return BillingErrorCode::Conflict;
        case BillingRepoStatus::InvalidState:
            msgOut = "Invalid payment state for this operation";
            return BillingErrorCode::Conflict;
        case BillingRepoStatus::Ok:
        case BillingRepoStatus::WebhookReplay:
            msgOut.clear();
            return BillingErrorCode::None;
    }
    msgOut = "Billing operation failed";
    return BillingErrorCode::ValidationError;
}

}  // namespace

BillingService::BillingService(std::shared_ptr<repositories::IBillingRepository> billingRepo,
                               std::shared_ptr<repositories::IOrderRepository> orderRepo,
                               std::string paymentWebhookSecret,
                               std::string paymentProviderAccountId)
    : billingRepo_(std::move(billingRepo)),
      orderRepo_(std::move(orderRepo)),
      webhookSecret_(std::move(paymentWebhookSecret)),
      providerAccountId_(std::move(paymentProviderAccountId)),
      onlinePaymentsEnabled_(isProviderIdentifier(providerAccountId_, 120) &&
                             webhookSecret_ != providerAccountId_ &&
                             config::isSecurePaymentWebhookSecret(webhookSecret_)) {
    if (!billingRepo_ || !orderRepo_) {
        throw std::invalid_argument(
            "BillingService requires non-null IBillingRepository and IOrderRepository");
    }
}

BillingServiceResult<std::vector<models::OrderRecord>> BillingService::listBillingOrders(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawPaymentStatus) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingRead))) {
        return {false, BillingErrorCode::Forbidden, "Missing permission: billing.read",
                std::nullopt};
    }

    std::optional<std::string> payFilter;
    if (rawPaymentStatus.has_value()) {
        const std::string clean = toUpperAscii(validators::AuthValidator::trim(*rawPaymentStatus));
        if (!clean.empty()) {
            if (clean != "UNPAID" && clean != "PAID" && clean != "REFUNDED" &&
                clean != "FAILED") {
                return {false, BillingErrorCode::ValidationError,
                        "paymentStatus filter must be UNPAID, PAID, REFUNDED, or FAILED",
                        std::nullopt};
            }
            payFilter = clean;
        }
    }

    const auto allOrders = orderRepo_->listOrders(ctx.restaurantId, std::nullopt, std::nullopt);
    std::vector<models::OrderRecord> out;
    for (const auto& o : allOrders) {
        if (o.status == "CANCELLED") {
            continue;
        }
        if (payFilter.has_value() && o.paymentStatus != *payFilter) {
            continue;
        }
        out.push_back(o);
    }
    return {true, BillingErrorCode::None, "", std::move(out)};
}

BillingServiceResult<models::InvoiceRecord> BillingService::issueInvoice(
    const middleware::TenantContext& ctx,
    std::uint64_t orderId,
    const std::optional<std::string>& rawDiscountAmount,
    const std::optional<std::string>& rawDiscountPercent) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingManage))) {
        return {false, BillingErrorCode::Forbidden, "Missing permission: billing.manage",
                std::nullopt};
    }
    if (orderId == 0) {
        return {false, BillingErrorCode::ValidationError, "orderId must be a positive integer",
                std::nullopt};
    }

    const bool hasAmt =
        rawDiscountAmount.has_value() && !validators::AuthValidator::trim(*rawDiscountAmount).empty();
    const bool hasPct =
        rawDiscountPercent.has_value() && !validators::AuthValidator::trim(*rawDiscountPercent).empty();
    if (hasAmt && hasPct) {
        return {false, BillingErrorCode::ValidationError,
                "Provide either discountAmount or discountPercent, not both", std::nullopt};
    }

    std::optional<std::int64_t> discAmtCents;
    if (hasAmt) {
        std::int64_t parsed = 0;
        if (!parseNonNegativeHundredths(*rawDiscountAmount, parsed)) {
            return {false, BillingErrorCode::ValidationError,
                    "discountAmount must be a non-negative decimal with at most 2 decimals",
                    std::nullopt};
        }
        discAmtCents = parsed;
    }

    std::optional<std::int64_t> discBps;
    if (hasPct) {
        std::int64_t parsed = 0;
        if (!parseNonNegativeHundredths(*rawDiscountPercent, parsed) || parsed > 10000) {
            return {false, BillingErrorCode::ValidationError,
                    "discountPercent must be between 0.00 and 100.00", std::nullopt};
        }
        discBps = parsed;
    }

    const std::string invNum =
        "INV-" + std::to_string(orderId) + "-" + toUpperAscii(utils::Crypto::generateRandomTokenHex(2));
    const auto repoRes = billingRepo_->issueOrGetInvoice(
        ctx.restaurantId, ctx.userId, orderId, invNum, discAmtCents, discBps);
    if (repoRes.status != repositories::BillingRepoStatus::Ok || !repoRes.invoice.has_value()) {
        std::string msg;
        const auto code = mapRepoErr(repoRes.status, msg);
        return {false, code, msg, std::nullopt};
    }
    return {true, BillingErrorCode::None, "", repoRes.invoice};
}

BillingServiceResult<models::InvoiceRecord> BillingService::getInvoice(
    const middleware::TenantContext& ctx,
    std::uint64_t orderId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingRead))) {
        return {false, BillingErrorCode::Forbidden, "Missing permission: billing.read",
                std::nullopt};
    }
    if (orderId == 0) {
        return {false, BillingErrorCode::ValidationError, "orderId must be a positive integer",
                std::nullopt};
    }
    auto inv = billingRepo_->findInvoiceByOrderId(ctx.restaurantId, orderId);
    if (!inv.has_value()) {
        return {false, BillingErrorCode::NotFound, "Invoice not found for order", std::nullopt};
    }
    return {true, BillingErrorCode::None, "", std::move(inv)};
}

BillingServiceResult<std::vector<models::PaymentRecord>> BillingService::listPayments(
    const middleware::TenantContext& ctx,
    std::optional<std::uint64_t> orderIdFilter,
    const std::optional<std::string>& rawStatusFilter) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingRead))) {
        return {false, BillingErrorCode::Forbidden, "Missing permission: billing.read",
                std::nullopt};
    }
    if (orderIdFilter.has_value() && *orderIdFilter == 0) {
        return {false, BillingErrorCode::ValidationError, "orderId must be a positive integer",
                std::nullopt};
    }

    std::optional<std::string> cleanStatus;
    if (rawStatusFilter.has_value()) {
        const std::string st = toUpperAscii(validators::AuthValidator::trim(*rawStatusFilter));
        if (!st.empty()) {
            if (!isValidPaymentStatus(st)) {
                return {false, BillingErrorCode::ValidationError,
                        "status filter must be PENDING, SUCCEEDED, FAILED, or REFUNDED",
                        std::nullopt};
            }
            cleanStatus = st;
        }
    }

    return {true, BillingErrorCode::None, "",
            billingRepo_->listPayments(ctx.restaurantId, orderIdFilter, cleanStatus)};
}

BillingServiceResult<models::PaymentRecord> BillingService::getPayment(
    const middleware::TenantContext& ctx,
    std::uint64_t paymentId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingRead))) {
        return {false, BillingErrorCode::Forbidden, "Missing permission: billing.read",
                std::nullopt};
    }
    if (paymentId == 0) {
        return {false, BillingErrorCode::ValidationError, "paymentId must be a positive integer",
                std::nullopt};
    }
    auto p = billingRepo_->findPaymentById(ctx.restaurantId, paymentId);
    if (!p.has_value()) {
        return {false, BillingErrorCode::NotFound, "Payment not found", std::nullopt};
    }
    return {true, BillingErrorCode::None, "", std::move(p)};
}

BillingServiceResult<PaymentMutationPayload> BillingService::createPayment(
    const middleware::TenantContext& ctx,
    std::uint64_t orderId,
    const std::string& rawMethod,
    const std::optional<std::string>& rawProvider,
    const std::optional<std::string>& rawExpectedAmount) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingManage))) {
        return {false, BillingErrorCode::Forbidden, "Missing permission: billing.manage",
                std::nullopt};
    }
    if (orderId == 0) {
        return {false, BillingErrorCode::ValidationError, "orderId must be a positive integer",
                std::nullopt};
    }

    const std::string method = toUpperAscii(validators::AuthValidator::trim(rawMethod));
    if (!isValidPaymentMethod(method)) {
        return {false, BillingErrorCode::ValidationError,
                "method must be CASH, CARD, UPI, or ONLINE", std::nullopt};
    }

    repositories::CreatePaymentInput input;
    input.orderId = orderId;
    input.method = method;

    if (rawProvider.has_value()) {
        const std::string p = toUpperAscii(validators::AuthValidator::trim(*rawProvider));
        if (!p.empty()) {
            if (p.size() > 50 || hasControlChars(p)) {
                return {false, BillingErrorCode::ValidationError,
                        "provider must be <= 50 safe characters", std::nullopt};
            }
            input.provider = p;
        }
    }
    if (method == "ONLINE") {
        if (input.provider == "MANUAL") {
            input.provider = "RAZORPAY";
        }
        if (input.provider != "RAZORPAY" || !onlinePaymentsEnabled_) {
            return {false, BillingErrorCode::ValidationError,
                    "Online payment provider account is not configured", std::nullopt};
        }
        input.providerAccountId = providerAccountId_;
        input.generatedProviderOrderId = "pord_" + utils::Crypto::generateRandomTokenHex(16);
    }

    if (rawExpectedAmount.has_value() &&
        !validators::AuthValidator::trim(*rawExpectedAmount).empty()) {
        std::int64_t parsedCents = 0;
        if (!parseNonNegativeHundredths(*rawExpectedAmount, parsedCents) || parsedCents <= 0) {
            return {false, BillingErrorCode::ValidationError,
                    "amount must be a positive decimal with at most 2 decimals", std::nullopt};
        }
        input.expectedAmountCents = parsedCents;
    }

    const std::string invNum =
        "INV-" + std::to_string(orderId) + "-" + toUpperAscii(utils::Crypto::generateRandomTokenHex(2));
    const auto repoRes = billingRepo_->createPayment(ctx.restaurantId, ctx.userId, input, invNum);
    if (repoRes.status != repositories::BillingRepoStatus::Ok) {
        std::string msg;
        const auto code = mapRepoErr(repoRes.status, msg);
        return {false, code, msg, std::nullopt};
    }

    PaymentMutationPayload payload;
    payload.payment = repoRes.payment;
    payload.invoice = repoRes.invoice;
    payload.order = repoRes.order;
    return {true, BillingErrorCode::None, "", std::move(payload)};
}

BillingServiceResult<PaymentMutationPayload> BillingService::verifyOnlinePayment(
    const middleware::TenantContext& ctx,
    std::uint64_t paymentId,
    const std::string& providerEventJson,
    const std::string& signature) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingManage))) {
        return {false, BillingErrorCode::Forbidden, "Missing permission: billing.manage", std::nullopt};
    }
    if (paymentId == 0) {
        return {false, BillingErrorCode::ValidationError, "paymentId must be a positive integer", std::nullopt};
    }
    return processProviderEvent(providerEventJson, signature,
        repositories::PaymentVerificationTarget{ctx.restaurantId, ctx.userId, paymentId});
}

BillingServiceResult<PaymentMutationPayload> BillingService::processWebhook(
    const std::string& rawBody,
    const std::string& signatureHeader) {
    return processProviderEvent(rawBody, signatureHeader, std::nullopt);
}

BillingServiceResult<PaymentMutationPayload> BillingService::processProviderEvent(
    const std::string& rawBody,
    const std::string& signatureHeader,
    const std::optional<repositories::PaymentVerificationTarget>& target) {
    if (!onlinePaymentsEnabled_) {
        return {false, BillingErrorCode::Unauthorized,
                "Online payment provider account is not configured", std::nullopt};
    }

    std::string signature = toLowerAscii(validators::AuthValidator::trim(signatureHeader));
    if (signature.starts_with("sha256=")) {
        signature.erase(0, 7);
    }
    if (signature.size() != 64 || !utils::Crypto::constantTimeEquals(
            utils::Crypto::hmacSha256Hex(webhookSecret_, rawBody), signature)) {
        return {false, BillingErrorCode::Unauthorized, "Invalid provider event signature", std::nullopt};
    }

    Json::CharReaderBuilder builder;
    builder["rejectDupKeys"] = true;
    builder["failIfExtra"] = true;
    builder["allowComments"] = false;
    builder["allowTrailingCommas"] = false;
    builder["skipBom"] = false;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    Json::Value body;
    if (!reader->parse(rawBody.data(), rawBody.data() + rawBody.size(), &body, nullptr) || !body.isObject()) {
        return {false, BillingErrorCode::ValidationError, "Expected a signed JSON event", std::nullopt};
    }
    for (const char* field : {"eventId", "eventType", "provider", "providerAccountId",
                              "providerOrderId", "providerPaymentId", "currency"}) {
        if (!body[field].isString()) {
            return {false, BillingErrorCode::ValidationError, "Missing provider event fields", std::nullopt};
        }
    }
    std::int64_t amountCents = 0;
    if (!body["amount"].isString() || !parseNonNegativeHundredths(body["amount"].asString(), amountCents) ||
        amountCents <= 0) {
        return {false, BillingErrorCode::ValidationError, "Provider amount must be a positive decimal", std::nullopt};
    }

    repositories::ProviderPaymentEvent event{
        body["eventId"].asString(), body["eventType"].asString(), body["provider"].asString(),
        body["providerAccountId"].asString(), body["providerOrderId"].asString(),
        body["providerPaymentId"].asString(), amountCents,
        body["currency"].asString(), utils::Crypto::sha256Hex(rawBody), rawBody};
    if (event.provider != "RAZORPAY" || event.accountId != providerAccountId_) {
        return {false, BillingErrorCode::Unauthorized, "Provider account does not match", std::nullopt};
    }
    if (!isProviderIdentifier(event.id, 150) || !isProviderIdentifier(event.providerOrderId, 120) ||
        !isProviderIdentifier(event.providerPaymentId, 120) || event.currency.size() != 3 ||
        !std::all_of(event.currency.begin(), event.currency.end(),
                     [](char ch) { return ch >= 'A' && ch <= 'Z'; })) {
        return {false, BillingErrorCode::ValidationError, "Invalid provider event identifiers or currency", std::nullopt};
    }
    const bool capture = event.type == "payment.captured" || event.type == "payment.succeeded";
    if (!capture && (target || (event.type != "payment.failed" &&
                               event.type != "payment.refunded" && event.type != "refund.processed"))) {
        return {false, BillingErrorCode::ValidationError, "Unsupported provider event type", std::nullopt};
    }

    const auto result = billingRepo_->processWebhookEvent(event, target);
    const bool replay = result.status == repositories::BillingRepoStatus::WebhookReplay;
    if (!replay && result.status != repositories::BillingRepoStatus::Ok) {
        std::string message;
        const auto code = mapRepoErr(result.status, message);
        return {false, code, message, std::nullopt};
    }
    return {true, BillingErrorCode::None, replay ? "Provider event already processed" : "",
            PaymentMutationPayload{replay, result.payment, result.invoice, result.order,
                                   result.providerEventStatus}};
}

BillingServiceResult<std::vector<models::RefundRequestRecord>> BillingService::listRefundRequests(
    const middleware::TenantContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingRead)))
        return {false,BillingErrorCode::Forbidden,"Missing billing.read",std::nullopt};
    return {true,BillingErrorCode::None,"",billingRepo_->listRefundRequests(ctx.restaurantId)};
}

BillingServiceResult<models::RefundRequestRecord> BillingService::requestRefund(
    const middleware::TenantContext& ctx, std::uint64_t paymentId, const std::string& reason) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRefundRequest)) ||
        (ctx.role!="CASHIER" && ctx.role!="OWNER" && ctx.role!="MANAGER"))
        return {false,BillingErrorCode::Forbidden,"Refund request not permitted",std::nullopt};
    const auto clean = validators::AuthValidator::trim(reason);
    if (!paymentId || clean.empty() || clean.size()>240 || hasControlChars(clean))
        return {false,BillingErrorCode::ValidationError,"Refund reason required (1–240 bytes)",std::nullopt};
    const auto r = billingRepo_->requestRefund(ctx.restaurantId,ctx.userId,paymentId,clean);
    if (r.status != repositories::BillingRepoStatus::Ok || !r.request) {
        std::string msg; const auto code=mapRepoErr(r.status,msg);
        return {false,code,msg,std::nullopt};
    }
    return {true,BillingErrorCode::None,"Refund requested; awaiting approval",r.request};
}

BillingServiceResult<models::RefundRequestRecord> BillingService::decideRefund(
    const middleware::TenantContext& ctx, std::uint64_t paymentId, std::uint64_t requestId,
    const std::string& decision, const std::string& note) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRefundApprove)) ||
        (ctx.role!="OWNER" && ctx.role!="MANAGER"))
        return {false,BillingErrorCode::Forbidden,"Only authorized owner or manager can decide refunds",std::nullopt};
    const auto clean = validators::AuthValidator::trim(note);
    if (!paymentId || !requestId || (decision!="APPROVE" && decision!="REJECT") ||
        clean.empty() || clean.size()>240 || hasControlChars(clean))
        return {false,BillingErrorCode::ValidationError,"Valid decision and note required (1–240 bytes)",std::nullopt};
    const auto event = "refund:" + std::to_string(paymentId) + ":" + utils::Crypto::generateRandomTokenHex(6);
    const auto r = billingRepo_->decideRefund(ctx.restaurantId,ctx.userId,paymentId,requestId,decision,clean,event);
    if (r.status != repositories::BillingRepoStatus::Ok || !r.request) {
        std::string msg; const auto code=mapRepoErr(r.status,msg);
        return {false,code,msg,std::nullopt};
    }
    return {true,BillingErrorCode::None,"Refund decision recorded",r.request};
}

BillingServiceResult<PaymentMutationPayload> BillingService::refundPayment(
    const middleware::TenantContext& ctx, std::uint64_t paymentId, const std::optional<std::string>&) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kBillingManage)))
        return {false,BillingErrorCode::Forbidden,"Missing billing.manage",std::nullopt};
    if (!billingRepo_->findPaymentById(ctx.restaurantId,paymentId))
        return {false,BillingErrorCode::NotFound,"Payment not found",std::nullopt};
    return {false,BillingErrorCode::Conflict,"Direct refunds disabled; create and independently approve a refund request",std::nullopt};
}

}  // namespace restaurant::services
