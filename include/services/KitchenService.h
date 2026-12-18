#pragma once

#include "middleware/TenantContext.h"
#include "models/Kitchen.h"
#include "repositories/KitchenRepository.h"
#include "services/KitchenEventHub.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class KitchenErrorCode {
    None,
    ValidationError,
    Forbidden,
    NotFound,
    InvalidTransition,
    InsufficientStock
};

template <typename T>
struct KitchenServiceResult {
    bool ok{false};
    KitchenErrorCode errorCode{KitchenErrorCode::None};
    std::string message;
    std::optional<T> data;
};

class KitchenService {
public:
    KitchenService(std::shared_ptr<repositories::IKitchenRepository> repo,
                   std::shared_ptr<KitchenEventHub> eventHub = nullptr);

    KitchenServiceResult<std::vector<models::KitchenTicketRecord>> listTickets(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawStatus,
        bool activeOnly);

    KitchenServiceResult<models::KitchenTicketRecord> getTicket(
        const middleware::TenantContext& ctx,
        std::uint64_t ticketId);

    KitchenServiceResult<models::KitchenTicketRecord> startTicket(
        const middleware::TenantContext& ctx,
        std::uint64_t ticketId,
        const std::optional<std::string>& rawReason);

    KitchenServiceResult<models::KitchenTicketRecord> readyTicket(
        const middleware::TenantContext& ctx,
        std::uint64_t ticketId,
        const std::optional<std::string>& rawReason);

    KitchenServiceResult<models::KitchenTicketRecord> updateTicketStatus(
        const middleware::TenantContext& ctx,
        std::uint64_t ticketId,
        const std::string& rawTargetStatus,
        const std::optional<std::string>& rawReason);

private:
    void emitTicketEvent(const models::KitchenTicketRecord& ticket) const;

    std::shared_ptr<repositories::IKitchenRepository> repo_;
    std::shared_ptr<KitchenEventHub> eventHub_;
};

}  // namespace restaurant::services
