#pragma once

#include "repositories/PlatformRoleRepository.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>

#include <memory>
#include <optional>
#include <string_view>

namespace restaurant::middleware {

struct PlatformAuthOutcome {
    bool ok{false};
    std::optional<repositories::PlatformAdminContext> context;
    drogon::HttpResponsePtr errorResponse;
};

/**
 * Enforces separate platform-level Super Admin authorization from `platform_roles`.
 * Normal restaurant roles (even OWNER) are always denied.
 */
class PlatformAuthMiddleware {
public:
    PlatformAuthMiddleware(std::shared_ptr<utils::JwtService> jwtService,
                           std::shared_ptr<repositories::IPlatformRoleRepository> platformRepo);

    PlatformAuthOutcome requirePermission(const drogon::HttpRequestPtr& req,
                                          std::string_view requiredPermission) const;

private:
    std::shared_ptr<utils::JwtService> jwtService_;
    std::shared_ptr<repositories::IPlatformRoleRepository> platformRepo_;
};

}  // namespace restaurant::middleware
