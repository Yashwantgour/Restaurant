#include "repositories/AuthRepository.h"

#include <drogon/orm/Exception.h>

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::repositories {

namespace {

bool isDuplicateKeyException(const drogon::orm::DrogonDbException& ex) {
    if (const auto* sqlErr = dynamic_cast<const drogon::orm::SqlError*>(&ex.base())) {
        if (sqlErr->errcode() == 1062) {
            return true;
        }
    }
    std::string msg = ex.base().what();
    std::transform(msg.begin(), msg.end(), msg.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return msg.find("duplicate entry") != std::string::npos;
}

models::User mapUserRow(const drogon::orm::Row& row) {
    models::User user;
    user.userId = row["user_id"].as<std::uint64_t>();
    user.name = row["name"].as<std::string>();
    user.email = row["email"].as<std::string>();
    if (!row["phone"].isNull()) {
        user.phone = row["phone"].as<std::string>();
    }
    user.passwordHash = row["password_hash"].as<std::string>();
    if (!row["email_verified_at"].isNull()) {
        user.emailVerifiedAt = row["email_verified_at"].as<std::string>();
    }
    user.status = models::parseUserStatus(row["status"].as<std::string>());
    user.createdAt = row["created_at"].as<std::string>();
    user.updatedAt = row["updated_at"].as<std::string>();
    return user;
}

}  // namespace

MySqlAuthRepository::MySqlAuthRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlAuthRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlAuthRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

CreateUserResult MySqlAuthRepository::createUserWithVerificationToken(
    const std::string& name,
    const std::string& normalizedEmail,
    const std::optional<std::string>& phone,
    const std::string& passwordHash,
    const std::string& verificationTokenHash,
    std::uint32_t verificationTtlMinutes) {
    auto tx = db()->newTransaction();
    try {
        drogon::orm::Result userRes(nullptr);
        if (phone.has_value() && !phone->empty()) {
            userRes = tx->execSqlSync(
                "INSERT INTO users (name, email, phone, password_hash, status) "
                "VALUES (?, ?, ?, ?, 'PENDING_VERIFICATION')",
                name, normalizedEmail, *phone, passwordHash);
        } else {
            userRes = tx->execSqlSync(
                "INSERT INTO users (name, email, phone, password_hash, status) "
                "VALUES (?, ?, NULL, ?, 'PENDING_VERIFICATION')",
                name, normalizedEmail, passwordHash);
        }

        const std::uint64_t userId = userRes.insertId();
        tx->execSqlSync(
            "INSERT INTO email_verification_tokens (user_id, token_hash, expires_at) "
            "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? MINUTE))",
            userId, verificationTokenHash, static_cast<std::int64_t>(verificationTtlMinutes));

        CreateUserResult out;
        out.status = CreateUserResultStatus::Created;
        out.userId = userId;
        return out;
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx->rollback();
        if (isDuplicateKeyException(ex)) {
            CreateUserResult out;
            out.status = CreateUserResultStatus::DuplicateEmail;
            return out;
        }
        throw;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

VerifyEmailStatus MySqlAuthRepository::verifyEmailWithToken(const std::string& tokenHash) {
    auto tx = db()->newTransaction();
    try {
        const auto rows = tx->execSqlSync(
            "SELECT token_id, user_id, used_at IS NOT NULL AS is_used, "
            "(expires_at <= UTC_TIMESTAMP(3)) AS is_expired "
            "FROM email_verification_tokens WHERE token_hash = ? FOR UPDATE",
            tokenHash);

        if (rows.empty()) {
            tx->rollback();
            return VerifyEmailStatus::InvalidOrUsed;
        }

        const auto& row = rows[0];
        if (row["is_used"].as<int>() != 0) {
            tx->rollback();
            return VerifyEmailStatus::InvalidOrUsed;
        }
        if (row["is_expired"].as<int>() != 0) {
            tx->rollback();
            return VerifyEmailStatus::Expired;
        }

        const auto tokenId = row["token_id"].as<std::uint64_t>();
        const auto userId = row["user_id"].as<std::uint64_t>();

        const auto updToken = tx->execSqlSync(
            "UPDATE email_verification_tokens SET used_at = UTC_TIMESTAMP(3) "
            "WHERE token_id = ? AND used_at IS NULL",
            tokenId);
        if (updToken.affectedRows() != 1) {
            tx->rollback();
            return VerifyEmailStatus::InvalidOrUsed;
        }

        tx->execSqlSync(
            "UPDATE users "
            "SET status = CASE WHEN status = 'PENDING_VERIFICATION' THEN 'ACTIVE' ELSE status END, "
            "    email_verified_at = COALESCE(email_verified_at, UTC_TIMESTAMP(3)) "
            "WHERE user_id = ?",
            userId);

        return VerifyEmailStatus::Verified;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

std::optional<models::User> MySqlAuthRepository::findUserByEmail(
    const std::string& normalizedEmail) {
    const auto rows = db()->execSqlSync(
        "SELECT user_id, name, email, phone, password_hash, "
        "DATE_FORMAT(email_verified_at, '%Y-%m-%dT%H:%i:%sZ') AS email_verified_at, "
        "status, DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM users WHERE email = ? LIMIT 1",
        normalizedEmail);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapUserRow(rows[0]);
}

std::optional<models::User> MySqlAuthRepository::findUserById(std::uint64_t userId) {
    const auto rows = db()->execSqlSync(
        "SELECT user_id, name, email, phone, password_hash, "
        "DATE_FORMAT(email_verified_at, '%Y-%m-%dT%H:%i:%sZ') AS email_verified_at, "
        "status, DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM users WHERE user_id = ? LIMIT 1",
        userId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapUserRow(rows[0]);
}

std::vector<models::UserMembershipSummary> MySqlAuthRepository::listUserMemberships(
    std::uint64_t userId) {
    const auto rows = db()->execSqlSync(
        "SELECT rm.member_id, rm.restaurant_id, r.restaurant_name, r.slug, rm.role, rm.status "
        "FROM restaurant_members rm "
        "INNER JOIN restaurants r ON r.restaurant_id = rm.restaurant_id "
        "WHERE rm.user_id = ? AND rm.status <> 'REMOVED' "
        "ORDER BY rm.created_at ASC",
        userId);

    std::vector<models::UserMembershipSummary> out;
    out.reserve(rows.size());
    for (const auto& row : rows) {
        models::UserMembershipSummary item;
        item.memberId = row["member_id"].as<std::uint64_t>();
        item.restaurantId = row["restaurant_id"].as<std::uint64_t>();
        item.restaurantName = row["restaurant_name"].as<std::string>();
        item.restaurantSlug = row["slug"].as<std::string>();
        item.role = row["role"].as<std::string>();
        item.status = row["status"].as<std::string>();
        out.push_back(std::move(item));
    }
    return out;
}

void MySqlAuthRepository::storeRefreshToken(std::uint64_t userId,
                                            const std::string& tokenHash,
                                            std::uint32_t ttlDays) {
    db()->execSqlSync(
        "INSERT INTO refresh_tokens (user_id, token_hash, expires_at) "
        "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? DAY))",
        userId, tokenHash, static_cast<std::int64_t>(ttlDays));
}

RefreshRotationResult MySqlAuthRepository::rotateRefreshToken(
    const std::string& oldTokenHash,
    const std::string& newTokenHash,
    std::uint32_t ttlDays) {
    auto tx = db()->newTransaction();
    try {
        const auto rows = tx->execSqlSync(
            "SELECT token_id, user_id, revoked_at IS NOT NULL AS is_revoked, "
            "(expires_at <= UTC_TIMESTAMP(3)) AS is_expired "
            "FROM refresh_tokens WHERE token_hash = ? FOR UPDATE",
            oldTokenHash);

        if (rows.empty()) {
            tx->rollback();
            return {RefreshRotationStatus::Invalid, std::nullopt};
        }

        const auto& row = rows[0];
        const auto tokenId = row["token_id"].as<std::uint64_t>();
        const auto userId = row["user_id"].as<std::uint64_t>();

        if (row["is_revoked"].as<int>() != 0) {
            // Replay of a rotated/revoked token: revoke all active sessions for this user.
            tx->execSqlSync(
                "UPDATE refresh_tokens SET revoked_at = UTC_TIMESTAMP(3) "
                "WHERE user_id = ? AND revoked_at IS NULL",
                userId);
            return {RefreshRotationStatus::Reused, std::nullopt};
        }

        if (row["is_expired"].as<int>() != 0) {
            tx->rollback();
            return {RefreshRotationStatus::Expired, std::nullopt};
        }

        const auto userRows = tx->execSqlSync(
            "SELECT user_id, name, email, phone, password_hash, "
            "DATE_FORMAT(email_verified_at, '%Y-%m-%dT%H:%i:%sZ') AS email_verified_at, "
            "status, DATE_FORMAT(created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
            "DATE_FORMAT(updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
            "FROM users WHERE user_id = ? LIMIT 1",
            userId);
        if (userRows.empty()) {
            tx->rollback();
            return {RefreshRotationStatus::Invalid, std::nullopt};
        }

        const auto user = mapUserRow(userRows[0]);
        if (user.status != models::UserStatus::Active) {
            tx->rollback();
            return {RefreshRotationStatus::UserInactive, std::nullopt};
        }

        const auto revokeRes = tx->execSqlSync(
            "UPDATE refresh_tokens SET revoked_at = UTC_TIMESTAMP(3) "
            "WHERE token_id = ? AND revoked_at IS NULL",
            tokenId);
        if (revokeRes.affectedRows() != 1) {
            tx->rollback();
            return {RefreshRotationStatus::Reused, std::nullopt};
        }

        tx->execSqlSync(
            "INSERT INTO refresh_tokens (user_id, token_hash, expires_at) "
            "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? DAY))",
            userId, newTokenHash, static_cast<std::int64_t>(ttlDays));

        return {RefreshRotationStatus::Rotated, user};
    } catch (...) {
        tx->rollback();
        throw;
    }
}

bool MySqlAuthRepository::revokeRefreshToken(const std::string& tokenHash) {
    const auto res = db()->execSqlSync(
        "UPDATE refresh_tokens SET revoked_at = UTC_TIMESTAMP(3) "
        "WHERE token_hash = ? AND revoked_at IS NULL",
        tokenHash);
    return res.affectedRows() > 0;
}

void MySqlAuthRepository::createPasswordResetToken(std::uint64_t userId,
                                                   const std::string& tokenHash,
                                                   std::uint32_t ttlMinutes) {
    db()->execSqlSync(
        "INSERT INTO password_reset_tokens (user_id, token_hash, expires_at) "
        "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? MINUTE))",
        userId, tokenHash, static_cast<std::int64_t>(ttlMinutes));
}

PasswordResetStatus MySqlAuthRepository::resetPasswordWithToken(
    const std::string& tokenHash,
    const std::string& newPasswordHash) {
    auto tx = db()->newTransaction();
    try {
        const auto rows = tx->execSqlSync(
            "SELECT token_id, user_id, used_at IS NOT NULL AS is_used, "
            "(expires_at <= UTC_TIMESTAMP(3)) AS is_expired "
            "FROM password_reset_tokens WHERE token_hash = ? FOR UPDATE",
            tokenHash);

        if (rows.empty()) {
            tx->rollback();
            return PasswordResetStatus::InvalidOrUsed;
        }

        const auto& row = rows[0];
        if (row["is_used"].as<int>() != 0) {
            tx->rollback();
            return PasswordResetStatus::InvalidOrUsed;
        }
        if (row["is_expired"].as<int>() != 0) {
            tx->rollback();
            return PasswordResetStatus::Expired;
        }

        const auto tokenId = row["token_id"].as<std::uint64_t>();
        const auto userId = row["user_id"].as<std::uint64_t>();

        const auto updToken = tx->execSqlSync(
            "UPDATE password_reset_tokens SET used_at = UTC_TIMESTAMP(3) "
            "WHERE token_id = ? AND used_at IS NULL",
            tokenId);
        if (updToken.affectedRows() != 1) {
            tx->rollback();
            return PasswordResetStatus::InvalidOrUsed;
        }

        tx->execSqlSync(
            "UPDATE users SET password_hash = ? WHERE user_id = ?",
            newPasswordHash, userId);

        tx->execSqlSync(
            "UPDATE refresh_tokens SET revoked_at = UTC_TIMESTAMP(3) "
            "WHERE user_id = ? AND revoked_at IS NULL",
            userId);

        return PasswordResetStatus::Reset;
    } catch (...) {
        tx->rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
