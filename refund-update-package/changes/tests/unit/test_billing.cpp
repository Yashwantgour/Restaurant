#include "controllers/BillingController.h"
#include "dto/JsonSerializers.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/BillingRepository.h"
#include "repositories/OrderRepository.h"
#include "repositories/OrderSqlHelper.h"
#include "repositories/TenantRepository.h"
#include "services/BillingService.h"
#include "utils/Crypto.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using restaurant::controllers::BillingController;
using restaurant::middleware::TenantContext;
using restaurant::middleware::TenantMiddleware;
using restaurant::models::InvoiceRecord;
using restaurant::models::OrderItemRecord;
using restaurant::models::OrderRecord;
using restaurant::models::PaymentEventRecord;
using restaurant::models::PaymentRecord;
using restaurant::repositories::BillingRepoStatus;
using restaurant::repositories::CreatePaymentInput;
using restaurant::repositories::CreateStaffOrderInput;
using restaurant::repositories::CreateStaffOrderRepoResult;
using restaurant::repositories::IBillingRepository;
using restaurant::repositories::IOrderRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::InvoiceRepoResult;
using restaurant::repositories::PaymentRepoResult;
using restaurant::repositories::TenantResolutionResult;
using restaurant::repositories::TenantResolutionStatus;
using restaurant::repositories::TransitionOrderRepoResult;
using restaurant::repositories::order_sql::centsToDecimal;
using restaurant::repositories::order_sql::decimalToCents;
using restaurant::services::BillingService;
using restaurant::utils::Crypto;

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

class InMemoryBillingOrderRepo final : public IOrderRepository {
public:
    std::unordered_map<std::uint64_t, OrderRecord> orders;
    std::unordered_map<std::uint64_t, std::int64_t> taxBpsByRestaurant;

    std::vector<OrderRecord> listOrders(std::uint64_t restaurantId,
                                        const std::optional<std::string>&,
                                        std::optional<std::uint64_t>) override {
        std::vector<OrderRecord> out;
        for (const auto& [_, o] : orders) {
            if (o.restaurantId == restaurantId) {
                out.push_back(o);
            }
        }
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
        return {};
    }

    TransitionOrderRepoResult transitionOrderStatus(std::uint64_t, std::uint64_t, std::uint64_t,
                                                    const std::string&,
                                                    const std::optional<std::string>&) override {
        return {};
    }
};

class InMemoryBillingRepo final : public IBillingRepository {
public:
    explicit InMemoryBillingRepo(std::shared_ptr<InMemoryBillingOrderRepo> ordRepo)
        : ordRepo_(std::move(ordRepo)) {}

    std::shared_ptr<InMemoryBillingOrderRepo> ordRepo_;
    std::unordered_map<std::uint64_t, InvoiceRecord> invoicesByOrder;
    std::unordered_map<std::uint64_t, PaymentRecord> payments;
    std::unordered_set<std::string> processedEvents;
    std::optional<restaurant::repositories::ProviderPaymentEvent> lastProviderEvent;
    std::uint64_t nextInvId{1};
    std::uint64_t nextPayId{1};
    std::uint64_t nextEvId{1};

    InvoiceRepoResult issueOrGetInvoice(
        std::uint64_t restaurantId,
        std::uint64_t,
        std::uint64_t orderId,
        const std::string& generatedInvoiceNumber,
        std::optional<std::int64_t> discountAmountCents,
        std::optional<std::int64_t> discountBasisPoints) override {
        const auto oit = ordRepo_->orders.find(orderId);
        if (oit == ordRepo_->orders.end() || oit->second.restaurantId != restaurantId) {
            return {BillingRepoStatus::NotFound, std::nullopt};
        }
        auto& ord = oit->second;
        if (ord.status == "CANCELLED") {
            return {BillingRepoStatus::OrderCancelled, std::nullopt};
        }

        const auto iit = invoicesByOrder.find(orderId);
        const bool hasOverride =
            discountAmountCents.has_value() || discountBasisPoints.has_value();
        if (iit != invoicesByOrder.end() && !hasOverride) {
            return {BillingRepoStatus::Ok, iit->second};
        }
        if (ord.paymentStatus == "PAID" && hasOverride) {
            return {BillingRepoStatus::AlreadyPaid, std::nullopt};
        }

        const std::int64_t subCents = decimalToCents(ord.subtotal);
        const std::int64_t taxBps = ordRepo_->taxBpsByRestaurant[restaurantId];
        std::int64_t discCents = decimalToCents(ord.discountAmount);
        if (discountAmountCents.has_value()) {
            discCents = *discountAmountCents;
        } else if (discountBasisPoints.has_value()) {
            discCents = (subCents * *discountBasisPoints + 5000) / 10000;
        }
        if (discCents < 0 || discCents > subCents) {
            return {BillingRepoStatus::DiscountExceedsSubtotal, std::nullopt};
        }

        const std::int64_t taxable = subCents - discCents;
        const std::int64_t taxCents = (taxable * taxBps + 5000) / 10000;
        const std::int64_t totCents = taxable + taxCents;

        ord.discountAmount = centsToDecimal(discCents);
        ord.taxAmount = centsToDecimal(taxCents);
        ord.totalAmount = centsToDecimal(totCents);

        if (iit == invoicesByOrder.end()) {
            InvoiceRecord inv;
            inv.invoiceId = nextInvId++;
            inv.restaurantId = restaurantId;
            inv.orderId = orderId;
            inv.orderNumber = ord.orderNumber;
            inv.orderStatus = ord.status;
            inv.paymentStatus = ord.paymentStatus;
            inv.invoiceNumber = generatedInvoiceNumber;
            inv.subtotal = ord.subtotal;
            inv.discountAmount = ord.discountAmount;
            inv.taxAmount = ord.taxAmount;
            inv.totalAmount = ord.totalAmount;
            inv.currency = ord.currency;
            inv.status = "ISSUED";
            inv.issuedAt = "2026-12-18T18:00:00Z";
            inv.items = ord.items;
            invoicesByOrder[orderId] = inv;
            return {BillingRepoStatus::Ok, inv};
        } else {
            iit->second.discountAmount = ord.discountAmount;
            iit->second.taxAmount = ord.taxAmount;
            iit->second.totalAmount = ord.totalAmount;
            return {BillingRepoStatus::Ok, iit->second};
        }
    }

    std::optional<InvoiceRecord> findInvoiceByOrderId(std::uint64_t restaurantId,
                                                      std::uint64_t orderId) override {
        const auto it = invoicesByOrder.find(orderId);
        if (it == invoicesByOrder.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return it->second;
    }

    std::vector<PaymentRecord> listPayments(std::uint64_t restaurantId,
                                            std::optional<std::uint64_t> orderIdFilter,
                                            const std::optional<std::string>& statusFilter) override {
        std::vector<PaymentRecord> out;
        for (const auto& [_, p] : payments) {
            if (p.restaurantId != restaurantId) {
                continue;
            }
            if (orderIdFilter.has_value() && p.orderId != *orderIdFilter) {
                continue;
            }
            if (statusFilter.has_value() && p.status != *statusFilter) {
                continue;
            }
            out.push_back(p);
        }
        return out;
    }

    std::optional<PaymentRecord> findPaymentById(std::uint64_t restaurantId,
                                                 std::uint64_t paymentId) override {
        const auto it = payments.find(paymentId);
        if (it == payments.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return it->second;
    }

    void settle(PaymentRecord& p) {
        p.status = "SUCCEEDED";
        auto& ord = ordRepo_->orders[p.orderId];
        ord.paymentStatus = "PAID";
        if (ord.status == "SERVED") {
            ord.status = "COMPLETED";
        }
        auto& inv = invoicesByOrder[p.orderId];
        inv.status = "PAID";
        inv.paymentStatus = "PAID";
        inv.orderStatus = ord.status;
    }

    PaymentRepoResult createPayment(std::uint64_t restaurantId,
                                    std::uint64_t actorUserId,
                                    const CreatePaymentInput& input,
                                    const std::string& generatedInvoiceNumber) override {
        auto invRes = issueOrGetInvoice(restaurantId, actorUserId, input.orderId,
                                        generatedInvoiceNumber, std::nullopt, std::nullopt);
        if (invRes.status != BillingRepoStatus::Ok || !invRes.invoice.has_value()) {
            return {invRes.status, std::nullopt, std::nullopt, std::nullopt};
        }
        const auto& inv = *invRes.invoice;
        if (inv.paymentStatus == "PAID" || inv.status == "PAID") {
            return {BillingRepoStatus::AlreadyPaid, std::nullopt, std::nullopt, std::nullopt};
        }
        const std::int64_t dueCents = decimalToCents(inv.totalAmount);
        if (input.expectedAmountCents.has_value() && *input.expectedAmountCents != dueCents) {
            return {BillingRepoStatus::AmountMismatch, std::nullopt, std::nullopt, std::nullopt};
        }

        PaymentRecord p;
        p.paymentId = nextPayId++;
        p.restaurantId = restaurantId;
        p.orderId = input.orderId;
        p.invoiceId = inv.invoiceId;
        p.orderNumber = inv.orderNumber;
        p.method = input.method;
        p.provider = input.provider;
        p.providerOrderId = input.generatedProviderOrderId;
        p.amount = inv.totalAmount;
        p.currency = inv.currency.value();
        p.status = (input.method == "ONLINE") ? "PENDING" : "SUCCEEDED";
        p.createdAt = "2026-12-18T18:01:00Z";
        p.updatedAt = p.createdAt;
        if (input.method != "ONLINE") {
            settle(p);
        }
        payments[p.paymentId] = p;
        return {BillingRepoStatus::Ok, p, invoicesByOrder[input.orderId], ordRepo_->orders[input.orderId]};
    }

    PaymentRepoResult processWebhookEvent(
        const restaurant::repositories::ProviderPaymentEvent& event,
        const std::optional<restaurant::repositories::PaymentVerificationTarget>& target) override {
        lastProviderEvent = event;
        for (auto& [_, payment] : payments) {
            if (payment.providerOrderId != event.providerOrderId ||
                (target && (target->restaurantId != payment.restaurantId || target->paymentId != payment.paymentId))) {
                continue;
            }
            if (!processedEvents.insert(event.id).second) {
                return {BillingRepoStatus::WebhookReplay, payment, std::nullopt, std::nullopt};
            }
            payment.providerPaymentId = event.providerPaymentId;
            settle(payment);
            return {BillingRepoStatus::Ok, payment, invoicesByOrder[payment.orderId], ordRepo_->orders[payment.orderId]};
        }
        return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
    }

    std::vector<restaurant::models::RefundRequestRecord> refundRequests;
    restaurant::repositories::RefundRequestRepoResult requestRefund(std::uint64_t tenant,std::uint64_t actor,
        std::uint64_t paymentId,const std::string& reason) override {
        const auto it=payments.find(paymentId);
        if (it==payments.end() || it->second.restaurantId!=tenant) return {BillingRepoStatus::NotFound,{}};
        if (it->second.status!="SUCCEEDED" || it->second.method=="ONLINE") return {BillingRepoStatus::InvalidState,{}};
        for (const auto& q:refundRequests) if (q.paymentId==paymentId && q.status=="PENDING")
            return {BillingRepoStatus::InvalidState,{}};
        restaurant::models::RefundRequestRecord q;
        q.requestId=refundRequests.size()+1; q.paymentId=paymentId; q.requestedBy=actor; q.reason=reason; q.status="PENDING";
        refundRequests.push_back(q);
        return {BillingRepoStatus::Ok,q};
    }
    restaurant::repositories::RefundRequestRepoResult decideRefund(std::uint64_t tenant,std::uint64_t actor,
        std::uint64_t paymentId,std::uint64_t requestId,const std::string& decision,const std::string& note,
        const std::string& eventId) override {
        const auto it=payments.find(paymentId);
        if (it==payments.end() || it->second.restaurantId!=tenant) return {BillingRepoStatus::NotFound,{}};
        for (auto& q:refundRequests) if (q.paymentId==paymentId && q.requestId==requestId) {
            if (q.requestedBy==actor || q.status!="PENDING") return {BillingRepoStatus::InvalidState,{}};
            if (decision=="APPROVE") {
                const auto result=refundPayment(tenant,actor,paymentId,eventId,q.reason);
                if (result.status!=BillingRepoStatus::Ok) return {result.status,{}};
            }
            q.status=decision=="APPROVE"?"REFUNDED":"REJECTED"; q.decidedBy=actor; q.decisionNote=note;
            return {BillingRepoStatus::Ok,q};
        }
        return {BillingRepoStatus::NotFound,{}};
    }

    PaymentRepoResult refundPayment(std::uint64_t restaurantId,
                                    std::uint64_t,
                                    std::uint64_t paymentId,
                                    const std::string& refundEventId,
                                    const std::optional<std::string>&) override {
        const auto it = payments.find(paymentId);
        if (it == payments.end() || it->second.restaurantId != restaurantId) {
            return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
        }
        auto& p = it->second;
        if (p.status != "SUCCEEDED") {
            return {BillingRepoStatus::InvalidState, std::nullopt, std::nullopt, std::nullopt};
        }
        p.status = "REFUNDED";
        ordRepo_->orders[p.orderId].paymentStatus = "REFUNDED";
        invoicesByOrder[p.orderId].status = "VOID";
        p.events.push_back({nextEvId++, restaurantId, paymentId, refundEventId, "payment.refunded",
                            std::nullopt, "2026-12-18T18:04:00Z"});
        return {BillingRepoStatus::Ok, p, invoicesByOrder[p.orderId], ordRepo_->orders[p.orderId]};
    }
};

class FakeBillingTenantRepo final : public ITenantRepository {
public:
    std::unordered_map<std::uint64_t, TenantContext> membersByUser;

    TenantResolutionResult resolveMembership(std::uint64_t userId,
                                             std::optional<std::uint64_t>) override {
        const auto it = membersByUser.find(userId);
        if (it == membersByUser.end()) {
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        return {TenantResolutionStatus::Resolved, it->second};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const TenantContext&) override {
        return std::nullopt;
    }
};

TEST(BillingAndPaymentTest, EnforcesDiscountsTaxSettlementWebhookSignaturesRefundsAndRbac) {
    const std::string secret = Crypto::generateRandomTokenHex(32);
    auto ordRepo = std::make_shared<InMemoryBillingOrderRepo>();
    ordRepo->taxBpsByRestaurant[1] = 500;  // 5% tax
    ordRepo->taxBpsByRestaurant[2] = 500;

    OrderRecord o1;
    o1.orderId = 10;
    o1.restaurantId = 1;
    o1.orderNumber = "ORD-10";
    o1.status = "SERVED";
    o1.paymentStatus = "UNPAID";
    o1.subtotal = "1000.00";
    o1.taxAmount = "50.00";
    o1.discountAmount = "0.00";
    o1.totalAmount = "1050.00";
    o1.currency = "INR";
    OrderItemRecord oi;
    oi.orderItemId = 1;
    oi.itemId = 100;
    oi.itemNameSnapshot = "Family Thali";
    oi.unitPriceSnapshot = "500.00";
    oi.quantity = 2;
    oi.lineTotal = "1000.00";
    o1.items.push_back(oi);
    ordRepo->orders[10] = o1;

    OrderRecord o2 = o1;
    o2.orderId = 11;
    o2.orderNumber = "ORD-11";
    ordRepo->orders[11] = o2;

    auto billRepo = std::make_shared<InMemoryBillingRepo>(ordRepo);
    auto billingService = std::make_shared<BillingService>(billRepo, ordRepo, secret, "acct_qa");

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test-secret-0123456789abcdef0123456789abcdef", 15);
    auto tenantRepo = std::make_shared<FakeBillingTenantRepo>();
    tenantRepo->membersByUser[1] = makeActor(
        1, 1, "CASHIER",
        {std::string(perms::kBillingRead), std::string(perms::kBillingManage),
         std::string(perms::kRefundRequest), std::string(perms::kOrdersRead)});
    tenantRepo->membersByUser[2] = makeActor(
        1, 2, "WAITER",
        {std::string(perms::kOrdersRead), std::string(perms::kOrdersServe)});
    tenantRepo->membersByUser[3] = makeActor(
        2, 3, "OWNER",
        {std::string(perms::kBillingRead), std::string(perms::kBillingManage)});

    tenantRepo->membersByUser[4] = makeActor(1,4,"OWNER",
        {std::string(perms::kBillingRead),std::string(perms::kBillingManage),
         std::string(perms::kRefundRequest),std::string(perms::kRefundApprove)});
    auto tenantMiddleware = std::make_shared<TenantMiddleware>(jwt, tenantRepo);
    auto limiter = std::make_shared<restaurant::middleware::RateLimiter>(
        100, std::chrono::seconds(60));
    BillingController::setDependencies(tenantMiddleware, billingService, limiter);
    BillingController ctrl;

    const std::string cashierTok = jwt->generateAccessToken(1, "cashier@test.com");
    const std::string waiterTok = jwt->generateAccessToken(2, "waiter@test.com");
    const std::string owner2Tok = jwt->generateAccessToken(3, "owner2@test.com");

    // 1. Waiter denied 403 on billing
    Json::Value invBody;
    invBody["discountPercent"] = "10";
    auto waiterInvReq = drogon::HttpRequest::newHttpJsonRequest(invBody);
    waiterInvReq->addHeader("Authorization", "Bearer " + waiterTok);
    drogon::HttpResponsePtr waiterInvResp;
    ctrl.issueInvoice(waiterInvReq, [&](const drogon::HttpResponsePtr& r) { waiterInvResp = r; }, "10");
    EXPECT_EQ(waiterInvResp->getStatusCode(), drogon::k403Forbidden);

    // 2. Cashier issues invoice with 10% discount -> 1000 - 100 = 900 + 5% (45) = 945.00
    auto cashInvReq = drogon::HttpRequest::newHttpJsonRequest(invBody);
    cashInvReq->addHeader("Authorization", "Bearer " + cashierTok);
    drogon::HttpResponsePtr cashInvResp;
    ctrl.issueInvoice(cashInvReq, [&](const drogon::HttpResponsePtr& r) { cashInvResp = r; }, "10");
    ASSERT_EQ(cashInvResp->getStatusCode(), drogon::k200OK);
    {
        const auto inv = (*cashInvResp->getJsonObject())["invoice"];
        EXPECT_EQ(inv["discountAmount"].asString(), "100.00");
        EXPECT_EQ(inv["taxAmount"].asString(), "45.00");
        EXPECT_EQ(inv["totalAmount"].asString(), "945.00");
        EXPECT_EQ(inv["status"].asString(), "ISSUED");
    }

    // 3. Cashier tampered lower payment amount rejected -> 400
    Json::Value badAmt;
    badAmt["orderId"] = 10;
    badAmt["method"] = "CASH";
    badAmt["amount"] = "100.00";
    auto badAmtReq = drogon::HttpRequest::newHttpJsonRequest(badAmt);
    badAmtReq->addHeader("Authorization", "Bearer " + cashierTok);
    drogon::HttpResponsePtr badAmtResp;
    ctrl.createPayment(badAmtReq, [&](const drogon::HttpResponsePtr& r) { badAmtResp = r; });
    EXPECT_EQ(badAmtResp->getStatusCode(), drogon::k400BadRequest);

    // 4. Cashier settles order 10 in CASH -> SUCCEEDED, invoice PAID, order COMPLETED
    Json::Value cashPay;
    cashPay["orderId"] = 10;
    cashPay["method"] = "CASH";
    auto payReq = drogon::HttpRequest::newHttpJsonRequest(cashPay);
    payReq->addHeader("Authorization", "Bearer " + cashierTok);
    drogon::HttpResponsePtr payResp;
    ctrl.createPayment(payReq, [&](const drogon::HttpResponsePtr& r) { payResp = r; });
    ASSERT_EQ(payResp->getStatusCode(), drogon::k201Created);
    EXPECT_EQ((*payResp->getJsonObject())["payment"]["status"].asString(), "SUCCEEDED");
    EXPECT_EQ((*payResp->getJsonObject())["invoice"]["status"].asString(), "PAID");
    EXPECT_EQ((*payResp->getJsonObject())["order"]["status"].asString(), "COMPLETED");
    const std::string pay1Id =
        std::to_string((*payResp->getJsonObject())["payment"]["paymentId"].asUInt64());

    // Duplicate CASH payment rejected 409
    drogon::HttpResponsePtr dupPayResp;
    ctrl.createPayment(payReq, [&](const drogon::HttpResponsePtr& r) { dupPayResp = r; });
    EXPECT_EQ(dupPayResp->getStatusCode(), drogon::k409Conflict);

    // 5. Cross-tenant Owner 2 cannot view or refund payment 1 -> 404
    auto crossRefundReq = drogon::HttpRequest::newHttpJsonRequest(Json::Value(Json::objectValue));
    crossRefundReq->addHeader("Authorization", "Bearer " + owner2Tok);
    drogon::HttpResponsePtr crossRefundResp;
    ctrl.refundPayment(
        crossRefundReq, [&](const drogon::HttpResponsePtr& r) { crossRefundResp = r; }, pay1Id);
    EXPECT_EQ(crossRefundResp->getStatusCode(), drogon::k404NotFound);

    // 6. Direct refund blocked; independent approval is required and idempotent by state.
    auto directReq=drogon::HttpRequest::newHttpJsonRequest(Json::Value(Json::objectValue));
    directReq->addHeader("Authorization","Bearer "+cashierTok);
    drogon::HttpResponsePtr directResp;
    ctrl.refundPayment(directReq,[&](const drogon::HttpResponsePtr& r){directResp=r;},pay1Id);
    EXPECT_EQ(directResp->getStatusCode(),drogon::k409Conflict);
    Json::Value requestBody; requestBody["reason"]="Incorrect charge";
    auto request=drogon::HttpRequest::newHttpJsonRequest(requestBody);
    request->addHeader("Authorization","Bearer "+cashierTok);
    drogon::HttpResponsePtr requested;
    ctrl.requestRefund(request,[&](const drogon::HttpResponsePtr& r){requested=r;},pay1Id);
    ASSERT_EQ(requested->getStatusCode(),drogon::k201Created);
    const auto requestId=std::to_string((*requested->getJsonObject())["request"]["requestId"].asUInt64());
    drogon::HttpResponsePtr duplicate;
    ctrl.requestRefund(request,[&](const drogon::HttpResponsePtr& r){duplicate=r;},pay1Id);
    EXPECT_EQ(duplicate->getStatusCode(),drogon::k409Conflict);
    Json::Value decision; decision["decision"]="APPROVE"; decision["note"]="Cash returned to customer";
    auto cashierDecision=drogon::HttpRequest::newHttpJsonRequest(decision);
    cashierDecision->addHeader("Authorization","Bearer "+cashierTok);
    drogon::HttpResponsePtr denied;
    ctrl.decideRefund(cashierDecision,[&](const drogon::HttpResponsePtr& r){denied=r;},pay1Id,requestId);
    EXPECT_EQ(denied->getStatusCode(),drogon::k403Forbidden);
    auto ownerDecision=drogon::HttpRequest::newHttpJsonRequest(decision);
    ownerDecision->addHeader("Authorization","Bearer "+jwt->generateAccessToken(4,"owner@test.com"));
    drogon::HttpResponsePtr approved;
    ctrl.decideRefund(ownerDecision,[&](const drogon::HttpResponsePtr& r){approved=r;},pay1Id,requestId);
    ASSERT_EQ(approved->getStatusCode(),drogon::k200OK);
    EXPECT_EQ((*approved->getJsonObject())["request"]["status"].asString(),"REFUNDED");
    drogon::HttpResponsePtr retry;
    ctrl.decideRefund(ownerDecision,[&](const drogon::HttpResponsePtr& r){retry=r;},pay1Id,requestId);
    EXPECT_EQ(retry->getStatusCode(),drogon::k409Conflict);

    // 7. ONLINE order 11 starts PENDING -> invalid webhook sig 401 -> valid webhook sig 200 -> replay 200
    Json::Value onPay;
    onPay["orderId"] = 11;
    onPay["method"] = "ONLINE";
    auto onReq = drogon::HttpRequest::newHttpJsonRequest(onPay);
    onReq->addHeader("Authorization", "Bearer " + cashierTok);
    drogon::HttpResponsePtr onResp;
    ctrl.createPayment(onReq, [&](const drogon::HttpResponsePtr& r) { onResp = r; });
    ASSERT_EQ(onResp->getStatusCode(), drogon::k201Created);
    EXPECT_EQ((*onResp->getJsonObject())["payment"]["status"].asString(), "PENDING");
    const std::string pordId = (*onResp->getJsonObject())["payment"]["providerOrderId"].asString();

    Json::Value whBody;
    whBody["eventId"] = "evt_gw_001";
    whBody["eventType"] = "payment.succeeded";
    whBody["providerOrderId"] = pordId;
    whBody["providerPaymentId"] = "ppay_gw_999";
    whBody["provider"] = "RAZORPAY";
    whBody["providerAccountId"] = "acct_qa";
    whBody["currency"] = "INR";
    whBody["amount"] = (*onResp->getJsonObject())["payment"]["amount"];

    auto badWhReq = drogon::HttpRequest::newHttpJsonRequest(whBody);
    badWhReq->addHeader("X-Payment-Signature", "0000bad");
    drogon::HttpResponsePtr badWhResp;
    ctrl.webhook(badWhReq, [&](const drogon::HttpResponsePtr& r) { badWhResp = r; });
    EXPECT_EQ(badWhResp->getStatusCode(), drogon::k401Unauthorized);

    auto goodWhReq = drogon::HttpRequest::newHttpJsonRequest(whBody);
    const std::string rawBody(goodWhReq->body());
    goodWhReq->addHeader("X-Payment-Signature",
                         "sha256=" + Crypto::hmacSha256Hex(secret, rawBody));
    drogon::HttpResponsePtr goodWhResp;
    ctrl.webhook(goodWhReq, [&](const drogon::HttpResponsePtr& r) { goodWhResp = r; });
    ASSERT_EQ(goodWhResp->getStatusCode(), drogon::k200OK);
    EXPECT_EQ((*goodWhResp->getJsonObject())["payment"]["status"].asString(), "SUCCEEDED");
    EXPECT_EQ((*goodWhResp->getJsonObject())["order"]["paymentStatus"].asString(), "PAID");

    // Duplicate webhook replay is idempotent
    drogon::HttpResponsePtr replayWhResp;
    ctrl.webhook(goodWhReq, [&](const drogon::HttpResponsePtr& r) { replayWhResp = r; });
    ASSERT_EQ(replayWhResp->getStatusCode(), drogon::k200OK);
    EXPECT_TRUE((*replayWhResp->getJsonObject())["idempotentReplay"].asBool());
}

TEST(BillingWebhookEvidenceTest, AuthenticatesExactBytesAndPersistsOnlyValidatedFields) {
    auto orders = std::make_shared<InMemoryBillingOrderRepo>();
    auto billing = std::make_shared<InMemoryBillingRepo>(orders);
    const std::string secret = Crypto::generateRandomTokenHex(32);
    BillingService service(billing, orders, secret, "acct_qa");
    const std::string payload = R"({"eventId":"evt_1","eventType":"payment.captured","provider":"RAZORPAY","providerAccountId":"acct_qa","providerOrderId":"ord_1","providerPaymentId":"pay_1","amount":"12.50","currency":"INR","extra":"unsaved"})";

    const auto sign = [&](const std::string& raw) { return Crypto::hmacSha256Hex(secret, raw); };
    EXPECT_FALSE(service.processWebhook(payload, sign(payload + " ")).ok);
    const auto ambiguous = payload.substr(0, payload.size() - 1) + R"(,"eventId":"evt_2"})";
    EXPECT_FALSE(service.processWebhook(ambiguous, sign(ambiguous)).ok);
    const auto trailingComma = payload.substr(0, payload.size() - 1) + ",}";
    EXPECT_FALSE(service.processWebhook(trailingComma, sign(trailingComma)).ok);
    EXPECT_FALSE(billing->lastProviderEvent.has_value());

    service.processWebhook(payload, sign(payload));
    ASSERT_TRUE(billing->lastProviderEvent.has_value());
    const auto& event = *billing->lastProviderEvent;
    EXPECT_EQ(event.id, "evt_1");
    EXPECT_EQ(event.payloadDigest, Crypto::sha256Hex(payload));
    EXPECT_EQ(event.authenticatedBody, payload);
}

TEST(BillingSerializationTest, SerializesHasInvoiceFlagAndReceiptFooter) {
    OrderRecord uninvoiced;
    uninvoiced.orderId = 50;
    uninvoiced.restaurantId = 1;
    uninvoiced.orderNumber = "ORD-50";
    uninvoiced.hasInvoice = false;
    EXPECT_FALSE(restaurant::dto::orderToJson(uninvoiced)["hasInvoice"].asBool());

    OrderRecord invoiced = uninvoiced;
    invoiced.hasInvoice = true;
    EXPECT_TRUE(restaurant::dto::orderToJson(invoiced)["hasInvoice"].asBool());

    InvoiceRecord inv;
    inv.invoiceId = 9;
    inv.restaurantId = 1;
    inv.orderId = 50;
    inv.orderNumber = "ORD-50";
    inv.invoiceNumber = "INV-9";
    inv.issuedAt = "2026-12-19T11:00:00Z";
    EXPECT_FALSE(restaurant::dto::invoiceToJson(inv).isMember("receiptFooter"));

    inv.receiptFooter = "";
    EXPECT_FALSE(restaurant::dto::invoiceToJson(inv).isMember("receiptFooter"));

    inv.receiptFooter = "Thank you & visit again • Café <No HTML>";
    const auto out = restaurant::dto::invoiceToJson(inv);
    ASSERT_TRUE(out.isMember("receiptFooter"));
    EXPECT_EQ(out["receiptFooter"].asString(), "Thank you & visit again • Café <No HTML>");
}

}  // namespace
