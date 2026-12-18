#include "services/PublicOrderService.h"

#include "utils/Crypto.h"
#include "validators/AuthValidator.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

namespace restaurant::services {
namespace {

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

bool hasBadControlChars(std::string_view text) noexcept {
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

std::string buildCanonicalRequestHash(const PublicOrderPlaceRequest& req,
                                      const std::string& slug) {
    std::ostringstream oss;
    oss << slug << '|';
    if (req.notes.has_value()) {
        oss << validators::AuthValidator::trim(*req.notes);
    }
    oss << '|';
    for (const auto& it : req.items) {
        oss << it.itemId << ':' << it.variantId.value_or(0) << ':' << it.quantity << ':';
        for (const auto aid : it.addonIds) {
            oss << aid << ',';
        }
        oss << ':';
        if (it.notes.has_value()) {
            oss << validators::AuthValidator::trim(*it.notes);
        }
        oss << ';';
    }
    return utils::Crypto::sha256Hex(oss.str());
}

std::string generateOrderNumber() {
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    const std::string rnd = utils::Crypto::generateRandomTokenHex(3);
    std::string upperRnd = rnd;
    for (char& ch : upperRnd) {
        if (ch >= 'a' && ch <= 'f') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return "ORD-" + std::to_string(nowMs) + "-" + upperRnd;
}

}  // namespace

PublicOrderService::PublicOrderService(
    std::shared_ptr<repositories::IPublicOrderRepository> repo,
    std::shared_ptr<KitchenEventHub> eventHub,
    std::shared_ptr<repositories::IKitchenRepository> kitchenRepo)
    : repo_(std::move(repo)),
      eventHub_(std::move(eventHub)),
      kitchenRepo_(std::move(kitchenRepo)) {
    if (!repo_) {
        throw std::invalid_argument(
            "PublicOrderService requires a non-null IPublicOrderRepository");
    }
}

PublicOrderServiceResult<models::PublicMenuPayload> PublicOrderService::getPublicMenu(
    const std::string& rawSlug) {
    const std::string slug = validators::AuthValidator::trim(rawSlug);
    std::string err;
    if (!validators::AuthValidator::isValidSlug(slug, err)) {
        return {false, PublicOrderErrorCode::NotFound, "Restaurant not found", std::nullopt};
    }

    auto menu = repo_->getPublicMenuBySlug(slug);
    if (!menu.has_value()) {
        return {false, PublicOrderErrorCode::NotFound, "Restaurant not found", std::nullopt};
    }
    return {true, PublicOrderErrorCode::None, "OK", std::move(menu)};
}

PublicOrderServiceResult<PublicSessionOpenPayload> PublicOrderService::openTableSession(
    const std::string& rawSlug,
    const std::string& rawQrToken) {
    const std::string slug = validators::AuthValidator::trim(rawSlug);
    const std::string qrToken = validators::AuthValidator::trim(rawQrToken);
    std::string err;
    if (!validators::AuthValidator::isValidSlug(slug, err)) {
        return {false, PublicOrderErrorCode::NotFound, "Restaurant not found", std::nullopt};
    }
    if (!validators::AuthValidator::isValidToken(qrToken, err)) {
        return {false, PublicOrderErrorCode::InvalidQrOrSession, "Invalid QR code", std::nullopt};
    }

    const std::string qrHash = utils::Crypto::sha256Hex(qrToken);
    const std::string sessionToken = utils::Crypto::generateRandomTokenHex(32);
    const std::string sessionHash = utils::Crypto::sha256Hex(sessionToken);

    const auto res = repo_->openPublicTableSession(slug, qrHash, sessionHash);
    if (res.status != repositories::PublicOrderRepoStatus::Ok || !res.session.has_value()) {
        const auto code =
            (res.status == repositories::PublicOrderRepoStatus::RestaurantInactive ||
             res.status == repositories::PublicOrderRepoStatus::NotFound)
                ? PublicOrderErrorCode::NotFound
                : PublicOrderErrorCode::InvalidQrOrSession;
        return {false, code, "Invalid or inactive table QR code", std::nullopt};
    }

    PublicSessionOpenPayload payload;
    payload.session = *res.session;
    payload.sessionToken = sessionToken;
    return {true, PublicOrderErrorCode::None, "Dining session opened", std::move(payload)};
}

PublicOrderServiceResult<PublicOrderPlacePayload> PublicOrderService::placeOrder(
    const PublicOrderPlaceRequest& raw) {
    const std::string slug = validators::AuthValidator::trim(raw.slug);
    std::string err;
    if (!validators::AuthValidator::isValidSlug(slug, err)) {
        return {false, PublicOrderErrorCode::NotFound, "Restaurant not found", std::nullopt};
    }

    const bool hasSess = raw.sessionToken.has_value() &&
                         !validators::AuthValidator::trim(*raw.sessionToken).empty();
    const bool hasQr = raw.qrToken.has_value() &&
                       !validators::AuthValidator::trim(*raw.qrToken).empty();
    if (!hasSess && !hasQr) {
        return {false, PublicOrderErrorCode::ValidationError,
                "Either sessionToken or qrToken is required", std::nullopt};
    }

    models::PlacePublicOrderInput input;
    input.slug = slug;

    std::optional<std::string> generatedRawSessionToken;
    if (hasSess) {
        const std::string st = validators::AuthValidator::trim(*raw.sessionToken);
        if (!validators::AuthValidator::isValidToken(st, err)) {
            return {false, PublicOrderErrorCode::InvalidQrOrSession,
                    "Invalid dining session token", std::nullopt};
        }
        input.sessionTokenHash = utils::Crypto::sha256Hex(st);
    } else {
        const std::string qr = validators::AuthValidator::trim(*raw.qrToken);
        if (!validators::AuthValidator::isValidToken(qr, err)) {
            return {false, PublicOrderErrorCode::InvalidQrOrSession, "Invalid QR code",
                    std::nullopt};
        }
        input.qrTokenHash = utils::Crypto::sha256Hex(qr);
        generatedRawSessionToken = utils::Crypto::generateRandomTokenHex(32);
        input.generatedSessionTokenHash = utils::Crypto::sha256Hex(*generatedRawSessionToken);
    }

    if (raw.idempotencyKey.has_value()) {
        const std::string ik = validators::AuthValidator::trim(*raw.idempotencyKey);
        if (!ik.empty()) {
            if (!isValidIdempotencyKey(ik)) {
                return {false, PublicOrderErrorCode::ValidationError,
                        "Idempotency-Key must be 8 to 128 safe ASCII characters",
                        std::nullopt};
            }
            input.idempotencyKey = ik;
        }
    }

    if (raw.notes.has_value()) {
        const std::string cleanedNotes = validators::AuthValidator::trim(*raw.notes);
        if (cleanedNotes.size() > 500 || hasBadControlChars(cleanedNotes)) {
            return {false, PublicOrderErrorCode::ValidationError,
                    "Order notes must be at most 500 characters without control characters",
                    std::nullopt};
        }
        if (!cleanedNotes.empty()) {
            input.notes = cleanedNotes;
        }
    }

    if (raw.customer.has_value()) {
        models::CustomerContactInput cust;
        cust.name = validators::AuthValidator::trim(raw.customer->name);
        if (!validators::AuthValidator::isValidName(cust.name, err)) {
            return {false, PublicOrderErrorCode::ValidationError, err, std::nullopt};
        }
        if (raw.customer->phone.has_value() &&
            !validators::AuthValidator::trim(*raw.customer->phone).empty()) {
            const std::string ph = validators::AuthValidator::trim(*raw.customer->phone);
            if (!validators::AuthValidator::isValidPhone(ph, err)) {
                return {false, PublicOrderErrorCode::ValidationError, err, std::nullopt};
            }
            cust.phone = ph;
        }
        if (raw.customer->email.has_value() &&
            !validators::AuthValidator::trim(*raw.customer->email).empty()) {
            const std::string em =
                validators::AuthValidator::normalizeEmail(*raw.customer->email);
            if (!validators::AuthValidator::isValidEmail(em, err)) {
                return {false, PublicOrderErrorCode::ValidationError, err, std::nullopt};
            }
            cust.email = em;
        }
        input.customer = std::move(cust);
    }

    if (raw.items.empty() || raw.items.size() > 50) {
        return {false, PublicOrderErrorCode::ValidationError,
                "Order must include between 1 and 50 line items", std::nullopt};
    }

    for (const auto& itemReq : raw.items) {
        if (itemReq.itemId == 0) {
            return {false, PublicOrderErrorCode::ValidationError,
                    "itemId must be a positive integer", std::nullopt};
        }
        if (itemReq.quantity == 0 || itemReq.quantity > 99) {
            return {false, PublicOrderErrorCode::ValidationError,
                    "Item quantity must be between 1 and 99", std::nullopt};
        }
        if (itemReq.variantId.has_value() && *itemReq.variantId == 0) {
            return {false, PublicOrderErrorCode::ValidationError,
                    "variantId must be a positive integer", std::nullopt};
        }
        if (itemReq.addonIds.size() > 20) {
            return {false, PublicOrderErrorCode::ValidationError,
                    "At most 20 add-ons may be selected per item", std::nullopt};
        }
        std::unordered_set<std::uint64_t> seenAddons;
        for (const auto aid : itemReq.addonIds) {
            if (aid == 0 || !seenAddons.insert(aid).second) {
                return {false, PublicOrderErrorCode::ValidationError,
                        "Add-on IDs must be positive and unique per item line", std::nullopt};
            }
        }
        models::PlaceOrderItemInput itemIn = itemReq;
        if (itemIn.notes.has_value()) {
            const std::string ln = validators::AuthValidator::trim(*itemIn.notes);
            if (ln.size() > 300 || hasBadControlChars(ln)) {
                return {false, PublicOrderErrorCode::ValidationError,
                        "Item notes must be at most 300 characters", std::nullopt};
            }
            itemIn.notes = ln.empty() ? std::nullopt : std::optional<std::string>(ln);
        }
        input.items.push_back(std::move(itemIn));
    }

    input.requestHash = buildCanonicalRequestHash(raw, slug);

    const auto res = repo_->placePublicOrder(input, generateOrderNumber());
    using repositories::PublicOrderRepoStatus;
    switch (res.status) {
        case PublicOrderRepoStatus::Ok: {
            if (eventHub_ && res.order.has_value()) {
                std::optional<models::KitchenTicketRecord> ticket;
                if (kitchenRepo_) {
                    ticket = kitchenRepo_->findTicketByOrderId(
                        res.order->restaurantId, res.order->orderId);
                }
                eventHub_->publishOrderLifecycleEvent("NEW_ORDER", *res.order, ticket);
            }
            PublicOrderPlacePayload payload;
            payload.isReplay = false;
            payload.order = res.order;
            if (res.openedNewSession) {
                payload.sessionToken = generatedRawSessionToken;
            }
            return {true, PublicOrderErrorCode::None, "Order placed", std::move(payload)};
        }
        case PublicOrderRepoStatus::IdempotencyReplay: {
            PublicOrderPlacePayload payload;
            payload.isReplay = true;
            payload.replayStatus = res.replayStatus;
            payload.replayJson = res.replayJson;
            return {true, PublicOrderErrorCode::None, "Order replayed", std::move(payload)};
        }
        case PublicOrderRepoStatus::IdempotencyConflict:
            return {false, PublicOrderErrorCode::IdempotencyConflict,
                    "Idempotency-Key reused with different order payload", std::nullopt};
        case PublicOrderRepoStatus::NotFound:
        case PublicOrderRepoStatus::RestaurantInactive:
            return {false, PublicOrderErrorCode::NotFound,
                    "Restaurant or table is unavailable", std::nullopt};
        case PublicOrderRepoStatus::InvalidQrOrSession:
            return {false, PublicOrderErrorCode::InvalidQrOrSession,
                    "Invalid QR code or dining session token", std::nullopt};
        case PublicOrderRepoStatus::SessionClosed:
            return {false, PublicOrderErrorCode::SessionClosed,
                    "Dining session has already closed", std::nullopt};
        case PublicOrderRepoStatus::ItemUnavailable:
            return {false, PublicOrderErrorCode::ItemUnavailable,
                    "One or more selected menu items are currently unavailable", std::nullopt};
        case PublicOrderRepoStatus::InvalidMenuSelection:
            return {false, PublicOrderErrorCode::ValidationError,
                    "Invalid menu item, variant, or add-on selection", std::nullopt};
    }
    return {false, PublicOrderErrorCode::ValidationError, "Failed to place order", std::nullopt};
}

PublicOrderServiceResult<models::OrderRecord> PublicOrderService::getOrder(
    const std::string& rawSlug,
    std::uint64_t orderId,
    const std::string& rawSessionToken) {
    const std::string slug = validators::AuthValidator::trim(rawSlug);
    const std::string st = validators::AuthValidator::trim(rawSessionToken);
    std::string err;
    if (!validators::AuthValidator::isValidSlug(slug, err) || orderId == 0) {
        return {false, PublicOrderErrorCode::NotFound, "Order not found", std::nullopt};
    }
    if (!validators::AuthValidator::isValidToken(st, err)) {
        return {false, PublicOrderErrorCode::InvalidQrOrSession,
                "Valid dining sessionToken is required to view this order", std::nullopt};
    }
    const std::string stHash = utils::Crypto::sha256Hex(st);
    auto ord = repo_->findPublicOrder(slug, orderId, stHash);
    if (!ord.has_value()) {
        return {false, PublicOrderErrorCode::NotFound, "Order not found", std::nullopt};
    }
    return {true, PublicOrderErrorCode::None, "OK", std::move(ord)};
}

}  // namespace restaurant::services
