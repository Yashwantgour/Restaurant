#pragma once

#include "middleware/TenantContext.h"
#include "models/Restaurant.h"
#include "repositories/Database.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::repositories {

enum class UpdateProfileStatus {
    Updated,
    DuplicateSlug,
    NotFound
};

struct UpdateProfileResult {
    UpdateProfileStatus status{UpdateProfileStatus::Updated};
    std::optional<models::RestaurantSummary> restaurant;
};

/**
 * Tenant-scoped repository for restaurant profile and key-value settings.
 * Every method requires a trusted TenantContext.
 */
class IRestaurantRepository {
public:
    virtual ~IRestaurantRepository() = default;

    virtual std::optional<models::RestaurantSummary> getProfile(
        const middleware::TenantContext& ctx) = 0;

    virtual UpdateProfileResult updateProfile(
        const middleware::TenantContext& ctx,
        const models::RestaurantProfilePatch& patch) = 0;

    virtual std::vector<models::RestaurantSettingItem> getSettings(
        const middleware::TenantContext& ctx) = 0;

    virtual std::vector<models::RestaurantSettingItem> upsertSettings(
        const middleware::TenantContext& ctx,
        const std::vector<std::pair<std::string, std::string>>& items,
        bool replaceAll) = 0;
};

class MySqlRestaurantRepository final : public IRestaurantRepository {
public:
    explicit MySqlRestaurantRepository(std::shared_ptr<DrogonDatabase> database);

    std::optional<models::RestaurantSummary> getProfile(
        const middleware::TenantContext& ctx) override;

    UpdateProfileResult updateProfile(
        const middleware::TenantContext& ctx,
        const models::RestaurantProfilePatch& patch) override;

    std::vector<models::RestaurantSettingItem> getSettings(
        const middleware::TenantContext& ctx) override;

    std::vector<models::RestaurantSettingItem> upsertSettings(
        const middleware::TenantContext& ctx,
        const std::vector<std::pair<std::string, std::string>>& items,
        bool replaceAll) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
