#pragma once

#include "middleware/TenantContext.h"
#include "models/Subscription.h"
#include "repositories/SubscriptionRepository.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class SubscriptionErrorCode {
    None,
    ValidationError,
    Forbidden,
    NotFound,
    Conflict
};

template <typename T>
struct SubscriptionServiceResult {
    bool ok{false};
    SubscriptionErrorCode errorCode{SubscriptionErrorCode::None};
    std::string message;
    std::optional<T> data;
};

class SubscriptionService {
public:
    explicit SubscriptionService(std::shared_ptr<repositories::ISubscriptionRepository> repo);

    std::vector<models::SubscriptionPlanRecord> listPlans();

    SubscriptionServiceResult<models::SubscriptionOverviewRecord> getCurrentOverview(
        const middleware::TenantContext& ctx);

    SubscriptionServiceResult<models::SubscriptionUsageRecord> getUsage(
        const middleware::TenantContext& ctx);

    SubscriptionServiceResult<bool> checkFeatureEnabled(
        const middleware::TenantContext& ctx,
        const std::string& featureKey);

    SubscriptionServiceResult<models::SubscriptionRecord> changePlan(
        const middleware::TenantContext& ctx,
        const std::string& rawPlanCode);

    SubscriptionServiceResult<models::SubscriptionRecord> renewSubscription(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawPlanCode);

    SubscriptionServiceResult<models::SubscriptionRecord> cancelPaidSubscription(
        const middleware::TenantContext& ctx);

private:
    std::shared_ptr<repositories::ISubscriptionRepository> repo_;
};

}  // namespace restaurant::services
