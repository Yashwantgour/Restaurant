#include "controllers/AuthController.h"

#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<services::AuthService> AuthController::authService_{nullptr};
std::shared_ptr<utils::JwtService> AuthController::jwtService_{nullptr};
std::shared_ptr<middleware::RateLimiter> AuthController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapAuthError(const services::AuthResult& result) {
    using services::AuthErrorCode;
    switch (result.errorCode) {
        case AuthErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", result.message);
        case AuthErrorCode::DuplicateEmail:
            return jsonError(drogon::k409Conflict, "EMAIL_EXISTS", result.message);
        case AuthErrorCode::DuplicateSlug:
            return jsonError(drogon::k409Conflict, "SLUG_EXISTS", result.message);
        case AuthErrorCode::InvalidCredentials:
            return jsonError(drogon::k401Unauthorized, "INVALID_CREDENTIALS", result.message);
        case AuthErrorCode::EmailNotVerified:
            return jsonError(drogon::k403Forbidden, "EMAIL_NOT_VERIFIED", result.message);
        case AuthErrorCode::AccountSuspended:
            return jsonError(drogon::k403Forbidden, "ACCOUNT_SUSPENDED", result.message);
        case AuthErrorCode::InvalidOrExpiredToken:
            return jsonError(drogon::k400BadRequest, "INVALID_OR_EXPIRED_TOKEN", result.message);
        case AuthErrorCode::TokenReused:
            return jsonError(drogon::k401Unauthorized, "REFRESH_TOKEN_REUSED", result.message);
        case AuthErrorCode::Unauthorized:
            return jsonError(drogon::k401Unauthorized, "UNAUTHORIZED", result.message);
        case AuthErrorCode::InternalError:
        case AuthErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "An unexpected error occurred");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                     "An unexpected error occurred");
}

Json::Value userToJson(const models::User& user) {
    Json::Value j;
    j["userId"] = static_cast<Json::UInt64>(user.userId);
    j["name"] = user.name;
    j["email"] = user.email;
    if (user.phone.has_value()) {
        j["phone"] = *user.phone;
    }
    j["status"] = models::toString(user.status);
    if (user.emailVerifiedAt.has_value()) {
        j["emailVerifiedAt"] = *user.emailVerifiedAt;
    }
    return j;
}

Json::Value membershipsToJson(const std::vector<models::UserMembershipSummary>& memberships) {
    Json::Value arr(Json::arrayValue);
    for (const auto& m : memberships) {
        Json::Value item;
        item["memberId"] = static_cast<Json::UInt64>(m.memberId);
        item["restaurantId"] = static_cast<Json::UInt64>(m.restaurantId);
        item["restaurantName"] = m.restaurantName;
        item["restaurantSlug"] = m.restaurantSlug;
        item["role"] = m.role;
        item["status"] = m.status;
        arr.append(std::move(item));
    }
    return arr;
}

Json::Value restaurantToJson(const models::RestaurantSummary& r) {
    Json::Value j;
    j["restaurantId"] = static_cast<Json::UInt64>(r.restaurantId);
    j["restaurantName"] = r.restaurantName;
    j["slug"] = r.slug;
    j["restaurantType"] = r.restaurantType;
    j["timezone"] = r.timezone;
    j["currency"] = r.currency;
    j["status"] = r.status;
    j["role"] = r.role;
    j["membershipStatus"] = r.membershipStatus;
    j["plan"]["code"] = r.planCode;
    j["plan"]["name"] = r.planName;
    j["plan"]["subscriptionStatus"] = r.subscriptionStatus;
    j["plan"]["maxEmployees"] = static_cast<Json::UInt>(r.maxEmployees);
    j["plan"]["maxTables"] = static_cast<Json::UInt>(r.maxTables);
    j["plan"]["maxMenuItems"] = static_cast<Json::UInt>(r.maxMenuItems);
    return j;
}

bool checkRateLimit(const drogon::HttpRequestPtr& req,
                    const std::shared_ptr<middleware::RateLimiter>& limiter,
                    const std::string& bucket,
                    const std::function<void(const drogon::HttpResponsePtr&)>& callback) {
    if (!limiter) {
        return true;
    }
    const std::string peer = req->getPeerAddr().toIp();
    const std::string key = bucket + ":" + (peer.empty() ? "unknown" : peer);
    if (!limiter->allow(key)) {
        callback(jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                           "Too many authentication requests. Please try again later."));
        return false;
    }
    return true;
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

}  // namespace

void AuthController::setDependencies(std::shared_ptr<services::AuthService> authService,
                                     std::shared_ptr<utils::JwtService> jwtService,
                                     std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    authService_ = std::move(authService);
    jwtService_ = std::move(jwtService);
    rateLimiter_ = std::move(rateLimiter);
}

void AuthController::registerUser(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:register", callback)) {
        return;
    }
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    services::RegisterOwnerRequest regReq;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "name", regReq.name, fieldErr) ||
        !readOptionalStringField(*json, "email", regReq.email, fieldErr) ||
        !readOptionalStringField(*json, "password", regReq.password, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    if (json->isMember("phone") && (*json)["phone"].isString()) {
        regReq.phone = (*json)["phone"].asString();
    }
    if (json->isMember("restaurantName") && (*json)["restaurantName"].isString()) {
        regReq.restaurantName = (*json)["restaurantName"].asString();
    } else if (json->isMember("restaurant_name") && (*json)["restaurant_name"].isString()) {
        regReq.restaurantName = (*json)["restaurant_name"].asString();
    }
    if (json->isMember("restaurantSlug") && (*json)["restaurantSlug"].isString()) {
        regReq.restaurantSlug = (*json)["restaurantSlug"].asString();
    } else if (json->isMember("restaurant_slug") && (*json)["restaurant_slug"].isString()) {
        regReq.restaurantSlug = (*json)["restaurant_slug"].asString();
    }
    if (json->isMember("restaurantType") && (*json)["restaurantType"].isString()) {
        regReq.restaurantType = (*json)["restaurantType"].asString();
    }
    if (json->isMember("timezone") && (*json)["timezone"].isString()) {
        regReq.timezone = (*json)["timezone"].asString();
    }
    if (json->isMember("currency") && (*json)["currency"].isString()) {
        regReq.currency = (*json)["currency"].asString();
    }

    try {
        const auto res = authService_->registerOwner(regReq);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["user"] = userToJson(*res.user);
        if (res.restaurant.has_value()) {
            body["restaurant"] = restaurantToJson(*res.restaurant);
        }
        if (res.membership.has_value()) {
            Json::Value m;
            m["memberId"] = static_cast<Json::UInt64>(res.membership->memberId);
            m["restaurantId"] = static_cast<Json::UInt64>(res.membership->restaurantId);
            m["role"] = res.membership->role;
            m["status"] = res.membership->status;
            body["membership"] = std::move(m);
        }
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k201Created);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("AuthController",
                                        std::string("registerUser error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to register user"));
    }
}

void AuthController::verifyEmail(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:verify", callback)) {
        return;
    }
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string token;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "token", token, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = authService_->verifyEmail(token);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("AuthController",
                                        std::string("verifyEmail error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to verify email"));
    }
}

void AuthController::resendVerificationEmail(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:resend-verification", callback)) return;
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }
    std::string email;
    std::string fieldError;
    if (!readOptionalStringField(*json, "email", email, fieldError)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldError));
        return;
    }
    try {
        const auto result = authService_->resendVerificationEmail(email);
        if (!result.ok) {
            callback(mapAuthError(result));
            return;
        }
        Json::Value body;
        body["message"] = result.message;
        auto response = drogon::HttpResponse::newHttpJsonResponse(body);
        response->setStatusCode(drogon::k202Accepted);
        callback(response);
    } catch (const std::exception&) {
        utils::Logger::instance().error("AuthController", "Verification resend request failed");
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Unable to process verification request"));
    }
}

void AuthController::login(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:login", callback)) {
        return;
    }
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string email;
    std::string password;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "email", email, fieldErr) ||
        !readOptionalStringField(*json, "password", password, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = authService_->login(email, password);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["accessToken"] = res.accessToken;
        body["refreshToken"] = res.refreshToken;
        body["tokenType"] = "Bearer";
        body["expiresIn"] = static_cast<Json::UInt>(res.expiresInSeconds);
        body["user"] = userToJson(*res.user);
        body["memberships"] = membershipsToJson(res.memberships);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("AuthController",
                                        std::string("login error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Login failed"));
    }
}

void AuthController::refresh(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:refresh", callback)) {
        return;
    }
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string refreshToken;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "refreshToken", refreshToken, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = authService_->refreshSession(refreshToken);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        body["accessToken"] = res.accessToken;
        body["refreshToken"] = res.refreshToken;
        body["tokenType"] = "Bearer";
        body["expiresIn"] = static_cast<Json::UInt>(res.expiresInSeconds);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("AuthController",
                                        std::string("refresh error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to refresh session"));
    }
}

void AuthController::logout(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:logout", callback)) {
        return;
    }
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string refreshToken;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "refreshToken", refreshToken, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = authService_->logout(refreshToken);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("AuthController",
                                        std::string("logout error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Logout failed"));
    }
}

void AuthController::forgotPassword(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:forgot", callback)) {
        return;
    }
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string email;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "email", email, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = authService_->forgotPassword(email);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception&) {
        utils::Logger::instance().error("AuthController",
                                        "Password reset request failed");
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to process password reset request"));
    }
}

void AuthController::resetPassword(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!checkRateLimit(req, rateLimiter_, "auth:reset", callback)) {
        return;
    }
    if (!authService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto json = req->getJsonObject();
    if (!json || !json->isObject()) {
        callback(jsonError(drogon::k400BadRequest, "INVALID_JSON", "Expected JSON object body"));
        return;
    }

    std::string email;
    std::string otp;
    std::string newPassword;
    std::string fieldErr;
    if (!readOptionalStringField(*json, "email", email, fieldErr) ||
        !readOptionalStringField(*json, "otp", otp, fieldErr) ||
        !readOptionalStringField(*json, "newPassword", newPassword, fieldErr)) {
        callback(jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", fieldErr));
        return;
    }
    try {
        const auto res = authService_->resetPassword(email, otp, newPassword);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["message"] = res.message;
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception&) {
        utils::Logger::instance().error("AuthController",
                                        "Password reset operation failed");
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to reset password"));
    }
}

void AuthController::me(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!authService_ || !jwtService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto bearer = extractBearerToken(req);
    if (!bearer.has_value()) {
        callback(jsonError(drogon::k401Unauthorized, "UNAUTHORIZED",
                           "Missing or malformed Authorization Bearer token"));
        return;
    }

    const auto claims = jwtService_->verifyAccessToken(*bearer);
    if (!claims.has_value()) {
        callback(jsonError(drogon::k401Unauthorized, "INVALID_TOKEN",
                           "Access token is invalid or expired"));
        return;
    }

    try {
        const auto res = authService_->getCurrentUser(claims->userId);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value body;
        body["user"] = userToJson(*res.user);
        body["memberships"] = membershipsToJson(res.memberships);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("AuthController",
                                        std::string("me error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to fetch user profile"));
    }
}

void AuthController::listRestaurants(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!authService_ || !jwtService_) {
        callback(jsonError(drogon::k500InternalServerError, "SERVICE_UNAVAILABLE",
                           "Auth service is not configured"));
        return;
    }

    const auto bearer = extractBearerToken(req);
    if (!bearer.has_value()) {
        callback(jsonError(drogon::k401Unauthorized, "UNAUTHORIZED",
                           "Missing or malformed Authorization Bearer token"));
        return;
    }

    const auto claims = jwtService_->verifyAccessToken(*bearer);
    if (!claims.has_value()) {
        callback(jsonError(drogon::k401Unauthorized, "INVALID_TOKEN",
                           "Access token is invalid or expired"));
        return;
    }

    try {
        const auto res = authService_->listMyRestaurants(claims->userId);
        if (!res.ok) {
            callback(mapAuthError(res));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& r : res.restaurants) {
            arr.append(restaurantToJson(r));
        }
        Json::Value body;
        body["restaurants"] = std::move(arr);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(drogon::k200OK);
        callback(resp);
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("AuthController",
                                        std::string("listRestaurants error: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to fetch restaurants"));
    }
}

}  // namespace restaurant::controllers
