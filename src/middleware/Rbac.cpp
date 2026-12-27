#include "middleware/Rbac.h"

#include <json/json.h>

#include <algorithm>
#include <string>
#include <utility>

namespace restaurant::rbac {
namespace {

std::string_view featureForPermission(std::string_view permission) {
    if (permission == Permissions::kInventoryRead || permission == Permissions::kInventoryManage)
        return "inventory";
    if (permission == Permissions::kReportsRead) return "reports";
    return {};
}

middleware::TenantAuthOutcome checkPlan(
    const std::shared_ptr<middleware::TenantMiddleware>& tenantMw,
    const middleware::TenantAuthOutcome& auth, std::string_view feature) {
    if (feature.empty()) return auth;
    try {
        if (tenantMw->planFeatureEnabled(auth.context->restaurantId, std::string(feature))) {
            return auth;
        }
        Json::Value body;
        body["error"]["code"] = "PLAN_FEATURE_REQUIRED";
        body["error"]["feature"] = std::string(feature);
        body["error"]["message"] = feature == "inventory"
            ? "Inventory, suppliers and purchase orders are not included in your effective plan. Upgrade to Starter or Pro."
            : "Advanced reports are not included in your effective plan. Upgrade to Pro.";
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k403Forbidden);
        return {false, std::nullopt, resp};
    } catch (...) {
        Json::Value body;
        body["error"]["code"] = "PLAN_CHECK_UNAVAILABLE";
        body["error"]["message"] = "Unable to verify subscription access. Please retry.";
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k503ServiceUnavailable);
        return {false, std::nullopt, resp};
    }
}
}  // namespace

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
    return checkPlan(tenantMiddleware, auth, featureForPermission(requiredPermission));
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

    std::optional<middleware::TenantAuthOutcome> blocked;
    for (const auto permission : requiredPermissions) {
        if (!auth.context->hasPermission(std::string(permission))) continue;
        auto result = checkPlan(tenantMiddleware, auth, featureForPermission(permission));
        if (result.ok) return result;
        blocked = std::move(result);
    }
    if (blocked) return *blocked;
    return {false, std::nullopt, permissionDeniedResponse("required_permission")};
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
