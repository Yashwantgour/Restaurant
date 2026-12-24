#pragma once

#include "middleware/RateLimiter.h"
#include "services/AuthService.h"
#include "utils/JwtService.h"

#include <drogon/HttpController.h>

#include <memory>

namespace restaurant::controllers {

/**
 * Thin REST controller for /api/v1/auth endpoints.
 * Delegates all business rules to AuthService and enforces rate limits.
 */
class AuthController final : public drogon::HttpController<AuthController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AuthController::registerUser, "/api/v1/auth/register", drogon::Post);
    ADD_METHOD_TO(AuthController::verifyEmail, "/api/v1/auth/verify-email", drogon::Post);
    ADD_METHOD_TO(AuthController::resendVerificationEmail, "/api/v1/auth/resend-verification", drogon::Post);
    ADD_METHOD_TO(AuthController::login, "/api/v1/auth/login", drogon::Post);
    ADD_METHOD_TO(AuthController::refresh, "/api/v1/auth/refresh", drogon::Post);
    ADD_METHOD_TO(AuthController::logout, "/api/v1/auth/logout", drogon::Post);
    ADD_METHOD_TO(AuthController::forgotPassword, "/api/v1/auth/forgot-password", drogon::Post);
    ADD_METHOD_TO(AuthController::resetPassword, "/api/v1/auth/reset-password", drogon::Post);
    ADD_METHOD_TO(AuthController::me, "/api/v1/auth/me", drogon::Get);
    ADD_METHOD_TO(AuthController::listRestaurants, "/api/v1/restaurants", drogon::Get);
    METHOD_LIST_END

    void registerUser(const drogon::HttpRequestPtr& req,
                      std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void verifyEmail(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void resendVerificationEmail(const drogon::HttpRequestPtr& req,
                                 std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void login(const drogon::HttpRequestPtr& req,
               std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void refresh(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void logout(const drogon::HttpRequestPtr& req,
                std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void forgotPassword(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void resetPassword(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void me(const drogon::HttpRequestPtr& req,
            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void listRestaurants(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    static void setDependencies(std::shared_ptr<services::AuthService> authService,
                                std::shared_ptr<utils::JwtService> jwtService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

private:
    static std::shared_ptr<services::AuthService> authService_;
    static std::shared_ptr<utils::JwtService> jwtService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
