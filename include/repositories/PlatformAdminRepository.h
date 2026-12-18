#pragma once

#include "models/PlatformAdmin.h"
#include "models/Subscription.h"
#include "repositories/Database.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class PlatformAdminRepoStatus {
    Ok,
    NotFound,
    DuplicatePlanCodeOrName,
    InvalidState
};

struct AdminPlanInput {
    std::string planCode;
    std::string planName;
    std::string priceDecimal{"0.00"};
    std::string billingCycle{"MONTHLY"};
    std::uint32_t maxEmployees{5};
    std::uint32_t maxTables{10};
    std::uint32_t maxMenuItems{50};
    std::map<std::string, bool> features;
    bool isActive{true};
};

struct AdminPlanPatchInput {
    std::optional<std::string> planName;
    std::optional<std::string> priceDecimal;
    std::optional<std::string> billingCycle;
    std::optional<std::uint32_t> maxEmployees;
    std::optional<std::uint32_t> maxTables;
    std::optional<std::uint32_t> maxMenuItems;
    std::optional<std::map<std::string, bool>> features;
    std::optional<bool> isActive;
};

struct AdminRestaurantStatusRepoResult {
    PlatformAdminRepoStatus status{PlatformAdminRepoStatus::Ok};
    std::optional<models::AdminRestaurantSummary> summary;
};

struct AdminPlanRepoResult {
    PlatformAdminRepoStatus status{PlatformAdminRepoStatus::Ok};
    std::optional<models::SubscriptionPlanRecord> plan;
    std::string detailMessage;
};

class IPlatformAdminRepository {
public:
    virtual ~IPlatformAdminRepository() = default;

    virtual models::PlatformOverviewRecord getOverview() = 0;

    virtual std::vector<models::AdminRestaurantSummary> listRestaurants(
        const std::optional<std::string>& statusFilter,
        const std::optional<std::string>& search) = 0;

    virtual std::optional<models::AdminRestaurantDetail> getRestaurantDetail(
        std::uint64_t restaurantId) = 0;

    virtual AdminRestaurantStatusRepoResult updateRestaurantStatus(
        std::uint64_t actorUserId,
        std::uint64_t restaurantId,
        const std::string& targetStatus,
        const std::optional<std::string>& reason) = 0;

    virtual std::vector<models::SubscriptionPlanRecord> listAllPlans() = 0;

    virtual AdminPlanRepoResult createPlan(std::uint64_t actorUserId,
                                           const AdminPlanInput& input) = 0;

    virtual AdminPlanRepoResult updatePlan(std::uint64_t actorUserId,
                                           std::uint64_t planId,
                                           const AdminPlanPatchInput& input) = 0;

    virtual std::vector<models::AdminAuditLogRow> listAuditLogs(
        std::optional<std::uint64_t> restaurantIdFilter,
        const std::optional<std::string>& actionFilter,
        std::uint32_t limit) = 0;
};

class MySqlPlatformAdminRepository final : public IPlatformAdminRepository {
public:
    explicit MySqlPlatformAdminRepository(std::shared_ptr<DrogonDatabase> database);

    models::PlatformOverviewRecord getOverview() override;

    std::vector<models::AdminRestaurantSummary> listRestaurants(
        const std::optional<std::string>& statusFilter,
        const std::optional<std::string>& search) override;

    std::optional<models::AdminRestaurantDetail> getRestaurantDetail(
        std::uint64_t restaurantId) override;

    AdminRestaurantStatusRepoResult updateRestaurantStatus(
        std::uint64_t actorUserId,
        std::uint64_t restaurantId,
        const std::string& targetStatus,
        const std::optional<std::string>& reason) override;

    std::vector<models::SubscriptionPlanRecord> listAllPlans() override;

    AdminPlanRepoResult createPlan(std::uint64_t actorUserId,
                                   const AdminPlanInput& input) override;

    AdminPlanRepoResult updatePlan(std::uint64_t actorUserId,
                                   std::uint64_t planId,
                                   const AdminPlanPatchInput& input) override;

    std::vector<models::AdminAuditLogRow> listAuditLogs(
        std::optional<std::uint64_t> restaurantIdFilter,
        const std::optional<std::string>& actionFilter,
        std::uint32_t limit) override;

private:
    drogon::orm::DbClientPtr db() const;

    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
