#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace restaurant::validators {

/**
 * Input validation and normalization helpers for menu categories, items,
 * variants, add-ons, and decimal pricing.
 */
class MenuValidator {
public:
    static constexpr std::size_t kMinNameLength = 2;
    static constexpr std::size_t kMaxCategoryNameLength = 120;
    static constexpr std::size_t kMaxItemNameLength = 160;
    static constexpr std::size_t kMaxOptionNameLength = 100;
    static constexpr std::size_t kMaxDescriptionLength = 2000;

    static bool isValidCategoryName(std::string_view name, std::string& errorMessage);
    static bool isValidItemName(std::string_view name, std::string& errorMessage);
    static bool isValidOptionName(std::string_view name, std::string& errorMessage);
    static bool isValidDescription(std::string_view description, std::string& errorMessage);
    static bool isValidImageUrl(std::string_view url, std::string& errorMessage);
    static bool isValidAvailabilityStatus(std::string_view status, std::string& errorMessage);
    static bool isValidDietaryLabel(std::string_view label, std::string& errorMessage);
    static bool normalizeDecimalMoney(std::string_view raw,
                                    bool allowNegative,
                                    std::string& normalized,
                                    std::string& errorMessage);
};

}  // namespace restaurant::validators
