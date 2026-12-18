#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace restaurant::validators {

/**
 * Input validation and normalization helpers for authentication endpoints.
 */
class AuthValidator {
public:
    static std::string trim(std::string_view input);
    static std::string normalizeEmail(std::string_view email);

    static bool isValidName(std::string_view name, std::string& errorMessage);
    static bool isValidEmail(std::string_view normalizedEmail, std::string& errorMessage);
    static bool isValidPassword(std::string_view password, std::string& errorMessage);
    static bool isValidPhone(const std::optional<std::string>& phone, std::string& errorMessage);
    static bool isValidToken(std::string_view token, std::string& errorMessage);
};

}  // namespace restaurant::validators
