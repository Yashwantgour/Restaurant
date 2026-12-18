#include "config/AppConfig.h"
#include "controllers/HealthController.h"
#include "repositories/Database.h"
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
    EXPECT_EQ(cfg.dbPoolSize, 10U);
    EXPECT_EQ(cfg.dbTimeoutSeconds, 5U);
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
    const auto okPayload =
        restaurant::controllers::HealthController::buildHealthPayload("testing", true);
    EXPECT_EQ(okPayload["status"].asString(), "ok");
    EXPECT_EQ(okPayload["service"].asString(), "restaurant-saas");
    EXPECT_EQ(okPayload["version"].asString(), "0.1.0");
    EXPECT_EQ(okPayload["environment"].asString(), "testing");
    EXPECT_EQ(okPayload["database"].asString(), "connected");

    const auto degradedPayload =
        restaurant::controllers::HealthController::buildHealthPayload("testing", false);
    EXPECT_EQ(degradedPayload["status"].asString(), "degraded");
    EXPECT_EQ(degradedPayload["database"].asString(), "disconnected");
}

class FakeDatabaseProbe final : public restaurant::repositories::IDatabaseHealthProbe {
public:
    explicit FakeDatabaseProbe(bool result) : result_(result) {}
    void pingAsync(std::function<void(bool)> callback) const override {
        callback(result_);
    }

private:
    bool result_;
};

TEST(HealthControllerTest, Responds200WhenDbConnectedAnd503WhenDisconnected) {
    restaurant::controllers::HealthController controller;
    restaurant::controllers::HealthController::setEnvironment("testing");

    restaurant::controllers::HealthController::setDatabaseProbe(
        std::make_shared<FakeDatabaseProbe>(true));
    drogon::HttpResponsePtr okResp;
    controller.health(drogon::HttpRequest::newHttpRequest(),
                      [&okResp](const drogon::HttpResponsePtr& resp) { okResp = resp; });
    ASSERT_NE(okResp, nullptr);
    EXPECT_EQ(okResp->statusCode(), drogon::k200OK);
    ASSERT_NE(okResp->jsonObject(), nullptr);
    EXPECT_EQ((*okResp->jsonObject())["database"].asString(), "connected");

    restaurant::controllers::HealthController::setDatabaseProbe(
        std::make_shared<FakeDatabaseProbe>(false));
    drogon::HttpResponsePtr failResp;
    controller.health(drogon::HttpRequest::newHttpRequest(),
                      [&failResp](const drogon::HttpResponsePtr& resp) { failResp = resp; });
    ASSERT_NE(failResp, nullptr);
    EXPECT_EQ(failResp->statusCode(), drogon::k503ServiceUnavailable);
    ASSERT_NE(failResp->jsonObject(), nullptr);
    EXPECT_EQ((*failResp->jsonObject())["status"].asString(), "degraded");
    EXPECT_EQ((*failResp->jsonObject())["database"].asString(), "disconnected");
}

TEST(DatabaseTest, BuildsMysqlConfigFromAppConfig) {
    restaurant::config::AppConfig cfg;
    cfg.dbHost = "mysql";
    cfg.dbPort = 3306;
    cfg.dbName = "restaurant_saas";
    cfg.dbUser = "restaurant_app";
    cfg.dbPassword = "secret";
    cfg.dbPoolSize = 16;
    cfg.dbTimeoutSeconds = 7;

    const auto mysqlCfg = restaurant::repositories::DrogonDatabase::buildMysqlConfig(cfg);
    EXPECT_EQ(mysqlCfg.host, "mysql");
    EXPECT_EQ(mysqlCfg.port, 3306);
    EXPECT_EQ(mysqlCfg.databaseName, "restaurant_saas");
    EXPECT_EQ(mysqlCfg.username, "restaurant_app");
    EXPECT_EQ(mysqlCfg.password, "secret");
    EXPECT_EQ(mysqlCfg.connectionNumber, 16U);
    EXPECT_EQ(mysqlCfg.characterSet, "utf8mb4");
    EXPECT_DOUBLE_EQ(mysqlCfg.timeout, 7.0);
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
