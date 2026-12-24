#include "controllers/PublicOrderController.h"
#include "middleware/RateLimiter.h"
#include "models/PublicDiningSessionLifetime.h"
#include "repositories/PublicOrderRepository.h"
#include "services/PublicOrderService.h"
#include "utils/Crypto.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using restaurant::models::DiningSessionRecord;
using restaurant::models::OrderItemAddonSnapshot;
using restaurant::models::OrderItemRecord;
using restaurant::models::OrderRecord;
using restaurant::models::PlacePublicOrderInput;
using restaurant::models::PublicMenuCategory;
using restaurant::models::PublicMenuPayload;
using restaurant::repositories::FindPublicOrderRepoResult;
using restaurant::repositories::IPublicOrderRepository;
using restaurant::repositories::PlacePublicOrderRepoResult;
using restaurant::repositories::PublicOrderRepoStatus;
using restaurant::repositories::PublicSessionOpenRepoResult;

std::string formatCents(std::int64_t cents) {
    std::ostringstream oss;
    oss << (cents / 100) << '.' << std::setw(2) << std::setfill('0') << (cents % 100);
    return oss.str();
}

class InMemoryPublicOrderRepo final : public IPublicOrderRepository {
public:
    struct SeededItem {
        std::uint64_t restaurantId{1};
        std::uint64_t itemId{0};
        std::uint64_t categoryId{1};
        std::string name;
        std::int64_t priceCents{0};
        std::string availability{"AVAILABLE"};
    };
    struct SeededVariant {
        std::uint64_t restaurantId{1};
        std::uint64_t itemId{0};
        std::uint64_t variantId{0};
        std::string name;
        std::int64_t deltaCents{0};
    };
    struct SeededAddon {
        std::uint64_t restaurantId{1};
        std::uint64_t itemId{0};
        std::uint64_t addonId{0};
        std::string name;
        std::int64_t priceCents{0};
    };

    std::string restaurantSlug{"sharma-rest"};
    std::string restaurantStatus{"ACTIVE"};
    std::int64_t taxBps{500};  // 5.00%
    std::string tableQrHash;
    std::string secondTableQrHash;
    std::uint64_t tableId{101};
    std::string tableName{"T1"};
    std::vector<SeededItem> items;
    std::vector<SeededVariant> variants;
    std::vector<SeededAddon> addons;
    std::unordered_map<std::string, DiningSessionRecord> sessionsByHash;
    struct StoredOrder {
        std::string requestHash;
        std::string response;
        std::uint64_t orderId;
    };
    std::unordered_map<std::string, StoredOrder> idemStore;
    std::unordered_map<std::uint64_t, OrderRecord> orders;
    std::uint64_t nextSessionId{1};
    std::uint64_t nextOrderId{1};

    std::optional<PublicMenuPayload> getPublicMenuBySlug(const std::string& slug) override {
        if (slug != restaurantSlug || restaurantStatus != "ACTIVE") {
            return std::nullopt;
        }
        PublicMenuPayload p;
        p.slug = restaurantSlug;
        p.restaurantName = "Sharma Restaurant";
        p.restaurantType = "Casual Dining";
        p.currency = "INR";
        p.taxRatePercent = "5.00";
        PublicMenuCategory cat;
        cat.categoryId = 1;
        cat.name = "Pizza";
        cat.displayOrder = 1;
        for (const auto& si : items) {
            if (si.availability == "UNAVAILABLE") {
                continue;
            }
            restaurant::models::MenuItemRecord mi;
            mi.itemId = si.itemId;
            mi.categoryId = si.categoryId;
            mi.name = si.name;
            mi.price = formatCents(si.priceCents);
            mi.availabilityStatus = si.availability;
            mi.dietaryLabel = "VEG";
            cat.items.push_back(std::move(mi));
        }
        p.categories.push_back(std::move(cat));
        return p;
    }

    PublicSessionOpenRepoResult openPublicTableSession(
        const std::string& slug,
        const std::string& qrTokenHash,
        const std::string& sessionTokenHash) override {
        if (slug != restaurantSlug || restaurantStatus != "ACTIVE") {
            return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt};
        }
        if (qrTokenHash != tableQrHash) {
            return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt};
        }
        DiningSessionRecord rec;
        rec.sessionId = nextSessionId_++;
        rec.restaurantId = 1;
        rec.tableId = tableId;
        rec.tableName = tableName;
        rec.status = "OPEN";
        rec.openedAt = "2026-12-18T12:00:00Z";
        sessionsByHash[sessionTokenHash] = rec;
        return {PublicOrderRepoStatus::Ok, rec};
    }

    PlacePublicOrderRepoResult placePublicOrder(
        const PlacePublicOrderInput& input,
        const std::string& generatedOrderNumber) override {
        if (input.slug != restaurantSlug || restaurantStatus != "ACTIVE") {
            return {PublicOrderRepoStatus::RestaurantInactive, std::nullopt, 404, "", false};
        }
        std::uint64_t sessId = 0;
        std::uint64_t requestedTable = tableId;
        const bool usesSession = input.sessionTokenHash.has_value();
        if (usesSession) {
            const auto sIt = sessionsByHash.find(*input.sessionTokenHash);
            if (sIt == sessionsByHash.end()) {
                return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
            }
            if (sIt->second.status != "OPEN") {
                return {PublicOrderRepoStatus::SessionClosed, std::nullopt, 409, "", false};
            }
            sessId = sIt->second.sessionId;
            requestedTable = sIt->second.tableId;
        } else if (input.qrTokenHash && *input.qrTokenHash == secondTableQrHash) {
            requestedTable = tableId + 1;
        } else if (!input.qrTokenHash || *input.qrTokenHash != tableQrHash) {
            return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
        }

        if (input.idempotencyKey) {
            const auto it = idemStore.find(*input.idempotencyKey);
            if (it != idemStore.end()) {
                const auto& stored = it->second;
                const auto& order = orders.at(stored.orderId);
                if (stored.requestHash != input.requestHash || requestedTable != order.tableId ||
                    (usesSession && sessId != order.sessionId)) {
                    return {PublicOrderRepoStatus::IdempotencyConflict, std::nullopt, 409, "", false};
                }
                if (!usesSession) {
                    if (!input.recoverableQrSession || !input.generatedSessionTokenHash) {
                        return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
                    }
                    const auto tracking = sessionsByHash.find(*input.generatedSessionTokenHash);
                    if (tracking == sessionsByHash.end() || tracking->second.sessionId != order.sessionId ||
                        tracking->second.status != "OPEN") {
                        return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
                    }
                }
                return {PublicOrderRepoStatus::IdempotencyReplay, std::nullopt, 201,
                        stored.response, false, !usesSession};
            }
        }

        if (!usesSession) {
            if (!input.generatedSessionTokenHash) {
                return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
            }
            DiningSessionRecord rec;
            rec.sessionId = nextSessionId_++;
            rec.restaurantId = 1;
            rec.tableId = requestedTable;
            rec.tableName = tableName;
            rec.status = "OPEN";
            sessionsByHash[*input.generatedSessionTokenHash] = rec;
            sessId = rec.sessionId;
        }

        OrderRecord ord;
        ord.orderId = nextOrderId_++;
        ord.restaurantId = 1;
        ord.tableId = requestedTable;
        ord.tableName = tableName;
        ord.sessionId = sessId;
        ord.orderNumber = generatedOrderNumber;
        ord.orderSource = "QR_CUSTOMER";
        ord.status = "PLACED";
        ord.paymentStatus = "UNPAID";
        ord.currency = "INR";
        ord.notes = input.notes;
        ord.createdAt = "2026-12-18T12:05:00Z";
        ord.updatedAt = "2026-12-18T12:05:00Z";

        std::int64_t subtotalCents = 0;
        for (const auto& li : input.items) {
            const SeededItem* foundItem = nullptr;
            for (const auto& si : items) {
                if (si.itemId == li.itemId && si.restaurantId == 1) {
                    foundItem = &si;
                    break;
                }
            }
            if (!foundItem) {
                return {PublicOrderRepoStatus::InvalidMenuSelection, std::nullopt, 400, "", false};
            }
            if (foundItem->availability != "AVAILABLE") {
                return {PublicOrderRepoStatus::ItemUnavailable, std::nullopt, 409, "", false};
            }

            std::int64_t unitCents = foundItem->priceCents;
            OrderItemRecord oi;
            oi.orderItemId = ord.items.size() + 1;
            oi.itemId = li.itemId;
            oi.itemNameSnapshot = foundItem->name;
            oi.quantity = li.quantity;
            oi.notes = li.notes;

            if (li.variantId.has_value()) {
                const SeededVariant* foundVar = nullptr;
                for (const auto& sv : variants) {
                    if (sv.itemId == li.itemId && sv.variantId == *li.variantId) {
                        foundVar = &sv;
                        break;
                    }
                }
                if (!foundVar) {
                    return {PublicOrderRepoStatus::InvalidMenuSelection, std::nullopt, 400, "", false};
                }
                oi.variantId = *li.variantId;
                oi.variantNameSnapshot = foundVar->name;
                unitCents += foundVar->deltaCents;
            }
            oi.unitPriceSnapshot = formatCents(unitCents);

            std::int64_t addonSum = 0;
            for (const auto aid : li.addonIds) {
                const SeededAddon* foundAo = nullptr;
                for (const auto& sa : addons) {
                    if (sa.itemId == li.itemId && sa.addonId == aid) {
                        foundAo = &sa;
                        break;
                    }
                }
                if (!foundAo) {
                    return {PublicOrderRepoStatus::InvalidMenuSelection, std::nullopt, 400, "", false};
                }
                addonSum += foundAo->priceCents;
                OrderItemAddonSnapshot snap;
                snap.addonId = aid;
                snap.addonNameSnapshot = foundAo->name;
                snap.priceSnapshot = formatCents(foundAo->priceCents);
                oi.addons.push_back(std::move(snap));
            }

            const std::int64_t lineCents =
                (unitCents + addonSum) * static_cast<std::int64_t>(li.quantity);
            oi.lineTotal = formatCents(lineCents);
            subtotalCents += lineCents;
            ord.items.push_back(std::move(oi));
        }

        const std::int64_t taxCents = (subtotalCents * taxBps + 5000) / 10000;
        const std::int64_t totalCents = subtotalCents + taxCents;
        ord.subtotal = formatCents(subtotalCents);
        ord.taxAmount = formatCents(taxCents);
        ord.discountAmount = "0.00";
        ord.totalAmount = formatCents(totalCents);
        orders[ord.orderId] = ord;

        if (input.idempotencyKey.has_value()) {
            Json::Value body;
            body["message"] = "Order placed";
            body["order"]["orderId"] = static_cast<Json::UInt64>(ord.orderId);
            body["order"]["orderNumber"] = ord.orderNumber;
            body["order"]["totalAmount"] = ord.totalAmount;
            Json::StreamWriterBuilder b;
            b["indentation"] = "";
            idemStore[*input.idempotencyKey] = {input.requestHash, Json::writeString(b, body), ord.orderId};
        }

        return {PublicOrderRepoStatus::Ok, ord, 201, "", !usesSession};
    }

    FindPublicOrderRepoResult findPublicOrder(const std::string& slug,
                                              std::uint64_t orderId,
                                              const std::string& sessionTokenHash) override {
        if (slug != restaurantSlug || restaurantStatus != "ACTIVE") {
            return {};
        }
        const auto sIt = sessionsByHash.find(sessionTokenHash);
        const auto oIt = orders.find(orderId);
        if (sIt == sessionsByHash.end() || oIt == orders.end() ||
            oIt->second.sessionId != sIt->second.sessionId) {
            return {};
        }
        if (sIt->second.status == "EXPIRED") {
            return {PublicOrderRepoStatus::SessionExpired, std::nullopt};
        }
        return {PublicOrderRepoStatus::Ok, oIt->second};
    }

private:
    std::uint64_t nextSessionId_{1};
    std::uint64_t nextOrderId_{1};
};

drogon::HttpRequestPtr makePublicReq(drogon::HttpMethod method, const std::string& body = "") {
    auto req = drogon::HttpRequest::newHttpRequest();
    req->setMethod(method);
    if (!body.empty()) {
        req->setContentTypeCode(drogon::CT_APPLICATION_JSON);
        req->setBody(body);
    }
    return req;
}

}  // namespace

TEST(PublicOrderTest, QrSessionServerPricingIdempotencyAndAccessControl) {
    auto repo = std::make_shared<InMemoryPublicOrderRepo>();
    const std::string rawQr = restaurant::utils::Crypto::generateRandomTokenHex(32);
    repo->tableQrHash = restaurant::utils::Crypto::sha256Hex(rawQr);
    repo->items.push_back({1, 10, 1, "Margherita", 25000, "AVAILABLE"});
    repo->items.push_back({1, 11, 1, "Out Of Stock Pizza", 30000, "OUT_OF_STOCK"});
    repo->variants.push_back({1, 10, 20, "Large", 10000});
    repo->addons.push_back({1, 10, 30, "Extra Cheese", 5000});

    auto svc = std::make_shared<restaurant::services::PublicOrderService>(
        repo, std::string(32, 'k'));
    auto limiter = std::make_shared<restaurant::middleware::RateLimiter>(
        100, std::chrono::seconds(60));
    restaurant::controllers::PublicOrderController::setDependencies(svc, limiter);
    restaurant::controllers::PublicOrderController ctrl;

    // 1. Public menu resolves active tenant & hides non-existent tenants
    drogon::HttpResponsePtr resp;
    ctrl.getMenu(
        makePublicReq(drogon::Get),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, "sharma-rest");
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*resp->getJsonObject())["restaurant"]["taxRatePercent"].asString(), "5.00");

    ctrl.getMenu(
        makePublicReq(drogon::Get),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, "missing-rest");
    EXPECT_EQ(resp->statusCode(), drogon::k404NotFound);

    // 2. Open table session via QR -> returns CSPRNG sessionToken
    ctrl.openTableSession(
        makePublicReq(drogon::Post, std::string(R"({"qrToken":")") + rawQr + R"("})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, "sharma-rest");
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    const std::string sessionToken = (*resp->getJsonObject())["sessionToken"].asString();
    EXPECT_EQ(sessionToken.size(), 64U);

    // 3. Place order using server-side pricing: (250 + 100 + 50) * 2 = 800.00 subtotal, 5% tax = 40.00, total = 840.00
    // Client-supplied fake price fields are completely ignored.
    const std::string orderBody =
        std::string(R"({"sessionToken":")") + sessionToken +
        R"(","notes":"No onions","customer":{"name":"Rohan","phone":"+91 9876543210"},"items":[{"itemId":10,"variantId":20,"addonIds":[30],"quantity":2,"price":"0.01"}]})";
    auto reqPlace = makePublicReq(drogon::Post, orderBody);
    reqPlace->addHeader("Idempotency-Key", "idem-order-key-001");
    ctrl.placeOrder(
        reqPlace, [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, "sharma-rest");
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    const auto ordJson = (*resp->getJsonObject())["order"];
    EXPECT_EQ(ordJson["subtotal"].asString(), "800.00");
    EXPECT_EQ(ordJson["taxAmount"].asString(), "40.00");
    EXPECT_EQ(ordJson["totalAmount"].asString(), "840.00");
    const std::string orderId = std::to_string(ordJson["orderId"].asUInt64());

    // 4. Idempotent replay -> exact 201 replay with zero duplicate order
    auto reqReplay = makePublicReq(drogon::Post, orderBody);
    reqReplay->addHeader("Idempotency-Key", "idem-order-key-001");
    ctrl.placeOrder(
        reqReplay, [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, "sharma-rest");
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    EXPECT_EQ(resp->getHeader("Idempotency-Replayed"), "true");
    EXPECT_EQ(repo->orders.size(), 1U);

    // 5. Same Idempotency-Key with modified payload -> 409 IDEMPOTENCY_CONFLICT
    const std::string conflictBody =
        std::string(R"({"sessionToken":")") + sessionToken +
        R"(","items":[{"itemId":10,"quantity":1}]})";
    auto reqConflict = makePublicReq(drogon::Post, conflictBody);
    reqConflict->addHeader("Idempotency-Key", "idem-order-key-001");
    ctrl.placeOrder(
        reqConflict, [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, "sharma-rest");
    EXPECT_EQ(resp->statusCode(), drogon::k409Conflict);

    // 6. Out-of-stock item rejected -> 409 ITEM_UNAVAILABLE
    const std::string oosBody =
        std::string(R"({"sessionToken":")") + sessionToken +
        R"(","items":[{"itemId":11,"quantity":1}]})";
    ctrl.placeOrder(
        makePublicReq(drogon::Post, oosBody),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, "sharma-rest");
    EXPECT_EQ(resp->statusCode(), drogon::k409Conflict);

    // 7. Customer order tracking requires matching sessionToken
    auto getWithTok = makePublicReq(drogon::Get);
    getWithTok->addHeader("X-Session-Token", sessionToken);
    ctrl.getOrder(
        getWithTok, [&resp](const drogon::HttpResponsePtr& r) { resp = r; },
        "sharma-rest", orderId);
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*resp->getJsonObject())["order"]["totalAmount"].asString(), "840.00");
    EXPECT_EQ(resp->getHeader("Cache-Control"), "no-store");

    auto getWithQueryToken = makePublicReq(drogon::Get);
    getWithQueryToken->setParameter("sessionToken", sessionToken);
    getWithQueryToken->addHeader("X-Session-Token", sessionToken);
    ctrl.getOrder(
        getWithQueryToken, [&resp](const drogon::HttpResponsePtr& r) { resp = r; },
        "sharma-rest", orderId);
    ASSERT_EQ(resp->statusCode(), drogon::k400BadRequest);
    EXPECT_EQ(resp->getHeader("Cache-Control"), "no-store");
    EXPECT_EQ(std::string(resp->body()).find(sessionToken), std::string::npos);

    auto getWrongTok = makePublicReq(drogon::Get);
    getWrongTok->addHeader("X-Session-Token", restaurant::utils::Crypto::generateRandomTokenHex(32));
    ctrl.getOrder(
        getWrongTok, [&resp](const drogon::HttpResponsePtr& r) { resp = r; },
        "sharma-rest", orderId);
    EXPECT_EQ(resp->statusCode(), drogon::k404NotFound);

    repo->sessionsByHash.at(restaurant::utils::Crypto::sha256Hex(sessionToken)).status = "EXPIRED";
    ctrl.getOrder(
        getWithTok, [&resp](const drogon::HttpResponsePtr& r) { resp = r; },
        "sharma-rest", orderId);
    ASSERT_EQ(resp->statusCode(), drogon::k401Unauthorized);
    const auto& expiredBody = *resp->getJsonObject();
    EXPECT_EQ(expiredBody["error"]["code"].asString(), "SESSION_EXPIRED");
    EXPECT_FALSE(expiredBody.isMember("order"));
    EXPECT_EQ(std::string(resp->body()).find(sessionToken), std::string::npos);
    EXPECT_EQ(resp->getHeader("Cache-Control"), "no-store");
    EXPECT_EQ(repo->orders.size(), 1U);

    ctrl.getOrder(
        getWrongTok, [&resp](const drogon::HttpResponsePtr& r) { resp = r; },
        "sharma-rest", orderId);
    ASSERT_EQ(resp->statusCode(), drogon::k404NotFound);
    EXPECT_EQ((*resp->getJsonObject())["error"]["code"].asString(), "NOT_FOUND");

    ctrl.getOrder(
        getWithTok, [&resp](const drogon::HttpResponsePtr& r) { resp = r; },
        "missing-rest", orderId);
    ASSERT_EQ(resp->statusCode(), drogon::k404NotFound);
    EXPECT_EQ((*resp->getJsonObject())["error"]["code"].asString(), "NOT_FOUND");
}

TEST(PublicOrderTest, ReplayRequiresOriginalDiningContextAndCanRecoverQrTracking) {
    using restaurant::utils::Crypto;
    auto repo = std::make_shared<InMemoryPublicOrderRepo>();
    const auto firstQr = Crypto::generateRandomTokenHex();
    const auto otherQr = Crypto::generateRandomTokenHex();
    repo->tableQrHash = Crypto::sha256Hex(firstQr);
    repo->secondTableQrHash = Crypto::sha256Hex(otherQr);
    repo->items.push_back({1, 10, 1, "Rice", 2500, "AVAILABLE"});
    auto service = std::make_shared<restaurant::services::PublicOrderService>(
        repo, std::string(32, 'k'));
    restaurant::controllers::PublicOrderController::setDependencies(service, nullptr);
    restaurant::controllers::PublicOrderController controller;

    const auto firstSession = service->openTableSession("sharma-rest", firstQr);
    const auto otherSession = service->openTableSession("sharma-rest", firstQr);
    ASSERT_TRUE(firstSession.ok);
    ASSERT_TRUE(otherSession.ok);

    Json::Value payload;
    payload["items"][0]["itemId"] = 10;
    payload["items"][0]["quantity"] = 1;
    payload["customer"]["name"] = "Rohan";
    payload["customer"]["email"] = "rohan@example.com";

    auto submit = [&](const Json::Value& body, const std::string& key,
                      const std::string& proof = "", const std::string& slug = "sharma-rest") {
        Json::StreamWriterBuilder writer;
        auto req = makePublicReq(drogon::Post, Json::writeString(writer, body));
        req->addHeader("Idempotency-Key", key);
        if (!proof.empty()) {
            req->addHeader("X-Order-Recovery-Token", proof);
        }
        drogon::HttpResponsePtr response;
        controller.placeOrder(req, [&](const drogon::HttpResponsePtr& result) {
            response = result;
        }, slug);
        return response;
    };

    Json::Value sessionPayload = payload;
    sessionPayload["sessionToken"] = firstSession.data->sessionToken;
    auto created = submit(sessionPayload, "session-order-key");
    ASSERT_EQ(created->statusCode(), drogon::k201Created);
    auto replay = submit(sessionPayload, "SESSION-ORDER-KEY");
    ASSERT_EQ(replay->statusCode(), drogon::k201Created);
    EXPECT_EQ(replay->getHeader("Idempotency-Replayed"), "true");
    EXPECT_EQ((*replay->getJsonObject())["order"]["orderId"].asUInt64(),
              (*created->getJsonObject())["order"]["orderId"].asUInt64());
    EXPECT_FALSE(replay->getJsonObject()->isMember("sessionToken"));

    Json::Value changed = sessionPayload;
    changed["sessionToken"] = otherSession.data->sessionToken;
    EXPECT_EQ(submit(changed, "session-order-key")->statusCode(), drogon::k409Conflict);
    changed["sessionToken"] = Crypto::generateRandomTokenHex();
    auto unauthorized = submit(changed, "session-order-key");
    EXPECT_EQ(unauthorized->statusCode(), drogon::k401Unauthorized);
    EXPECT_FALSE(unauthorized->getJsonObject()->isMember("order"));
    changed = sessionPayload;
    changed["customer"]["email"] = "another@example.com";
    EXPECT_EQ(submit(changed, "session-order-key")->statusCode(), drogon::k409Conflict);
    EXPECT_EQ(submit(sessionPayload, "session-order-key", "", "another-rest")->statusCode(),
              drogon::k404NotFound);

    Json::Value qrPayload = payload;
    qrPayload["qrToken"] = firstQr;
    const auto proof = Crypto::generateRandomTokenHex();
    // Discard the first response, as a client with a lost response would.
    ASSERT_EQ(submit(qrPayload, "qr-recovery-key", proof)->statusCode(), drogon::k201Created);
    auto recovered = submit(qrPayload, "QR-RECOVERY-KEY", proof);
    ASSERT_EQ(recovered->statusCode(), drogon::k201Created);
    EXPECT_EQ(recovered->getHeader("Idempotency-Replayed"), "true");
    EXPECT_EQ(recovered->getHeader("Cache-Control"), "no-store");
    const auto tracking = (*recovered->getJsonObject())["sessionToken"].asString();
    const auto orderId = (*recovered->getJsonObject())["order"]["orderId"].asUInt64();
    EXPECT_EQ(tracking.size(), 64U);
    EXPECT_TRUE(service->getOrder("sharma-rest", orderId, tracking).ok);
    EXPECT_EQ((*submit(qrPayload, "qr-recovery-key", proof)->getJsonObject())["sessionToken"].asString(),
              tracking);
    EXPECT_EQ(submit(qrPayload, "qr-recovery-key")->statusCode(), drogon::k409Conflict);
    EXPECT_EQ(submit(qrPayload, "qr-recovery-key", Crypto::generateRandomTokenHex())->statusCode(),
              drogon::k409Conflict);

    changed = qrPayload;
    changed["qrToken"] = otherQr;
    EXPECT_EQ(submit(changed, "qr-recovery-key", proof)->statusCode(), drogon::k409Conflict);
    changed["qrToken"] = Crypto::generateRandomTokenHex();
    EXPECT_EQ(submit(changed, "qr-recovery-key", proof)->statusCode(), drogon::k401Unauthorized);
    EXPECT_EQ(repo->orders.size(), 2U);

    ASSERT_EQ(submit(qrPayload, "qr-no-proof-key")->statusCode(), drogon::k201Created);
    EXPECT_EQ(submit(qrPayload, "qr-no-proof-key")->statusCode(), drogon::k401Unauthorized);
}

TEST(PublicDiningSessionLifetimeTest, OpenSessionExpiresAtSeventyTwoHours) {
    using namespace std::chrono;
    using restaurant::models::PublicSessionLifetime;
    using restaurant::models::publicSessionLifetime;

    const auto deadline = hours{72};
    EXPECT_EQ(publicSessionLifetime("OPEN", deadline - milliseconds{1}, std::nullopt),
              PublicSessionLifetime::Open);
    EXPECT_EQ(publicSessionLifetime("OPEN", deadline, std::nullopt),
              PublicSessionLifetime::Expired);
    EXPECT_EQ(publicSessionLifetime("OPEN", deadline + milliseconds{1}, std::nullopt),
              PublicSessionLifetime::Expired);
}

TEST(PublicDiningSessionLifetimeTest, ClosedSessionEndsAtTheEarlierDeadline) {
    using namespace std::chrono;
    using restaurant::models::PublicSessionLifetime;
    using restaurant::models::publicSessionLifetime;

    EXPECT_EQ(publicSessionLifetime("CLOSED", hours{40}, hours{24} - milliseconds{1}),
              PublicSessionLifetime::ClosedGrace);
    EXPECT_EQ(publicSessionLifetime("CLOSED", hours{40}, hours{24}),
              PublicSessionLifetime::Expired);
    EXPECT_EQ(publicSessionLifetime("CLOSED", hours{72} - milliseconds{1}, hours{1}),
              PublicSessionLifetime::ClosedGrace);
    EXPECT_EQ(publicSessionLifetime("CLOSED", hours{72}, hours{1}),
              PublicSessionLifetime::Expired);
    EXPECT_EQ(publicSessionLifetime("CLOSED", hours{72} + milliseconds{1}, hours{1}),
              PublicSessionLifetime::Expired);
}

TEST(PublicDiningSessionLifetimeTest, RevokedAndInvalidTimestampsFailClosed) {
    using namespace std::chrono;
    using restaurant::models::PublicSessionLifetime;
    using restaurant::models::publicSessionLifetime;

    EXPECT_EQ(publicSessionLifetime("EXPIRED", microseconds::zero(), std::nullopt),
              PublicSessionLifetime::Expired);
    EXPECT_EQ(publicSessionLifetime("CLOSED", hours{1}, std::nullopt),
              PublicSessionLifetime::Expired);
    EXPECT_EQ(publicSessionLifetime("CLOSED", hours{1}, hours{2}),
              PublicSessionLifetime::Expired);
    EXPECT_EQ(publicSessionLifetime("OPEN", -milliseconds{1}, std::nullopt),
              PublicSessionLifetime::Expired);
}
