#include "services/WaiterService.h"

#include "dto/JsonSerializers.h"
#include "middleware/Rbac.h"

#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace restaurant::services {
namespace {

bool isActiveOrderStatus(const std::string& status) noexcept {
    return status == "PLACED" || status == "ACCEPTED" || status == "PREPARING" ||
           status == "READY" || status == "SERVED";
}

WaiterErrorCode mapOrderErrorCode(OrderErrorCode code) noexcept {
    switch (code) {
        case OrderErrorCode::None:
            return WaiterErrorCode::None;
        case OrderErrorCode::ValidationError:
            return WaiterErrorCode::ValidationError;
        case OrderErrorCode::Forbidden:
            return WaiterErrorCode::Forbidden;
        case OrderErrorCode::NotFound:
            return WaiterErrorCode::NotFound;
        case OrderErrorCode::InvalidTransition:
            return WaiterErrorCode::InvalidTransition;
        case OrderErrorCode::ItemUnavailable:
        case OrderErrorCode::IdempotencyConflict:
            return WaiterErrorCode::Conflict;
    }
    return WaiterErrorCode::ValidationError;
}

WaiterErrorCode mapTableErrorCode(TableErrorCode code) noexcept {
    switch (code) {
        case TableErrorCode::None:
            return WaiterErrorCode::None;
        case TableErrorCode::ValidationError:
            return WaiterErrorCode::ValidationError;
        case TableErrorCode::NotFound:
            return WaiterErrorCode::NotFound;
        case TableErrorCode::DuplicateEntry:
        case TableErrorCode::Conflict:
        case TableErrorCode::InvalidState:
            return WaiterErrorCode::Conflict;
        case TableErrorCode::PlanLimitReached:
            return WaiterErrorCode::Forbidden;
    }
    return WaiterErrorCode::ValidationError;
}

std::vector<WaiterTableSummary> summarizeTables(
    std::vector<models::DiningTableRecord> tables,
    const std::vector<models::OrderRecord>& orders) {
    std::unordered_map<std::uint64_t, std::pair<std::size_t, std::size_t>> counts;
    for (const auto& o : orders) {
        if (!o.tableId.has_value() || !isActiveOrderStatus(o.status)) {
            continue;
        }
        auto& entry = counts[*o.tableId];
        ++entry.first;
        if (o.status == "READY") {
            ++entry.second;
        }
    }

    std::vector<WaiterTableSummary> out;
    out.reserve(tables.size());
    for (auto& t : tables) {
        WaiterTableSummary s;
        const auto it = counts.find(t.tableId);
        if (it != counts.end()) {
            s.activeOrderCount = it->second.first;
            s.readyOrderCount = it->second.second;
        }
        s.table = std::move(t);
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace

WaiterService::WaiterService(std::shared_ptr<TableService> tableService,
                             std::shared_ptr<OrderService> orderService)
    : tableService_(std::move(tableService)), orderService_(std::move(orderService)) {
    if (!tableService_ || !orderService_) {
        throw std::invalid_argument(
            "WaiterService requires non-null TableService and OrderService");
    }
}

WaiterServiceResult<WaiterDashboardPayload> WaiterService::getDashboard(
    const middleware::TenantContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kTablesRead))) {
        return {false, WaiterErrorCode::Forbidden, "Missing permission: tables.read",
                std::nullopt};
    }
    if (!ctx.hasPermission(std::string(rbac::Permissions::kOrdersRead))) {
        return {false, WaiterErrorCode::Forbidden, "Missing permission: orders.read",
                std::nullopt};
    }

    const auto ordersRes = orderService_->listOrders(ctx, std::nullopt, std::nullopt);
    if (!ordersRes.ok || !ordersRes.data.has_value()) {
        return {false, mapOrderErrorCode(ordersRes.errorCode), ordersRes.message, std::nullopt};
    }

    auto rawTables = tableService_->listTables(ctx);

    WaiterDashboardPayload payload;
    payload.tables = summarizeTables(std::move(rawTables), *ordersRes.data);
    for (const auto& ord : *ordersRes.data) {
        if (!isActiveOrderStatus(ord.status)) {
            continue;
        }
        payload.activeOrders.push_back(ord);
        if (ord.status == "READY") {
            payload.readyOrders.push_back(ord);
        } else if (ord.status == "SERVED") {
            payload.servedOrders.push_back(ord);
        }
    }
    return {true, WaiterErrorCode::None, "", std::move(payload)};
}

WaiterServiceResult<std::vector<WaiterTableSummary>> WaiterService::listTables(
    const middleware::TenantContext& ctx) {
    const auto dash = getDashboard(ctx);
    if (!dash.ok || !dash.data.has_value()) {
        return {false, dash.errorCode, dash.message, std::nullopt};
    }
    return {true, WaiterErrorCode::None, "", dash.data->tables};
}

WaiterServiceResult<std::vector<models::OrderRecord>> WaiterService::listOrders(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawStatus,
    std::optional<std::uint64_t> tableId,
    bool activeOnly) {
    const auto ordersRes = orderService_->listOrders(ctx, rawStatus, tableId);
    if (!ordersRes.ok || !ordersRes.data.has_value()) {
        return {false, mapOrderErrorCode(ordersRes.errorCode), ordersRes.message, std::nullopt};
    }
    if (!activeOnly || (rawStatus.has_value() && !rawStatus->empty())) {
        return {true, WaiterErrorCode::None, "", ordersRes.data};
    }

    std::vector<models::OrderRecord> filtered;
    for (const auto& o : *ordersRes.data) {
        if (isActiveOrderStatus(o.status)) {
            filtered.push_back(o);
        }
    }
    return {true, WaiterErrorCode::None, "", std::move(filtered)};
}

WaiterServiceResult<std::vector<models::OrderRecord>> WaiterService::listReadyOrders(
    const middleware::TenantContext& ctx) {
    const auto res = orderService_->listOrders(ctx, std::string("READY"), std::nullopt);
    if (!res.ok || !res.data.has_value()) {
        return {false, mapOrderErrorCode(res.errorCode), res.message, std::nullopt};
    }
    return {true, WaiterErrorCode::None, "", res.data};
}

WaiterServiceResult<models::OrderRecord> WaiterService::markOrderServed(
    const middleware::TenantContext& ctx,
    std::uint64_t orderId,
    const std::optional<std::string>& rawReason) {
    const auto res = orderService_->updateOrderStatus(ctx, orderId, "SERVED", rawReason);
    if (!res.ok || !res.data.has_value()) {
        return {false, mapOrderErrorCode(res.errorCode), res.message, std::nullopt};
    }
    return {true, WaiterErrorCode::None, "", res.data};
}

WaiterServiceResult<models::DiningTableRecord> WaiterService::updateTableStatus(
    const middleware::TenantContext& ctx,
    std::uint64_t tableId,
    const std::string& rawStatus) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kTablesManage))) {
        return {false, WaiterErrorCode::Forbidden, "Missing permission: tables.manage",
                std::nullopt};
    }
    if (tableId == 0) {
        return {false, WaiterErrorCode::ValidationError, "tableId must be a positive integer",
                std::nullopt};
    }

    models::UpdateTableInput patch;
    patch.status = rawStatus;
    const auto res = tableService_->updateTable(ctx, tableId, patch);
    if (!res.ok || !res.data.has_value()) {
        return {false, mapTableErrorCode(res.errorCode), res.message, std::nullopt};
    }
    return {true, WaiterErrorCode::None, "", res.data};
}

Json::Value WaiterService::tableSummaryToJson(const WaiterTableSummary& summary) {
    Json::Value j = dto::tableToJson(summary.table);
    j["activeOrderCount"] = static_cast<Json::UInt64>(summary.activeOrderCount);
    j["readyOrderCount"] = static_cast<Json::UInt64>(summary.readyOrderCount);
    return j;
}

Json::Value WaiterService::dashboardToJson(const WaiterDashboardPayload& dashboard) {
    Json::Value root;
    Json::Value tablesJson(Json::arrayValue);
    for (const auto& t : dashboard.tables) {
        tablesJson.append(tableSummaryToJson(t));
    }
    root["tables"] = std::move(tablesJson);

    auto mapOrders = [](const std::vector<models::OrderRecord>& src) {
        Json::Value arr(Json::arrayValue);
        for (const auto& o : src) {
            arr.append(dto::orderToJson(o));
        }
        return arr;
    };
    root["activeOrders"] = mapOrders(dashboard.activeOrders);
    root["readyOrders"] = mapOrders(dashboard.readyOrders);
    root["servedOrders"] = mapOrders(dashboard.servedOrders);
    return root;
}

}  // namespace restaurant::services
