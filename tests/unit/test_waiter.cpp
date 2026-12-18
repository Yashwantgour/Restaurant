#include "controllers/WaiterController.h"
#include "controllers/WaiterWebSocketController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/OrderRepository.h"
#include "repositories/TableRepository.h"
#include "repositories/TenantRepository.h"
#include "services/KitchenEventHub.h"
#include "services/OrderService.h"
#include "services/TableService.h"
#include "services/WaiterService.h"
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

using restaurant::controllers::WaiterController;
using restaurant::controllers::WaiterWebSocketController;
using restaurant::middleware::TenantContext;
using restaurant::middleware::TenantMiddleware;
using restaurant::models::CreateTableInput;
using restaurant::models::DiningSessionRecord;
using restaurant::models::DiningTableRecord;
using restaurant::models::OrderRecord;
using restaurant::models::PublicQrLookupRecord;
using restaurant::models::TableQrInfo;
using restaurant::models::UpdateTableInput;
using restaurant::repositories::CreateStaffOrderInput;
using restaurant::repositories::CreateStaffOrderRepoResult;
using restaurant::repositories::IOrderRepository;
using restaurant::repositories::ITableRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::OrderRepoStatus;
using restaurant::repositories::TableRepoResult;
using restaurant::repositories::TableRepoStatus;
using restaurant::repositories::TableStatusResult;
using restaurant::repositories::TenantResolutionResult;
using restaurant::repositories::TenantResolutionStatus;
using restaurant::repositories::TransitionOrderRepoResult;
using restaurant::repositories::isAllowedOrderTransition;
using restaurant::services::KitchenEventHub;
using restaurant::services::OrderService;
using restaurant::services::TableService;
using restaurant::services::WaiterService;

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

class InMemoryWaiterTableRepo final : public ITableRepository {
public:
    std::unordered_map<std::uint64_t, DiningTableRecord> tables;

    std::vector<DiningTableRecord> listTables(std::uint64_t restaurantId) override {
        std::vector<DiningTableRecord> out;
        for (const auto& [_, t] : tables) {
            if (t.restaurantId == restaurantId) {
                out.push_back(t);
            }
        }
        std::sort(out.begin(), out.end(), [](const DiningTableRecord& a,
                                             const DiningTableRecord& b) {
            return a.tableId < b.tableId;
        });
        return out;
    }

    std::optional<DiningTableRecord> findTableById(std::uint64_t restaurantId,
                                                   std::uint64_t tableId) override {
        const auto it = tables.find(tableId);
        if (it == tables.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return it->second;
    }

    TableRepoResult<DiningTableRecord> createTable(std::uint64_t, std::uint64_t,
                                                   const CreateTableInput&) override {
        return {TableRepoStatus::NotFound, std::nullopt, 0};
    }

    TableRepoResult<DiningTableRecord> updateTable(std::uint64_t restaurantId,
                                                   std::uint64_t /*actorUserId*/,
                                                   std::uint64_t tableId,
                                                   const UpdateTableInput& patch) override {
        const auto it = tables.find(tableId);
        if (it == tables.end() || it->second.restaurantId != restaurantId) {
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        if (patch.tableName.has_value()) {
            it->second.tableName = *patch.tableName;
        }
        if (patch.capacity.has_value()) {
            it->second.capacity = *patch.capacity;
        }
        if (patch.status.has_value()) {
            it->second.status = *patch.status;
        }
        return {TableRepoStatus::Ok, it->second, 0};
    }

    TableStatusResult deleteTable(std::uint64_t, std::uint64_t, std::uint64_t) override {
        return {TableRepoStatus::NotFound};
    }

    TableRepoResult<TableQrInfo> assignQrToken(std::uint64_t, std::uint64_t, std::uint64_t,
                                               const std::string&, bool) override {
        return {TableRepoStatus::NotFound, std::nullopt, 0};
    }

    TableStatusResult revokeQrToken(std::uint64_t, std::uint64_t, std::uint64_t) override {
        return {TableRepoStatus::NotFound};
    }

    std::optional<PublicQrLookupRecord> findByQrTokenHash(const std::string&) override {
        return std::nullopt;
    }

    TableRepoResult<DiningSessionRecord> openDiningSession(std::uint64_t, std::uint64_t,
                                                           std::uint64_t,
                                                           const std::string&) override {
        return {TableRepoStatus::NotFound, std::nullopt, 0};
    }

    TableRepoResult<DiningSessionRecord> closeDiningSession(std::uint64_t, std::uint64_t,
                                                            std::uint64_t) override {
        return {TableRepoStatus::NotFound, std::nullopt, 0};
    }
};

class InMemoryWaiterOrderRepo final : public IOrderRepository {
public:
    std::unordered_map<std::uint64_t, OrderRecord> orders;

    std::vector<OrderRecord> listOrders(std::uint64_t restaurantId,
                                        const std::optional<std::string>& statusFilter,
                                        std::optional<std::uint64_t> tableIdFilter) override {
        std::vector<OrderRecord> out;
        for (const auto& [_, o] : orders) {
            if (o.restaurantId != restaurantId) {
                continue;
            }
            if (statusFilter.has_value() && o.status != *statusFilter) {
                continue;
            }
            if (tableIdFilter.has_value() &&
                (!o.tableId.has_value() || *o.tableId != *tableIdFilter)) {
                continue;
            }
            out.push_back(o);
        }
        std::sort(out.begin(), out.end(),
                  [](const OrderRecord& a, const OrderRecord& b) { return a.orderId < b.orderId; });
        return out;
    }

    std::optional<OrderRecord> findOrderById(std::uint64_t restaurantId,
                                             std::uint64_t orderId) override {
        const auto it = orders.find(orderId);
        if (it == orders.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return it->second;
    }

    CreateStaffOrderRepoResult createStaffOrder(std::uint64_t, std::uint64_t,
                                                const CreateStaffOrderInput&,
                                                const std::string&) override {
        return {OrderRepoStatus::NotFound, std::nullopt, 404, ""};
    }

    TransitionOrderRepoResult transitionOrderStatus(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t orderId,
        const std::string& targetStatus,
        const std::optional<std::string>& /*reason*/) override {
        TransitionOrderRepoResult res;
        const auto it = orders.find(orderId);
        if (it == orders.end() || it->second.restaurantId != restaurantId) {
            res.status = OrderRepoStatus::NotFound;
            return res;
        }
        res.currentStatus = it->second.status;
        if (!isAllowedOrderTransition(it->second.status, targetStatus)) {
            res.status = OrderRepoStatus::InvalidTransition;
            return res;
        }
        it->second.status = targetStatus;
        res.status = OrderRepoStatus::Ok;
        res.order = it->second;
        return res;
    }
};

class FakeWaiterTenantRepo final : public ITenantRepository {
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

class FakeWaiterWsConn final : public drogon::WebSocketConnection {
public:
    trantor::InetAddress local{"127.0.0.1", 8080};
    trantor::InetAddress peer{"127.0.0.1", 56000};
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

TEST(WaiterDashboardTest, SummarizesTablesTracksReadyOrdersServesAndIsolatesTenants) {
    auto tableRepo = std::make_shared<InMemoryWaiterTableRepo>();
    auto orderRepo = std::make_shared<InMemoryWaiterOrderRepo>();
    auto hub = std::make_shared<KitchenEventHub>();

    DiningTableRecord tbl1;
    tbl1.tableId = 10;
    tbl1.restaurantId = 1;
    tbl1.tableName = "T1";
    tbl1.capacity = 4;
    tbl1.status = "OCCUPIED";
    tableRepo->tables[10] = tbl1;

    DiningTableRecord tbl2 = tbl1;
    tbl2.tableId = 11;
    tbl2.tableName = "T2";
    tbl2.status = "AVAILABLE";
    tableRepo->tables[11] = tbl2;

    OrderRecord oReady;
    oReady.orderId = 100;
    oReady.restaurantId = 1;
    oReady.tableId = 10;
    oReady.tableName = "T1";
    oReady.orderNumber = "ORD-100";
    oReady.status = "READY";
    oReady.totalAmount = "420.00";
    orderRepo->orders[100] = oReady;

    OrderRecord oPrep = oReady;
    oPrep.orderId = 101;
    oPrep.orderNumber = "ORD-101";
    oPrep.status = "PREPARING";
    orderRepo->orders[101] = oPrep;

    OrderRecord oDone = oReady;
    oDone.orderId = 102;
    oDone.orderNumber = "ORD-102";
    oDone.status = "COMPLETED";
    orderRepo->orders[102] = oDone;

    OrderRecord oTenant2 = oReady;
    oTenant2.orderId = 200;
    oTenant2.restaurantId = 2;
    oTenant2.tableId = 20;
    oTenant2.orderNumber = "ORD-200";
    orderRepo->orders[200] = oTenant2;

    auto tableService = std::make_shared<TableService>(tableRepo, "http://localhost:5173");
    auto orderService = std::make_shared<OrderService>(orderRepo, hub, nullptr);
    auto waiterService = std::make_shared<WaiterService>(tableService, orderService);

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test-secret-0123456789abcdef0123456789abcdef", 15);
    auto tenantRepo = std::make_shared<FakeWaiterTenantRepo>();

    tenantRepo->membersByUser[1] = makeActor(
        1, 1, "WAITER",
        {std::string(perms::kMenuRead), std::string(perms::kTablesRead),
         std::string(perms::kTablesManage), std::string(perms::kOrdersRead),
         std::string(perms::kOrdersCreate), std::string(perms::kOrdersServe)});
    tenantRepo->membersByUser[2] = makeActor(
        1, 2, "CHEF",
        {std::string(perms::kMenuRead), std::string(perms::kKitchenRead),
         std::string(perms::kKitchenUpdate)});
    tenantRepo->membersByUser[3] = makeActor(
        1, 3, "CASHIER",
        {std::string(perms::kOrdersRead), std::string(perms::kTablesRead),
         std::string(perms::kBillingRead), std::string(perms::kBillingManage)});
    tenantRepo->membersByUser[4] = makeActor(
        2, 4, "OWNER",
        {std::string(perms::kTablesRead), std::string(perms::kTablesManage),
         std::string(perms::kOrdersRead), std::string(perms::kOrdersServe)});

    auto tenantMiddleware = std::make_shared<TenantMiddleware>(jwt, tenantRepo);
    auto limiter = std::make_shared<restaurant::middleware::RateLimiter>(
        100, std::chrono::seconds(60));

    WaiterController::setDependencies(tenantMiddleware, waiterService, limiter);
    WaiterWebSocketController::setDependencies(tenantMiddleware, waiterService, hub);

    const std::string waiterTok = jwt->generateAccessToken(1, "waiter@test.com");
    const std::string chefTok = jwt->generateAccessToken(2, "chef@test.com");
    const std::string cashierTok = jwt->generateAccessToken(3, "cashier@test.com");
    const std::string owner2Tok = jwt->generateAccessToken(4, "owner2@test.com");

    WaiterController httpCtrl;
    WaiterWebSocketController wsCtrl;

    // 1. Chef denied on HTTP dashboard and /ws/waiter
    auto chefReq = drogon::HttpRequest::newHttpRequest();
    chefReq->addHeader("Authorization", "Bearer " + chefTok);
    drogon::HttpResponsePtr chefResp;
    httpCtrl.getDashboard(chefReq, [&](const drogon::HttpResponsePtr& r) { chefResp = r; });
    ASSERT_TRUE(chefResp);
    EXPECT_EQ(chefResp->getStatusCode(), drogon::k403Forbidden);

    auto chefWsConn = std::make_shared<FakeWaiterWsConn>();
    auto chefWsReq = drogon::HttpRequest::newHttpRequest();
    chefWsReq->setParameter("token", chefTok);
    wsCtrl.handleNewConnection(chefWsReq, chefWsConn);
    EXPECT_FALSE(chefWsConn->connected());
    EXPECT_EQ(chefWsConn->closeCode, drogon::CloseCode::kViolation);

    // 2. Waiter connects to /ws/waiter -> gets CONNECTED snapshot
    auto waiterWsConn = std::make_shared<FakeWaiterWsConn>();
    auto waiterWsReq = drogon::HttpRequest::newHttpRequest();
    waiterWsReq->setParameter("token", waiterTok);
    wsCtrl.handleNewConnection(waiterWsReq, waiterWsConn);
    ASSERT_TRUE(waiterWsConn->connected());
    ASSERT_EQ(waiterWsConn->messages.size(), 1U);
    {
        const auto msg = parseJson(waiterWsConn->messages.back());
        EXPECT_EQ(msg["type"].asString(), "CONNECTED");
        ASSERT_EQ(msg["tables"].size(), 2U);
        EXPECT_EQ(msg["tables"][0]["activeOrderCount"].asUInt64(), 2U);
        EXPECT_EQ(msg["tables"][0]["readyOrderCount"].asUInt64(), 1U);
        ASSERT_EQ(msg["readyOrders"].size(), 1U);
        EXPECT_EQ(msg["readyOrders"][0]["orderId"].asUInt64(), 100U);
        EXPECT_EQ(msg["activeOrders"].size(), 2U);  // COMPLETED omitted
    }

    // Tenant 2 Owner WS gets isolated room
    auto owner2WsConn = std::make_shared<FakeWaiterWsConn>();
    auto owner2WsReq = drogon::HttpRequest::newHttpRequest();
    owner2WsReq->setParameter("token", owner2Tok);
    wsCtrl.handleNewConnection(owner2WsReq, owner2WsConn);
    ASSERT_TRUE(owner2WsConn->connected());
    ASSERT_EQ(owner2WsConn->messages.size(), 1U);

    // 3. Cashier denied on table status update & serve
    Json::Value tblPatch;
    tblPatch["status"] = "AVAILABLE";
    auto cashTblReq = drogon::HttpRequest::newHttpJsonRequest(tblPatch);
    cashTblReq->addHeader("Authorization", "Bearer " + cashierTok);
    drogon::HttpResponsePtr cashTblResp;
    httpCtrl.updateTableStatus(
        cashTblReq, [&](const drogon::HttpResponsePtr& r) { cashTblResp = r; }, "10");
    EXPECT_EQ(cashTblResp->getStatusCode(), drogon::k403Forbidden);

    auto cashServeReq = drogon::HttpRequest::newHttpJsonRequest(Json::Value(Json::objectValue));
    cashServeReq->addHeader("Authorization", "Bearer " + cashierTok);
    drogon::HttpResponsePtr cashServeResp;
    httpCtrl.markOrderServed(
        cashServeReq, [&](const drogon::HttpResponsePtr& r) { cashServeResp = r; }, "100");
    EXPECT_EQ(cashServeResp->getStatusCode(), drogon::k403Forbidden);

    // 4. Waiter cannot serve PREPARING order -> 409 INVALID_ORDER_TRANSITION
    auto prepServeReq = drogon::HttpRequest::newHttpJsonRequest(Json::Value(Json::objectValue));
    prepServeReq->addHeader("Authorization", "Bearer " + waiterTok);
    drogon::HttpResponsePtr prepServeResp;
    httpCtrl.markOrderServed(
        prepServeReq, [&](const drogon::HttpResponsePtr& r) { prepServeResp = r; }, "101");
    EXPECT_EQ(prepServeResp->getStatusCode(), drogon::k409Conflict);

    // 5. Cross-tenant Owner 2 cannot serve Restaurant 1 order -> 404
    auto crossServeReq = drogon::HttpRequest::newHttpJsonRequest(Json::Value(Json::objectValue));
    crossServeReq->addHeader("Authorization", "Bearer " + owner2Tok);
    drogon::HttpResponsePtr crossServeResp;
    httpCtrl.markOrderServed(
        crossServeReq, [&](const drogon::HttpResponsePtr& r) { crossServeResp = r; }, "100");
    EXPECT_EQ(crossServeResp->getStatusCode(), drogon::k404NotFound);

    // 6. Waiter marks READY order 100 SERVED -> 200 OK & ORDER_SERVED pushed ONLY to Tenant 1
    drogon::HttpResponsePtr serveResp;
    httpCtrl.markOrderServed(
        prepServeReq, [&](const drogon::HttpResponsePtr& r) { serveResp = r; }, "100");
    ASSERT_TRUE(serveResp);
    EXPECT_EQ(serveResp->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*serveResp->getJsonObject())["order"]["status"].asString(), "SERVED");
    ASSERT_EQ(waiterWsConn->messages.size(), 2U);
    EXPECT_EQ(owner2WsConn->messages.size(), 1U);  // zero leakage
    EXPECT_EQ(parseJson(waiterWsConn->messages.back())["type"].asString(), "ORDER_SERVED");

    // 7. Waiter updates Table 10 status OCCUPIED -> AVAILABLE & SYNC recovers updated dashboard
    auto waiterTblReq = drogon::HttpRequest::newHttpJsonRequest(tblPatch);
    waiterTblReq->addHeader("Authorization", "Bearer " + waiterTok);
    drogon::HttpResponsePtr tblResp;
    httpCtrl.updateTableStatus(
        waiterTblReq, [&](const drogon::HttpResponsePtr& r) { tblResp = r; }, "10");
    ASSERT_TRUE(tblResp);
    EXPECT_EQ(tblResp->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*tblResp->getJsonObject())["table"]["status"].asString(), "AVAILABLE");

    wsCtrl.handleNewMessage(waiterWsConn, R"({"action":"SYNC"})",
                            drogon::WebSocketMessageType::Text);
    ASSERT_EQ(waiterWsConn->messages.size(), 3U);
    {
        const auto syncMsg = parseJson(waiterWsConn->messages.back());
        EXPECT_EQ(syncMsg["type"].asString(), "SYNC_SNAPSHOT");
        EXPECT_EQ(syncMsg["readyOrders"].size(), 0U);
        EXPECT_EQ(syncMsg["servedOrders"].size(), 1U);
        EXPECT_EQ(syncMsg["tables"][0]["status"].asString(), "AVAILABLE");
    }

    wsCtrl.handleConnectionClosed(waiterWsConn);
    wsCtrl.handleConnectionClosed(owner2WsConn);
    EXPECT_EQ(hub->subscriberCount(1), 0U);
    EXPECT_EQ(hub->subscriberCount(2), 0U);
}

}  // namespace
