#pragma once

#include "models/Billing.h"
#include "models/Order.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class BillingRepoStatus {
    Ok,
    NotFound,
    OrderCancelled,
    AlreadyPaid,
    DiscountExceedsSubtotal,
    AmountMismatch,
    InvalidState,
    WebhookReplay
};

struct InvoiceRepoResult {
    BillingRepoStatus status{BillingRepoStatus::Ok};
    std::optional<models::InvoiceRecord> invoice;
};

struct CreatePaymentInput {
    std::uint64_t orderId{0};
    std::string method{"CASH"};
    std::string provider{"MANUAL"};
    std::optional<std::string> generatedProviderOrderId;
    std::optional<std::int64_t> expectedAmountCents;
};

struct PaymentRepoResult {
    BillingRepoStatus status{BillingRepoStatus::Ok};
    std::optional<models::PaymentRecord> payment;
    std::optional<models::InvoiceRecord> invoice;
    std::optional<models::OrderRecord> order;
};

class IBillingRepository {
public:
    virtual ~IBillingRepository() = default;

    virtual InvoiceRepoResult issueOrGetInvoice(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t orderId,
        const std::string& generatedInvoiceNumber,
        std::optional<std::int64_t> discountAmountCents,
        std::optional<std::int64_t> discountBasisPoints) = 0;

    virtual std::optional<models::InvoiceRecord> findInvoiceByOrderId(
        std::uint64_t restaurantId,
        std::uint64_t orderId) = 0;

    virtual std::vector<models::PaymentRecord> listPayments(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> orderIdFilter,
        const std::optional<std::string>& statusFilter) = 0;

    virtual std::optional<models::PaymentRecord> findPaymentById(
        std::uint64_t restaurantId,
        std::uint64_t paymentId) = 0;

    virtual PaymentRepoResult createPayment(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreatePaymentInput& input,
        const std::string& generatedInvoiceNumber) = 0;

    virtual PaymentRepoResult verifyOnlinePayment(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t paymentId,
        const std::string& providerOrderId,
        const std::string& providerPaymentId,
        const std::string& rawEventJson) = 0;

    virtual PaymentRepoResult processWebhookEvent(
        const std::string& providerEventId,
        const std::string& eventType,
        const std::optional<std::string>& providerOrderId,
        const std::optional<std::string>& providerPaymentId,
        const std::string& rawPayloadJson) = 0;

    virtual PaymentRepoResult refundPayment(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t paymentId,
        const std::string& refundEventId,
        const std::optional<std::string>& reason) = 0;
};

class MySqlBillingRepository final : public IBillingRepository {
public:
    explicit MySqlBillingRepository(std::shared_ptr<DrogonDatabase> database);

    InvoiceRepoResult issueOrGetInvoice(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t orderId,
        const std::string& generatedInvoiceNumber,
        std::optional<std::int64_t> discountAmountCents,
        std::optional<std::int64_t> discountBasisPoints) override;

    std::optional<models::InvoiceRecord> findInvoiceByOrderId(
        std::uint64_t restaurantId,
        std::uint64_t orderId) override;

    std::vector<models::PaymentRecord> listPayments(
        std::uint64_t restaurantId,
        std::optional<std::uint64_t> orderIdFilter,
        const std::optional<std::string>& statusFilter) override;

    std::optional<models::PaymentRecord> findPaymentById(
        std::uint64_t restaurantId,
        std::uint64_t paymentId) override;

    PaymentRepoResult createPayment(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreatePaymentInput& input,
        const std::string& generatedInvoiceNumber) override;

    PaymentRepoResult verifyOnlinePayment(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t paymentId,
        const std::string& providerOrderId,
        const std::string& providerPaymentId,
        const std::string& rawEventJson) override;

    PaymentRepoResult processWebhookEvent(
        const std::string& providerEventId,
        const std::string& eventType,
        const std::optional<std::string>& providerOrderId,
        const std::optional<std::string>& providerPaymentId,
        const std::string& rawPayloadJson) override;

    PaymentRepoResult refundPayment(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t paymentId,
        const std::string& refundEventId,
        const std::optional<std::string>& reason) override;

private:
    drogon::orm::DbClientPtr db() const;

    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
