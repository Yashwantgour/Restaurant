#pragma once

#include "middleware/TenantContext.h"
#include "models/Report.h"
#include "repositories/ReportRepository.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::services {

enum class ReportErrorCode {
    None,
    ValidationError,
    Forbidden
};

template <typename T>
struct ReportServiceResult {
    bool ok{false};
    ReportErrorCode errorCode{ReportErrorCode::None};
    std::string message;
    std::optional<T> data;
};

struct TopItemsPayload {
    models::ReportDateRange range;
    std::string currency{"INR"};
    std::vector<models::TopSellingItemRow> items;
};

struct CategorySalesPayload {
    models::ReportDateRange range;
    std::string currency{"INR"};
    std::vector<models::CategorySalesRow> categories;
};

class ReportService {
public:
    explicit ReportService(std::shared_ptr<repositories::IReportRepository> repo);

    ReportServiceResult<models::ReportsOverview> getOverview(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawFrom,
        const std::optional<std::string>& rawTo,
        const std::optional<std::string>& rawGranularity,
        std::optional<std::uint32_t> limit);

    ReportServiceResult<models::SalesReport> getSalesReport(
        const middleware::TenantContext& ctx,
        const std::string& rawGranularity,
        const std::optional<std::string>& rawFrom,
        const std::optional<std::string>& rawTo);

    ReportServiceResult<TopItemsPayload> getTopItems(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawFrom,
        const std::optional<std::string>& rawTo,
        std::optional<std::uint32_t> limit);

    ReportServiceResult<CategorySalesPayload> getCategorySales(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawFrom,
        const std::optional<std::string>& rawTo);

    ReportServiceResult<models::PaymentReport> getPaymentReport(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawFrom,
        const std::optional<std::string>& rawTo);

    ReportServiceResult<models::OrdersReport> getOrdersReport(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawFrom,
        const std::optional<std::string>& rawTo);

    ReportServiceResult<models::InventoryReport> getInventoryReport(
        const middleware::TenantContext& ctx,
        const std::optional<std::string>& rawFrom,
        const std::optional<std::string>& rawTo);

private:
    std::shared_ptr<repositories::IReportRepository> repo_;
};

}  // namespace restaurant::services
