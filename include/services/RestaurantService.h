#pragma once

#include "middleware/TenantContext.h"
#include "models/Restaurant.h"
#include "repositories/RestaurantRepository.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace restaurant::services {

enum class RestaurantErrorCode {
    None,
    ValidationError,
    DuplicateSlug,
    NotFound
};

struct RestaurantProfileResult {
    bool ok{false};
    RestaurantErrorCode errorCode{RestaurantErrorCode::None};
    std::string message;
    std::optional<models::RestaurantSummary> restaurant;
};

struct RestaurantSettingsResult {
    bool ok{false};
    RestaurantErrorCode errorCode{RestaurantErrorCode::None};
    std::string message;
    std::vector<models::RestaurantSettingItem> settings;
};

/**
 * Business service for tenant-scoped restaurant profile and settings management.
 */
class RestaurantService {
public:
    explicit RestaurantService(std::shared_ptr<repositories::IRestaurantRepository> repo);

    RestaurantProfileResult getProfile(const middleware::TenantContext& ctx);

    RestaurantProfileResult updateProfile(const middleware::TenantContext& ctx,
                                          const models::RestaurantProfilePatch& rawPatch);

    RestaurantSettingsResult getSettings(const middleware::TenantContext& ctx);

    RestaurantSettingsResult updateSettings(
        const middleware::TenantContext& ctx,
        const std::vector<std::pair<std::string, std::string>>& rawItems,
        bool replaceAll);

private:
    std::shared_ptr<repositories::IRestaurantRepository> repo_;
};

}  // namespace restaurant::services
