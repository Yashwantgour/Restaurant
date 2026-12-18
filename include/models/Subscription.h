#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct SubscriptionPlanRecord {
    std::uint64_t planId{0};
    std::string planCode;
    std::string planName;
    std::string price{"0.00"};
    std::string billingCycle{"FREE"};
    std::uint32_t maxEmployees{5};
    std::uint32_t maxTables{10};
    std::uint32_t maxMenuItems{50};
    std::map<std::string, bool> features;
    bool isActive{true};
};

struct SubscriptionUsageRecord {
    std::uint32_t employeesUsed{0};
    std::uint32_t maxEmployees{5};
    std::uint32_t tablesUsed{0};
    std::uint32_t maxTables{10};
    std::uint32_t menuItemsUsed{0};
    std::uint32_t maxMenuItems{50};
    bool employeesAtLimit{false};
    bool tablesAtLimit{false};
    bool menuItemsAtLimit{false};
};

struct SubscriptionRecord {
    std::uint64_t subscriptionId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t planId{0};
    std::string planCode{"FREE"};
    std::string planName{"Free"};
    std::string price{"0.00"};
    std::string billingCycle{"FREE"};
    std::string status{"ACTIVE"};
    bool isExpired{false};
    std::string startDate;
    std::optional<std::string> endDate;
    std::optional<std::int64_t> daysRemaining;
    std::string effectivePlanCode{"FREE"};
    std::map<std::string, bool> features;
    SubscriptionUsageRecord usage;
};

struct SubscriptionHistoryItem {
    std::uint64_t subscriptionId{0};
    std::string planCode;
    std::string planName;
    std::string price{"0.00"};
    std::string billingCycle;
    std::string status;
    std::string startDate;
    std::optional<std::string> endDate;
    std::string createdAt;
};

struct SubscriptionOverviewRecord {
    SubscriptionRecord current;
    std::vector<SubscriptionPlanRecord> availablePlans;
    std::vector<SubscriptionHistoryItem> history;
};

}  // namespace restaurant::models
