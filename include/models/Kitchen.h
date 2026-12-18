#pragma once

#include "models/Order.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct KitchenTicketItemRecord {
    std::uint64_t ticketItemId{0};
    std::uint64_t orderItemId{0};
    std::uint64_t itemId{0};
    std::string itemNameSnapshot;
    std::optional<std::string> variantNameSnapshot;
    std::uint32_t quantity{1};
    std::string status{"PENDING"};
    std::optional<std::string> notes;
    std::vector<OrderItemAddonSnapshot> addons;
};

struct KitchenTicketRecord {
    std::uint64_t ticketId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t orderId{0};
    std::string orderNumber;
    std::string orderSource{"QR_CUSTOMER"};
    std::optional<std::uint64_t> tableId;
    std::optional<std::string> tableName;
    std::string orderStatus{"PLACED"};
    std::string status{"PENDING"};
    int priority{0};
    std::optional<std::string> notes;
    std::string createdAt;
    std::optional<std::string> startedAt;
    std::optional<std::string> readyAt;
    std::vector<KitchenTicketItemRecord> items;
};

struct RealtimeOrderEvent {
    std::string eventType;  // NEW_ORDER, ORDER_ACCEPTED, ORDER_PREPARING, ORDER_READY, ORDER_SERVED, ORDER_CANCELLED
    std::uint64_t restaurantId{0};
    std::uint64_t orderId{0};
    std::optional<std::uint64_t> ticketId;
    std::string orderNumber;
    std::string orderStatus;
    std::optional<std::string> ticketStatus;
    std::optional<std::uint64_t> tableId;
    std::optional<std::string> tableName;
    std::string occurredAt;
    std::optional<KitchenTicketRecord> ticket;
};

}  // namespace restaurant::models
