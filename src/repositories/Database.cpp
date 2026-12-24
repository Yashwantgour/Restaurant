#include "repositories/Database.h"
#include "repositories/BillingCatalog.h"
#include "BillingGrantPolicy.h"

#include "utils/Crypto.h"
#include "utils/Logger.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace restaurant::repositories {

namespace {

std::string canonicalGrant(std::string grant) {
    // MySQL can emit column privileges in dictionary order.
    static const std::regex updateColumns(R"(UPDATE \((`[a-z0-9_]+`(?:, `[a-z0-9_]+`)*)\))");
    std::smatch match;
    if (!std::regex_search(grant, match, updateColumns)) return grant;
    std::istringstream input(match[1].str());
    std::set<std::string> columns;
    for (std::string column; std::getline(input, column, ',');) {
        if (column.starts_with(' ')) column.erase(0, 1);
        columns.insert(column);
    }
    std::string canonical;
    for (const auto& column : columns) {
        if (!canonical.empty()) canonical += ", ";
        canonical += column;
    }
    grant.replace(match.position(1), match.length(1), canonical);
    return grant;
}

bool checkDatabaseGrants(const drogon::orm::DbClientPtr& client, const std::string& schema,
                         const std::string& user, const std::string& principal) {
    const auto session = client->execSqlSync("SELECT CURRENT_USER() AS identity, CURRENT_ROLE() AS active_roles, "
                                            "@@GLOBAL.mandatory_roles AS mandatory_roles, DATABASE() AS db");
    if (session.empty() || session[0]["identity"].as<std::string>() != user + "@%" ||
        session[0]["active_roles"].as<std::string>() != "NONE" ||
        !session[0]["mandatory_roles"].as<std::string>().empty() || session[0]["db"].as<std::string>() != schema) {
        return false;
    }

    const auto recipient = " TO `" + user + "`@`%`";
    const auto database = "`" + schema + "`.";
    std::set<std::string> expected{"GRANT USAGE ON *.*" + recipient};
    std::istringstream policy(config::billingGrantPolicy);
    for (std::string entry; std::getline(policy, entry);) {
        if (!entry.empty() && entry.back() == '\r') entry.pop_back();
        std::istringstream row(entry);
        std::string owner, privileges, resource;
        if (!std::getline(row, owner, '|') || owner != principal) continue;
        std::getline(row, privileges, '|');
        std::getline(row, resource);
        const auto scope = resource == "*" ? database + "*" : resource.starts_with("PROCEDURE ")
            ? "PROCEDURE " + database + "`" + resource.substr(10) + "`" : database + "`" + resource + "`";
        expected.insert(canonicalGrant("GRANT " + privileges + " ON " + scope + recipient));
    }
    std::set<std::string> actual;
    for (const auto& grant : client->execSqlSync("SHOW GRANTS")) {
        actual.insert(canonicalGrant(grant[0].as<std::string>()));
    }
    return actual == expected;
}

}  // namespace

bool verifyBillingDatabase(const drogon::orm::DbClientPtr& runtime,
                           const drogon::orm::DbClientPtr& billing,
                           const config::AppConfig& cfg) {
    if (!runtime || !billing || !checkDatabaseGrants(runtime, cfg.dbName, cfg.dbUser, "runtime") ||
        !checkDatabaseGrants(billing, cfg.dbName, cfg.dbBillingUser, "billing")) {
        return false;
    }
    return verifyBillingCatalog(runtime, billing, cfg);
}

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

    // Drogon can hold an internal reference while its I/O callback unwinds.
    // Release our handle and wait for the actual commit result.
    std::weak_ptr<drogon::orm::Transaction> weakTx = tx_;
    tx_.reset();

    constexpr auto kCommitTimeout = std::chrono::seconds(10);
    std::unique_lock<std::mutex> lock(state_->mu);
    if (!state_->cv.wait_for(lock, kCommitTimeout, [this] { return state_->done; })) {
        if (auto retained = weakTx.lock()) {
            // Holding this reference prevents destructor-driven commit while
            // rollback is requested. The callback does not run on rollback.
            lock.unlock();
            try {
                retained->rollback();
            } catch (...) {
            }
            throw std::runtime_error("Database transaction retained external reference at commit");
        }
        // COMMIT may already be in flight. Its outcome is unknown. Do not retry.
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

bool isDeadlockException(const drogon::orm::DrogonDbException& ex) noexcept {
    if (dynamic_cast<const drogon::orm::DeadlockDetected*>(&ex.base()) != nullptr) {
        return true;
    }
    const auto* sqlErr = dynamic_cast<const drogon::orm::SqlError*>(&ex.base());
    return sqlErr != nullptr && sqlErr->errcode() == 1213;
}

void backoffBeforeDeadlockRetry(std::size_t attemptIndex) noexcept {
    const std::size_t clamped = attemptIndex > 6 ? 6 : attemptIndex;
    const std::size_t baseMs = 5U * (clamped + 1U);
    const std::size_t tidHash = std::hash<std::thread::id>{}(std::this_thread::get_id());
    const std::size_t jitterMs = (tidHash + attemptIndex * 3U) % 8U;
    std::this_thread::sleep_for(std::chrono::milliseconds(baseMs + jitterMs));
}

}  // namespace restaurant::repositories
