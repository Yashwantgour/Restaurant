#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace restaurant::models {

struct DiningTableRecord {
    std::uint64_t tableId{0};
    std::uint64_t restaurantId{0};
    std::string tableName;
    std::uint32_t capacity{2};
    std::string status{"AVAILABLE"};
    bool hasQrCode{false};
    std::optional<std::string> qrRotatedAt;
    std::uint32_t openSessionCount{0};
    std::string createdAt;
    std::string updatedAt;
};

struct DiningSessionRecord {
    std::uint64_t sessionId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t tableId{0};
    std::string tableName;
    std::string status{"OPEN"};
    std::string openedAt;
    std::optional<std::string> closedAt;
};

struct TableQrInfo {
    std::uint64_t tableId{0};
    std::uint64_t restaurantId{0};
    std::string restaurantSlug;
    std::string tableName;
    std::string rotatedAt;
};

struct PublicQrLookupRecord {
    std::uint64_t restaurantId{0};
    std::string restaurantSlug;
    std::string restaurantName;
    std::string restaurantStatus;
    std::uint64_t tableId{0};
    std::string tableName;
    std::uint32_t capacity{2};
    std::string tableStatus;
};

struct CreateTableInput {
    std::string tableName;
    std::uint32_t capacity{2};
    std::string status{"AVAILABLE"};
    std::string qrTokenHash;
};

struct UpdateTableInput {
    std::optional<std::string> tableName;
    std::optional<std::uint32_t> capacity;
    std::optional<std::string> status;
};

}  // namespace restaurant::models
