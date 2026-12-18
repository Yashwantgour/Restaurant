#include "middleware/RateLimiter.h"
#include "services/AuthService.h"
#include "utils/Crypto.h"
#include "utils/JwtService.h"
#include "utils/PasswordHasher.h"
#include "validators/AuthValidator.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

class InMemoryEmailSender final : public restaurant::services::IEmailSender {
public:
    struct SentEmail {
        std::string email;
        std::string name;
        std::string url;
        std::string rawToken;
    };

    void sendVerificationEmail(const std::string& recipientEmail,
                               const std::string& recipientName,
                               const std::string& verificationUrl,
                               const std::string& rawToken) override {
        verifications.push_back({recipientEmail, recipientName, verificationUrl, rawToken});
    }

    void sendPasswordResetEmail(const std::string& recipientEmail,
                                const std::string& recipientName,
                                const std::string& resetUrl,
                                const std::string& rawToken) override {
        resets.push_back({recipientEmail, recipientName, resetUrl, rawToken});
    }

    std::vector<SentEmail> verifications;
    std::vector<SentEmail> resets;
};

class FakeAuthRepository final : public restaurant::repositories::IAuthRepository {
public:
    struct TokenEntry {
        std::uint64_t userId{0};
        bool usedOrRevoked{false};
        bool expired{false};
    };

    restaurant::repositories::CreateUserResult createUserWithVerificationToken(
        const std::string& name,
        const std::string& normalizedEmail,
        const std::optional<std::string>& phone,
        const std::string& passwordHash,
        const std::string& verificationTokenHash,
        std::uint32_t /*verificationTtlMinutes*/) override {
        if (emailIndex_.count(normalizedEmail) > 0) {
            return {restaurant::repositories::CreateUserResultStatus::DuplicateEmail, 0};
        }
        const std::uint64_t id = ++nextUserId_;
        restaurant::models::User user;
        user.userId = id;
        user.name = name;
        user.email = normalizedEmail;
        user.phone = phone;
        user.passwordHash = passwordHash;
        user.status = restaurant::models::UserStatus::PendingVerification;
        users_[id] = user;
        emailIndex_[normalizedEmail] = id;
        verificationTokens_[verificationTokenHash] = {id, false, false};
        return {restaurant::repositories::CreateUserResultStatus::Created, id};
    }

    restaurant::repositories::VerifyEmailStatus verifyEmailWithToken(
        const std::string& tokenHash) override {
        const auto it = verificationTokens_.find(tokenHash);
        if (it == verificationTokens_.end() || it->second.usedOrRevoked) {
            return restaurant::repositories::VerifyEmailStatus::InvalidOrUsed;
        }
        if (it->second.expired) {
            return restaurant::repositories::VerifyEmailStatus::Expired;
        }
        it->second.usedOrRevoked = true;
        auto& user = users_[it->second.userId];
        user.status = restaurant::models::UserStatus::Active;
        user.emailVerifiedAt = "2026-12-18T10:00:00Z";
        return restaurant::repositories::VerifyEmailStatus::Verified;
    }

    std::optional<restaurant::models::User> findUserByEmail(
        const std::string& normalizedEmail) override {
        const auto it = emailIndex_.find(normalizedEmail);
        if (it == emailIndex_.end()) {
            return std::nullopt;
        }
        return users_.at(it->second);
    }

    std::optional<restaurant::models::User> findUserById(std::uint64_t userId) override {
        const auto it = users_.find(userId);
        if (it == users_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::vector<restaurant::models::UserMembershipSummary> listUserMemberships(
        std::uint64_t /*userId*/) override {
        return {};
    }

    void storeRefreshToken(std::uint64_t userId,
                           const std::string& tokenHash,
                           std::uint32_t /*ttlDays*/) override {
        refreshTokens_[tokenHash] = {userId, false, false};
    }

    restaurant::repositories::RefreshRotationResult rotateRefreshToken(
        const std::string& oldTokenHash,
        const std::string& newTokenHash,
        std::uint32_t /*ttlDays*/) override {
        const auto it = refreshTokens_.find(oldTokenHash);
        if (it == refreshTokens_.end()) {
            return {restaurant::repositories::RefreshRotationStatus::Invalid, std::nullopt};
        }
        if (it->second.usedOrRevoked) {
            for (auto& [hash, entry] : refreshTokens_) {
                if (entry.userId == it->second.userId) {
                    entry.usedOrRevoked = true;
                }
            }
            return {restaurant::repositories::RefreshRotationStatus::Reused, std::nullopt};
        }
        if (it->second.expired) {
            return {restaurant::repositories::RefreshRotationStatus::Expired, std::nullopt};
        }
        const auto user = users_.at(it->second.userId);
        if (user.status != restaurant::models::UserStatus::Active) {
            return {restaurant::repositories::RefreshRotationStatus::UserInactive, std::nullopt};
        }
        it->second.usedOrRevoked = true;
        refreshTokens_[newTokenHash] = {user.userId, false, false};
        return {restaurant::repositories::RefreshRotationStatus::Rotated, user};
    }

    bool revokeRefreshToken(const std::string& tokenHash) override {
        const auto it = refreshTokens_.find(tokenHash);
        if (it == refreshTokens_.end() || it->second.usedOrRevoked) {
            return false;
        }
        it->second.usedOrRevoked = true;
        return true;
    }

    void createPasswordResetToken(std::uint64_t userId,
                                  const std::string& tokenHash,
                                  std::uint32_t /*ttlMinutes*/) override {
        resetTokens_[tokenHash] = {userId, false, false};
    }

    restaurant::repositories::PasswordResetStatus resetPasswordWithToken(
        const std::string& tokenHash,
        const std::string& newPasswordHash) override {
        const auto it = resetTokens_.find(tokenHash);
        if (it == resetTokens_.end() || it->second.usedOrRevoked) {
            return restaurant::repositories::PasswordResetStatus::InvalidOrUsed;
        }
        if (it->second.expired) {
            return restaurant::repositories::PasswordResetStatus::Expired;
        }
        it->second.usedOrRevoked = true;
        users_[it->second.userId].passwordHash = newPasswordHash;
        for (auto& [hash, entry] : refreshTokens_) {
            if (entry.userId == it->second.userId) {
                entry.usedOrRevoked = true;
            }
        }
        return restaurant::repositories::PasswordResetStatus::Reset;
    }

    void expireVerificationToken(const std::string& rawToken) {
        verificationTokens_[restaurant::utils::Crypto::sha256Hex(rawToken)].expired = true;
    }

    std::unordered_map<std::uint64_t, restaurant::models::User> users_;
    std::unordered_map<std::string, std::uint64_t> emailIndex_;
    std::unordered_map<std::string, TokenEntry> verificationTokens_;
    std::unordered_map<std::string, TokenEntry> refreshTokens_;
    std::unordered_map<std::string, TokenEntry> resetTokens_;
    std::uint64_t nextUserId_{0};
};

TEST(CryptoTest, GeneratesUniqueTokensAndSha256Hashes) {
    const auto t1 = restaurant::utils::Crypto::generateRandomTokenHex(32);
    const auto t2 = restaurant::utils::Crypto::generateRandomTokenHex(32);
    EXPECT_EQ(t1.size(), 64U);
    EXPECT_EQ(t2.size(), 64U);
    EXPECT_NE(t1, t2);
    EXPECT_EQ(restaurant::utils::Crypto::sha256Hex("abc"),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_TRUE(restaurant::utils::Crypto::constantTimeEquals("secret", "secret"));
    EXPECT_FALSE(restaurant::utils::Crypto::constantTimeEquals("secret", "secreX"));
}

TEST(PasswordHasherTest, Argon2idHashesAndVerifiesWithoutPlaintext) {
    restaurant::utils::Argon2idPasswordHasher hasher(1, 8192, 1);
    const auto h1 = hasher.hash("StrongPass123");
    const auto h2 = hasher.hash("StrongPass123");
    EXPECT_EQ(h1.rfind("$argon2id$", 0), 0U);
    EXPECT_NE(h1, h2);
    EXPECT_EQ(h1.find("StrongPass123"), std::string::npos);
    EXPECT_TRUE(hasher.verify("StrongPass123", h1));
    EXPECT_FALSE(hasher.verify("WrongPass123", h1));
}

TEST(JwtServiceTest, IssuesVerifiesAndRejectsTamperedOrExpiredTokens) {
    restaurant::utils::JwtService jwt("super_secret_access_key_at_least_32_bytes", 15);
    const std::int64_t now = 1700000000;
    const auto token = jwt.generateAccessToken(42, "owner@example.com", now);

    const auto claims = jwt.verifyAccessToken(token, now + 60);
    ASSERT_TRUE(claims.has_value());
    EXPECT_EQ(claims->userId, 42U);
    EXPECT_EQ(claims->email, "owner@example.com");
    EXPECT_EQ(claims->tokenType, "access");

    EXPECT_FALSE(jwt.verifyAccessToken(token, now + 15 * 60 + 1).has_value());

    std::string tampered = token;
    tampered.back() = (tampered.back() == 'a') ? 'b' : 'a';
    EXPECT_FALSE(jwt.verifyAccessToken(tampered, now + 60).has_value());

    restaurant::utils::JwtService otherJwt("another_secret_access_key_over_32_bytes", 15);
    EXPECT_FALSE(otherJwt.verifyAccessToken(token, now + 60).has_value());
}

TEST(RateLimiterTest, EnforcesSlidingWindowLimit) {
    restaurant::middleware::RateLimiter limiter(3, std::chrono::seconds(60));
    const auto t0 = std::chrono::steady_clock::now();
    EXPECT_TRUE(limiter.allow("login:127.0.0.1", t0));
    EXPECT_TRUE(limiter.allow("login:127.0.0.1", t0 + std::chrono::seconds(1)));
    EXPECT_TRUE(limiter.allow("login:127.0.0.1", t0 + std::chrono::seconds(2)));
    EXPECT_FALSE(limiter.allow("login:127.0.0.1", t0 + std::chrono::seconds(3)));
    EXPECT_TRUE(limiter.allow("login:127.0.0.2", t0 + std::chrono::seconds(3)));
    EXPECT_TRUE(limiter.allow("login:127.0.0.1", t0 + std::chrono::seconds(61)));
}

TEST(AuthValidatorTest, NormalizesEmailsAndEnforcesPasswordRules) {
    std::string err;
    EXPECT_EQ(restaurant::validators::AuthValidator::normalizeEmail("  Owner@Example.COM "),
              "owner@example.com");
    EXPECT_TRUE(restaurant::validators::AuthValidator::isValidEmail("owner@example.com", err));
    EXPECT_FALSE(restaurant::validators::AuthValidator::isValidEmail("bad-email", err));
    EXPECT_TRUE(restaurant::validators::AuthValidator::isValidPassword("Pass1234", err));
    EXPECT_FALSE(restaurant::validators::AuthValidator::isValidPassword("short1", err));
    EXPECT_FALSE(restaurant::validators::AuthValidator::isValidPassword("OnlyLetters", err));
}

TEST(AuthServiceTest, FullRegisterVerifyLoginRotateLogoutAndResetFlow) {
    auto repo = std::make_shared<FakeAuthRepository>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto emailSender = std::make_shared<InMemoryEmailSender>();

    restaurant::services::AuthService auth(repo, hasher, jwt, emailSender, "http://localhost:5173", 30);

    // 1. Register & duplicate check
    const auto reg = auth.registerUser("Owner One", "Owner@Example.com", "Secret123");
    ASSERT_TRUE(reg.ok);
    ASSERT_EQ(emailSender->verifications.size(), 1U);
    EXPECT_EQ(reg.user->email, "owner@example.com");
    EXPECT_EQ(repo->users_[reg.user->userId].passwordHash.rfind("$argon2id$", 0), 0U);

    const auto dup = auth.registerUser("Owner Dup", "owner@example.com", "Secret123");
    EXPECT_FALSE(dup.ok);
    EXPECT_EQ(dup.errorCode, restaurant::services::AuthErrorCode::DuplicateEmail);

    // 2. Login blocked before email verification
    const auto unverifiedLogin = auth.login("owner@example.com", "Secret123");
    EXPECT_FALSE(unverifiedLogin.ok);
    EXPECT_EQ(unverifiedLogin.errorCode, restaurant::services::AuthErrorCode::EmailNotVerified);

    // 3. Verify email (and reject reuse)
    const std::string verifyToken = emailSender->verifications.front().rawToken;
    const auto verified = auth.verifyEmail(verifyToken);
    ASSERT_TRUE(verified.ok);
    EXPECT_FALSE(auth.verifyEmail(verifyToken).ok);

    // 4. Login succeeds & issues JWT + refresh token
    const auto loggedIn = auth.login("owner@example.com", "Secret123");
    ASSERT_TRUE(loggedIn.ok);
    ASSERT_FALSE(loggedIn.accessToken.empty());
    ASSERT_FALSE(loggedIn.refreshToken.empty());
    EXPECT_TRUE(jwt->verifyAccessToken(loggedIn.accessToken).has_value());

    // 5. Refresh rotation & replay protection
    const auto refreshed = auth.refreshSession(loggedIn.refreshToken);
    ASSERT_TRUE(refreshed.ok);
    EXPECT_NE(refreshed.refreshToken, loggedIn.refreshToken);

    const auto replay = auth.refreshSession(loggedIn.refreshToken);
    EXPECT_FALSE(replay.ok);
    EXPECT_EQ(replay.errorCode, restaurant::services::AuthErrorCode::TokenReused);

    // Reusing old token should have revoked the newer rotated token too
    const auto afterReplay = auth.refreshSession(refreshed.refreshToken);
    EXPECT_FALSE(afterReplay.ok);

    // 6. Login again & logout revokes refresh token
    const auto loggedIn2 = auth.login("owner@example.com", "Secret123");
    ASSERT_TRUE(loggedIn2.ok);
    ASSERT_TRUE(auth.logout(loggedIn2.refreshToken).ok);
    EXPECT_FALSE(auth.refreshSession(loggedIn2.refreshToken).ok);

    // 7. Forgot & single-use reset password revokes active refresh tokens
    const auto loggedIn3 = auth.login("owner@example.com", "Secret123");
    ASSERT_TRUE(loggedIn3.ok);
    ASSERT_TRUE(auth.forgotPassword("owner@example.com").ok);
    ASSERT_EQ(emailSender->resets.size(), 1U);

    const std::string resetToken = emailSender->resets.front().rawToken;
    ASSERT_TRUE(auth.resetPassword(resetToken, "NewPass456").ok);
    EXPECT_FALSE(auth.resetPassword(resetToken, "NewPass789").ok);
    EXPECT_FALSE(auth.refreshSession(loggedIn3.refreshToken).ok);
    EXPECT_FALSE(auth.login("owner@example.com", "Secret123").ok);
    EXPECT_TRUE(auth.login("owner@example.com", "NewPass456").ok);
}

TEST(AuthServiceTest, RejectsExpiredVerificationToken) {
    auto repo = std::make_shared<FakeAuthRepository>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto emailSender = std::make_shared<InMemoryEmailSender>();
    restaurant::services::AuthService auth(repo, hasher, jwt, emailSender, "http://localhost:5173", 30);

    ASSERT_TRUE(auth.registerUser("Expired User", "exp@example.com", "Pass1234").ok);
    const std::string rawToken = emailSender->verifications.front().rawToken;
    repo->expireVerificationToken(rawToken);
    const auto res = auth.verifyEmail(rawToken);
    EXPECT_FALSE(res.ok);
    EXPECT_EQ(res.errorCode, restaurant::services::AuthErrorCode::InvalidOrExpiredToken);
}

}  // namespace
