#pragma once

#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "services/ReportService.h"

#include <drogon/HttpController.h>

#include <functional>
#include <memory>
#include <string>

namespace restaurant::controllers {

class ReportsController final : public drogon::HttpController<ReportsController> {
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(ReportsController::getOverview, "/api/v1/reports/overview", drogon::Get);
    ADD_METHOD_TO(ReportsController::getSales, "/api/v1/reports/sales", drogon::Get);
    ADD_METHOD_TO(ReportsController::getDailySales, "/api/v1/reports/sales/daily", drogon::Get);
    ADD_METHOD_TO(ReportsController::getWeeklySales, "/api/v1/reports/sales/weekly", drogon::Get);
    ADD_METHOD_TO(ReportsController::getMonthlySales, "/api/v1/reports/sales/monthly", drogon::Get);
    ADD_METHOD_TO(ReportsController::getTopItems, "/api/v1/reports/top-items", drogon::Get);
    ADD_METHOD_TO(ReportsController::getTopItems, "/api/v1/reports/products", drogon::Get);
    ADD_METHOD_TO(ReportsController::getCategorySales, "/api/v1/reports/categories", drogon::Get);
    ADD_METHOD_TO(ReportsController::getPaymentReport, "/api/v1/reports/payments", drogon::Get);
    ADD_METHOD_TO(ReportsController::getOrdersReport, "/api/v1/reports/orders", drogon::Get);
    ADD_METHOD_TO(ReportsController::getInventoryReport, "/api/v1/reports/inventory", drogon::Get);
    METHOD_LIST_END

    static void setDependencies(std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
                                std::shared_ptr<services::ReportService> reportService,
                                std::shared_ptr<middleware::RateLimiter> rateLimiter);

    void getOverview(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getSales(const drogon::HttpRequestPtr& req,
                  std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getDailySales(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getWeeklySales(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getMonthlySales(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getTopItems(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getCategorySales(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getPaymentReport(const drogon::HttpRequestPtr& req,
                          std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getOrdersReport(const drogon::HttpRequestPtr& req,
                         std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
    void getInventoryReport(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

private:
    void handleSales(const drogon::HttpRequestPtr& req,
                     std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                     const std::string& granularity) const;

    static std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware_;
    static std::shared_ptr<services::ReportService> reportService_;
    static std::shared_ptr<middleware::RateLimiter> rateLimiter_;
};

}  // namespace restaurant::controllers
