#include "middleware/Rbac.h"

#include <json/json.h>

#include <algorithm>
#include <string>

namespace restaurant::rbac {

drogon::HttpResponsePtr RbacGuard::permissionDeniedResponse(std::string_view requiredPermission) {
    Json::Value body;
    body["error"]["code"] = "PERMISSION_DENIED";
    body["error"]["message"] =
        "Insufficient permissions for action: " + std::string(requiredPermission);
    auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
    resp->setStatusCode(drogon::k403Forbidden);
    return resp;
}

middleware::TenantAuthOutcome RbacGuard::requirePermission(
    const std::shared_ptr<middleware::TenantMiddleware>& tenantMiddleware,
    const drogon::HttpRequestPtr& req,
    std::string_view requiredPermission,
    const std::optional<std::string>& rawPathRestaurantId) {
    auto auth = tenantMiddleware->resolve(req, rawPathRestaurantId);
    if (!auth.ok || !auth.context.has_value()) {
        return auth;
    }

    if (!auth.context->hasPermission(std::string(requiredPermission))) {
        return {false, std::nullopt, permissionDeniedResponse(requiredPermission)};
    }
    return auth;
}

middleware::TenantAuthOutcome RbacGuard::requireAnyPermission(
    const std::shared_ptr<middleware::TenantMiddleware>& tenantMiddleware,
    const drogon::HttpRequestPtr& req,
    std::initializer_list<std::string_view> requiredPermissions,
    const std::optional<std::string>& rawPathRestaurantId) {
    auto auth = tenantMiddleware->resolve(req, rawPathRestaurantId);
    if (!auth.ok || !auth.context.has_value()) {
        return auth;
    }

    const bool matched = std::any_of(
        requiredPermissions.begin(), requiredPermissions.end(),
        [&auth](std::string_view perm) {
            return auth.context->hasPermission(std::string(perm));
        });

    if (!matched) {
        return {false, std::nullopt, permissionDeniedResponse("required_permission")};
    }
    return auth;
}

middleware::TenantAuthOutcome RbacGuard::requireRole(
    const std::shared_ptr<middleware::TenantMiddleware>& tenantMiddleware,
    const drogon::HttpRequestPtr& req,
    std::initializer_list<std::string_view> allowedRoles,
    const std::optional<std::string>& rawPathRestaurantId) {
    auto auth = tenantMiddleware->resolve(req, rawPathRestaurantId);
    if (!auth.ok || !auth.context.has_value()) {
        return auth;
    }

    const bool matched = std::any_of(
        allowedRoles.begin(), allowedRoles.end(),
        [&auth](std::string_view role) { return auth.context->role == role; });

    if (!matched) {
        Json::Value body;
        body["error"]["code"] = "ROLE_FORBIDDEN";
        body["error"]["message"] = "Your restaurant role cannot perform this action";
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k403Forbidden);
        return {false, std::nullopt, resp};
    }
    return auth;
}

}  // namespace restaurant::rbac
