#include "repositories/EmployeeRepository.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::repositories {

namespace {

models::EmployeeRecord mapEmployeeRow(const drogon::orm::Row& row) {
    models::EmployeeRecord emp;
    emp.memberId = row["member_id"].as<std::uint64_t>();
    emp.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    emp.userId = row["user_id"].as<std::uint64_t>();
    emp.name = row["name"].as<std::string>();
    emp.email = row["email"].as<std::string>();
    if (!row["phone"].isNull()) {
        emp.phone = row["phone"].as<std::string>();
    }
    emp.role = row["role"].as<std::string>();
    emp.membershipStatus = row["membership_status"].as<std::string>();
    emp.userStatus = row["user_status"].as<std::string>();
    emp.createdAt = row["created_at"].as<std::string>();
    emp.updatedAt = row["updated_at"].as<std::string>();
    return emp;
}

std::optional<models::EmployeeRecord> fetchEmployeeById(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t memberId) {
    const auto rows = client->execSqlSync(
        "SELECT rm.member_id, rm.restaurant_id, rm.user_id, u.name, u.email, u.phone, "
        "rm.role, rm.status AS membership_status, u.status AS user_status, "
        "DATE_FORMAT(rm.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(rm.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM restaurant_members rm "
        "INNER JOIN users u ON u.user_id = rm.user_id "
        "WHERE rm.restaurant_id = ? AND rm.member_id = ? AND rm.status <> 'REMOVED' "
        "LIMIT 1",
        restaurantId, memberId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapEmployeeRow(rows[0]);
}

std::uint32_t loadPlanMaxEmployees(const drogon::orm::DbClientPtr& tx,
                                     std::uint64_t restaurantId) {
    const auto rows = tx->execSqlSync(
        "SELECT COALESCE(p.max_employees, 5) AS max_employees "
        "FROM subscriptions s "
        "INNER JOIN plans p ON p.plan_id = s.plan_id "
        "WHERE s.restaurant_id = ? AND s.is_current = 1 "
        "AND (s.end_date IS NULL OR s.end_date > UTC_TIMESTAMP(3)) "
        "LIMIT 1",
        restaurantId);
    if (rows.empty()) {
        return 5U;
    }
    return rows[0]["max_employees"].as<std::uint32_t>();
}

std::uint32_t countActiveNonRemovedMembersLocked(const drogon::orm::DbClientPtr& tx,
                                                 std::uint64_t restaurantId) {
    // Lock member rows for this restaurant inside the transaction to prevent concurrent plan-limit bypass.
    const auto lockRows = tx->execSqlSync(
        "SELECT member_id, status FROM restaurant_members "
        "WHERE restaurant_id = ? FOR UPDATE",
        restaurantId);
    std::uint32_t count = 0;
    for (const auto& r : lockRows) {
        if (r["status"].as<std::string>() != "REMOVED") {
            ++count;
        }
    }
    return count;
}

std::uint32_t countActiveOwners(const drogon::orm::DbClientPtr& tx,
                                std::uint64_t restaurantId) {
    const auto rows = tx->execSqlSync(
        "SELECT COUNT(*) AS cnt FROM restaurant_members "
        "WHERE restaurant_id = ? AND role = 'OWNER' AND status = 'ACTIVE'",
        restaurantId);
    return rows.empty() ? 0U : rows[0]["cnt"].as<std::uint32_t>();
}

}  // namespace

MySqlEmployeeRepository::MySqlEmployeeRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument(
            "MySqlEmployeeRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlEmployeeRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

InviteEmployeeRepoResult MySqlEmployeeRepository::inviteOrCreateEmployee(
    const middleware::TenantContext& ctx,
    const models::InviteEmployeeInput& input) {
    TransactionScope tx(db());
    try {
        const std::uint32_t maxEmployees = loadPlanMaxEmployees(tx.tx(), ctx.restaurantId);
        const std::uint32_t currentMembers =
            countActiveNonRemovedMembersLocked(tx.tx(), ctx.restaurantId);

        const auto existingUserRows = tx->execSqlSync(
            "SELECT user_id, status FROM users WHERE email = ? LIMIT 1 FOR UPDATE",
            input.normalizedEmail);

        std::uint64_t targetUserId = 0;
        bool newUserCreated = false;
        std::string targetMemberStatus = input.hasInitialPassword ? "ACTIVE" : "INVITED";

        if (existingUserRows.empty()) {
            if (currentMembers >= maxEmployees) {
                tx.rollback();
                return {InviteEmployeeRepoStatus::PlanLimitReached, std::nullopt, false};
            }

            const std::string userStatus =
                input.hasInitialPassword ? "ACTIVE" : "PENDING_VERIFICATION";
            const std::string phoneVal = input.phone.value_or("");

            drogon::orm::Result uRes(nullptr);
            if (input.hasInitialPassword) {
                uRes = tx->execSqlSync(
                    "INSERT INTO users (name, email, phone, password_hash, email_verified_at, status) "
                    "VALUES (?, ?, NULLIF(?, ''), ?, UTC_TIMESTAMP(3), ?)",
                    input.name, input.normalizedEmail, phoneVal, input.passwordHash, userStatus);
            } else {
                uRes = tx->execSqlSync(
                    "INSERT INTO users (name, email, phone, password_hash, status) "
                    "VALUES (?, ?, NULLIF(?, ''), ?, ?)",
                    input.name, input.normalizedEmail, phoneVal, input.passwordHash, userStatus);
            }
            targetUserId = uRes.insertId();
            newUserCreated = true;

            if (!input.hasInitialPassword && input.inviteTokenHash.has_value()) {
                tx->execSqlSync(
                    "INSERT INTO email_verification_tokens (user_id, token_hash, expires_at) "
                    "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? MINUTE))",
                    targetUserId, *input.inviteTokenHash,
                    static_cast<std::int64_t>(input.inviteTtlMinutes));
            }
        } else {
            targetUserId = existingUserRows[0]["user_id"].as<std::uint64_t>();
            const std::string uStatus = existingUserRows[0]["status"].as<std::string>();
            targetMemberStatus = (uStatus == "ACTIVE") ? "ACTIVE" : "INVITED";

            const auto memberRows = tx->execSqlSync(
                "SELECT member_id, status FROM restaurant_members "
                "WHERE restaurant_id = ? AND user_id = ? LIMIT 1",
                ctx.restaurantId, targetUserId);
            if (!memberRows.empty()) {
                const std::string prevStatus = memberRows[0]["status"].as<std::string>();
                if (prevStatus != "REMOVED") {
                    tx.rollback();
                    return {InviteEmployeeRepoStatus::AlreadyMember, std::nullopt, false};
                }
                if (currentMembers >= maxEmployees) {
                    tx.rollback();
                    return {InviteEmployeeRepoStatus::PlanLimitReached, std::nullopt, false};
                }
                const std::uint64_t existingMemberId =
                    memberRows[0]["member_id"].as<std::uint64_t>();
                tx->execSqlSync(
                    "UPDATE restaurant_members "
                    "SET role = ?, status = ?, invited_by_user_id = ? "
                    "WHERE restaurant_id = ? AND member_id = ?",
                    input.role, targetMemberStatus, ctx.userId,
                    ctx.restaurantId, existingMemberId);

                tx->execSqlSync(
                    "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
                    "VALUES (?, ?, 'EMPLOYEE_INVITED', 'restaurant_member', ?, JSON_OBJECT('role', ?))",
                    ctx.restaurantId, ctx.userId, std::to_string(existingMemberId), input.role);

                auto rec = fetchEmployeeById(tx.tx(), ctx.restaurantId, existingMemberId);
                tx.commit();
                return {InviteEmployeeRepoStatus::Created, std::move(rec), false};
            }

            if (currentMembers >= maxEmployees) {
                tx.rollback();
                return {InviteEmployeeRepoStatus::PlanLimitReached, std::nullopt, false};
            }
        }

        const auto mRes = tx->execSqlSync(
            "INSERT INTO restaurant_members (restaurant_id, user_id, role, status, invited_by_user_id) "
            "VALUES (?, ?, ?, ?, ?)",
            ctx.restaurantId, targetUserId, input.role, targetMemberStatus, ctx.userId);
        const std::uint64_t memberId = mRes.insertId();

        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, 'EMPLOYEE_INVITED', 'restaurant_member', ?, JSON_OBJECT('role', ?, 'status', ?))",
            ctx.restaurantId, ctx.userId, std::to_string(memberId),
            input.role, targetMemberStatus);

        auto rec = fetchEmployeeById(tx.tx(), ctx.restaurantId, memberId);
        tx.commit();
        return {InviteEmployeeRepoStatus::Created, std::move(rec), newUserCreated};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

std::vector<models::EmployeeRecord> MySqlEmployeeRepository::listEmployees(
    const middleware::TenantContext& ctx) {
    const auto rows = db()->execSqlSync(
        "SELECT rm.member_id, rm.restaurant_id, rm.user_id, u.name, u.email, u.phone, "
        "rm.role, rm.status AS membership_status, u.status AS user_status, "
        "DATE_FORMAT(rm.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(rm.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM restaurant_members rm "
        "INNER JOIN users u ON u.user_id = rm.user_id "
        "WHERE rm.restaurant_id = ? AND rm.status <> 'REMOVED' "
        "ORDER BY rm.created_at ASC, rm.member_id ASC",
        ctx.restaurantId);

    std::vector<models::EmployeeRecord> out;
    out.reserve(rows.size());
    for (const auto& row : rows) {
        out.push_back(mapEmployeeRow(row));
    }
    return out;
}

std::optional<models::EmployeeRecord> MySqlEmployeeRepository::findEmployeeById(
    const middleware::TenantContext& ctx,
    std::uint64_t memberId) {
    return fetchEmployeeById(db(), ctx.restaurantId, memberId);
}

EmployeeMutationResult MySqlEmployeeRepository::updateEmployeeRole(
    const middleware::TenantContext& ctx,
    std::uint64_t memberId,
    const std::string& newRole) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT member_id, user_id, role, status FROM restaurant_members "
            "WHERE restaurant_id = ? AND member_id = ? AND status <> 'REMOVED' "
            "LIMIT 1 FOR UPDATE",
            ctx.restaurantId, memberId);
        if (rows.empty()) {
            tx.rollback();
            return {EmployeeMutationStatus::NotFound, std::nullopt};
        }

        const std::string currentRole = rows[0]["role"].as<std::string>();
        const std::string currentStatus = rows[0]["status"].as<std::string>();

        if (ctx.role != "OWNER" && (currentRole == "OWNER" || newRole == "OWNER")) {
            tx.rollback();
            return {EmployeeMutationStatus::CannotModifyOwner, std::nullopt};
        }

        if (currentRole == "OWNER" && newRole != "OWNER" && currentStatus == "ACTIVE" &&
            countActiveOwners(tx.tx(), ctx.restaurantId) <= 1) {
            tx.rollback();
            return {EmployeeMutationStatus::LastOwnerProtected, std::nullopt};
        }

        tx->execSqlSync(
            "UPDATE restaurant_members SET role = ? WHERE restaurant_id = ? AND member_id = ?",
            newRole, ctx.restaurantId, memberId);

        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, 'EMPLOYEE_ROLE_UPDATED', 'restaurant_member', ?, JSON_OBJECT('oldRole', ?, 'newRole', ?))",
            ctx.restaurantId, ctx.userId, std::to_string(memberId), currentRole, newRole);

        auto rec = fetchEmployeeById(tx.tx(), ctx.restaurantId, memberId);
        tx.commit();
        return {EmployeeMutationStatus::Updated, std::move(rec)};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

EmployeeMutationResult MySqlEmployeeRepository::updateEmployeeStatus(
    const middleware::TenantContext& ctx,
    std::uint64_t memberId,
    const std::string& newStatus) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT member_id, user_id, role, status FROM restaurant_members "
            "WHERE restaurant_id = ? AND member_id = ? AND status <> 'REMOVED' "
            "LIMIT 1 FOR UPDATE",
            ctx.restaurantId, memberId);
        if (rows.empty()) {
            tx.rollback();
            return {EmployeeMutationStatus::NotFound, std::nullopt};
        }

        const auto targetUserId = rows[0]["user_id"].as<std::uint64_t>();
        const std::string currentRole = rows[0]["role"].as<std::string>();
        const std::string currentStatus = rows[0]["status"].as<std::string>();

        if (memberId == ctx.memberId && newStatus != "ACTIVE") {
            tx.rollback();
            return {EmployeeMutationStatus::CannotModifySelf, std::nullopt};
        }
        if (ctx.role != "OWNER" && currentRole == "OWNER") {
            tx.rollback();
            return {EmployeeMutationStatus::CannotModifyOwner, std::nullopt};
        }
        if (currentRole == "OWNER" && currentStatus == "ACTIVE" && newStatus != "ACTIVE" &&
            countActiveOwners(tx.tx(), ctx.restaurantId) <= 1) {
            tx.rollback();
            return {EmployeeMutationStatus::LastOwnerProtected, std::nullopt};
        }

        tx->execSqlSync(
            "UPDATE restaurant_members SET status = ? WHERE restaurant_id = ? AND member_id = ?",
            newStatus, ctx.restaurantId, memberId);

        if (newStatus == "SUSPENDED") {
            tx->execSqlSync(
                "UPDATE refresh_tokens SET revoked_at = UTC_TIMESTAMP(3) "
                "WHERE user_id = ? AND revoked_at IS NULL",
                targetUserId);
        }

        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, 'EMPLOYEE_STATUS_UPDATED', 'restaurant_member', ?, JSON_OBJECT('oldStatus', ?, 'newStatus', ?))",
            ctx.restaurantId, ctx.userId, std::to_string(memberId), currentStatus, newStatus);

        auto rec = fetchEmployeeById(tx.tx(), ctx.restaurantId, memberId);
        tx.commit();
        return {EmployeeMutationStatus::Updated, std::move(rec)};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

EmployeeMutationResult MySqlEmployeeRepository::removeEmployee(
    const middleware::TenantContext& ctx,
    std::uint64_t memberId) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT member_id, user_id, role, status FROM restaurant_members "
            "WHERE restaurant_id = ? AND member_id = ? AND status <> 'REMOVED' "
            "LIMIT 1 FOR UPDATE",
            ctx.restaurantId, memberId);
        if (rows.empty()) {
            tx.rollback();
            return {EmployeeMutationStatus::NotFound, std::nullopt};
        }

        const std::string currentRole = rows[0]["role"].as<std::string>();
        const std::string currentStatus = rows[0]["status"].as<std::string>();

        if (memberId == ctx.memberId) {
            tx.rollback();
            return {EmployeeMutationStatus::CannotModifySelf, std::nullopt};
        }
        if (ctx.role != "OWNER" && currentRole == "OWNER") {
            tx.rollback();
            return {EmployeeMutationStatus::CannotModifyOwner, std::nullopt};
        }
        if (currentRole == "OWNER" && currentStatus == "ACTIVE" &&
            countActiveOwners(tx.tx(), ctx.restaurantId) <= 1) {
            tx.rollback();
            return {EmployeeMutationStatus::LastOwnerProtected, std::nullopt};
        }

        tx->execSqlSync(
            "UPDATE restaurant_members SET status = 'REMOVED' "
            "WHERE restaurant_id = ? AND member_id = ?",
            ctx.restaurantId, memberId);

        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, 'EMPLOYEE_REMOVED', 'restaurant_member', ?, JSON_OBJECT('previousRole', ?))",
            ctx.restaurantId, ctx.userId, std::to_string(memberId), currentRole);

        tx.commit();
        return {EmployeeMutationStatus::Updated, std::nullopt};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

AcceptInviteRepoStatus MySqlEmployeeRepository::acceptInvitation(
    const std::string& tokenHash,
    const std::string& newPasswordHash,
    const std::optional<std::string>& updatedName) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT token_id, user_id, used_at IS NOT NULL AS is_used, "
            "(expires_at <= UTC_TIMESTAMP(3)) AS is_expired "
            "FROM email_verification_tokens WHERE token_hash = ? FOR UPDATE",
            tokenHash);
        if (rows.empty()) {
            tx.rollback();
            return AcceptInviteRepoStatus::InvalidOrUsed;
        }
        const auto& row = rows[0];
        if (row["is_used"].as<int>() != 0) {
            tx.rollback();
            return AcceptInviteRepoStatus::InvalidOrUsed;
        }
        if (row["is_expired"].as<int>() != 0) {
            tx.rollback();
            return AcceptInviteRepoStatus::Expired;
        }

        const auto tokenId = row["token_id"].as<std::uint64_t>();
        const auto userId = row["user_id"].as<std::uint64_t>();

        const auto updTok = tx->execSqlSync(
            "UPDATE email_verification_tokens SET used_at = UTC_TIMESTAMP(3) "
            "WHERE token_id = ? AND used_at IS NULL",
            tokenId);
        if (updTok.affectedRows() != 1) {
            tx.rollback();
            return AcceptInviteRepoStatus::InvalidOrUsed;
        }

        if (updatedName.has_value() && !updatedName->empty()) {
            tx->execSqlSync(
                "UPDATE users SET name = ?, password_hash = ?, status = 'ACTIVE', "
                "email_verified_at = COALESCE(email_verified_at, UTC_TIMESTAMP(3)) "
                "WHERE user_id = ?",
                *updatedName, newPasswordHash, userId);
        } else {
            tx->execSqlSync(
                "UPDATE users SET password_hash = ?, status = 'ACTIVE', "
                "email_verified_at = COALESCE(email_verified_at, UTC_TIMESTAMP(3)) "
                "WHERE user_id = ?",
                newPasswordHash, userId);
        }

        tx->execSqlSync(
            "UPDATE restaurant_members SET status = 'ACTIVE' "
            "WHERE user_id = ? AND status = 'INVITED'",
            userId);

        tx.commit();
        return AcceptInviteRepoStatus::Accepted;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
