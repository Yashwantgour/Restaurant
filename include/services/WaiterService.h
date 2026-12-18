#pragma once

#include "middleware/TenantContext.h"
#include "models/Order.h"
#include "models/Table.h"
#include "services/OrderService.h"
#include "services/TableService.h"

#include <json/json.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class WaiterErrorCode {
    None,
    ValidationError,
    Forbidden,
    NotFound,
    InvalidTransition,
    Conflict
};

template <typename T>
struct WaiterServiceResult {
    bool ok{false};
    WaiterErrorCode errorCode{WaiterErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct WaiterTableSummary {
    models::DiningTableRecord table;
    std::size_t activeOrderCount{0};
    std::size_t readyOrderCount{0};
};

struct WaiterDashboardPayload {
    std::vector<WaiterTableSummary> tables;
    std::vector<models::OrderRecord> activeOrders;
    std::vector<models::OrderRecord> readyOrders;
    std::vector<models::OrderRecord> servedOrders;
};

class WaiterService {
public:
    WaiterService(std::shared_ptr<TableService> tableService,
                  std::shared_ptr<OrderService> orderService);

    WaiterServiceResult<WaiterDashboardPayload> getDashboard(
        const middleware::TenantContext& ctx);

    WaiterServiceResult<std::vector<WaiterTableSummary>> listTables(
        const middleware::TenantContext& ctx);

    WaiterServiceResult<std::vector<models::OrderRecord>> listOrders(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawStatus,
        std::optional<std::uint64_t> tableId,
        bool activeOnly);

    WaiterServiceResult<std::vector<models::OrderRecord>> listReadyOrders(
        const middleware::TenantContext& ctx);

    WaiterServiceResult<models::OrderRecord> markOrderServed(
        const middleware::TenantContext& ctx,
        std::uint64_t orderId,
        const std::optional<std::string>& rawReason);

    WaiterServiceResult<models::DiningTableRecord> updateTableStatus(
        const middleware::TenantContext& ctx,
        std::uint64_t tableId,
        const std::string& rawStatus);

    static Json::Value tableSummaryToJson(const WaiterTableSummary& summary);
    static Json::Value dashboardToJson(const WaiterDashboardPayload& dashboard);

private:
    std::shared_ptr<TableService> tableService_;
    std::shared_ptr<OrderService> orderService_;
};

}  // namespace restaurant::services
