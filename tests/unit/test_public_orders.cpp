#include "controllers/PublicOrderController.h"
#include "middleware/RateLimiter.h"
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
    std::uint64_t tableId{101};
    std::string tableName{"T1"};
    std::vector<SeededItem> items;
    std::vector<SeededVariant> variants;
    std::vector<SeededAddon> addons;
    std::unordered_map<std::string, DiningSessionRecord> sessionsByHash;
    std::unordered_map<std::string, std::pair<std::string, std::string>> idemStore;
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
        if (input.idempotencyKey.has_value()) {
            const auto it = idemStore.find(*input.idempotencyKey);
            if (it != idemStore.end()) {
                if (it->second.first != input.requestHash) {
                    return {PublicOrderRepoStatus::IdempotencyConflict, std::nullopt, 409, "", false};
                }
                return {PublicOrderRepoStatus::IdempotencyReplay, std::nullopt, 201,
                        it->second.second, false};
            }
        }

        std::uint64_t sessId = 0;
        bool newSess = false;
        if (input.sessionTokenHash.has_value()) {
            const auto sIt = sessionsByHash.find(*input.sessionTokenHash);
            if (sIt == sessionsByHash.end()) {
                return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
            }
            if (sIt->second.status != "OPEN") {
                return {PublicOrderRepoStatus::SessionClosed, std::nullopt, 409, "", false};
            }
            sessId = sIt->second.sessionId;
        } else if (input.qrTokenHash.has_value() && input.generatedSessionTokenHash.has_value()) {
            if (*input.qrTokenHash != tableQrHash) {
                return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
            }
            DiningSessionRecord rec;
            rec.sessionId = nextSessionId_++;
            rec.restaurantId = 1;
            rec.tableId = tableId;
            rec.tableName = tableName;
            rec.status = "OPEN";
            sessionsByHash[*input.generatedSessionTokenHash] = rec;
            sessId = rec.sessionId;
            newSess = true;
        } else {
            return {PublicOrderRepoStatus::InvalidQrOrSession, std::nullopt, 401, "", false};
        }

        OrderRecord ord;
        ord.orderId = nextOrderId_++;
        ord.restaurantId = 1;
        ord.tableId = tableId;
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
            idemStore[*input.idempotencyKey] = {input.requestHash, Json::writeString(b, body)};
        }

        return {PublicOrderRepoStatus::Ok, ord, 201, "", newSess};
    }

    std::optional<OrderRecord> findPublicOrder(const std::string& slug,
                                               std::uint64_t orderId,
                                               const std::string& sessionTokenHash) override {
        if (slug != restaurantSlug || restaurantStatus != "ACTIVE") {
            return std::nullopt;
        }
        const auto sIt = sessionsByHash.find(sessionTokenHash);
        const auto oIt = orders.find(orderId);
        if (sIt == sessionsByHash.end() || oIt == orders.end() ||
            oIt->second.sessionId != sIt->second.sessionId) {
            return std::nullopt;
        }
        return oIt->second;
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

    auto svc = std::make_shared<restaurant::services::PublicOrderService>(repo);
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

    auto getWrongTok = makePublicReq(drogon::Get);
    getWrongTok->addHeader("X-Session-Token", restaurant::utils::Crypto::generateRandomTokenHex(32));
    ctrl.getOrder(
        getWrongTok, [&resp](const drogon::HttpResponsePtr& r) { resp = r; },
        "sharma-rest", orderId);
    EXPECT_EQ(resp->statusCode(), drogon::k404NotFound);
}
