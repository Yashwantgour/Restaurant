#include "utils/JwtService.h"

#include "utils/Crypto.h"

#include <json/json.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <array>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::utils {

namespace {

std::int64_t currentEpochSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string serializeCompactJson(const Json::Value& value) {
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, value);
}

bool parseJsonObject(std::string_view text, Json::Value& out) {
    Json::CharReaderBuilder builder;
    std::string errs;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    return reader->parse(text.data(), text.data() + text.size(), &out, &errs) && out.isObject();
}

}  // namespace

JwtService::JwtService(std::string accessSecret, std::uint32_t accessTtlMinutes)
    : secret_(std::move(accessSecret)), accessTtlMinutes_(accessTtlMinutes) {
    if (secret_.size() < 32) {
        throw std::invalid_argument("JWT access secret must be at least 32 characters");
    }
    if (accessTtlMinutes_ == 0) {
        throw std::invalid_argument("JWT access TTL minutes must be greater than 0");
    }
}

std::uint32_t JwtService::accessTtlSeconds() const noexcept {
    return accessTtlMinutes_ * 60U;
}

std::string JwtService::signHs256(std::string_view signingInput) const {
    std::array<unsigned char, EVP_MAX_MD_SIZE> mac{};
    unsigned int macLen = 0;
    const unsigned char* res = HMAC(
        EVP_sha256(),
        secret_.data(),
        static_cast<int>(secret_.size()),
        reinterpret_cast<const unsigned char*>(signingInput.data()),
        signingInput.size(),
        mac.data(),
        &macLen);
    if (res == nullptr || macLen == 0) {
        throw std::runtime_error("HMAC-SHA256 signing failed");
    }
    return Crypto::base64UrlEncode(
        std::string_view(reinterpret_cast<const char*>(mac.data()), macLen));
}

std::string JwtService::generateAccessToken(
    std::uint64_t userId,
    std::string_view email,
    std::optional<std::int64_t> nowEpochSeconds) const {
    const std::int64_t now = nowEpochSeconds.value_or(currentEpochSeconds());
    const std::int64_t exp = now + static_cast<std::int64_t>(accessTtlSeconds());

    Json::Value header;
    header["alg"] = "HS256";
    header["typ"] = "JWT";

    Json::Value payload;
    payload["sub"] = std::to_string(userId);
    payload["email"] = std::string(email);
    payload["type"] = "access";
    payload["iat"] = static_cast<Json::Int64>(now);
    payload["exp"] = static_cast<Json::Int64>(exp);

    const std::string encodedHeader = Crypto::base64UrlEncode(serializeCompactJson(header));
    const std::string encodedPayload = Crypto::base64UrlEncode(serializeCompactJson(payload));
    const std::string signingInput = encodedHeader + "." + encodedPayload;
    const std::string signature = signHs256(signingInput);
    return signingInput + "." + signature;
}

std::optional<AccessTokenClaims> JwtService::verifyAccessToken(
    std::string_view token,
    std::optional<std::int64_t> nowEpochSeconds) const {
    const auto dot1 = token.find('.');
    if (dot1 == std::string_view::npos) {
        return std::nullopt;
    }
    const auto dot2 = token.find('.', dot1 + 1);
    if (dot2 == std::string_view::npos || token.find('.', dot2 + 1) != std::string_view::npos) {
        return std::nullopt;
    }

    const std::string_view encodedHeader = token.substr(0, dot1);
    const std::string_view encodedPayload = token.substr(dot1 + 1, dot2 - dot1 - 1);
    const std::string_view encodedSig = token.substr(dot2 + 1);
    if (encodedHeader.empty() || encodedPayload.empty() || encodedSig.empty()) {
        return std::nullopt;
    }

    const std::string signingInput =
        std::string(encodedHeader) + "." + std::string(encodedPayload);
    const std::string expectedSig = signHs256(signingInput);
    if (!Crypto::constantTimeEquals(encodedSig, expectedSig)) {
        return std::nullopt;
    }

    std::string headerJson;
    std::string payloadJson;
    if (!Crypto::base64UrlDecode(encodedHeader, headerJson) ||
        !Crypto::base64UrlDecode(encodedPayload, payloadJson)) {
        return std::nullopt;
    }

    Json::Value header;
    Json::Value payload;
    if (!parseJsonObject(headerJson, header) || !parseJsonObject(payloadJson, payload)) {
        return std::nullopt;
    }

    if (header["alg"].asString() != "HS256" || header["typ"].asString() != "JWT") {
        return std::nullopt;
    }
    if (payload["type"].asString() != "access") {
        return std::nullopt;
    }
    if (!payload["sub"].isString() || !payload["email"].isString() ||
        !payload["exp"].isInt64() || !payload["iat"].isInt64()) {
        return std::nullopt;
    }

    const std::int64_t now = nowEpochSeconds.value_or(currentEpochSeconds());
    const std::int64_t exp = payload["exp"].asInt64();
    const std::int64_t iat = payload["iat"].asInt64();
    if (now >= exp) {
        return std::nullopt;
    }

    std::uint64_t userId = 0;
    try {
        const std::string sub = payload["sub"].asString();
        std::size_t pos = 0;
        userId = std::stoull(sub, &pos, 10);
        if (pos != sub.size() || userId == 0) {
            return std::nullopt;
        }
    } catch (const std::exception&) {
        return std::nullopt;
    }

    AccessTokenClaims claims;
    claims.userId = userId;
    claims.email = payload["email"].asString();
    claims.tokenType = "access";
    claims.issuedAt = iat;
    claims.expiresAt = exp;
    return claims;
}

}  // namespace restaurant::utils
