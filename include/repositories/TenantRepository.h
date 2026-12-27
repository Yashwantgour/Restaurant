#pragma once

#include "middleware/TenantContext.h"
#include "models/Restaurant.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace restaurant::repositories {

enum class TenantResolutionStatus {
    Resolved,
    UserInactive,
    NoMembership,
    AmbiguousWorkspace,
    AccessDenied,
    MembershipSuspended,
    TenantSuspended
};

struct TenantResolutionResult {
    TenantResolutionStatus status{TenantResolutionStatus::AccessDenied};
    std::optional<middleware::TenantContext> context;
};

/**
 * Repository interface for server-side tenant membership resolution and tenant-scoped queries.
 */
class ITenantRepository {
public:
    virtual ~ITenantRepository() = default;

    // Fail closed for repositories without an entitlement implementation.
    virtual bool planFeatureEnabled(std::uint64_t, const std::string&) { return false; }

    /**
     * Resolve an active TenantContext for `userId`.
     * If `targetRestaurantId` is omitted, resolves the user's single active workspace
     * (or returns AmbiguousWorkspace if the user belongs to multiple active restaurants).
     */
    virtual TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> targetRestaurantId) = 0;

    /**
     * Fetch restaurant details strictly scoped to `ctx.restaurantId`.
     */
    virtual std::optional<models::RestaurantSummary> findRestaurantByContext(
        const middleware::TenantContext& ctx) = 0;
};

class MySqlTenantRepository final : public ITenantRepository {
public:
    explicit MySqlTenantRepository(std::shared_ptr<DrogonDatabase> database);
    bool planFeatureEnabled(std::uint64_t restaurantId, const std::string& feature) override;

    TenantResolutionResult resolveMembership(
        std::uint64_t userId,
        std::optional<std::uint64_t> targetRestaurantId) override;

    std::optional<models::RestaurantSummary> findRestaurantByContext(
        const middleware::TenantContext& ctx) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
