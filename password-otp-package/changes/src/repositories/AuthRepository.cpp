#include "repositories/AuthRepository.h"

#include "utils/Crypto.h"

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
    TransactionScope tx(db());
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

        tx.commit();
        CreateUserResult out;
        out.status = CreateUserResultStatus::Created;
        out.userId = userId;
        return out;
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx.rollback();
        if (isDuplicateKeyException(ex)) {
            CreateUserResult out;
            out.status = CreateUserResultStatus::DuplicateEmail;
            return out;
        }
        throw;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

ProvisionOwnerResult MySqlAuthRepository::provisionOwnerTenant(
    const ProvisionOwnerInput& input) {
    TransactionScope tx(db());
    try {
        const auto planRows = tx->execSqlSync(
            "SELECT plan_id, plan_code, plan_name, max_employees, max_tables, max_menu_items "
            "FROM plans WHERE plan_code = 'FREE' AND is_active = 1 LIMIT 1");
        if (planRows.empty()) {
            tx.rollback();
            ProvisionOwnerResult out;
            out.status = ProvisionOwnerStatus::PlanUnavailable;
            return out;
        }

        const auto& planRow = planRows[0];
        const auto freePlanId = planRow["plan_id"].as<std::uint64_t>();
        const auto planCode = planRow["plan_code"].as<std::string>();
        const auto planName = planRow["plan_name"].as<std::string>();
        const auto maxEmployees = planRow["max_employees"].as<std::uint32_t>();
        const auto maxTables = planRow["max_tables"].as<std::uint32_t>();
        const auto maxMenuItems = planRow["max_menu_items"].as<std::uint32_t>();

        // 1. Insert owner user
        drogon::orm::Result userRes(nullptr);
        if (input.phone.has_value() && !input.phone->empty()) {
            userRes = tx->execSqlSync(
                "INSERT INTO users (name, email, phone, password_hash, status) "
                "VALUES (?, ?, ?, ?, 'PENDING_VERIFICATION')",
                input.ownerName, input.normalizedEmail, *input.phone, input.passwordHash);
        } else {
            userRes = tx->execSqlSync(
                "INSERT INTO users (name, email, phone, password_hash, status) "
                "VALUES (?, ?, NULL, ?, 'PENDING_VERIFICATION')",
                input.ownerName, input.normalizedEmail, input.passwordHash);
        }
        const std::uint64_t userId = userRes.insertId();

        // 2. Resolve unique slug (auto-disambiguate when caller did not specify explicit slug)
        std::string finalSlug = input.restaurantSlug;
        if (!input.explicitSlug) {
            const auto existingSlug = tx->execSqlSync(
                "SELECT 1 FROM restaurants WHERE slug = ? LIMIT 1", finalSlug);
            if (!existingSlug.empty()) {
                const std::string suffix = "-" + utils::Crypto::generateRandomTokenHex(3);
                if (finalSlug.size() + suffix.size() > 120) {
                    finalSlug.resize(120 - suffix.size());
                }
                finalSlug += suffix;
            }
        }

        // 3. Insert restaurant workspace
        const auto restRes = tx->execSqlSync(
            "INSERT INTO restaurants (restaurant_name, slug, restaurant_type, email, timezone, currency, status) "
            "VALUES (?, ?, ?, ?, ?, ?, 'ACTIVE')",
            input.restaurantName, finalSlug, input.restaurantType, input.normalizedEmail,
            input.timezone, input.currency);
        const std::uint64_t restaurantId = restRes.insertId();

        // 4. Assign OWNER membership
        tx->execSqlSync("CALL billing012_owner(?, ?)", restaurantId, userId);
        const std::uint64_t memberId = tx->execSqlSync(
            "SELECT member_id FROM restaurant_members WHERE restaurant_id = ? AND user_id = ?",
            restaurantId, userId)[0]["member_id"].as<std::uint64_t>();

        // 5. Assign FREE subscription plan
        tx->execSqlSync(
            "INSERT INTO subscriptions (restaurant_id, plan_id, status, start_date) "
            "VALUES (?, ?, 'ACTIVE', UTC_TIMESTAMP(3))",
            restaurantId, freePlanId);

        // 6. Store hashed email verification token
        tx->execSqlSync(
            "INSERT INTO email_verification_tokens (user_id, token_hash, expires_at) "
            "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? MINUTE))",
            userId, input.verificationTokenHash,
            static_cast<std::int64_t>(input.verificationTtlMinutes));

        // 7. Record provisioning audit log
        tx->execSqlSync(
            "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, entity_type, entity_id, metadata_json) "
            "VALUES (?, ?, 'TENANT_PROVISIONED', 'restaurant', ?, JSON_OBJECT('planCode', ?))",
            restaurantId, userId, std::to_string(restaurantId), planCode);

        ProvisionOwnerResult out;
        out.status = ProvisionOwnerStatus::Provisioned;
        out.userId = userId;
        out.restaurant.restaurantId = restaurantId;
        out.restaurant.restaurantName = input.restaurantName;
        out.restaurant.slug = finalSlug;
        out.restaurant.restaurantType = input.restaurantType;
        out.restaurant.timezone = input.timezone;
        out.restaurant.currency = input.currency;
        out.restaurant.status = "ACTIVE";
        out.restaurant.role = "OWNER";
        out.restaurant.membershipStatus = "ACTIVE";
        out.restaurant.planCode = planCode;
        out.restaurant.planName = planName;
        out.restaurant.subscriptionStatus = "ACTIVE";
        out.restaurant.maxEmployees = maxEmployees;
        out.restaurant.maxTables = maxTables;
        out.restaurant.maxMenuItems = maxMenuItems;

        out.membership.memberId = memberId;
        out.membership.restaurantId = restaurantId;
        out.membership.userId = userId;
        out.membership.role = "OWNER";
        out.membership.status = "ACTIVE";
        tx.commit();
        return out;
    } catch (const drogon::orm::DrogonDbException& ex) {
        tx.rollback();
        if (isDuplicateKeyException(ex)) {
            const std::string msg = ex.base().what();
            ProvisionOwnerResult out;
            if (msg.find("uq_restaurants_slug") != std::string::npos) {
                out.status = ProvisionOwnerStatus::DuplicateSlug;
            } else {
                out.status = ProvisionOwnerStatus::DuplicateEmail;
            }
            return out;
        }
        throw;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

VerifyEmailStatus MySqlAuthRepository::verifyEmailWithToken(const std::string& tokenHash) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT token_id, user_id, used_at IS NOT NULL AS is_used, "
            "(expires_at <= UTC_TIMESTAMP(3)) AS is_expired "
            "FROM email_verification_tokens WHERE token_hash = ? FOR UPDATE",
            tokenHash);

        if (rows.empty()) {
            tx.rollback();
            return VerifyEmailStatus::InvalidOrUsed;
        }

        const auto& row = rows[0];
        if (row["is_used"].as<int>() != 0) {
            tx.rollback();
            return VerifyEmailStatus::InvalidOrUsed;
        }
        if (row["is_expired"].as<int>() != 0) {
            tx.rollback();
            return VerifyEmailStatus::Expired;
        }

        const auto tokenId = row["token_id"].as<std::uint64_t>();
        const auto userId = row["user_id"].as<std::uint64_t>();

        const auto updToken = tx->execSqlSync(
            "UPDATE email_verification_tokens SET used_at = UTC_TIMESTAMP(3) "
            "WHERE token_id = ? AND used_at IS NULL",
            tokenId);
        if (updToken.affectedRows() != 1) {
            tx.rollback();
            return VerifyEmailStatus::InvalidOrUsed;
        }

        const auto updUser = tx->execSqlSync(
            "UPDATE users "
            "SET status = 'ACTIVE', email_verified_at = UTC_TIMESTAMP(3) "
            "WHERE user_id = ? AND status = 'PENDING_VERIFICATION' AND email_verified_at IS NULL",
            userId);
        if (updUser.affectedRows() != 1) {
            tx.rollback();
            return VerifyEmailStatus::InvalidOrUsed;
        }

        tx.commit();
        return VerifyEmailStatus::Verified;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

std::optional<std::string> MySqlAuthRepository::issueOwnerVerificationToken(
    const std::string& normalizedEmail, const std::string& tokenHash, std::uint32_t ttlMinutes) {
    TransactionScope tx(db());
    // The user row serializes resend requests across backend instances.
    const auto users = tx->execSqlSync(
        "SELECT u.user_id, u.name FROM users u "
        "WHERE u.email = ? AND u.status = 'PENDING_VERIFICATION' AND u.email_verified_at IS NULL "
        "AND EXISTS (SELECT 1 FROM restaurant_members m WHERE m.user_id = u.user_id "
        "AND m.role = 'OWNER' AND m.status = 'ACTIVE') FOR UPDATE",
        normalizedEmail);
    if (users.empty()) return std::nullopt;

    const auto userId = users[0]["user_id"].as<std::uint64_t>();
    const auto recent = tx->execSqlSync(
        "SELECT 1 FROM email_verification_tokens WHERE user_id = ? "
        "AND created_at > UTC_TIMESTAMP(3) - INTERVAL 60 SECOND LIMIT 1",
        userId);
    if (!recent.empty()) return std::nullopt;

    tx->execSqlSync(
        "INSERT INTO email_verification_tokens (user_id, token_hash, expires_at) "
        "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? MINUTE))",
        userId, tokenHash, ttlMinutes);
    const auto name = users[0]["name"].as<std::string>();
    tx.commit();
    return name;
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

std::vector<models::RestaurantSummary> MySqlAuthRepository::listUserRestaurants(
    std::uint64_t userId) {
    const auto rows = db()->execSqlSync(
        "SELECT r.restaurant_id, r.restaurant_name, r.slug, r.restaurant_type, r.timezone, "
        "r.currency, r.status, rm.role, rm.status AS membership_status, "
        "COALESCE(p.plan_code, 'FREE') AS plan_code, "
        "COALESCE(p.plan_name, 'Free') AS plan_name, "
        "COALESCE(s.status, 'ACTIVE') AS subscription_status, "
        "COALESCE(p.max_employees, 5) AS max_employees, "
        "COALESCE(p.max_tables, 10) AS max_tables, "
        "COALESCE(p.max_menu_items, 50) AS max_menu_items "
        "FROM restaurant_members rm "
        "INNER JOIN restaurants r ON r.restaurant_id = rm.restaurant_id "
        "LEFT JOIN subscriptions s ON s.restaurant_id = r.restaurant_id AND s.is_current = 1 "
        "LEFT JOIN plans p ON p.plan_id = s.plan_id "
        "WHERE rm.user_id = ? AND rm.status = 'ACTIVE' "
        "ORDER BY rm.created_at ASC",
        userId);

    std::vector<models::RestaurantSummary> out;
    out.reserve(rows.size());
    for (const auto& row : rows) {
        models::RestaurantSummary item;
        item.restaurantId = row["restaurant_id"].as<std::uint64_t>();
        item.restaurantName = row["restaurant_name"].as<std::string>();
        item.slug = row["slug"].as<std::string>();
        item.restaurantType = row["restaurant_type"].as<std::string>();
        item.timezone = row["timezone"].as<std::string>();
        item.currency = row["currency"].as<std::string>();
        item.status = row["status"].as<std::string>();
        item.role = row["role"].as<std::string>();
        item.membershipStatus = row["membership_status"].as<std::string>();
        item.planCode = row["plan_code"].as<std::string>();
        item.planName = row["plan_name"].as<std::string>();
        item.subscriptionStatus = row["subscription_status"].as<std::string>();
        item.maxEmployees = row["max_employees"].as<std::uint32_t>();
        item.maxTables = row["max_tables"].as<std::uint32_t>();
        item.maxMenuItems = row["max_menu_items"].as<std::uint32_t>();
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
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT token_id, user_id, revoked_at IS NOT NULL AS is_revoked, "
            "(expires_at <= UTC_TIMESTAMP(3)) AS is_expired "
            "FROM refresh_tokens WHERE token_hash = ? FOR UPDATE",
            oldTokenHash);

        if (rows.empty()) {
            tx.rollback();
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
            tx.commit();
            return {RefreshRotationStatus::Reused, std::nullopt};
        }

        if (row["is_expired"].as<int>() != 0) {
            tx.rollback();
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
            tx.rollback();
            return {RefreshRotationStatus::Invalid, std::nullopt};
        }

        const auto user = mapUserRow(userRows[0]);
        if (user.status != models::UserStatus::Active) {
            tx.rollback();
            return {RefreshRotationStatus::UserInactive, std::nullopt};
        }

        const auto revokeRes = tx->execSqlSync(
            "UPDATE refresh_tokens SET revoked_at = UTC_TIMESTAMP(3) "
            "WHERE token_id = ? AND revoked_at IS NULL",
            tokenId);
        if (revokeRes.affectedRows() != 1) {
            tx.rollback();
            return {RefreshRotationStatus::Reused, std::nullopt};
        }

        tx->execSqlSync(
            "INSERT INTO refresh_tokens (user_id, token_hash, expires_at) "
            "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? DAY))",
            userId, newTokenHash, static_cast<std::int64_t>(ttlDays));

        tx.commit();
        return {RefreshRotationStatus::Rotated, user};
    } catch (...) {
        tx.rollback();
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

bool MySqlAuthRepository::issuePasswordResetOtp(std::uint64_t userId,
                                                  const std::string& tokenHash,
                                                  std::uint32_t ttlMinutes) {
    TransactionScope tx(db());
    try {
        // Always lock the user first, including when there is no OTP row yet.
        const auto user = tx->execSqlSync(
            "SELECT user_id FROM users WHERE user_id = ? AND status = 'ACTIVE' "
            "AND email_verified_at IS NOT NULL FOR UPDATE", userId);
        if (user.empty()) { tx.rollback(); return false; }
        const auto rows = tx->execSqlSync(
            "SELECT send_count, (last_sent_at > UTC_TIMESTAMP(3) - INTERVAL 60 SECOND) AS cooldown, "
            "(window_started_at <= UTC_TIMESTAMP(3) - INTERVAL 1 HOUR) AS new_window "
            "FROM password_reset_otps WHERE user_id = ? FOR UPDATE", userId);
        if (rows.empty()) {
            tx->execSqlSync(
                "INSERT INTO password_reset_otps "
                "(user_id, otp_digest, expires_at, attempts_left, last_sent_at, window_started_at, send_count) "
                "VALUES (?, ?, DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? MINUTE), 5, UTC_TIMESTAMP(3), UTC_TIMESTAMP(3), 1)",
                userId, tokenHash, static_cast<std::int64_t>(ttlMinutes));
        } else {
            const auto& row = rows[0];
            const bool newWindow = row["new_window"].as<int>() != 0;
            if (row["cooldown"].as<int>() != 0 ||
                (!newWindow && row["send_count"].as<int>() >= 5)) {
                tx.rollback(); return false;
            }
            tx->execSqlSync(
                "UPDATE password_reset_otps SET otp_digest = ?, "
                "expires_at = DATE_ADD(UTC_TIMESTAMP(3), INTERVAL ? MINUTE), attempts_left = 5, "
                "last_sent_at = UTC_TIMESTAMP(3), "
                "window_started_at = IF(?, UTC_TIMESTAMP(3), window_started_at), "
                "send_count = IF(?, 1, send_count + 1) WHERE user_id = ?",
                tokenHash, static_cast<std::int64_t>(ttlMinutes), newWindow ? 1 : 0,
                newWindow ? 1 : 0, userId);
        }
        tx.commit();
        return true;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

PasswordResetStatus MySqlAuthRepository::resetPasswordWithOtp(
    std::uint64_t userId, const std::string& tokenHash,
    const std::function<std::string()>& hashNewPassword) {
    TransactionScope tx(db());
    try {
        // Serializes resend, incorrect attempts and successful reset for the same account.
        const auto user = tx->execSqlSync(
            "SELECT user_id FROM users WHERE user_id = ? AND status = 'ACTIVE' "
            "AND email_verified_at IS NOT NULL FOR UPDATE", userId);
        if (user.empty()) { tx.rollback(); return PasswordResetStatus::InvalidOrUsed; }
        const auto rows = tx->execSqlSync(
            "SELECT otp_digest, attempts_left, (expires_at <= UTC_TIMESTAMP(3)) AS is_expired "
            "FROM password_reset_otps WHERE user_id = ? FOR UPDATE", userId);
        if (rows.empty() || rows[0]["attempts_left"].as<int>() <= 0) {
            tx.rollback(); return PasswordResetStatus::InvalidOrUsed;
        }
        if (rows[0]["is_expired"].as<int>() != 0) {
            tx.rollback(); return PasswordResetStatus::Expired;
        }
        if (!utils::Crypto::constantTimeEquals(rows[0]["otp_digest"].as<std::string>(), tokenHash)) {
            tx->execSqlSync("UPDATE password_reset_otps SET attempts_left = attempts_left - 1 WHERE user_id = ?", userId);
            // Incorrect attempts must persist, even if the client refreshes or the server restarts.
            tx.commit();
            return PasswordResetStatus::InvalidOrUsed;
        }

        const auto newPasswordHash = hashNewPassword();
        tx->execSqlSync("UPDATE password_reset_otps SET attempts_left = 0 WHERE user_id = ?", userId);
        tx->execSqlSync("UPDATE users SET password_hash = ? WHERE user_id = ?", newPasswordHash, userId);
        tx->execSqlSync("UPDATE password_reset_tokens SET used_at = UTC_TIMESTAMP(3) WHERE user_id = ? AND used_at IS NULL", userId);
        tx->execSqlSync("UPDATE refresh_tokens SET revoked_at = UTC_TIMESTAMP(3) WHERE user_id = ? AND revoked_at IS NULL", userId);
        tx.commit();
        return PasswordResetStatus::Reset;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

}  // namespace restaurant::repositories
