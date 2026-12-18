#include "controllers/HealthController.h"

#include "utils/Logger.h"

#include <utility>

namespace restaurant::controllers {

std::string HealthController::environment_{"development"};
std::shared_ptr<const repositories::IDatabaseHealthProbe> HealthController::dbProbe_{nullptr};

void HealthController::setEnvironment(std::string environment) {
    environment_ = std::move(environment);
}

void HealthController::setDatabaseProbe(
    std::shared_ptr<const repositories::IDatabaseHealthProbe> probe) {
    dbProbe_ = std::move(probe);
}

Json::Value HealthController::buildHealthPayload(const std::string& environment,
                                                 bool dbConnected) {
    Json::Value body;
    body["status"] = dbConnected ? "ok" : "degraded";
    body["service"] = "restaurant-saas";
    body["version"] = "0.1.0";
    body["environment"] = environment;
    body["database"] = dbConnected ? "connected" : "disconnected";
    return body;
}

void HealthController::health(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    utils::Logger::instance().debug("HealthController", "GET /api/v1/health");

    const auto probe = dbProbe_;
    const auto env = environment_;
    if (!probe) {
        auto resp = drogon::HttpResponse::newHttpJsonResponse(buildHealthPayload(env, false));
        resp->setStatusCode(drogon::k503ServiceUnavailable);
        callback(resp);
        return;
    }

    probe->pingAsync([cb = std::move(callback), env](bool connected) {
        auto resp =
            drogon::HttpResponse::newHttpJsonResponse(buildHealthPayload(env, connected));
        resp->setStatusCode(connected ? drogon::k200OK : drogon::k503ServiceUnavailable);
        cb(resp);
    });
}

}  // namespace restaurant::controllers
