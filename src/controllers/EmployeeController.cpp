#include "controllers/EmployeeController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> EmployeeController::tenantMiddleware_{nullptr};
std::shared_ptr<services::EmployeeService> EmployeeController::employeeService_{nullptr};

namespace {

drogon::HttpResponsePtr jsonError(drogon::HttpStatusCode statusCode,
                                  const std::string& code,
                                  const std::string& message) {
    Json::Value body;
    body["error"]["code"] = code;
    body["error"]["message"] = message;
    auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
    resp->setStatusCode(statusCode);
    return resp;
}

bool readOptionalStringField(const Json::Value& obj,
                             const char* key,
                             std::string& out,
                             std::string& errMessage) {
    if (!obj.isMember(key) || obj[key].isNull()) {
        out.clear();
        return true;
    }
    if (!obj[key].isString()) {
        errMessage = std::string("Field '") + key + "' must be a string";
        return false;
    }
    out = obj[key].asString();
    return true;
}

drogon::HttpResponsePtr mapEmpError(services::EmployeeErrorCode code,
                                    const std::string& message) {
    using services::EmployeeErrorCode;
    switch (code) {
        case EmployeeErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case EmployeeErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case EmployeeErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "EMPLOYEE_NOT_FOUND", message);
        case EmployeeErrorCode::AlreadyMember:
            return jsonError(drogon::k409Conflict, "EMPLOYEE_EXISTS", message);
        case EmployeeErrorCode::PlanLimitReached:
            return jsonError(drogon::k403Forbidden, "PLAN_LIMIT_EXCEEDED", message);
        case EmployeeErrorCode::InvalidOrExpiredToken:
            return jsonError(drogon::k400BadRequest, "INVALID_OR_EXPIRED_TOKEN", message);
        case EmployeeErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected error");
}

Json::Value employeeToJson(const models::EmployeeRecord& e) {
    Json::Value j;
    j["memberId"] = static_cast<Json::UInt64>(e.memberId);
    j["restaurantId"] = static_cast<Json::UInt64>(e.restaurantId);
    j["userId"] = static_cast<Json::UInt64>(e.userId);
    j["name"] = e.name;
    j["email"] = e.email;
    if (e.phone.has_value()) {
        j["phone"] = *e.phone;
    }
    j["role"] = e.role;
    j["status"] = e.membershipStatus;
    j["userStatus"] = e.userStatus;
    j["createdAt"] = e.createdAt;
    j["updatedAt"] = e.updatedAt;
    return j;
}

}  // namespace

void EmployeeController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::EmployeeService> employeeService) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    employeeService_ = std::move(employeeService);
}

void EmployeeController::invite(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kEmployeesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    services::InviteEmployeeRequest empReq;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "name", empReq.name, fieldErr) ||
        !readOptionalStringField(*json, "email", empReq.email, fieldErr) ||
        !readOptionalStringField(*json, "role", empReq.role, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    if (json->isMember("phone") && (*json)["phone"].isString()) {
        empReq.phone = (*json)["phone"].asString();
    }
    if (json->isMember("password") && (*json)["password"].isString()) {
        empReq.password = (*json)["password"].asString();
    }

    try {
        const auto res = employeeService_->inviteEmployee(*auth.context, empReq);
        if (!res.ok || !res.employee.has_value()) {
            callback(mapEmpError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["employee"] = employeeToJson(*res.employee);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("invite error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to invite employee"));
    }
}

void EmployeeController::create(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    invite(req, std::move(callback));
}

void EmployeeController::acceptInvite(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string token;
    std::string password;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "token", token, fieldErr) ||
        !readOptionalStringField(*json, "password", password, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    std::optional<std::string> name;
    if (json->isMember("name") && (*json)["name"].isString()) {
        name = (*json)["name"].asString();
    }

    try {
        const auto res = employeeService_->acceptInvite(token, password, name);
        if (!res.ok) {
            callback(mapEmpError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("acceptInvite error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to accept invitation"));
    }
}

void EmployeeController::list(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kEmployeesRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto res = employeeService_->listEmployees(*auth.context);
        Json::Value arr(Json::arrayValue);
        for (const auto& emp : res.employees) {
            arr.append(employeeToJson(emp));
        }
        Json::Value body;
        body["restaurantId"] = static_cast<Json::UInt64>(auth.context->restaurantId);
        body["employees"] = std::move(arr);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("list error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list employees"));
    }
}

void EmployeeController::getById(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string memberId) const {
    if (!tenantMiddleware_ || !employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kEmployeesRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(memberId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_MEMBER_ID",
                           "Member ID must be a positive integer"));
        return;
    }

    try {
        const auto res = employeeService_->getEmployee(*auth.context, *parsedId);
        if (!res.ok || !res.employee.has_value()) {
            callback(mapEmpError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["employee"] = employeeToJson(*res.employee);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("getById error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load employee"));
    }
}

void EmployeeController::updateRole(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string memberId) const {
    if (!tenantMiddleware_ || !employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kEmployeesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(memberId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_MEMBER_ID",
                           "Member ID must be a positive integer"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string role;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "role", role, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = employeeService_->updateRole(*auth.context, *parsedId, role);
        if (!res.ok || !res.employee.has_value()) {
            callback(mapEmpError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["employee"] = employeeToJson(*res.employee);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("updateRole error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update employee role"));
    }
}

void EmployeeController::updateStatus(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string memberId) const {
    if (!tenantMiddleware_ || !employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kEmployeesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(memberId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_MEMBER_ID",
                           "Member ID must be a positive integer"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string status;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "status", status, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = employeeService_->updateStatus(*auth.context, *parsedId, status);
        if (!res.ok || !res.employee.has_value()) {
            callback(mapEmpError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["employee"] = employeeToJson(*res.employee);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("updateStatus error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update employee status"));
    }
}

void EmployeeController::updateMember(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string memberId) const {
    if (!tenantMiddleware_ || !employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kEmployeesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(memberId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_MEMBER_ID",
                           "Member ID must be a positive integer"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    const bool hasRole = json->isMember("role") && (*json)["role"].isString();
    const bool hasStatus = json->isMember("status") && (*json)["status"].isString();
    if (!hasRole && !hasStatus) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "At least one of role or status is required"));
        return;
    }
    if (hasStatus) {
        const std::string st = (*json)["status"].asString();
        if (st != "ACTIVE" && st != "SUSPENDED") {
            callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "Status must be ACTIVE or SUSPENDED"));
            return;
        }
    }

    try {
        services::EmployeeResult res;
        if (hasRole) {
            res = employeeService_->updateRole(
                *auth.context, *parsedId, (*json)["role"].asString());
            if (!res.ok) {
                callback(mapEmpError(res.errorCode, res.message));
                return;
            }
        }
        if (hasStatus) {
            res = employeeService_->updateStatus(
                *auth.context, *parsedId, (*json)["status"].asString());
            if (!res.ok) {
                callback(mapEmpError(res.errorCode, res.message));
                return;
            }
        }
        Json::Value body;
        body["message"] = res.message;
        if (res.employee.has_value()) {
            body["employee"] = employeeToJson(*res.employee);
        }
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("updateMember error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update employee"));
    }
}

void EmployeeController::remove(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string memberId) const {
    if (!tenantMiddleware_ || !employeeService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Employee service is not configured"));
        return;
    }

    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kEmployeesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(memberId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_MEMBER_ID",
                           "Member ID must be a positive integer"));
        return;
    }

    try {
        const auto res = employeeService_->removeEmployee(*auth.context, *parsedId);
        if (!res.ok) {
            callback(mapEmpError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("EmployeeController",
                                        std::string("remove error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to remove employee"));
    }
}

}  // namespace restaurant::controllers
