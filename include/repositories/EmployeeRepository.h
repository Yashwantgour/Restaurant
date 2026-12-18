#pragma once

#include "middleware/TenantContext.h"
#include "models/Employee.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class InviteEmployeeRepoStatus {
    Created,
    AlreadyMember,
    PlanLimitReached
};

struct InviteEmployeeRepoResult {
    InviteEmployeeRepoStatus status{InviteEmployeeRepoStatus::Created};
    std::optional<models::EmployeeRecord> employee;
    bool newUserCreated{false};
};

enum class EmployeeMutationStatus {
    Updated,
    NotFound,
    CannotModifyOwner,
    LastOwnerProtected,
    CannotModifySelf
};

struct EmployeeMutationResult {
    EmployeeMutationStatus status{EmployeeMutationStatus::Updated};
    std::optional<models::EmployeeRecord> employee;
};

enum class AcceptInviteRepoStatus {
    Accepted,
    InvalidOrUsed,
    Expired
};

/**
 * Tenant-scoped repository for employee invitations, listing, roles, statuses, and removal.
 */
class IEmployeeRepository {
public:
    virtual ~IEmployeeRepository() = default;

    virtual InviteEmployeeRepoResult inviteOrCreateEmployee(
        const middleware::TenantContext& ctx,
        const models::InviteEmployeeInput& input) = 0;

    virtual std::vector<models::EmployeeRecord> listEmployees(
        const middleware::TenantContext& ctx) = 0;

    virtual std::optional<models::EmployeeRecord> findEmployeeById(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId) = 0;

    virtual EmployeeMutationResult updateEmployeeRole(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId,
        const std::string& newRole) = 0;

    virtual EmployeeMutationResult updateEmployeeStatus(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId,
        const std::string& newStatus) = 0;

    virtual EmployeeMutationResult removeEmployee(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId) = 0;

    virtual AcceptInviteRepoStatus acceptInvitation(
        const std::string& tokenHash,
        const std::string& newPasswordHash,
        const std::optional<std::string>& updatedName) = 0;
};

class MySqlEmployeeRepository final : public IEmployeeRepository {
public:
    explicit MySqlEmployeeRepository(std::shared_ptr<DrogonDatabase> database);

    InviteEmployeeRepoResult inviteOrCreateEmployee(
        const middleware::TenantContext& ctx,
        const models::InviteEmployeeInput& input) override;

    std::vector<models::EmployeeRecord> listEmployees(
        const middleware::TenantContext& ctx) override;

    std::optional<models::EmployeeRecord> findEmployeeById(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId) override;

    EmployeeMutationResult updateEmployeeRole(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId,
        const std::string& newRole) override;

    EmployeeMutationResult updateEmployeeStatus(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId,
        const std::string& newStatus) override;

    EmployeeMutationResult removeEmployee(
        const middleware::TenantContext& ctx,
        std::uint64_t memberId) override;

    AcceptInviteRepoStatus acceptInvitation(
        const std::string& tokenHash,
        const std::string& newPasswordHash,
        const std::optional<std::string>& updatedName) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
