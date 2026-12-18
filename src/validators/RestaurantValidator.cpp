#include "validators/RestaurantValidator.h"

#include "validators/AuthValidator.h"

#include <cstddef>
#include <iomanip>
#include <sstream>
#include <string>

namespace restaurant::validators {
namespace {

constexpr bool isAsciiSpace(unsigned char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
}

constexpr bool isAsciiAlpha(unsigned char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

constexpr bool isAsciiDigit(unsigned char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

constexpr bool isAsciiAlnum(unsigned char ch) noexcept {
    return isAsciiAlpha(ch) || isAsciiDigit(ch);
}

bool hasForbiddenControls(std::string_view text, bool allowNewlinesAndTabs) noexcept {
    for (unsigned char ch : text) {
        if (ch == 0x7FU) {
            return true;
        }
        if (ch < 0x20U) {
            if (allowNewlinesAndTabs && (ch == '\n' || ch == '\r' || ch == '\t')) {
                continue;
            }
            return true;
        }
    }
    return false;
}

}  // namespace

bool RestaurantValidator::isValidRestaurantType(std::string_view type,
                                                std::string& errorMessage) {
    errorMessage.clear();
    const std::string cleaned = AuthValidator::trim(type);
    if (cleaned.size() < 2 || cleaned.size() > 80) {
        errorMessage = "Restaurant type must be between 2 and 80 characters";
        return false;
    }
    if (hasForbiddenControls(cleaned, false)) {
        errorMessage = "Restaurant type contains invalid control characters";
        return false;
    }
    return true;
}

bool RestaurantValidator::isValidAddress(std::string_view address, std::string& errorMessage) {
    errorMessage.clear();
    if (address.size() > 500) {
        errorMessage = "Address must be at most 500 characters";
        return false;
    }
    if (hasForbiddenControls(address, true)) {
        errorMessage = "Address contains invalid control characters";
        return false;
    }
    return true;
}

bool RestaurantValidator::isValidLogoUrl(std::string_view url, std::string& errorMessage) {
    errorMessage.clear();
    const std::string cleaned = AuthValidator::trim(url);
    if (cleaned.empty()) {
        return true;
    }
    if (cleaned.size() > 500) {
        errorMessage = "Logo URL must be at most 500 characters";
        return false;
    }
    for (unsigned char ch : cleaned) {
        if (ch < 0x20U || ch == 0x7FU || isAsciiSpace(ch) || ch == '\\') {
            errorMessage = "Logo URL contains invalid characters or whitespace";
            return false;
        }
    }
    const bool isHttpUrl = cleaned.rfind("https://", 0) == 0 || cleaned.rfind("http://", 0) == 0;
    const bool isSafeRelativePath =
        cleaned.front() == '/' && (cleaned.size() == 1 || cleaned[1] != '/');
    if (!isHttpUrl && !isSafeRelativePath) {
        errorMessage = "Logo URL must start with https://, http://, or a single / path";
        return false;
    }
    return true;
}

bool RestaurantValidator::isValidTimezone(std::string_view timezone, std::string& errorMessage) {
    errorMessage.clear();
    const std::string cleaned = AuthValidator::trim(timezone);
    if (cleaned.empty() || cleaned.size() > 64) {
        errorMessage = "Timezone must be between 1 and 64 characters";
        return false;
    }
    for (unsigned char ch : cleaned) {
        if (!isAsciiAlnum(ch) && ch != '/' && ch != '_' && ch != '-' && ch != '+' && ch != ':') {
            errorMessage = "Timezone contains invalid characters";
            return false;
        }
    }
    return true;
}

bool RestaurantValidator::normalizeAndValidateTaxRate(std::string_view rawRate,
                                                      std::string& normalizedRate,
                                                      std::string& errorMessage) {
    errorMessage.clear();
    const std::string cleaned = AuthValidator::trim(rawRate);
    if (cleaned.empty()) {
        errorMessage = "Tax rate must not be empty";
        return false;
    }

    std::size_t dotPos = std::string::npos;
    for (std::size_t i = 0; i < cleaned.size(); ++i) {
        const auto ch = static_cast<unsigned char>(cleaned[i]);
        if (ch == '.') {
            if (dotPos != std::string::npos) {
                errorMessage = "Tax rate format is invalid";
                return false;
            }
            dotPos = i;
        } else if (!isAsciiDigit(ch)) {
            errorMessage = "Tax rate must be a non-negative decimal between 0 and 100";
            return false;
        }
    }

    const std::string intPart =
        (dotPos == std::string::npos) ? cleaned : cleaned.substr(0, dotPos);
    const std::string fracPart =
        (dotPos == std::string::npos) ? "" : cleaned.substr(dotPos + 1);

    if (intPart.empty() || intPart.size() > 3 || fracPart.size() > 2) {
        errorMessage = "Tax rate must have at most 2 decimal places between 0.00 and 100.00";
        return false;
    }
    if (dotPos != std::string::npos && fracPart.empty()) {
        errorMessage = "Tax rate format is invalid";
        return false;
    }

    const unsigned long whole = std::stoul(intPart);
    unsigned long cents = 0;
    if (fracPart.size() == 1) {
        cents = std::stoul(fracPart) * 10;
    } else if (fracPart.size() == 2) {
        cents = std::stoul(fracPart);
    }

    const unsigned long basisPoints = whole * 100 + cents;
    if (basisPoints > 10000) {
        errorMessage = "Tax rate must be between 0.00 and 100.00";
        return false;
    }

    std::ostringstream oss;
    oss << (basisPoints / 100) << '.' << std::setw(2) << std::setfill('0')
        << (basisPoints % 100);
    normalizedRate = oss.str();
    return true;
}

bool RestaurantValidator::isValidSettingKey(std::string_view key, std::string& errorMessage) {
    errorMessage.clear();
    if (key.empty() || key.size() > 100) {
        errorMessage = "Setting key must be between 1 and 100 characters";
        return false;
    }
    for (unsigned char ch : key) {
        if (!isAsciiAlnum(ch) && ch != '_' && ch != '.' && ch != '-') {
            errorMessage =
                "Setting key may contain only alphanumeric characters, '.', '_', and '-'";
            return false;
        }
    }
    return true;
}

bool RestaurantValidator::isValidSettingValue(std::string_view value, std::string& errorMessage) {
    errorMessage.clear();
    if (value.size() > 1000) {
        errorMessage = "Setting value must be at most 1000 characters";
        return false;
    }
    if (hasForbiddenControls(value, true)) {
        errorMessage = "Setting value contains invalid control characters";
        return false;
    }
    return true;
}

}  // namespace restaurant::validators
