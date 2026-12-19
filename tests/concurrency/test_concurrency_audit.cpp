#include "middleware/RateLimiter.h"
#include "middleware/TenantContext.h"
#include "repositories/BillingRepository.h"
#include "repositories/InventoryRepository.h"
#include "repositories/OrderRepository.h"
#include "repositories/OrderSqlHelper.h"
#include "repositories/PublicOrderRepository.h"
#include "services/BillingService.h"
#include "services/InventoryService.h"
#include "services/KitchenEventHub.h"
#include "services/PublicOrderService.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

using restaurant::middleware::RateLimiter;
using restaurant::middleware::TenantContext;
using restaurant::models::IngredientRecord;
using restaurant::models::InventoryTransactionRecord;
using restaurant::models::InvoiceRecord;
using restaurant::models::OrderRecord;
using restaurant::models::PaymentRecord;
using restaurant::models::PlacePublicOrderInput;
using restaurant::models::PublicMenuPayload;
using restaurant::repositories::AdjustStockInput;
using restaurant::repositories::AdjustStockRepoResult;
using restaurant::repositories::BillingRepoStatus;
using restaurant::repositories::CreateIngredientInput;
using restaurant::repositories::CreatePaymentInput;
using restaurant::repositories::CreatePurchaseOrderInput;
using restaurant::repositories::CreateStaffOrderInput;
using restaurant::repositories::CreateStaffOrderRepoResult;
using restaurant::repositories::CreateSupplierInput;
using restaurant::models::DiningSessionRecord;
using restaurant::repositories::IBillingRepository;
using restaurant::repositories::IInventoryRepository;
using restaurant::repositories::IOrderRepository;
using restaurant::repositories::IPublicOrderRepository;
using restaurant::repositories::IngredientRepoResult;
using restaurant::repositories::InventoryRepoStatus;
using restaurant::repositories::InvoiceRepoResult;
using restaurant::repositories::PaymentRepoResult;
using restaurant::repositories::PlacePublicOrderRepoResult;
using restaurant::repositories::PublicOrderRepoStatus;
using restaurant::repositories::PublicSessionOpenRepoResult;
using restaurant::repositories::PurchaseOrderRepoResult;
using restaurant::repositories::RecipeEntryInput;
using restaurant::repositories::RecipeRepoResult;
using restaurant::repositories::SupplierRepoResult;
using restaurant::repositories::TransitionOrderRepoResult;
using restaurant::repositories::UpdateIngredientInput;
using restaurant::repositories::UpdateSupplierInput;
using restaurant::repositories::order_sql::decimalToMilli;
using restaurant::repositories::order_sql::milliToDecimal;
using restaurant::services::BillingService;
using restaurant::services::InventoryService;
using restaurant::services::KitchenEventHub;
using restaurant::services::PublicOrderPlaceRequest;
using restaurant::services::PublicOrderService;
using restaurant::services::StockTransactionRequest;

class ThreadSafePublicOrderRepo final : public IPublicOrderRepository {
public:
    std::mutex mu;
    std::unordered_map<std::string, PlacePublicOrderRepoResult> idemp;
    std::uint64_t nextOrderId{1};
    std::size_t ordersCreated{0};

    std::optional<PublicMenuPayload> getPublicMenuBySlug(const std::string&) override {
        return std::nullopt;
    }
    PublicSessionOpenRepoResult openPublicTableSession(
        const std::string&, const std::string&, const std::string&) override {
        return {};
    }
    PlacePublicOrderRepoResult placePublicOrder(
        const PlacePublicOrderInput& input,
        const std::string& generatedOrderNumber) override {
        std::lock_guard<std::mutex> lock(mu);
        if (input.idempotencyKey.has_value()) {
            const auto it = idemp.find(*input.idempotencyKey);
            if (it != idemp.end()) {
                PlacePublicOrderRepoResult replay = it->second;
                replay.status = PublicOrderRepoStatus::IdempotencyReplay;
                return replay;
            }
        }
        OrderRecord ord;
        ord.orderId = nextOrderId++;
        ord.restaurantId = 1;
        ord.orderNumber = generatedOrderNumber;
        ord.orderSource = "QR_CUSTOMER";
        ord.status = "PLACED";
        ord.paymentStatus = "UNPAID";
        ord.subtotal = "200.00";
        ord.taxAmount = "10.00";
        ord.totalAmount = "210.00";
        ord.currency = "INR";
        ordersCreated++;

        PlacePublicOrderRepoResult created;
        created.status = PublicOrderRepoStatus::Ok;
        created.order = ord;
        created.replayStatus = 201;
        created.replayJson = R"({"order":{"orderId":)" + std::to_string(ord.orderId) + "}}";
        if (input.idempotencyKey.has_value()) {
            idemp[*input.idempotencyKey] = created;
        }
        return created;
    }
    std::optional<OrderRecord> findPublicOrder(
        const std::string&, std::uint64_t, const std::string&) override {
        return std::nullopt;
    }
};

class ThreadSafeInventoryRepo final : public IInventoryRepository {
public:
    std::mutex mu;
    std::int64_t stockMilli{decimalToMilli("10.000")};

    std::string getDeductionStage(std::uint64_t) override { return "ACCEPTED"; }
    bool setDeductionStage(std::uint64_t, std::uint64_t, const std::string&) override { return true; }
    std::vector<IngredientRecord> listIngredients(std::uint64_t, bool, bool) override { return {}; }
    std::optional<IngredientRecord> findIngredientById(std::uint64_t, std::uint64_t) override {
        return std::nullopt;
    }
    IngredientRepoResult createIngredient(std::uint64_t, std::uint64_t,
                                          const CreateIngredientInput&) override { return {}; }
    IngredientRepoResult updateIngredient(std::uint64_t, std::uint64_t, std::uint64_t,
                                          const UpdateIngredientInput&) override { return {}; }
    std::vector<InventoryTransactionRecord> listTransactions(
        std::uint64_t, std::optional<std::uint64_t>,
        const std::optional<std::string>&) override { return {}; }

    AdjustStockRepoResult adjustStock(std::uint64_t restaurantId,
                                      std::uint64_t,
                                      const AdjustStockInput& input) override {
        std::lock_guard<std::mutex> lock(mu);
        const std::int64_t next = stockMilli + input.quantityDeltaMilli;
        if (next < 0) {
            return {InventoryRepoStatus::InsufficientStock, std::nullopt, std::nullopt,
                    "Insufficient stock"};
        }
        stockMilli = next;
        IngredientRecord ing;
        ing.ingredientId = input.ingredientId;
        ing.restaurantId = restaurantId;
        ing.currentQuantity = milliToDecimal(stockMilli);
        InventoryTransactionRecord tx;
        tx.ingredientId = input.ingredientId;
        tx.quantityDelta = milliToDecimal(input.quantityDeltaMilli);
        return {InventoryRepoStatus::Ok, ing, tx, ""};
    }

    RecipeRepoResult getRecipeForMenuItem(std::uint64_t, std::uint64_t) override { return {}; }
    RecipeRepoResult upsertRecipe(std::uint64_t, std::uint64_t, std::uint64_t,
                                  const std::vector<RecipeEntryInput>&, bool) override { return {}; }
    InventoryRepoStatus deleteRecipeIngredient(std::uint64_t, std::uint64_t, std::uint64_t,
                                               std::uint64_t) override {
        return InventoryRepoStatus::NotFound;
    }
    std::vector<restaurant::models::SupplierRecord> listSuppliers(std::uint64_t) override {
        return {};
    }
    SupplierRepoResult createSupplier(std::uint64_t, std::uint64_t,
                                      const CreateSupplierInput&) override { return {}; }
    SupplierRepoResult updateSupplier(std::uint64_t, std::uint64_t, std::uint64_t,
                                      const UpdateSupplierInput&) override { return {}; }
    std::vector<restaurant::models::PurchaseOrderRecord> listPurchaseOrders(
        std::uint64_t, const std::optional<std::string>&) override { return {}; }
    PurchaseOrderRepoResult createPurchaseOrder(std::uint64_t, std::uint64_t,
                                                const CreatePurchaseOrderInput&) override {
        return {};
    }
    PurchaseOrderRepoResult receivePurchaseOrder(std::uint64_t, std::uint64_t,
                                                 std::uint64_t) override { return {}; }
    PurchaseOrderRepoResult cancelPurchaseOrder(std::uint64_t, std::uint64_t,
                                                std::uint64_t) override { return {}; }
};

class ThreadSafeBillingRepo final : public IBillingRepository {
public:
    std::mutex mu;
    bool settled{false};
    std::uint64_t paymentCreations{0};

    InvoiceRepoResult issueOrGetInvoice(std::uint64_t, std::uint64_t, std::uint64_t,
                                          const std::string&, std::optional<std::int64_t>,
                                          std::optional<std::int64_t>) override { return {}; }
    std::optional<InvoiceRecord> findInvoiceByOrderId(std::uint64_t, std::uint64_t) override {
        return std::nullopt;
    }
    std::vector<PaymentRecord> listPayments(std::uint64_t, std::optional<std::uint64_t>,
                                            const std::optional<std::string>&) override {
        return {};
    }
    std::optional<PaymentRecord> findPaymentById(std::uint64_t, std::uint64_t) override {
        return std::nullopt;
    }
    PaymentRepoResult createPayment(std::uint64_t restaurantId,
                                    std::uint64_t,
                                    const CreatePaymentInput& input,
                                    const std::string&) override {
        std::lock_guard<std::mutex> lock(mu);
        if (settled) {
            return {BillingRepoStatus::AlreadyPaid, std::nullopt, std::nullopt, std::nullopt};
        }
        settled = true;
        paymentCreations++;
        PaymentRecord p;
        p.paymentId = 1;
        p.restaurantId = restaurantId;
        p.orderId = input.orderId;
        p.amount = "210.00";
        p.currency = "INR";
        p.method = input.method;
        p.status = "SUCCEEDED";
        return {BillingRepoStatus::Ok, p, std::nullopt, std::nullopt};
    }
    PaymentRepoResult verifyOnlinePayment(std::uint64_t, std::uint64_t, std::uint64_t,
                                          const std::string&, const std::string&,
                                          const std::string&) override { return {}; }
    PaymentRepoResult processWebhookEvent(const std::string&, const std::string&,
                                          const std::optional<std::string>&,
                                          const std::optional<std::string>&,
                                          const std::string&) override { return {}; }
    PaymentRepoResult refundPayment(std::uint64_t, std::uint64_t, std::uint64_t,
                                    const std::string&,
                                    const std::optional<std::string>&) override { return {}; }
};

class DummyOrderRepo final : public IOrderRepository {
public:
    std::vector<OrderRecord> listOrders(std::uint64_t, const std::optional<std::string>&,
                                        std::optional<std::uint64_t>) override { return {}; }
    std::optional<OrderRecord> findOrderById(std::uint64_t, std::uint64_t) override {
        return std::nullopt;
    }
    CreateStaffOrderRepoResult createStaffOrder(std::uint64_t, std::uint64_t,
                                                const CreateStaffOrderInput&,
                                                const std::string&) override { return {}; }
    TransitionOrderRepoResult transitionOrderStatus(std::uint64_t, std::uint64_t, std::uint64_t,
                                                    const std::string&,
                                                    const std::optional<std::string>&) override {
        return {};
    }
};

TEST(ConcurrencyAuditTest, RateLimiterEnforcesExactQuotaUnderContention) {
    RateLimiter limiter(25, std::chrono::seconds(60));
    const auto fixedNow = std::chrono::steady_clock::now();
    std::atomic<int> allowedCount{0};

    std::vector<std::thread> workers;
    for (int t = 0; t < 8; ++t) {
        workers.emplace_back([&]() {
            for (int i = 0; i < 20; ++i) {
                if (limiter.allow("shared-ip", fixedNow)) {
                    allowedCount.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto& w : workers) w.join();
    EXPECT_EQ(allowedCount.load(), 25);
}

TEST(ConcurrencyAuditTest, KitchenEventHubHandlesParallelBroadcastsWithoutDeadlock) {
    auto hub = std::make_shared<KitchenEventHub>();
    std::atomic<int> totalEvents{0};
    hub->setTestEventSink(
        [&](const restaurant::models::RealtimeOrderEvent&, const std::string&) {
            totalEvents.fetch_add(1, std::memory_order_relaxed);
        });

    std::vector<std::thread> publishers;
    for (std::uint64_t r = 1; r <= 4; ++r) {
        publishers.emplace_back([&, r]() {
            for (int i = 0; i < 25; ++i) {
                OrderRecord ord;
                ord.orderId = static_cast<std::uint64_t>(i + 1);
                ord.restaurantId = r;
                ord.orderNumber = "ORD-" + std::to_string(r);
                ord.status = "PLACED";
                hub->publishOrderLifecycleEvent("ORDER_CREATED", ord, std::nullopt);
            }
        });
    }
    for (auto& p : publishers) p.join();
    EXPECT_EQ(totalEvents.load(), 100);
    EXPECT_EQ(hub->subscriberCount(1), 0U);
}

TEST(ConcurrencyAuditTest, SimultaneousDuplicateOrdersCreateSingleRecordViaIdempotency) {
    auto repo = std::make_shared<ThreadSafePublicOrderRepo>();
    PublicOrderService svc(repo);

    std::atomic<int> freshCount{0};
    std::atomic<int> replayCount{0};
    std::vector<std::thread> threads;

    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&]() {
            PublicOrderPlaceRequest req;
            req.slug = "alpha-kitchen";
            req.qrToken = "1234567890abcdef1234567890abcdef";
            req.idempotencyKey = "same-idem-key-123";
            req.items = {{1, std::nullopt, {}, 1, std::nullopt}};
            const auto res = svc.placeOrder(req);
            if (res.ok && res.data.has_value()) {
                if (res.data->isReplay) {
                    replayCount.fetch_add(1);
                } else {
                    freshCount.fetch_add(1);
                }
            }
        });
    }
    for (auto& t : threads) t.join();

    EXPECT_EQ(repo->ordersCreated, 1U);
    EXPECT_EQ(freshCount.load(), 1);
    EXPECT_EQ(replayCount.load(), 7);
}

TEST(ConcurrencyAuditTest, ConcurrentStockDeductionsAndPaymentCallbacksNeverCorruptState) {
    auto invRepo = std::make_shared<ThreadSafeInventoryRepo>();
    InventoryService invSvc(invRepo);

    TenantContext ctx;
    ctx.userId = 10;
    ctx.restaurantId = 1;
    ctx.role = "INVENTORY_MANAGER";
    ctx.restaurantStatus = "ACTIVE";
    ctx.membershipStatus = "ACTIVE";
    ctx.permissions = {"inventory.read", "inventory.manage"};

    // Starting stock is 10.000 kg; 16 threads each deduct 1.000 kg wastage.
    // Exactly 10 succeed and 6 fail with InsufficientStock; stock stays >= 0.
    std::atomic<int> okDeductions{0};
    std::atomic<int> rejectedDeductions{0};
    std::vector<std::thread> stockThreads;
    for (int t = 0; t < 16; ++t) {
        stockThreads.emplace_back([&]() {
            StockTransactionRequest req;
            req.ingredientId = 1;
            req.transactionType = "WASTAGE";
            req.quantity = "1.000";
            const auto res = invSvc.adjustStock(ctx, req);
            if (res.ok) {
                okDeductions.fetch_add(1);
            } else {
                rejectedDeductions.fetch_add(1);
            }
        });
    }
    for (auto& th : stockThreads) th.join();

    EXPECT_EQ(okDeductions.load(), 10);
    EXPECT_EQ(rejectedDeductions.load(), 6);
    EXPECT_EQ(invRepo->stockMilli, 0);

    // 8 threads race cash settlement on the same order -> strictly 1 succeeds.
    auto billRepo = std::make_shared<ThreadSafeBillingRepo>();
    BillingService billSvc(billRepo, std::make_shared<DummyOrderRepo>(),
                           "webhook_secret_min_32_characters_long_1234");
    TenantContext cashier = ctx;
    cashier.permissions = {"billing.read", "billing.manage"};

    std::atomic<int> okPayments{0};
    std::atomic<int> conflictPayments{0};
    std::vector<std::thread> payThreads;
    for (int t = 0; t < 8; ++t) {
        payThreads.emplace_back([&]() {
            const auto res = billSvc.createPayment(cashier, 99, "CASH", std::nullopt, std::nullopt);
            if (res.ok) {
                okPayments.fetch_add(1);
            } else {
                conflictPayments.fetch_add(1);
            }
        });
    }
    for (auto& th : payThreads) th.join();

    EXPECT_EQ(billRepo->paymentCreations, 1U);
    EXPECT_EQ(okPayments.load(), 1);
    EXPECT_EQ(conflictPayments.load(), 7);
}

}  // namespace
