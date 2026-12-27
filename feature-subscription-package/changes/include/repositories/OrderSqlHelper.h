#pragma once

#include "models/Order.h"
#include "repositories/Database.h"

#include <drogon/orm/DbClient.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories::order_sql {

bool effectivePlanFeatureEnabled(const drogon::orm::DbClientPtr& client,
                                 std::uint64_t restaurantId,
                                 const std::string& feature);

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

enum class IdempotencyClaimStatus {
    Claimed,
    Replay,
    Conflict
};

struct IdempotencyClaimResult {
    IdempotencyClaimStatus status{IdempotencyClaimStatus::Claimed};
    std::uint16_t replayStatus{201};
    std::string replayJson;
};

/**
 * Non-locking snapshot lookup of an already-committed idempotency record.
 * Ignores incomplete (response_status == 0) rows.
 */
std::optional<IdempotencyClaimResult> lookupCommittedIdempotency(
    const drogon::orm::DbClientPtr& client,
    const std::string& scope,
    const std::string& idempotencyKey,
    const std::string& requestHash);

/**
 * Claims the unique key before taking business row locks.
 * A duplicate ends the current transaction. Read the committed result on
 * a fresh connection and return either Replay or Conflict.
 */
IdempotencyClaimResult claimOrReplayIdempotency(
    TransactionScope& tx,
    const drogon::orm::DbClientPtr& client,
    const std::string& scope,
    const std::string& idempotencyKey,
    const std::string& requestHash);

/**
 * Records final HTTP status and JSON body on a claimed idempotency row prior to commit.
 */
void finalizeIdempotencySlotLocked(
    const drogon::orm::DbClientPtr& tx,
    const std::string& scope,
    const std::string& idempotencyKey,
    std::uint16_t responseStatus,
    const std::string& responseJson);

}  // namespace restaurant::repositories::order_sql
