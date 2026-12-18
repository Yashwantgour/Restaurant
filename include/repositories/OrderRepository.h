#pragma once

#include "models/Order.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

struct CreateStaffOrderInput {
    std::optional<std::uint64_t> tableId;
    std::optional<std::uint64_t> sessionId;
    std::optional<models::CustomerContactInput> customer;
    std::optional<std::string> notes;
    std::optional<std::string> idempotencyKey;
    std::string requestHash;
    std::string orderSource{"WAITER_POS"};
    std::vector<models::PlaceOrderItemInput> items;
};

enum class OrderRepoStatus {
    Ok,
    NotFound,
    TableNotFound,
    SessionInvalid,
    ItemUnavailable,
    InvalidMenuSelection,
    InvalidTransition,
    InsufficientStock,
    IdempotencyReplay,
    IdempotencyConflict
};

struct CreateStaffOrderRepoResult {
    OrderRepoStatus status{OrderRepoStatus::Ok};
    std::optional<models::OrderRecord> order;
    std::uint16_t replayStatus{201};
    std::string replayJson;
    std::string detailMessage;
};

struct TransitionOrderRepoResult {
    OrderRepoStatus status{OrderRepoStatus::Ok};
    std::optional<models::OrderRecord> order;
    std::string currentStatus;
    std::string detailMessage;
};

class IOrderRepository {
public:
    virtual ~IOrderRepository() = default;

    virtual std::vector<models::OrderRecord> listOrders(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter,
        std::optional<std::uint64_t> tableIdFilter) = 0;

    virtual std::optional<models::OrderRecord> findOrderById(
        std::uint64_t restaurantId,
        std::uint64_t orderId) = 0;

    virtual CreateStaffOrderRepoResult createStaffOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreateStaffOrderInput& input,
        const std::string& generatedOrderNumber) = 0;

    virtual TransitionOrderRepoResult transitionOrderStatus(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t orderId,
        const std::string& targetStatus,
        const std::optional<std::string>& reason) = 0;
};

class MySqlOrderRepository final : public IOrderRepository {
public:
    explicit MySqlOrderRepository(std::shared_ptr<DrogonDatabase> database);

    std::vector<models::OrderRecord> listOrders(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter,
        std::optional<std::uint64_t> tableIdFilter) override;

    std::optional<models::OrderRecord> findOrderById(
        std::uint64_t restaurantId,
        std::uint64_t orderId) override;

    CreateStaffOrderRepoResult createStaffOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreateStaffOrderInput& input,
        const std::string& generatedOrderNumber) override;

    TransitionOrderRepoResult transitionOrderStatus(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t orderId,
        const std::string& targetStatus,
        const std::optional<std::string>& reason) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

bool isAllowedOrderTransition(const std::string& currentStatus,
                              const std::string& nextStatus) noexcept;

}  // namespace restaurant::repositories
