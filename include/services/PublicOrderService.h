#pragma once

#include "models/Kitchen.h"
#include "models/Order.h"
#include "models/Table.h"
#include "repositories/KitchenRepository.h"
#include "repositories/PublicOrderRepository.h"
#include "services/KitchenEventHub.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace restaurant::services {

enum class PublicOrderErrorCode {
    None,
    ValidationError,
    NotFound,
    InvalidQrOrSession,
    SessionClosed,
    SessionExpired,
    ItemUnavailable,
    IdempotencyConflict
};

template <typename T>
struct PublicOrderServiceResult {
    bool ok{false};
    PublicOrderErrorCode errorCode{PublicOrderErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct PublicSessionOpenPayload {
    models::DiningSessionRecord session;
    std::string sessionToken;
};

struct PublicOrderPlaceRequest {
    std::string slug;
    std::optional<std::string> sessionToken;
    std::optional<std::string> qrToken;
    std::optional<models::CustomerContactInput> customer;
    std::optional<std::string> notes;
    std::optional<std::string> idempotencyKey;
    std::vector<models::PlaceOrderItemInput> items;
    std::optional<std::string> recoveryToken;
};

struct PublicOrderPlacePayload {
    bool isReplay{false};
    std::uint16_t replayStatus{201};
    std::string replayJson;
    std::optional<models::OrderRecord> order;
    std::optional<std::string> sessionToken;
};

class PublicOrderService {
public:
    PublicOrderService(
        std::shared_ptr<repositories::IPublicOrderRepository> repo,
        std::string_view recoveryKeyMaterial,
        std::shared_ptr<KitchenEventHub> eventHub = nullptr,
        std::shared_ptr<repositories::IKitchenRepository> kitchenRepo = nullptr);

    PublicOrderServiceResult<models::PublicMenuPayload> getPublicMenu(
        const std::string& rawSlug);

    PublicOrderServiceResult<PublicSessionOpenPayload> openTableSession(
        const std::string& rawSlug,
        const std::string& rawQrToken);

    PublicOrderServiceResult<PublicOrderPlacePayload> placeOrder(
        const PublicOrderPlaceRequest& raw);

    PublicOrderServiceResult<models::OrderRecord> getOrder(
        const std::string& rawSlug,
        std::uint64_t orderId,
        const std::string& rawSessionToken);

private:
    std::shared_ptr<repositories::IPublicOrderRepository> repo_;
    std::shared_ptr<KitchenEventHub> eventHub_;
    std::shared_ptr<repositories::IKitchenRepository> kitchenRepo_;
    std::string recoveryKey_;
};

}  // namespace restaurant::services
