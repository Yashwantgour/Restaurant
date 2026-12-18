#pragma once

#include <drogon/HttpController.h>

#include <string>

namespace restaurant::controllers {

/**
 * Exposes platform liveness endpoint GET /api/v1/health.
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
    static Json::Value buildHealthPayload(const std::string& environment);

private:
    static std::string environment_;
};

}  // namespace restaurant::controllers
