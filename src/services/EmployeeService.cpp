#include "services/EmployeeService.h"

#include "utils/Crypto.h"
#include "utils/Logger.h"
#include "validators/AuthValidator.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace restaurant::services {

namespace {

std::string toUpperTrim(const std::string& raw) {
    std::string s = validators::AuthValidator::trim(raw);
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return s;
}

EmployeeResult empError(EmployeeErrorCode code, std::string message) {
    EmployeeResult r;
    r.ok = false;
    r.errorCode = code;
    r.message = std::move(message);
    return r;
}

EmployeeResult mapMutationFailure(repositories::EmployeeMutationStatus status) {
    using repositories::EmployeeMutationStatus;
    switch (status) {
        case EmployeeMutationStatus::NotFound:
            return empError(EmployeeErrorCode::NotFound, "Employee member was not found");
        case EmployeeMutationStatus::CannotModifyOwner:
            return empError(EmployeeErrorCode::Forbidden,
                            "Only a Restaurant Owner can manage Owner memberships or roles");
        case EmployeeMutationStatus::LastOwnerProtected:
            return empError(EmployeeErrorCode::Forbidden,
                            "Cannot demote, suspend, or remove the last active Owner");
        case EmployeeMutationStatus::CannotModifySelf:
            return empError(EmployeeErrorCode::Forbidden,
                            "You cannot suspend or remove your own active membership");
        case EmployeeMutationStatus::Updated:
            return empError(EmployeeErrorCode::None, "");
    }
    return empError(EmployeeErrorCode::NotFound, "Employee member was not found");
}

}  // namespace

EmployeeService::EmployeeService(std::shared_ptr<repositories::IEmployeeRepository> repo,
                                 std::shared_ptr<utils::IPasswordHasher> hasher,
                                 std::shared_ptr<IEmailSender> emailSender,
                                 std::string frontendBaseUrl)
    : repo_(std::move(repo)),
      hasher_(std::move(hasher)),
      emailSender_(std::move(emailSender)),
      frontendBaseUrl_(std::move(frontendBaseUrl)) {
    if (!repo_ || !hasher_ || !emailSender_) {
        throw std::invalid_argument("EmployeeService dependencies must not be null");
    }
}

bool EmployeeService::isValidRestaurantRole(const std::string& role) {
    return role == "OWNER" || role == "MANAGER" || role == "WAITER" ||
           role == "CHEF" || role == "CASHIER" || role == "INVENTORY_MANAGER";
}

bool EmployeeService::isValidMemberStatus(const std::string& status) {
    return status == "ACTIVE" || status == "SUSPENDED";
}

EmployeeResult EmployeeService::inviteEmployee(const middleware::TenantContext& ctx,
                                               const InviteEmployeeRequest& request) {
    using validators::AuthValidator;

    std::string err;
    const std::string cleanedName = AuthValidator::trim(request.name);
    if (!AuthValidator::isValidName(cleanedName, err)) {
        return empError(EmployeeErrorCode::ValidationError, err);
    }

    const std::string normalizedEmail = AuthValidator::normalizeEmail(request.email);
    if (!AuthValidator::isValidEmail(normalizedEmail, err)) {
        return empError(EmployeeErrorCode::ValidationError, err);
    }

    const std::string role = toUpperTrim(request.role);
    if (!isValidRestaurantRole(role)) {
        return empError(EmployeeErrorCode::ValidationError,
                        "Role must be one of: OWNER, MANAGER, WAITER, CHEF, CASHIER, INVENTORY_MANAGER");
    }

    if (ctx.role != "OWNER" && role == "OWNER") {
        return empError(EmployeeErrorCode::Forbidden,
                        "Only a Restaurant Owner can assign the OWNER role");
    }

    std::optional<std::string> cleanedPhone;
    if (request.phone.has_value() && !AuthValidator::trim(*request.phone).empty()) {
        cleanedPhone = AuthValidator::trim(*request.phone);
        if (!AuthValidator::isValidPhone(cleanedPhone, err)) {
            return empError(EmployeeErrorCode::ValidationError, err);
        }
    }

    models::InviteEmployeeInput input;
    input.name = cleanedName;
    input.normalizedEmail = normalizedEmail;
    input.phone = cleanedPhone;
    input.role = role;

    std::optional<std::string> rawInviteToken;
    if (request.password.has_value() && !request.password->empty()) {
        if (!AuthValidator::isValidPassword(*request.password, err)) {
            return empError(EmployeeErrorCode::ValidationError, err);
        }
        input.hasInitialPassword = true;
        input.passwordHash = hasher_->hash(*request.password);
    } else {
        input.hasInitialPassword = false;
        const std::string lockedSecret = utils::Crypto::generateRandomTokenHex(24);
        input.passwordHash = hasher_->hash(lockedSecret);
        rawInviteToken = utils::Crypto::generateRandomTokenHex(32);
        input.inviteTokenHash = utils::Crypto::sha256Hex(*rawInviteToken);
    }

    const auto repoRes = repo_->inviteOrCreateEmployee(ctx, input);
    switch (repoRes.status) {
        case repositories::InviteEmployeeRepoStatus::Created: {
            EmployeeResult out;
            out.ok = true;
            out.message = "Employee added to restaurant workspace";
            out.employee = repoRes.employee;
            if (repoRes.newUserCreated && rawInviteToken.has_value()) {
                const std::string inviteUrl =
                    frontendBaseUrl_ + "/accept-invite?token=" + *rawInviteToken;
                try {
                    emailSender_->sendEmployeeInviteEmail(
                        normalizedEmail, cleanedName, role, inviteUrl, *rawInviteToken);
                } catch (const std::exception&) {
                    utils::Logger::instance().warn("EmployeeService", "Employee invitation email delivery failed");
                    out.message = "Employee added to restaurant workspace. Invitation email delivery failed.";
                }
            }
            return out;
        }
        case repositories::InviteEmployeeRepoStatus::AlreadyMember:
            return empError(EmployeeErrorCode::AlreadyMember,
                            "User is already a member of this restaurant");
        case repositories::InviteEmployeeRepoStatus::PlanLimitReached:
            return empError(EmployeeErrorCode::PlanLimitReached,
                            "Active subscription plan employee limit reached; upgrade plan to add more staff");
    }

    return empError(EmployeeErrorCode::ValidationError, "Unable to invite employee");
}

EmployeeResult EmployeeService::listEmployees(const middleware::TenantContext& ctx) {
    EmployeeResult res;
    res.ok = true;
    res.employees = repo_->listEmployees(ctx);
    return res;
}

EmployeeResult EmployeeService::getEmployee(const middleware::TenantContext& ctx,
                                            std::uint64_t memberId) {
    const auto rec = repo_->findEmployeeById(ctx, memberId);
    if (!rec.has_value()) {
        return empError(EmployeeErrorCode::NotFound, "Employee member was not found");
    }
    EmployeeResult res;
    res.ok = true;
    res.employee = rec;
    return res;
}

EmployeeResult EmployeeService::updateRole(const middleware::TenantContext& ctx,
                                           std::uint64_t memberId,
                                           const std::string& rawRole) {
    const std::string role = toUpperTrim(rawRole);
    if (!isValidRestaurantRole(role)) {
        return empError(EmployeeErrorCode::ValidationError,
                        "Role must be one of: OWNER, MANAGER, WAITER, CHEF, CASHIER, INVENTORY_MANAGER");
    }

    const auto res = repo_->updateEmployeeRole(ctx, memberId, role);
    if (res.status != repositories::EmployeeMutationStatus::Updated) {
        return mapMutationFailure(res.status);
    }

    EmployeeResult out;
    out.ok = true;
    out.message = "Employee role updated";
    out.employee = res.employee;
    return out;
}

EmployeeResult EmployeeService::updateStatus(const middleware::TenantContext& ctx,
                                             std::uint64_t memberId,
                                             const std::string& rawStatus) {
    const std::string status = toUpperTrim(rawStatus);
    if (!isValidMemberStatus(status)) {
        return empError(EmployeeErrorCode::ValidationError,
                        "Status must be ACTIVE or SUSPENDED");
    }

    const auto res = repo_->updateEmployeeStatus(ctx, memberId, status);
    if (res.status != repositories::EmployeeMutationStatus::Updated) {
        return mapMutationFailure(res.status);
    }

    EmployeeResult out;
    out.ok = true;
    out.message = "Employee status updated";
    out.employee = res.employee;
    return out;
}

EmployeeResult EmployeeService::removeEmployee(const middleware::TenantContext& ctx,
                                               std::uint64_t memberId) {
    const auto res = repo_->removeEmployee(ctx, memberId);
    if (res.status != repositories::EmployeeMutationStatus::Updated) {
        return mapMutationFailure(res.status);
    }

    EmployeeResult out;
    out.ok = true;
    out.message = "Employee removed from restaurant workspace";
    return out;
}

EmployeeResult EmployeeService::acceptInvite(
    const std::string& rawToken,
    const std::string& newPassword,
    const std::optional<std::string>& updatedName) {
    using validators::AuthValidator;

    std::string err;
    if (!AuthValidator::isValidToken(rawToken, err)) {
        return empError(EmployeeErrorCode::ValidationError, err);
    }
    if (!AuthValidator::isValidPassword(newPassword, err)) {
        return empError(EmployeeErrorCode::ValidationError, err);
    }

    std::optional<std::string> cleanedName;
    if (updatedName.has_value() && !AuthValidator::trim(*updatedName).empty()) {
        const std::string nm = AuthValidator::trim(*updatedName);
        if (!AuthValidator::isValidName(nm, err)) {
            return empError(EmployeeErrorCode::ValidationError, err);
        }
        cleanedName = nm;
    }

    const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);
    const std::string newHash = hasher_->hash(newPassword);
    const auto status = repo_->acceptInvitation(tokenHash, newHash, cleanedName);

    switch (status) {
        case repositories::AcceptInviteRepoStatus::Accepted: {
            EmployeeResult out;
            out.ok = true;
            out.message = "Invitation accepted. You can now log in.";
            return out;
        }
        case repositories::AcceptInviteRepoStatus::Expired:
            return empError(EmployeeErrorCode::InvalidOrExpiredToken,
                            "Invitation token has expired");
        case repositories::AcceptInviteRepoStatus::InvalidOrUsed:
            return empError(EmployeeErrorCode::InvalidOrExpiredToken,
                            "Invitation token is invalid or has already been used");
    }
    return empError(EmployeeErrorCode::InvalidOrExpiredToken, "Invalid invitation token");
}

}  // namespace restaurant::services
