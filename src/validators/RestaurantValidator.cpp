#include "validators/RestaurantValidator.h"

#include "validators/AuthValidator.h"

#include <cctype>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>

namespace restaurant::validators {

bool RestaurantValidator::isValidRestaurantType(std::string_view type,
                                                std::string& errorMessage) {
    const std::string cleaned = AuthValidator::trim(type);
    if (cleaned.size() < 2 || cleaned.size() > 80) {
        errorMessage = "Restaurant type must be between 2 and 80 characters";
        return false;
    }
    return true;
}

bool RestaurantValidator::isValidAddress(std::string_view address, std::string& errorMessage) {
    if (address.size() > 500) {
        errorMessage = "Address must be at most 500 characters";
        return false;
    }
    return true;
}

bool RestaurantValidator::isValidLogoUrl(std::string_view url, std::string& errorMessage) {
    const std::string cleaned = AuthValidator::trim(url);
    if (cleaned.empty()) {
        return true;
    }
    if (cleaned.size() > 500) {
        errorMessage = "Logo URL must be at most 500 characters";
        return false;
    }
    for (unsigned char ch : cleaned) {
        if (std::iscntrl(ch) != 0 || std::isspace(ch) != 0) {
            errorMessage = "Logo URL contains invalid whitespace or control characters";
            return false;
        }
    }
    if (cleaned.rfind("https://", 0) != 0 && cleaned.rfind("http://", 0) != 0 &&
        cleaned.front() != '/') {
        errorMessage = "Logo URL must start with https://, http://, or /";
        return false;
    }
    return true;
}

bool RestaurantValidator::isValidTimezone(std::string_view timezone, std::string& errorMessage) {
    const std::string cleaned = AuthValidator::trim(timezone);
    if (cleaned.empty() || cleaned.size() > 64) {
        errorMessage = "Timezone must be between 1 and 64 characters";
        return false;
    }
    for (unsigned char ch : cleaned) {
        if (std::isalnum(ch) == 0 && ch != '/' && ch != '_' && ch != '-' && ch != '+' &&
            ch != ':') {
            errorMessage = "Timezone contains invalid characters";
            return false;
        }
    }
    return true;
}

bool RestaurantValidator::normalizeAndValidateTaxRate(std::string_view rawRate,
                                                      std::string& normalizedRate,
                                                      std::string& errorMessage) {
    const std::string cleaned = AuthValidator::trim(rawRate);
    if (cleaned.empty()) {
        errorMessage = "Tax rate must not be empty";
        return false;
    }

    std::size_t dotPos = std::string::npos;
    for (std::size_t i = 0; i < cleaned.size(); ++i) {
        const char ch = cleaned[i];
        if (ch == '.') {
            if (dotPos != std::string::npos) {
                errorMessage = "Tax rate format is invalid";
                return false;
            }
            dotPos = i;
        } else if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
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
    if (key.empty() || key.size() > 100) {
        errorMessage = "Setting key must be between 1 and 100 characters";
        return false;
    }
    for (unsigned char ch : key) {
        if (std::isalnum(ch) == 0 && ch != '_' && ch != '.' && ch != '-') {
            errorMessage =
                "Setting key may contain only alphanumeric characters, '.', '_', and '-'";
            return false;
        }
    }
    return true;
}

bool RestaurantValidator::isValidSettingValue(std::string_view value, std::string& errorMessage) {
    if (value.size() > 1000) {
        errorMessage = "Setting value must be at most 1000 characters";
        return false;
    }
    return true;
}

}  // namespace restaurant::validators
