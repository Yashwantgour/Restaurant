#include "config/AppConfig.h"
#include "controllers/HealthController.h"
#include "utils/Logger.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

void setEnvVar(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void unsetEnvVar(const char* name) {
#if defined(_WIN32)
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

TEST(AppConfigTest, LoadsDefaultsWhenNoEnvOrFilePresent) {
    unsetEnvVar("APP_ENV");
    unsetEnvVar("APP_PORT");
    unsetEnvVar("APP_THREADS");
    unsetEnvVar("LOG_LEVEL");

    const auto cfg = restaurant::config::AppConfig::loadFromEnv("nonexistent_env_file.env");
    EXPECT_EQ(cfg.appEnv, "development");
    EXPECT_EQ(cfg.appHost, "0.0.0.0");
    EXPECT_EQ(cfg.appPort, 8080);
    EXPECT_EQ(cfg.appThreads, 4U);
    EXPECT_EQ(cfg.logLevel, "info");
}

TEST(AppConfigTest, ReadsFromEnvFileAndAllowsProcessEnvOverride) {
    const std::string tempPath = "test_tmp.env";
    {
        std::ofstream out(tempPath);
        out << "# Comment line\n";
        out << "APP_ENV=staging\n";
        out << "APP_PORT=9090\n";
        out << "LOG_LEVEL=\"DEBUG\"\n";
    }

    unsetEnvVar("APP_ENV");
    unsetEnvVar("APP_PORT");
    setEnvVar("LOG_LEVEL", "WARN");

    const auto cfg = restaurant::config::AppConfig::loadFromEnv(tempPath);
    EXPECT_EQ(cfg.appEnv, "staging");
    EXPECT_EQ(cfg.appPort, 9090);
    EXPECT_EQ(cfg.logLevel, "warn");

    unsetEnvVar("LOG_LEVEL");
    std::remove(tempPath.c_str());
}

TEST(AppConfigTest, RejectsInvalidPortAndLogLevel) {
    restaurant::config::AppConfig cfg;
    cfg.appPort = 0;
    EXPECT_THROW(cfg.validate(), std::invalid_argument);

    cfg.appPort = 8080;
    cfg.logLevel = "verbose";
    EXPECT_THROW(cfg.validate(), std::invalid_argument);
}

TEST(AppConfigTest, RejectsMalformedNumericEnvValues) {
    unsetEnvVar("APP_THREADS");
    setEnvVar("APP_PORT", "8080abc");
    EXPECT_THROW(restaurant::config::AppConfig::loadFromEnv("nonexistent.env"), std::invalid_argument);

    setEnvVar("APP_PORT", "65536");
    EXPECT_THROW(restaurant::config::AppConfig::loadFromEnv("nonexistent.env"), std::invalid_argument);

    setEnvVar("APP_PORT", "8080");
    setEnvVar("APP_THREADS", "-1");
    EXPECT_THROW(restaurant::config::AppConfig::loadFromEnv("nonexistent.env"), std::invalid_argument);

    unsetEnvVar("APP_PORT");
    unsetEnvVar("APP_THREADS");
}

TEST(HealthControllerTest, BuildsExpectedJsonPayload) {
    const auto payload = restaurant::controllers::HealthController::buildHealthPayload("testing");
    EXPECT_EQ(payload["status"].asString(), "ok");
    EXPECT_EQ(payload["service"].asString(), "restaurant-saas");
    EXPECT_EQ(payload["version"].asString(), "0.1.0");
    EXPECT_EQ(payload["environment"].asString(), "testing");
}

TEST(LoggerTest, ParsesLogLevelsSafely) {
    auto& logger = restaurant::utils::Logger::instance();
    logger.setLevelFromString("debug");
    EXPECT_EQ(logger.level(), restaurant::utils::LogLevel::Debug);
    logger.setLevelFromString("error");
    EXPECT_EQ(logger.level(), restaurant::utils::LogLevel::Error);
    logger.setLevelFromString("info");
    EXPECT_EQ(logger.level(), restaurant::utils::LogLevel::Info);
}

}  // namespace
