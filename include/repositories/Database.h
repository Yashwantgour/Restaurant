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

/**
 * RAII wrapper around drogon::orm::Transaction that guarantees:
 * - commit() releases the transaction handle and waits for Drogon's commitCallback
 *   before returning (preventing stale reads on subsequent pooled connections),
 * - failed or timed-out commits throw std::runtime_error,
 * - rollback() or scope destruction rolls back cleanly without waiting.
 */
class TransactionScope final {
public:
    explicit TransactionScope(const drogon::orm::DbClientPtr& client);
    ~TransactionScope();

    TransactionScope(const TransactionScope&) = delete;
    TransactionScope& operator=(const TransactionScope&) = delete;

    const std::shared_ptr<drogon::orm::Transaction>& tx() const noexcept { return tx_; }
    drogon::orm::Transaction* operator->() const noexcept { return tx_.get(); }

    void commit();
    void rollback() noexcept;

private:
    struct CommitState;
    std::shared_ptr<CommitState> state_;
    std::shared_ptr<drogon::orm::Transaction> tx_;
    bool finished_{false};
};

}  // namespace restaurant::repositories
