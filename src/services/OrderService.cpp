#include "services/OrderService.h"

#include "middleware/Rbac.h"
#include "utils/Crypto.h"
#include "validators/AuthValidator.h"

#include <chrono>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

namespace restaurant::services {
namespace {

std::string toUpperAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return s;
}

bool isValidOrderStatusFilter(const std::string& status) noexcept {
    return status == "PLACED" || status == "ACCEPTED" || status == "PREPARING" ||
           status == "READY" || status == "SERVED" || status == "COMPLETED" ||
           status == "CANCELLED";
}

bool isValidTargetOrderStatus(const std::string& status) noexcept {
    return status == "ACCEPTED" || status == "PREPARING" || status == "READY" ||
           status == "SERVED" || status == "COMPLETED" || status == "CANCELLED";
}

bool hasControlChars(std::string_view text) noexcept {
    for (unsigned char ch : text) {
        if (ch == 0x7FU) {
            return true;
        }
        if (ch < 0x20U && ch != '\n' && ch != '\r' && ch != '\t') {
            return true;
        }
    }
    return false;
}

bool isValidIdempotencyKey(std::string_view key) noexcept {
    if (key.size() < 8 || key.size() > 128) {
        return false;
    }
    for (unsigned char ch : key) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
                        ch == '.' || ch == ':';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool hasPermissionForTransition(const middleware::TenantContext& ctx,
                                const std::string& targetStatus,
                                std::string& requiredPermissionOut) {
    if (targetStatus == "ACCEPTED" || targetStatus == "PREPARING" || targetStatus == "READY") {
        requiredPermissionOut = std::string(rbac::Permissions::kKitchenUpdate);
        return ctx.hasPermission(requiredPermissionOut);
    }
    if (targetStatus == "SERVED") {
        requiredPermissionOut = std::string(rbac::Permissions::kOrdersServe);
        return ctx.hasPermission(requiredPermissionOut);
    }
    if (targetStatus == "COMPLETED") {
        requiredPermissionOut = "orders.serve or billing.manage";
        return ctx.hasPermission(std::string(rbac::Permissions::kOrdersServe)) ||
               ctx.hasPermission(std::string(rbac::Permissions::kBillingManage));
    }
    if (targetStatus == "CANCELLED") {
        requiredPermissionOut = std::string(rbac::Permissions::kOrdersCancel);
        return ctx.hasPermission(requiredPermissionOut);
    }
    requiredPermissionOut.clear();
    return false;
}

std::string buildStaffRequestHash(std::uint64_t restaurantId,
                                  const repositories::CreateStaffOrderInput& input) {
    std::ostringstream oss;
    oss << restaurantId << '|'
        << input.tableId.value_or(0) << '|'
        << input.sessionId.value_or(0) << '|'
        << input.orderSource << '|';
    if (input.notes.has_value()) {
        oss << *input.notes;
    }
    oss << '|';
    for (const auto& it : input.items) {
        oss << it.itemId << ':' << it.variantId.value_or(0) << ':' << it.quantity << ':';
        for (const auto aid : it.addonIds) {
            oss << aid << ',';
        }
        oss << ':';
        if (it.notes.has_value()) {
            oss << *it.notes;
        }
        oss << ';';
    }
    return utils::Crypto::sha256Hex(oss.str());
}

std::string generateOrderNumber() {
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    std::string rnd = utils::Crypto::generateRandomTokenHex(3);
    for (char& ch : rnd) {
        if (ch >= 'a' && ch <= 'f') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return "ORD-" + std::to_string(nowMs) + "-" + rnd;
}

}  // namespace

OrderService::OrderService(
    std::shared_ptr<repositories::IOrderRepository> repo,
    std::shared_ptr<KitchenEventHub> eventHub,
    std::shared_ptr<repositories::IKitchenRepository> kitchenRepo)
    : repo_(std::move(repo)),
      eventHub_(std::move(eventHub)),
      kitchenRepo_(std::move(kitchenRepo)) {
    if (!repo_) {
        throw std::invalid_argument("OrderService requires a non-null IOrderRepository");
    }
}

OrderServiceResult<std::vector<models::OrderRecord>> OrderService::listOrders(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawStatus,
    std::optional<std::uint64_t> tableId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kOrdersRead))) {
        return {false, OrderErrorCode::Forbidden, "Missing permission: orders.read", std::nullopt};
    }

    std::optional<std::string> normalizedStatus;
    if (rawStatus.has_value()) {
        const std::string trimmed = toUpperAscii(validators::AuthValidator::trim(*rawStatus));
        if (!trimmed.empty()) {
            if (!isValidOrderStatusFilter(trimmed)) {
                return {false, OrderErrorCode::ValidationError,
                        "status filter must be one of PLACED, ACCEPTED, PREPARING, READY, SERVED, COMPLETED, CANCELLED",
                        std::nullopt};
            }
            normalizedStatus = trimmed;
        }
    }

    if (tableId.has_value() && *tableId == 0) {
        return {false, OrderErrorCode::ValidationError,
                "tableId filter must be a positive integer", std::nullopt};
    }

    return {true, OrderErrorCode::None, "", repo_->listOrders(ctx.restaurantId, normalizedStatus, tableId)};
}

OrderServiceResult<models::OrderRecord> OrderService::getOrder(
    const middleware::TenantContext& ctx,
    std::uint64_t orderId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kOrdersRead))) {
        return {false, OrderErrorCode::Forbidden, "Missing permission: orders.read", std::nullopt};
    }
    if (orderId == 0) {
        return {false, OrderErrorCode::ValidationError, "orderId must be a positive integer",
                std::nullopt};
    }

    auto order = repo_->findOrderById(ctx.restaurantId, orderId);
    if (!order.has_value()) {
        return {false, OrderErrorCode::NotFound, "Order not found", std::nullopt};
    }
    return {true, OrderErrorCode::None, "", std::move(order)};
}

OrderServiceResult<StaffOrderCreatePayload> OrderService::createStaffOrder(
    const middleware::TenantContext& ctx,
    const StaffOrderCreateRequest& raw) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kOrdersCreate))) {
        return {false, OrderErrorCode::Forbidden, "Missing permission: orders.create",
                std::nullopt};
    }

    repositories::CreateStaffOrderInput input;
    if (raw.tableId.has_value()) {
        if (*raw.tableId == 0) {
            return {false, OrderErrorCode::ValidationError,
                    "tableId must be a positive integer", std::nullopt};
        }
        input.tableId = raw.tableId;
    }
    if (raw.sessionId.has_value()) {
        if (*raw.sessionId == 0) {
            return {false, OrderErrorCode::ValidationError,
                    "sessionId must be a positive integer", std::nullopt};
        }
        input.sessionId = raw.sessionId;
    }

    if (raw.orderSource.has_value()) {
        const std::string src = toUpperAscii(validators::AuthValidator::trim(*raw.orderSource));
        if (src != "WAITER_POS" && src != "CASHIER_POS") {
            return {false, OrderErrorCode::ValidationError,
                    "orderSource must be WAITER_POS or CASHIER_POS", std::nullopt};
        }
        input.orderSource = src;
    } else if (ctx.hasPermission(std::string(rbac::Permissions::kBillingManage)) &&
               !ctx.hasPermission(std::string(rbac::Permissions::kOrdersServe))) {
        input.orderSource = "CASHIER_POS";
    } else {
        input.orderSource = "WAITER_POS";
    }

    if (raw.notes.has_value()) {
        const std::string clean = validators::AuthValidator::trim(*raw.notes);
        if (clean.size() > 500 || hasControlChars(clean)) {
            return {false, OrderErrorCode::ValidationError,
                    "Order notes must be <= 500 characters without control bytes", std::nullopt};
        }
        if (!clean.empty()) {
            input.notes = clean;
        }
    }

    if (raw.idempotencyKey.has_value()) {
        const std::string key = validators::AuthValidator::trim(*raw.idempotencyKey);
        if (!key.empty()) {
            if (!isValidIdempotencyKey(key)) {
                return {false, OrderErrorCode::ValidationError,
                        "Idempotency-Key must be 8-128 safe URL/ASCII characters", std::nullopt};
            }
            input.idempotencyKey = key;
        }
    }

    if (raw.customer.has_value()) {
        models::CustomerContactInput cust;
        std::string err;
        cust.name = validators::AuthValidator::trim(raw.customer->name);
        if (!validators::AuthValidator::isValidName(cust.name, err)) {
            return {false, OrderErrorCode::ValidationError, err, std::nullopt};
        }
        if (raw.customer->phone.has_value()) {
            const std::string clean = validators::AuthValidator::trim(*raw.customer->phone);
            if (!clean.empty()) {
                if (!validators::AuthValidator::isValidPhone(clean, err)) {
                    return {false, OrderErrorCode::ValidationError, err, std::nullopt};
                }
                cust.phone = clean;
            }
        }
        if (raw.customer->email.has_value()) {
            const std::string clean = validators::AuthValidator::normalizeEmail(*raw.customer->email);
            if (!clean.empty()) {
                if (!validators::AuthValidator::isValidEmail(clean, err)) {
                    return {false, OrderErrorCode::ValidationError, err, std::nullopt};
                }
                cust.email = clean;
            }
        }
        input.customer = std::move(cust);
    }

    if (raw.items.empty() || raw.items.size() > 50) {
        return {false, OrderErrorCode::ValidationError,
                "Order must contain between 1 and 50 line items", std::nullopt};
    }

    for (const auto& item : raw.items) {
        if (item.itemId == 0) {
            return {false, OrderErrorCode::ValidationError,
                    "Every item must specify a positive itemId", std::nullopt};
        }
        if (item.quantity == 0 || item.quantity > 99) {
            return {false, OrderErrorCode::ValidationError,
                    "Item quantity must be between 1 and 99", std::nullopt};
        }
        if (item.variantId.has_value() && *item.variantId == 0) {
            return {false, OrderErrorCode::ValidationError,
                    "variantId must be a positive integer", std::nullopt};
        }
        if (item.addonIds.size() > 20) {
            return {false, OrderErrorCode::ValidationError,
                    "Too many add-ons selected on a single item", std::nullopt};
        }
        models::PlaceOrderItemInput cleanItem;
        cleanItem.itemId = item.itemId;
        cleanItem.variantId = item.variantId;
        cleanItem.quantity = item.quantity;

        std::unordered_set<std::uint64_t> seenAddons;
        for (const auto aid : item.addonIds) {
            if (aid == 0) {
                return {false, OrderErrorCode::ValidationError,
                        "addonIds must contain positive integers", std::nullopt};
            }
            if (!seenAddons.insert(aid).second) {
                return {false, OrderErrorCode::ValidationError,
                        "Duplicate addonId on the same item is not allowed", std::nullopt};
            }
            cleanItem.addonIds.push_back(aid);
        }

        if (item.notes.has_value()) {
            const std::string cleanNote = validators::AuthValidator::trim(*item.notes);
            if (cleanNote.size() > 255 || hasControlChars(cleanNote)) {
                return {false, OrderErrorCode::ValidationError,
                        "Item notes must be <= 255 characters without control bytes",
                        std::nullopt};
            }
            if (!cleanNote.empty()) {
                cleanItem.notes = cleanNote;
            }
        }
        input.items.push_back(std::move(cleanItem));
    }

    input.requestHash = buildStaffRequestHash(ctx.restaurantId, input);
    const auto repoRes = repo_->createStaffOrder(ctx.restaurantId, ctx.userId, input,
                                                 generateOrderNumber());

    StaffOrderCreatePayload payload;
    switch (repoRes.status) {
        case repositories::OrderRepoStatus::Ok:
            if (repoRes.order.has_value()) {
                emitRealtimeEvent("NEW_ORDER", *repoRes.order);
            }
            payload.isReplay = false;
            payload.order = repoRes.order;
            return {true, OrderErrorCode::None, "", std::move(payload)};
        case repositories::OrderRepoStatus::IdempotencyReplay:
            payload.isReplay = true;
            payload.replayStatus = repoRes.replayStatus;
            payload.replayJson = repoRes.replayJson;
            return {true, OrderErrorCode::None, "", std::move(payload)};
        case repositories::OrderRepoStatus::IdempotencyConflict:
            return {false, OrderErrorCode::IdempotencyConflict,
                    "Idempotency-Key already used with a different request payload",
                    std::nullopt};
        case repositories::OrderRepoStatus::TableNotFound:
            return {false, OrderErrorCode::NotFound, "Dining table not found", std::nullopt};
        case repositories::OrderRepoStatus::SessionInvalid:
            return {false, OrderErrorCode::ValidationError,
                    "Dining session does not match an active session for this restaurant/table",
                    std::nullopt};
        case repositories::OrderRepoStatus::InvalidMenuSelection:
            return {false, OrderErrorCode::ValidationError,
                    "Invalid menu item, variant, or addon selection for this restaurant",
                    std::nullopt};
        case repositories::OrderRepoStatus::ItemUnavailable:
            return {false, OrderErrorCode::ItemUnavailable,
                    "One or more selected menu items are unavailable or out of stock",
                    std::nullopt};
        case repositories::OrderRepoStatus::InsufficientStock:
            return {false, OrderErrorCode::InsufficientStock,
                    repoRes.detailMessage.empty() ? "Insufficient inventory stock for order"
                                                  : repoRes.detailMessage,
                    std::nullopt};
        case repositories::OrderRepoStatus::NotFound:
        case repositories::OrderRepoStatus::InvalidTransition:
            return {false, OrderErrorCode::ValidationError, "Unable to create order", std::nullopt};
    }
    return {false, OrderErrorCode::ValidationError, "Unable to create order", std::nullopt};
}

OrderServiceResult<models::OrderRecord> OrderService::updateOrderStatus(
    const middleware::TenantContext& ctx,
    std::uint64_t orderId,
    const std::string& rawTargetStatus,
    const std::optional<std::string>& rawReason) {
    if (orderId == 0) {
        return {false, OrderErrorCode::ValidationError, "orderId must be a positive integer",
                std::nullopt};
    }

    const std::string targetStatus = toUpperAscii(validators::AuthValidator::trim(rawTargetStatus));
    if (!isValidTargetOrderStatus(targetStatus)) {
        return {false, OrderErrorCode::ValidationError,
                "target status must be one of ACCEPTED, PREPARING, READY, SERVED, COMPLETED, CANCELLED",
                std::nullopt};
    }

    std::string requiredPerm;
    if (!hasPermissionForTransition(ctx, targetStatus, requiredPerm)) {
        return {false, OrderErrorCode::Forbidden,
                "Missing permission for transition to " + targetStatus + ": " + requiredPerm,
                std::nullopt};
    }

    std::optional<std::string> cleanReason;
    if (rawReason.has_value()) {
        const std::string trimmed = validators::AuthValidator::trim(*rawReason);
        if (trimmed.size() > 255 || hasControlChars(trimmed)) {
            return {false, OrderErrorCode::ValidationError,
                    "reason must be <= 255 characters without control bytes", std::nullopt};
        }
        if (!trimmed.empty()) {
            cleanReason = trimmed;
        }
    }

    const auto repoRes = repo_->transitionOrderStatus(
        ctx.restaurantId, ctx.userId, orderId, targetStatus, cleanReason);

    switch (repoRes.status) {
        case repositories::OrderRepoStatus::Ok:
            if (repoRes.order.has_value()) {
                std::string evType;
                if (targetStatus == "ACCEPTED") {
                    evType = "ORDER_ACCEPTED";
                } else if (targetStatus == "PREPARING") {
                    evType = "ORDER_PREPARING";
                } else if (targetStatus == "READY") {
                    evType = "ORDER_READY";
                } else if (targetStatus == "SERVED") {
                    evType = "ORDER_SERVED";
                } else if (targetStatus == "CANCELLED") {
                    evType = "ORDER_CANCELLED";
                }
                if (!evType.empty()) {
                    emitRealtimeEvent(evType, *repoRes.order);
                }
            }
            return {true, OrderErrorCode::None, "", repoRes.order};
        case repositories::OrderRepoStatus::NotFound:
            return {false, OrderErrorCode::NotFound, "Order not found", std::nullopt};
        case repositories::OrderRepoStatus::InvalidTransition:
            return {false, OrderErrorCode::InvalidTransition,
                    repoRes.detailMessage.empty() ? "Cannot transition order from " + repoRes.currentStatus + " to " + targetStatus
                                                  : repoRes.detailMessage,
                    std::nullopt};
        case repositories::OrderRepoStatus::InsufficientStock:
            return {false, OrderErrorCode::InsufficientStock,
                    repoRes.detailMessage.empty() ? "Insufficient inventory stock for order"
                                                  : repoRes.detailMessage,
                    std::nullopt};
        default:
            return {false, OrderErrorCode::ValidationError, "Failed to update order status",
                    std::nullopt};
    }
}

OrderServiceResult<models::OrderRecord> OrderService::cancelOrder(
    const middleware::TenantContext& ctx,
    std::uint64_t orderId,
    const std::optional<std::string>& rawReason) {
    return updateOrderStatus(ctx, orderId, "CANCELLED", rawReason);
}

void OrderService::emitRealtimeEvent(const std::string& eventType,
                                     const models::OrderRecord& order) const {
    if (!eventHub_) {
        return;
    }
    std::optional<models::KitchenTicketRecord> ticket;
    if (kitchenRepo_) {
        ticket = kitchenRepo_->findTicketByOrderId(order.restaurantId, order.orderId);
    }
    eventHub_->publishOrderLifecycleEvent(eventType, order, ticket);
}

}  // namespace restaurant::services
