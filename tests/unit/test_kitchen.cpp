#include "controllers/KitchenController.h"
#include "controllers/KitchenWebSocketController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/KitchenRepository.h"
#include "repositories/TenantRepository.h"
#include "services/KitchenEventHub.h"
#include "services/KitchenService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <drogon/WebSocketConnection.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using restaurant::controllers::KitchenController;
using restaurant::controllers::KitchenWebSocketController;
using restaurant::middleware::TenantContext;
using restaurant::middleware::TenantMiddleware;
using restaurant::models::KitchenTicketItemRecord;
using restaurant::models::KitchenTicketRecord;
using restaurant::repositories::IKitchenRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::KitchenRepoStatus;
using restaurant::repositories::TenantResolutionResult;
using restaurant::repositories::TenantResolutionStatus;
using restaurant::repositories::TransitionTicketRepoResult;
using restaurant::repositories::isAllowedTicketTransition;
using restaurant::services::KitchenErrorCode;
using restaurant::services::KitchenEventHub;
using restaurant::services::KitchenService;

namespace perms = restaurant::rbac::Permissions;

TenantContext makeActor(std::uint64_t restaurantId,
                        std::uint64_t userId,
                        std::string role,
                        std::unordered_set<std::string> permissions) {
    TenantContext ctx;
    ctx.userId = userId;
    ctx.restaurantId = restaurantId;
    ctx.memberId = userId * 10;
    ctx.role = std::move(role);
    ctx.restaurantStatus = "ACTIVE";
    ctx.membershipStatus = "ACTIVE";
    ctx.permissions = std::move(permissions);
    return ctx;
}

class InMemoryKitchenRepo final : public IKitchenRepository {
public:
    std::unordered_map<std::uint64_t, KitchenTicketRecord> tickets;

    std::vector<KitchenTicketRecord> listTickets(
        std::uint64_t restaurantId,
        const std::optional<std::string>& statusFilter,
        bool activeOnly) override {
        std::vector<KitchenTicketRecord> out;
        for (const auto& [_, t] : tickets) {
            if (t.restaurantId != restaurantId) {
                continue;
            }
            if (statusFilter.has_value() && t.status != *statusFilter) {
                continue;
            }
            if (!statusFilter.has_value() && activeOnly && t.status == "CANCELLED") {
                continue;
            }
            out.push_back(t);
        }
        std::sort(out.begin(), out.end(), [](const KitchenTicketRecord& a,
                                             const KitchenTicketRecord& b) {
            if (a.priority != b.priority) {
                return a.priority > b.priority;
            }
            return a.ticketId < b.ticketId;
        });
        return out;
    }

    std::optional<KitchenTicketRecord> findTicketById(
        std::uint64_t restaurantId,
        std::uint64_t ticketId) override {
        const auto it = tickets.find(ticketId);
        if (it == tickets.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return it->second;
    }

    std::optional<KitchenTicketRecord> findTicketByOrderId(
        std::uint64_t restaurantId,
        std::uint64_t orderId) override {
        for (const auto& [_, t] : tickets) {
            if (t.restaurantId == restaurantId && t.orderId == orderId) {
                return t;
            }
        }
        return std::nullopt;
    }

    TransitionTicketRepoResult transitionTicketStatus(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t ticketId,
        const std::string& targetStatus,
        const std::optional<std::string>& /*reason*/) override {
        TransitionTicketRepoResult res;
        const auto it = tickets.find(ticketId);
        if (it == tickets.end() || it->second.restaurantId != restaurantId) {
            res.status = KitchenRepoStatus::NotFound;
            return res;
        }
        res.currentStatus = it->second.status;
        if (!isAllowedTicketTransition(it->second.status, targetStatus)) {
            res.status = KitchenRepoStatus::InvalidTransition;
            return res;
        }
        it->second.status = targetStatus;
        it->second.orderStatus = targetStatus;
        if (targetStatus == "PREPARING") {
            it->second.startedAt = "2026-12-18T17:00:00Z";
        } else if (targetStatus == "READY") {
            it->second.readyAt = "2026-12-18T17:05:00Z";
        }
        for (auto& item : it->second.items) {
            if (targetStatus == "PREPARING" || targetStatus == "READY" ||
                targetStatus == "CANCELLED") {
                item.status = targetStatus;
            }
        }
        res.status = KitchenRepoStatus::Ok;
        res.ticket = it->second;
        return res;
    }
};

class FakeKitchenTenantRepo final : public ITenantRepository {
public:
    std::unordered_map<std::uint64_t, TenantContext> membersByUser;

    TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> /*targetRestaurantId*/) override {
        const auto it = membersByUser.find(userId);
        if (it == membersByUser.end()) {
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        return {TenantResolutionStatus::Resolved, it->second};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const TenantContext& /*ctx*/) override {
        return std::nullopt;
    }
};

class FakeWsConn final : public drogon::WebSocketConnection {
public:
    trantor::InetAddress local{"127.0.0.1", 8080};
    trantor::InetAddress peer{"127.0.0.1", 55000};
    bool isOpen{true};
    drogon::CloseCode closeCode{drogon::CloseCode::kNone};
    std::vector<std::string> messages;

    void send(const char* msg,
              uint64_t len,
              const drogon::WebSocketMessageType /*type*/) override {
        messages.emplace_back(msg, static_cast<std::size_t>(len));
    }
    void send(std::string_view msg,
              const drogon::WebSocketMessageType /*type*/) override {
        messages.emplace_back(msg);
    }
    void sendJson(const Json::Value& json,
                  const drogon::WebSocketMessageType /*type*/) override {
        messages.push_back(KitchenEventHub::serializeCompactJson(json));
    }
    const trantor::InetAddress& localAddr() const override { return local; }
    const trantor::InetAddress& peerAddr() const override { return peer; }
    bool connected() const override { return isOpen; }
    bool disconnected() const override { return !isOpen; }
    void shutdown(const drogon::CloseCode code, const std::string& /*reason*/) override {
        isOpen = false;
        closeCode = code;
    }
    void forceClose() override { isOpen = false; }
    void setPingMessage(const std::string& /*message*/,
                        const std::chrono::duration<double>& /*interval*/) override {}
    void disablePing() override {}
};

Json::Value parseJson(const std::string& s) {
    Json::Value root;
    Json::CharReaderBuilder rb;
    std::string errs;
    std::istringstream iss(s);
    EXPECT_TRUE(Json::parseFromStream(rb, iss, &root, &errs));
    return root;
}

TEST(KitchenStateMachineTest, ValidatesTicketTransitions) {
    EXPECT_TRUE(isAllowedTicketTransition("PENDING", "ACCEPTED"));
    EXPECT_TRUE(isAllowedTicketTransition("PENDING", "PREPARING"));
    EXPECT_TRUE(isAllowedTicketTransition("ACCEPTED", "PREPARING"));
    EXPECT_TRUE(isAllowedTicketTransition("PREPARING", "READY"));
    EXPECT_TRUE(isAllowedTicketTransition("PENDING", "CANCELLED"));
    EXPECT_TRUE(isAllowedTicketTransition("ACCEPTED", "CANCELLED"));

    EXPECT_FALSE(isAllowedTicketTransition("PENDING", "READY"));
    EXPECT_FALSE(isAllowedTicketTransition("PREPARING", "CANCELLED"));
    EXPECT_FALSE(isAllowedTicketTransition("READY", "PREPARING"));
    EXPECT_FALSE(isAllowedTicketTransition("CANCELLED", "PREPARING"));
}

TEST(KitchenServiceAndWebSocketTest, EnforcesAuthRbacRealtimeRoomIsolationAndReconnectSync) {
    auto repo = std::make_shared<InMemoryKitchenRepo>();
    KitchenTicketRecord t1;
    t1.ticketId = 101;
    t1.restaurantId = 1;
    t1.orderId = 501;
    t1.orderNumber = "ORD-1-501";
    t1.orderSource = "QR_CUSTOMER";
    t1.tableId = 10;
    t1.tableName = "T1";
    t1.orderStatus = "PLACED";
    t1.status = "PENDING";
    t1.createdAt = "2026-12-18T16:58:00Z";
    KitchenTicketItemRecord item1;
    item1.ticketItemId = 1;
    item1.orderItemId = 1;
    item1.itemId = 20;
    item1.itemNameSnapshot = "Margherita";
    item1.quantity = 2;
    item1.status = "PENDING";
    t1.items.push_back(item1);
    repo->tickets[101] = t1;

    KitchenTicketRecord t2 = t1;
    t2.ticketId = 202;
    t2.restaurantId = 2;
    t2.orderId = 602;
    t2.orderNumber = "ORD-2-602";
    repo->tickets[202] = t2;

    auto hub = std::make_shared<KitchenEventHub>();
    auto svc = std::make_shared<KitchenService>(repo, hub);

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test-secret-0123456789abcdef0123456789abcdef", 15);
    auto tenantRepo = std::make_shared<FakeKitchenTenantRepo>();
    tenantRepo->membersByUser[10] = makeActor(
        1, 10, "CHEF", {std::string(perms::kKitchenRead), std::string(perms::kKitchenUpdate)});
    tenantRepo->membersByUser[11] = makeActor(
        1, 11, "WAITER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersCreate),
         std::string(perms::kOrdersServe)});
    tenantRepo->membersByUser[20] = makeActor(
        2, 20, "CHEF", {std::string(perms::kKitchenRead), std::string(perms::kKitchenUpdate)});

    auto tenantMiddleware = std::make_shared<TenantMiddleware>(jwt, tenantRepo);
    auto limiter = std::make_shared<restaurant::middleware::RateLimiter>(100, std::chrono::seconds(60));

    KitchenController::setDependencies(tenantMiddleware, svc, limiter);
    KitchenWebSocketController::setDependencies(tenantMiddleware, svc, hub);

    const std::string chef1Tok = jwt->generateAccessToken(10, "chef1@test.com");
    const std::string waiter1Tok = jwt->generateAccessToken(11, "waiter1@test.com");
    const std::string chef2Tok = jwt->generateAccessToken(20, "chef2@test.com");

    KitchenWebSocketController wsCtrl;

    // 1. Unauthenticated WS connection is rejected and closed
    auto unauthConn = std::make_shared<FakeWsConn>();
    auto unauthReq = drogon::HttpRequest::newHttpRequest();
    wsCtrl.handleNewConnection(unauthReq, unauthConn);
    EXPECT_FALSE(unauthConn->connected());
    EXPECT_EQ(unauthConn->closeCode, drogon::CloseCode::kViolation);
    EXPECT_EQ(hub->subscriberCount(1), 0U);

    // 2. Non-kitchen role (Waiter without kitchen.read) is rejected from /ws/kitchen
    auto waiterConn = std::make_shared<FakeWsConn>();
    auto waiterWsReq = drogon::HttpRequest::newHttpRequest();
    waiterWsReq->setParameter("token", waiter1Tok);
    wsCtrl.handleNewConnection(waiterWsReq, waiterConn);
    EXPECT_FALSE(waiterConn->connected());
    EXPECT_EQ(waiterConn->closeCode, drogon::CloseCode::kViolation);

    // 3. Authorized Chef 1 & Chef 2 connect -> each gets ONLY their own initial CONNECTED snapshot
    auto chef1Conn = std::make_shared<FakeWsConn>();
    auto chef1WsReq = drogon::HttpRequest::newHttpRequest();
    chef1WsReq->setParameter("token", chef1Tok);
    wsCtrl.handleNewConnection(chef1WsReq, chef1Conn);
    ASSERT_TRUE(chef1Conn->connected());
    ASSERT_EQ(chef1Conn->messages.size(), 1U);
    {
        const auto msg = parseJson(chef1Conn->messages.back());
        EXPECT_EQ(msg["type"].asString(), "CONNECTED");
        EXPECT_EQ(msg["restaurantId"].asUInt64(), 1U);
        ASSERT_EQ(msg["tickets"].size(), 1U);
        EXPECT_EQ(msg["tickets"][0]["ticketId"].asUInt64(), 101U);
    }

    auto chef2Conn = std::make_shared<FakeWsConn>();
    auto chef2WsReq = drogon::HttpRequest::newHttpRequest();
    chef2WsReq->addHeader("Authorization", "Bearer " + chef2Tok);
    wsCtrl.handleNewConnection(chef2WsReq, chef2Conn);
    ASSERT_TRUE(chef2Conn->connected());
    ASSERT_EQ(chef2Conn->messages.size(), 1U);

    // 4. Waiter HTTP POST /kitchen/tickets/101/start -> 403 FORBIDDEN
    KitchenController httpCtrl;
    auto waiterStartReq = drogon::HttpRequest::newHttpRequest();
    waiterStartReq->addHeader("Authorization", "Bearer " + waiter1Tok);
    drogon::HttpResponsePtr waiterStartResp;
    httpCtrl.startTicket(waiterStartReq,
                         [&](const drogon::HttpResponsePtr& r) { waiterStartResp = r; }, "101");
    ASSERT_TRUE(waiterStartResp);
    EXPECT_EQ(waiterStartResp->getStatusCode(), drogon::k403Forbidden);

    // 5. Chef 2 cannot mutate Restaurant 1 ticket (404)
    auto crossReq = drogon::HttpRequest::newHttpRequest();
    crossReq->addHeader("Authorization", "Bearer " + chef2Tok);
    drogon::HttpResponsePtr crossResp;
    httpCtrl.startTicket(crossReq, [&](const drogon::HttpResponsePtr& r) { crossResp = r; }, "101");
    ASSERT_TRUE(crossResp);
    EXPECT_EQ(crossResp->getStatusCode(), drogon::k404NotFound);

    // 6. Chef 1 starts ticket 101 -> ORDER_PREPARING delivered ONLY to Chef 1 (Restaurant 1 room), NOT Chef 2
    auto chef1StartReq = drogon::HttpRequest::newHttpRequest();
    chef1StartReq->addHeader("Authorization", "Bearer " + chef1Tok);
    drogon::HttpResponsePtr startResp;
    httpCtrl.startTicket(chef1StartReq,
                         [&](const drogon::HttpResponsePtr& r) { startResp = r; }, "101");
    ASSERT_TRUE(startResp);
    EXPECT_EQ(startResp->getStatusCode(), drogon::k200OK);
    ASSERT_EQ(chef1Conn->messages.size(), 2U);
    EXPECT_EQ(chef2Conn->messages.size(), 1U);  // Zero cross-tenant leakage!
    {
        const auto ev = parseJson(chef1Conn->messages.back());
        EXPECT_EQ(ev["type"].asString(), "ORDER_PREPARING");
        EXPECT_EQ(ev["ticketId"].asUInt64(), 101U);
        EXPECT_EQ(ev["ticketStatus"].asString(), "PREPARING");
    }

    // 7. Reconnect/state recovery SYNC message returns up-to-date SYNC_SNAPSHOT
    wsCtrl.handleNewMessage(chef1Conn, R"({"action":"SYNC"})", drogon::WebSocketMessageType::Text);
    ASSERT_EQ(chef1Conn->messages.size(), 3U);
    {
        const auto syncMsg = parseJson(chef1Conn->messages.back());
        EXPECT_EQ(syncMsg["type"].asString(), "SYNC_SNAPSHOT");
        ASSERT_EQ(syncMsg["tickets"].size(), 1U);
        EXPECT_EQ(syncMsg["tickets"][0]["status"].asString(), "PREPARING");
    }

    // 8. Chef 1 marks ready -> ORDER_READY delivered to Restaurant 1 room
    drogon::HttpResponsePtr readyResp;
    httpCtrl.readyTicket(chef1StartReq,
                         [&](const drogon::HttpResponsePtr& r) { readyResp = r; }, "101");
    ASSERT_TRUE(readyResp);
    EXPECT_EQ(readyResp->getStatusCode(), drogon::k200OK);
    ASSERT_EQ(chef1Conn->messages.size(), 4U);
    EXPECT_EQ(parseJson(chef1Conn->messages.back())["type"].asString(), "ORDER_READY");

    // 9. Disconnect cleanup removes subscriber
    wsCtrl.handleConnectionClosed(chef1Conn);
    wsCtrl.handleConnectionClosed(chef2Conn);
    EXPECT_EQ(hub->subscriberCount(1), 0U);
    EXPECT_EQ(hub->subscriberCount(2), 0U);
}

}  // namespace
