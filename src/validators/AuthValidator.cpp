#include "validators/AuthValidator.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace restaurant::validators {

std::string AuthValidator::trim(std::string_view input) {
    std::size_t start = 0;
    while (start < input.size() &&
           std::isspace(static_cast<unsigned char>(input[start])) != 0) {
        ++start;
    }
    std::size_t end = input.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(input[end - 1])) != 0) {
        --end;
    }
    return std::string(input.substr(start, end - start));
}

std::string AuthValidator::normalizeEmail(std::string_view email) {
    std::string cleaned = trim(email);
    std::transform(cleaned.begin(), cleaned.end(), cleaned.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return cleaned;
}

bool AuthValidator::isValidName(std::string_view name, std::string& errorMessage) {
    const std::string cleaned = trim(name);
    if (cleaned.size() < 2 || cleaned.size() > 150) {
        errorMessage = "Name must be between 2 and 150 characters";
        return false;
    }
    return true;
}

bool AuthValidator::isValidEmail(std::string_view normalizedEmail, std::string& errorMessage) {
    if (normalizedEmail.empty() || normalizedEmail.size() > 255) {
        errorMessage = "Email must be between 1 and 255 characters";
        return false;
    }
    for (unsigned char ch : normalizedEmail) {
        if (std::iscntrl(ch) != 0 || std::isspace(ch) != 0) {
            errorMessage = "Email contains invalid characters";
            return false;
        }
    }
    const auto atPos = normalizedEmail.find('@');
    if (atPos == std::string_view::npos || atPos == 0 ||
        atPos + 1 >= normalizedEmail.size() ||
        normalizedEmail.find('@', atPos + 1) != std::string_view::npos) {
        errorMessage = "Email format is invalid";
        return false;
    }
    const std::string_view domain = normalizedEmail.substr(atPos + 1);
    const auto dotPos = domain.find('.');
    if (domain.size() < 3 || dotPos == std::string_view::npos || dotPos == 0 ||
        dotPos == domain.size() - 1 || domain.find("..") != std::string_view::npos) {
        errorMessage = "Email domain is invalid";
        return false;
    }
    return true;
}

bool AuthValidator::isValidPassword(std::string_view password, std::string& errorMessage) {
    if (password.size() < 8 || password.size() > 128) {
        errorMessage = "Password must be between 8 and 128 characters";
        return false;
    }
    bool hasLetter = false;
    bool hasDigit = false;
    for (unsigned char ch : password) {
        if (std::isalpha(ch) != 0) {
            hasLetter = true;
        } else if (std::isdigit(ch) != 0) {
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
    if (!phone.has_value() || phone->empty()) {
        return true;
    }
    const std::string cleaned = trim(*phone);
    if (cleaned.size() < 6 || cleaned.size() > 32) {
        errorMessage = "Phone number must be between 6 and 32 characters";
        return false;
    }
    for (unsigned char ch : cleaned) {
        if (std::isdigit(ch) == 0 && ch != '+' && ch != '-' && ch != ' ' && ch != '(' &&
            ch != ')') {
            errorMessage = "Phone number contains invalid characters";
            return false;
        }
    }
    return true;
}

bool AuthValidator::isValidToken(std::string_view token, std::string& errorMessage) {
    if (token.size() < 16 || token.size() > 256) {
        errorMessage = "Token format is invalid";
        return false;
    }
    for (unsigned char ch : token) {
        if (std::isalnum(ch) == 0 && ch != '-' && ch != '_') {
            errorMessage = "Token format is invalid";
            return false;
        }
    }
    return true;
}

}  // namespace restaurant::validators
