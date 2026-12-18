#pragma once

#include "middleware/PlatformAuthMiddleware.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/PlatformRoleRepository.h"
#include "utils/JwtService.h"

#include <drogon/HttpController.h>

#include <memory>

namespace restaurant::controllers {

/**
 * Exposes RBAC catalog/context introspection and platform-protected metrics verification.
 */
class RbacController final : public drogon::HttpController<RbacController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(RbacController::listRoles, "/api/v1/rbac/roles", drogon::Get);
    ADD_METHOD_TO(RbacController::myPermissions, "/api/v1/rbac/me", drogon::Get);
    ADD_METHOD_TO(RbacController::platformMetrics, "/api/v1/platform/metrics", drogon::Get);
    METHOD_LIST_END

    void listRoles(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    void myPermissions(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    void platformMetrics(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    static void setDependencies(
        std::shared_ptr<utils::JwtService> jwtService,
        std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
        std::shared_ptr<middleware::PlatformAuthMiddleware> platformAuth,
        std::shared_ptr<repositories::IPlatformRoleRepository> platformRepo);

private:
    static std::shared_ptr<utils::JwtService> jwtService_;
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<middleware::PlatformAuthMiddleware> platformAuth_;
    static std::shared_ptr<repositories::IPlatformRoleRepository> platformRepo_;
};

}  // namespace restaurant::controllers
