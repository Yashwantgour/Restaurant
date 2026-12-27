#pragma once

#include "middleware/TenantContext.h"
#include "models/Billing.h"
#include "models/Order.h"
#include "repositories/BillingRepository.h"
#include "repositories/OrderRepository.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class BillingErrorCode {
    None,
    ValidationError,
    Unauthorized,
    Forbidden,
    NotFound,
    Conflict
};

template <typename T>
struct BillingServiceResult {
    bool ok{false};
    BillingErrorCode errorCode{BillingErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct PaymentMutationPayload {
    bool idempotentReplay{false};
    std::optional<models::PaymentRecord> payment;
    std::optional<models::InvoiceRecord> invoice;
    std::optional<models::OrderRecord> order;
    std::string providerEventStatus{};
};

class BillingService {
public:
    BillingService(std::shared_ptr<repositories::IBillingRepository> billingRepo,
                   std::shared_ptr<repositories::IOrderRepository> orderRepo,
                   std::string paymentWebhookSecret,
                   std::string paymentProviderAccountId = {});

    BillingServiceResult<std::vector<models::OrderRecord>> listBillingOrders(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawPaymentStatus);

    BillingServiceResult<models::InvoiceRecord> issueInvoice(
        const middleware::TenantContext& ctx,
        std::uint64_t orderId,
        const std::optional<std::string>& rawDiscountAmount,
        const std::optional<std::string>& rawDiscountPercent);

    BillingServiceResult<models::InvoiceRecord> getInvoice(
        const middleware::TenantContext& ctx,
        std::uint64_t orderId);

    BillingServiceResult<std::vector<models::PaymentRecord>> listPayments(
        const middleware::TenantContext& ctx,
        std::optional<std::uint64_t> orderIdFilter,
        const std::optional<std::string>& rawStatusFilter);

    BillingServiceResult<models::PaymentRecord> getPayment(
        const middleware::TenantContext& ctx,
        std::uint64_t paymentId);

    BillingServiceResult<PaymentMutationPayload> createPayment(
        const middleware::TenantContext& ctx,
        std::uint64_t orderId,
        const std::string& rawMethod,
        const std::optional<std::string>& rawProvider,
        const std::optional<std::string>& rawExpectedAmount);

    BillingServiceResult<PaymentMutationPayload> verifyOnlinePayment(
        const middleware::TenantContext& ctx,
        std::uint64_t paymentId,
        const std::string& providerEventJson,
        const std::string& signature);

    BillingServiceResult<PaymentMutationPayload> processWebhook(
        const std::string& rawBody,
        const std::string& signatureHeader);

    BillingServiceResult<std::vector<models::RefundRequestRecord>> listRefundRequests(const middleware::TenantContext& ctx);
    BillingServiceResult<models::RefundRequestRecord> requestRefund(const middleware::TenantContext& ctx,
        std::uint64_t paymentId, const std::string& reason);
    BillingServiceResult<models::RefundRequestRecord> decideRefund(const middleware::TenantContext& ctx,
        std::uint64_t paymentId, std::uint64_t requestId, const std::string& decision, const std::string& note);

    BillingServiceResult<PaymentMutationPayload> refundPayment(
        const middleware::TenantContext& ctx,
        std::uint64_t paymentId,
        const std::optional<std::string>& rawReason);

private:
    BillingServiceResult<PaymentMutationPayload> processProviderEvent(
        const std::string& rawBody,
        const std::string& signatureHeader,
        const std::optional<repositories::PaymentVerificationTarget>& target);

    std::shared_ptr<repositories::IBillingRepository> billingRepo_;
    std::shared_ptr<repositories::IOrderRepository> orderRepo_;
    std::string webhookSecret_;
    std::string providerAccountId_;
    const bool onlinePaymentsEnabled_;
};

}  // namespace restaurant::services
