#pragma once

#include "middleware/TenantMiddleware.h"
#include "services/EmployeeService.h"

#include <drogon/HttpController.h>

#include <memory>
#include <string>

namespace restaurant::controllers {

/**
 * Tenant-scoped employee lifecycle controller (/api/v1/employees).
 */
class EmployeeController final : public drogon::HttpController<EmployeeController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(EmployeeController::invite, "/api/v1/employees/invite", drogon::Post);
    ADD_METHOD_TO(EmployeeController::create, "/api/v1/employees", drogon::Post);
    ADD_METHOD_TO(EmployeeController::acceptInvite, "/api/v1/employees/accept-invite", drogon::Post);
    ADD_METHOD_TO(EmployeeController::list, "/api/v1/employees", drogon::Get);
    ADD_METHOD_TO(EmployeeController::getById, "/api/v1/employees/{memberId}", drogon::Get);
    ADD_METHOD_TO(EmployeeController::updateRole, "/api/v1/employees/{memberId}/role", drogon::Patch);
    ADD_METHOD_TO(EmployeeController::updateStatus, "/api/v1/employees/{memberId}/status", drogon::Patch);
    ADD_METHOD_TO(EmployeeController::updateMember, "/api/v1/employees/{memberId}", drogon::Patch);
    ADD_METHOD_TO(EmployeeController::remove, "/api/v1/employees/{memberId}", drogon::Delete);
    METHOD_LIST_END

    void invite(const drogon::HttpRequestPtr& req,
                std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void create(const drogon::HttpRequestPtr& req,
                std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void acceptInvite(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void list(const drogon::HttpRequestPtr& req,
              std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getById(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string memberId) const;
    void updateRole(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string memberId) const;
    void updateStatus(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string memberId) const;
    void updateMember(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string memberId) const;
    void remove(const drogon::HttpRequestPtr& req,
                std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                std::string memberId) const;

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::EmployeeService> employeeService);

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::EmployeeService> employeeService_;
};

}  // namespace restaurant::controllers
