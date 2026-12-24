#include "config/AppConfig.h"
#include "controllers/HealthController.h"
#include "repositories/Database.h"
#include "utils/Crypto.h"
#include "utils/Logger.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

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

TEST(AppConfigTest, RequiresStrongPrivateSigningSecretWhenPaymentAccountIsConfigured) {
    restaurant::config::AppConfig cfg;
    cfg.appEnv = "production";
    cfg.jwtAccessSecret = restaurant::utils::Crypto::generateRandomTokenHex(32);
    cfg.jwtRefreshSecret = restaurant::utils::Crypto::generateRandomTokenHex(32);

    EXPECT_NO_THROW(cfg.validate());
    cfg.paymentProviderAccountId = "acct_isolated_fixture";
    const std::string invalidSecrets[] = {
        "", std::string(48, ' '), "short",
        "change_me_payment_webhook_secret_32_chars",
        "dev_only_payment_webhook_secret_min_32_chars",
        "Example-Signing-PLACEHOLDER-With-Many-Characters-12345",
        "abcdefghijklmnopqrstuvwxyz0123456789",
        "r7P!f4WzD9%v5T2jKxr7P!f4WzD9%v5T2jKx"
    };
    for (const auto& invalidSecret : invalidSecrets) {
        cfg.paymentWebhookSecret = invalidSecret;
        EXPECT_THROW(cfg.validate(), std::invalid_argument);
    }
    cfg.paymentWebhookSecret = restaurant::utils::Crypto::generateRandomTokenHex(32);
    EXPECT_NO_THROW(cfg.validate());
    cfg.paymentProviderAccountId = cfg.paymentWebhookSecret;
    EXPECT_THROW(cfg.validate(), std::invalid_argument);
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

class FakeOrmTransaction final : public drogon::orm::Transaction {
public:
    FakeOrmTransaction(std::function<void(bool)> commitCb,
                       std::optional<bool> commitResult,
                       std::atomic<int>& rollbackCounter)
        : commitCb_(std::move(commitCb)),
          commitResult_(commitResult),
          rollbackCounter_(rollbackCounter) {}

    ~FakeOrmTransaction() override {
        if (!rolledBack_ && commitCb_ && commitResult_) {
            commitCb_(*commitResult_);
        }
    }

    void rollback() override {
        if (!rolledBack_) {
            rolledBack_ = true;
            rollbackCounter_.fetch_add(1);
        }
    }

    void setCommitCallback(const std::function<void(bool)>& commitCallback) override {
        commitCb_ = commitCallback;
    }

    std::shared_ptr<drogon::orm::Transaction> newTransaction(
        const std::function<void(bool)>&, drogon::orm::TransactionType) override {
        return nullptr;
    }

    void newTransactionAsync(const std::function<void(const std::shared_ptr<drogon::orm::Transaction>&)>&,
                             drogon::orm::TransactionType) override {}

    bool hasAvailableConnections() const noexcept override { return true; }
    void setTimeout(double) override {}
    void setReconnectInterval(double) override {}

private:
    void execSql(const char*,
                 size_t,
                 size_t,
                 std::vector<const char*>&&,
                 std::vector<int>&&,
                 std::vector<int>&&,
                 drogon::orm::ResultCallback&&,
                 std::function<void(const std::exception_ptr&)>&&) override {}

    std::function<void(bool)> commitCb_;
    std::optional<bool> commitResult_;
    bool rolledBack_{false};
    std::atomic<int>& rollbackCounter_;
};

class FakeOrmDbClient final : public drogon::orm::DbClient {
public:
    explicit FakeOrmDbClient(std::optional<bool> commitResult = true) : commitResult_(commitResult) {}

    std::shared_ptr<drogon::orm::Transaction> newTransaction(
        const std::function<void(bool)>& commitCallback,
        drogon::orm::TransactionType) override {
        lastCreated = std::make_shared<FakeOrmTransaction>(commitCallback, commitResult_, rollbackCount);
        return lastCreated;
    }

    void newTransactionAsync(const std::function<void(const std::shared_ptr<drogon::orm::Transaction>&)>& cb,
                             drogon::orm::TransactionType) override {
        cb(nullptr);
    }

    bool hasAvailableConnections() const noexcept override { return true; }
    void setTimeout(double) override {}
    void setReconnectInterval(double) override {}
    void closeAll() override {}

    std::atomic<int> rollbackCount{0};
    std::shared_ptr<drogon::orm::Transaction> lastCreated;

private:
    void execSql(const char*,
                 size_t,
                 size_t,
                 std::vector<const char*>&&,
                 std::vector<int>&&,
                 std::vector<int>&&,
                 drogon::orm::ResultCallback&&,
                 std::function<void(const std::exception_ptr&)>&&) override {}

    std::optional<bool> commitResult_;
};

TEST(TransactionScopeTest, CommitsCleanlyAndPreventsDoubleRollback) {
    auto client = std::make_shared<FakeOrmDbClient>(true);
    {
        restaurant::repositories::TransactionScope tx(client);
        client->lastCreated.reset();
        EXPECT_NO_THROW(tx.commit());
        EXPECT_THROW(tx.commit(), std::logic_error);
        EXPECT_NO_THROW(tx.rollback());
    }
    EXPECT_EQ(client->rollbackCount.load(), 0);
}

TEST(TransactionScopeTest, AllowsTransientBackgroundReferenceToDrainBeforeCommit) {
    auto client = std::make_shared<FakeOrmDbClient>(true);
    restaurant::repositories::TransactionScope tx(client);
    std::shared_ptr<drogon::orm::Transaction> transientRef = client->lastCreated;
    client->lastCreated.reset();

    std::thread ioUnwindThread([ref = std::move(transientRef)]() mutable {
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        ref.reset();
    });

    EXPECT_NO_THROW(tx.commit());
    ioUnwindThread.join();
    EXPECT_EQ(client->rollbackCount.load(), 0);
}

TEST(TransactionScopeTest, RejectsCommitWhenExternalReferenceRemainsLeaked) {
    auto client = std::make_shared<FakeOrmDbClient>(true);
    std::shared_ptr<drogon::orm::Transaction> leakedRef;
    {
        restaurant::repositories::TransactionScope tx(client);
        leakedRef = client->lastCreated;
        client->lastCreated.reset();
        EXPECT_THROW(tx.commit(), std::runtime_error);
    }
    EXPECT_EQ(client->rollbackCount.load(), 1);
    leakedRef.reset();
}

TEST(TransactionScopeTest, FailedCommitAndUncommittedDestructionHaveDistinctOutcomes) {
    auto failCommitClient = std::make_shared<FakeOrmDbClient>(false);
    {
        restaurant::repositories::TransactionScope tx(failCommitClient);
        failCommitClient->lastCreated.reset();
        EXPECT_THROW(tx.commit(), std::runtime_error);
    }
    EXPECT_EQ(failCommitClient->rollbackCount.load(), 0);

    auto autoRollbackClient = std::make_shared<FakeOrmDbClient>(true);
    {
        restaurant::repositories::TransactionScope tx(autoRollbackClient);
        autoRollbackClient->lastCreated.reset();
    }
    EXPECT_EQ(autoRollbackClient->rollbackCount.load(), 1);
}

TEST(DeadlockRetryTest, RetriesOnlyDeadlockErrorsUpToBound) {
    int calls = 0;
    const int result = restaurant::repositories::executeWithDeadlockRetry([&]() -> int {
        ++calls;
        if (calls < 3) {
            throw drogon::orm::SqlError("Deadlock found", "SELECT ...", 1213, 0);
        }
        return 42;
    }, 5);
    EXPECT_EQ(result, 42);
    EXPECT_EQ(calls, 3);

    int dupCalls = 0;
    EXPECT_THROW(
        restaurant::repositories::executeWithDeadlockRetry([&]() -> int {
            ++dupCalls;
            throw drogon::orm::SqlError("Duplicate entry", "INSERT ...", 1062, 0);
        }, 5),
        drogon::orm::SqlError);
    EXPECT_EQ(dupCalls, 1);

    int timeoutCalls = 0;
    EXPECT_THROW(
        restaurant::repositories::executeWithDeadlockRetry([&]() {
            ++timeoutCalls;
            throw std::runtime_error("Timed out waiting for database transaction commit");
        }),
        std::runtime_error);
    EXPECT_EQ(timeoutCalls, 1);

    int exhaustedCalls = 0;
    EXPECT_THROW(
        restaurant::repositories::executeWithDeadlockRetry([&]() -> int {
            ++exhaustedCalls;
            throw drogon::orm::DeadlockDetected("deadlocked");
        }, 3),
        drogon::orm::DeadlockDetected);
    EXPECT_EQ(exhaustedCalls, 3);
}

TEST(DeadlockRetryTest, CommitFailuresDoNotStartAnotherTransaction) {
    for (const auto& acknowledgement : {std::optional<bool>{false}, std::optional<bool>{}}) {
        auto client = std::make_shared<FakeOrmDbClient>(acknowledgement);
        int attempts = 0;
        try {
            restaurant::repositories::executeWithDeadlockRetry([&]() {
                ++attempts;
                restaurant::repositories::TransactionScope tx(client);
                client->lastCreated.reset();
                tx.commit();
            });
            ADD_FAILURE() << "Commit failure must be propagated";
        } catch (const std::runtime_error& error) {
            EXPECT_STREQ(error.what(), acknowledgement ?
                "Database transaction failed to commit" :
                "Timed out waiting for database transaction commit");
        }
        EXPECT_EQ(attempts, 1);
        EXPECT_EQ(client->rollbackCount.load(), 0);
    }
}

}  // namespace
