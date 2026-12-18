#pragma once

#include "middleware/TenantMiddleware.h"
#include "repositories/TenantRepository.h"

#include <drogon/HttpController.h>

#include <memory>
#include <string>

namespace restaurant::controllers {

/**
 * Tenant-scoped restaurant endpoints enforcing trusted TenantContext isolation.
 */
class RestaurantController final : public drogon::HttpController<RestaurantController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(RestaurantController::getCurrent, "/api/v1/restaurants/current", drogon::Get);
    ADD_METHOD_TO(RestaurantController::getById, "/api/v1/restaurants/{restaurantId}", drogon::Get);
    METHOD_LIST_END

    void getCurrent(const drogon::HttpRequestPtr& req,
                    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    void getById(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string restaurantId) const;

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<repositories::ITenantRepository> tenantRepo);

private:
    void respondWithContext(const middleware::TenantAuthOutcome& auth,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<repositories::ITenantRepository> tenantRepo_;
};

}  // namespace restaurant::controllers
