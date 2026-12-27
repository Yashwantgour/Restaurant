#include "controllers/TableController.h"
#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/TableRepository.h"
#include "repositories/TenantRepository.h"
#include "services/TableService.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>
#include <json/json.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using restaurant::models::CreateTableInput;
using restaurant::models::DiningSessionRecord;
using restaurant::models::DiningTableRecord;
using restaurant::models::PublicQrLookupRecord;
using restaurant::models::TableQrInfo;
using restaurant::models::UpdateTableInput;
using restaurant::repositories::ITableRepository;
using restaurant::repositories::TableRepoResult;
using restaurant::repositories::TableRepoStatus;
using restaurant::repositories::TableStatusResult;

class FakeTableTenantRepo final : public restaurant::repositories::ITenantRepository {
public:
    void seedMember(std::uint64_t userId, std::uint64_t restaurantId, std::string role) {
        restaurant::middleware::TenantContext ctx;
        ctx.userId = userId;
        ctx.email = "staff@test.com";
        ctx.restaurantId = restaurantId;
        ctx.memberId = userId * 10;
        ctx.role = std::move(role);
        ctx.membershipStatus = "ACTIVE";
        ctx.restaurantStatus = "ACTIVE";
        if (ctx.role == "OWNER" || ctx.role == "MANAGER" || ctx.role == "WAITER") {
            ctx.permissions.insert("tables.read");
            ctx.permissions.insert("tables.manage");
        } else if (ctx.role == "CASHIER") {
            ctx.permissions.insert("tables.read");
        }
        members_[userId].push_back(ctx);
    }

    restaurant::repositories::TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> requestedRestaurantId) override {
        restaurant::repositories::TenantResolutionResult res;
        const auto it = members_.find(userId);
        if (it == members_.end() || it->second.empty()) {
            res.status = restaurant::repositories::TenantResolutionStatus::AccessDenied;
            return res;
        }
        for (const auto& c : it->second) {
            if (!requestedRestaurantId.has_value() || c.restaurantId == *requestedRestaurantId) {
                res.status = restaurant::repositories::TenantResolutionStatus::Resolved;
                res.context = c;
                return res;
            }
        }
        res.status = restaurant::repositories::TenantResolutionStatus::AccessDenied;
        return res;
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const restaurant::middleware::TenantContext& /*ctx*/) override {
        return std::nullopt;
    }

private:
    std::unordered_map<std::uint64_t, std::vector<restaurant::middleware::TenantContext>> members_;
};

class InMemoryTableRepository final : public ITableRepository {
public:
    std::uint32_t maxTablesPerTenant{10};
    std::string restaurantStatus{ "ACTIVE" };

    std::vector<DiningTableRecord> listTables(std::uint64_t restaurantId) override {
        std::vector<DiningTableRecord> out;
        for (const auto& [id, t] : tables_) {
            (void)id;
            if (t.restaurantId == restaurantId) {
                out.push_back(hydrateTable(t));
            }
        }
        std::sort(out.begin(), out.end(), [](const DiningTableRecord& a, const DiningTableRecord& b) {
            return a.tableId < b.tableId;
        });
        return out;
    }

    std::optional<DiningTableRecord> findTableById(std::uint64_t restaurantId,
                                                   std::uint64_t tableId) override {
        const auto it = tables_.find(tableId);
        if (it == tables_.end() || it->second.restaurantId != restaurantId) {
            return std::nullopt;
        }
        return hydrateTable(it->second);
    }

    TableRepoResult<DiningTableRecord> createTable(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        const CreateTableInput& input) override {
        std::uint32_t cnt = 0;
        for (const auto& [id, t] : tables_) {
            (void)id;
            if (t.restaurantId == restaurantId) {
                ++cnt;
                if (t.tableName == input.tableName) {
                    return {TableRepoStatus::DuplicateEntry, std::nullopt, 0};
                }
            }
        }
        if (cnt >= maxTablesPerTenant) {
            return {TableRepoStatus::PlanLimitReached, std::nullopt, maxTablesPerTenant};
        }
        DiningTableRecord t;
        t.tableId = ++nextTableId_;
        t.restaurantId = restaurantId;
        t.tableName = input.tableName;
        t.capacity = input.capacity;
        t.status = input.status;
        if (!input.qrTokenHash.empty()) {
            qrHashes_[t.tableId] = input.qrTokenHash;
            t.hasQrCode = true;
        }
        t.createdAt = "2026-12-18T12:00:00Z";
        t.updatedAt = "2026-12-18T12:00:00Z";
        tables_[t.tableId] = t;
        return {TableRepoStatus::Ok, t, 0};
    }

    TableRepoResult<DiningTableRecord> updateTable(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t tableId,
        const UpdateTableInput& patch) override {
        const auto it = tables_.find(tableId);
        if (it == tables_.end() || it->second.restaurantId != restaurantId) {
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        if (patch.tableName.has_value()) {
            for (const auto& [id, other] : tables_) {
                if (id != tableId && other.restaurantId == restaurantId &&
                    other.tableName == *patch.tableName) {
                    return {TableRepoStatus::DuplicateEntry, std::nullopt, 0};
                }
            }
            it->second.tableName = *patch.tableName;
        }
        if (patch.capacity.has_value()) {
            it->second.capacity = *patch.capacity;
        }
        if (patch.status.has_value()) {
            if (*patch.status == "INACTIVE" && hydrateTable(it->second).openSessionCount > 0) {
                return {TableRepoStatus::Conflict, std::nullopt, 0};
            }
            it->second.status = *patch.status;
        }
        return {TableRepoStatus::Ok, hydrateTable(it->second), 0};
    }

    TableStatusResult deleteTable(std::uint64_t restaurantId,
                                  std::uint64_t /*actorUserId*/,
                                  std::uint64_t tableId) override {
        const auto it = tables_.find(tableId);
        if (it == tables_.end() || it->second.restaurantId != restaurantId) {
            return {TableRepoStatus::NotFound};
        }
        for (const auto& [sid, s] : sessions_) {
            (void)sid;
            if (s.restaurantId == restaurantId && s.tableId == tableId) {
                return {TableRepoStatus::Conflict};
            }
        }
        tables_.erase(it);
        return {TableRepoStatus::Ok};
    }

    TableRepoResult<TableQrInfo> assignQrToken(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t tableId,
        const std::string& qrTokenHash,
        bool /*isRotation*/) override {
        const auto it = tables_.find(tableId);
        if (it == tables_.end() || it->second.restaurantId != restaurantId) {
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        if (it->second.status == "INACTIVE") {
            return {TableRepoStatus::InvalidState, std::nullopt, 0};
        }
        qrHashes_[tableId] = qrTokenHash;
        it->second.hasQrCode = true;
        it->second.qrRotatedAt = "2026-12-18T12:01:00Z";

        TableQrInfo info;
        info.tableId = tableId;
        info.restaurantId = restaurantId;
        info.restaurantSlug = restaurantId == 1 ? "sharma-rest" : "other-rest";
        info.tableName = it->second.tableName;
        info.rotatedAt = *it->second.qrRotatedAt;
        return {TableRepoStatus::Ok, info, 0};
    }

    TableStatusResult revokeQrToken(std::uint64_t restaurantId,
                                    std::uint64_t /*actorUserId*/,
                                    std::uint64_t tableId) override {
        const auto it = tables_.find(tableId);
        if (it == tables_.end() || it->second.restaurantId != restaurantId) {
            return {TableRepoStatus::NotFound};
        }
        qrHashes_.erase(tableId);
        it->second.hasQrCode = false;
        it->second.qrRotatedAt = "2026-12-18T12:02:00Z";
        return {TableRepoStatus::Ok};
    }

    std::optional<PublicQrLookupRecord> findByQrTokenHash(
        const std::string& qrTokenHash) override {
        for (const auto& [tid, h] : qrHashes_) {
            if (h == qrTokenHash) {
                const auto it = tables_.find(tid);
                if (it != tables_.end()) {
                    PublicQrLookupRecord rec;
                    rec.restaurantId = it->second.restaurantId;
                    rec.restaurantSlug = rec.restaurantId == 1 ? "sharma-rest" : "other-rest";
                    rec.restaurantName = rec.restaurantId == 1 ? "Sharma Rest" : "Other Rest";
                    rec.restaurantStatus = restaurantStatus;
                    rec.tableId = tid;
                    rec.tableName = it->second.tableName;
                    rec.capacity = it->second.capacity;
                    rec.tableStatus = it->second.status;
                    return rec;
                }
            }
        }
        return std::nullopt;
    }

    TableRepoResult<DiningSessionRecord> openDiningSession(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t tableId,
        const std::string& /*sessionTokenHash*/) override {
        const auto it = tables_.find(tableId);
        if (it == tables_.end() || it->second.restaurantId != restaurantId) {
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        if (it->second.status == "INACTIVE") {
            return {TableRepoStatus::InvalidState, std::nullopt, 0};
        }
        DiningSessionRecord s;
        s.sessionId = ++nextSessionId_;
        s.restaurantId = restaurantId;
        s.tableId = tableId;
        s.tableName = it->second.tableName;
        s.status = "OPEN";
        s.openedAt = "2026-12-18T12:05:00Z";
        sessions_[s.sessionId] = s;
        it->second.status = "OCCUPIED";
        return {TableRepoStatus::Ok, s, 0};
    }

    TableRepoResult<DiningSessionRecord> closeDiningSession(
        std::uint64_t restaurantId,
        std::uint64_t /*actorUserId*/,
        std::uint64_t sessionId) override {
        const auto it = sessions_.find(sessionId);
        if (it == sessions_.end() || it->second.restaurantId != restaurantId) {
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        if (it->second.status != "OPEN") {
            return {TableRepoStatus::InvalidState, std::nullopt, 0};
        }
        it->second.status = "CLOSED";
        it->second.closedAt = "2026-12-18T12:45:00Z";
        const auto tblIt = tables_.find(it->second.tableId);
        if (tblIt != tables_.end() && hydrateTable(tblIt->second).openSessionCount == 0 &&
            tblIt->second.status == "OCCUPIED") {
            tblIt->second.status = "AVAILABLE";
        }
        return {TableRepoStatus::Ok, it->second, 0};
    }

private:
    DiningTableRecord hydrateTable(DiningTableRecord rec) const {
        std::uint32_t open = 0;
        for (const auto& [sid, s] : sessions_) {
            (void)sid;
            if (s.restaurantId == rec.restaurantId && s.tableId == rec.tableId &&
                s.status == "OPEN") {
                ++open;
            }
        }
        rec.openSessionCount = open;
        return rec;
    }

    std::uint64_t nextTableId_{0};
    std::uint64_t nextSessionId_{0};
    std::unordered_map<std::uint64_t, DiningTableRecord> tables_;
    std::unordered_map<std::uint64_t, std::string> qrHashes_;
    std::unordered_map<std::uint64_t, DiningSessionRecord> sessions_;
};

drogon::HttpRequestPtr makeReq(drogon::HttpMethod method,
                               const std::string& token,
                               const std::string& body = "") {
    auto req = drogon::HttpRequest::newHttpRequest();
    req->setMethod(method);
    if (!token.empty()) {
        req->addHeader("Authorization", "Bearer " + token);
    }
    if (!body.empty()) {
        req->setContentTypeCode(drogon::CT_APPLICATION_JSON);
        req->setBody(body);
    }
    return req;
}

}  // namespace

TEST(TableQrTest, TablesQrRotationSessionsPlanLimitsRbacAndTenantIsolation) {
    auto tenantRepo = std::make_shared<FakeTableTenantRepo>();
    tenantRepo->seedMember(10, 1, "OWNER");
    tenantRepo->seedMember(11, 1, "WAITER");
    tenantRepo->seedMember(12, 1, "CASHIER");
    tenantRepo->seedMember(13, 1, "CHEF");
    tenantRepo->seedMember(20, 2, "OWNER");

    auto tableRepo = std::make_shared<InMemoryTableRepository>();
    tableRepo->maxTablesPerTenant = 2;

    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto tm = std::make_shared<restaurant::middleware::TenantMiddleware>(jwt, tenantRepo);
    auto svc = std::make_shared<restaurant::services::TableService>(
        tableRepo, "http://localhost:5173");
    auto limiter = std::make_shared<restaurant::middleware::RateLimiter>(
        50, std::chrono::seconds(60));
    restaurant::controllers::TableController::setDependencies(tm, svc, limiter);
    restaurant::controllers::TableController ctrl;

    const std::string ownerA = jwt->generateAccessToken(10, "ownera@rest.com");
    const std::string waiterA = jwt->generateAccessToken(11, "waiter@rest.com");
    const std::string cashierA = jwt->generateAccessToken(12, "cashier@rest.com");
    const std::string chefA = jwt->generateAccessToken(13, "chef@rest.com");
    const std::string ownerB = jwt->generateAccessToken(20, "ownerb@rest.com");

    // 1. Chef cannot read tables; Cashier can read but cannot manage
    drogon::HttpResponsePtr resp;
    ctrl.listTables(
        makeReq(drogon::Get, chefA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k403Forbidden);

    ctrl.createTable(
        makeReq(drogon::Post, cashierA, R"({"tableName":"T1","capacity":4})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k403Forbidden);

    // 2. Owner creates two tables (limit=2), duplicate name -> 409, 3rd -> 403
    ctrl.createTable(
        makeReq(drogon::Post, ownerA, R"({"tableName":"T1","capacity":4})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    const std::string table1Id =
        std::to_string((*resp->getJsonObject())["table"]["tableId"].asUInt64());
    const auto firstScanUrl = (*resp->getJsonObject())["scanUrl"].asString();
    const std::string scanPath = "/customer/#qr=";
    const auto scanStart = firstScanUrl.find(scanPath);
    ASSERT_NE(scanStart, std::string::npos);
    const auto createdQr = firstScanUrl.substr(scanStart + scanPath.size());
    EXPECT_EQ(createdQr.size(), 64U);
    EXPECT_TRUE((*resp->getJsonObject())["table"]["hasQrCode"].asBool());
    EXPECT_EQ(resp->getHeader("Cache-Control"), "no-store");

    ctrl.createTable(
        makeReq(drogon::Post, ownerA, R"({"tableName":"T1","capacity":4})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k409Conflict);

    ctrl.createTable(
        makeReq(drogon::Post, ownerA, R"({"tableName":"T2","capacity":6})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k201Created);
    const auto secondScanUrl = (*resp->getJsonObject())["scanUrl"].asString();
    EXPECT_NE(secondScanUrl.find(scanPath), std::string::npos);
    EXPECT_NE(secondScanUrl, firstScanUrl);
    auto createdQrRequest = makeReq(drogon::Get, "");
    createdQrRequest->addHeader("X-QR-Token", createdQr);
    ctrl.validatePublicQr(createdQrRequest, [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*resp->getJsonObject())["table"]["tableName"].asString(), "T1");
    EXPECT_FALSE((*resp->getJsonObject())["table"].isMember("tableId"));

    ctrl.createTable(
        makeReq(drogon::Post, ownerA, R"({"tableName":"T3","capacity":2})"),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k403Forbidden);

    // 3. Generate QR code (opaque 64-char hex, never stored/returned in listTables)
    ctrl.generateQr(
        makeReq(drogon::Post, ownerA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, table1Id);
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    const std::string qr1 = (*resp->getJsonObject())["qrToken"].asString();
    EXPECT_EQ(qr1.size(), 64U);
    const auto landingUrl = (*resp->getJsonObject())["qrUrl"].asString();
    EXPECT_NE(landingUrl.find("/menu/sharma-rest"), std::string::npos);
    EXPECT_EQ(landingUrl.find(qr1), std::string::npos);
    EXPECT_TRUE((*resp->getJsonObject())["scanUrl"].asString().ends_with(scanPath + qr1));
    EXPECT_EQ(resp->getHeader("Cache-Control"), "no-store");

    ctrl.listTables(
        makeReq(drogon::Get, cashierA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    const auto t0 = (*resp->getJsonObject())["tables"][0];
    EXPECT_TRUE(t0["hasQrCode"].asBool());
    EXPECT_FALSE(t0.isMember("qrToken"));
    EXPECT_FALSE(t0.isMember("qrTokenHash"));

    // 4. Public QR validation succeeds for qr1 without leaking private data
    auto pubReq1 = makeReq(drogon::Get, "");
    pubReq1->addHeader("X-QR-Token", qr1);
    auto deprecatedQrRequest = makeReq(drogon::Get, "");
    deprecatedQrRequest->setParameter("token", qr1);
    deprecatedQrRequest->addHeader("X-QR-Token", qr1);
    ctrl.validatePublicQr(
        deprecatedQrRequest, [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k400BadRequest);
    EXPECT_EQ(resp->getHeader("Cache-Control"), "no-store");
    EXPECT_EQ(std::string(resp->body()).find(qr1), std::string::npos);
    ctrl.validatePublicQr(
        pubReq1, [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*resp->getJsonObject())["restaurant"]["slug"].asString(), "sharma-rest");
    EXPECT_EQ((*resp->getJsonObject())["table"]["tableName"].asString(), "T1");

    // 5. Rotate QR -> old qr1 unauthorized (401), new qr2 valid (200)
    ctrl.rotateQr(
        makeReq(drogon::Post, ownerA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, table1Id);
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    const std::string qr2 = (*resp->getJsonObject())["qrToken"].asString();
    EXPECT_NE(qr1, qr2);

    ctrl.validatePublicQr(
        pubReq1, [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k401Unauthorized);

    auto pubReq2 = makeReq(drogon::Get, "");
    pubReq2->addHeader("X-QR-Token", qr2);
    ctrl.validatePublicQr(
        pubReq2, [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k200OK);

    // 6. Waiter opens & closes dining session -> table OCCUPIED -> cannot delete -> CLOSED -> AVAILABLE
    ctrl.openSession(
        makeReq(drogon::Post, waiterA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, table1Id);
    ASSERT_EQ(resp->statusCode(), drogon::k201Created);
    const std::string sessionId =
        std::to_string((*resp->getJsonObject())["session"]["sessionId"].asUInt64());
    EXPECT_FALSE((*resp->getJsonObject())["sessionToken"].asString().empty());

    ctrl.deleteTable(
        makeReq(drogon::Delete, ownerA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, table1Id);
    EXPECT_EQ(resp->statusCode(), drogon::k409Conflict);

    // 7. Cross-tenant isolation: Owner B blocked from reading/mutating table1Id or closing sessionId
    ctrl.getTable(
        makeReq(drogon::Get, ownerB),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, table1Id);
    EXPECT_EQ(resp->statusCode(), drogon::k404NotFound);

    ctrl.closeSession(
        makeReq(drogon::Post, ownerB),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, sessionId);
    EXPECT_EQ(resp->statusCode(), drogon::k404NotFound);

    // Waiter closes session -> 200
    ctrl.closeSession(
        makeReq(drogon::Post, waiterA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, sessionId);
    ASSERT_EQ(resp->statusCode(), drogon::k200OK);
    EXPECT_EQ((*resp->getJsonObject())["session"]["status"].asString(), "CLOSED");

    ctrl.closeSession(
        makeReq(drogon::Post, waiterA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, sessionId);
    EXPECT_EQ(resp->statusCode(), drogon::k409Conflict);

    // 8. Revoke QR -> public validation returns 401
    ctrl.revokeQr(
        makeReq(drogon::Delete, ownerA),
        [&resp](const drogon::HttpResponsePtr& r) { resp = r; }, table1Id);
    EXPECT_EQ(resp->statusCode(), drogon::k200OK);

    ctrl.validatePublicQr(
        pubReq2, [&resp](const drogon::HttpResponsePtr& r) { resp = r; });
    EXPECT_EQ(resp->statusCode(), drogon::k401Unauthorized);
}
