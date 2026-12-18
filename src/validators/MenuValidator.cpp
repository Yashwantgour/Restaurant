#include "validators/MenuValidator.h"

#include "validators/AuthValidator.h"
#include "validators/RestaurantValidator.h"

#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>

namespace restaurant::validators {
namespace {

constexpr bool isAsciiDigit(unsigned char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

bool isValidUtf8Text(std::string_view text, bool allowNewlinesAndTabs) noexcept {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto b0 = static_cast<unsigned char>(text[i]);
        if (b0 < 0x80U) {
            if (b0 == 0x7FU) {
                return false;
            }
            if (b0 < 0x20U) {
                if (!(allowNewlinesAndTabs && (b0 == '\n' || b0 == '\r' || b0 == '\t'))) {
                    return false;
                }
            }
            ++i;
            continue;
        }

        std::size_t seqLen = 0;
        std::uint32_t cp = 0;
        std::uint32_t minCp = 0;
        if ((b0 & 0xE0U) == 0xC0U) {
            seqLen = 2;
            cp = b0 & 0x1FU;
            minCp = 0x80U;
        } else if ((b0 & 0xF0U) == 0xE0U) {
            seqLen = 3;
            cp = b0 & 0x0FU;
            minCp = 0x800U;
        } else if ((b0 & 0xF8U) == 0xF0U) {
            seqLen = 4;
            cp = b0 & 0x07U;
            minCp = 0x10000U;
        } else {
            return false;
        }

        if (i + seqLen > text.size()) {
            return false;
        }
        for (std::size_t j = 1; j < seqLen; ++j) {
            const auto cont = static_cast<unsigned char>(text[i + j]);
            if ((cont & 0xC0U) != 0x80U) {
                return false;
            }
            cp = (cp << 6U) | (cont & 0x3FU);
        }
        if (cp < minCp || (cp >= 0xD800U && cp <= 0xDFFFU) || cp > 0x10FFFFU) {
            return false;
        }
        i += seqLen;
    }
    return true;
}

bool validateBoundedTitle(std::string_view raw,
                          std::size_t minBytes,
                          std::size_t maxBytes,
                          const char* lenErr,
                          const char* charErr,
                          std::string& errorMessage) {
    errorMessage.clear();
    const std::string cleaned = AuthValidator::trim(raw);
    if (cleaned.size() < minBytes || cleaned.size() > maxBytes) {
        errorMessage = lenErr;
        return false;
    }
    if (!isValidUtf8Text(cleaned, false)) {
        errorMessage = charErr;
        return false;
    }
    return true;
}

}  // namespace

bool MenuValidator::isValidCategoryName(std::string_view name, std::string& errorMessage) {
    return validateBoundedTitle(name, kMinNameLength, kMaxCategoryNameLength,
                                "Category name must be between 2 and 120 characters",
                                "Category name contains invalid characters", errorMessage);
}

bool MenuValidator::isValidItemName(std::string_view name, std::string& errorMessage) {
    return validateBoundedTitle(name, kMinNameLength, kMaxItemNameLength,
                                "Menu item name must be between 2 and 160 characters",
                                "Menu item name contains invalid characters", errorMessage);
}

bool MenuValidator::isValidOptionName(std::string_view name, std::string& errorMessage) {
    return validateBoundedTitle(name, 1, kMaxOptionNameLength,
                                "Option name must be between 1 and 100 characters",
                                "Option name contains invalid characters", errorMessage);
}

bool MenuValidator::isValidDescription(std::string_view description, std::string& errorMessage) {
    errorMessage.clear();
    if (description.size() > kMaxDescriptionLength) {
        errorMessage = "Description must be at most 2000 characters";
        return false;
    }
    if (!isValidUtf8Text(description, true)) {
        errorMessage = "Description contains invalid characters";
        return false;
    }
    return true;
}

bool MenuValidator::isValidImageUrl(std::string_view url, std::string& errorMessage) {
    return RestaurantValidator::isValidLogoUrl(url, errorMessage);
}

bool MenuValidator::isValidAvailabilityStatus(std::string_view status, std::string& errorMessage) {
    errorMessage.clear();
    if (status == "AVAILABLE" || status == "UNAVAILABLE" || status == "OUT_OF_STOCK") {
        return true;
    }
    errorMessage = "Availability status must be AVAILABLE, UNAVAILABLE, or OUT_OF_STOCK";
    return false;
}

bool MenuValidator::isValidDietaryLabel(std::string_view label, std::string& errorMessage) {
    errorMessage.clear();
    if (label == "VEG" || label == "NON_VEG" || label == "VEGAN" ||
        label == "EGG" || label == "OTHER") {
        return true;
    }
    errorMessage = "Dietary label must be VEG, NON_VEG, VEGAN, EGG, or OTHER";
    return false;
}

bool MenuValidator::normalizeDecimalMoney(std::string_view raw,
                                          bool allowNegative,
                                          std::string& normalized,
                                          std::string& errorMessage) {
    errorMessage.clear();
    std::string cleaned = AuthValidator::trim(raw);
    if (cleaned.empty()) {
        errorMessage = "Monetary amount must not be empty";
        return false;
    }

    bool negative = false;
    if (cleaned.front() == '-') {
        if (!allowNegative) {
            errorMessage = "Monetary amount must not be negative";
            return false;
        }
        negative = true;
        cleaned.erase(cleaned.begin());
    } else if (cleaned.front() == '+') {
        cleaned.erase(cleaned.begin());
    }

    if (cleaned.empty()) {
        errorMessage = "Monetary amount format is invalid";
        return false;
    }

    std::size_t dotPos = std::string::npos;
    for (std::size_t i = 0; i < cleaned.size(); ++i) {
        const auto ch = static_cast<unsigned char>(cleaned[i]);
        if (ch == '.') {
            if (dotPos != std::string::npos) {
                errorMessage = "Monetary amount format is invalid";
                return false;
            }
            dotPos = i;
        } else if (!isAsciiDigit(ch)) {
            errorMessage = "Monetary amount must be a decimal number";
            return false;
        }
    }

    const std::string intPart =
        (dotPos == std::string::npos) ? cleaned : cleaned.substr(0, dotPos);
    const std::string fracPart =
        (dotPos == std::string::npos) ? "" : cleaned.substr(dotPos + 1);

    if (intPart.empty() || intPart.size() > 9 || fracPart.size() > 2) {
        errorMessage = "Monetary amount exceeds DECIMAL(12,2) precision";
        return false;
    }
    if (dotPos != std::string::npos && fracPart.empty()) {
        errorMessage = "Monetary amount format is invalid";
        return false;
    }

    const std::uint64_t whole = std::stoull(intPart);
    std::uint64_t cents = 0;
    if (fracPart.size() == 1) {
        cents = std::stoull(fracPart) * 10U;
    } else if (fracPart.size() == 2) {
        cents = std::stoull(fracPart);
    }

    std::ostringstream oss;
    if (negative && (whole > 0 || cents > 0)) {
        oss << '-';
    }
    oss << whole << '.' << std::setw(2) << std::setfill('0') << cents;
    normalized = oss.str();
    return true;
}

}  // namespace restaurant::validators
