#include "services/KitchenService.h"

#include "middleware/Rbac.h"
#include "validators/AuthValidator.h"

#include <chrono>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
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

bool isValidTicketFilter(const std::string& status) noexcept {
    return status == "PENDING" || status == "ACCEPTED" || status == "PREPARING" ||
           status == "READY" || status == "CANCELLED";
}

bool isValidTargetTicketStatus(const std::string& status) noexcept {
    return status == "ACCEPTED" || status == "PREPARING" || status == "READY" ||
           status == "CANCELLED";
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

std::string currentUtcIso8601() {
    const auto now = std::chrono::system_clock::now();
    const auto t = std::chrono::system_clock::to_time_t(now);
    std::tm tmUtc{};
#ifdef _WIN32
    gmtime_s(&tmUtc, &t);
#else
    gmtime_r(&t, &tmUtc);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tmUtc, "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

std::string mapTicketStatusToEventType(const std::string& status) {
    if (status == "ACCEPTED") {
        return "ORDER_ACCEPTED";
    }
    if (status == "PREPARING") {
        return "ORDER_PREPARING";
    }
    if (status == "READY") {
        return "ORDER_READY";
    }
    if (status == "CANCELLED") {
        return "ORDER_CANCELLED";
    }
    return "NEW_ORDER";
}

}  // namespace

KitchenService::KitchenService(std::shared_ptr<repositories::IKitchenRepository> repo,
                               std::shared_ptr<KitchenEventHub> eventHub)
    : repo_(std::move(repo)), eventHub_(std::move(eventHub)) {
    if (!repo_) {
        throw std::invalid_argument("KitchenService requires a non-null IKitchenRepository");
    }
}

KitchenServiceResult<std::vector<models::KitchenTicketRecord>> KitchenService::listTickets(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawStatus,
    bool activeOnly) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kKitchenRead))) {
        return {false, KitchenErrorCode::Forbidden, "Missing permission: kitchen.read",
                std::nullopt};
    }

    std::optional<std::string> normalizedStatus;
    if (rawStatus.has_value()) {
        const std::string trimmed = toUpperAscii(validators::AuthValidator::trim(*rawStatus));
        if (!trimmed.empty()) {
            if (!isValidTicketFilter(trimmed)) {
                return {false, KitchenErrorCode::ValidationError,
                        "status filter must be one of PENDING, ACCEPTED, PREPARING, READY, CANCELLED",
                        std::nullopt};
            }
            normalizedStatus = trimmed;
        }
    }

    return {true, KitchenErrorCode::None, "",
            repo_->listTickets(ctx.restaurantId, normalizedStatus, activeOnly)};
}

KitchenServiceResult<models::KitchenTicketRecord> KitchenService::getTicket(
    const middleware::TenantContext& ctx,
    std::uint64_t ticketId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kKitchenRead))) {
        return {false, KitchenErrorCode::Forbidden, "Missing permission: kitchen.read",
                std::nullopt};
    }
    if (ticketId == 0) {
        return {false, KitchenErrorCode::ValidationError, "ticketId must be a positive integer",
                std::nullopt};
    }

    auto ticket = repo_->findTicketById(ctx.restaurantId, ticketId);
    if (!ticket.has_value()) {
        return {false, KitchenErrorCode::NotFound, "Kitchen ticket not found", std::nullopt};
    }
    return {true, KitchenErrorCode::None, "", std::move(ticket)};
}

KitchenServiceResult<models::KitchenTicketRecord> KitchenService::startTicket(
    const middleware::TenantContext& ctx,
    std::uint64_t ticketId,
    const std::optional<std::string>& rawReason) {
    return updateTicketStatus(ctx, ticketId, "PREPARING", rawReason);
}

KitchenServiceResult<models::KitchenTicketRecord> KitchenService::readyTicket(
    const middleware::TenantContext& ctx,
    std::uint64_t ticketId,
    const std::optional<std::string>& rawReason) {
    return updateTicketStatus(ctx, ticketId, "READY", rawReason);
}

KitchenServiceResult<models::KitchenTicketRecord> KitchenService::updateTicketStatus(
    const middleware::TenantContext& ctx,
    std::uint64_t ticketId,
    const std::string& rawTargetStatus,
    const std::optional<std::string>& rawReason) {
    if (ticketId == 0) {
        return {false, KitchenErrorCode::ValidationError, "ticketId must be a positive integer",
                std::nullopt};
    }

    const std::string targetStatus = toUpperAscii(validators::AuthValidator::trim(rawTargetStatus));
    if (!isValidTargetTicketStatus(targetStatus)) {
        return {false, KitchenErrorCode::ValidationError,
                "status must be one of ACCEPTED, PREPARING, READY, CANCELLED", std::nullopt};
    }

    if (targetStatus == "CANCELLED") {
        if (!ctx.hasPermission(std::string(rbac::Permissions::kOrdersCancel))) {
            return {false, KitchenErrorCode::Forbidden, "Missing permission: orders.cancel",
                    std::nullopt};
        }
    } else if (!ctx.hasPermission(std::string(rbac::Permissions::kKitchenUpdate))) {
        return {false, KitchenErrorCode::Forbidden, "Missing permission: kitchen.update",
                std::nullopt};
    }

    std::optional<std::string> cleanReason;
    if (rawReason.has_value()) {
        const std::string trimmed = validators::AuthValidator::trim(*rawReason);
        if (trimmed.size() > 255 || hasControlChars(trimmed)) {
            return {false, KitchenErrorCode::ValidationError,
                    "reason must be <= 255 characters without control bytes", std::nullopt};
        }
        if (!trimmed.empty()) {
            cleanReason = trimmed;
        }
    }

    const auto repoRes = repo_->transitionTicketStatus(
        ctx.restaurantId, ctx.userId, ticketId, targetStatus, cleanReason);

    switch (repoRes.status) {
        case repositories::KitchenRepoStatus::Ok:
            if (repoRes.ticket.has_value()) {
                emitTicketEvent(*repoRes.ticket);
            }
            return {true, KitchenErrorCode::None, "", repoRes.ticket};
        case repositories::KitchenRepoStatus::NotFound:
            return {false, KitchenErrorCode::NotFound, "Kitchen ticket not found", std::nullopt};
        case repositories::KitchenRepoStatus::InvalidTransition:
            return {false, KitchenErrorCode::InvalidTransition,
                    "Cannot transition kitchen ticket from " + repoRes.currentStatus + " to " +
                        targetStatus,
                    std::nullopt};
        case repositories::KitchenRepoStatus::InsufficientStock:
            return {false, KitchenErrorCode::InsufficientStock,
                    repoRes.detailMessage.empty() ? "Insufficient inventory stock for kitchen order"
                                                  : repoRes.detailMessage,
                    std::nullopt};
    }
    return {false, KitchenErrorCode::ValidationError, "Unable to update kitchen ticket",
            std::nullopt};
}

void KitchenService::emitTicketEvent(const models::KitchenTicketRecord& ticket) const {
    if (!eventHub_) {
        return;
    }
    models::RealtimeOrderEvent ev;
    ev.eventType = mapTicketStatusToEventType(ticket.status);
    ev.restaurantId = ticket.restaurantId;
    ev.orderId = ticket.orderId;
    ev.ticketId = ticket.ticketId;
    ev.orderNumber = ticket.orderNumber;
    ev.orderStatus = ticket.orderStatus;
    ev.ticketStatus = ticket.status;
    ev.tableId = ticket.tableId;
    ev.tableName = ticket.tableName;
    ev.occurredAt = currentUtcIso8601();
    ev.ticket = ticket;
    eventHub_->broadcastOrderEvent(ev);
}

}  // namespace restaurant::services
