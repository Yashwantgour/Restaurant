#pragma once

#include "models/Subscription.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct SubscriptionPlanBreakdownRow {
    std::string planCode;
    std::string planName;
    std::string billingCycle;
    std::uint64_t activeCount{0};
    std::uint64_t expiredCount{0};
    std::uint64_t cancelledCount{0};
};

struct PlatformOverviewRecord {
    std::uint64_t totalRestaurants{0};
    std::uint64_t activeRestaurants{0};
    std::uint64_t suspendedRestaurants{0};
    std::uint64_t totalUsers{0};
    std::uint64_t activeUsers{0};
    std::uint64_t totalOrders{0};
    std::string nonCancelledOrderRevenue{"0.00"};
    std::string succeededPaymentsAmount{"0.00"};
    std::vector<SubscriptionPlanBreakdownRow> subscriptionsByPlan;
};

struct AdminRestaurantSummary {
    std::uint64_t restaurantId{0};
    std::string restaurantName;
    std::string slug;
    std::string restaurantType;
    std::string status;
    std::string currency{"INR"};
    std::optional<std::string> ownerName;
    std::optional<std::string> ownerEmail;
    std::string planCode{"FREE"};
    std::string planName{"Free"};
    std::string subscriptionStatus{"ACTIVE"};
    std::uint32_t employeeCount{0};
    std::uint32_t tableCount{0};
    std::uint32_t menuItemCount{0};
    std::uint64_t orderCount{0};
    std::string createdAt;
};

struct AdminAuditLogRow {
    std::uint64_t auditId{0};
    std::optional<std::uint64_t> restaurantId;
    std::optional<std::string> restaurantName;
    std::optional<std::uint64_t> actorUserId;
    std::optional<std::string> actorEmail;
    std::string action;
    std::string entityType;
    std::optional<std::string> entityId;
    std::optional<std::string> metadataJson;
    std::string createdAt;
};

struct AdminRestaurantDetail {
    AdminRestaurantSummary summary;
    std::optional<std::string> address;
    std::optional<std::string> phone;
    std::optional<std::string> email;
    std::string timezone{"UTC"};
    std::string taxRatePercent{"0.00"};
    std::string grossRevenue{"0.00"};
    std::string collectedPayments{"0.00"};
    SubscriptionRecord subscription;
    std::vector<AdminAuditLogRow> recentAuditLogs;
};

}  // namespace restaurant::models
