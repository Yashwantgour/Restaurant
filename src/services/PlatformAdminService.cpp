#include "services/PlatformAdminService.h"
#include "models/PlanFeatures.h"

#include "middleware/Rbac.h"
#include "validators/AuthValidator.h"

#include <iomanip>
#include <sstream>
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

bool hasControlChars(std::string_view text) noexcept {
    for (unsigned char ch : text) {
        if (ch == 0x7FU || ch < 0x20U) {
            return true;
        }
    }
    return false;
}

bool isValidRestaurantStatusFilter(const std::string& st) noexcept {
    return st == "ACTIVE" || st == "SUSPENDED" || st == "TRIAL" || st == "PENDING";
}

bool isValidRestaurantTargetStatus(const std::string& st) noexcept {
    return st == "ACTIVE" || st == "SUSPENDED";
}

bool isValidBillingCycle(const std::string& c) noexcept {
    return c == "FREE" || c == "MONTHLY" || c == "YEARLY";
}

bool isValidPlanCode(std::string_view code) noexcept {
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

bool parsePriceDecimal(std::string_view raw, std::string& normalizedOut, std::string& errOut) {
    errOut.clear();
    const std::string cleaned = validators::AuthValidator::trim(raw);
    if (cleaned.empty()) {
        errOut = "price is required";
        return false;
    }
    std::size_t dotPos = std::string::npos;
    for (std::size_t i = 0; i < cleaned.size(); ++i) {
        const auto ch = static_cast<unsigned char>(cleaned[i]);
        if (ch == '.') {
            if (dotPos != std::string::npos) {
                errOut = "Invalid price decimal format";
                return false;
            }
            dotPos = i;
        } else if (ch < '0' || ch > '9') {
            errOut = "price must be a non-negative decimal";
            return false;
        }
    }
    const std::string intPart =
        (dotPos == std::string::npos) ? cleaned : cleaned.substr(0, dotPos);
    const std::string fracPart =
        (dotPos == std::string::npos) ? "" : cleaned.substr(dotPos + 1);
    if (intPart.empty() || intPart.size() > 8 || fracPart.size() > 2 ||
        (dotPos != std::string::npos && fracPart.empty())) {
        errOut = "price must fit DECIMAL(10,2) with up to 2 decimal places";
        return false;
    }
    const unsigned long long whole = std::stoull(intPart);
    unsigned long long cents = 0;
    if (fracPart.size() == 1) {
        cents = std::stoull(fracPart) * 10;
    } else if (fracPart.size() == 2) {
        cents = std::stoull(fracPart);
    }
    std::ostringstream oss;
    oss << whole << '.' << std::setw(2) << std::setfill('0') << cents;
    normalizedOut = oss.str();
    return true;
}

}  // namespace

PlatformAdminService::PlatformAdminService(
    std::shared_ptr<repositories::IPlatformAdminRepository> repo)
    : repo_(std::move(repo)) {
    if (!repo_) {
        throw std::invalid_argument(
            "PlatformAdminService requires a non-null IPlatformAdminRepository");
    }
}

PlatformAdminServiceResult<models::PlatformOverviewRecord> PlatformAdminService::getOverview(
    const repositories::PlatformAdminContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformMetricsRead))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.metrics.read", std::nullopt};
    }
    return {true, PlatformAdminErrorCode::None, "", repo_->getOverview()};
}

PlatformAdminServiceResult<std::vector<models::AdminRestaurantSummary>>
PlatformAdminService::listRestaurants(const repositories::PlatformAdminContext& ctx,
                                      const std::optional<std::string>& rawStatus,
                                      const std::optional<std::string>& rawSearch) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformRestaurantsManage))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.restaurants.manage", std::nullopt};
    }

    std::optional<std::string> cleanStatus;
    if (rawStatus.has_value()) {
        const std::string st = toUpperAscii(validators::AuthValidator::trim(*rawStatus));
        if (!st.empty()) {
            if (!isValidRestaurantStatusFilter(st)) {
                return {false, PlatformAdminErrorCode::ValidationError,
                        "status filter must be ACTIVE, SUSPENDED, TRIAL, or PENDING",
                        std::nullopt};
            }
            cleanStatus = st;
        }
    }

    std::optional<std::string> cleanSearch;
    if (rawSearch.has_value()) {
        const std::string q = validators::AuthValidator::trim(*rawSearch);
        if (q.size() > 100 || hasControlChars(q)) {
            return {false, PlatformAdminErrorCode::ValidationError,
                    "search query must be <= 100 characters without control bytes", std::nullopt};
        }
        if (!q.empty()) {
            cleanSearch = q;
        }
    }

    return {true, PlatformAdminErrorCode::None, "",
            repo_->listRestaurants(cleanStatus, cleanSearch)};
}

PlatformAdminServiceResult<models::AdminRestaurantDetail> PlatformAdminService::getRestaurantDetail(
    const repositories::PlatformAdminContext& ctx,
    std::uint64_t restaurantId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformRestaurantsManage))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.restaurants.manage", std::nullopt};
    }
    if (restaurantId == 0) {
        return {false, PlatformAdminErrorCode::ValidationError, "restaurantId must be positive",
                std::nullopt};
    }
    auto detail = repo_->getRestaurantDetail(restaurantId);
    if (!detail.has_value()) {
        return {false, PlatformAdminErrorCode::NotFound, "Restaurant not found", std::nullopt};
    }
    return {true, PlatformAdminErrorCode::None, "", std::move(detail)};
}

PlatformAdminServiceResult<models::AdminRestaurantSummary>
PlatformAdminService::updateRestaurantStatus(const repositories::PlatformAdminContext& ctx,
                                             std::uint64_t restaurantId,
                                             const std::string& rawStatus,
                                             const std::optional<std::string>& rawReason) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformRestaurantsManage))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.restaurants.manage", std::nullopt};
    }
    if (restaurantId == 0) {
        return {false, PlatformAdminErrorCode::ValidationError, "restaurantId must be positive",
                std::nullopt};
    }

    const std::string targetStatus = toUpperAscii(validators::AuthValidator::trim(rawStatus));
    if (!isValidRestaurantTargetStatus(targetStatus)) {
        return {false, PlatformAdminErrorCode::ValidationError,
                "status must be ACTIVE or SUSPENDED", std::nullopt};
    }

    std::optional<std::string> cleanReason;
    if (rawReason.has_value()) {
        const std::string r = validators::AuthValidator::trim(*rawReason);
        if (r.size() > 255 || hasControlChars(r)) {
            return {false, PlatformAdminErrorCode::ValidationError,
                    "reason must be <= 255 characters without control bytes", std::nullopt};
        }
        if (!r.empty()) {
            cleanReason = r;
        }
    }

    const auto res = repo_->updateRestaurantStatus(ctx.userId, restaurantId, targetStatus, cleanReason);
    if (res.status == repositories::PlatformAdminRepoStatus::NotFound) {
        return {false, PlatformAdminErrorCode::NotFound, "Restaurant not found", std::nullopt};
    }
    return {true, PlatformAdminErrorCode::None, "", res.summary};
}

PlatformAdminServiceResult<std::vector<models::SubscriptionPlanRecord>>
PlatformAdminService::listAllPlans(const repositories::PlatformAdminContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformMetricsRead)) &&
        !ctx.hasPermission(std::string(rbac::Permissions::kPlatformPlansManage))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.plans.manage", std::nullopt};
    }
    return {true, PlatformAdminErrorCode::None, "", repo_->listAllPlans()};
}

PlatformAdminServiceResult<models::SubscriptionPlanRecord> PlatformAdminService::createPlan(
    const repositories::PlatformAdminContext& ctx,
    const CreatePlatformPlanRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformPlansManage))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.plans.manage", std::nullopt};
    }

    repositories::AdminPlanInput input;
    input.planCode = toUpperAscii(validators::AuthValidator::trim(req.planCode));
    if (!isValidPlanCode(input.planCode)) {
        return {false, PlatformAdminErrorCode::ValidationError,
                "planCode must be 1 to 40 uppercase alphanumeric, '_' or '-' characters",
                std::nullopt};
    }
    input.planName = validators::AuthValidator::trim(req.planName);
    if (input.planName.size() < 2 || input.planName.size() > 100 || hasControlChars(input.planName)) {
        return {false, PlatformAdminErrorCode::ValidationError,
                "planName must be 2 to 100 characters without control bytes", std::nullopt};
    }

    std::string err;
    if (!parsePriceDecimal(req.price, input.priceDecimal, err)) {
        return {false, PlatformAdminErrorCode::ValidationError, err, std::nullopt};
    }

    input.billingCycle =
        req.billingCycle.has_value() && !validators::AuthValidator::trim(*req.billingCycle).empty()
            ? toUpperAscii(validators::AuthValidator::trim(*req.billingCycle))
            : "MONTHLY";
    if (!isValidBillingCycle(input.billingCycle)) {
        return {false, PlatformAdminErrorCode::ValidationError,
                "billingCycle must be FREE, MONTHLY, or YEARLY", std::nullopt};
    }

    if (req.maxEmployees == 0 || req.maxTables == 0 || req.maxMenuItems == 0) {
        return {false, PlatformAdminErrorCode::ValidationError,
                "Plan quota limits (maxEmployees, maxTables, maxMenuItems) must be positive",
                std::nullopt};
    }

    input.maxEmployees = req.maxEmployees;
    input.maxTables = req.maxTables;
    input.maxMenuItems = req.maxMenuItems;
    input.features = models::normalizePlanFeatures(req.features);
    input.isActive = req.isActive.value_or(true);

    const auto res = repo_->createPlan(ctx.userId, input);
    if (res.status == repositories::PlatformAdminRepoStatus::DuplicatePlanCodeOrName) {
        return {false, PlatformAdminErrorCode::Conflict, res.detailMessage, std::nullopt};
    }
    return {true, PlatformAdminErrorCode::None, "", res.plan};
}

PlatformAdminServiceResult<models::SubscriptionPlanRecord> PlatformAdminService::updatePlan(
    const repositories::PlatformAdminContext& ctx,
    std::uint64_t planId,
    const UpdatePlatformPlanRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformPlansManage))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.plans.manage", std::nullopt};
    }
    if (planId == 0) {
        return {false, PlatformAdminErrorCode::ValidationError, "planId must be positive",
                std::nullopt};
    }

    repositories::AdminPlanPatchInput patch;
    if (req.planName.has_value()) {
        const std::string n = validators::AuthValidator::trim(*req.planName);
        if (n.size() < 2 || n.size() > 100 || hasControlChars(n)) {
            return {false, PlatformAdminErrorCode::ValidationError,
                    "planName must be 2 to 100 characters", std::nullopt};
        }
        patch.planName = n;
    }
    if (req.price.has_value()) {
        std::string normPrice;
        std::string err;
        if (!parsePriceDecimal(*req.price, normPrice, err)) {
            return {false, PlatformAdminErrorCode::ValidationError, err, std::nullopt};
        }
        patch.priceDecimal = normPrice;
    }
    if (req.billingCycle.has_value()) {
        const std::string c = toUpperAscii(validators::AuthValidator::trim(*req.billingCycle));
        if (!isValidBillingCycle(c)) {
            return {false, PlatformAdminErrorCode::ValidationError,
                    "billingCycle must be FREE, MONTHLY, or YEARLY", std::nullopt};
        }
        patch.billingCycle = c;
    }
    if (req.maxEmployees.has_value() && *req.maxEmployees == 0) {
        return {false, PlatformAdminErrorCode::ValidationError, "maxEmployees must be positive",
                std::nullopt};
    }
    if (req.maxTables.has_value() && *req.maxTables == 0) {
        return {false, PlatformAdminErrorCode::ValidationError, "maxTables must be positive",
                std::nullopt};
    }
    if (req.maxMenuItems.has_value() && *req.maxMenuItems == 0) {
        return {false, PlatformAdminErrorCode::ValidationError, "maxMenuItems must be positive",
                std::nullopt};
    }
    patch.maxEmployees = req.maxEmployees;
    patch.maxTables = req.maxTables;
    patch.maxMenuItems = req.maxMenuItems;
    if (req.features) patch.features = models::normalizePlanFeatures(*req.features);
    patch.isActive = req.isActive;

    const auto res = repo_->updatePlan(ctx.userId, planId, patch);
    if (res.status == repositories::PlatformAdminRepoStatus::NotFound) {
        return {false, PlatformAdminErrorCode::NotFound, "Subscription plan not found",
                std::nullopt};
    }
    if (res.status == repositories::PlatformAdminRepoStatus::DuplicatePlanCodeOrName) {
        return {false, PlatformAdminErrorCode::Conflict, res.detailMessage, std::nullopt};
    }
    return {true, PlatformAdminErrorCode::None, "", res.plan};
}

PlatformAdminServiceResult<std::vector<models::AdminAuditLogRow>> PlatformAdminService::listAuditLogs(
    const repositories::PlatformAdminContext& ctx,
    std::optional<std::uint64_t> restaurantIdFilter,
    const std::optional<std::string>& rawActionFilter,
    std::optional<std::uint32_t> limit) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kPlatformMetricsRead))) {
        return {false, PlatformAdminErrorCode::Forbidden,
                "Missing permission: platform.metrics.read", std::nullopt};
    }
    const std::uint32_t lim = limit.value_or(50);
    if (lim == 0 || lim > 200) {
        return {false, PlatformAdminErrorCode::ValidationError, "limit must be between 1 and 200",
                std::nullopt};
    }

    std::optional<std::string> cleanAction;
    if (rawActionFilter.has_value()) {
        const std::string a = toUpperAscii(validators::AuthValidator::trim(*rawActionFilter));
        if (a.size() > 100 || hasControlChars(a)) {
            return {false, PlatformAdminErrorCode::ValidationError,
                    "action filter must be <= 100 characters", std::nullopt};
        }
        if (!a.empty()) {
            cleanAction = a;
        }
    }

    return {true, PlatformAdminErrorCode::None, "",
            repo_->listAuditLogs(restaurantIdFilter, cleanAction, lim)};
}

}  // namespace restaurant::services
