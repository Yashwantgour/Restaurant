#include "controllers/HealthController.h"

#include "utils/Logger.h"

#include <utility>

namespace restaurant::controllers {

std::string HealthController::environment_{"development"};

void HealthController::setEnvironment(std::string environment) {
    environment_ = std::move(environment);
}

Json::Value HealthController::buildHealthPayload(const std::string& environment) {
    Json::Value body;
    body["status"] = "ok";
    body["service"] = "restaurant-saas";
    body["version"] = "0.1.0";
    body["environment"] = environment;
    return body;
}

void HealthController::health(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    utils::Logger::instance().debug("HealthController", "GET /api/v1/health");
    auto resp = drogon::HttpResponse::newHttpJsonResponse(buildHealthPayload(environment_));
    resp->setStatusCode(drogon::k200OK);
    callback(resp);
}

}  // namespace restaurant::controllers
