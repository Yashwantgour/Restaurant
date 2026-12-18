#pragma once

#include <string>
#include <string_view>

namespace restaurant::validators {

/**
 * Validation and normalization helpers for restaurant profile and settings updates.
 */
class RestaurantValidator {
public:
    static bool isValidRestaurantType(std::string_view type, std::string& errorMessage);
    static bool isValidAddress(std::string_view address, std::string& errorMessage);
    static bool isValidLogoUrl(std::string_view url, std::string& errorMessage);
    static bool isValidTimezone(std::string_view timezone, std::string& errorMessage);
    static bool normalizeAndValidateTaxRate(std::string_view rawRate,
                                            std::string& normalizedRate,
                                            std::string& errorMessage);
    static bool isValidSettingKey(std::string_view key, std::string& errorMessage);
    static bool isValidSettingValue(std::string_view value, std::string& errorMessage);
};

}  // namespace restaurant::validators
