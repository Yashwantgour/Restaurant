#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace restaurant::models {

struct RestaurantSummary {
    std::uint64_t restaurantId{0};
    std::string restaurantName;
    std::string slug;
    std::string restaurantType{"GENERAL"};
    std::string timezone{"UTC"};
    std::string currency{"INR"};
    std::string status{"ACTIVE"};
    std::string role{"OWNER"};
    std::string membershipStatus{"ACTIVE"};
    std::string planCode{"FREE"};
    std::string planName{"Free"};
    std::string subscriptionStatus{"ACTIVE"};
    std::uint32_t maxEmployees{5};
    std::uint32_t maxTables{10};
    std::uint32_t maxMenuItems{50};
};

struct ProvisionedMembership {
    std::uint64_t memberId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t userId{0};
    std::string role{"OWNER"};
    std::string status{"ACTIVE"};
};

}  // namespace restaurant::models
