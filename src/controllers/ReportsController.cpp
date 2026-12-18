#include "controllers/ReportsController.h"

#include "middleware/Rbac.h"
#include "utils/Logger.h"

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace restaurant::controllers {

std::shared_ptr<middleware::TenantMiddleware> ReportsController::tenantMiddleware_{nullptr};
std::shared_ptr<services::ReportService> ReportsController::reportService_{nullptr};
std::shared_ptr<middleware::RateLimiter> ReportsController::rateLimiter_{nullptr};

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

drogon::HttpResponsePtr mapReportError(services::ReportErrorCode code,
                                       const std::string& message) {
    switch (code) {
        case services::ReportErrorCode::ValidationError:
            return jsonError(drogon::k400BadRequest, "VALIDATION_ERROR", message);
        case services::ReportErrorCode::Forbidden:
            return jsonError(drogon::k403Forbidden, "FORBIDDEN", message);
        case services::ReportErrorCode::None:
            return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                             "Unexpected report error");
    }
    return jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR", "Unexpected report error");
}

std::optional<std::string> optParam(const drogon::HttpRequestPtr& req, const char* key) {
    const std::string v = req->getParameter(key);
    if (v.empty()) {
        return std::nullopt;
    }
    return v;
}

bool parseOptionalLimit(const drogon::HttpRequestPtr& req,
                        std::optional<std::uint32_t>& limitOut,
                        drogon::HttpResponsePtr& errOut) {
    const std::string raw = req->getParameter("limit");
    if (raw.empty()) {
        return true;
    }
    if (raw.size() > 6) {
        errOut = jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "limit must be between 1 and 50");
        return false;
    }
    for (unsigned char ch : raw) {
        if (ch < '0' || ch > '9') {
            errOut = jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                               "limit must be a positive integer");
            return false;
        }
    }
    const unsigned long val = std::stoul(raw);
    if (val == 0 || val > 50) {
        errOut = jsonError(drogon::k400BadRequest, "VALIDATION_ERROR",
                           "limit must be between 1 and 50");
        return false;
    }
    limitOut = static_cast<std::uint32_t>(val);
    return true;
}

Json::Value rangeToJson(const models::ReportDateRange& r) {
    Json::Value j;
    j["from"] = r.fromDate;
    j["to"] = r.toDate;
    return j;
}

Json::Value bucketToJson(const models::SalesPeriodBucket& b) {
    Json::Value j;
    j["period"] = b.periodKey;
    j["orderCount"] = static_cast<Json::UInt64>(b.orderCount);
    j["paidOrderCount"] = static_cast<Json::UInt64>(b.paidOrderCount);
    j["subtotal"] = b.subtotal;
    j["taxAmount"] = b.taxAmount;
    j["discountAmount"] = b.discountAmount;
    j["grossRevenue"] = b.grossRevenue;
    j["paidRevenue"] = b.paidRevenue;
    j["averageOrderValue"] = b.averageOrderValue;
    return j;
}

Json::Value ordersReportToJson(const models::OrdersReport& rep) {
    Json::Value j;
    j["range"] = rangeToJson(rep.range);
    j["currency"] = rep.currency;
    j["totalOrders"] = static_cast<Json::UInt64>(rep.totalOrders);
    j["activeOrders"] = static_cast<Json::UInt64>(rep.activeOrders);
    j["completedOrders"] = static_cast<Json::UInt64>(rep.completedOrders);
    j["cancelledOrders"] = static_cast<Json::UInt64>(rep.cancelledOrders);
    j["nonCancelledRevenue"] = rep.nonCancelledRevenue;
    j["averageOrderValue"] = rep.averageOrderValue;
    j["cancelledAmount"] = rep.cancelledAmount;
    Json::Value cancArr(Json::arrayValue);
    for (const auto& c : rep.recentCancelled) {
        Json::Value cj;
        cj["orderId"] = static_cast<Json::UInt64>(c.orderId);
        cj["orderNumber"] = c.orderNumber;
        cj["orderSource"] = c.orderSource;
        cj["totalAmount"] = c.totalAmount;
        cj["reason"] = c.reason.has_value() ? Json::Value(*c.reason) : Json::Value(Json::nullValue);
        cj["createdAt"] = c.createdAt;
        cancArr.append(std::move(cj));
    }
    j["recentCancelled"] = std::move(cancArr);
    return j;
}

Json::Value paymentReportToJson(const models::PaymentReport& rep) {
    Json::Value j;
    j["range"] = rangeToJson(rep.range);
    j["currency"] = rep.currency;
    j["succeededCount"] = static_cast<Json::UInt64>(rep.succeededCount);
    j["pendingCount"] = static_cast<Json::UInt64>(rep.pendingCount);
    j["failedCount"] = static_cast<Json::UInt64>(rep.failedCount);
    j["refundedCount"] = static_cast<Json::UInt64>(rep.refundedCount);
    j["succeededAmount"] = rep.succeededAmount;
    j["refundedAmount"] = rep.refundedAmount;
    j["netCollectedAmount"] = rep.netCollectedAmount;
    Json::Value arr(Json::arrayValue);
    for (const auto& row : rep.breakdown) {
        Json::Value rj;
        rj["method"] = row.method;
        rj["status"] = row.status;
        rj["transactionCount"] = static_cast<Json::UInt64>(row.transactionCount);
        rj["totalAmount"] = row.totalAmount;
        arr.append(std::move(rj));
    }
    j["breakdown"] = std::move(arr);
    return j;
}

Json::Value inventoryReportToJson(const models::InventoryReport& rep) {
    Json::Value j;
    j["range"] = rangeToJson(rep.range);
    j["activeIngredients"] = static_cast<Json::UInt64>(rep.activeIngredients);
    j["lowStockCount"] = static_cast<Json::UInt64>(rep.lowStockCount);
    Json::Value arr(Json::arrayValue);
    for (const auto& it : rep.items) {
        Json::Value ij;
        ij["ingredientId"] = static_cast<Json::UInt64>(it.ingredientId);
        ij["ingredientName"] = it.ingredientName;
        ij["unit"] = it.unit;
        ij["currentQuantity"] = it.currentQuantity;
        ij["lowStockThreshold"] = it.lowStockThreshold;
        ij["isLowStock"] = it.isLowStock;
        ij["purchasedQuantity"] = it.purchasedQuantity;
        ij["orderDeductedQuantity"] = it.orderDeductedQuantity;
        ij["cancelRestoredQuantity"] = it.cancelRestoredQuantity;
        ij["netConsumedQuantity"] = it.netConsumedQuantity;
        ij["wastageQuantity"] = it.wastageQuantity;
        ij["manualAdjustmentQuantity"] = it.manualAdjustmentQuantity;
        arr.append(std::move(ij));
    }
    j["items"] = std::move(arr);
    return j;
}

bool checkRateLimit(const std::shared_ptr<middleware::RateLimiter>& limiter,
                    const drogon::HttpRequestPtr& req,
                    std::uint64_t restaurantId,
                    std::uint64_t userId,
                    drogon::HttpResponsePtr& outErr) {
    if (!limiter) {
        return true;
    }
    const std::string key = "rep:" + std::to_string(restaurantId) + ":" +
                            std::to_string(userId) + ":" + req->getPeerAddr().toIp();
    if (!limiter->allow(key)) {
        outErr = jsonError(drogon::k429TooManyRequests, "RATE_LIMITED",
                           "Too many report requests. Retry shortly.");
        outErr->addHeader("Retry-After", "60");
        return false;
    }
    return true;
}

}  // namespace

void ReportsController::setDependencies(
    std::shared_ptr<middleware::TenantMiddleware> tenantMiddleware,
    std::shared_ptr<services::ReportService> reportService,
    std::shared_ptr<middleware::RateLimiter> rateLimiter) {
    tenantMiddleware_ = std::move(tenantMiddleware);
    reportService_ = std::move(reportService);
    rateLimiter_ = std::move(rateLimiter);
}

void ReportsController::getOverview(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !reportService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Reports controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kReportsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    std::optional<std::uint32_t> limit;
    drogon::HttpResponsePtr limErr;
    if (!parseOptionalLimit(req, limit, limErr)) {
        callback(limErr);
        return;
    }

    try {
        const auto res = reportService_->getOverview(
            *auth.context, optParam(req, "from"), optParam(req, "to"),
            optParam(req, "granularity"), limit);
        if (!res.ok) {
            callback(mapReportError(res.errorCode, res.message));
            return;
        }
        const auto& ov = *res.data;
        Json::Value body;
        body["range"] = rangeToJson(ov.range);
        body["currency"] = ov.currency;
        body["orders"] = ordersReportToJson(ov.orders);
        body["payments"] = paymentReportToJson(ov.payments);
        Json::Value salesArr(Json::arrayValue);
        for (const auto& b : ov.dailySales) {
            salesArr.append(bucketToJson(b));
        }
        body["sales"] = std::move(salesArr);
        Json::Value topArr(Json::arrayValue);
        for (const auto& it : ov.topItems) {
            Json::Value ij;
            ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
            ij["itemName"] = it.itemName;
            ij["categoryName"] = it.categoryName;
            ij["unitsSold"] = static_cast<Json::UInt64>(it.unitsSold);
            ij["orderCount"] = static_cast<Json::UInt64>(it.orderCount);
            ij["revenue"] = it.revenue;
            topArr.append(std::move(ij));
        }
        body["topItems"] = std::move(topArr);
        Json::Value catArr(Json::arrayValue);
        for (const auto& c : ov.categories) {
            Json::Value cj;
            cj["categoryId"] = static_cast<Json::UInt64>(c.categoryId);
            cj["categoryName"] = c.categoryName;
            cj["itemCount"] = static_cast<Json::UInt64>(c.itemCount);
            cj["unitsSold"] = static_cast<Json::UInt64>(c.unitsSold);
            cj["revenue"] = c.revenue;
            catArr.append(std::move(cj));
        }
        body["categories"] = std::move(catArr);
        body["inventory"] = inventoryReportToJson(ov.inventory);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("ReportsController",
                                        std::string("getOverview failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to generate analytics overview"));
    }
}

void ReportsController::handleSales(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    const std::string& granularity) const {
    if (!tenantMiddleware_ || !reportService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Reports controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kReportsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = reportService_->getSalesReport(
            *auth.context, granularity, optParam(req, "from"), optParam(req, "to"));
        if (!res.ok) {
            callback(mapReportError(res.errorCode, res.message));
            return;
        }
        const auto& rep = *res.data;
        Json::Value body;
        body["granularity"] = rep.granularity;
        body["range"] = rangeToJson(rep.range);
        body["currency"] = rep.currency;
        body["totalOrders"] = static_cast<Json::UInt64>(rep.totalOrders);
        body["paidOrders"] = static_cast<Json::UInt64>(rep.paidOrders);
        body["totalSubtotal"] = rep.totalSubtotal;
        body["totalTax"] = rep.totalTax;
        body["totalDiscount"] = rep.totalDiscount;
        body["totalRevenue"] = rep.totalRevenue;
        body["totalPaidRevenue"] = rep.totalPaidRevenue;
        body["averageOrderValue"] = rep.averageOrderValue;
        Json::Value arr(Json::arrayValue);
        for (const auto& b : rep.buckets) {
            arr.append(bucketToJson(b));
        }
        body["buckets"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("ReportsController",
                                        std::string("handleSales failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to generate sales report"));
    }
}

void ReportsController::getSales(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    const std::string g = req->getParameter("granularity");
    handleSales(req, std::move(callback), g.empty() ? "daily" : g);
}

void ReportsController::getDailySales(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleSales(req, std::move(callback), "daily");
}

void ReportsController::getWeeklySales(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleSales(req, std::move(callback), "weekly");
}

void ReportsController::getMonthlySales(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    handleSales(req, std::move(callback), "monthly");
}

void ReportsController::getTopItems(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !reportService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Reports controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kReportsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    std::optional<std::uint32_t> limit;
    drogon::HttpResponsePtr limErr;
    if (!parseOptionalLimit(req, limit, limErr)) {
        callback(limErr);
        return;
    }
    try {
        const auto res = reportService_->getTopItems(
            *auth.context, optParam(req, "from"), optParam(req, "to"), limit);
        if (!res.ok) {
            callback(mapReportError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& it : res.data->items) {
            Json::Value ij;
            ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
            ij["itemName"] = it.itemName;
            ij["categoryName"] = it.categoryName;
            ij["unitsSold"] = static_cast<Json::UInt64>(it.unitsSold);
            ij["orderCount"] = static_cast<Json::UInt64>(it.orderCount);
            ij["revenue"] = it.revenue;
            arr.append(std::move(ij));
        }
        Json::Value body;
        body["range"] = rangeToJson(res.data->range);
        body["currency"] = res.data->currency;
        body["items"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("ReportsController",
                                        std::string("getTopItems failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to fetch top-selling items"));
    }
}

void ReportsController::getCategorySales(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !reportService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Reports controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kReportsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = reportService_->getCategorySales(
            *auth.context, optParam(req, "from"), optParam(req, "to"));
        if (!res.ok) {
            callback(mapReportError(res.errorCode, res.message));
            return;
        }
        Json::Value arr(Json::arrayValue);
        for (const auto& c : res.data->categories) {
            Json::Value cj;
            cj["categoryId"] = static_cast<Json::UInt64>(c.categoryId);
            cj["categoryName"] = c.categoryName;
            cj["itemCount"] = static_cast<Json::UInt64>(c.itemCount);
            cj["unitsSold"] = static_cast<Json::UInt64>(c.unitsSold);
            cj["revenue"] = c.revenue;
            arr.append(std::move(cj));
        }
        Json::Value body;
        body["range"] = rangeToJson(res.data->range);
        body["currency"] = res.data->currency;
        body["categories"] = std::move(arr);
        callback(drogon::HttpResponse::newHttpJsonResponse(body));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("ReportsController",
                                        std::string("getCategorySales failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to fetch category sales"));
    }
}

void ReportsController::getPaymentReport(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !reportService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Reports controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kReportsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = reportService_->getPaymentReport(
            *auth.context, optParam(req, "from"), optParam(req, "to"));
        if (!res.ok) {
            callback(mapReportError(res.errorCode, res.message));
            return;
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(paymentReportToJson(*res.data)));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("ReportsController",
                                        std::string("getPaymentReport failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to generate payment report"));
    }
}

void ReportsController::getOrdersReport(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !reportService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Reports controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kReportsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = reportService_->getOrdersReport(
            *auth.context, optParam(req, "from"), optParam(req, "to"));
        if (!res.ok) {
            callback(mapReportError(res.errorCode, res.message));
            return;
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(ordersReportToJson(*res.data)));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("ReportsController",
                                        std::string("getOrdersReport failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to generate orders report"));
    }
}

void ReportsController::getInventoryReport(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
    if (!tenantMiddleware_ || !reportService_) {
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Reports controller not initialized"));
        return;
    }
    const auto auth = rbac::RbacGuard::requirePermission(
        tenantMiddleware_, req, rbac::Permissions::kReportsRead);
    if (!auth.ok) {
        callback(auth.errorResponse);
        return;
    }
    drogon::HttpResponsePtr rlErr;
    if (!checkRateLimit(rateLimiter_, req, auth.context->restaurantId, auth.context->userId, rlErr)) {
        callback(rlErr);
        return;
    }
    try {
        const auto res = reportService_->getInventoryReport(
            *auth.context, optParam(req, "from"), optParam(req, "to"));
        if (!res.ok) {
            callback(mapReportError(res.errorCode, res.message));
            return;
        }
        callback(drogon::HttpResponse::newHttpJsonResponse(inventoryReportToJson(*res.data)));
    } catch (const std::exception& ex) {
        utils::Logger::instance().error("ReportsController",
                                        std::string("getInventoryReport failed: ") + ex.what());
        callback(jsonError(drogon::k500InternalServerError, "INTERNAL_ERROR",
                           "Failed to generate inventory report"));
    }
}

}  // namespace restaurant::controllers
