#include "config/AppConfig.h"
#include "controllers/HealthController.h"
#include "repositories/Database.h"
#include "utils/Logger.h"

#include <drogon/drogon.h>

#include <exception>
#include <iostream>
#include <string>

namespace {

drogon::HttpResponsePtr buildJsonErrorResponse(drogon::HttpStatusCode statusCode,
                                               const std::string& code,
                                               const std::string& message) {
    Json::Value payload;
    payload["error"]["code"] = code;
    payload["error"]["message"] = message;
    auto resp = drogon::HttpResponse::newHttpJsonResponse(payload);
    resp->setStatusCode(statusCode);
    return resp;
}

}  // namespace

int main() {
    using restaurant::config::AppConfig;
    using restaurant::controllers::HealthController;
    using restaurant::utils::Logger;

    AppConfig cfg;
    try {
        cfg = AppConfig::loadFromEnv();
    } catch (const std::exception& ex) {
        std::cerr << "Configuration error: " << ex.what() << '\n';
        return 1;
    }

    auto& logger = Logger::instance();
    logger.setLevelFromString(cfg.logLevel);
    logger.info("Main",
                "Starting restaurant-saas in '" + cfg.appEnv + "' mode on " +
                    cfg.appHost + ":" + std::to_string(cfg.appPort));

    HealthController::setEnvironment(cfg.appEnv);
    HealthController::setDatabaseProbe(
        std::make_shared<restaurant::repositories::DrogonDatabase>("default"));

    auto& app = drogon::app();
    app.addListener(cfg.appHost, cfg.appPort);
    app.setThreadNum(cfg.appThreads);
    app.setServerHeaderField("restaurant-saas");
    app.addDbClient(restaurant::repositories::DrogonDatabase::buildMysqlConfig(cfg));

    logger.info("Main",
                "Configured MySQL client pool for " + cfg.dbHost + ":" +
                    std::to_string(cfg.dbPort) + "/" + cfg.dbName +
                    " (pool_size=" + std::to_string(cfg.dbPoolSize) + ")");

    if (cfg.logLevel == "debug") {
        app.setLogLevel(trantor::Logger::kDebug);
    } else if (cfg.logLevel == "warn") {
        app.setLogLevel(trantor::Logger::kWarn);
    } else if (cfg.logLevel == "error") {
        app.setLogLevel(trantor::Logger::kError);
    } else {
        app.setLogLevel(trantor::Logger::kInfo);
    }

    app.setCustom404Page(buildJsonErrorResponse(
        drogon::k404NotFound, "NOT_FOUND", "The requested resource was not found"));

    app.setExceptionHandler([](const std::exception& ex,
                               const drogon::HttpRequestPtr& req,
                               std::function<void(const drogon::HttpResponsePtr&)>&& callback) {
        Logger::instance().error(
            "ExceptionHandler",
            "Unhandled exception on " + req->path() + ": " + ex.what());
        callback(buildJsonErrorResponse(
            drogon::k500InternalServerError,
            "INTERNAL_ERROR",
            "An unexpected internal error occurred"));
    });

    logger.info("Main", "HTTP server initialized; entering event loop");
    app.run();
    logger.info("Main", "Server shut down gracefully");
    return 0;
}
