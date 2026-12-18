#pragma once

#include "models/PlatformAdmin.h"
#include "models/Subscription.h"
#include "repositories/PlatformAdminRepository.h"
#include "repositories/PlatformRoleRepository.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class PlatformAdminErrorCode {
    None,
    ValidationError,
    Forbidden,
    NotFound,
    Conflict
};

template <typename T>
struct PlatformAdminServiceResult {
    bool ok{false};
    PlatformAdminErrorCode errorCode{PlatformAdminErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct CreatePlatformPlanRequest {
    std::string planCode;
    std::string planName;
    std::string price{"0.00"};
    std::optional<std::string> billingCycle;
    std::uint32_t maxEmployees{5};
    std::uint32_t maxTables{10};
    std::uint32_t maxMenuItems{50};
    std::map<std::string, bool> features;
    std::optional<bool> isActive;
};

struct UpdatePlatformPlanRequest {
    std::optional<std::string> planName;
    std::optional<std::string> price;
    std::optional<std::string> billingCycle;
    std::optional<std::uint32_t> maxEmployees;
    std::optional<std::uint32_t> maxTables;
    std::optional<std::uint32_t> maxMenuItems;
    std::optional<std::map<std::string, bool>> features;
    std::optional<bool> isActive;
};

class PlatformAdminService {
public:
    explicit PlatformAdminService(std::shared_ptr<repositories::IPlatformAdminRepository> repo);

    PlatformAdminServiceResult<models::PlatformOverviewRecord> getOverview(
        const repositories::PlatformAdminContext& ctx);

    PlatformAdminServiceResult<std::vector<models::AdminRestaurantSummary>> listRestaurants(
        const repositories::PlatformAdminContext& ctx,
        const std::optional<std::string>& rawStatus,
        const std::optional<std::string>& rawSearch);

    PlatformAdminServiceResult<models::AdminRestaurantDetail> getRestaurantDetail(
        const repositories::PlatformAdminContext& ctx,
        std::uint64_t restaurantId);

    PlatformAdminServiceResult<models::AdminRestaurantSummary> updateRestaurantStatus(
        const repositories::PlatformAdminContext& ctx,
        std::uint64_t restaurantId,
        const std::string& rawStatus,
        const std::optional<std::string>& rawReason);

    PlatformAdminServiceResult<std::vector<models::SubscriptionPlanRecord>> listAllPlans(
        const repositories::PlatformAdminContext& ctx);

    PlatformAdminServiceResult<models::SubscriptionPlanRecord> createPlan(
        const repositories::PlatformAdminContext& ctx,
        const CreatePlatformPlanRequest& req);

    PlatformAdminServiceResult<models::SubscriptionPlanRecord> updatePlan(
        const repositories::PlatformAdminContext& ctx,
        std::uint64_t planId,
        const UpdatePlatformPlanRequest& req);

    PlatformAdminServiceResult<std::vector<models::AdminAuditLogRow>> listAuditLogs(
        const repositories::PlatformAdminContext& ctx,
        std::optional<std::uint64_t> restaurantIdFilter,
        const std::optional<std::string>& rawActionFilter,
        std::optional<std::uint32_t> limit);

private:
    std::shared_ptr<repositories::IPlatformAdminRepository> repo_;
};

}  // namespace restaurant::services
