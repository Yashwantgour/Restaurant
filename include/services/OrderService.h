#pragma once

#include "middleware/TenantContext.h"
#include "models/Kitchen.h"
#include "models/Order.h"
#include "repositories/KitchenRepository.h"
#include "repositories/OrderRepository.h"
#include "services/KitchenEventHub.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class OrderErrorCode {
    None,
    ValidationError,
    Forbidden,
    NotFound,
    InvalidTransition,
    ItemUnavailable,
    InsufficientStock,
    IdempotencyConflict
};

template <typename T>
struct OrderServiceResult {
    bool ok{false};
    OrderErrorCode errorCode{OrderErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct StaffOrderCreateRequest {
    std::optional<std::uint64_t> tableId;
    std::optional<std::uint64_t> sessionId;
    std::optional<models::CustomerContactInput> customer;
    std::optional<std::string> notes;
    std::optional<std::string> orderSource;
    std::optional<std::string> idempotencyKey;
    std::vector<models::PlaceOrderItemInput> items;
};

struct StaffOrderCreatePayload {
    bool isReplay{false};
    std::uint16_t replayStatus{201};
    std::string replayJson;
    std::optional<models::OrderRecord> order;
};

class OrderService {
public:
    OrderService(std::shared_ptr<repositories::IOrderRepository> repo,
                 std::shared_ptr<KitchenEventHub> eventHub = nullptr,
                 std::shared_ptr<repositories::IKitchenRepository> kitchenRepo = nullptr);

    OrderServiceResult<std::vector<models::OrderRecord>> listOrders(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawStatus,
        std::optional<std::uint64_t> tableId);

    OrderServiceResult<models::OrderRecord> getOrder(
        const middleware::TenantContext& ctx,
        std::uint64_t orderId);

    OrderServiceResult<StaffOrderCreatePayload> createStaffOrder(
        const middleware::TenantContext& ctx,
        const StaffOrderCreateRequest& raw);

    OrderServiceResult<models::OrderRecord> updateOrderStatus(
        const middleware::TenantContext& ctx,
        std::uint64_t orderId,
        const std::string& rawTargetStatus,
        const std::optional<std::string>& rawReason);

    OrderServiceResult<models::OrderRecord> cancelOrder(
        const middleware::TenantContext& ctx,
        std::uint64_t orderId,
        const std::optional<std::string>& rawReason);

private:
    void emitRealtimeEvent(const std::string& eventType,
                           const models::OrderRecord& order) const;

    std::shared_ptr<repositories::IOrderRepository> repo_;
    std::shared_ptr<KitchenEventHub> eventHub_;
    std::shared_ptr<repositories::IKitchenRepository> kitchenRepo_;
};

}  // namespace restaurant::services
