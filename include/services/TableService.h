#pragma once

#include "middleware/TenantContext.h"
#include "models/Table.h"
#include "repositories/TableRepository.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class TableErrorCode {
    None,
    ValidationError,
    NotFound,
    DuplicateEntry,
    Conflict,
    PlanLimitReached,
    InvalidState
};

template <typename T>
struct TableResult {
    bool ok{false};
    TableErrorCode errorCode{TableErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct QrGenerationPayload {
    models::TableQrInfo info;
    std::string qrToken;
    std::string qrUrl;
    std::string scanUrl;
};

struct CreatedTablePayload {
    models::DiningTableRecord table;
    std::optional<std::string> scanUrl;
};

struct OpenedSessionPayload {
    models::DiningSessionRecord session;
    std::string sessionToken;
};

struct TableActionResult {
    bool ok{false};
    TableErrorCode errorCode{TableErrorCode::None};
    std::string message;
};

class TableService {
public:
    TableService(std::shared_ptr<repositories::ITableRepository> tableRepo,
                 std::string frontendBaseUrl);

    std::vector<models::DiningTableRecord> listTables(const middleware::TenantContext& ctx);
    TableResult<models::DiningTableRecord> getTable(const middleware::TenantContext& ctx,
                                                    std::uint64_t tableId);
    TableResult<CreatedTablePayload> createTable(const middleware::TenantContext& ctx,
                                                 const models::CreateTableInput& raw);
    TableResult<models::DiningTableRecord> updateTable(const middleware::TenantContext& ctx,
                                                       std::uint64_t tableId,
                                                       const models::UpdateTableInput& raw);
    TableActionResult deleteTable(const middleware::TenantContext& ctx, std::uint64_t tableId);

    TableResult<QrGenerationPayload> generateOrRotateQr(const middleware::TenantContext& ctx,
                                                        std::uint64_t tableId,
                                                        bool isRotation);
    TableActionResult revokeQr(const middleware::TenantContext& ctx, std::uint64_t tableId);
    TableResult<models::PublicQrLookupRecord> validatePublicQr(const std::string& rawToken);

    TableResult<OpenedSessionPayload> openSession(const middleware::TenantContext& ctx,
                                                  std::uint64_t tableId);
    TableResult<models::DiningSessionRecord> closeSession(const middleware::TenantContext& ctx,
                                                          std::uint64_t sessionId);

private:
    std::string scanUrl(const std::string& rawToken) const;
    std::shared_ptr<repositories::ITableRepository> tableRepo_;
    std::string frontendBaseUrl_;
};

}  // namespace restaurant::services
