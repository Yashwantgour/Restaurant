#pragma once

#include "models/Order.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct InvoiceRecord {
    std::uint64_t invoiceId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t orderId{0};
    std::string orderNumber;
    std::string orderStatus;
    std::string paymentStatus;
    std::optional<std::string> tableName;
    std::string invoiceNumber;
    std::string subtotal{"0.00"};
    std::string taxAmount{"0.00"};
    std::string discountAmount{"0.00"};
    std::string totalAmount{"0.00"};
    std::optional<std::string> currency;
    std::string status{"ISSUED"};
    std::string issuedAt;
    std::optional<std::string> receiptFooter;
    std::vector<OrderItemRecord> items;
};

struct PaymentEventRecord {
    std::uint64_t eventId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t paymentId{0};
    std::string providerEventId;
    std::string eventType;
    std::optional<std::string> payloadJson;
    std::string processedAt;
};

struct RefundRequestRecord {
    std::uint64_t requestId{0}, paymentId{0}, requestedBy{0};
    std::optional<std::uint64_t> decidedBy;
    std::string reason, status, requestedAt, decisionNote, decidedAt;
};

struct PaymentRecord {
    std::uint64_t paymentId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t orderId{0};
    std::optional<std::uint64_t> invoiceId;
    std::string orderNumber;
    std::string method{"CASH"};
    std::string provider{"MANUAL"};
    std::optional<std::string> providerOrderId;
    std::optional<std::string> providerPaymentId;
    std::string amount{"0.00"};
    std::string currency{"INR"};
    std::string status{"PENDING"};
    std::string createdAt;
    std::string updatedAt;
    std::vector<PaymentEventRecord> events;
};

}  // namespace restaurant::models
