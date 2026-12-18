#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace restaurant::utils {

/**
 * Cryptographic primitives backed by OpenSSL.
 */
class Crypto {
public:
    /**
     * Generate a cryptographically random token encoded as lowercase hex.
     * Throws std::runtime_error on CSPRNG failure.
     */
    static std::string generateRandomTokenHex(std::size_t numBytes = 32);

    /**
     * Compute lowercase hex-encoded SHA-256 digest of input.
     */
    static std::string sha256Hex(std::string_view input);

    /**
     * Compute lowercase hex-encoded HMAC-SHA256 digest of data using key.
     */
    static std::string hmacSha256Hex(std::string_view key, std::string_view data);

    /**
     * Constant-time string comparison (prevents timing side channels).
     */
    static bool constantTimeEquals(std::string_view lhs, std::string_view rhs);

    /**
     * Base64URL encode/decode without '=' padding (RFC 7515 / JWT).
     */
    static std::string base64UrlEncode(std::string_view input);
    static bool base64UrlDecode(std::string_view encoded, std::string& output);
};

}  // namespace restaurant::utils
