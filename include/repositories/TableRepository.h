#pragma once

#include "models/Table.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::repositories {

enum class TableRepoStatus {
    Ok,
    NotFound,
    DuplicateEntry,
    Conflict,
    PlanLimitReached,
    InvalidState
};

template <typename T>
struct TableRepoResult {
    TableRepoStatus status{TableRepoStatus::Ok};
    std::optional<T> value;
    std::uint32_t planLimit{0};
};

struct TableStatusResult {
    TableRepoStatus status{TableRepoStatus::Ok};
};

class ITableRepository {
public:
    virtual ~ITableRepository() = default;

    virtual std::vector<models::DiningTableRecord> listTables(std::uint64_t restaurantId) = 0;
    virtual std::optional<models::DiningTableRecord> findTableById(std::uint64_t restaurantId,
                                                                 std::uint64_t tableId) = 0;
    virtual TableRepoResult<models::DiningTableRecord> createTable(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateTableInput& input) = 0;
    virtual TableRepoResult<models::DiningTableRecord> updateTable(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t tableId,
        const models::UpdateTableInput& patch) = 0;
    virtual TableStatusResult deleteTable(std::uint64_t restaurantId,
                                         std::uint64_t actorUserId,
                                         std::uint64_t tableId) = 0;

    virtual TableRepoResult<models::TableQrInfo> assignQrToken(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t tableId,
        const std::string& qrTokenHash,
        bool isRotation) = 0;
    virtual TableStatusResult revokeQrToken(std::uint64_t restaurantId,
                                            std::uint64_t actorUserId,
                                            std::uint64_t tableId) = 0;
    virtual std::optional<models::PublicQrLookupRecord> findByQrTokenHash(
        const std::string& qrTokenHash) = 0;

    virtual TableRepoResult<models::DiningSessionRecord> openDiningSession(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t tableId,
        const std::string& sessionTokenHash) = 0;
    virtual TableRepoResult<models::DiningSessionRecord> closeDiningSession(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t sessionId) = 0;
};

class MySqlTableRepository final : public ITableRepository {
public:
    explicit MySqlTableRepository(std::shared_ptr<DrogonDatabase> database);

    std::vector<models::DiningTableRecord> listTables(std::uint64_t restaurantId) override;
    std::optional<models::DiningTableRecord> findTableById(std::uint64_t restaurantId,
                                                         std::uint64_t tableId) override;
    TableRepoResult<models::DiningTableRecord> createTable(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        const models::CreateTableInput& input) override;
    TableRepoResult<models::DiningTableRecord> updateTable(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t tableId,
        const models::UpdateTableInput& patch) override;
    TableStatusResult deleteTable(std::uint64_t restaurantId,
                                 std::uint64_t actorUserId,
                                 std::uint64_t tableId) override;

    TableRepoResult<models::TableQrInfo> assignQrToken(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t tableId,
        const std::string& qrTokenHash,
        bool isRotation) override;
    TableStatusResult revokeQrToken(std::uint64_t restaurantId,
                                    std::uint64_t actorUserId,
                                    std::uint64_t tableId) override;
    std::optional<models::PublicQrLookupRecord> findByQrTokenHash(
        const std::string& qrTokenHash) override;

    TableRepoResult<models::DiningSessionRecord> openDiningSession(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t tableId,
        const std::string& sessionTokenHash) override;
    TableRepoResult<models::DiningSessionRecord> closeDiningSession(
        std::uint64_t restaurantId,
        std::uint64_t actorUserId,
        std::uint64_t sessionId) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
