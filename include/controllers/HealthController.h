#pragma once

#include "repositories/Database.h"

#include <drogon/HttpController.h>

#include <memory>
#include <string>

namespace restaurant::controllers {

/**
 * Exposes platform liveness & DB readiness endpoint GET /api/v1/health.
 * Must never leak internal stack traces or infrastructure credentials.
 */
class HealthController final : public drogon::HttpController<HealthController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(HealthController::health, "/api/v1/health", drogon::Get);
    METHOD_LIST_END

    void health(const drogon::HttpRequestPtr& req,
                std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    static void setEnvironment(std::string environment);
    static void setDatabaseProbe(std::shared_ptr<const repositories::IDatabaseHealthProbe> probe);
    static Json::Value buildHealthPayload(const std::string& environment, bool dbConnected);

private:
    static std::string environment_;
    static std::shared_ptr<const repositories::IDatabaseHealthProbe> dbProbe_;
};

}  // namespace restaurant::controllers
