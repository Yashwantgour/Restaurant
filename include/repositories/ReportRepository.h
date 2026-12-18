#pragma once

#include "models/Report.h"
#include "repositories/Database.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace restaurant::repositories {

class IReportRepository {
public:
    virtual ~IReportRepository() = default;

    virtual models::SalesReport getSalesReport(
        std::uint64_t restaurantId,
        const std::string& granularity,
        const models::ReportDateRange& range) = 0;

    virtual std::vector<models::TopSellingItemRow> getTopSellingItems(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range,
        std::uint32_t limit,
        std::string& currencyOut) = 0;

    virtual std::vector<models::CategorySalesRow> getCategorySales(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range,
        std::string& currencyOut) = 0;

    virtual models::PaymentReport getPaymentReport(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range) = 0;

    virtual models::OrdersReport getOrdersReport(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range) = 0;

    virtual models::InventoryReport getInventoryReport(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range) = 0;
};

class MySqlReportRepository final : public IReportRepository {
public:
    explicit MySqlReportRepository(std::shared_ptr<DrogonDatabase> database);

    models::SalesReport getSalesReport(
        std::uint64_t restaurantId,
        const std::string& granularity,
        const models::ReportDateRange& range) override;

    std::vector<models::TopSellingItemRow> getTopSellingItems(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range,
        std::uint32_t limit,
        std::string& currencyOut) override;

    std::vector<models::CategorySalesRow> getCategorySales(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range,
        std::string& currencyOut) override;

    models::PaymentReport getPaymentReport(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range) override;

    models::OrdersReport getOrdersReport(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range) override;

    models::InventoryReport getInventoryReport(
        std::uint64_t restaurantId,
        const models::ReportDateRange& range) override;

private:
    drogon::orm::DbClientPtr db() const;
    std::string fetchRestaurantCurrency(std::uint64_t restaurantId) const;

    std::shared_ptr<DrogonDatabase> database_;
};

}  // namespace restaurant::repositories
