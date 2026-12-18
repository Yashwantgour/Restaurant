#include "services/SubscriptionService.h"

#include "middleware/Rbac.h"
#include "validators/AuthValidator.h"

#include <cctype>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::services {
namespace {

std::string toUpperAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return s;
}

bool isValidPlanCodeFormat(std::string_view code) noexcept {
    if (code.empty() || code.size() > 40) {
        return false;
    }
    for (unsigned char ch : code) {
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

}  // namespace

SubscriptionService::SubscriptionService(
    std::shared_ptr<repositories::ISubscriptionRepository> repo)
    : repo_(std::move(repo)) {
    if (!repo_) {
        throw std::invalid_argument("SubscriptionService requires a non-null ISubscriptionRepository");
    }
}

std::vector<models::SubscriptionPlanRecord> SubscriptionService::listPlans() {
    return repo_->listActivePlans();
}

SubscriptionServiceResult<models::SubscriptionOverviewRecord>
SubscriptionService::getCurrentOverview(const middleware::TenantContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRestaurantSettingsManage))) {
        return {false, SubscriptionErrorCode::Forbidden,
                "Missing permission: restaurant.settings.manage", std::nullopt};
    }

    models::SubscriptionOverviewRecord ov;
    ov.current = repo_->getCurrentSubscription(ctx.restaurantId);
    ov.availablePlans = repo_->listActivePlans();
    ov.history = repo_->listHistory(ctx.restaurantId);
    return {true, SubscriptionErrorCode::None, "", std::move(ov)};
}

SubscriptionServiceResult<models::SubscriptionUsageRecord> SubscriptionService::getUsage(
    const middleware::TenantContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRestaurantSettingsManage))) {
        return {false, SubscriptionErrorCode::Forbidden,
                "Missing permission: restaurant.settings.manage", std::nullopt};
    }
    return {true, SubscriptionErrorCode::None, "", repo_->getUsage(ctx.restaurantId)};
}

SubscriptionServiceResult<bool> SubscriptionService::checkFeatureEnabled(
    const middleware::TenantContext& ctx,
    const std::string& featureKey) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRestaurantSettingsManage))) {
        return {false, SubscriptionErrorCode::Forbidden,
                "Missing permission: restaurant.settings.manage", std::nullopt};
    }
    const auto sub = repo_->getCurrentSubscription(ctx.restaurantId);
    const auto it = sub.features.find(featureKey);
    const bool enabled = (it != sub.features.end() && it->second);
    return {true, SubscriptionErrorCode::None, "", enabled};
}

SubscriptionServiceResult<models::SubscriptionRecord> SubscriptionService::changePlan(
    const middleware::TenantContext& ctx,
    const std::string& rawPlanCode) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRestaurantSettingsManage))) {
        return {false, SubscriptionErrorCode::Forbidden,
                "Missing permission: restaurant.settings.manage", std::nullopt};
    }

    const std::string planCode = toUpperAscii(validators::AuthValidator::trim(rawPlanCode));
    if (!isValidPlanCodeFormat(planCode)) {
        return {false, SubscriptionErrorCode::ValidationError,
                "planCode must be 1 to 40 uppercase alphanumeric, '_' or '-' characters",
                std::nullopt};
    }

    const auto res = repo_->changePlan(ctx.restaurantId, ctx.userId, planCode);
    switch (res.status) {
        case repositories::SubscriptionRepoStatus::Ok:
            return {true, SubscriptionErrorCode::None, "", res.subscription};
        case repositories::SubscriptionRepoStatus::PlanNotFound:
            return {false, SubscriptionErrorCode::NotFound, "Subscription plan not found",
                    std::nullopt};
        case repositories::SubscriptionRepoStatus::PlanInactive:
            return {false, SubscriptionErrorCode::Conflict, "Subscription plan is inactive",
                    std::nullopt};
        case repositories::SubscriptionRepoStatus::DowngradeUsageExceeded:
            return {false, SubscriptionErrorCode::Conflict,
                    res.detailMessage.empty()
                        ? "Current workspace usage exceeds target plan limits"
                        : res.detailMessage,
                    std::nullopt};
        default:
            return {false, SubscriptionErrorCode::Conflict, "Unable to change subscription plan",
                    std::nullopt};
    }
}

SubscriptionServiceResult<models::SubscriptionRecord> SubscriptionService::renewSubscription(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawPlanCode) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRestaurantSettingsManage))) {
        return {false, SubscriptionErrorCode::Forbidden,
                "Missing permission: restaurant.settings.manage", std::nullopt};
    }

    std::optional<std::string> cleanPlanCode;
    if (rawPlanCode.has_value()) {
        const std::string trimmed = toUpperAscii(validators::AuthValidator::trim(*rawPlanCode));
        if (!trimmed.empty()) {
            if (!isValidPlanCodeFormat(trimmed)) {
                return {false, SubscriptionErrorCode::ValidationError,
                        "planCode must be 1 to 40 uppercase alphanumeric, '_' or '-' characters",
                        std::nullopt};
            }
            cleanPlanCode = trimmed;
        }
    }

    const auto res = repo_->renewSubscription(ctx.restaurantId, ctx.userId, cleanPlanCode);
    switch (res.status) {
        case repositories::SubscriptionRepoStatus::Ok:
            return {true, SubscriptionErrorCode::None, "", res.subscription};
        case repositories::SubscriptionRepoStatus::PlanNotFound:
        case repositories::SubscriptionRepoStatus::NoSubscription:
            return {false, SubscriptionErrorCode::NotFound,
                    res.detailMessage.empty() ? "Subscription or plan not found"
                                              : res.detailMessage,
                    std::nullopt};
        case repositories::SubscriptionRepoStatus::PlanInactive:
        case repositories::SubscriptionRepoStatus::DowngradeUsageExceeded:
        case repositories::SubscriptionRepoStatus::FreePlanNoRenewal:
        case repositories::SubscriptionRepoStatus::AlreadyCancelledOrInactive:
            return {false, SubscriptionErrorCode::Conflict,
                    res.detailMessage.empty() ? "Unable to renew subscription" : res.detailMessage,
                    std::nullopt};
        default:
            return {false, SubscriptionErrorCode::Conflict, "Unable to renew subscription",
                    std::nullopt};
    }
}

SubscriptionServiceResult<models::SubscriptionRecord> SubscriptionService::cancelPaidSubscription(
    const middleware::TenantContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kRestaurantSettingsManage))) {
        return {false, SubscriptionErrorCode::Forbidden,
                "Missing permission: restaurant.settings.manage", std::nullopt};
    }

    const auto res = repo_->cancelPaidSubscription(ctx.restaurantId, ctx.userId);
    if (res.status != repositories::SubscriptionRepoStatus::Ok) {
        return {false, SubscriptionErrorCode::Conflict,
                res.detailMessage.empty() ? "No active paid subscription to cancel"
                                          : res.detailMessage,
                std::nullopt};
    }
    return {true, SubscriptionErrorCode::None, "", res.subscription};
}

}  // namespace restaurant::services
