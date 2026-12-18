#include "repositories/Database.h"

#include "utils/Logger.h"

#include <drogon/drogon.h>

#include <exception>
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

}  // namespace restaurant::repositories
