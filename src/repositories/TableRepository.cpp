#include "repositories/TableRepository.h"

#include <drogon/orm/Exception.h>
#include <json/json.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::repositories {
namespace {

bool isDuplicateKey(const drogon::orm::SqlError& ex) {
    if (ex.errcode() == 1062) {
        return true;
    }
    const std::string msg(ex.what());
    return msg.find("Duplicate entry") != std::string::npos ||
           msg.find("1062") != std::string::npos;
}

bool isForeignKeyRestrict(const drogon::orm::SqlError& ex) {
    if (ex.errcode() == 1451) {
        return true;
    }
    const std::string msg(ex.what());
    return msg.find("foreign key constraint fails") != std::string::npos ||
           msg.find("1451") != std::string::npos;
}

std::string serializeDetail(const std::string& key, const std::string& val) {
    Json::Value obj;
    obj[key] = val;
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, obj);
}

void writeTableAudit(const drogon::orm::DbClientPtr& tx,
                     std::uint64_t restaurantId,
                     std::uint64_t actorUserId,
                     const std::string& action,
                     const std::string& entityType,
                     std::uint64_t entityId,
                     const std::string& metadataJson) {
    const std::string entityIdStr = std::to_string(entityId);
    tx->execSqlSync(
        "INSERT INTO audit_logs (restaurant_id, actor_user_id, action, "
        "entity_type, entity_id, metadata_json) "
        "VALUES (?, ?, ?, ?, ?, ?)",
        restaurantId, actorUserId, action, entityType, entityIdStr, metadataJson);
}

models::DiningTableRecord mapTableRow(const drogon::orm::Row& row) {
    models::DiningTableRecord t;
    t.tableId = row["table_id"].as<std::uint64_t>();
    t.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    t.tableName = row["table_name"].as<std::string>();
    t.capacity = row["capacity"].as<std::uint32_t>();
    t.status = row["status"].as<std::string>();
    t.hasQrCode = row["has_qr_code"].as<int>() != 0;
    if (!row["qr_rotated_at"].isNull()) {
        t.qrRotatedAt = row["qr_rotated_at"].as<std::string>();
    }
    t.openSessionCount = row["open_session_count"].as<std::uint32_t>();
    t.createdAt = row["created_at"].as<std::string>();
    t.updatedAt = row["updated_at"].as<std::string>();
    return t;
}

std::optional<models::DiningTableRecord> fetchTableById(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t tableId) {
    const auto rows = client->execSqlSync(
        "SELECT rt.table_id, rt.restaurant_id, rt.table_name, rt.capacity, rt.status, "
        "(rt.qr_token_hash IS NOT NULL) AS has_qr_code, "
        "DATE_FORMAT(rt.qr_rotated_at, '%Y-%m-%dT%H:%i:%sZ') AS qr_rotated_at, "
        "(SELECT COUNT(*) FROM dining_sessions ds "
        " WHERE ds.restaurant_id = rt.restaurant_id AND ds.table_id = rt.table_id "
        " AND ds.status = 'OPEN') AS open_session_count, "
        "DATE_FORMAT(rt.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(rt.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM restaurant_tables rt "
        "WHERE rt.restaurant_id = ? AND rt.table_id = ? LIMIT 1",
        restaurantId, tableId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapTableRow(rows[0]);
}

models::DiningSessionRecord mapSessionRow(const drogon::orm::Row& row) {
    models::DiningSessionRecord s;
    s.sessionId = row["session_id"].as<std::uint64_t>();
    s.restaurantId = row["restaurant_id"].as<std::uint64_t>();
    s.tableId = row["table_id"].as<std::uint64_t>();
    s.tableName = row["table_name"].as<std::string>();
    s.status = row["status"].as<std::string>();
    s.openedAt = row["opened_at"].as<std::string>();
    if (!row["closed_at"].isNull()) {
        s.closedAt = row["closed_at"].as<std::string>();
    }
    return s;
}

std::optional<models::DiningSessionRecord> fetchSessionById(
    const drogon::orm::DbClientPtr& client,
    std::uint64_t restaurantId,
    std::uint64_t sessionId) {
    const auto rows = client->execSqlSync(
        "SELECT ds.session_id, ds.restaurant_id, ds.table_id, rt.table_name, ds.status, "
        "DATE_FORMAT(ds.opened_at, '%Y-%m-%dT%H:%i:%sZ') AS opened_at, "
        "DATE_FORMAT(ds.closed_at, '%Y-%m-%dT%H:%i:%sZ') AS closed_at "
        "FROM dining_sessions ds "
        "INNER JOIN restaurant_tables rt ON rt.restaurant_id = ds.restaurant_id AND rt.table_id = ds.table_id "
        "WHERE ds.restaurant_id = ? AND ds.session_id = ? LIMIT 1",
        restaurantId, sessionId);
    if (rows.empty()) {
        return std::nullopt;
    }
    return mapSessionRow(rows[0]);
}

std::uint32_t loadPlanMaxTables(const drogon::orm::DbClientPtr& tx,
                                  std::uint64_t restaurantId) {
    const auto rows = tx->execSqlSync(
        "SELECT COALESCE(p.max_tables, 10) AS max_tables "
        "FROM subscriptions s "
        "INNER JOIN plans p ON p.plan_id = s.plan_id "
        "WHERE s.restaurant_id = ? AND s.is_current = 1 "
        "AND (s.end_date IS NULL OR s.end_date > UTC_TIMESTAMP(3)) LIMIT 1",
        restaurantId);
    if (rows.empty()) {
        return 10U;
    }
    return rows[0]["max_tables"].as<std::uint32_t>();
}

}  // namespace

MySqlTableRepository::MySqlTableRepository(std::shared_ptr<DrogonDatabase> database)
    : database_(std::move(database)) {
    if (!database_) {
        throw std::invalid_argument("MySqlTableRepository requires a non-null DrogonDatabase");
    }
}

drogon::orm::DbClientPtr MySqlTableRepository::db() const {
    auto client = database_->client();
    if (!client) {
        throw std::runtime_error("Database client is not initialized");
    }
    return client;
}

std::vector<models::DiningTableRecord> MySqlTableRepository::listTables(
    std::uint64_t restaurantId) {
    const auto rows = db()->execSqlSync(
        "SELECT rt.table_id, rt.restaurant_id, rt.table_name, rt.capacity, rt.status, "
        "(rt.qr_token_hash IS NOT NULL) AS has_qr_code, "
        "DATE_FORMAT(rt.qr_rotated_at, '%Y-%m-%dT%H:%i:%sZ') AS qr_rotated_at, "
        "(SELECT COUNT(*) FROM dining_sessions ds "
        " WHERE ds.restaurant_id = rt.restaurant_id AND ds.table_id = rt.table_id "
        " AND ds.status = 'OPEN') AS open_session_count, "
        "DATE_FORMAT(rt.created_at, '%Y-%m-%dT%H:%i:%sZ') AS created_at, "
        "DATE_FORMAT(rt.updated_at, '%Y-%m-%dT%H:%i:%sZ') AS updated_at "
        "FROM restaurant_tables rt "
        "WHERE rt.restaurant_id = ? "
        "ORDER BY rt.table_id ASC",
        restaurantId);
    std::vector<models::DiningTableRecord> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
        out.push_back(mapTableRow(r));
    }
    return out;
}

std::optional<models::DiningTableRecord> MySqlTableRepository::findTableById(
    std::uint64_t restaurantId,
    std::uint64_t tableId) {
    return fetchTableById(db(), restaurantId, tableId);
}

TableRepoResult<models::DiningTableRecord> MySqlTableRepository::createTable(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    const models::CreateTableInput& input) {
    TransactionScope tx(db());
    try {
        const auto maxTables = loadPlanMaxTables(tx.tx(), restaurantId);
        const auto locked = tx->execSqlSync(
            "SELECT table_id FROM restaurant_tables WHERE restaurant_id = ? FOR UPDATE",
            restaurantId);
        if (locked.size() >= maxTables) {
            tx.rollback();
            return {TableRepoStatus::PlanLimitReached, std::nullopt, maxTables};
        }

        const auto res = tx->execSqlSync(
            "INSERT INTO restaurant_tables (restaurant_id, table_name, capacity, status, qr_token_hash, qr_rotated_at) "
            "VALUES (?, ?, ?, ?, NULLIF(?, ''), IF(? = '', NULL, UTC_TIMESTAMP(3)))",
            restaurantId, input.tableName, input.capacity, input.status, input.qrTokenHash, input.qrTokenHash);
        const std::uint64_t tableId = res.insertId();
        writeTableAudit(tx.tx(), restaurantId, actorUserId, "TABLE_CREATED",
                        "restaurant_tables", tableId, serializeDetail("tableName", input.tableName));
        auto created = fetchTableById(tx.tx(), restaurantId, tableId);
        tx.commit();
        return {TableRepoStatus::Ok, std::move(created), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx.rollback();
        if (isDuplicateKey(ex)) {
            return {TableRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

TableRepoResult<models::DiningTableRecord> MySqlTableRepository::updateTable(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t tableId,
    const models::UpdateTableInput& patch) {
    TransactionScope tx(db());
    try {
        const auto cur = fetchTableById(tx.tx(), restaurantId, tableId);
        if (!cur.has_value()) {
            tx.rollback();
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        const std::string nextName = patch.tableName.value_or(cur->tableName);
        const std::uint32_t nextCap = patch.capacity.value_or(cur->capacity);
        const std::string nextStatus = patch.status.value_or(cur->status);

        if (nextStatus == "INACTIVE" && cur->openSessionCount > 0) {
            tx.rollback();
            return {TableRepoStatus::Conflict, std::nullopt, 0};
        }

        tx->execSqlSync(
            "UPDATE restaurant_tables SET table_name = ?, capacity = ?, status = ? "
            "WHERE restaurant_id = ? AND table_id = ?",
            nextName, nextCap, nextStatus, restaurantId, tableId);
        writeTableAudit(tx.tx(), restaurantId, actorUserId, "TABLE_UPDATED",
                        "restaurant_tables", tableId, serializeDetail("status", nextStatus));
        auto updated = fetchTableById(tx.tx(), restaurantId, tableId);
        tx.commit();
        return {TableRepoStatus::Ok, std::move(updated), 0};
    } catch (const drogon::orm::SqlError& ex) {
        tx.rollback();
        if (isDuplicateKey(ex)) {
            return {TableRepoStatus::DuplicateEntry, std::nullopt, 0};
        }
        throw;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

TableStatusResult MySqlTableRepository::deleteTable(std::uint64_t restaurantId,
                                                    std::uint64_t actorUserId,
                                                    std::uint64_t tableId) {
    TransactionScope tx(db());
    try {
        const auto res = tx->execSqlSync(
            "DELETE FROM restaurant_tables WHERE restaurant_id = ? AND table_id = ?",
            restaurantId, tableId);
        if (res.affectedRows() == 0) {
            tx.rollback();
            return {TableRepoStatus::NotFound};
        }
        writeTableAudit(tx.tx(), restaurantId, actorUserId, "TABLE_DELETED",
                        "restaurant_tables", tableId, "{}");
        tx.commit();
        return {TableRepoStatus::Ok};
    } catch (const drogon::orm::SqlError& ex) {
        tx.rollback();
        if (isForeignKeyRestrict(ex)) {
            return {TableRepoStatus::Conflict};
        }
        throw;
    } catch (...) {
        tx.rollback();
        throw;
    }
}

TableRepoResult<models::TableQrInfo> MySqlTableRepository::assignQrToken(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t tableId,
    const std::string& qrTokenHash,
    bool isRotation) {
    TransactionScope tx(db());
    try {
        const auto cur = fetchTableById(tx.tx(), restaurantId, tableId);
        if (!cur.has_value()) {
            tx.rollback();
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        if (cur->status == "INACTIVE") {
            tx.rollback();
            return {TableRepoStatus::InvalidState, std::nullopt, 0};
        }

        tx->execSqlSync(
            "UPDATE restaurant_tables SET qr_token_hash = ?, qr_rotated_at = UTC_TIMESTAMP(3) "
            "WHERE restaurant_id = ? AND table_id = ?",
            qrTokenHash, restaurantId, tableId);

        const std::string action = isRotation ? "TABLE_QR_ROTATED" : "TABLE_QR_GENERATED";
        writeTableAudit(tx.tx(), restaurantId, actorUserId, action,
                        "restaurant_tables", tableId, "{}");

        const auto infoRows = tx->execSqlSync(
            "SELECT rt.table_id, rt.restaurant_id, r.slug AS restaurant_slug, rt.table_name, "
            "DATE_FORMAT(rt.qr_rotated_at, '%Y-%m-%dT%H:%i:%sZ') AS rotated_at "
            "FROM restaurant_tables rt "
            "INNER JOIN restaurants r ON r.restaurant_id = rt.restaurant_id "
            "WHERE rt.restaurant_id = ? AND rt.table_id = ? LIMIT 1",
            restaurantId, tableId);
        if (infoRows.empty()) {
            tx.rollback();
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        models::TableQrInfo info;
        info.tableId = infoRows[0]["table_id"].as<std::uint64_t>();
        info.restaurantId = infoRows[0]["restaurant_id"].as<std::uint64_t>();
        info.restaurantSlug = infoRows[0]["restaurant_slug"].as<std::string>();
        info.tableName = infoRows[0]["table_name"].as<std::string>();
        info.rotatedAt = infoRows[0]["rotated_at"].as<std::string>();
        tx.commit();
        return {TableRepoStatus::Ok, std::move(info), 0};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

TableStatusResult MySqlTableRepository::revokeQrToken(std::uint64_t restaurantId,
                                                      std::uint64_t actorUserId,
                                                      std::uint64_t tableId) {
    TransactionScope tx(db());
    try {
        if (!fetchTableById(tx.tx(), restaurantId, tableId).has_value()) {
            tx.rollback();
            return {TableRepoStatus::NotFound};
        }
        tx->execSqlSync(
            "UPDATE restaurant_tables SET qr_token_hash = NULL, qr_rotated_at = UTC_TIMESTAMP(3) "
            "WHERE restaurant_id = ? AND table_id = ?",
            restaurantId, tableId);
        writeTableAudit(tx.tx(), restaurantId, actorUserId, "TABLE_QR_REVOKED",
                        "restaurant_tables", tableId, "{}");
        tx.commit();
        return {TableRepoStatus::Ok};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

std::optional<models::PublicQrLookupRecord> MySqlTableRepository::findByQrTokenHash(
    const std::string& qrTokenHash) {
    const auto rows = db()->execSqlSync(
        "SELECT r.restaurant_id, r.slug AS restaurant_slug, r.restaurant_name, "
        "r.status AS restaurant_status, rt.table_id, rt.table_name, rt.capacity, "
        "rt.status AS table_status "
        "FROM restaurant_tables rt "
        "INNER JOIN restaurants r ON r.restaurant_id = rt.restaurant_id "
        "WHERE rt.qr_token_hash = ? LIMIT 1",
        qrTokenHash);
    if (rows.empty()) {
        return std::nullopt;
    }
    models::PublicQrLookupRecord out;
    out.restaurantId = rows[0]["restaurant_id"].as<std::uint64_t>();
    out.restaurantSlug = rows[0]["restaurant_slug"].as<std::string>();
    out.restaurantName = rows[0]["restaurant_name"].as<std::string>();
    out.restaurantStatus = rows[0]["restaurant_status"].as<std::string>();
    out.tableId = rows[0]["table_id"].as<std::uint64_t>();
    out.tableName = rows[0]["table_name"].as<std::string>();
    out.capacity = rows[0]["capacity"].as<std::uint32_t>();
    out.tableStatus = rows[0]["table_status"].as<std::string>();
    return out;
}

TableRepoResult<models::DiningSessionRecord> MySqlTableRepository::openDiningSession(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t tableId,
    const std::string& sessionTokenHash) {
    TransactionScope tx(db());
    try {
        const auto rows = tx->execSqlSync(
            "SELECT table_id, status FROM restaurant_tables "
            "WHERE restaurant_id = ? AND table_id = ? FOR UPDATE",
            restaurantId, tableId);
        if (rows.empty()) {
            tx.rollback();
            return {TableRepoStatus::NotFound, std::nullopt, 0};
        }
        const std::string tableStatus = rows[0]["status"].as<std::string>();
        if (tableStatus == "INACTIVE") {
            tx.rollback();
            return {TableRepoStatus::InvalidState, std::nullopt, 0};
        }

        const auto ins = tx->execSqlSync(
            "INSERT INTO dining_sessions (restaurant_id, table_id, session_token_hash, status) "
            "VALUES (?, ?, ?, 'OPEN')",
            restaurantId, tableId, sessionTokenHash);
        const std::uint64_t sessionId = ins.insertId();

        if (tableStatus != "OCCUPIED") {
            const std::string occ = "OCCUPIED";
            tx->execSqlSync(
                "UPDATE restaurant_tables SET status = ? "
                "WHERE restaurant_id = ? AND table_id = ?",
                occ, restaurantId, tableId);
        }

        writeTableAudit(tx.tx(), restaurantId, actorUserId, "DINING_SESSION_OPENED",
                        "dining_sessions", sessionId,
                        serializeDetail("tableId", std::to_string(tableId)));
        auto rec = fetchSessionById(tx.tx(), restaurantId, sessionId);
        tx.commit();
        return {TableRepoStatus::Ok, std::move(rec), 0};
    } catch (...) {
        tx.rollback();
        throw;
    }
}

TableRepoResult<models::DiningSessionRecord> MySqlTableRepository::closeDiningSession(
    std::uint64_t restaurantId,
    std::uint64_t actorUserId,
    std::uint64_t sessionId) {
    return executeWithDeadlockRetry([&]() -> TableRepoResult<models::DiningSessionRecord> {
        TransactionScope tx(db());
        const auto transition = tx->execSqlSync(
            "UPDATE dining_sessions SET status = 'CLOSED', closed_at = UTC_TIMESTAMP(3) "
            "WHERE restaurant_id = ? AND session_id = ? AND status = 'OPEN'",
            restaurantId, sessionId);
        if (transition.affectedRows() == 0) {
            const auto current = fetchSessionById(tx.tx(), restaurantId, sessionId);
            tx.rollback();
            return {current ? TableRepoStatus::InvalidState : TableRepoStatus::NotFound,
                    std::nullopt, 0};
        }

        // Serialize the occupancy check with transaction paths that open sessions.
        // The first snapshot read must occur after taking this lock.
        const auto tables = tx->execSqlSync(
            "SELECT rt.table_id FROM dining_sessions ds "
            "INNER JOIN restaurant_tables rt ON rt.restaurant_id = ds.restaurant_id AND rt.table_id = ds.table_id "
            "WHERE ds.restaurant_id = ? AND ds.session_id = ? FOR UPDATE",
            restaurantId, sessionId);
        const auto tableId = tables[0]["table_id"].as<std::uint64_t>();
        const auto openRows = tx->execSqlSync(
            "SELECT COUNT(*) AS cnt FROM dining_sessions "
            "WHERE restaurant_id = ? AND table_id = ? AND status = 'OPEN'",
            restaurantId, tableId);
        if (openRows[0]["cnt"].as<std::uint32_t>() == 0) {
            tx->execSqlSync(
                "UPDATE restaurant_tables SET status = 'AVAILABLE' "
                "WHERE restaurant_id = ? AND table_id = ? AND status = 'OCCUPIED'",
                restaurantId, tableId);
        }

        writeTableAudit(tx.tx(), restaurantId, actorUserId, "DINING_SESSION_CLOSED",
                        "dining_sessions", sessionId,
                        serializeDetail("tableId", std::to_string(tableId)));
        auto closed = fetchSessionById(tx.tx(), restaurantId, sessionId);
        tx.commit();
        return {TableRepoStatus::Ok, std::move(closed), 0};
    });
}

}  // namespace restaurant::repositories
