#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace restaurant::validators {

/**
 * Input validation and normalization helpers for authentication and tenant fields.
 *
 * Text-encoding rules:
 * - Names and restaurant names accept valid UTF-8 (rejecting control characters
 *   and malformed UTF-8) with lengths enforced by minimum Unicode code points and
 *   maximum UTF-8 byte length matching database column limits.
 * - Passwords accept printable UTF-8 (rejecting control characters and invalid UTF-8)
 *   and require at least one ASCII letter and one ASCII digit.
 * - Emails, phones, tokens, slugs, and currency codes enforce ASCII-only rules.
 */
class AuthValidator {
public:
    static constexpr std::size_t kMinNameLength = 2;
    static constexpr std::size_t kMaxNameLength = 150;
    static constexpr std::size_t kMinRestaurantNameLength = 2;
    static constexpr std::size_t kMaxRestaurantNameLength = 180;
    static constexpr std::size_t kMinSlugLength = 2;
    static constexpr std::size_t kMaxSlugLength = 120;
    static constexpr std::size_t kMinPasswordLength = 8;
    static constexpr std::size_t kMaxPasswordLength = 128;
    static constexpr std::size_t kMaxEmailLength = 254;
    static constexpr std::size_t kMinPhoneLength = 6;
    static constexpr std::size_t kMaxPhoneLength = 32;
    static constexpr std::size_t kMinPhoneDigits = 6;
    static constexpr std::size_t kMaxPhoneDigits = 15;
    static constexpr std::size_t kMinTokenLength = 16;
    static constexpr std::size_t kMaxTokenLength = 256;

    static std::string trim(std::string_view input);
    static std::string normalizeEmail(std::string_view email);
    static std::string slugify(std::string_view input);

    static bool isValidName(std::string_view name, std::string& errorMessage);
    static bool isValidEmail(std::string_view normalizedEmail, std::string& errorMessage);
    static bool isValidPassword(std::string_view password, std::string& errorMessage);
    static bool isValidPhone(const std::optional<std::string>& phone, std::string& errorMessage);
    static bool isValidToken(std::string_view token, std::string& errorMessage);
    static bool isValidRestaurantName(std::string_view name, std::string& errorMessage);
    static bool isValidSlug(std::string_view slug, std::string& errorMessage);
    static bool isValidCurrency(std::string_view currency, std::string& errorMessage);
};

}  // namespace restaurant::validators
