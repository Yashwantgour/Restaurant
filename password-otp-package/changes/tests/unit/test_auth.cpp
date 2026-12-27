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
        if (failVerificationDelivery) throw std::runtime_error("Test SMTP failure");
        verifications.push_back({recipientEmail, recipientName, verificationUrl, rawToken});
    }

    void sendPasswordResetEmail(const std::string& recipientEmail,
                                const std::string& recipientName,
                                const std::string& resetUrl,
                                const std::string& rawToken) override {
        resets.push_back({recipientEmail, recipientName, resetUrl, rawToken});
    }

    void sendEmployeeInviteEmail(const std::string& recipientEmail,
                                 const std::string& recipientName,
                                 const std::string& /*role*/,
                                 const std::string& inviteUrl,
                                 const std::string& rawToken) override {
        invites.push_back({recipientEmail, recipientName, inviteUrl, rawToken});
    }

    std::vector<SentEmail> verifications;
    std::vector<SentEmail> resets;
    std::vector<SentEmail> invites;
    bool failVerificationDelivery{false};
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

    restaurant::repositories::ProvisionOwnerResult provisionOwnerTenant(
        const restaurant::repositories::ProvisionOwnerInput& input) override {
        if (simulateProvisionFailure_) {
            // Simulate DB transaction rollback: zero state mutated
            throw std::runtime_error("Simulated DB failure mid-transaction");
        }
        if (emailIndex_.count(input.normalizedEmail) > 0) {
            restaurant::repositories::ProvisionOwnerResult out;
            out.status = restaurant::repositories::ProvisionOwnerStatus::DuplicateEmail;
            return out;
        }
        std::string finalSlug = input.restaurantSlug;
        if (slugIndex_.count(finalSlug) > 0) {
            if (input.explicitSlug) {
                restaurant::repositories::ProvisionOwnerResult out;
                out.status = restaurant::repositories::ProvisionOwnerStatus::DuplicateSlug;
                return out;
            }
            finalSlug += "-x1";
        }

        const std::uint64_t userId = ++nextUserId_;
        const std::uint64_t restId = ++nextRestaurantId_;
        const std::uint64_t memberId = ++nextMemberId_;

        restaurant::models::User user;
        user.userId = userId;
        user.name = input.ownerName;
        user.email = input.normalizedEmail;
        user.phone = input.phone;
        user.passwordHash = input.passwordHash;
        user.status = restaurant::models::UserStatus::PendingVerification;
        users_[userId] = user;
        emailIndex_[input.normalizedEmail] = userId;

        restaurant::models::RestaurantSummary rest;
        rest.restaurantId = restId;
        rest.restaurantName = input.restaurantName;
        rest.slug = finalSlug;
        rest.restaurantType = input.restaurantType;
        rest.timezone = input.timezone;
        rest.currency = input.currency;
        rest.status = "ACTIVE";
        rest.role = "OWNER";
        rest.membershipStatus = "ACTIVE";
        rest.planCode = "FREE";
        rest.planName = "Free";
        rest.subscriptionStatus = "ACTIVE";
        rest.maxEmployees = 5;
        rest.maxTables = 10;
        rest.maxMenuItems = 50;
        restaurants_[restId] = rest;
        slugIndex_[finalSlug] = restId;

        restaurant::models::UserMembershipSummary ms;
        ms.memberId = memberId;
        ms.restaurantId = restId;
        ms.restaurantName = input.restaurantName;
        ms.restaurantSlug = finalSlug;
        ms.role = "OWNER";
        ms.status = "ACTIVE";
        memberships_[userId].push_back(ms);

        verificationTokens_[input.verificationTokenHash] = {userId, false, false};

        restaurant::repositories::ProvisionOwnerResult out;
        out.status = restaurant::repositories::ProvisionOwnerStatus::Provisioned;
        out.userId = userId;
        out.restaurant = rest;
        out.membership = {memberId, restId, userId, "OWNER", "ACTIVE"};
        return out;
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
        auto& user = users_[it->second.userId];
        if (user.status != restaurant::models::UserStatus::PendingVerification) {
            return restaurant::repositories::VerifyEmailStatus::InvalidOrUsed;
        }
        it->second.usedOrRevoked = true;
        user.status = restaurant::models::UserStatus::Active;
        user.emailVerifiedAt = "2026-12-18T10:00:00Z";
        return restaurant::repositories::VerifyEmailStatus::Verified;
    }

    std::optional<std::string> issueOwnerVerificationToken(
        const std::string& email, const std::string& tokenHash, std::uint32_t /*ttlMinutes*/) override {
        const auto user = findUserByEmail(email);
        if (!user || user->status != restaurant::models::UserStatus::PendingVerification ||
            !memberships_.contains(user->userId)) {
            return std::nullopt;
        }
        verificationTokens_[tokenHash] = {user->userId, false, false};
        return user->name;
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
        std::uint64_t userId) override {
        const auto it = memberships_.find(userId);
        if (it == memberships_.end()) {
            return {};
        }
        return it->second;
    }

    std::vector<restaurant::models::RestaurantSummary> listUserRestaurants(
        std::uint64_t userId) override {
        std::vector<restaurant::models::RestaurantSummary> out;
        const auto it = memberships_.find(userId);
        if (it == memberships_.end()) {
            return out;
        }
        for (const auto& m : it->second) {
            if (restaurants_.count(m.restaurantId) > 0) {
                out.push_back(restaurants_.at(m.restaurantId));
            }
        }
        return out;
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

    bool issuePasswordResetOtp(std::uint64_t userId,
                               const std::string& tokenHash, std::uint32_t /*ttlMinutes*/) override {
        if (!users_.contains(userId)) return false;
        resetOtps_[userId] = {tokenHash, 5, false};
        return true;
    }

    restaurant::repositories::PasswordResetStatus resetPasswordWithOtp(
        std::uint64_t userId, const std::string& tokenHash,
        const std::function<std::string()>& hashNewPassword) override {
        using Status = restaurant::repositories::PasswordResetStatus;
        auto it = resetOtps_.find(userId);
        if (it == resetOtps_.end() || it->second.attempts <= 0) return Status::InvalidOrUsed;
        if (it->second.expired) return Status::Expired;
        if (it->second.hash != tokenHash) {
            --it->second.attempts;
            return Status::InvalidOrUsed;
        }
        it->second.attempts = 0;
        users_[userId].passwordHash = hashNewPassword();
        for (auto& [hash, entry] : refreshTokens_) {
            if (entry.userId == userId) entry.usedOrRevoked = true;
        }
        return Status::Reset;
    }

    void expireVerificationToken(const std::string& rawToken) {
        verificationTokens_[restaurant::utils::Crypto::sha256Hex(rawToken)].expired = true;
    }

    std::unordered_map<std::uint64_t, restaurant::models::User> users_;
    std::unordered_map<std::string, std::uint64_t> emailIndex_;
    std::unordered_map<std::uint64_t, restaurant::models::RestaurantSummary> restaurants_;
    std::unordered_map<std::string, std::uint64_t> slugIndex_;
    std::unordered_map<std::uint64_t, std::vector<restaurant::models::UserMembershipSummary>> memberships_;
    std::unordered_map<std::string, TokenEntry> verificationTokens_;
    std::unordered_map<std::string, TokenEntry> refreshTokens_;
    struct ResetOtp { std::string hash; int attempts; bool expired; };
    std::unordered_map<std::uint64_t, ResetOtp> resetOtps_;
    std::uint64_t nextUserId_{0};
    std::uint64_t nextRestaurantId_{0};
    std::uint64_t nextMemberId_{0};
    bool simulateProvisionFailure_{false};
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
    std::string decoded;
    EXPECT_TRUE(restaurant::utils::Crypto::base64UrlDecode(
        restaurant::utils::Crypto::base64UrlEncode("hello-world"), decoded));
    EXPECT_EQ(decoded, "hello-world");
    EXPECT_FALSE(restaurant::utils::Crypto::base64UrlDecode("aGVs bG8", decoded));
    EXPECT_FALSE(restaurant::utils::Crypto::base64UrlDecode("aGVs=bG8", decoded));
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
    using restaurant::validators::AuthValidator;
    std::string err = "stale error";

    // trim() edge cases
    EXPECT_EQ(AuthValidator::trim(""), "");
    EXPECT_EQ(AuthValidator::trim("   \t\n\r "), "");
    EXPECT_EQ(AuthValidator::trim("  hello world \t"), "hello world");

    // Email normalization & strict RFC-style validation
    EXPECT_EQ(AuthValidator::normalizeEmail("  Owner+Tag@Example.COM \n"),
              "owner+tag@example.com");
    EXPECT_TRUE(AuthValidator::isValidEmail("owner+tag_1@sub.example.co.in", err));
    EXPECT_TRUE(err.empty());
    EXPECT_FALSE(AuthValidator::isValidEmail("", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("bad-email", err));
    EXPECT_FALSE(AuthValidator::isValidEmail(".leading@example.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("trailing.@example.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("two..dots@example.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("a@b@example.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("a@-example.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("a@example-.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("a@example.123", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("a@example.c", err));
    EXPECT_FALSE(AuthValidator::isValidEmail("a@foo<script>.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail(std::string(65, 'a') + "@example.com", err));
    EXPECT_FALSE(AuthValidator::isValidEmail(std::string(245, 'a') + "@example.com", err));

    // Password boundary, UTF-8, and control-char validation
    EXPECT_TRUE(AuthValidator::isValidPassword("Pass1234", err));
    EXPECT_TRUE(AuthValidator::isValidPassword(std::string(126, 'a') + "1b", err));
    EXPECT_FALSE(AuthValidator::isValidPassword("", err));
    EXPECT_FALSE(AuthValidator::isValidPassword("short1", err));
    EXPECT_FALSE(AuthValidator::isValidPassword(std::string(127, 'a') + "1b", err));
    EXPECT_FALSE(AuthValidator::isValidPassword("OnlyLetters", err));
    EXPECT_FALSE(AuthValidator::isValidPassword("12345678", err));
    EXPECT_FALSE(AuthValidator::isValidPassword("Pass\n1234", err));
    EXPECT_FALSE(AuthValidator::isValidPassword(std::string("Pass1234\0x", 10), err));
    EXPECT_FALSE(AuthValidator::isValidPassword("Pass12\xFF\xFE", err));

    // Name & UTF-8 validation
    EXPECT_TRUE(AuthValidator::isValidName("Jo", err));
    EXPECT_TRUE(AuthValidator::isValidName("Jos\xC3\xA9 Silva", err));
    EXPECT_TRUE(AuthValidator::isValidName(std::string(150, 'a'), err));
    EXPECT_FALSE(AuthValidator::isValidName("", err));
    EXPECT_FALSE(AuthValidator::isValidName(" ", err));
    EXPECT_FALSE(AuthValidator::isValidName("A", err));
    EXPECT_FALSE(AuthValidator::isValidName("\xC3\xA9", err));  // 2 bytes but 1 UTF-8 code point
    EXPECT_FALSE(AuthValidator::isValidName("Bad\nName", err));
    EXPECT_FALSE(AuthValidator::isValidName("Bad\xFFName", err));
    EXPECT_FALSE(AuthValidator::isValidName(std::string(151, 'a'), err));

    // Phone validation
    EXPECT_TRUE(AuthValidator::isValidPhone(std::nullopt, err));
    EXPECT_TRUE(AuthValidator::isValidPhone(std::string(""), err));
    EXPECT_TRUE(AuthValidator::isValidPhone(std::string("+91 (987) 654-3210"), err));
    EXPECT_TRUE(AuthValidator::isValidPhone(std::string("123456"), err));
    EXPECT_FALSE(AuthValidator::isValidPhone(std::string("   "), err));
    EXPECT_FALSE(AuthValidator::isValidPhone(std::string("12345"), err));
    EXPECT_FALSE(AuthValidator::isValidPhone(std::string("------"), err));
    EXPECT_FALSE(AuthValidator::isValidPhone(std::string("((()))"), err));
    EXPECT_FALSE(AuthValidator::isValidPhone(std::string("123+4567"), err));
    EXPECT_FALSE(AuthValidator::isValidPhone(std::string("(123456"), err));
    EXPECT_FALSE(AuthValidator::isValidPhone(std::string("1234567890123456"), err));

    // Token validation
    EXPECT_TRUE(AuthValidator::isValidToken("abcd1234_EFGH-56", err));
    EXPECT_TRUE(AuthValidator::isValidToken(std::string(256, 'A'), err));
    EXPECT_FALSE(AuthValidator::isValidToken("", err));
    EXPECT_FALSE(AuthValidator::isValidToken("too_short_12345", err));
    EXPECT_FALSE(AuthValidator::isValidToken(std::string(257, 'A'), err));
    EXPECT_FALSE(AuthValidator::isValidToken("valid_len_token_with.dot", err));
}

TEST(AuthServiceTest, FullRegisterVerifyLoginRotateLogoutAndResetFlow) {
    auto repo = std::make_shared<FakeAuthRepository>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto emailSender = std::make_shared<InMemoryEmailSender>();

    restaurant::services::AuthService auth(repo, hasher, jwt, emailSender, "http://localhost:5173", "test_otp_key_material_minimum_32_bytes", 30);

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
    ASSERT_EQ(resetToken.size(), 6U);
    EXPECT_EQ(resetToken.find_first_not_of("0123456789"), std::string::npos);
    EXPECT_FALSE(auth.resetPassword("unknown@example.com", resetToken, "NewPass456").ok);
    const std::string wrong = resetToken == "000000" ? "111111" : "000000";
    EXPECT_FALSE(auth.resetPassword("owner@example.com", wrong, "NewPass456").ok);
    ASSERT_TRUE(auth.resetPassword("Owner@Example.com", resetToken, "NewPass456").ok);
    EXPECT_FALSE(auth.resetPassword("owner@example.com", resetToken, "NewPass789").ok);
    EXPECT_FALSE(auth.refreshSession(loggedIn3.refreshToken).ok);
    EXPECT_FALSE(auth.login("owner@example.com", "Secret123").ok);
    EXPECT_TRUE(auth.login("owner@example.com", "NewPass456").ok);

    // Invalid attempts exhaust the code, including if the correct code is later supplied.
    ASSERT_TRUE(auth.forgotPassword("owner@example.com").ok);
    const auto exhausted = emailSender->resets.back().rawToken;
    const std::string bad = exhausted == "000000" ? "111111" : "000000";
    for (int i = 0; i < 5; ++i) {
        EXPECT_FALSE(auth.resetPassword("owner@example.com", bad, "NewPass789").ok);
    }
    EXPECT_FALSE(auth.resetPassword("owner@example.com", exhausted, "NewPass789").ok);
    EXPECT_TRUE(auth.login("owner@example.com", "NewPass456").ok);

    // Unknown accounts receive the very same API message, without sending an email.
    const auto count = emailSender->resets.size();
    EXPECT_TRUE(auth.forgotPassword("unknown@example.com").ok);
    EXPECT_EQ(emailSender->resets.size(), count);
}

TEST(AuthServiceTest, RetainsPendingOwnerAfterSmtpFailureAndResendsVerification) {
    auto repo = std::make_shared<FakeAuthRepository>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>();
    auto jwt = std::make_shared<restaurant::utils::JwtService>(std::string(32, 't'), 15);
    auto mail = std::make_shared<InMemoryEmailSender>();
    restaurant::services::AuthService auth(repo, hasher, jwt, mail, "http://localhost:8080/", "test_otp_key_material_minimum_32_bytes");

    mail->failVerificationDelivery = true;
    const auto registration = auth.registerUser("Test Owner", "owner@example.test", "Strong#Password123");
    ASSERT_TRUE(registration.ok);
    EXPECT_NE(registration.message.find("Email delivery failed"), std::string::npos);
    EXPECT_FALSE(auth.login("owner@example.test", "Strong#Password123").ok);
    const auto unknown = auth.resendVerificationEmail("absent@example.test");
    const auto failed = auth.resendVerificationEmail("owner@example.test");
    ASSERT_TRUE(failed.ok);
    EXPECT_EQ(failed.message, unknown.message);

    mail->failVerificationDelivery = false;
    ASSERT_TRUE(auth.resendVerificationEmail("owner@example.test").ok);
    ASSERT_TRUE(auth.resendVerificationEmail("owner@example.test").ok);
    ASSERT_EQ(mail->verifications.size(), 2U);
    const auto& newest = mail->verifications.back();
    EXPECT_EQ(newest.url, "http://localhost:8080/#verify-token=" + newest.rawToken);
    EXPECT_TRUE(auth.verifyEmail(newest.rawToken).ok);
    EXPECT_FALSE(auth.verifyEmail(newest.rawToken).ok);
    EXPECT_FALSE(auth.verifyEmail(mail->verifications.front().rawToken).ok);
    EXPECT_TRUE(auth.login("owner@example.test", "Strong#Password123").ok);
    EXPECT_EQ(auth.resendVerificationEmail("owner@example.test").message, unknown.message);
    EXPECT_EQ(mail->verifications.size(), 2U);
}

TEST(AuthServiceTest, RejectsExpiredVerificationToken) {
    auto repo = std::make_shared<FakeAuthRepository>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto emailSender = std::make_shared<InMemoryEmailSender>();
    restaurant::services::AuthService auth(repo, hasher, jwt, emailSender, "http://localhost:5173", "test_otp_key_material_minimum_32_bytes", 30);

    ASSERT_TRUE(auth.registerUser("Expired User", "exp@example.com", "Pass1234").ok);
    const std::string rawToken = emailSender->verifications.front().rawToken;
    repo->expireVerificationToken(rawToken);
    const auto res = auth.verifyEmail(rawToken);
    EXPECT_FALSE(res.ok);
    EXPECT_EQ(res.errorCode, restaurant::services::AuthErrorCode::InvalidOrExpiredToken);
}

TEST(AuthValidatorTest, SlugifiesAndValidatesRestaurantFields) {
    using restaurant::validators::AuthValidator;
    std::string err;

    EXPECT_EQ(AuthValidator::slugify("  Sharma's Royal Kitchen! "), "sharma-s-royal-kitchen");
    EXPECT_EQ(AuthValidator::slugify("Caf\xC3\xA9   Royale!!"), "caf-royale");
    EXPECT_EQ(AuthValidator::slugify("!!!"), "");
    const std::string longSlug = AuthValidator::slugify(std::string(150, 'A'));
    EXPECT_EQ(longSlug.size(), AuthValidator::kMaxSlugLength);
    EXPECT_TRUE(AuthValidator::isValidSlug(longSlug, err));

    EXPECT_TRUE(AuthValidator::isValidRestaurantName("Al", err));
    EXPECT_TRUE(AuthValidator::isValidRestaurantName(std::string(180, 'R'), err));
    EXPECT_FALSE(AuthValidator::isValidRestaurantName("", err));
    EXPECT_FALSE(AuthValidator::isValidRestaurantName("X", err));
    EXPECT_FALSE(AuthValidator::isValidRestaurantName("Cafe\r\nEvil", err));
    EXPECT_FALSE(AuthValidator::isValidRestaurantName(std::string(181, 'R'), err));

    EXPECT_TRUE(AuthValidator::isValidSlug("ab", err));
    EXPECT_TRUE(AuthValidator::isValidSlug("sharma-restaurant", err));
    EXPECT_FALSE(AuthValidator::isValidSlug("", err));
    EXPECT_FALSE(AuthValidator::isValidSlug("a", err));
    EXPECT_FALSE(AuthValidator::isValidSlug(std::string(121, 'a'), err));
    EXPECT_FALSE(AuthValidator::isValidSlug("-bad-slug", err));
    EXPECT_FALSE(AuthValidator::isValidSlug("bad-slug-", err));
    EXPECT_FALSE(AuthValidator::isValidSlug("bad--slug", err));
    EXPECT_FALSE(AuthValidator::isValidSlug("Bad_Slug", err));

    EXPECT_TRUE(AuthValidator::isValidCurrency("INR", err));
    EXPECT_FALSE(AuthValidator::isValidCurrency("", err));
    EXPECT_FALSE(AuthValidator::isValidCurrency("IN", err));
    EXPECT_FALSE(AuthValidator::isValidCurrency("INRX", err));
    EXPECT_FALSE(AuthValidator::isValidCurrency("inr", err));
    EXPECT_FALSE(AuthValidator::isValidCurrency("1N$", err));
}

TEST(TenantProvisioningTest, OwnerRegistrationProvisionsWorkspaceRoleAndFreePlanAtomically) {
    auto repo = std::make_shared<FakeAuthRepository>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto emailSender = std::make_shared<InMemoryEmailSender>();

    restaurant::services::AuthService auth(repo, hasher, jwt, emailSender, "http://localhost:5173", "test_otp_key_material_minimum_32_bytes", 30);

    restaurant::services::RegisterOwnerRequest req;
    req.name = "Aarav Sharma";
    req.email = "aarav@sharma.in";
    req.password = "SecurePass123";
    req.restaurantName = "Sharma Restaurant";
    req.currency = "INR";

    const auto res = auth.registerOwner(req);
    ASSERT_TRUE(res.ok);
    ASSERT_TRUE(res.user.has_value());
    ASSERT_TRUE(res.restaurant.has_value());
    ASSERT_TRUE(res.membership.has_value());
    EXPECT_EQ(res.restaurant->restaurantName, "Sharma Restaurant");
    EXPECT_EQ(res.restaurant->slug, "sharma-restaurant");
    EXPECT_EQ(res.restaurant->planCode, "FREE");
    EXPECT_EQ(res.restaurant->maxEmployees, 5U);
    EXPECT_EQ(res.restaurant->maxTables, 10U);
    EXPECT_EQ(res.membership->role, "OWNER");
    EXPECT_EQ(res.membership->status, "ACTIVE");

    ASSERT_TRUE(auth.verifyEmail(emailSender->verifications.front().rawToken).ok);
    const auto listRes = auth.listMyRestaurants(res.user->userId);
    ASSERT_TRUE(listRes.ok);
    ASSERT_EQ(listRes.restaurants.size(), 1U);
    EXPECT_EQ(listRes.restaurants.front().slug, "sharma-restaurant");
}

TEST(TenantProvisioningTest, RollsBackAllWritesWhenProvisioningFails) {
    auto repo = std::make_shared<FakeAuthRepository>();
    repo->simulateProvisionFailure_ = true;
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto emailSender = std::make_shared<InMemoryEmailSender>();

    restaurant::services::AuthService auth(repo, hasher, jwt, emailSender, "http://localhost:5173", "test_otp_key_material_minimum_32_bytes", 30);

    restaurant::services::RegisterOwnerRequest req;
    req.name = "Fail Owner";
    req.email = "fail@example.com";
    req.password = "SecurePass123";
    req.restaurantName = "Fail Kitchen";

    EXPECT_THROW((void)auth.registerOwner(req), std::runtime_error);
    EXPECT_TRUE(repo->users_.empty());
    EXPECT_TRUE(repo->restaurants_.empty());
    EXPECT_TRUE(repo->memberships_.empty());
    EXPECT_TRUE(emailSender->verifications.empty());
}

TEST(TenantProvisioningTest, RetryAndDuplicateSlugDoNotCreateDuplicateTenant) {
    auto repo = std::make_shared<FakeAuthRepository>();
    auto hasher = std::make_shared<restaurant::utils::Argon2idPasswordHasher>(1, 8192, 1);
    auto jwt = std::make_shared<restaurant::utils::JwtService>(
        "test_jwt_access_secret_minimum_32_characters", 15);
    auto emailSender = std::make_shared<InMemoryEmailSender>();

    restaurant::services::AuthService auth(repo, hasher, jwt, emailSender, "http://localhost:5173", "test_otp_key_material_minimum_32_bytes", 30);

    restaurant::services::RegisterOwnerRequest req1;
    req1.name = "Owner One";
    req1.email = "owner1@example.com";
    req1.password = "SecurePass123";
    req1.restaurantName = "Royal Kitchen";
    req1.restaurantSlug = "royal-kitchen";
    ASSERT_TRUE(auth.registerOwner(req1).ok);

    // Retry with same email -> rejected, zero extra restaurants
    const auto retry = auth.registerOwner(req1);
    EXPECT_FALSE(retry.ok);
    EXPECT_EQ(retry.errorCode, restaurant::services::AuthErrorCode::DuplicateEmail);
    EXPECT_EQ(repo->restaurants_.size(), 1U);

    // Different email, explicit duplicate slug -> rejected and user rolled back
    restaurant::services::RegisterOwnerRequest req2;
    req2.name = "Owner Two";
    req2.email = "owner2@example.com";
    req2.password = "SecurePass123";
    req2.restaurantName = "Royal Kitchen Two";
    req2.restaurantSlug = "royal-kitchen";
    const auto dupSlug = auth.registerOwner(req2);
    EXPECT_FALSE(dupSlug.ok);
    EXPECT_EQ(dupSlug.errorCode, restaurant::services::AuthErrorCode::DuplicateSlug);
    EXPECT_EQ(repo->users_.size(), 1U);
    EXPECT_EQ(repo->restaurants_.size(), 1U);
}

}  // namespace
