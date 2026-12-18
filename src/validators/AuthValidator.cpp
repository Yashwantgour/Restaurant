#include "validators/AuthValidator.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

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

constexpr char toAsciiLower(unsigned char ch) noexcept {
    if (ch >= 'A' && ch <= 'Z') {
        return static_cast<char>(ch - 'A' + 'a');
    }
    return static_cast<char>(ch);
}

constexpr bool isAllowedEmailLocalChar(unsigned char ch) noexcept {
    if (isAsciiAlnum(ch)) {
        return true;
    }
    switch (ch) {
        case '.':
        case '!':
        case '#':
        case '$':
        case '%':
        case '&':
        case '\'':
        case '*':
        case '+':
        case '-':
        case '/':
        case '=':
        case '?':
        case '^':
        case '_':
        case '`':
        case '{':
        case '|':
        case '}':
        case '~':
            return true;
        default:
            return false;
    }
}

/**
 * Validates strict UTF-8 encoding and optionally rejects ASCII control bytes
 * (0x00..0x1F, 0x7F). Returns the Unicode code point count on success.
 */
std::optional<std::size_t> countValidUtf8CodePoints(std::string_view text,
                                                     bool rejectControls) noexcept {
    std::size_t codePoints = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        const auto b0 = static_cast<unsigned char>(text[i]);
        if (b0 < 0x80U) {
            if (rejectControls && (b0 < 0x20U || b0 == 0x7FU)) {
                return std::nullopt;
            }
            ++i;
            ++codePoints;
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
            return std::nullopt;
        }

        if (i + seqLen > text.size()) {
            return std::nullopt;
        }

        for (std::size_t j = 1; j < seqLen; ++j) {
            const auto cont = static_cast<unsigned char>(text[i + j]);
            if ((cont & 0xC0U) != 0x80U) {
                return std::nullopt;
            }
            cp = (cp << 6U) | (cont & 0x3FU);
        }

        // Reject overlong encodings, UTF-16 surrogates, and out-of-range code points
        if (cp < minCp || (cp >= 0xD800U && cp <= 0xDFFFU) || cp > 0x10FFFFU) {
            return std::nullopt;
        }

        i += seqLen;
        ++codePoints;
    }
    return codePoints;
}

bool isValidDisplayText(std::string_view raw,
                        std::size_t minCodePoints,
                        std::size_t maxBytes,
                        const char* lengthError,
                        const char* invalidCharsError,
                        std::string& errorMessage) {
    errorMessage.clear();
    const std::string cleaned = AuthValidator::trim(raw);
    if (cleaned.size() > maxBytes) {
        errorMessage = lengthError;
        return false;
    }
    const auto codePoints = countValidUtf8CodePoints(cleaned, true);
    if (!codePoints.has_value()) {
        errorMessage = invalidCharsError;
        return false;
    }
    if (*codePoints < minCodePoints) {
        errorMessage = lengthError;
        return false;
    }
    return true;
}

bool isValidDomainLabel(std::string_view label) noexcept {
    if (label.empty() || label.size() > 63) {
        return false;
    }
    const auto first = static_cast<unsigned char>(label.front());
    const auto last = static_cast<unsigned char>(label.back());
    if (!isAsciiAlnum(first) || !isAsciiAlnum(last)) {
        return false;
    }
    for (unsigned char ch : label) {
        if (!isAsciiAlnum(ch) && ch != '-') {
            return false;
        }
    }
    return true;
}

}  // namespace

std::string AuthValidator::trim(std::string_view input) {
    std::size_t start = 0;
    while (start < input.size() && isAsciiSpace(static_cast<unsigned char>(input[start]))) {
        ++start;
    }
    std::size_t end = input.size();
    while (end > start && isAsciiSpace(static_cast<unsigned char>(input[end - 1]))) {
        --end;
    }
    return std::string(input.substr(start, end - start));
}

std::string AuthValidator::normalizeEmail(std::string_view email) {
    std::string cleaned = trim(email);
    for (char& ch : cleaned) {
        ch = toAsciiLower(static_cast<unsigned char>(ch));
    }
    return cleaned;
}

std::string AuthValidator::slugify(std::string_view input) {
    std::string out;
    out.reserve(input.size() < kMaxSlugLength ? input.size() : kMaxSlugLength);
    bool lastWasHyphen = true;
    for (unsigned char ch : input) {
        if (isAsciiAlnum(ch)) {
            out.push_back(toAsciiLower(ch));
            lastWasHyphen = false;
        } else if (!lastWasHyphen) {
            out.push_back('-');
            lastWasHyphen = true;
        }
        if (out.size() >= kMaxSlugLength) {
            break;
        }
    }
    while (!out.empty() && out.back() == '-') {
        out.pop_back();
    }
    return out;
}

bool AuthValidator::isValidName(std::string_view name, std::string& errorMessage) {
    return isValidDisplayText(name, kMinNameLength, kMaxNameLength,
                              "Name must be between 2 and 150 characters",
                              "Name contains invalid characters", errorMessage);
}

bool AuthValidator::isValidEmail(std::string_view normalizedEmail, std::string& errorMessage) {
    errorMessage.clear();
    if (normalizedEmail.empty() || normalizedEmail.size() > kMaxEmailLength) {
        errorMessage = "Email must be between 1 and 254 characters";
        return false;
    }

    std::size_t atPos = std::string_view::npos;
    for (std::size_t i = 0; i < normalizedEmail.size(); ++i) {
        const auto ch = static_cast<unsigned char>(normalizedEmail[i]);
        if (ch == '@') {
            if (atPos != std::string_view::npos) {
                errorMessage = "Email format is invalid";
                return false;
            }
            atPos = i;
        } else if (isAsciiSpace(ch) || ch < 0x20U || ch >= 0x7FU) {
            errorMessage = "Email contains invalid characters";
            return false;
        }
    }

    if (atPos == std::string_view::npos || atPos == 0 ||
        atPos + 1 >= normalizedEmail.size()) {
        errorMessage = "Email format is invalid";
        return false;
    }

    const std::string_view local = normalizedEmail.substr(0, atPos);
    if (local.size() > 64 || local.front() == '.' || local.back() == '.') {
        errorMessage = "Email local-part is invalid";
        return false;
    }
    bool prevDot = false;
    for (unsigned char ch : local) {
        if (!isAllowedEmailLocalChar(ch)) {
            errorMessage = "Email local-part contains invalid characters";
            return false;
        }
        if (ch == '.') {
            if (prevDot) {
                errorMessage = "Email local-part is invalid";
                return false;
            }
            prevDot = true;
        } else {
            prevDot = false;
        }
    }

    const std::string_view domain = normalizedEmail.substr(atPos + 1);
    if (domain.size() < 3 || domain.size() > 253) {
        errorMessage = "Email domain is invalid";
        return false;
    }

    std::size_t labelCount = 0;
    std::size_t pos = 0;
    std::string_view lastLabel;
    while (pos <= domain.size()) {
        const std::size_t nextDot = domain.find('.', pos);
        const std::size_t end = nextDot == std::string_view::npos ? domain.size() : nextDot;
        const std::string_view label = domain.substr(pos, end - pos);
        if (!isValidDomainLabel(label)) {
            errorMessage = "Email domain is invalid";
            return false;
        }
        ++labelCount;
        lastLabel = label;
        if (nextDot == std::string_view::npos) {
            break;
        }
        pos = nextDot + 1;
    }

    if (labelCount < 2 || lastLabel.size() < 2) {
        errorMessage = "Email domain is invalid";
        return false;
    }
    bool tldHasAlpha = false;
    for (unsigned char ch : lastLabel) {
        if (isAsciiAlpha(ch)) {
            tldHasAlpha = true;
            break;
        }
    }
    if (!tldHasAlpha) {
        errorMessage = "Email domain is invalid";
        return false;
    }

    return true;
}

bool AuthValidator::isValidPassword(std::string_view password, std::string& errorMessage) {
    errorMessage.clear();
    if (password.size() < kMinPasswordLength || password.size() > kMaxPasswordLength) {
        errorMessage = "Password must be between 8 and 128 characters";
        return false;
    }
    if (!countValidUtf8CodePoints(password, true).has_value()) {
        errorMessage = "Password contains invalid characters";
        return false;
    }
    bool hasLetter = false;
    bool hasDigit = false;
    for (unsigned char ch : password) {
        if (isAsciiAlpha(ch)) {
            hasLetter = true;
        } else if (isAsciiDigit(ch)) {
            hasDigit = true;
        }
    }
    if (!hasLetter || !hasDigit) {
        errorMessage = "Password must contain at least one letter and one digit";
        return false;
    }
    return true;
}

bool AuthValidator::isValidPhone(const std::optional<std::string>& phone,
                                 std::string& errorMessage) {
    errorMessage.clear();
    if (!phone.has_value() || phone->empty()) {
        return true;
    }
    const std::string cleaned = trim(*phone);
    if (cleaned.size() < kMinPhoneLength || cleaned.size() > kMaxPhoneLength) {
        errorMessage = "Phone number must be between 6 and 32 characters";
        return false;
    }

    std::size_t digits = 0;
    int parenDepth = 0;
    for (std::size_t i = 0; i < cleaned.size(); ++i) {
        const auto ch = static_cast<unsigned char>(cleaned[i]);
        if (isAsciiDigit(ch)) {
            ++digits;
            continue;
        }
        if (ch == '+') {
            if (i != 0) {
                errorMessage = "Phone number '+' prefix is only allowed at the start";
                return false;
            }
            continue;
        }
        if (ch == '(') {
            ++parenDepth;
            continue;
        }
        if (ch == ')') {
            --parenDepth;
            if (parenDepth < 0) {
                errorMessage = "Phone number contains invalid characters";
                return false;
            }
            continue;
        }
        if (ch != '-' && ch != ' ') {
            errorMessage = "Phone number contains invalid characters";
            return false;
        }
    }

    if (parenDepth != 0 || digits < kMinPhoneDigits || digits > kMaxPhoneDigits) {
        errorMessage = "Phone number must contain 6 to 15 digits";
        return false;
    }
    return true;
}

bool AuthValidator::isValidToken(std::string_view token, std::string& errorMessage) {
    errorMessage.clear();
    if (token.size() < kMinTokenLength || token.size() > kMaxTokenLength) {
        errorMessage = "Token format is invalid";
        return false;
    }
    for (unsigned char ch : token) {
        if (!isAsciiAlnum(ch) && ch != '-' && ch != '_') {
            errorMessage = "Token format is invalid";
            return false;
        }
    }
    return true;
}

bool AuthValidator::isValidRestaurantName(std::string_view name, std::string& errorMessage) {
    return isValidDisplayText(name, kMinRestaurantNameLength, kMaxRestaurantNameLength,
                              "Restaurant name must be between 2 and 180 characters",
                              "Restaurant name contains invalid characters", errorMessage);
}

bool AuthValidator::isValidSlug(std::string_view slug, std::string& errorMessage) {
    errorMessage.clear();
    if (slug.size() < kMinSlugLength || slug.size() > kMaxSlugLength) {
        errorMessage = "Restaurant slug must be between 2 and 120 characters";
        return false;
    }
    if (slug.front() == '-' || slug.back() == '-') {
        errorMessage = "Restaurant slug must not start or end with a hyphen";
        return false;
    }
    bool prevHyphen = false;
    for (unsigned char ch : slug) {
        const bool isLowerAlnum = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        if (isLowerAlnum) {
            prevHyphen = false;
        } else if (ch == '-' && !prevHyphen) {
            prevHyphen = true;
        } else {
            errorMessage =
                "Restaurant slug may contain only lowercase letters, digits, and single hyphens";
            return false;
        }
    }
    return true;
}

bool AuthValidator::isValidCurrency(std::string_view currency, std::string& errorMessage) {
    errorMessage.clear();
    if (currency.size() != 3) {
        errorMessage = "Currency must be a 3-letter ISO code";
        return false;
    }
    for (unsigned char ch : currency) {
        if (ch < 'A' || ch > 'Z') {
            errorMessage = "Currency must be an uppercase 3-letter ISO code";
            return false;
        }
    }
    return true;
}

}  // namespace restaurant::validators

