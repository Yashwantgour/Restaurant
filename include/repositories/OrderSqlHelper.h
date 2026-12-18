#pragma once

#include "models/Order.h"

#include <drogon/orm/DbClient.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories::order_sql {

void commitTx(const std::shared_ptr<drogon::orm::Transaction>& tx);

std::int64_t decimalToCents(const std::string& val);
std::string centsToDecimal(std::int64_t cents);

std::int64_t decimalToMilli(const std::string& val);
std::string milliToDecimal(std::int64_t milli);

struct InventoryLifecycleSyncResult {
    bool ok{true};
    bool insufficientStock{false};
    std::string message;
};

InventoryLifecycleSyncResult syncInventoryForOrderLifecycleLocked(
    const drogon::orm::DbClientPtr& tx,
    std::uint64_t restaurantId,
    std::uint64_t orderId,
    const std::string& newOrderStatus,
    std::optional<std::uint64_t> actorUserId);

enum class PricingBuildStatus {
    Ok,
    InvalidMenuSelection,
    ItemUnavailable
};

struct ComputedAddon {
    std::uint64_t addonId{0};
    std::string name;
    std::string priceDecimal;
};

struct ComputedLine {
    std::uint64_t itemId{0};
    std::optional<std::uint64_t> variantId;
    std::string itemName;
    std::optional<std::string> variantName;
    std::int64_t unitCents{0};
    std::uint32_t quantity{1};
    std::int64_t lineTotalCents{0};
    std::optional<std::string> notes;
    std::vector<ComputedAddon> addons;
};

struct ComputedOrderTotals {
    PricingBuildStatus status{PricingBuildStatus::Ok};
    std::vector<ComputedLine> lines;
    std::int64_t subtotalCents{0};
    std::int64_t taxCents{0};
    std::int64_t totalCents{0};
};

ComputedOrderTotals priceOrderItemsLocked(const drogon::orm::DbClientPtr& tx,
                                          std::uint64_t restaurantId,
                                          std::int64_t taxRateBasisPoints,
                                          const std::vector<models::PlaceOrderItemInput>& items);

void insertOrderLinesAndSnapshots(const drogon::orm::DbClientPtr& tx,
                                  std::uint64_t restaurantId,
                                  std::uint64_t orderId,
                                  const std::vector<ComputedLine>& lines);

std::optional<models::OrderRecord> fetchOrderHydrated(const drogon::orm::DbClientPtr& client,
                                                      std::uint64_t restaurantId,
                                                      std::uint64_t orderId);

std::string serializeOrderSnapshotJson(const models::OrderRecord& order,
                                       const std::string& message);

std::uint64_t createKitchenTicketForOrder(const drogon::orm::DbClientPtr& tx,
                                          std::uint64_t restaurantId,
                                          std::uint64_t orderId);

void syncKitchenTicketStatus(const drogon::orm::DbClientPtr& tx,
                             std::uint64_t restaurantId,
                             std::uint64_t orderId,
                             const std::string& newOrderStatus);

}  // namespace restaurant::repositories::order_sql
