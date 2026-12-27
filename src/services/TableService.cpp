#include "services/TableService.h"

#include "utils/Crypto.h"
#include "validators/AuthValidator.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace restaurant::services {
namespace {

std::string toUpperAscii(std::string_view input) {
    std::string out = validators::AuthValidator::trim(input);
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return out;
}

bool isValidTableName(std::string_view name, std::string& errorMessage) {
    errorMessage.clear();
    if (name.empty() || name.size() > 60) {
        errorMessage = "Table name must be between 1 and 60 characters";
        return false;
    }
    for (unsigned char ch : name) {
        if (ch < 0x20U || ch == 0x7FU) {
            errorMessage = "Table name contains invalid control characters";
            return false;
        }
    }
    return true;
}

bool isValidTableStatus(std::string_view status, std::string& errorMessage) {
    errorMessage.clear();
    if (status == "AVAILABLE" || status == "OCCUPIED" ||
        status == "RESERVED" || status == "INACTIVE") {
        return true;
    }
    errorMessage = "Table status must be AVAILABLE, OCCUPIED, RESERVED, or INACTIVE";
    return false;
}

template <typename T>
TableResult<T> mapRepoError(const repositories::TableRepoResult<T>& res,
                            const std::string& notFoundMsg,
                            const std::string& dupMsg,
                            const std::string& conflictMsg,
                            const std::string& invalidStateMsg) {
    using repositories::TableRepoStatus;
    switch (res.status) {
        case TableRepoStatus::Ok:
            return {true, TableErrorCode::None, "OK", res.value};
        case TableRepoStatus::NotFound:
            return {false, TableErrorCode::NotFound, notFoundMsg, std::nullopt};
        case TableRepoStatus::DuplicateEntry:
            return {false, TableErrorCode::DuplicateEntry, dupMsg, std::nullopt};
        case TableRepoStatus::Conflict:
            return {false, TableErrorCode::Conflict, conflictMsg, std::nullopt};
        case TableRepoStatus::PlanLimitReached:
            return {false, TableErrorCode::PlanLimitReached,
                    "Subscription plan dining table limit reached (max: " +
                        std::to_string(res.planLimit) + ")",
                    std::nullopt};
        case TableRepoStatus::InvalidState:
            return {false, TableErrorCode::InvalidState, invalidStateMsg, std::nullopt};
    }
    return {false, TableErrorCode::ValidationError, "Invalid table operation", std::nullopt};
}

TableActionResult mapActionStatus(repositories::TableRepoStatus status,
                                  const std::string& okMsg,
                                  const std::string& notFoundMsg,
                                  const std::string& conflictMsg) {
    using repositories::TableRepoStatus;
    switch (status) {
        case TableRepoStatus::Ok:
            return {true, TableErrorCode::None, okMsg};
        case TableRepoStatus::NotFound:
            return {false, TableErrorCode::NotFound, notFoundMsg};
        case TableRepoStatus::Conflict:
            return {false, TableErrorCode::Conflict, conflictMsg};
        case TableRepoStatus::DuplicateEntry:
            return {false, TableErrorCode::DuplicateEntry, "Duplicate table resource"};
        case TableRepoStatus::PlanLimitReached:
            return {false, TableErrorCode::PlanLimitReached, "Plan table limit reached"};
        case TableRepoStatus::InvalidState:
            return {false, TableErrorCode::InvalidState, "Invalid table state"};
    }
    return {false, TableErrorCode::ValidationError, "Invalid table operation"};
}

}  // namespace

TableService::TableService(std::shared_ptr<repositories::ITableRepository> tableRepo,
                           std::string frontendBaseUrl)
    : tableRepo_(std::move(tableRepo)), frontendBaseUrl_(std::move(frontendBaseUrl)) {
    if (!tableRepo_) {
        throw std::invalid_argument("TableService requires a non-null ITableRepository");
    }
    while (!frontendBaseUrl_.empty() && frontendBaseUrl_.back() == '/') {
        frontendBaseUrl_.pop_back();
    }
}

std::vector<models::DiningTableRecord> TableService::listTables(
    const middleware::TenantContext& ctx) {
    return tableRepo_->listTables(ctx.restaurantId);
}

TableResult<models::DiningTableRecord> TableService::getTable(
    const middleware::TenantContext& ctx,
    std::uint64_t tableId) {
    auto rec = tableRepo_->findTableById(ctx.restaurantId, tableId);
    if (!rec.has_value()) {
        return {false, TableErrorCode::NotFound, "Dining table not found", std::nullopt};
    }
    return {true, TableErrorCode::None, "OK", std::move(rec)};
}

TableResult<CreatedTablePayload> TableService::createTable(
    const middleware::TenantContext& ctx,
    const models::CreateTableInput& raw) {
    std::string err;
    const std::string cleanedName = validators::AuthValidator::trim(raw.tableName);
    if (!isValidTableName(cleanedName, err)) {
        return {false, TableErrorCode::ValidationError, err, std::nullopt};
    }
    if (raw.capacity == 0 || raw.capacity > 100) {
        return {false, TableErrorCode::ValidationError,
                "Table capacity must be between 1 and 100", std::nullopt};
    }
    const std::string normStatus =
        raw.status.empty() ? "AVAILABLE" : toUpperAscii(raw.status);
    if (!isValidTableStatus(normStatus, err)) {
        return {false, TableErrorCode::ValidationError, err, std::nullopt};
    }

    models::CreateTableInput input;
    input.tableName = cleanedName;
    input.capacity = raw.capacity;
    input.status = normStatus;
    std::optional<std::string> url;
    if (normStatus != "INACTIVE") {
        const auto token = utils::Crypto::generateRandomTokenHex(32);
        input.qrTokenHash = utils::Crypto::sha256Hex(token);
        url = scanUrl(token);
    }

    auto res = tableRepo_->createTable(ctx.restaurantId, ctx.userId, input);
    if (res.status == repositories::TableRepoStatus::Ok && res.value) {
        return {true, TableErrorCode::None, "Dining table created",
                CreatedTablePayload{std::move(*res.value), std::move(url)}};
    }
    return mapRepoError<CreatedTablePayload>({res.status, std::nullopt, res.planLimit},
        "Dining table not found", "A table with this name already exists",
        "Table conflict", "Invalid table state");
}

std::string TableService::scanUrl(const std::string& rawToken) const {
    return frontendBaseUrl_ + "/customer/#qr=" + rawToken;
}

TableResult<models::DiningTableRecord> TableService::updateTable(
    const middleware::TenantContext& ctx,
    std::uint64_t tableId,
    const models::UpdateTableInput& raw) {
    if (!raw.tableName.has_value() && !raw.capacity.has_value() && !raw.status.has_value()) {
        return {false, TableErrorCode::ValidationError, "No table fields provided", std::nullopt};
    }
    models::UpdateTableInput patch = raw;
    std::string err;
    if (patch.tableName.has_value()) {
        const std::string cleaned = validators::AuthValidator::trim(*patch.tableName);
        if (!isValidTableName(cleaned, err)) {
            return {false, TableErrorCode::ValidationError, err, std::nullopt};
        }
        patch.tableName = cleaned;
    }
    if (patch.capacity.has_value() && (*patch.capacity == 0 || *patch.capacity > 100)) {
        return {false, TableErrorCode::ValidationError,
                "Table capacity must be between 1 and 100", std::nullopt};
    }
    if (patch.status.has_value()) {
        const std::string st = toUpperAscii(*patch.status);
        if (!isValidTableStatus(st, err)) {
            return {false, TableErrorCode::ValidationError, err, std::nullopt};
        }
        patch.status = st;
    }

    const auto res = tableRepo_->updateTable(ctx.restaurantId, ctx.userId, tableId, patch);
    if (res.status == repositories::TableRepoStatus::Ok) {
        return {true, TableErrorCode::None, "Dining table updated", res.value};
    }
    return mapRepoError(res, "Dining table not found",
                        "A table with this name already exists",
                        "Cannot set table inactive while an open dining session exists",
                        "Invalid table state");
}

TableActionResult TableService::deleteTable(const middleware::TenantContext& ctx,
                                            std::uint64_t tableId) {
    const auto res = tableRepo_->deleteTable(ctx.restaurantId, ctx.userId, tableId);
    return mapActionStatus(res.status, "Dining table deleted", "Dining table not found",
                           "Cannot delete a table with existing dining sessions");
}

TableResult<QrGenerationPayload> TableService::generateOrRotateQr(
    const middleware::TenantContext& ctx,
    std::uint64_t tableId,
    bool isRotation) {
    const std::string rawToken = utils::Crypto::generateRandomTokenHex(32);
    const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);
    const auto res =
        tableRepo_->assignQrToken(ctx.restaurantId, ctx.userId, tableId, tokenHash, isRotation);
    if (res.status != repositories::TableRepoStatus::Ok || !res.value.has_value()) {
        return mapRepoError<QrGenerationPayload>(
            {res.status, std::nullopt, res.planLimit},
            "Dining table not found", "QR token collision",
            "Table conflict", "Cannot generate QR code for an inactive table");
    }

    QrGenerationPayload payload;
    payload.info = *res.value;
    payload.qrToken = rawToken;
    payload.qrUrl =
        frontendBaseUrl_ + "/menu/" + payload.info.restaurantSlug;
    payload.scanUrl = scanUrl(rawToken);
    return {true, TableErrorCode::None,
            isRotation ? "QR code rotated; previous code revoked" : "QR code generated",
            std::move(payload)};
}

TableActionResult TableService::revokeQr(const middleware::TenantContext& ctx,
                                         std::uint64_t tableId) {
    const auto res = tableRepo_->revokeQrToken(ctx.restaurantId, ctx.userId, tableId);
    return mapActionStatus(res.status, "QR code revoked", "Dining table not found",
                           "Cannot revoke QR code");
}

TableResult<models::PublicQrLookupRecord> TableService::validatePublicQr(
    const std::string& rawToken) {
    std::string err;
    const std::string cleaned = validators::AuthValidator::trim(rawToken);
    if (!validators::AuthValidator::isValidToken(cleaned, err)) {
        return {false, TableErrorCode::NotFound, "Invalid or expired QR code", std::nullopt};
    }

    const std::string tokenHash = utils::Crypto::sha256Hex(cleaned);
    const auto rec = tableRepo_->findByQrTokenHash(tokenHash);
    if (!rec.has_value()) {
        return {false, TableErrorCode::NotFound, "Invalid or expired QR code", std::nullopt};
    }
    if (rec->restaurantStatus != "ACTIVE" || rec->tableStatus == "INACTIVE") {
        return {false, TableErrorCode::InvalidState, "This table QR code is disabled", std::nullopt};
    }

    return {true, TableErrorCode::None, "QR code is valid", rec};
}

TableResult<OpenedSessionPayload> TableService::openSession(
    const middleware::TenantContext& ctx,
    std::uint64_t tableId) {
    const std::string rawToken = utils::Crypto::generateRandomTokenHex(32);
    const std::string tokenHash = utils::Crypto::sha256Hex(rawToken);
    const auto res =
        tableRepo_->openDiningSession(ctx.restaurantId, ctx.userId, tableId, tokenHash);
    if (res.status != repositories::TableRepoStatus::Ok || !res.value.has_value()) {
        return mapRepoError<OpenedSessionPayload>(
            {res.status, std::nullopt, res.planLimit},
            "Dining table not found", "Duplicate dining session token",
            "Table conflict", "Cannot open a dining session on an inactive table");
    }

    OpenedSessionPayload payload;
    payload.session = *res.value;
    payload.sessionToken = rawToken;
    return {true, TableErrorCode::None, "Dining session opened", std::move(payload)};
}

TableResult<models::DiningSessionRecord> TableService::closeSession(
    const middleware::TenantContext& ctx,
    std::uint64_t sessionId) {
    const auto res = tableRepo_->closeDiningSession(ctx.restaurantId, ctx.userId, sessionId);
    if (res.status == repositories::TableRepoStatus::Ok) {
        return {true, TableErrorCode::None, "Dining session closed", res.value};
    }
    return mapRepoError(res, "Dining session not found", "Duplicate",
                        "Session conflict", "Dining session is already closed or expired");
}

}  // namespace restaurant::services
