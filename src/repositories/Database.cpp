#include "repositories/Database.h"

#include "utils/Logger.h"

#include <drogon/drogon.h>

#include <chrono>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace restaurant::repositories {

DrogonDatabase::DrogonDatabase(std::string clientName)
    : clientName_(std::move(clientName)) {}

drogon::orm::MysqlConfig DrogonDatabase::buildMysqlConfig(const config::AppConfig& cfg,
                                                          const std::string& clientName) {
    drogon::orm::MysqlConfig mysqlCfg;
    mysqlCfg.host = cfg.dbHost;
    mysqlCfg.port = cfg.dbPort;
    mysqlCfg.databaseName = cfg.dbName;
    mysqlCfg.username = cfg.dbUser;
    mysqlCfg.password = cfg.dbPassword;
    mysqlCfg.connectionNumber = cfg.dbPoolSize;
    mysqlCfg.name = clientName;
    mysqlCfg.isFast = false;
    mysqlCfg.characterSet = "utf8mb4";
    mysqlCfg.timeout = static_cast<double>(cfg.dbTimeoutSeconds);
    mysqlCfg.reconnectInterval = 1.0;
    return mysqlCfg;
}

drogon::orm::DbClientPtr DrogonDatabase::client() const {
    return drogon::app().getDbClient(clientName_);
}

std::shared_ptr<drogon::orm::Transaction> DrogonDatabase::newTransaction() const {
    return client()->newTransaction();
}

void DrogonDatabase::pingAsync(std::function<void(bool)> callback) const {
    try {
        auto db = client();
        if (!db) {
            utils::Logger::instance().error("Database", "DbClient pointer is null");
            callback(false);
            return;
        }

        db->execSqlAsync(
            "SELECT 1 AS ok",
            [cb = callback](const drogon::orm::Result& result) {
                cb(!result.empty());
            },
            [cb = callback](const drogon::orm::DrogonDbException& ex) {
                utils::Logger::instance().error(
                    "Database",
                    std::string("Database health check failed: ") + ex.base().what());
                cb(false);
            });
    } catch (const std::exception& ex) {
        utils::Logger::instance().error(
            "Database",
            std::string("Failed to acquire database client: ") + ex.what());
        callback(false);
    }
}

struct TransactionScope::CommitState {
    std::mutex mu;
    std::condition_variable cv;
    bool done{false};
    bool committed{false};
};

TransactionScope::TransactionScope(const drogon::orm::DbClientPtr& client)
    : state_(std::make_shared<CommitState>()) {
    if (!client) {
        throw std::invalid_argument("TransactionScope requires a non-null DbClientPtr");
    }
    tx_ = client->newTransaction([state = state_](bool committed) {
        {
            std::lock_guard<std::mutex> lock(state->mu);
            state->committed = committed;
            state->done = true;
        }
        state->cv.notify_all();
    });
    if (!tx_) {
        throw std::runtime_error("Failed to acquire database transaction");
    }
}

TransactionScope::~TransactionScope() {
    rollback();
}

void TransactionScope::commit() {
    if (finished_ || !tx_) {
        throw std::logic_error("Database transaction is already finished");
    }
    finished_ = true;
    if (tx_.use_count() > 1) {
        try {
            tx_->rollback();
        } catch (...) {
        }
        tx_.reset();
        throw std::runtime_error("Database transaction retained external reference at commit");
    }

    tx_.reset();

    std::unique_lock<std::mutex> lock(state_->mu);
    if (!state_->cv.wait_for(lock, std::chrono::seconds(10), [this] {
            return state_->done;
        })) {
        throw std::runtime_error("Timed out waiting for database transaction commit");
    }
    if (!state_->committed) {
        throw std::runtime_error("Database transaction failed to commit");
    }
}

void TransactionScope::rollback() noexcept {
    if (finished_) {
        return;
    }
    finished_ = true;
    if (tx_) {
        try {
            tx_->rollback();
        } catch (...) {
        }
        tx_.reset();
    }
}

}  // namespace restaurant::repositories
