#pragma once

#include "middleware/TenantContext.h"
#include "repositories/TenantRepository.h"
#include "utils/JwtService.h"

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace restaurant::middleware {

struct TenantAuthOutcome {
    bool ok{false};
    std::optional<TenantContext> context;
    drogon::HttpResponsePtr errorResponse;
};

/**
 * Resolves a trusted TenantContext from the verified JWT, optional X-Restaurant-Id header,
 * optional URL restaurantId, and optional JSON body restaurantId/restaurant_id.
 * Rejects any cross-tenant access or client-side restaurant ID tampering.
 */
class TenantMiddleware {
public:
    TenantMiddleware(std::shared_ptr<utils::JwtService> jwtService,
                     std::shared_ptr<repositories::ITenantRepository> tenantRepo);

    TenantAuthOutcome resolve(
        const drogon::HttpRequestPtr& req,
        const std::optional<std::string>& rawPathRestaurantId = std::nullopt,
        bool allowQueryToken = false) const;

    bool planFeatureEnabled(std::uint64_t restaurantId, const std::string& feature) const {
        return tenantRepo_->planFeatureEnabled(restaurantId, feature);
    }

    static std::optional<std::uint64_t> parsePositiveId(const std::string& raw);

private:
    std::shared_ptr<utils::JwtService> jwtService_;
    std::shared_ptr<repositories::ITenantRepository> tenantRepo_;
};

}  // namespace restaurant::middleware
