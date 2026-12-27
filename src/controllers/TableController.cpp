#include "controllers/TableController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> TableController::tenantMiddleware_{nullptr};
std::shared_ptr<services::TableService> TableController::tableService_{nullptr};
std::shared_ptr<middleware::RateLimiter> TableController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapTableError(services::TableErrorCode code,
                                      const std::string& message) {
    using services::TableErrorCode;
    switch (code) {
        case TableErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case TableErrorCode::NotFound:
            return jsonError(drogon::k404NotFound, "TABLE_RESOURCE_NOT_FOUND", message);
        case TableErrorCode::DuplicateEntry:
            return jsonError(drogon::k409Conflict, "DUPLICATE_TABLE", message);
        case TableErrorCode::Conflict:
            return jsonError(drogon::k409Conflict, "TABLE_IN_USE", message);
        case TableErrorCode::PlanLimitReached:
            return jsonError(drogon::k403Forbidden, "PLAN_LIMIT_EXCEEDED", message);
        case TableErrorCode::InvalidState:
            return jsonError(drogon::k409Conflict, "INVALID_TABLE_STATE", message);
        case TableErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected table error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected table error");
}

bool readOptionalString(const Json::Value& obj,
                        const char* key,
                        std::optional<std::string>& out,
                        std::string& err) {
    if (!obj.isMember(key)) {
        return true;
    }
    if (!obj[key].isString()) {
        err = std::string("Field '") + key + "' must be a string";
        return false;
    }
    out = obj[key].asString();
    return true;
}

bool readRequiredString(const Json::Value& obj,
                        const char* key,
                        std::string& out,
                        std::string& err) {
    if (!obj.isMember(key) || obj[key].isNull()) {
        out.clear();
        return true;
    }
    if (!obj[key].isString()) {
        err = std::string("Field '") + key + "' must be a string";
        return false;
    }
    out = obj[key].asString();
    return true;
}

bool readOptionalCapacity(const Json::Value& obj,
                          const char* key,
                          std::optional<std::uint32_t>& out,
                          std::string& err) {
    if (!obj.isMember(key)) {
        return true;
    }
    const auto& v = obj[key];
    if (v.isBool() || !v.isIntegral() || v.asInt64() <= 0 || v.asInt64() > 100) {
        err = std::string("Field '") + key + "' must be an integer between 1 and 100";
        return false;
    }
    out = static_cast<std::uint32_t>(v.asInt64());
    return true;
}

Json::Value tableToJson(const models::DiningTableRecord& t) {
    Json::Value j;
    j["tableId"] = static_cast<Json::UInt64>(t.tableId);
    j["restaurantId"] = static_cast<Json::UInt64>(t.restaurantId);
    j["tableName"] = t.tableName;
    j["capacity"] = t.capacity;
    j["status"] = t.status;
    j["hasQrCode"] = t.hasQrCode;
    if (t.qrRotatedAt.has_value()) {
        j["qrRotatedAt"] = *t.qrRotatedAt;
    }
    j["openSessionCount"] = t.openSessionCount;
    j["createdAt"] = t.createdAt;
    j["updatedAt"] = t.updatedAt;
    return j;
}

Json::Value sessionToJson(const models::DiningSessionRecord& s) {
    Json::Value j;
    j["sessionId"] = static_cast<Json::UInt64>(s.sessionId);
    j["restaurantId"] = static_cast<Json::UInt64>(s.restaurantId);
    j["tableId"] = static_cast<Json::UInt64>(s.tableId);
    j["tableName"] = s.tableName;
    j["status"] = s.status;
    j["openedAt"] = s.openedAt;
    if (s.closedAt.has_value()) {
        j["closedAt"] = *s.closedAt;
    }
    return j;
}

}  // namespace

void TableController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::TableService> tableService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    tableService_ = std::move(tableService);
    rateLimiter_ = std::move(rateLimiter);
}

void TableController::listTables(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }

    try {
        const auto tables = tableService_->listTables(*auth.context);
        Json::Value arr(Json::arrayValue);
        for (const auto& t : tables) {
            arr.append(tableToJson(t));
        }
        Json::Value body;
        body["restaurantId"] = static_cast<Json::UInt64>(auth.context->restaurantId);
        body["tables"] = std::move(arr);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("listTables error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to list tables"));
    }
}

void TableController::createTable(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    // Waiters need tables.manage for service status/session operations, not administration.
    if (auth.context->role != "OWNER" && auth.context->role != "MANAGER") {
        callback(rbac::RbacGuard::permissionDeniedResponse("tables.admin"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::CreateTableInput input;
    std::optional<std::uint32_t> capOpt;
    std::string fieldErr;
    if (!readRequiredString(*json, "tableName", input.tableName, fieldErr) ||
        !readOptionalCapacity(*json, "capacity", capOpt, fieldErr) ||
        !readRequiredString(*json, "status", input.status, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    input.capacity = capOpt.value_or(2U);

    try {
        const auto res = tableService_->createTable(*auth.context, input);
        if (!res.ok || !res.data.has_value()) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["table"] = tableToJson(res.data->table);
        if (res.data->scanUrl) body["scanUrl"] = *res.data->scanUrl;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("createTable error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to create table"));
    }
}

void TableController::getTable(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesRead);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_TABLE_ID",
                           "Table ID must be a positive integer"));
        return;
    }

    try {
        const auto res = tableService_->getTable(*auth.context, *parsedId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["table"] = tableToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("getTable error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to load table"));
    }
}

void TableController::updateTable(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    // Waiters need tables.manage for service status/session operations, not administration.
    if (auth.context->role != "OWNER" && auth.context->role != "MANAGER") {
        callback(rbac::RbacGuard::permissionDeniedResponse("tables.admin"));
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_TABLE_ID",
                           "Table ID must be a positive integer"));
        return;
    }
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    models::UpdateTableInput patch;
    std::string fieldErr;
    if (!readOptionalString(*json, "tableName", patch.tableName, fieldErr) ||
        !readOptionalCapacity(*json, "capacity", patch.capacity, fieldErr) ||
        !readOptionalString(*json, "status", patch.status, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }

    try {
        const auto res = tableService_->updateTable(*auth.context, *parsedId, patch);
        if (!res.ok || !res.data.has_value()) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["table"] = tableToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("updateTable error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to update table"));
    }
}

void TableController::deleteTable(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    // Waiters need tables.manage for service status/session operations, not administration.
    if (auth.context->role != "OWNER" && auth.context->role != "MANAGER") {
        callback(rbac::RbacGuard::permissionDeniedResponse("tables.admin"));
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_TABLE_ID",
                           "Table ID must be a positive integer"));
        return;
    }

    try {
        const auto res = tableService_->deleteTable(*auth.context, *parsedId);
        if (!res.ok) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("deleteTable error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to delete table"));
    }
}

void TableController::generateQr(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    // Waiters need tables.manage for service status/session operations, not administration.
    if (auth.context->role != "OWNER" && auth.context->role != "MANAGER") {
        callback(rbac::RbacGuard::permissionDeniedResponse("tables.admin"));
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_TABLE_ID",
                           "Table ID must be a positive integer"));
        return;
    }

    try {
        const auto res = tableService_->generateOrRotateQr(*auth.context, *parsedId, false);
        if (!res.ok || !res.data.has_value()) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["tableId"] = static_cast<Json::UInt64>(res.data->info.tableId);
        body["tableName"] = res.data->info.tableName;
        body["restaurantSlug"] = res.data->info.restaurantSlug;
        body["qrToken"] = res.data->qrToken;
        body["qrUrl"] = res.data->qrUrl;
        body["scanUrl"] = res.data->scanUrl;
        body["rotatedAt"] = res.data->info.rotatedAt;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("generateQr error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to generate QR code"));
    }
}

void TableController::rotateQr(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    // Waiters need tables.manage for service status/session operations, not administration.
    if (auth.context->role != "OWNER" && auth.context->role != "MANAGER") {
        callback(rbac::RbacGuard::permissionDeniedResponse("tables.admin"));
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_TABLE_ID",
                           "Table ID must be a positive integer"));
        return;
    }

    try {
        const auto res = tableService_->generateOrRotateQr(*auth.context, *parsedId, true);
        if (!res.ok || !res.data.has_value()) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["tableId"] = static_cast<Json::UInt64>(res.data->info.tableId);
        body["tableName"] = res.data->info.tableName;
        body["restaurantSlug"] = res.data->info.restaurantSlug;
        body["qrToken"] = res.data->qrToken;
        body["qrUrl"] = res.data->qrUrl;
        body["scanUrl"] = res.data->scanUrl;
        body["rotatedAt"] = res.data->info.rotatedAt;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("rotateQr error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to rotate QR code"));
    }
}

void TableController::revokeQr(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    // Waiters need tables.manage for service status/session operations, not administration.
    if (auth.context->role != "OWNER" && auth.context->role != "MANAGER") {
        callback(rbac::RbacGuard::permissionDeniedResponse("tables.admin"));
        return;
    }

    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_TABLE_ID",
                           "Table ID must be a positive integer"));
        return;
    }

    try {
        const auto res = tableService_->revokeQr(*auth.context, *parsedId);
        if (!res.ok) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("revokeQr error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to revoke QR code"));
    }
}

void TableController::openSession(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string tableId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(tableId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_TABLE_ID",
                           "Table ID must be a positive integer"));
        return;
    }

    try {
        const auto res = tableService_->openSession(*auth.context, *parsedId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["session"] = sessionToJson(res.data->session);
        body["sessionToken"] = res.data->sessionToken;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("openSession error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to open dining session"));
    }
}

void TableController::closeSession(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    std::string sessionId) const {
    if (!tenantMiddleware_ || !tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kTablesManage);
    if (!auth.ok || !auth.context.has_value()) {
        callback(auth.errorResponse);
        return;
    }
    const auto parsedId = middleware::TenantMiddleware::parsePositiveId(sessionId);
    if (!parsedId.has_value()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_SESSION_ID",
                           "Session ID must be a positive integer"));
        return;
    }

    try {
        const auto res = tableService_->closeSession(*auth.context, *parsedId);
        if (!res.ok || !res.data.has_value()) {
            callback(mapTableError(res.errorCode, res.message));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["session"] = sessionToJson(*res.data);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("closeSession error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to close dining session"));
    }
}

void TableController::validatePublicQr(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tableService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Table service is not configured"));
        return;
    }
    if (rateLimiter_) {
        const std::string key = "public:qr:" + req->getPeerAddr().toIp();
        if (!rateLimiter_->allow(key)) {
            callback(jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                               "Too many QR validation attempts"));
            return;
        }
    }

    const auto& params = req->getParameters();
    if (params.contains("token") || params.contains("qr") || params.contains("qrToken") ||
        params.contains("sessionToken")) {
        auto resp = jsonError(drogon::k400BadRequest, "CREDENTIAL_IN_QUERY",
                              "Use the X-QR-Token header for QR credentials");
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
        return;
    }
    const auto& token = req->getHeader("X-QR-Token");
    try {
        const auto res = tableService_->validatePublicQr(token);
        if (!res.ok || !res.data.has_value()) {
            const bool disabled = res.errorCode == services::TableErrorCode::InvalidState;
            auto resp = jsonError(drogon::k401Unauthorized,
                                  disabled ? "QR_DISABLED" : "INVALID_QR_CODE", res.message);
            resp->addHeader("Cache-Control", "no-store");
            callback(resp);
            return;
        }
        Json::Value body;
        body["valid"] = true;
        body["restaurant"]["slug"] = res.data->restaurantSlug;
        body["restaurant"]["restaurantName"] = res.data->restaurantName;
        body["table"]["tableName"] = res.data->tableName;
        body["table"]["capacity"] = res.data->capacity;
        body["table"]["status"] = res.data->tableStatus;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("TableController",
                                        std::string("validatePublicQr error: ") + ex.what());
        auto resp = jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                              "Failed to validate QR code");
        resp->addHeader("Cache-Control", "no-store");
        callback(resp);
    }
}

}  // namespace restaurant::controllers
