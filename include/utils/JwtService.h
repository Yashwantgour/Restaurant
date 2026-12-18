#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace restaurant::utils {

struct AccessTokenClaims {
    std::uint64_t userId{0};
    std::string email;
    std::string tokenType{"access"};
    std::int64_t issuedAt{0};
    std::int64_t expiresAt{0};
};

/**
 * HS256 JWT token issuer and validator using OpenSSL HMAC-SHA256.
 */
class JwtService {
public:
    JwtService(std::string accessSecret, std::uint32_t accessTtlMinutes);

    std::string generateAccessToken(std::uint64_t userId,
                                    std::string_view email,
                                    std::optional<std::int64_t> nowEpochSeconds = std::nullopt) const;

    std::optional<AccessTokenClaims> verifyAccessToken(
        std::string_view token,
        std::optional<std::int64_t> nowEpochSeconds = std::nullopt) const;

    std::uint32_t accessTtlSeconds() const noexcept;

private:
    std::string signHs256(std::string_view signingInput) const;

    std::string secret_;
    std::uint32_t accessTtlMinutes_;
};

}  // namespace restaurant::utils
