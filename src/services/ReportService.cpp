#include "services/ReportService.h"

#include "middleware/Rbac.h"
#include "validators/AuthValidator.h"

#include <chrono>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace restaurant::services {
namespace {

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

bool isLeapYear(int y) noexcept {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

int daysInMonth(int y, int m) noexcept {
    static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) {
        return 0;
    }
    if (m == 2 && isLeapYear(y)) {
        return 29;
    }
    return kDays[m - 1];
}

// Howard Hinnant civil-from-days / days-from-civil exact integer calendar math
std::int64_t daysFromCivil(int y, unsigned m, unsigned d) noexcept {
    y -= m <= 2;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

std::string formatUtcDaysYmd(std::int64_t daysSinceEpoch) {
    const std::time_t secs = static_cast<std::time_t>(daysSinceEpoch * 86400LL);
    std::tm tmUtc{};
#ifdef _WIN32
    gmtime_s(&tmUtc, &secs);
#else
    gmtime_r(&secs, &tmUtc);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tmUtc, "%Y-%m-%d");
    return oss.str();
}

std::int64_t todayUtcDays() {
    const auto now = std::chrono::system_clock::now();
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    return secs / 86400LL;
}

bool parseYmdDate(const std::string& raw, std::int64_t& daysOut, std::string& cleanOut) {
    cleanOut = validators::AuthValidator::trim(raw);
    if (cleanOut.size() != 10 || cleanOut[4] != '-' || cleanOut[7] != '-') {
        return false;
    }
    for (std::size_t i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            continue;
        }
        const auto ch = static_cast<unsigned char>(cleanOut[i]);
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    const int y = std::stoi(cleanOut.substr(0, 4));
    const int m = std::stoi(cleanOut.substr(5, 2));
    const int d = std::stoi(cleanOut.substr(8, 2));
    if (y < 2000 || y > 2100 || m < 1 || m > 12 || d < 1 || d > daysInMonth(y, m)) {
        return false;
    }
    daysOut = daysFromCivil(y, static_cast<unsigned>(m), static_cast<unsigned>(d));
    return true;
}

bool resolveDateRange(const std::optional<std::string>& rawFrom,
                      const std::optional<std::string>& rawTo,
                      int defaultSpanDays,
                      models::ReportDateRange& out,
                      std::string& errOut) {
    errOut.clear();
    const std::int64_t today = todayUtcDays();
    std::int64_t toDays = today;
    std::int64_t fromDays = today - defaultSpanDays;

    if (rawTo.has_value() && !validators::AuthValidator::trim(*rawTo).empty()) {
        std::string cleanTo;
        if (!parseYmdDate(*rawTo, toDays, cleanTo)) {
            errOut = "Parameter 'to' must be a valid YYYY-MM-DD calendar date (2000..2100)";
            return false;
        }
        if (!rawFrom.has_value() || validators::AuthValidator::trim(*rawFrom).empty()) {
            fromDays = toDays - defaultSpanDays;
        }
    }

    if (rawFrom.has_value() && !validators::AuthValidator::trim(*rawFrom).empty()) {
        std::string cleanFrom;
        if (!parseYmdDate(*rawFrom, fromDays, cleanFrom)) {
            errOut = "Parameter 'from' must be a valid YYYY-MM-DD calendar date (2000..2100)";
            return false;
        }
    }

    if (fromDays > toDays) {
        errOut = "Parameter 'from' must not be after 'to'";
        return false;
    }
    if ((toDays - fromDays) > 366) {
        errOut = "Date range must not exceed 366 days";
        return false;
    }

    out.fromDate = formatUtcDaysYmd(fromDays);
    out.toDate = formatUtcDaysYmd(toDays);
    return true;
}

}  // namespace

ReportService::ReportService(std::shared_ptr<repositories::IReportRepository> repo)
    : repo_(std::move(repo)) {
    if (!repo_) {
        throw std::invalid_argument("ReportService requires a non-null IReportRepository");
    }
}

ReportServiceResult<models::ReportsOverview> ReportService::getOverview(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawFrom,
    const std::optional<std::string>& rawTo,
    const std::optional<std::string>& rawGranularity,
    std::optional<std::uint32_t> limit) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kReportsRead))) {
        return {false, ReportErrorCode::Forbidden, "Missing permission: reports.read",
                std::nullopt};
    }

    const std::string gran = rawGranularity.has_value() &&
                                     !validators::AuthValidator::trim(*rawGranularity).empty()
                                 ? toLowerAscii(validators::AuthValidator::trim(*rawGranularity))
                                 : "daily";
    if (gran != "daily" && gran != "weekly" && gran != "monthly") {
        return {false, ReportErrorCode::ValidationError,
                "granularity must be one of daily, weekly, monthly", std::nullopt};
    }

    const std::uint32_t topLimit = limit.value_or(10);
    if (topLimit == 0 || topLimit > 50) {
        return {false, ReportErrorCode::ValidationError, "limit must be between 1 and 50",
                std::nullopt};
    }

    models::ReportDateRange range;
    std::string err;
    const int defSpan = (gran == "monthly") ? 364 : (gran == "weekly" ? 83 : 29);
    if (!resolveDateRange(rawFrom, rawTo, defSpan, range, err)) {
        return {false, ReportErrorCode::ValidationError, err, std::nullopt};
    }

    models::ReportsOverview ov;
    ov.range = range;
    const auto sales = repo_->getSalesReport(ctx.restaurantId, gran, range);
    ov.currency = sales.currency;
    ov.dailySales = sales.buckets;
    ov.orders = repo_->getOrdersReport(ctx.restaurantId, range);
    ov.payments = repo_->getPaymentReport(ctx.restaurantId, range);
    std::string unusedCurrency;
    ov.topItems = repo_->getTopSellingItems(ctx.restaurantId, range, topLimit, unusedCurrency);
    ov.categories = repo_->getCategorySales(ctx.restaurantId, range, unusedCurrency);
    ov.inventory = repo_->getInventoryReport(ctx.restaurantId, range);
    return {true, ReportErrorCode::None, "", std::move(ov)};
}

ReportServiceResult<models::SalesReport> ReportService::getSalesReport(
    const middleware::TenantContext& ctx,
    const std::string& rawGranularity,
    const std::optional<std::string>& rawFrom,
    const std::optional<std::string>& rawTo) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kReportsRead))) {
        return {false, ReportErrorCode::Forbidden, "Missing permission: reports.read",
                std::nullopt};
    }

    const std::string gran = toLowerAscii(validators::AuthValidator::trim(rawGranularity));
    if (gran != "daily" && gran != "weekly" && gran != "monthly") {
        return {false, ReportErrorCode::ValidationError,
                "granularity must be one of daily, weekly, monthly", std::nullopt};
    }

    models::ReportDateRange range;
    std::string err;
    const int defSpan = (gran == "monthly") ? 364 : (gran == "weekly" ? 83 : 29);
    if (!resolveDateRange(rawFrom, rawTo, defSpan, range, err)) {
        return {false, ReportErrorCode::ValidationError, err, std::nullopt};
    }

    return {true, ReportErrorCode::None, "",
            repo_->getSalesReport(ctx.restaurantId, gran, range)};
}

ReportServiceResult<TopItemsPayload> ReportService::getTopItems(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawFrom,
    const std::optional<std::string>& rawTo,
    std::optional<std::uint32_t> limit) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kReportsRead))) {
        return {false, ReportErrorCode::Forbidden, "Missing permission: reports.read",
                std::nullopt};
    }

    const std::uint32_t topLimit = limit.value_or(10);
    if (topLimit == 0 || topLimit > 50) {
        return {false, ReportErrorCode::ValidationError, "limit must be between 1 and 50",
                std::nullopt};
    }

    models::ReportDateRange range;
    std::string err;
    if (!resolveDateRange(rawFrom, rawTo, 29, range, err)) {
        return {false, ReportErrorCode::ValidationError, err, std::nullopt};
    }

    TopItemsPayload payload;
    payload.range = range;
    payload.items = repo_->getTopSellingItems(ctx.restaurantId, range, topLimit, payload.currency);
    return {true, ReportErrorCode::None, "", std::move(payload)};
}

ReportServiceResult<CategorySalesPayload> ReportService::getCategorySales(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawFrom,
    const std::optional<std::string>& rawTo) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kReportsRead))) {
        return {false, ReportErrorCode::Forbidden, "Missing permission: reports.read",
                std::nullopt};
    }

    models::ReportDateRange range;
    std::string err;
    if (!resolveDateRange(rawFrom, rawTo, 29, range, err)) {
        return {false, ReportErrorCode::ValidationError, err, std::nullopt};
    }

    CategorySalesPayload payload;
    payload.range = range;
    payload.categories = repo_->getCategorySales(ctx.restaurantId, range, payload.currency);
    return {true, ReportErrorCode::None, "", std::move(payload)};
}

ReportServiceResult<models::PaymentReport> ReportService::getPaymentReport(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawFrom,
    const std::optional<std::string>& rawTo) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kReportsRead))) {
        return {false, ReportErrorCode::Forbidden, "Missing permission: reports.read",
                std::nullopt};
    }

    models::ReportDateRange range;
    std::string err;
    if (!resolveDateRange(rawFrom, rawTo, 29, range, err)) {
        return {false, ReportErrorCode::ValidationError, err, std::nullopt};
    }

    return {true, ReportErrorCode::None, "", repo_->getPaymentReport(ctx.restaurantId, range)};
}

ReportServiceResult<models::OrdersReport> ReportService::getOrdersReport(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawFrom,
    const std::optional<std::string>& rawTo) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kReportsRead))) {
        return {false, ReportErrorCode::Forbidden, "Missing permission: reports.read",
                std::nullopt};
    }

    models::ReportDateRange range;
    std::string err;
    if (!resolveDateRange(rawFrom, rawTo, 29, range, err)) {
        return {false, ReportErrorCode::ValidationError, err, std::nullopt};
    }

    return {true, ReportErrorCode::None, "", repo_->getOrdersReport(ctx.restaurantId, range)};
}

ReportServiceResult<models::InventoryReport> ReportService::getInventoryReport(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawFrom,
    const std::optional<std::string>& rawTo) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kReportsRead))) {
        return {false, ReportErrorCode::Forbidden, "Missing permission: reports.read",
                std::nullopt};
    }

    models::ReportDateRange range;
    std::string err;
    if (!resolveDateRange(rawFrom, rawTo, 29, range, err)) {
        return {false, ReportErrorCode::ValidationError, err, std::nullopt};
    }

    return {true, ReportErrorCode::None, "", repo_->getInventoryReport(ctx.restaurantId, range)};
}

}  // namespace restaurant::services
