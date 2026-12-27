#include "controllers/OrderController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/OrderRepository.h"
#include "repositories/TenantRepository.h"
#include "services/OrderService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <algorithm>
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

using restaurant::middleware::TenantContext;
using restaurant::models::OrderItemAddonSnapshot;
using restaurant::models::OrderItemRecord;
using restaurant::models::OrderRecord;
using restaurant::models::OrderStatusHistoryRecord;
using restaurant::models::PlaceOrderItemInput;
using restaurant::repositories::CreateStaffOrderInput;
using restaurant::repositories::CreateStaffOrderRepoResult;
using restaurant::repositories::IOrderRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::OrderRepoStatus;
using restaurant::repositories::TransitionOrderRepoResult;
using restaurant::repositories::isAllowedOrderTransition;
using restaurant::services::OrderErrorCode;
using restaurant::services::OrderService;
using restaurant::services::StaffOrderCreateRequest;

namespace perms = restaurant::rbac::Permissions;

std::string formatCents(std::int64_t cents) {
    std::ostringstream oss;
    oss << (cents / 100) << '.' << std::setw(2) << std::setfill('0') << (cents % 100);
    return oss.str();
}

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

class InMemoryOrderRepo final : public IOrderRepository {
public:
    struct SeededItem {
        std::uint64_t restaurantId{1};
        std::uint64_t itemId{0};
        std::string name;
        std::int64_t priceCents{0};
        std::string availability{"AVAILABLE"};
    };

    std::vector<SeededItem> items;
    std::unordered_map<std::uint64_t, std::uint64_t> tablesByRestaurant;  // tableId -> restaurantId
    std::unordered_map<std::string, std::pair<std::string, std::string>> idemStore;
    std::unordered_map<std::uint64_t, OrderRecord> orders;
    std::uint64_t nextOrderId{1};
    std::uint64_t nextHistId{1};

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
            if (tableIdFilter.has_value() && (!o.tableId.has_value() || *o.tableId != *tableIdFilter)) {
                continue;
            }
            out.push_back(o);
        }
        std::sort(out.begin(), out.end(),
                  [](const OrderRecord& a, const OrderRecord& b) { return a.orderId > b.orderId; });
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

    CreateStaffOrderRepoResult createStaffOrder(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const CreateStaffOrderInput& input,
        const std::string& generatedOrderNumber) override {
        CreateStaffOrderRepoResult res;
        if (input.idempotencyKey.has_value()) {
            const std::string key = std::to_string(restaurantId) + ":" + *input.idempotencyKey;
            const auto it = idemStore.find(key);
            if (it != idemStore.end()) {
                if (it->second.first != input.requestHash) {
                    res.status = OrderRepoStatus::IdempotencyConflict;
                    return res;
                }
                res.status = OrderRepoStatus::IdempotencyReplay;
                res.replayStatus = 201;
                res.replayJson = it->second.second;
                return res;
            }
        }

        if (input.tableId.has_value()) {
            const auto tit = tablesByRestaurant.find(*input.tableId);
            if (tit == tablesByRestaurant.end() || tit->second != restaurantId) {
                res.status = OrderRepoStatus::TableNotFound;
                return res;
            }
        }

        std::int64_t subtotal = 0;
        std::vector<OrderItemRecord> lines;
        std::uint64_t lineIdx = 1;
        for (const auto& reqItem : input.items) {
            const SeededItem* found = nullptr;
            for (const auto& s : items) {
                if (s.restaurantId == restaurantId && s.itemId == reqItem.itemId) {
                    found = &s;
                    break;
                }
            }
            if (!found) {
                res.status = OrderRepoStatus::InvalidMenuSelection;
                return res;
            }
            if (found->availability != "AVAILABLE") {
                res.status = OrderRepoStatus::ItemUnavailable;
                return res;
            }
            OrderItemRecord rec;
            rec.orderItemId = lineIdx++;
            rec.itemId = found->itemId;
            rec.itemNameSnapshot = found->name;
            rec.unitPriceSnapshot = formatCents(found->priceCents);
            rec.quantity = reqItem.quantity;
            const std::int64_t lineCents = found->priceCents * reqItem.quantity;
            rec.lineTotal = formatCents(lineCents);
            rec.notes = reqItem.notes;
            subtotal += lineCents;
            lines.push_back(std::move(rec));
        }

        const std::int64_t taxCents = (subtotal * 500 + 5000) / 10000;
        const std::int64_t totalCents = subtotal + taxCents;

        OrderRecord order;
        order.orderId = nextOrderId++;
        order.restaurantId = restaurantId;
        order.tableId = input.tableId;
        if (input.tableId.has_value()) {
            order.tableName = "T" + std::to_string(*input.tableId);
        }
        order.sessionId = input.sessionId;
        order.orderNumber = generatedOrderNumber;
        order.orderSource = input.orderSource;
        order.status = "PLACED";
        order.paymentStatus = "UNPAID";
        order.subtotal = formatCents(subtotal);
        order.taxAmount = formatCents(taxCents);
        order.discountAmount = "0.00";
        order.totalAmount = formatCents(totalCents);
        order.currency = "INR";
        order.notes = input.notes;
        order.items = std::move(lines);
        order.statusHistory.push_back(OrderStatusHistoryRecord{
            nextHistId++, std::nullopt, "PLACED", actorUserId, "Order created by staff",
            "2026-12-18 12:00:00"});

        orders[order.orderId] = order;

        if (input.idempotencyKey.has_value()) {
            Json::Value root;
            root["order"]["orderId"] = static_cast<Json::UInt64>(order.orderId);
            root["order"]["orderNumber"] = order.orderNumber;
            root["order"]["status"] = order.status;
            root["order"]["totalAmount"] = order.totalAmount;
            Json::StreamWriterBuilder builder;
            builder["indentation"] = "";
            idemStore[std::to_string(restaurantId) + ":" + *input.idempotencyKey] = {
                input.requestHash, Json::writeString(builder, root)};
        }

        res.status = OrderRepoStatus::Ok;
        res.order = order;
        return res;
    }

    TransitionOrderRepoResult transitionOrderStatus(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t orderId,
        const std::string& targetStatus,
        const std::optional<std::string>& reason) override {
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
        if (targetStatus == "CANCELLED" && it->second.paymentStatus != "UNPAID") {
            res.status = OrderRepoStatus::InvalidTransition;
            res.detailMessage = "Only unpaid orders can be cancelled. Use the billing refund workflow for paid orders.";
            return res;
        }
        const std::string oldStatus = it->second.status;
        it->second.status = targetStatus;
        it->second.statusHistory.push_back(OrderStatusHistoryRecord{
            nextHistId++, oldStatus, targetStatus, actorUserId, reason, "2026-12-18 12:05:00"});
        res.status = OrderRepoStatus::Ok;
        res.order = it->second;
        return res;
    }
};

class FakeOrderTenantRepo final : public ITenantRepository {
public:
    std::unordered_map<std::uint64_t, TenantContext> membersByUser;

    restaurant::repositories::TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> /*targetRestaurantId*/) override {
        const auto it = membersByUser.find(userId);
        if (it == membersByUser.end()) {
            return {restaurant::repositories::TenantResolutionStatus::NoMembership, std::nullopt};
        }
        return {restaurant::repositories::TenantResolutionStatus::Resolved, it->second};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const TenantContext& /*ctx*/) override {
        return std::nullopt;
    }
};

TEST(OrderStateMachineTest, ValidatesAllowedAndForbiddenTransitions) {
    EXPECT_TRUE(isAllowedOrderTransition("PLACED", "ACCEPTED"));
    EXPECT_TRUE(isAllowedOrderTransition("ACCEPTED", "PREPARING"));
    EXPECT_TRUE(isAllowedOrderTransition("PREPARING", "READY"));
    EXPECT_TRUE(isAllowedOrderTransition("READY", "SERVED"));
    EXPECT_TRUE(isAllowedOrderTransition("SERVED", "COMPLETED"));
    EXPECT_TRUE(isAllowedOrderTransition("PLACED", "CANCELLED"));
    EXPECT_TRUE(isAllowedOrderTransition("ACCEPTED", "CANCELLED"));

    EXPECT_FALSE(isAllowedOrderTransition("PLACED", "PREPARING"));
    EXPECT_FALSE(isAllowedOrderTransition("PLACED", "READY"));
    EXPECT_FALSE(isAllowedOrderTransition("ACCEPTED", "READY"));
    EXPECT_FALSE(isAllowedOrderTransition("PREPARING", "CANCELLED"));
    EXPECT_FALSE(isAllowedOrderTransition("READY", "CANCELLED"));
    EXPECT_FALSE(isAllowedOrderTransition("SERVED", "CANCELLED"));
    EXPECT_FALSE(isAllowedOrderTransition("COMPLETED", "SERVED"));
    EXPECT_FALSE(isAllowedOrderTransition("CANCELLED", "ACCEPTED"));
}

TEST(OrderServiceTest, EnforcesLifecycleRbacIdempotencyAndTenantIsolation) {
    auto repo = std::make_shared<InMemoryOrderRepo>();
    repo->tablesByRestaurant[10] = 1;
    repo->items.push_back({1, 501, "Paneer Tikka", 30000, "AVAILABLE"});
    repo->items.push_back({2, 601, "Other Tenant Soup", 15000, "AVAILABLE"});

    OrderService svc(repo);

    const auto waiter1 = makeActor(
        1, 101, "WAITER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersCreate),
         std::string(perms::kOrdersServe)});
    const auto chef1 = makeActor(
        1, 102, "CHEF",
        {std::string(perms::kMenuRead), std::string(perms::kKitchenRead),
         std::string(perms::kKitchenUpdate)});
    const auto cashier1 = makeActor(
        1, 103, "CASHIER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersCreate),
         std::string(perms::kBillingRead), std::string(perms::kBillingManage)});
    const auto owner1 = makeActor(
        1, 100, "OWNER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersCreate),
         std::string(perms::kOrdersServe), std::string(perms::kOrdersCancel),
         std::string(perms::kKitchenRead), std::string(perms::kKitchenUpdate),
         std::string(perms::kBillingManage)});
    const auto owner2 = makeActor(
        2, 200, "OWNER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersCreate),
         std::string(perms::kOrdersServe), std::string(perms::kOrdersCancel),
         std::string(perms::kKitchenRead), std::string(perms::kKitchenUpdate),
         std::string(perms::kBillingManage)});

    // Waiter creates order with idempotency key
    StaffOrderCreateRequest req;
    req.tableId = 10;
    req.idempotencyKey = "staff-idem-key-1";
    req.notes = "No onion";
    req.items.push_back(PlaceOrderItemInput{501, std::nullopt, {}, 2, std::nullopt});

    const auto created = svc.createStaffOrder(waiter1, req);
    ASSERT_TRUE(created.ok);
    ASSERT_TRUE(created.data.has_value());
    ASSERT_FALSE(created.data->isReplay);
    ASSERT_TRUE(created.data->order.has_value());
    const std::uint64_t orderId = created.data->order->orderId;
    EXPECT_EQ(created.data->order->status, "PLACED");
    EXPECT_EQ(created.data->order->orderSource, "WAITER_POS");
    EXPECT_EQ(created.data->order->subtotal, "600.00");
    EXPECT_EQ(created.data->order->taxAmount, "30.00");
    EXPECT_EQ(created.data->order->totalAmount, "630.00");

    // Idempotency replay & conflict
    const auto replay = svc.createStaffOrder(waiter1, req);
    ASSERT_TRUE(replay.ok);
    EXPECT_TRUE(replay.data->isReplay);
    EXPECT_EQ(repo->orders.size(), 1U);

    StaffOrderCreateRequest modified = req;
    modified.items[0].quantity = 3;
    const auto conflict = svc.createStaffOrder(waiter1, modified);
    EXPECT_FALSE(conflict.ok);
    EXPECT_EQ(conflict.errorCode, OrderErrorCode::IdempotencyConflict);

    // Cross-tenant item blocked
    StaffOrderCreateRequest badTenant = req;
    badTenant.idempotencyKey = "staff-idem-key-2";
    badTenant.items[0].itemId = 601;
    const auto badRes = svc.createStaffOrder(waiter1, badTenant);
    EXPECT_FALSE(badRes.ok);
    EXPECT_EQ(badRes.errorCode, OrderErrorCode::ValidationError);

    // Waiter cannot accept kitchen stage or cancel
    const auto waiterAccept = svc.updateOrderStatus(waiter1, orderId, "ACCEPTED", std::nullopt);
    EXPECT_FALSE(waiterAccept.ok);
    EXPECT_EQ(waiterAccept.errorCode, OrderErrorCode::Forbidden);

    const auto waiterCancel = svc.cancelOrder(waiter1, orderId, "Customer left");
    EXPECT_FALSE(waiterCancel.ok);
    EXPECT_EQ(waiterCancel.errorCode, OrderErrorCode::Forbidden);

    // Chef cannot skip PLACED -> READY
    const auto chefSkip = svc.updateOrderStatus(chef1, orderId, "READY", std::nullopt);
    EXPECT_FALSE(chefSkip.ok);
    EXPECT_EQ(chefSkip.errorCode, OrderErrorCode::InvalidTransition);

    // Chef walks PLACED -> ACCEPTED -> PREPARING -> READY
    ASSERT_TRUE(svc.updateOrderStatus(chef1, orderId, "ACCEPTED", std::nullopt).ok);
    ASSERT_TRUE(svc.updateOrderStatus(chef1, orderId, "PREPARING", std::nullopt).ok);
    const auto ready = svc.updateOrderStatus(chef1, orderId, "READY", std::nullopt);
    ASSERT_TRUE(ready.ok);
    EXPECT_EQ(ready.data->status, "READY");

    // Chef cannot serve
    const auto chefServe = svc.updateOrderStatus(chef1, orderId, "SERVED", std::nullopt);
    EXPECT_FALSE(chefServe.ok);
    EXPECT_EQ(chefServe.errorCode, OrderErrorCode::Forbidden);

    // Owner cannot cancel once READY
    const auto lateCancel = svc.cancelOrder(owner1, orderId, "Too late");
    EXPECT_FALSE(lateCancel.ok);
    EXPECT_EQ(lateCancel.errorCode, OrderErrorCode::InvalidTransition);

    // Cross-tenant Owner 2 cannot view or mutate Restaurant 1 order
    EXPECT_EQ(svc.getOrder(owner2, orderId).errorCode, OrderErrorCode::NotFound);
    EXPECT_EQ(svc.updateOrderStatus(owner2, orderId, "SERVED", std::nullopt).errorCode,
              OrderErrorCode::NotFound);
    EXPECT_EQ(svc.cancelOrder(owner2, orderId, std::nullopt).errorCode, OrderErrorCode::NotFound);

    // Waiter marks SERVED, Cashier marks COMPLETED
    const auto served = svc.updateOrderStatus(waiter1, orderId, "SERVED", std::nullopt);
    ASSERT_TRUE(served.ok);
    EXPECT_EQ(served.data->status, "SERVED");

    const auto completed = svc.updateOrderStatus(cashier1, orderId, "COMPLETED", std::nullopt);
    ASSERT_TRUE(completed.ok);
    EXPECT_EQ(completed.data->status, "COMPLETED");
    EXPECT_EQ(completed.data->statusHistory.size(), 6U);

    // Cancellation from PLACED succeeds for Owner
    StaffOrderCreateRequest req2 = req;
    req2.idempotencyKey = "staff-idem-key-cancel";
    const auto order2 = svc.createStaffOrder(cashier1, req2);
    ASSERT_TRUE(order2.ok);
    EXPECT_EQ(order2.data->order->orderSource, "CASHIER_POS");

    const auto secondId = order2.data->order->orderId;
    // A stale UI must not cancel a paid or partially paid order.
    for (const char* paidState : {"PAID", "PARTIAL", "REFUNDED"}) {
        repo->orders[secondId].paymentStatus = paidState;
        const auto rejected = svc.cancelOrder(owner1, secondId, "QA paid order");
        EXPECT_FALSE(rejected.ok);
        EXPECT_EQ(rejected.errorCode, OrderErrorCode::InvalidTransition);
        EXPECT_NE(rejected.message.find("Only unpaid orders"), std::string::npos);
        EXPECT_EQ(repo->orders[secondId].status, "PLACED");
    }
    repo->orders[secondId].paymentStatus = "UNPAID";
    const auto cancelled = svc.cancelOrder(owner1, secondId, "Duplicate order");
    ASSERT_TRUE(cancelled.ok);
    EXPECT_EQ(cancelled.data->status, "CANCELLED");
}

TEST(OrderControllerTest, EnforcesHttpRbacStatusFilteringAndTransitions) {
    auto repo = std::make_shared<InMemoryOrderRepo>();
    repo->tablesByRestaurant[5] = 1;
    repo->items.push_back({1, 701, "Garlic Naan", 6000, "AVAILABLE"});

    auto orderService = std::make_shared<OrderService>(repo);
    auto jwtService = std::make_shared<restaurant::utils::JwtService>(
        "test-secret-0123456789abcdef0123456789abcdef", 15);
    auto tenantRepo = std::make_shared<FakeOrderTenantRepo>();

    tenantRepo->membersByUser[10] = makeActor(
        1, 10, "OWNER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersCreate),
         std::string(perms::kOrdersServe), std::string(perms::kOrdersCancel),
         std::string(perms::kKitchenUpdate), std::string(perms::kBillingManage)});
    tenantRepo->membersByUser[11] = makeActor(
        1, 11, "WAITER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersCreate),
         std::string(perms::kOrdersServe)});

    auto tenantMiddleware = std::make_shared<restaurant::middleware::TenantMiddleware>(
        jwtService, tenantRepo);
    auto rateLimiter = std::make_shared<restaurant::middleware::RateLimiter>(
        100, std::chrono::seconds(60));

    restaurant::controllers::OrderController::setDependencies(
        tenantMiddleware, orderService, rateLimiter);
    restaurant::controllers::OrderController ctrl;

    const std::string ownerTok = jwtService->generateAccessToken(10, "owner@test.com");
    const std::string waiterTok = jwtService->generateAccessToken(11, "waiter@test.com");

    // Waiter POST /api/v1/orders
    Json::Value createBody;
    createBody["tableId"] = 5;
    Json::Value item;
    item["itemId"] = 701;
    item["quantity"] = 2;
    createBody["items"].append(item);

    auto postReq = drogon::HttpRequest::newHttpJsonRequest(createBody);
    postReq->addHeader("Authorization", "Bearer " + waiterTok);
    postReq->addHeader("Idempotency-Key", "http-order-idem-01");

    drogon::HttpResponsePtr postResp;
    ctrl.createOrder(postReq, [&](const drogon::HttpResponsePtr& r) { postResp = r; });
    ASSERT_TRUE(postResp);
    EXPECT_EQ(postResp->getStatusCode(), drogon::k201Created);
    ASSERT_TRUE(postResp->getJsonObject());
    const std::string orderIdStr =
        std::to_string((*postResp->getJsonObject())["order"]["orderId"].asUInt64());

    // Replay returns 201 + Idempotency-Replayed header
    drogon::HttpResponsePtr replayResp;
    ctrl.createOrder(postReq, [&](const drogon::HttpResponsePtr& r) { replayResp = r; });
    ASSERT_TRUE(replayResp);
    EXPECT_EQ(replayResp->getStatusCode(), drogon::k201Created);
    EXPECT_EQ(replayResp->getHeader("Idempotency-Replayed"), "true");

    // Waiter GET /api/v1/orders?status=PLACED&tableId=5
    auto listReq = drogon::HttpRequest::newHttpRequest();
    listReq->addHeader("Authorization", "Bearer " + waiterTok);
    listReq->setParameter("status", "PLACED");
    listReq->setParameter("tableId", "5");

    drogon::HttpResponsePtr listResp;
    ctrl.listOrders(listReq, [&](const drogon::HttpResponsePtr& r) { listResp = r; });
    ASSERT_TRUE(listResp);
    EXPECT_EQ(listResp->getStatusCode(), drogon::k200OK);
    ASSERT_EQ((*listResp->getJsonObject())["orders"].size(), 1U);

    // Waiter tries POST /cancel -> 403 FORBIDDEN
    auto cancelReq = drogon::HttpRequest::newHttpJsonRequest(Json::Value(Json::objectValue));
    cancelReq->addHeader("Authorization", "Bearer " + waiterTok);
    drogon::HttpResponsePtr waiterCancelResp;
    ctrl.cancelOrder(cancelReq,
                     [&](const drogon::HttpResponsePtr& r) { waiterCancelResp = r; },
                     orderIdStr);
    ASSERT_TRUE(waiterCancelResp);
    EXPECT_EQ(waiterCancelResp->getStatusCode(), drogon::k403Forbidden);

    // Owner tries PATCH /status READY (skip) -> 409 INVALID_ORDER_TRANSITION
    Json::Value statusBody;
    statusBody["status"] = "READY";
    auto patchReq = drogon::HttpRequest::newHttpJsonRequest(statusBody);
    patchReq->addHeader("Authorization", "Bearer " + ownerTok);
    drogon::HttpResponsePtr skipResp;
    ctrl.updateOrderStatus(patchReq, [&](const drogon::HttpResponsePtr& r) { skipResp = r; },
                           orderIdStr);
    ASSERT_TRUE(skipResp);
    EXPECT_EQ(skipResp->getStatusCode(), drogon::k409Conflict);

    // Owner cancels -> 200 OK
    Json::Value cancelBody;
    cancelBody["reason"] = "Guest changed order";
    auto ownerCancelReq = drogon::HttpRequest::newHttpJsonRequest(cancelBody);
    ownerCancelReq->addHeader("Authorization", "Bearer " + ownerTok);
    drogon::HttpResponsePtr ownerCancelResp;
    ctrl.cancelOrder(ownerCancelReq,
                     [&](const drogon::HttpResponsePtr& r) { ownerCancelResp = r; },
                     orderIdStr);
    ASSERT_TRUE(ownerCancelResp);
    EXPECT_EQ(ownerCancelResp->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*ownerCancelResp->getJsonObject())["order"]["status"].asString(), "CANCELLED");
}

}  // namespace
