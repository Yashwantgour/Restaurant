#include "middleware/TenantMiddleware.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace restaurant::middleware {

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

std::optional<std::string> extractBearerToken(const drogon::HttpRequestPtr& req) {
    const std::string header = req->getHeader("Authorization");
    constexpr std::string_view prefix = "Bearer ";
    if (header.size() <= prefix.size() ||
        header.compare(0, prefix.size(), prefix) != 0) {
        return std::nullopt;
    }
    return header.substr(prefix.size());
}

enum class BodyIdParseStatus {
    Absent,
    Valid,
    Invalid
};

struct BodyRestaurantId {
    BodyIdParseStatus status{BodyIdParseStatus::Absent};
    std::uint64_t id{0};
};

BodyRestaurantId extractBodyRestaurantId(const drogon::HttpRequestPtr& req) {
    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        return {};
    }

    const Json::Value* field = nullptr;
    if (json->isMember("restaurantId")) {
        field = &(*json)["restaurantId"];
    } else if (json->isMember("restaurant_id")) {
        field = &(*json)["restaurant_id"];
    }
    if (field == nullptr || field->isNull()) {
        return {};
    }

    if (field->isUInt64()) {
        const auto val = field->asUInt64();
        return val > 0 ? BodyRestaurantId{BodyIdParseStatus::Valid, val}
                       : BodyRestaurantId{BodyIdParseStatus::Invalid, 0};
    }
    if (field->isInt64()) {
        const auto val = field->asInt64();
        return val > 0 ? BodyRestaurantId{BodyIdParseStatus::Valid, static_cast<std::uint64_t>(val)}
                       : BodyRestaurantId{BodyIdParseStatus::Invalid, 0};
    }
    if (field->isString()) {
        const auto parsed = TenantMiddleware::parsePositiveId(field->asString());
        return parsed.has_value() ? BodyRestaurantId{BodyIdParseStatus::Valid, *parsed}
                                  : BodyRestaurantId{BodyIdParseStatus::Invalid, 0};
    }
    return {BodyIdParseStatus::Invalid, 0};
}

}  // namespace

TenantMiddleware::TenantMiddleware(std::shared_ptr<utils::JwtService> jwtService,
                                   std::shared_ptr<repositories::ITenantRepository> tenantRepo)
    : jwtService_(std::move(jwtService)), tenantRepo_(std::move(tenantRepo)) {
    if (!jwtService_ || !tenantRepo_) {
        throw std::invalid_argument("TenantMiddleware dependencies must not be null");
    }
}

std::optional<std::uint64_t> TenantMiddleware::parsePositiveId(const std::string& raw) {
    if (raw.empty() || !std::all_of(raw.begin(), raw.end(),
                                    [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
        return std::nullopt;
    }
    try {
        std::size_t pos = 0;
        const auto val = std::stoull(raw, &pos, 10);
        if (pos != raw.size() || val == 0) {
            return std::nullopt;
        }
        return static_cast<std::uint64_t>(val);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

TenantAuthOutcome TenantMiddleware::resolve(
    const drogon::HttpRequestPtr& req,
    const std::optional<std::string>& rawPathRestaurantId,
    bool allowQueryToken) const {
    auto bearer = extractBearerToken(req);
    if (!bearer.has_value() && allowQueryToken) {
        const std::string qTok = req->getParameter("token");
        if (!qTok.empty()) {
            bearer = qTok;
        }
    }
    if (!bearer.has_value()) {
        return {false, std::nullopt,
                jsonError(drogon::k401Unauthorized, "UNAUTHORIZED",
                          "Missing or malformed Authorization Bearer token")};
    }

    const auto claims = jwtService_->verifyAccessToken(*bearer);
    if (!claims.has_value()) {
        return {false, std::nullopt,
                jsonError(drogon::k401Unauthorized, "INVALID_TOKEN",
                          "Access token is invalid or expired")};
    }

    std::optional<std::uint64_t> targetId;
    if (rawPathRestaurantId.has_value()) {
        const auto parsedPath = parsePositiveId(*rawPathRestaurantId);
        if (!parsedPath.has_value()) {
            return {false, std::nullopt,
                    jsonError(drogon::k400BadRequest, "INVALID_RESTAURANT_ID",
                              "Restaurant ID must be a positive integer")};
        }
        targetId = *parsedPath;
    }

    std::string headerRaw = req->getHeader("X-Restaurant-Id");
    if (headerRaw.empty() && allowQueryToken) {
        headerRaw = req->getParameter("restaurantId");
    }
    if (!headerRaw.empty()) {
        const auto parsedHeader = parsePositiveId(headerRaw);
        if (!parsedHeader.has_value()) {
            return {false, std::nullopt,
                    jsonError(drogon::k400BadRequest, "INVALID_RESTAURANT_ID",
                              "X-Restaurant-Id header must be a positive integer")};
        }
        if (targetId.has_value() && *targetId != *parsedHeader) {
            return {false, std::nullopt,
                    jsonError(drogon::k403Forbidden, "TENANT_MISMATCH",
                              "Restaurant ID mismatch between URL and header")};
        }
        targetId = *parsedHeader;
    }

    const auto bodyRest = extractBodyRestaurantId(req);
    if (bodyRest.status == BodyIdParseStatus::Invalid) {
        return {false, std::nullopt,
                jsonError(drogon::k400BadRequest, "INVALID_RESTAURANT_ID",
                          "Body restaurantId must be a positive integer")};
    }
    if (bodyRest.status == BodyIdParseStatus::Valid) {
        if (targetId.has_value() && *targetId != bodyRest.id) {
            return {false, std::nullopt,
                    jsonError(drogon::k403Forbidden, "TENANT_MISMATCH",
                              "Body restaurantId does not match active tenant target")};
        }
        targetId = bodyRest.id;
    }

    const auto resolution = tenantRepo_->resolveMembership(claims->userId, targetId);
    using repositories::TenantResolutionStatus;
    switch (resolution.status) {
        case TenantResolutionStatus::Resolved: {
            if (bodyRest.status == BodyIdParseStatus::Valid &&
                resolution.context->restaurantId != bodyRest.id) {
                return {false, std::nullopt,
                        jsonError(drogon::k403Forbidden, "TENANT_MISMATCH",
                                  "Body restaurantId does not match authorized tenant")};
            }
            return {true, resolution.context, nullptr};
        }
        case TenantResolutionStatus::UserInactive:
            return {false, std::nullopt,
                    jsonError(drogon::k403Forbidden, "ACCOUNT_INACTIVE",
                              "User account is not active")};
        case TenantResolutionStatus::MembershipSuspended:
            return {false, std::nullopt,
                    jsonError(drogon::k403Forbidden, "MEMBERSHIP_SUSPENDED",
                              "Restaurant membership is suspended or inactive")};
        case TenantResolutionStatus::TenantSuspended:
            return {false, std::nullopt,
                    jsonError(drogon::k403Forbidden, "RESTAURANT_SUSPENDED",
                              "Restaurant workspace is suspended or inactive")};
        case TenantResolutionStatus::NoMembership:
            return {false, std::nullopt,
                    jsonError(drogon::k403Forbidden, "NO_RESTAURANT_MEMBERSHIP",
                              "No active restaurant workspace found for this user")};
        case TenantResolutionStatus::AmbiguousWorkspace:
            return {false, std::nullopt,
                    jsonError(drogon::k400BadRequest, "RESTAURANT_SELECTION_REQUIRED",
                              "Multiple active restaurants found; specify X-Restaurant-Id header")};
        case TenantResolutionStatus::AccessDenied:
            return {false, std::nullopt,
                    jsonError(drogon::k403Forbidden, "TENANT_ACCESS_DENIED",
                              "You do not have access to this restaurant")};
    }

    return {false, std::nullopt,
            jsonError(drogon::k403Forbidden, "TENANT_ACCESS_DENIED",
                      "Access denied")};
}

}  // namespace restaurant::middleware
