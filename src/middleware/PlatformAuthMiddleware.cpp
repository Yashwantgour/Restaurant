#include "middleware/PlatformAuthMiddleware.h"

#include <json/json.h>

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::middleware {

namespace {

drogon::HttpResponsePtr jsonError(drogon::HttpStatusCode statusCode,
                                  const std::string& code,
                                  const std::string& message) {
    Json::Value body;
    body["error"]["code"] = code;
    body["error"]["message"] = message;
    auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
    resp->setStatusCode(statusCode);
    return resp;
}

std::optional<std::string> extractBearerToken(const drogon::HttpRequestPtr& req) {
    const std::string header = req->getHeader("Authorization");
    constexpr std::string_view prefix = "Bearer ";
    if (header.size() <= prefix.size() ||
        header.compare(0, prefix.size(), prefix) != 0) {
        return std::nullopt;
    }
    return header.substr(prefix.size());
}

}  // namespace

PlatformAuthMiddleware::PlatformAuthMiddleware(
    std::shared_ptr<utils::JwtService> jwtService,
    std::shared_ptr<repositories::IPlatformRoleRepository> platformRepo)
    : jwtService_(std::move(jwtService)), platformRepo_(std::move(platformRepo)) {
    if (!jwtService_ || !platformRepo_) {
        throw std::invalid_argument("PlatformAuthMiddleware dependencies must not be null");
    }
}

PlatformAuthOutcome PlatformAuthMiddleware::requirePermission(
    const drogon::HttpRequestPtr& req,
    std::string_view requiredPermission) const {
    const auto bearer = extractBearerToken(req);
    if (!bearer.has_value()) {
        return {false, std::nullopt,
                jsonError(drogon::k401Unauthorized, "UNAUTHORIZED",
                          "Missing or malformed Authorization Bearer token")};
    }

    const auto claims = jwtService_->verifyAccessToken(*bearer);
    if (!claims.has_value()) {
        return {false, std::nullopt,
                jsonError(drogon::k401Unauthorized, "INVALID_TOKEN",
                          "Access token is invalid or expired")};
    }

    const auto adminOpt = platformRepo_->findActivePlatformAdmin(claims->userId);
    if (!adminOpt.has_value()) {
        return {false, std::nullopt,
                jsonError(drogon::k403Forbidden, "PLATFORM_ACCESS_DENIED",
                          "Platform Super Admin privileges required")};
    }

    if (!adminOpt->hasPermission(std::string(requiredPermission))) {
        return {false, std::nullopt,
                jsonError(drogon::k403Forbidden, "PERMISSION_DENIED",
                          "Insufficient platform permissions")};
    }

    return {true, adminOpt, nullptr};
}

}  // namespace restaurant::middleware
