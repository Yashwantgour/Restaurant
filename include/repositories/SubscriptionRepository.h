#pragma once

#include "models/Subscription.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class SubscriptionRepoStatus {
    Ok,
    PlanNotFound,
    PlanInactive,
    NoSubscription,
    DowngradeUsageExceeded,
    FreePlanNoRenewal,
    AlreadyCancelledOrInactive
};

struct SubscriptionMutationRepoResult {
    SubscriptionRepoStatus status{SubscriptionRepoStatus::Ok};
    std::optional<models::SubscriptionRecord> subscription;
    std::string detailMessage;
};

class ISubscriptionRepository {
public:
    virtual ~ISubscriptionRepository() = default;

    virtual std::vector<models::SubscriptionPlanRecord> listActivePlans() = 0;

    virtual std::optional<models::SubscriptionPlanRecord> findPlanByCode(
        const std::string& planCode) = 0;

    virtual models::SubscriptionRecord getCurrentSubscription(std::uint64_t restaurantId) = 0;

    virtual models::SubscriptionUsageRecord getUsage(std::uint64_t restaurantId) = 0;

    virtual std::vector<models::SubscriptionHistoryItem> listHistory(
        std::uint64_t restaurantId) = 0;

    virtual SubscriptionMutationRepoResult changePlan(std::uint64_t restaurantId,
                                                      std::uint64_t actorUserId,
                                                      const std::string& targetPlanCode) = 0;

    virtual SubscriptionMutationRepoResult renewSubscription(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const std::optional<std::string>& optionalPlanCode) = 0;

    virtual SubscriptionMutationRepoResult cancelPaidSubscription(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId) = 0;
};

class MySqlSubscriptionRepository final : public ISubscriptionRepository {
public:
    explicit MySqlSubscriptionRepository(std::shared_ptr<DrogonDatabase> database);

    std::vector<models::SubscriptionPlanRecord> listActivePlans() override;

    std::optional<models::SubscriptionPlanRecord> findPlanByCode(
        const std::string& planCode) override;

    models::SubscriptionRecord getCurrentSubscription(std::uint64_t restaurantId) override;

    models::SubscriptionUsageRecord getUsage(std::uint64_t restaurantId) override;

    std::vector<models::SubscriptionHistoryItem> listHistory(
        std::uint64_t restaurantId) override;

    SubscriptionMutationRepoResult changePlan(std::uint64_t restaurantId,
                                              std::uint64_t actorUserId,
                                              const std::string& targetPlanCode) override;

    SubscriptionMutationRepoResult renewSubscription(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const std::optional<std::string>& optionalPlanCode) override;

    SubscriptionMutationRepoResult cancelPaidSubscription(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId) override;

private:
    drogon::orm::DbClientPtr db() const;

    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
