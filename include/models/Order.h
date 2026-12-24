#pragma once

#include "models/Menu.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct OrderItemAddonSnapshot {
    std::uint64_t orderItemAddonId{0};
    std::optional<std::uint64_t> addonId;
    std::string addonNameSnapshot;
    std::string priceSnapshot{"0.00"};
};

struct OrderItemRecord {
    std::uint64_t orderItemId{0};
    std::uint64_t itemId{0};
    std::optional<std::uint64_t> variantId;
    std::string itemNameSnapshot;
    std::optional<std::string> variantNameSnapshot;
    std::string unitPriceSnapshot{"0.00"};
    std::uint32_t quantity{1};
    std::string lineTotal{"0.00"};
    std::optional<std::string> notes;
    std::vector<OrderItemAddonSnapshot> addons;
};

struct OrderStatusHistoryRecord {
    std::uint64_t historyId{0};
    std::optional<std::string> oldStatus;
    std::string newStatus;
    std::optional<std::uint64_t> changedByUserId;
    std::optional<std::string> reason;
    std::string createdAt;
};

struct OrderRecord {
    std::uint64_t orderId{0};
    std::uint64_t restaurantId{0};
    std::optional<std::uint64_t> customerId;
    std::optional<std::uint64_t> tableId;
    std::optional<std::string> tableName;
    std::optional<std::uint64_t> sessionId;
    std::string orderNumber;
    std::string orderSource{"QR_CUSTOMER"};
    std::string status{"PLACED"};
    std::string paymentStatus{"UNPAID"};
    bool hasInvoice{false};
    std::string subtotal{"0.00"};
    std::string taxAmount{"0.00"};
    std::string discountAmount{"0.00"};
    std::string totalAmount{"0.00"};
    std::string currency{"INR"};
    std::optional<std::string> notes;
    std::string createdAt;
    std::string updatedAt;
    std::vector<OrderItemRecord> items;
    std::vector<OrderStatusHistoryRecord> statusHistory;
};

struct PublicMenuCategory {
    std::uint64_t categoryId{0};
    std::string name;
    int displayOrder{0};
    std::vector<MenuItemRecord> items;
};

struct PublicMenuPayload {
    std::string slug;
    std::string restaurantName;
    std::string restaurantType;
    std::optional<std::string> logoUrl;
    std::string currency{"INR"};
    std::string taxRatePercent{"0.00"};
    std::vector<PublicMenuCategory> categories;
};

struct CustomerContactInput {
    std::string name;
    std::optional<std::string> phone;
    std::optional<std::string> email;
};

struct PlaceOrderItemInput {
    std::uint64_t itemId{0};
    std::optional<std::uint64_t> variantId;
    std::vector<std::uint64_t> addonIds;
    std::uint32_t quantity{1};
    std::optional<std::string> notes;
};

struct PlacePublicOrderInput {
    std::string slug;
    std::optional<std::string> sessionTokenHash;
    std::optional<std::string> qrTokenHash;
    std::optional<std::string> generatedSessionTokenHash;
    bool recoverableQrSession{false};
    std::optional<CustomerContactInput> customer;
    std::optional<std::string> notes;
    std::optional<std::string> idempotencyKey;
    std::string requestHash;
    std::vector<PlaceOrderItemInput> items;
};

}  // namespace restaurant::models
