#include "controllers/RbacController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <algorithm>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::controllers {

std::shared_ptr<utils::JwtService> RbacController::jwtService_{nullptr};
std::shared_ptr<middleware::TenantMiddleware> RbacController::tenantMiddleware_{nullptr};
std::shared_ptr<middleware::PlatformAuthMiddleware> RbacController::platformAuth_{nullptr};
std::shared_ptr<repositories::IPlatformRoleRepository> RbacController::platformRepo_{nullptr};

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

void RbacController::setDependencies(
    std::shared_ptr<utils::JwtService> jwtService,
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<middleware::PlatformAuthMiddleware> platformAuth,
    std::shared_ptr<repositories::IPlatformRoleRepository> platformRepo) {
    jwtService_ = std::move(jwtService);
    tenantMiddleware_ = std::move(tenantMiddleware);
    platformAuth_ = std::move(platformAuth);
    platformRepo_ = std::move(platformRepo);
}

void RbacController::listRoles(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!jwtService_ || !platformRepo_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "RBAC service is not configured"));
        return;
    }
    const auto bearer = extractBearerToken(req);
    if (!bearer.has_value() || !jwtService_->verifyAccessToken(*bearer).has_value()) {
        callback(jsonError(drogon::k401Unauthorized, "UNAUTHORIZED",
                           "Valid Bearer token required"));
        return;
    }

    try {
        const auto catalog = platformRepo_->listRoleCatalog();
        Json::Value rolesJson(Json::arrayValue);
        for (const auto& entry : catalog) {
            Json::Value r;
            r["role"] = entry.roleCode;
            r["description"] = entry.description;
            Json::Value perms(Json::arrayValue);
            for (const auto& p : entry.permissions) {
                perms.append(p);
            }
            r["permissions"] = std::move(perms);
            rolesJson.append(std::move(r));
        }
        Json::Value body;
        body["roles"] = std::move(rolesJson);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("RbacController",
                                        std::string("listRoles error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load role catalog"));
    }
}

void RbacController::myPermissions(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !platformRepo_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "RBAC service is not configured"));
        return;
    }

    const auto auth = tenantMiddleware_->resolve(req);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto& ctx = *auth.context;
        std::vector<std::string> sortedPerms(ctx.permissions.begin(), ctx.permissions.end());
        std::sort(sortedPerms.begin(), sortedPerms.end());

        Json::Value permsJson(Json::arrayValue);
        for (const auto& p : sortedPerms) {
            permsJson.append(p);
        }

        const auto platformAdmin = platformRepo_->findActivePlatformAdmin(ctx.userId);

        Json::Value body;
        body["userId"] = static_cast<Json::UInt64>(ctx.userId);
        body["restaurantId"] = static_cast<Json::UInt64>(ctx.restaurantId);
        body["role"] = ctx.role;
        body["permissions"] = std::move(permsJson);
        body["isSuperAdmin"] = platformAdmin.has_value();

        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("RbacController",
                                        std::string("myPermissions error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to resolve permissions"));
    }
}

void RbacController::platformMetrics(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!platformAuth_ || !platformRepo_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Platform service is not configured"));
        return;
    }

    const auto auth = platformAuth_->requirePermission(
        req, rbac::Permissions::kPlatformMetricsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto metrics = platformRepo_->getPlatformMetrics();
        Json::Value body;
        body["totalRestaurants"] = static_cast<Json::UInt64>(metrics.totalRestaurants);
        body["activeRestaurants"] = static_cast<Json::UInt64>(metrics.activeRestaurants);
        body["suspendedRestaurants"] = static_cast<Json::UInt64>(metrics.suspendedRestaurants);
        body["totalUsers"] = static_cast<Json::UInt64>(metrics.totalUsers);

        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("RbacController",
                                        std::string("platformMetrics error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load platform metrics"));
    }
}

}  // namespace restaurant::controllers
