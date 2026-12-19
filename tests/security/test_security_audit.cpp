#include "controllers/BillingController.h"
#include "controllers/PlatformAdminController.h"
#include "controllers/RestaurantController.h"
#include "controllers/WaiterWebSocketController.h"
#include "middleware/PlatformAuthMiddleware.h"
#include "middleware/RateLimiter.h"
#include "middleware/Rbac.h"
#include "middleware/TenantContext.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/BillingRepository.h"
#include "repositories/OrderRepository.h"
#include "repositories/PlatformAdminRepository.h"
#include "repositories/PlatformRoleRepository.h"
#include "repositories/TableRepository.h"
#include "repositories/TenantRepository.h"
#include "services/BillingService.h"
#include "services/KitchenEventHub.h"
#include "services/OrderService.h"
#include "services/PlatformAdminService.h"
#include "services/TableService.h"
#include "services/WaiterService.h"
#include "utils/Crypto.h"
#include "utils/JwtService.h"
#include "validators/AuthValidator.h"
#include "validators/MenuValidator.h"
#include "validators/RestaurantValidator.h"

#include <drogon/HttpRequest.h>
#include <drogon/WebSocketConnection.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using restaurant::controllers::BillingController;
using restaurant::controllers::PlatformAdminController;
using restaurant::controllers::WaiterWebSocketController;
using restaurant::middleware::PlatformAuthMiddleware;
using restaurant::middleware::TenantContext;
using restaurant::middleware::TenantMiddleware;
using restaurant::models::AdminAuditLogRow;
using restaurant::models::AdminRestaurantDetail;
using restaurant::models::AdminRestaurantSummary;
using restaurant::models::CreateTableInput;
using restaurant::models::DiningSessionRecord;
using restaurant::models::DiningTableRecord;
using restaurant::models::PlatformOverviewRecord;
using restaurant::models::PublicQrLookupRecord;
using restaurant::models::SubscriptionPlanRecord;
using restaurant::models::TableQrInfo;
using restaurant::models::UpdateTableInput;
using restaurant::repositories::AdminPlanInput;
using restaurant::repositories::AdminPlanPatchInput;
using restaurant::repositories::AdminPlanRepoResult;
using restaurant::repositories::AdminRestaurantStatusRepoResult;
using restaurant::repositories::BillingRepoStatus;
using restaurant::repositories::CreatePaymentInput;
using restaurant::repositories::CreateStaffOrderInput;
using restaurant::repositories::CreateStaffOrderRepoResult;
using restaurant::repositories::IBillingRepository;
using restaurant::repositories::IOrderRepository;
using restaurant::repositories::IPlatformAdminRepository;
using restaurant::repositories::IPlatformRoleRepository;
using restaurant::repositories::ITableRepository;
using restaurant::repositories::ITenantRepository;
using restaurant::repositories::InvoiceRepoResult;
using restaurant::repositories::PaymentRepoResult;
using restaurant::repositories::PlatformAdminContext;
using restaurant::repositories::PlatformMetricsSnapshot;
using restaurant::repositories::RolePermissionSummary;
using restaurant::repositories::TableRepoResult;
using restaurant::repositories::TableRepoStatus;
using restaurant::repositories::TableStatusResult;
using restaurant::repositories::TenantResolutionResult;
using restaurant::repositories::TenantResolutionStatus;
using restaurant::repositories::TransitionOrderRepoResult;
using restaurant::services::BillingService;
using restaurant::services::KitchenEventHub;
using restaurant::services::OrderService;
using restaurant::services::PlatformAdminService;
using restaurant::services::TableService;
using restaurant::services::WaiterService;
using restaurant::utils::Crypto;
using restaurant::utils::JwtService;
using restaurant::validators::AuthValidator;
using restaurant::validators::MenuValidator;
using restaurant::validators::RestaurantValidator;

class SecurityAuditTenantRepo final : public ITenantRepository {
public:
    std::unordered_map<std::uint64_t, TenantContext> membersByUser;

    TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> targetRestaurantId) override {
        const auto it = membersByUser.find(userId);
        if (it == membersByUser.end()) {
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        if (targetRestaurantId.has_value() && *targetRestaurantId != it->second.restaurantId) {
            return {TenantResolutionStatus::NoMembership, std::nullopt};
        }
        return {TenantResolutionStatus::Resolved, it->second};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const TenantContext&) override {
        return std::nullopt;
    }
};

class SecurityAuditPlatformRepo final : public IPlatformRoleRepository {
public:
    std::unordered_map<std::uint64_t, PlatformAdminContext> admins;

    std::optional<PlatformAdminContext> findActivePlatformAdmin(std::uint64_t userId) override {
        const auto it = admins.find(userId);
        if (it == admins.end()) return std::nullopt;
        return it->second;
    }
    std::vector<RolePermissionSummary> listRoleCatalog() override { return {}; }
    PlatformMetricsSnapshot getPlatformMetrics() override { return {}; }
};

class SecurityAuditPlatformAdminRepo final : public IPlatformAdminRepository {
public:
    PlatformOverviewRecord getOverview() override { return {}; }
    std::vector<AdminRestaurantSummary> listRestaurants(
        const std::optional<std::string>&, const std::optional<std::string>&) override { return {}; }
    std::optional<AdminRestaurantDetail> getRestaurantDetail(std::uint64_t) override {
        return std::nullopt;
    }
    AdminRestaurantStatusRepoResult updateRestaurantStatus(
        std::uint64_t, std::uint64_t, const std::string&,
        const std::optional<std::string>&) override { return {}; }
    std::vector<SubscriptionPlanRecord> listAllPlans() override { return {}; }
    AdminPlanRepoResult createPlan(std::uint64_t, const AdminPlanInput&) override { return {}; }
    AdminPlanRepoResult updatePlan(std::uint64_t, std::uint64_t,
                                   const AdminPlanPatchInput&) override { return {}; }
    std::vector<AdminAuditLogRow> listAuditLogs(
        std::optional<std::uint64_t>, const std::optional<std::string>&,
        std::uint32_t) override { return {}; }
};

class StubBillingRepo final : public IBillingRepository {
public:
    InvoiceRepoResult issueOrGetInvoice(std::uint64_t, std::uint64_t, std::uint64_t,
                                          const std::string&, std::optional<std::int64_t>,
                                          std::optional<std::int64_t>) override {
        return {BillingRepoStatus::NotFound, std::nullopt};
    }
    std::optional<restaurant::models::InvoiceRecord> findInvoiceByOrderId(
        std::uint64_t, std::uint64_t) override { return std::nullopt; }
    std::vector<restaurant::models::PaymentRecord> listPayments(
        std::uint64_t, std::optional<std::uint64_t>,
        const std::optional<std::string>&) override { return {}; }
    std::optional<restaurant::models::PaymentRecord> findPaymentById(
        std::uint64_t, std::uint64_t) override { return std::nullopt; }
    PaymentRepoResult createPayment(std::uint64_t, std::uint64_t, const CreatePaymentInput&,
                                    const std::string&) override {
        return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
    }
    PaymentRepoResult verifyOnlinePayment(std::uint64_t, std::uint64_t, std::uint64_t,
                                          const std::string&, const std::string&,
                                          const std::string&) override {
        return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
    }
    PaymentRepoResult processWebhookEvent(const std::string&, const std::string&,
                                          const std::optional<std::string>&,
                                          const std::optional<std::string>&,
                                          const std::string&) override {
        PaymentRepoResult r;
        r.status = BillingRepoStatus::Ok;
        return r;
    }
    PaymentRepoResult refundPayment(std::uint64_t, std::uint64_t, std::uint64_t,
                                    const std::string&,
                                    const std::optional<std::string>&) override {
        return {BillingRepoStatus::NotFound, std::nullopt, std::nullopt, std::nullopt};
    }
};

class StubOrderRepo final : public IOrderRepository {
public:
    std::vector<restaurant::models::OrderRecord> listOrders(
        std::uint64_t, const std::optional<std::string>&,
        std::optional<std::uint64_t>) override { return {}; }
    std::optional<restaurant::models::OrderRecord> findOrderById(
        std::uint64_t, std::uint64_t) override { return std::nullopt; }
    CreateStaffOrderRepoResult createStaffOrder(
        std::uint64_t, std::uint64_t, const CreateStaffOrderInput&,
        const std::string&) override { return {}; }
    TransitionOrderRepoResult transitionOrderStatus(
        std::uint64_t, std::uint64_t, std::uint64_t, const std::string&,
        const std::optional<std::string>&) override { return {}; }
};

class StubTableRepo final : public ITableRepository {
public:
    std::vector<DiningTableRecord> listTables(std::uint64_t) override { return {}; }
    std::optional<DiningTableRecord> findTableById(std::uint64_t, std::uint64_t) override {
        return std::nullopt;
    }
    TableRepoResult<DiningTableRecord> createTable(std::uint64_t, std::uint64_t,
                                                   const CreateTableInput&) override { return {}; }
    TableRepoResult<DiningTableRecord> updateTable(std::uint64_t, std::uint64_t, std::uint64_t,
                                                   const UpdateTableInput&) override { return {}; }
    TableStatusResult deleteTable(std::uint64_t, std::uint64_t, std::uint64_t) override {
        return {TableRepoStatus::NotFound};
    }
    TableRepoResult<TableQrInfo> assignQrToken(std::uint64_t, std::uint64_t, std::uint64_t,
                                               const std::string&, bool) override { return {}; }
    TableStatusResult revokeQrToken(std::uint64_t, std::uint64_t, std::uint64_t) override {
        return {TableRepoStatus::NotFound};
    }
    std::optional<PublicQrLookupRecord> findByQrTokenHash(const std::string&) override {
        return std::nullopt;
    }
    TableRepoResult<DiningSessionRecord> openDiningSession(std::uint64_t, std::uint64_t,
                                                           std::uint64_t,
                                                           const std::string&) override { return {}; }
    TableRepoResult<DiningSessionRecord> closeDiningSession(std::uint64_t, std::uint64_t,
                                                            std::uint64_t) override { return {}; }
};

class AuditWsConn final : public drogon::WebSocketConnection {
public:
    trantor::InetAddress local{"127.0.0.1", 8080};
    trantor::InetAddress peer{"127.0.0.1", 55001};
    bool isOpen{true};
    drogon::CloseCode closeCode{drogon::CloseCode::kNone};
    std::vector<std::string> messages;

    void send(const char* msg, uint64_t len, const drogon::WebSocketMessageType) override {
        messages.emplace_back(msg, static_cast<std::size_t>(len));
    }
    void send(std::string_view msg, const drogon::WebSocketMessageType) override {
        messages.emplace_back(msg);
    }
    void sendJson(const Json::Value& json, const drogon::WebSocketMessageType) override {
        messages.push_back(KitchenEventHub::serializeCompactJson(json));
    }
    const trantor::InetAddress& localAddr() const override { return local; }
    const trantor::InetAddress& peerAddr() const override { return peer; }
    bool connected() const override { return isOpen; }
    bool disconnected() const override { return !isOpen; }
    void shutdown(const drogon::CloseCode code, const std::string&) override {
        isOpen = false;
        closeCode = code;
    }
    void forceClose() override { isOpen = false; }
    void setPingMessage(const std::string&, const std::chrono::duration<double>&) override {}
    void disablePing() override {}
};

TEST(SecurityAuditTest, RejectsShortSecretAlgNoneAndTamperedJwts) {
    EXPECT_THROW(JwtService("short-secret", 15), std::invalid_argument);

    JwtService jwt("0123456789abcdef0123456789abcdef", 15);
    const std::string validTok = jwt.generateAccessToken(42, "owner@sec.test");
    ASSERT_TRUE(jwt.verifyAccessToken(validTok).has_value());

    std::string tampered = validTok;
    const std::size_t mutateIdx = tampered.size() - 5;
    tampered[mutateIdx] = (tampered[mutateIdx] == 'a') ? 'b' : 'a';
    EXPECT_FALSE(jwt.verifyAccessToken(tampered).has_value());

    const std::string noneHeader = Crypto::base64UrlEncode(R"({"alg":"none","typ":"JWT"})");
    const std::string fakePayload =
        Crypto::base64UrlEncode(R"({"sub":"42","email":"owner@sec.test","typ":"access","exp":9999999999})");
    EXPECT_FALSE(jwt.verifyAccessToken(noneHeader + "." + fakePayload + ".").has_value());
    EXPECT_FALSE(jwt.verifyAccessToken(noneHeader + "." + fakePayload + ".sig").has_value());

    EXPECT_FALSE(jwt.verifyAccessToken("").has_value());
    EXPECT_FALSE(jwt.verifyAccessToken("not.a.jwt.token").has_value());
}

TEST(SecurityAuditTest, ValidatorsRejectSqlInjectionXssAndControlChars) {
    std::string err;
    std::string normalized;
    EXPECT_FALSE(AuthValidator::isValidEmail("' OR '1'='1@evil.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("user@evil.com; DROP TABLE users;--", err));
    EXPECT_FALSE(AuthValidator::isValidSlug("slug'; DROP TABLE restaurants;--", err));
    EXPECT_FALSE(AuthValidator::isValidSlug("../etc/passwd", err));
    EXPECT_FALSE(AuthValidator::isValidRestaurantName(std::string("Cafe\x01") + "Bad", err));
    EXPECT_FALSE(AuthValidator::isValidToken("short_bad_token!", err));

    EXPECT_FALSE(RestaurantValidator::isValidLogoUrl("javascript:alert(1)", err));
    EXPECT_FALSE(RestaurantValidator::isValidSettingKey("key'; DELETE FROM users;--", err));
    EXPECT_FALSE(MenuValidator::isValidImageUrl("javascript:alert(document.cookie)", err));
    EXPECT_FALSE(MenuValidator::normalizeDecimalMoney("10.00 OR 1=1", false, normalized, err));
}

TEST(SecurityAuditTest, EnforcesTenantIsolationAndPlatformAdminSeparation) {
    auto jwt = std::make_shared<JwtService>("0123456789abcdef0123456789abcdef", 15);
    auto tenantRepo = std::make_shared<SecurityAuditTenantRepo>();

    TenantContext ownerA;
    ownerA.userId = 100;
    ownerA.restaurantId = 1;
    ownerA.memberId = 1000;
    ownerA.role = "OWNER";
    ownerA.restaurantStatus = "ACTIVE";
    ownerA.membershipStatus = "ACTIVE";
    ownerA.permissions = {"restaurant.settings.manage"};
    tenantRepo->membersByUser[100] = ownerA;

    auto tenantMw = std::make_shared<TenantMiddleware>(jwt, tenantRepo);
    const std::string ownerATok = jwt->generateAccessToken(100, "ownerA@sec.test");

    auto noAuthReq = drogon::HttpRequest::newHttpRequest();
    EXPECT_FALSE(tenantMw->resolve(noAuthReq, std::nullopt, false).ok);

    auto crossReq = drogon::HttpRequest::newHttpRequest();
    crossReq->addHeader("Authorization", "Bearer " + ownerATok);
    crossReq->addHeader("X-Restaurant-Id", "2");
    const auto crossRes = tenantMw->resolve(crossReq, std::nullopt, false);
    EXPECT_FALSE(crossRes.ok);
    ASSERT_TRUE(crossRes.errorResponse);
    EXPECT_EQ(crossRes.errorResponse->getStatusCode(), drogon::k403Forbidden);

    auto platRepo = std::make_shared<SecurityAuditPlatformRepo>();
    auto platMw = std::make_shared<PlatformAuthMiddleware>(jwt, platRepo);
    auto platSvc = std::make_shared<PlatformAdminService>(std::make_shared<SecurityAuditPlatformAdminRepo>());
    PlatformAdminController::setDependencies(platMw, platSvc, nullptr);

    PlatformAdminController platCtrl;
    auto ownerPlatReq = drogon::HttpRequest::newHttpRequest();
    ownerPlatReq->addHeader("Authorization", "Bearer " + ownerATok);
    drogon::HttpResponsePtr ownerPlatResp;
    platCtrl.getOverview(ownerPlatReq, [&](const drogon::HttpResponsePtr& r) { ownerPlatResp = r; });
    ASSERT_TRUE(ownerPlatResp);
    EXPECT_EQ(ownerPlatResp->getStatusCode(), drogon::k403Forbidden);
}

TEST(SecurityAuditTest, BlocksUnauthorizedWaiterWebSocketAndTamperedWebhooks) {
    auto jwt = std::make_shared<JwtService>("0123456789abcdef0123456789abcdef", 15);
    auto tenantRepo = std::make_shared<SecurityAuditTenantRepo>();

    TenantContext cashierCtx;
    cashierCtx.userId = 200;
    cashierCtx.restaurantId = 1;
    cashierCtx.memberId = 2000;
    cashierCtx.role = "CASHIER";
    cashierCtx.restaurantStatus = "ACTIVE";
    cashierCtx.membershipStatus = "ACTIVE";
    cashierCtx.permissions = {"billing.read", "billing.manage"};
    tenantRepo->membersByUser[200] = cashierCtx;

    auto tenantMw = std::make_shared<TenantMiddleware>(jwt, tenantRepo);
    auto hub = std::make_shared<KitchenEventHub>();
    auto tableSvc = std::make_shared<TableService>(
        std::make_shared<StubTableRepo>(), "http://localhost:5173");
    auto orderSvc = std::make_shared<OrderService>(std::make_shared<StubOrderRepo>(), hub, nullptr);
    auto waiterSvc = std::make_shared<WaiterService>(tableSvc, orderSvc);
    WaiterWebSocketController::setDependencies(tenantMw, waiterSvc, hub);

    WaiterWebSocketController wsCtrl;
    auto noAuthWs = std::make_shared<AuditWsConn>();
    wsCtrl.handleNewConnection(drogon::HttpRequest::newHttpRequest(), noAuthWs);
    EXPECT_FALSE(noAuthWs->connected());
    EXPECT_EQ(noAuthWs->closeCode, drogon::CloseCode::kViolation);

    const std::string cashierTok = jwt->generateAccessToken(200, "cashier@sec.test");
    auto cashierWsReq = drogon::HttpRequest::newHttpRequest();
    cashierWsReq->setParameter("token", cashierTok);
    auto cashierWs = std::make_shared<AuditWsConn>();
    wsCtrl.handleNewConnection(cashierWsReq, cashierWs);
    EXPECT_FALSE(cashierWs->connected());
    EXPECT_EQ(cashierWs->closeCode, drogon::CloseCode::kViolation);

    const std::string webhookSecret = "webhook_secret_min_32_characters_long_1234";
    auto billingSvc = std::make_shared<BillingService>(
        std::make_shared<StubBillingRepo>(), std::make_shared<StubOrderRepo>(), webhookSecret);
    BillingController::setDependencies(tenantMw, billingSvc, nullptr);
    BillingController billingCtrl;

    Json::Value whBody;
    whBody["eventId"] = "evt_1";
    whBody["eventType"] = "payment.captured";
    auto badSigReq = drogon::HttpRequest::newHttpJsonRequest(whBody);
    badSigReq->addHeader("X-Payment-Signature", "0000000000000000000000000000000000000000");
    drogon::HttpResponsePtr badSigResp;
    billingCtrl.webhook(badSigReq, [&](const drogon::HttpResponsePtr& r) { badSigResp = r; });
    ASSERT_TRUE(badSigResp);
    EXPECT_EQ(badSigResp->getStatusCode(), drogon::k401Unauthorized);

    Json::Value goodWh;
    goodWh["eventId"] = "evt_2";
    goodWh["eventType"] = "payment.captured";
    goodWh["providerOrderId"] = "ord_1";
    goodWh["providerPaymentId"] = "pay_1";
    auto goodSigReq = drogon::HttpRequest::newHttpJsonRequest(goodWh);
    const std::string goodRawBody(goodSigReq->body());
    goodSigReq->addHeader("X-Payment-Signature",
                          "sha256=" + Crypto::hmacSha256Hex(webhookSecret, goodRawBody));
    drogon::HttpResponsePtr goodSigResp;
    billingCtrl.webhook(goodSigReq, [&](const drogon::HttpResponsePtr& r) { goodSigResp = r; });
    ASSERT_TRUE(goodSigResp);
    EXPECT_EQ(goodSigResp->getStatusCode(), drogon::k200OK);
}

}  // namespace
