#pragma once

#include "models/Order.h"
#include "models/Table.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace restaurant::repositories {

enum class PublicOrderRepoStatus {
    Ok,
    NotFound,
    RestaurantInactive,
    InvalidQrOrSession,
    SessionClosed,
    SessionExpired,
    ItemUnavailable,
    InvalidMenuSelection,
    IdempotencyReplay,
    IdempotencyConflict
};

struct PublicSessionOpenRepoResult {
    PublicOrderRepoStatus status{PublicOrderRepoStatus::Ok};
    std::optional<models::DiningSessionRecord> session;
};

struct PlacePublicOrderRepoResult {
    PublicOrderRepoStatus status{PublicOrderRepoStatus::Ok};
    std::optional<models::OrderRecord> order;
    std::uint16_t replayStatus{200};
    std::string replayJson;
    bool openedNewSession{false};
    bool recoverSessionToken{false};
};

struct FindPublicOrderRepoResult {
    PublicOrderRepoStatus status{PublicOrderRepoStatus::NotFound};
    std::optional<models::OrderRecord> order;
};

class IPublicOrderRepository {
public:
    virtual ~IPublicOrderRepository() = default;

    virtual std::optional<models::PublicMenuPayload> getPublicMenuBySlug(
        const std::string& slug) = 0;

    virtual PublicSessionOpenRepoResult openPublicTableSession(
        const std::string& slug,
        const std::string& qrTokenHash,
        const std::string& sessionTokenHash) = 0;

    virtual PlacePublicOrderRepoResult placePublicOrder(
        const models::PlacePublicOrderInput& input,
        const std::string& generatedOrderNumber) = 0;

    virtual FindPublicOrderRepoResult findPublicOrder(
        const std::string& slug,
        std::uint64_t orderId,
        const std::string& sessionTokenHash) = 0;
};

class MySqlPublicOrderRepository final : public IPublicOrderRepository {
public:
    explicit MySqlPublicOrderRepository(std::shared_ptr<DrogonDatabase> database);

    std::optional<models::PublicMenuPayload> getPublicMenuBySlug(
        const std::string& slug) override;

    PublicSessionOpenRepoResult openPublicTableSession(
        const std::string& slug,
        const std::string& qrTokenHash,
        const std::string& sessionTokenHash) override;

    PlacePublicOrderRepoResult placePublicOrder(
        const models::PlacePublicOrderInput& input,
        const std::string& generatedOrderNumber) override;

    FindPublicOrderRepoResult findPublicOrder(
        const std::string& slug,
        std::uint64_t orderId,
        const std::string& sessionTokenHash) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
