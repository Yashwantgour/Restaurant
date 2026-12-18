#include "controllers/EmployeeController.h"
#include "middleware/Rbac.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/EmployeeRepository.h"
#include "repositories/TenantRepository.h"
#include "services/EmployeeService.h"
#include "utils/Crypto.h"
#include "utils/JwtService.h"
#include "utils/PasswordHasher.h"

#include <drogon/HttpRequest.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

class StubEmailSender final : public restaurant::services::IEmailSender {
public:
    void sendVerificationEmail(const std::string&, const std::string&, const std::string&,
                               const std::string&) override {}
    void sendPasswordResetEmail(const std::string&, const std::string&, const std::string&,
                                const std::string&) override {}
    void sendEmployeeInviteEmail(const std::string& recipientEmail,
                                 const std::string& recipientName,
                                 const std::string& role,
                                 const std::string& inviteUrl,
                                 const std::string& rawToken) override {
        invites.push_back({recipientEmail, recipientName, role, inviteUrl, rawToken});
    }

    struct InviteMail {
        std::string email;
        std::string name;
        std::string role;
        std::string url;
        std::string token;
    };
    std::vector<InviteMail> invites;
};

class InMemoryEmployeeRepo final : public restaurant::repositories::IEmployeeRepository,
                                   public restaurant::repositories::ITenantRepository {
public:
    InMemoryEmployeeRepo() {
        // Seed Owner A on Restaurant 1 (max_employees = 3 for easy limit test)
        // and Owner B on Restaurant 2
        maxEmployees_[1] = 3;
        maxEmployees_[2] = 5;

        addSeedMember(1, 1, 10, "Owner A", "ownera@rest.com", "OWNER", "ACTIVE");
        addSeedMember(2, 2, 20, "Owner B", "ownerb@rest.com", "OWNER", "ACTIVE");
    }

    void addSeedMember(std::uint64_t memberId, std::uint64_t restId, std::uint64_t userId,
                       std::string name, std::string email, std::string role,
                       std::string status) {
        restaurant::models::EmployeeRecord rec;
        rec.memberId = memberId;
        rec.restaurantId = restId;
        rec.userId = userId;
        rec.name = std::move(name);
        rec.email = std::move(email);
        rec.role = std::move(role);
        rec.membershipStatus = std::move(status);
        rec.userStatus = "ACTIVE";
        members_[memberId] = rec;
        emailToUser_[rec.email] = userId;
        nextMemberId_ = std::max(nextMemberId_, memberId + 1);
        nextUserId_ = std::max(nextUserId_, userId + 1);
    }

    restaurant::repositories::TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> targetRestaurantId) override {
        using restaurant::repositories::TenantResolutionStatus;
        for (const auto& [mid, m] : members_) {
            if (m.userId != userId || m.membershipStatus == "REMOVED") {
                continue;
            }
            if (targetRestaurantId.has_value() && m.restaurantId != *targetRestaurantId) {
                continue;
            }
            if (m.membershipStatus != "ACTIVE") {
                return {TenantResolutionStatus::MembershipSuspended, std::nullopt};
            }
            restaurant::middleware::TenantContext ctx;
            ctx.userId = userId;
            ctx.email = m.email;
            ctx.restaurantId = m.restaurantId;
            ctx.memberId = m.memberId;
            ctx.role = m.role;
            ctx.membershipStatus = m.membershipStatus;
            ctx.restaurantStatus = "ACTIVE";
            if (m.role == "OWNER" || m.role == "MANAGER") {
                ctx.permissions = {
                    std::string(restaurant::rbac::Permissions::kEmployeesRead),
                    std::string(restaurant::rbac::Permissions::kEmployeesManage)};
            } else if (m.role == "WAITER") {
                ctx.permissions = {std::string(restaurant::rbac::Permissions::kOrdersCreate)};
            }
            return {TenantResolutionStatus::Resolved, std::move(ctx)};
        }
        return {TenantResolutionStatus::AccessDenied, std::nullopt};
    }

    std::optional<restaurant::models::RestaurantSummary> findRestaurantByContext(
        const restaurant::middleware::TenantContext&) override {
        return std::nullopt;
    }

    restaurant::repositories::InviteEmployeeRepoResult inviteOrCreateEmployee(
        const restaurant::middleware::TenantContext& ctx,
        const restaurant::models::InviteEmployeeInput& input) override {
        using restaurant::repositories::InviteEmployeeRepoStatus;
        std::uint32_t activeCount = 0;
        for (const auto& [mid, m] : members_) {
            if (m.restaurantId == ctx.restaurantId && m.membershipStatus != "REMOVED") {
                ++activeCount;
                if (m.email == input.normalizedEmail) {
                    return {InviteEmployeeRepoStatus::AlreadyMember, std::nullopt, false};
                }
            }
        }
        if (activeCount >= maxEmployees_[ctx.restaurantId]) {
            return {InviteEmployeeRepoStatus::PlanLimitReached, std::nullopt, false};
        }

        const std::uint64_t userId = nextUserId_++;
        const std::uint64_t memberId = nextMemberId_++;
        restaurant::models::EmployeeRecord rec;
        rec.memberId = memberId;
        rec.restaurantId = ctx.restaurantId;
        rec.userId = userId;
        rec.name = input.name;
        rec.email = input.normalizedEmail;
        rec.phone = input.phone;
        rec.role = input.role;
        rec.membershipStatus = input.hasInitialPassword ? "ACTIVE" : "INVITED";
        rec.userStatus = input.hasInitialPassword ? "ACTIVE" : "PENDING_VERIFICATION";
        members_[memberId] = rec;
        emailToUser_[rec.email] = userId;
        if (input.inviteTokenHash.has_value()) {
            inviteTokens_[*input.inviteTokenHash] = {userId, false};
        }
        return {InviteEmployeeRepoStatus::Created, rec, true};
    }

    std::vector<restaurant::models::EmployeeRecord> listEmployees(
        const restaurant::middleware::TenantContext& ctx) override {
        std::vector<restaurant::models::EmployeeRecord> out;
        for (const auto& [mid, m] : members_) {
            if (m.restaurantId == ctx.restaurantId && m.membershipStatus != "REMOVED") {
                out.push_back(m);
            }
        }
        return out;
    }

    std::optional<restaurant::models::EmployeeRecord> findEmployeeById(
        const restaurant::middleware::TenantContext& ctx,
        std::uint64_t memberId) override {
        const auto it = members_.find(memberId);
        if (it == members_.end() || it->second.restaurantId != ctx.restaurantId ||
            it->second.membershipStatus == "REMOVED") {
            return std::nullopt;
        }
        return it->second;
    }

    restaurant::repositories::EmployeeMutationResult updateEmployeeRole(
        const restaurant::middleware::TenantContext& ctx,
        std::uint64_t memberId,
        const std::string& newRole) override {
        using restaurant::repositories::EmployeeMutationStatus;
        const auto it = members_.find(memberId);
        if (it == members_.end() || it->second.restaurantId != ctx.restaurantId ||
            it->second.membershipStatus == "REMOVED") {
            return {EmployeeMutationStatus::NotFound, std::nullopt};
        }
        if (ctx.role != "OWNER" && (it->second.role == "OWNER" || newRole == "OWNER")) {
            return {EmployeeMutationStatus::CannotModifyOwner, std::nullopt};
        }
        if (it->second.role == "OWNER" && newRole != "OWNER") {
            std::uint32_t owners = 0;
            for (const auto& [id, m] : members_) {
                if (m.restaurantId == ctx.restaurantId && m.role == "OWNER" &&
                    m.membershipStatus == "ACTIVE") {
                    ++owners;
                }
            }
            if (owners <= 1) {
                return {EmployeeMutationStatus::LastOwnerProtected, std::nullopt};
            }
        }
        it->second.role = newRole;
        return {EmployeeMutationStatus::Updated, it->second};
    }

    restaurant::repositories::EmployeeMutationResult updateEmployeeStatus(
        const restaurant::middleware::TenantContext& ctx,
        std::uint64_t memberId,
        const std::string& newStatus) override {
        using restaurant::repositories::EmployeeMutationStatus;
        const auto it = members_.find(memberId);
        if (it == members_.end() || it->second.restaurantId != ctx.restaurantId ||
            it->second.membershipStatus == "REMOVED") {
            return {EmployeeMutationStatus::NotFound, std::nullopt};
        }
        if (memberId == ctx.memberId && newStatus != "ACTIVE") {
            return {EmployeeMutationStatus::CannotModifySelf, std::nullopt};
        }
        if (ctx.role != "OWNER" && it->second.role == "OWNER") {
            return {EmployeeMutationStatus::CannotModifyOwner, std::nullopt};
        }
        it->second.membershipStatus = newStatus;
        return {EmployeeMutationStatus::Updated, it->second};
    }

    restaurant::repositories::EmployeeMutationResult removeEmployee(
        const restaurant::middleware::TenantContext& ctx,
        std::uint64_t memberId) override {
        using restaurant::repositories::EmployeeMutationStatus;
        const auto it = members_.find(memberId);
        if (it == members_.end() || it->second.restaurantId != ctx.restaurantId ||
            it->second.membershipStatus == "REMOVED") {
            return {EmployeeMutationStatus::NotFound, std::nullopt};
        }
        if (memberId == ctx.memberId) {
            return {EmployeeMutationStatus::CannotModifySelf, std::nullopt};
        }
        if (ctx.role != "OWNER" && it->second.role == "OWNER") {
            return {EmployeeMutationStatus::CannotModifyOwner, std::nullopt};
        }
        it->second.membershipStatus = "REMOVED";
        return {EmployeeMutationStatus::Updated, std::nullopt};
    }

    restaurant::repositories::AcceptInviteRepoStatus acceptInvitation(
        const std::string& tokenHash,
        const std::string& /*newPasswordHash*/,
        const std::optional<std::string>& updatedName) override {
        const auto it = inviteTokens_.find(tokenHash);
        if (it == inviteTokens_.end() || it->second.second) {
            return restaurant::repositories::AcceptInviteRepoStatus::InvalidOrUsed;
        }
        it->second.second = true;
        const std::uint64_t uid = it->second.first;
        for (auto& [mid, m] : members_) {
            if (m.userId == uid && m.membershipStatus == "INVITED") {
                m.membershipStatus = "ACTIVE";
                m.userStatus = "ACTIVE";
                if (updatedName.has_value()) {
                    m.name = *updatedName;
                }
            }
        }
        return restaurant::repositories::AcceptInviteRepoStatus::Accepted;
    }

private:
    std::unordered_map<std::uint64_t, std::uint32_t> maxEmployees_;
    std::unordered_map<std::uint64_t, restaurant::models::EmployeeRecord> members_;
    std::unordered_map<std::string, std::uint64_t> emailToUser_;
    std::unordered_map<std::string, std::pair<std::uint64_t, bool>> inviteTokens_;
    std::uint64_t nextMemberId_{10};
    std::uint64_t nextUserId_{100};
};

drogon::HttpRequestPtr makeEmpReq(drogon::HttpMethod method,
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

TEST(EmployeeTest, InviteManagePlanLimitsRoleProtectionAndTenantIsolation) {
    auto repo = std::make_shared<InMemoryEmployeeRepo>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto emailSender = std::make_shared<StubEmailSender>();
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto tm = std::make_shared<restaurant::middleware::TenantMiddleware>(jwt, repo);
    auto svc = std::make_shared<restaurant::services::EmployeeService>(
        repo, hasher, emailSender, "http://localhost:5173");

    restaurant::controllers::EmployeeController::setDependencies(tm, svc);
    restaurant::controllers::EmployeeController ctrl;

    const std::string ownerATok = jwt->generateAccessToken(10, "ownera@rest.com");

    // 1. Invite Manager directly with password (member #2 of 3)
    drogon::HttpResponsePtr invMgr;
    ctrl.invite(
        makeEmpReq(drogon::Post, ownerATok,
                   R"({"name":"Ravi Manager","email":"ravi@rest.com","role":"MANAGER","password":"Password123"})"),
        [&invMgr](const drogon::HttpResponsePtr& r) { invMgr = r; });
    ASSERT_NE(invMgr, nullptr);
    EXPECT_EQ(invMgr->statusCode(), drogon::k201Created);
    const auto mgrMemberId = (*invMgr->jsonObject())["employee"]["memberId"].asUInt64();
    const auto mgrUserId = (*invMgr->jsonObject())["employee"]["userId"].asUInt64();

    // 2. Invite Chef via email invite token (member #3 of 3)
    drogon::HttpResponsePtr invChef;
    ctrl.invite(
        makeEmpReq(drogon::Post, ownerATok,
                   R"({"name":"Chef Priya","email":"priya@rest.com","role":"CHEF"})"),
        [&invChef](const drogon::HttpResponsePtr& r) { invChef = r; });
    ASSERT_NE(invChef, nullptr);
    EXPECT_EQ(invChef->statusCode(), drogon::k201Created);
    EXPECT_EQ((*invChef->jsonObject())["employee"]["status"].asString(), "INVITED");
    ASSERT_EQ(emailSender->invites.size(), 1U);

    // Accept invite token -> activates Chef
    drogon::HttpResponsePtr accResp;
    ctrl.acceptInvite(
        makeEmpReq(drogon::Post, "",
                   std::string(R"({"token":")") + emailSender->invites.front().token +
                       R"(","password":"ChefPass123"})"),
        [&accResp](const drogon::HttpResponsePtr& r) { accResp = r; });
    ASSERT_NE(accResp, nullptr);
    EXPECT_EQ(accResp->statusCode(), drogon::k200OK);

    // 3. Plan limit reached (max_employees = 3: Owner + Manager + Chef) -> 4th fails 403
    drogon::HttpResponsePtr limitResp;
    ctrl.invite(
        makeEmpReq(drogon::Post, ownerATok,
                   R"({"name":"Extra Waiter","email":"extra@rest.com","role":"WAITER"})"),
        [&limitResp](const drogon::HttpResponsePtr& r) { limitResp = r; });
    ASSERT_NE(limitResp, nullptr);
    EXPECT_EQ(limitResp->statusCode(), drogon::k403Forbidden);
    EXPECT_EQ((*limitResp->jsonObject())["error"]["code"].asString(), "PLAN_LIMIT_EXCEEDED");

    // 4. Manager cannot invite OWNER or demote OWNER
    const std::string mgrTok = jwt->generateAccessToken(mgrUserId, "ravi@rest.com");
    drogon::HttpResponsePtr mgrEsc;
    ctrl.invite(
        makeEmpReq(drogon::Post, mgrTok,
                   R"({"name":"Fake Owner","email":"fake@rest.com","role":"OWNER"})"),
        [&mgrEsc](const drogon::HttpResponsePtr& r) { mgrEsc = r; });
    ASSERT_NE(mgrEsc, nullptr);
    EXPECT_EQ(mgrEsc->statusCode(), drogon::k403Forbidden);

    drogon::HttpResponsePtr mgrDemoteOwner;
    ctrl.updateRole(
        makeEmpReq(drogon::Patch, mgrTok, R"({"role":"WAITER"})"),
        [&mgrDemoteOwner](const drogon::HttpResponsePtr& r) { mgrDemoteOwner = r; }, "1");
    ASSERT_NE(mgrDemoteOwner, nullptr);
    EXPECT_EQ(mgrDemoteOwner->statusCode(), drogon::k403Forbidden);

    // 5. Cross-tenant lookup blocked (Owner A cannot read member #2 belonging to Restaurant B)
    drogon::HttpResponsePtr crossGet;
    ctrl.getById(makeEmpReq(drogon::Get, ownerATok),
                 [&crossGet](const drogon::HttpResponsePtr& r) { crossGet = r; }, "2");
    ASSERT_NE(crossGet, nullptr);
    EXPECT_EQ(crossGet->statusCode(), drogon::k404NotFound);

    // 6. Last active OWNER cannot be removed
    drogon::HttpResponsePtr remLastOwner;
    ctrl.remove(makeEmpReq(drogon::Delete, ownerATok),
                [&remLastOwner](const drogon::HttpResponsePtr& r) { remLastOwner = r; }, "1");
    ASSERT_NE(remLastOwner, nullptr);
    EXPECT_EQ(remLastOwner->statusCode(), drogon::k403Forbidden);

    // 7. Suspend & remove Manager, then Waiter slot opens cleanly
    drogon::HttpResponsePtr suspMgr;
    ctrl.updateStatus(
        makeEmpReq(drogon::Patch, ownerATok, R"({"status":"SUSPENDED"})"),
        [&suspMgr](const drogon::HttpResponsePtr& r) { suspMgr = r; },
        std::to_string(mgrMemberId));
    ASSERT_NE(suspMgr, nullptr);
    EXPECT_EQ(suspMgr->statusCode(), drogon::k200OK);
    EXPECT_EQ((*suspMgr->jsonObject())["employee"]["status"].asString(), "SUSPENDED");

    drogon::HttpResponsePtr remMgr;
    ctrl.remove(
        makeEmpReq(drogon::Delete, ownerATok),
        [&remMgr](const drogon::HttpResponsePtr& r) { remMgr = r; },
        std::to_string(mgrMemberId));
    ASSERT_NE(remMgr, nullptr);
    EXPECT_EQ(remMgr->statusCode(), drogon::k200OK);

    drogon::HttpResponsePtr nowAllowed;
    ctrl.invite(
        makeEmpReq(drogon::Post, ownerATok,
                   R"({"name":"Waiter Slot","email":"waiter@rest.com","role":"WAITER","password":"Password123"})"),
        [&nowAllowed](const drogon::HttpResponsePtr& r) { nowAllowed = r; });
    ASSERT_NE(nowAllowed, nullptr);
    EXPECT_EQ(nowAllowed->statusCode(), drogon::k201Created);
}

}  // namespace
