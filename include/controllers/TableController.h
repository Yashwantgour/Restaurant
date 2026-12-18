#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/TableService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class TableController final : public drogon::HttpController<TableController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(TableController::listTables, "/api/v1/tables", drogon::Get);
    ADD_METHOD_TO(TableController::createTable, "/api/v1/tables", drogon::Post);
    ADD_METHOD_TO(TableController::getTable, "/api/v1/tables/{tableId}", drogon::Get);
    ADD_METHOD_TO(TableController::updateTable, "/api/v1/tables/{tableId}", drogon::Patch);
    ADD_METHOD_TO(TableController::deleteTable, "/api/v1/tables/{tableId}", drogon::Delete);

    ADD_METHOD_TO(TableController::generateQr, "/api/v1/tables/{tableId}/qr-code", drogon::Post);
    ADD_METHOD_TO(TableController::rotateQr, "/api/v1/tables/{tableId}/qr-code/rotate",
                  drogon::Post);
    ADD_METHOD_TO(TableController::revokeQr, "/api/v1/tables/{tableId}/qr-code", drogon::Delete);

    ADD_METHOD_TO(TableController::openSession, "/api/v1/tables/{tableId}/sessions", drogon::Post);
    ADD_METHOD_TO(TableController::closeSession, "/api/v1/sessions/{sessionId}/close",
                  drogon::Post);

    ADD_METHOD_TO(TableController::validatePublicQr, "/api/v1/public/qr/validate", drogon::Get);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::TableService> tableService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void listTables(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void createTable(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getTable(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string tableId) const;
    void updateTable(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string tableId) const;
    void deleteTable(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string tableId) const;

    void generateQr(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string tableId) const;
    void rotateQr(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string tableId) const;
    void revokeQr(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                  std::string tableId) const;

    void openSession(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     std::string tableId) const;
    void closeSession(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                      std::string sessionId) const;

    void validatePublicQr(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

private:
    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::TableService> tableService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
