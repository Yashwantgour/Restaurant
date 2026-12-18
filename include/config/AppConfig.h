#pragma once

#include <cstdint>
#include <string>

namespace restaurant::config {

/**
 * Immutable runtime configuration loaded from environment variables (and optional .env file).
 * Sensitive values (passwords, secrets) must never be logged by callers.
 */
struct AppConfig {
    std::string appEnv{"development"};
    std::string appHost{"0.0.0.0"};
    std::uint16_t appPort{8080};
    std::size_t appThreads{4};
    std::string logLevel{"info"};

    std::string dbHost{"127.0.0.1"};
    std::uint16_t dbPort{3306};
    std::string dbName{"restaurant_saas"};
    std::string dbUser{"restaurant_app"};
    std::string dbPassword;
    std::size_t dbPoolSize{10};
    std::size_t dbTimeoutSeconds{5};

    std::string jwtAccessSecret;
    std::string jwtRefreshSecret;
    std::uint32_t accessTokenTtlMinutes{15};
    std::uint32_t refreshTokenTtlDays{30};
    std::size_t authRateLimitPerMinute{20};

    std::string frontendBaseUrl{"http://localhost:5173"};
    std::string corsAllowedOrigins{"http://localhost:5173"};
    std::string paymentWebhookSecret{"dev_only_payment_webhook_secret_min_32_chars"};

    /**
     * Load configuration from process environment, optionally reading a .env file first
     * without overwriting already-defined environment variables.
     */
    static AppConfig loadFromEnv(const std::string& envFilePath = ".env");

    /**
     * Validate required invariants (e.g., valid port and thread count).
     * Throws std::invalid_argument on invalid values.
     */
    void validate() const;
};

}  // namespace restaurant::config
