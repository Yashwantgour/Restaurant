#include "validators/MenuValidator.h"

#include "validators/AuthValidator.h"
#include "validators/RestaurantValidator.h"

#include <algorithm>
#include <array>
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

constexpr bool isAsciiHexDigit(unsigned char ch) noexcept {
    return isAsciiDigit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

constexpr bool isAsciiAlnum(unsigned char ch) noexcept {
    return isAsciiDigit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

constexpr char toLowerAscii(unsigned char ch) noexcept {
    if (ch >= 'A' && ch <= 'Z') {
        return static_cast<char>(ch - 'A' + 'a');
    }
    return static_cast<char>(ch);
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
        // Reject C1 control characters and Unicode bidirectional override controls.
        if ((cp >= 0x80U && cp <= 0x9FU) || (cp >= 0x202AU && cp <= 0x202EU) ||
            (cp >= 0x2066U && cp <= 0x2069U)) {
            return false;
        }
        if (!allowNewlinesAndTabs && (cp == 0x2028U || cp == 0x2029U)) {
            return false;
        }
        i += seqLen;
    }
    return true;
}

bool hasMeaningfulText(std::string_view text) noexcept {
    for (const unsigned char ch : text) {
        if (isAsciiAlnum(ch) || ch >= 0x80U) {
            return true;
        }
    }
    return false;
}

bool isWordBoundaryBefore(std::string_view text, std::size_t pos) noexcept {
    if (pos == 0) {
        return true;
    }
    const auto prev = static_cast<unsigned char>(text[pos - 1]);
    return !isAsciiAlnum(prev) && prev != '_';
}

bool startsWithWordCall(std::string_view lower, std::string_view word) noexcept {
    std::size_t pos = 0;
    while ((pos = lower.find(word, pos)) != std::string_view::npos) {
        if (isWordBoundaryBefore(lower, pos)) {
            std::size_t after = pos + word.size();
            while (after < lower.size() &&
                   (lower[after] == ' ' || lower[after] == '\t')) {
                ++after;
            }
            if (after < lower.size() && lower[after] == '(') {
                return true;
            }
        }
        ++pos;
    }
    return false;
}

bool containsUnsafeMarkupOrScript(std::string_view text) {
    // 1. Direct angle brackets or fullwidth angle brackets (<, >, U+FF1C, U+FF1E).
    if (text.find('<') != std::string_view::npos || text.find('>') != std::string_view::npos ||
        text.find("\xEF\xBC\x9C") != std::string_view::npos ||
        text.find("\xEF\xBC\x9E") != std::string_view::npos) {
        return true;
    }

    std::string lower;
    lower.reserve(text.size());
    std::string compactLower;
    compactLower.reserve(text.size());
    for (const unsigned char ch : text) {
        const char lc = toLowerAscii(ch);
        lower.push_back(lc);
        if (ch > ' ' && ch != 0x7FU) {
            compactLower.push_back(lc);
        }
    }

    // 2. HTML entity forms used to smuggle angle brackets (&lt;, &gt;, &#60;, &#x3c;).
    if (lower.find("&lt;") != std::string::npos || lower.find("&gt;") != std::string::npos) {
        return true;
    }
    std::size_t ampPos = 0;
    while ((ampPos = lower.find("&#", ampPos)) != std::string::npos) {
        std::size_t p = ampPos + 2;
        if (p < lower.size() && lower[p] == 'x') {
            ++p;
            if (p < lower.size() && isAsciiHexDigit(static_cast<unsigned char>(lower[p]))) {
                return true;
            }
        } else if (p < lower.size() && isAsciiDigit(static_cast<unsigned char>(lower[p]))) {
            return true;
        }
        ampPos += 2;
    }

    // 3. Dangerous URI schemes even when obfuscated with whitespace (e.g., "java script:").
    static constexpr std::array<std::string_view, 6> kDangerousSchemes = {
        "javascript:", "vbscript:", "data:text/html",
        "data:text/javascript", "data:application/xhtml", "data:image/svg+xml"};
    for (const auto scheme : kDangerousSchemes) {
        if (compactLower.find(scheme) != std::string::npos) {
            return true;
        }
    }

    // 4. Inline DOM event handlers (e.g., onerror=..., onload = ...).
    static constexpr std::array<std::string_view, 40> kDomEventHandlers = {
        "onabort",         "onanimationend",  "onanimationstart", "onauxclick",
        "onbeforeunload",  "onblur",          "onchange",         "onclick",
        "oncontextmenu",   "oncopy",          "ondblclick",       "ondrag",
        "ondrop",          "onerror",         "onfocus",          "onfocusin",
        "onhashchange",    "oninput",         "oninvalid",        "onkeydown",
        "onkeypress",      "onkeyup",         "onload",           "onloadeddata",
        "onmessage",       "onmousedown",     "onmouseenter",     "onmousemove",
        "onmouseout",      "onmouseover",     "onmouseup",        "onpageshow",
        "onpaste",         "onpointerover",   "onreset",          "onresize",
        "onscroll",        "onsubmit",        "ontoggle",         "ontransitionend"};
    for (const auto handler : kDomEventHandlers) {
        std::size_t pos = 0;
        while ((pos = lower.find(handler, pos)) != std::string::npos) {
            if (isWordBoundaryBefore(lower, pos)) {
                std::size_t after = pos + handler.size();
                while (after < lower.size() &&
                       (lower[after] == ' ' || lower[after] == '\t')) {
                    ++after;
                }
                if (after < lower.size() && lower[after] == '=') {
                    return true;
                }
            }
            ++pos;
        }
    }

    // 5. Common script execution sinks in attribute/expression payloads.
    if (startsWithWordCall(lower, "eval") || startsWithWordCall(lower, "expression")) {
        return true;
    }
    static constexpr std::array<std::string_view, 4> kDomSinks = {
        "document.cookie", "document.write", "document.domain", "window.location"};
    for (const auto sink : kDomSinks) {
        if (compactLower.find(sink) != std::string::npos) {
            return true;
        }
    }

    return false;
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
    if (!hasMeaningfulText(cleaned)) {
        errorMessage = charErr;
        return false;
    }
    if (containsUnsafeMarkupOrScript(cleaned)) {
        errorMessage = "Input must not contain HTML tags or script expressions";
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
    if (containsUnsafeMarkupOrScript(description)) {
        errorMessage = "Description must not contain HTML tags or script expressions";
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
