#pragma once

#include "middleware/TenantMiddleware.h"

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>

#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>

namespace restaurant::rbac {

namespace Permissions {
inline constexpr std::string_view kPlatformRestaurantsManage = "platform.restaurants.manage";
inline constexpr std::string_view kPlatformPlansManage = "platform.plans.manage";
inline constexpr std::string_view kPlatformMetricsRead = "platform.metrics.read";

inline constexpr std::string_view kRestaurantSettingsManage = "restaurant.settings.manage";
inline constexpr std::string_view kEmployeesRead = "employees.read";
inline constexpr std::string_view kEmployeesManage = "employees.manage";
inline constexpr std::string_view kMenuRead = "menu.read";
inline constexpr std::string_view kMenuManage = "menu.manage";
inline constexpr std::string_view kTablesRead = "tables.read";
inline constexpr std::string_view kTablesManage = "tables.manage";
inline constexpr std::string_view kOrdersRead = "orders.read";
inline constexpr std::string_view kOrdersCreate = "orders.create";
inline constexpr std::string_view kOrdersServe = "orders.serve";
inline constexpr std::string_view kOrdersCancel = "orders.cancel";
inline constexpr std::string_view kKitchenRead = "kitchen.read";
inline constexpr std::string_view kKitchenUpdate = "kitchen.update";
inline constexpr std::string_view kBillingRead = "billing.read";
inline constexpr std::string_view kBillingManage = "billing.manage";
inline constexpr std::string_view kRefundRequest = "billing.refund.request";
inline constexpr std::string_view kRefundApprove = "billing.refund.approve";
inline constexpr std::string_view kInventoryRead = "inventory.read";
inline constexpr std::string_view kInventoryManage = "inventory.manage";
inline constexpr std::string_view kReportsRead = "reports.read";
}  // namespace Permissions

/**
 * Reusable Role-Based & Permission-Based Access Control guard built on top of TenantMiddleware.
 */
class RbacGuard {
public:
    static middleware::TenantAuthOutcome requirePermission(
        const std::shared_ptr<middleware::TenantMiddleware>& tenantMiddleware,
        const drogon::HttpRequestPtr& req,
        std::string_view requiredPermission,
        const std::optional<std::string>& rawPathRestaurantId = std::nullopt);

    static middleware::TenantAuthOutcome requireAnyPermission(
        const std::shared_ptr<middleware::TenantMiddleware>& tenantMiddleware,
        const drogon::HttpRequestPtr& req,
        std::initializer_list<std::string_view> requiredPermissions,
        const std::optional<std::string>& rawPathRestaurantId = std::nullopt);

    static middleware::TenantAuthOutcome requireRole(
        const std::shared_ptr<middleware::TenantMiddleware>& tenantMiddleware,
        const drogon::HttpRequestPtr& req,
        std::initializer_list<std::string_view> allowedRoles,
        const std::optional<std::string>& rawPathRestaurantId = std::nullopt);

    static drogon::HttpResponsePtr permissionDeniedResponse(std::string_view requiredPermission);
};

}  // namespace restaurant::rbac
