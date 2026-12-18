#pragma once

#include "config/AppConfig.h"

#include <drogon/orm/DbClient.h>
#include <drogon/orm/DbConfig.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::repositories {

/**
 * Abstract health-check probe for database connectivity.
 * Enables unit-testing controllers without requiring a live MySQL instance.
 */
class IDatabaseHealthProbe {
public:
    virtual ~IDatabaseHealthProbe() = default;
    virtual void pingAsync(std::function<void(bool)> callback) const = 0;
};

/**
 * Drogon MySQL database helper: builds MysqlConfig, provides non-blocking health probing,
 * and exposes DbClient / transaction entry points for domain repositories.
 */
class DrogonDatabase final : public IDatabaseHealthProbe {
public:
    explicit DrogonDatabase(std::string clientName = "default");

    /**
     * Build a Drogon MysqlConfig from validated AppConfig.
     */
    static drogon::orm::MysqlConfig buildMysqlConfig(const config::AppConfig& cfg,
                                                     const std::string& clientName = "default");

    /**
     * Non-blocking SELECT 1 check using Drogon's MySQL client pool.
     * Logs internal database errors without exposing credentials or SQL details.
     */
    void pingAsync(std::function<void(bool)> callback) const override;

    /**
     * Retrieve the configured Drogon DbClient (may throw if not registered).
     */
    drogon::orm::DbClientPtr client() const;

    /**
     * Begin an ACID database transaction synchronously (for service/repository workflows).
     */
    std::shared_ptr<drogon::orm::Transaction> newTransaction() const;

private:
    std::string clientName_;
};

}  // namespace restaurant::repositories
