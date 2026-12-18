#pragma once

#include "middleware/TenantContext.h"
#include "models/Employee.h"
#include "repositories/EmployeeRepository.h"
#include "services/EmailSender.h"
#include "utils/PasswordHasher.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class EmployeeErrorCode {
    None,
    ValidationError,
    Forbidden,
    NotFound,
    AlreadyMember,
    PlanLimitReached,
    InvalidOrExpiredToken
};

struct EmployeeResult {
    bool ok{false};
    EmployeeErrorCode errorCode{EmployeeErrorCode::None};
    std::string message;
    std::optional<models::EmployeeRecord> employee;
    std::vector<models::EmployeeRecord> employees;
};

struct InviteEmployeeRequest {
    std::string name;
    std::string email;
    std::string role;
    std::optional<std::string> phone;
    std::optional<std::string> password;
};

/**
 * Business service for tenant-scoped staff onboarding, role/status management, and plan limits.
 */
class EmployeeService {
public:
    EmployeeService(std::shared_ptr<repositories::IEmployeeRepository> repo,
                    std::shared_ptr<utils::IPasswordHasher> hasher,
                    std::shared_ptr<IEmailSender> emailSender,
                    std::string frontendBaseUrl);

    EmployeeResult inviteEmployee(const middleware::TenantContext& ctx,
                                  const InviteEmployeeRequest& request);

    EmployeeResult listEmployees(const middleware::TenantContext& ctx);

    EmployeeResult getEmployee(const middleware::TenantContext& ctx,
                               std::uint64_t memberId);

    EmployeeResult updateRole(const middleware::TenantContext& ctx,
                              std::uint64_t memberId,
                              const std::string& rawRole);

    EmployeeResult updateStatus(const middleware::TenantContext& ctx,
                                std::uint64_t memberId,
                                const std::string& rawStatus);

    EmployeeResult removeEmployee(const middleware::TenantContext& ctx,
                                  std::uint64_t memberId);

    EmployeeResult acceptInvite(const std::string& rawToken,
                                const std::string& newPassword,
                                const std::optional<std::string>& updatedName = std::nullopt);

    static bool isValidRestaurantRole(const std::string& role);
    static bool isValidMemberStatus(const std::string& status);

private:
    std::shared_ptr<repositories::IEmployeeRepository> repo_;
    std::shared_ptr<utils::IPasswordHasher> hasher_;
    std::shared_ptr<IEmailSender> emailSender_;
    std::string frontendBaseUrl_;
};

}  // namespace restaurant::services
