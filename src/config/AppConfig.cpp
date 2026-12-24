#include "config/AppConfig.h"

#include <algorithm>
#include <bitset>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace restaurant::config {

namespace {

std::string trim(const std::string& s) {
    const auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return "";
    }
    const auto end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string stripQuotes(const std::string& value) {
    if (value.size() >= 2 &&
        ((value.front() == '"' && value.back() == '"') ||
         (value.front() == '\'' && value.back() == '\''))) {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

std::unordered_map<std::string, std::string> parseEnvFile(const std::string& path) {
    std::unordered_map<std::string, std::string> values;
    std::ifstream file(path);
    if (!file.is_open()) {
        return values;
    }

    std::string line;
    while (std::getline(file, line)) {
        const auto cleaned = trim(line);
        if (cleaned.empty() || cleaned.front() == '#') {
            continue;
        }
        const auto eqPos = cleaned.find('=');
        if (eqPos == std::string::npos) {
            continue;
        }
        const auto key = trim(cleaned.substr(0, eqPos));
        const auto val = stripQuotes(trim(cleaned.substr(eqPos + 1)));
        if (!key.empty()) {
            values.emplace(key, val);
        }
    }
    return values;
}

std::string getEnvOrFile(const char* name,
                         const std::unordered_map<std::string, std::string>& fileValues,
                         const std::string& fallback, bool allowEmptyEnv = false) {
    if (const char* envVal = std::getenv(name); envVal != nullptr && (allowEmptyEnv || envVal[0] != '\0')) {
        return std::string(envVal);
    }
    if (const auto it = fileValues.find(name); it != fileValues.end() && !it->second.empty()) {
        return it->second;
    }
    return fallback;
}

std::uint16_t parsePort(const std::string& raw, const std::string& fieldName) {
    if (raw.empty() || !std::all_of(raw.begin(), raw.end(),
                                    [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
        throw std::invalid_argument("Invalid port value for " + fieldName);
    }
    try {
        std::size_t pos = 0;
        const unsigned long parsed = std::stoul(raw, &pos, 10);
        if (pos != raw.size() || parsed == 0 || parsed > 65535) {
            throw std::invalid_argument(fieldName + " must be between 1 and 65535");
        }
        return static_cast<std::uint16_t>(parsed);
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const std::exception&) {
        throw std::invalid_argument("Invalid port value for " + fieldName);
    }
}

std::size_t parsePositiveSize(const std::string& raw, const std::string& fieldName) {
    if (raw.empty() || !std::all_of(raw.begin(), raw.end(),
                                    [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
        throw std::invalid_argument("Invalid integer value for " + fieldName);
    }
    try {
        std::size_t pos = 0;
        const unsigned long parsed = std::stoul(raw, &pos, 10);
        if (pos != raw.size() || parsed == 0) {
            throw std::invalid_argument(fieldName + " must be greater than 0");
        }
        return static_cast<std::size_t>(parsed);
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const std::exception&) {
        throw std::invalid_argument("Invalid integer value for " + fieldName);
    }
}

}  // namespace

bool isSecurePaymentWebhookSecret(std::string_view secret) {
    if (secret.size() < 32 || !std::all_of(secret.begin(), secret.end(), [](unsigned char ch) {
            return ch >= '!' && ch <= '~';
        })) {
        return false;
    }

    std::bitset<128> distinct;
    std::string folded;
    folded.reserve(secret.size());
    for (unsigned char ch : secret) {
        const char lower = static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch);
        distinct.set(static_cast<unsigned char>(lower));
        folded.push_back(lower);
    }
    if (distinct.count() < 12) {
        return false;
    }

    for (const std::string_view marker : {"changeme", "change_me", "change-me", "replace_me",
                                          "replace-me", "replaceme", "dev_only", "dev-only",
                                          "example", "placeholder", "your_secret", "your-secret",
                                          "development", "default", "dummy", "password",
                                          "abcdefghijklmnopqrstuvwxyz", "0123456789abcdef",
                                          "qwertyuiopasdfghjkl"}) {
        if (folded.find(marker) != std::string::npos) {
            return false;
        }
    }

    // Reject periodic values even if the repeated block has many distinct characters.
    const std::string_view normalized = folded;
    for (std::size_t period = 1; period <= normalized.size() / 2; ++period) {
        if (normalized.substr(period) == normalized.substr(0, normalized.size() - period)) {
            return false;
        }
    }
    return true;
}

AppConfig AppConfig::loadFromEnv(const std::string& envFilePath) {
    const auto fileValues = parseEnvFile(envFilePath);

    AppConfig cfg;
    cfg.appEnv = getEnvOrFile("APP_ENV", fileValues, cfg.appEnv);
    cfg.appHost = getEnvOrFile("APP_HOST", fileValues, cfg.appHost);
    cfg.appPort = parsePort(getEnvOrFile("APP_PORT", fileValues, "8080"), "APP_PORT");
    cfg.appThreads = parsePositiveSize(getEnvOrFile("APP_THREADS", fileValues, "4"), "APP_THREADS");

    cfg.logLevel = getEnvOrFile("LOG_LEVEL", fileValues, cfg.logLevel);
    std::transform(cfg.logLevel.begin(), cfg.logLevel.end(), cfg.logLevel.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

    cfg.dbHost = getEnvOrFile("DB_HOST", fileValues, cfg.dbHost);
    cfg.dbPort = parsePort(getEnvOrFile("DB_PORT", fileValues, "3306"), "DB_PORT");
    cfg.dbName = getEnvOrFile("DB_NAME", fileValues, cfg.dbName);
    cfg.dbUser = getEnvOrFile("DB_USER", fileValues, cfg.dbUser);
    cfg.dbPassword = getEnvOrFile("DB_PASSWORD", fileValues, "");
    if (cfg.appEnv == "production") {
        cfg.dbUser = getEnvOrFile("DB_RUNTIME_USER", fileValues, "", true);
        cfg.dbPassword = getEnvOrFile("DB_RUNTIME_PASSWORD", fileValues, "", true);
    }
    cfg.dbBillingUser = getEnvOrFile("DB_BILLING_USER", fileValues, "", true);
    cfg.dbBillingPassword = getEnvOrFile("DB_BILLING_PASSWORD", fileValues, "", true);
    cfg.dbMigrationUser = getEnvOrFile("DB_MIGRATION_USER", fileValues, "", true);
    cfg.dbPoolSize = parsePositiveSize(getEnvOrFile("DB_POOL_SIZE", fileValues, "10"), "DB_POOL_SIZE");
    cfg.dbTimeoutSeconds = parsePositiveSize(
        getEnvOrFile("DB_TIMEOUT_SECONDS", fileValues, "5"), "DB_TIMEOUT_SECONDS");

    cfg.jwtAccessSecret = getEnvOrFile(
        "JWT_ACCESS_SECRET", fileValues, "dev_only_jwt_access_secret_minimum_32_chars");
    cfg.jwtRefreshSecret = getEnvOrFile(
        "JWT_REFRESH_SECRET", fileValues, "dev_only_jwt_refresh_secret_minimum_32_chars");
    cfg.accessTokenTtlMinutes = static_cast<std::uint32_t>(parsePositiveSize(
        getEnvOrFile("ACCESS_TOKEN_TTL_MINUTES", fileValues, "15"), "ACCESS_TOKEN_TTL_MINUTES"));
    cfg.refreshTokenTtlDays = static_cast<std::uint32_t>(parsePositiveSize(
        getEnvOrFile("REFRESH_TOKEN_TTL_DAYS", fileValues, "30"), "REFRESH_TOKEN_TTL_DAYS"));
    cfg.authRateLimitPerMinute = parsePositiveSize(
        getEnvOrFile("AUTH_RATE_LIMIT_PER_MINUTE", fileValues, "20"), "AUTH_RATE_LIMIT_PER_MINUTE");

    cfg.frontendBaseUrl = getEnvOrFile("FRONTEND_BASE_URL", fileValues, cfg.frontendBaseUrl);
    cfg.corsAllowedOrigins = getEnvOrFile("CORS_ALLOWED_ORIGINS", fileValues, cfg.corsAllowedOrigins);
    cfg.smtp.host = getEnvOrFile("SMTP_HOST", fileValues, "", true);
    cfg.smtp.port = parsePort(getEnvOrFile("SMTP_PORT", fileValues, "587"), "SMTP_PORT");
    cfg.smtp.tlsMode = getEnvOrFile("SMTP_TLS_MODE", fileValues, cfg.smtp.tlsMode);
    cfg.smtp.fromAddress = getEnvOrFile("SMTP_FROM_ADDRESS", fileValues, "", true);
    cfg.smtp.username = getEnvOrFile("SMTP_USERNAME", fileValues, "", true);
    cfg.smtp.password = getEnvOrFile("SMTP_PASSWORD", fileValues, "", true);
    cfg.paymentWebhookSecret =
        getEnvOrFile("PAYMENT_WEBHOOK_SECRET", fileValues, cfg.paymentWebhookSecret, true);
    cfg.paymentProviderAccountId =
        getEnvOrFile("PAYMENT_PROVIDER_ACCOUNT_ID", fileValues, cfg.paymentProviderAccountId, true);

    cfg.validate();
    return cfg;
}

void AppConfig::validate() const {
    if (appHost.empty()) {
        throw std::invalid_argument("APP_HOST must not be empty");
    }
    if (appPort == 0) {
        throw std::invalid_argument("APP_PORT must be between 1 and 65535");
    }
    if (appThreads == 0) {
        throw std::invalid_argument("APP_THREADS must be greater than 0");
    }
    if (dbHost.empty()) {
        throw std::invalid_argument("DB_HOST must not be empty");
    }
    if (dbName.empty()) {
        throw std::invalid_argument("DB_NAME must not be empty");
    }
    if (dbUser.empty()) {
        throw std::invalid_argument("DB_USER must not be empty");
    }
    if (dbPoolSize == 0) {
        throw std::invalid_argument("DB_POOL_SIZE must be greater than 0");
    }
    if (dbTimeoutSeconds == 0) {
        throw std::invalid_argument("DB_TIMEOUT_SECONDS must be greater than 0");
    }
    if (!smtp.host.empty()) {
        if (smtp.host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") !=
                std::string::npos || smtp.fromAddress.empty()) {
            throw std::invalid_argument("SMTP requires a valid host and sender address");
        }
        if (smtp.tlsMode != "starttls" && smtp.tlsMode != "implicit" && smtp.tlsMode != "none") {
            throw std::invalid_argument("SMTP_TLS_MODE must be starttls, implicit or none");
        }
        if (smtp.username.empty() != smtp.password.empty()) {
            throw std::invalid_argument("SMTP_USERNAME and SMTP_PASSWORD must be configured together");
        }
        if (smtp.tlsMode == "none" && (appEnv == "production" || !smtp.username.empty())) {
            throw std::invalid_argument("Production and authenticated SMTP require TLS");
        }
        const auto schemeLength = frontendBaseUrl.starts_with("https://") ? 8U
            : frontendBaseUrl.starts_with("http://") && appEnv != "production" ? 7U : 0U;
        if (schemeLength == 0 || frontendBaseUrl.size() <= schemeLength ||
            frontendBaseUrl[schemeLength] == '/' ||
            frontendBaseUrl.find_first_of(" \t\r\n?#@\\") != std::string::npos) {
            throw std::invalid_argument("SMTP requires a valid frontend base URL, with HTTPS in production");
        }
    }
    if (jwtAccessSecret.size() < 32) {
        throw std::invalid_argument("JWT_ACCESS_SECRET must be at least 32 characters");
    }
    if (jwtRefreshSecret.size() < 32) {
        throw std::invalid_argument("JWT_REFRESH_SECRET must be at least 32 characters");
    }
    if (appEnv == "production" &&
        (jwtAccessSecret.rfind("dev_only_", 0) == 0 ||
         jwtRefreshSecret.rfind("dev_only_", 0) == 0)) {
        throw std::invalid_argument("Production environment requires non-default JWT secrets");
    }
    if (accessTokenTtlMinutes == 0 || refreshTokenTtlDays == 0) {
        throw std::invalid_argument("Token TTLs must be greater than 0");
    }
    if (!paymentProviderAccountId.empty() &&
        (paymentWebhookSecret == paymentProviderAccountId || !isSecurePaymentWebhookSecret(paymentWebhookSecret))) {
        throw std::invalid_argument("Configured payment provider requires a strong, private PAYMENT_WEBHOOK_SECRET");
    }
    if (authRateLimitPerMinute == 0) {
        throw std::invalid_argument("AUTH_RATE_LIMIT_PER_MINUTE must be greater than 0");
    }
    if (logLevel != "debug" && logLevel != "info" && logLevel != "warn" && logLevel != "error") {
        throw std::invalid_argument("LOG_LEVEL must be one of: debug, info, warn, error");
    }
}

bool AppConfig::hasSeparateDatabaseIdentities() const {
    const auto usableName = [](const std::string& name, std::size_t maxLength) {
        return !name.empty() && name.size() <= maxLength && std::all_of(name.begin(), name.end(), [](unsigned char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
        });
    };
    return usableName(dbName, 64) && usableName(dbUser, 32) && usableName(dbBillingUser, 32) &&
           usableName(dbMigrationUser, 32) && dbUser != dbBillingUser && dbUser != dbMigrationUser &&
           dbBillingUser != dbMigrationUser && !dbPassword.empty() && !dbBillingPassword.empty() &&
           dbPassword != dbBillingPassword;
}

}  // namespace restaurant::config
