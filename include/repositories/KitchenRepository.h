#pragma once

#include "models/Kitchen.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class KitchenRepoStatus {
    Ok,
    NotFound,
    InvalidTransition,
    InsufficientStock
};

struct TransitionTicketRepoResult {
    KitchenRepoStatus status{KitchenRepoStatus::Ok};
    std::optional<models::KitchenTicketRecord> ticket;
    std::string currentStatus;
    std::string detailMessage;
};

bool isAllowedTicketTransition(const std::string& currentStatus,
                               const std::string& targetStatus) noexcept;

class IKitchenRepository {
public:
    virtual ~IKitchenRepository() = default;

    virtual std::vector<models::KitchenTicketRecord> listTickets(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter,
        bool activeOnly) = 0;

    virtual std::optional<models::KitchenTicketRecord> findTicketById(
        std::uint64_t restaurantId,
        std::uint64_t ticketId) = 0;

    virtual std::optional<models::KitchenTicketRecord> findTicketByOrderId(
        std::uint64_t restaurantId,
        std::uint64_t orderId) = 0;

    virtual TransitionTicketRepoResult transitionTicketStatus(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t ticketId,
        const std::string& targetStatus,
        const std::optional<std::string>& reason) = 0;
};

class MySqlKitchenRepository final : public IKitchenRepository {
public:
    explicit MySqlKitchenRepository(std::shared_ptr<DrogonDatabase> database);

    std::vector<models::KitchenTicketRecord> listTickets(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter,
        bool activeOnly) override;

    std::optional<models::KitchenTicketRecord> findTicketById(
        std::uint64_t restaurantId,
        std::uint64_t ticketId) override;

    std::optional<models::KitchenTicketRecord> findTicketByOrderId(
        std::uint64_t restaurantId,
        std::uint64_t orderId) override;

    TransitionTicketRepoResult transitionTicketStatus(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t ticketId,
        const std::string& targetStatus,
        const std::optional<std::string>& reason) override;

private:
    drogon::orm::DbClientPtr db() const;

    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
