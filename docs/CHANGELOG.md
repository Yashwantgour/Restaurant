# Changelog

Record meaningful product and architecture decisions here.

## 2026-12-22 Task 6A.2.1 Billing Currency and Signing Secret

- Snapshot invoice currency at issuance. Migration 007 recovers historical currency from consistent settled payment evidence and leaves unresolved invoices explicitly unknown.
- Remove the signing-secret default. A configured provider account requires a private, strong secret, and an unconfigured provider leaves CASH available with ONLINE disabled.
- Verified a clean Docker build with 62 C++ tests, 26 currency and configuration HTTP checks, and 87 grouped settlement checks using synthetic provider evidence. [Currency and signing secret fix report](../BILLING_CURRENCY_AND_SECRET_SECURITY_FIX_REPORT.md)

## 2026-12-22 — Task 6A.2 Billing Settlement

- Serialize CASH and ONLINE settlement on the order. Require signed, account-bound provider evidence for ONLINE capture and full refund. Preserve losing capture evidence for reconciliation without marking the attempt successful.
- Added migration 006 and verified 87 grouped HTTP checks with simulated provider events against QA MySQL and 61 C++ tests. [Billing settlement fix report](../BILLING_SETTLEMENT_FIX_REPORT.md)

## 2026-12-22 — Task 6A.1.5 Customer Tracking Expiration

- Return `401 SESSION_EXPIRED` for matching expired tracking sessions. Stop browser polling, clear the expired tracking view and credentials, and prompt for a fresh QR scan while retaining the stored order.
- Verified the live lifetime policy, transient-failure behavior, rescanning, recovery, and 60 C++ tests. [Tracking expiration UI fix report](../TRACKING_EXPIRATION_UI_FIX_REPORT.md)

## 2026-12-22 — Task 6A.1.4 Customer Route Security

- Match customer referrer policy case-insensitively across Drogon and Nginx. Serve the customer document from outside the static root with `Cache-Control: no-store` for canonical and normalized landing paths.
- Verified 60 C++ tests, four bootstrap checks, and 54 HTTP checks across the direct backend, local TLS proxy, and plain HTTP bridge. Customer assets retained normal static caching. [Customer route security fix report](../CUSTOMER_ROUTE_SECURITY_FIX_REPORT.md)

## 2026-12-21 — Task 6A.1.3 Public Dining Session Lifetime

- Share the 72-hour absolute lifetime across public placement, replay, recovery, and tracking. Keep post-close tracking available until the earlier of 24 hours after closure or 72 hours after opening.
- Log fixed route labels instead of request paths in production Nginx. Verified a clean build, 60 C++ tests, live expiration and concurrency checks, and local browser-through-HTTPS QR and history regressions. [Session lifetime security fix report](../SESSION_LIFETIME_SECURITY_FIX_REPORT.md)

## 2026-12-21 — Task 6A.1.2 Tracking Credential Transport and Logging

- Move customer QR validation and tracking credentials to request headers. Retain legacy printed links with an early URL scrub, and use fragments in new links.
- Sanitize Nginx access logs, prevent tracking responses from being cached, and keep customer referrers out of requests.
- Allow tracking for 24 hours after session closure within a 72-hour session lifetime. Verified in Chrome, the locally deployed production Nginx configuration, and 57 C++ tests. [Tracking Credential Security Fix Report](../TRACKING_CREDENTIAL_SECURITY_FIX_REPORT.md)

## 2026-12-21 — Task 6A.1 Secure Public Order Replay

- Check the current QR or original dining session before returning a replay. Bind the key to the normalized cart, contact details, and authorized dining context.
- Allow QR-only checkout to recover a lost tracking token when the client presents its original private recovery proof. The database stores a tracking-token hash, and concurrent replays recover the same credential.
- Verified 57 C++ tests, live replay and tracking recovery, cross-tenant rejection, and one order across five concurrent requests. [Task 6A.1 public-order replay report](../PUBLIC_ORDER_REPLAY_SECURITY_FIX_REPORT.md)

## 2026-12-21 — Task 6A Transaction and Concurrency Fixes

- Wait for the transaction commit callback within a single deadline. A persistent reference triggers rollback after the deadline, and an unacknowledged commit does not trigger a retry.
- Claim the tenant-scoped order idempotency key before taking business row locks. Replay the committed result for matching requests, reject changed payloads, and retry the full transaction only on recognized deadlocks.
- Verified a clean backend build, 56/56 C++ tests, ten CASH payment races, and ten five-request duplicate order rounds. MySQL confirmed one order, one invoice, and one successful payment per test key. [Task 6A transaction and concurrency report](../TRANSACTION_CONCURRENCY_FIX_REPORT.md)

## 2026-12-19 — Phase 4: Final Consolidated Build, Full Regression & Sign-Off (`DEVELOPMENT READY`)
- Executed clean `docker compose build --no-cache` (GCC 11.4 C++20), `51 / 51` `ctest` tests (`1.39 sec`), `11 / 11` frontend JS syntax checks (`node --check`), and full 59-case live regression (`51 PASS`, `3 FAIL`, `1 BLOCKED`, `3 NOT IMPLEMENTED`, `1 NOT TESTED`; `86.4%` overall, `94.4%` executed applicable).
- Verified `OWN-01` (`5/5`), `OWN-02` (`5/5`), `DB-03` (`4/4` immediate staff logins), `SEC-02`, `UI-03`, `WAIT-03`, `POS-03`, `UI-04`, `AUTH-15` (`429`), 5x concurrent `ADJUSTMENT` (`20.000`), 4x concurrent order status transitions, and database integrity (`39` tables, `39 PK`, `51 FK`, `39 UNIQUE`, `10 CHECK`, `0` orphans).
- Documented remaining open findings in `FINAL_QA_REPORT.md` and `BUG_FIX_REPORT.md`: intermittent `500` in `TransactionScope::commit()` (`tx_.use_count() > 1` on `createPayment` `POS-01` & `placePublicOrder` `OS-01`) + InnoDB `1213` deadlock in `placePublicOrder`, authenticated `/owner/` (`702px`) & `/inventory/` (`502px`) mobile overflow (`UI-02`), and Drogon `1062` duplicate-email SQL error log containing `$argon2id$` hash (`SEC-03`).

## 2026-12-19 — Phase 3 Task 4: Waiter Orders Tracker Hydration & Cashier POS Fixes (`WAIT-03`, `POS-03`, `UI-04`)
- Hydrated `order_items` and `order_item_addons` via tenant-scoped batch queries in `MySqlOrderRepository::listOrders` (`src/repositories/OrderRepository.cpp`) and added `formatOrderItemsCount()` in `frontend/waiter/app.js` to display accurate unit counts and line counts across single-item, multi-item, multi-quantity, empty, and missing-item orders (`1`, `2 (1 item)`, `5 (2 items)`).
- Added `hasInvoice` (`LEFT JOIN invoices`) on `OrderRecord` / `dto::orderToJson()` and updated `frontend/cashier/app.js` to skip `GET /api/v1/billing/orders/{id}/invoice` for un-invoiced orders (`0` `404` requests).
- Joined `restaurant_settings` (`setting_key = 'receipt_footer'`) in `fetchInvoiceHydrated` (`src/repositories/BillingRepository.cpp`), serialized `receiptFooter` in `dto::invoiceToJson()`, and rendered `.receipt-footer` safely using `.textContent` in `frontend/cashier/app.js`.
- Added `/api/v1/auth/me` session restoration (`restoreSession`), scoped `sessionStorage` badge state (`cashier_restaurant_name` / `waiter_restaurant_name`), and `401` expired-session UI resets in `frontend/cashier/app.js` and `frontend/waiter/app.js`, plus mobile `minmax(0, 1fr)` / `.table-wrap` scroll containment (`390×844` `scrollWidth === 390`) in `frontend/waiter/styles.css` and `frontend/cashier/styles.css`.
- Added unit tests in `tests/unit/test_waiter.cpp` & `tests/unit/test_billing.cpp`, verified `51 / 51` `ctest` tests, live API/DB checks, edge-case harness, and Chrome DevTools MCP (`1280×800` & `390×844`), and published `WAITER_CASHIER_FIX_REPORT.md`.

## 2026-12-19 — Phase 3 Task 3: Responsive Mobile Table Containment (`UI-03`)
- Fixed horizontal mobile overflow on `/reports/` (`frontend/reports/styles.css`) and `/subscriptions/` (`frontend/subscriptions/styles.css`) caused by CSS Grid `1fr` tracks (`minmax(auto, 1fr)`) and `min-width: auto` grid/card ancestors expanding around wide tables.
- Applied `minmax(0, 1fr)` tracks, `min-width: 0` on `.sidebar`, `.main-content`, `.workspace`, `.card`, `.grid-two`, `.usage-grid`, `.plans-grid`, and `.table-wrap`, controlled `overflow-x: auto` scrolling with `white-space: nowrap` cells inside `.table-wrap`, wrapping `.topbar`/`.nav-links`/`.workspace-switcher`, and compact `<= 640px` mobile layouts.
- Verified in Chrome DevTools MCP across `1280×800`, `768×1024`, `390×844` (`scrollWidth === 390`), and `360×800` (`scrollWidth === 360`) on both routes with working filters/refresh, `0` console errors, and `0` failed requests; published `RESPONSIVE_FIX_REPORT.md`.

## 2026-12-19 — Phase 3 Task 2: Menu Input Validation & XSS Security Hardening (`SEC-02`)
- Hardened `MenuValidator` (`src/validators/MenuValidator.cpp`) with `containsUnsafeMarkupOrScript()`, `hasMeaningfulText()`, and stricter Unicode control checks (C1 controls `U+0080..U+009F`, Bidi overrides `U+202A..U+202E`/`U+2066..U+2069`) across category names, item names, variant/add-on option names, and item descriptions.
- Rejected HTML angle brackets (`<`, `>`, fullwidth `U+FF1C`/`U+FF1E`), encoded bracket entities (`&lt;`, `&gt;`, `&#...;`), obfuscated script URI schemes (`javascript:`, `vbscript:`, `data:text/html`), inline DOM event handlers (`onerror=`, `onload=`, etc.), and DOM sinks (`eval(`, `document.cookie`), while preserving legitimate Unicode, spaces, numbers, apostrophes, and ampersands.
- Expanded `tests/unit/test_menu.cpp` (`MenuValidatorTest` & `MenuControllerTest`), rebuilt Docker backend (`50 / 50` `ctest` tests passing), verified live `POST`/`PATCH`/`GET` API + MySQL persistence (`19 / 19` unsafe/boundary payloads rejected `400`, `9 / 9` legitimate categories persisted `201`), verified Chrome DevTools MCP escaping on `/owner/` and `/customer/` (`0` console errors, `0` JS execution), and published `SECURITY_FIX_REPORT.md`.

## 2026-12-19 — Task 24: Final Documentation & 22-Step End-to-End Acceptance Verification
- Synchronized `README.md`, `docs/ARCHITECTURE.md` (OOP, DBMS, Computer Networks, Operating Systems summary & updated portal map), `docs/FEATURES.md`, `docs/DEPLOYMENT.md`, `docs/SECURITY.md`, `docs/TESTING_CHECKLIST.md`, `TASK_STATUS.md`, and `.planning/STATE.md` to match verified implementation across all 24 tasks.
- Verified **50 / 50** `ctest` tests (`unit/`, `security/`, `concurrency/`) and the full **22-step** end-to-end acceptance workflow live against Docker MySQL 8 + Drogon + WebSockets (`docker compose down -v`).

## 2026-12-19 — Task 23: Production Deployment, Nginx TLS & Backup/Restore
- Added `docker-compose.prod.yml` isolating `mysql:8.0` and `backend` (`APP_ENV=production`, required secrets enforced via `:?`) behind an Nginx TLS 1.2/1.3 reverse proxy (`docker/nginx/Dockerfile`, `nginx.conf`, `entrypoint.sh`).
- Configured Nginx with `!kRSA` forward-secret cipher policy, HTTP->HTTPS `301` redirects preserving `PUBLIC_HTTPS_PORT`, `Strict-Transport-Security`, upstream header deduplication (`proxy_hide_header`), Docker DNS runtime re-resolution (`resolver 127.0.0.11`), and `wss://` WebSocket proxying.
- Added `scripts/backup.sh` and `scripts/restore.sh` (plus `.gitattributes` LF rules and `.gitignore` exclusions) using atomic temp-staged mode-0600 gzipped `mysqldump`, SHA-256 verification, and escaped `--defaults-file` + `MYSQL_TEST_LOGIN_FILE=/dev/null` MySQL option-file authentication.
- Verified production deployment live: HTTP->HTTPS redirect with `:8443`, HTTPS health & static/404 HSTS, authenticated `wss://` `/ws/kitchen` stream, and full `backup.sh`/`restore.sh` DB drop recovery (`docker compose -f docker-compose.prod.yml down -v`).

## 2026-12-19 — Task 22: Testing & Security Audit
- Hardened `src/main.cpp` with baseline security response headers (`X-Content-Type-Options: nosniff`, `X-Frame-Options: SAMEORIGIN`, `Referrer-Policy: strict-origin-when-cross-origin`, `Permissions-Policy`) and origin-restricted CORS preflight/response handling (`CORS_ALLOWED_ORIGINS` allowlist with `Vary: Origin`).
- Added dedicated security audit suite (`tests/security/test_security_audit.cpp`) covering short-secret/`alg:none`/tampered JWT rejection, SQLi/XSS/control-char validator rejection, tenant/URL/header escalation & `SUPER_ADMIN` isolation, unauthorized Waiter WebSocket closing, and constant-time HMAC payment webhook verification (`X-Payment-Signature`).
- Added dedicated multi-threaded concurrency suite (`tests/concurrency/test_concurrency_audit.cpp`) covering `RateLimiter` contention caps, parallel `KitchenEventHub` multi-room broadcasts, parallel duplicate idempotent order prevention, concurrent `InventoryService` stock deductions without negative stock, and concurrent `BillingService` settlement serialization.
- Fixed `-Wmissing-field-initializers` compiler warnings in `src/repositories/OrderRepository.cpp::transitionOrderStatus`, `src/repositories/KitchenRepository.cpp`, and `tests/unit/test_inventory.cpp`.
- Resolved CodeRabbit review finding (`Vary: Origin` preservation on non-CORS and rejected `OPTIONS` responses; non-pad-bit JWT signature mutation in tests) and verified **50 / 50** `ctest` tests + live MySQL 8 security & concurrency E2E audit (`docker compose down -v`).

## 2026-12-19 — Task 21: Frontend Integration & Polish
- Built unified SaaS Portal Hub (`frontend/index.html`, `styles.css`, `app.js`) with atomic Restaurant Owner Registration (`POST /api/v1/auth/register`), Email Verification (`/auth/verify-email`), Employee Invite Acceptance (`/employees/accept-invite`), Customer QR/Slug Quick Launch, live `/api/v1/health` badge, and Role Portal cards.
- Built shared multi-workspace portal navigation & workspace switcher (`frontend/shared/workspace.js`) and integrated it across all staff consoles (`/owner/`, `/kitchen/`, `/waiter/`, `/cashier/`, `/inventory/`, `/reports/`, `/subscriptions/`, `/admin/`).
- Built Restaurant Owner Console (`frontend/owner/`), Kitchen Display System (`frontend/kitchen/` with authenticated `/ws/kitchen` WebSocket streaming, reconnect/SYNC recovery, and elapsed prep timers), and Customer QR Ordering SPA (`frontend/customer/` with QR validation, dietary/category filtering, variant & add-on customization, idempotent checkout, and live order status tracker).
- Updated `inventory/app.js`, `reports/app.js`, and `subscriptions/app.js` to support active-membership resolution and dynamic multi-workspace `X-Restaurant-Id` switching.
- Resolved all CodeRabbit review findings (single-flight refresh coalescing, `authSessionVersion` & `reqRestaurantId` retry guards, lookup/order tracker generation guards, pending-cart preservation & idempotency-key reuse, keyboard focus trap & scrollable dialog, workspace-switch state resets, and `kds_*`-scoped session logout).
- Verified **42 / 42** `ctest` tests, all **34** frontend HTTP routes (`200`), and full live MySQL 8 + WebSocket E2E (`docker compose down -v` cleanup).

## Initial documentation baseline

Created documentation for: - project identity and requirements - C++
technology stack - system architecture - multi-tenant database schema -
API specification - feature scope - security requirements -
implementation roadmap - future implementation - environment
configuration - deployment - testing checklist - AI coding rules

## Architecture decisions

### C++20 backend

-   Decision: C++20 with Drogon.
-   Reason: demonstrate C++ OOPS, networking and backend engineering.
-   Affected: `TECH_STACK.md`, `ARCHITECTURE.md`.

### MySQL 8

-   Decision: MySQL 8 with InnoDB.
-   Reason: relational integrity, transactions, joins and concurrency
    control.
-   Affected: `TECH_STACK.md`, `DATABASE_SCHEMA.md`.

### Multi-tenant SaaS

-   Decision: each restaurant is an isolated tenant.
-   Reason: multiple owners use one platform without seeing one
    another's business data.
-   Affected: requirements, architecture, schema and security docs.

### Automatic Free-plan provisioning

-   Decision: owner registration creates user, restaurant, owner
    membership and Free subscription in one transaction.
-   Reason: a new restaurant should receive a ready-to-configure
    workspace.
-   Affected: requirements, architecture, schema and roadmap.

### Realtime kitchen updates

-   Decision: authenticated tenant-scoped WebSockets; database remains
    authoritative.
-   Reason: kitchen screens need timely order updates.
-   Affected: architecture, API and security docs.

## Change entry template

``` text
## YYYY-MM-DD — Decision title
- Decision:
- Reason:
- Affected files:
- Migration / compatibility notes:
```

## 2026-12-18 — Task 20: Super Admin Dashboard (Platform Control Plane & Tenant Governance)

- Added platform admin domain models (`PlatformOverviewRecord`, `SubscriptionPlanBreakdownRow`, `AdminRestaurantSummary`, `AdminRestaurantDetail`, `AdminAuditLogRow`) in `include/models/PlatformAdmin.h`.
- Added `IPlatformAdminRepository` / `MySqlPlatformAdminRepository` (`include/repositories/PlatformAdminRepository.h`, `src/repositories/PlatformAdminRepository.cpp`), `PlatformAdminService` (`include/services/PlatformAdminService.h`, `src/services/PlatformAdminService.cpp`), and `PlatformAdminController` (`include/controllers/PlatformAdminController.h`, `src/controllers/PlatformAdminController.cpp`) exposing `/api/v1/admin/overview`, `/admin/restaurants*`, `/platform/overview`, `/platform/restaurants*`, `/platform/plans*`, and `/platform/audit-logs`.
- Strictly isolated every platform endpoint behind `PlatformAuthMiddleware` (`platform_roles` `SUPER_ADMIN` permissions `platform.metrics.read`, `platform.restaurants.manage`, `platform.plans.manage`), denying all restaurant-level accounts (`403`).
- Added responsive `frontend/admin/` Platform Console SPA, added `tests/unit/test_platform_admin.cpp`, and verified **42 / 42** `ctest` tests (`0.71s`) plus live MySQL 8 E2E assertions.

## 2026-12-18 — Task 19: Subscription Management (Plans, Quotas, Upgrades, Renewals & Expiry)

- Added subscription models (`SubscriptionPlanRecord`, `SubscriptionUsageRecord`, `SubscriptionRecord`, `SubscriptionHistoryItem`, `SubscriptionOverviewRecord`) in `include/models/Subscription.h`.
- Added `ISubscriptionRepository` / `MySqlSubscriptionRepository` (`include/repositories/SubscriptionRepository.h`, `src/repositories/SubscriptionRepository.cpp`) supporting plan listing, live quota counting (`employeesUsed`, `tablesUsed`, `menuItemsUsed`), atomic upgrades, downgrade usage-protection, renewals, lazy expiration (`EXPIRED` status transition + `FREE` fallback), cancellations, and `audit_logs`.
- Updated `EmployeeRepository`, `MenuRepository`, `TableRepository`, `TenantRepository`, and `RestaurantRepository` to enforce `(s.end_date IS NULL OR s.end_date > UTC_TIMESTAMP(3))` in real time so expired paid subscriptions immediately revert to Free plan limits (`5 / 10 / 50`).
- Added `SubscriptionService` and `SubscriptionController` (`/api/v1/subscription-plans`, `/api/v1/subscriptions/plans`, `/current`, `/usage`, `/upgrade`, `/renew`, `/cancel`), responsive `frontend/subscriptions/` SPA, and `tests/unit/test_subscriptions.cpp`; verified **41 / 41** `ctest` tests (`0.66s`) and live MySQL 8 E2E assertions.

## 2026-12-18 — Task 18: Reports & Analytics (Sales, Items, Categories, Payments & Inventory BI)

- Added analytics domain models (`SalesReport`, `TopSellingItemRow`, `CategorySalesRow`, `PaymentReport`, `OrdersReport`, `InventoryReport`, `ReportsOverview`) in `include/models/Report.h`.
- Added `IReportRepository` / `MySqlReportRepository` (`include/repositories/ReportRepository.h`, `src/repositories/ReportRepository.cpp`) with tenant-scoped MySQL 8 `ONLY_FULL_GROUP_BY`-compliant aggregations across orders, order items, categories, payments, cancellations, and inventory ledger movements.
- Added `ReportService` (`include/services/ReportService.h`, `src/services/ReportService.cpp`) enforcing `reports.read` RBAC and UTC calendar date-range validation (`YYYY-MM-DD`, max 366d span) and `ReportsController` (`/api/v1/reports/overview`, `/sales`, `/sales/daily`, `/sales/weekly`, `/sales/monthly`, `/top-items`, `/products`, `/categories`, `/payments`, `/orders`, `/inventory`).
- Added responsive `frontend/reports/` BI dashboard (`index.html`, `styles.css`, `app.js`), added `tests/unit/test_reports.cpp`, and verified **40 / 40** `ctest` unit tests (`0.56s`) plus live MySQL 8 E2E checks.

## 2026-12-18 — Task 17: Inventory Management (Recipes, Suppliers, POs & Order Auto-Deduction)

- Added inventory domain models (`IngredientRecord`, `RecipeIngredientRecord`, `InventoryTransactionRecord`, `SupplierRecord`, `PurchaseOrderRecord`, `InventoryOverviewRecord`) in `include/models/Inventory.h` and JSON serializers in `include/dto/JsonSerializers.h` / `src/dto/JsonSerializers.cpp`.
- Added 3-decimal milli-unit arithmetic (`decimalToMilli`, `milliToDecimal`) and transactional order-lifecycle deduction/restoration (`syncInventoryForOrderLifecycleLocked`) in `include/repositories/OrderSqlHelper.h` & `src/repositories/OrderSqlHelper.cpp`, hooked across `PublicOrderRepository`, `OrderRepository`, `KitchenRepository`, and `BillingRepository`.
- Added `IInventoryRepository` / `MySqlInventoryRepository` (`include/repositories/InventoryRepository.h`, `src/repositories/InventoryRepository.cpp`), `InventoryService` (`include/services/InventoryService.h`, `src/services/InventoryService.cpp`), and `InventoryController` (`include/controllers/InventoryController.h`, `src/controllers/InventoryController.cpp`) covering ingredients, low-stock alerts, stock adjustments/wastage, recipes, suppliers, purchase orders (`DRAFT`/`ORDERED -> RECEIVED`/`CANCELLED`), and deduction stage policy (`inventory_deduction_stage`).
- Added responsive `frontend/inventory/` management UI (`index.html`, `styles.css`, `app.js`), added `tests/unit/test_inventory.cpp`, and verified **39 / 39** `ctest` unit tests (`1.42s`) plus live MySQL 8 and concurrent order race E2E assertions.

## 2026-12-18 — Task 16: POS & Billing (Cashier Checkout, Invoices, HMAC Webhooks & Refunds)

- Added `Crypto::hmacSha256Hex` in `include/utils/Crypto.h` and `src/utils/Crypto.cpp`, and `AppConfig::paymentWebhookSecret` (`PAYMENT_WEBHOOK_SECRET`) in `include/config/AppConfig.h`, `src/config/AppConfig.cpp`, and `docker-compose.yml`.
- Added billing domain models (`InvoiceRecord`, `PaymentEventRecord`, `PaymentRecord`) in `include/models/Billing.h` and shared `dto::invoiceToJson` / `dto::paymentToJson` serializers in `include/dto/JsonSerializers.h` & `src/dto/JsonSerializers.cpp`.
- Added `IBillingRepository` and `MySqlBillingRepository` (`include/repositories/BillingRepository.h`, `src/repositories/BillingRepository.cpp`) with transactional `FOR UPDATE` locking, fixed/percentage discounts, currency-rounded tax calculation, invoice & order settlement (`PAID` / `COMPLETED`), idempotent `payment_events` tracking, refund workflow (`REFUNDED` / `VOID`), and audit logging.
- Added `BillingService` and `BillingController` exposing `GET /api/v1/billing/orders`, `POST/GET /api/v1/billing/orders/{orderId}/invoice`, `GET /api/v1/payments`, `POST /api/v1/payments/create`, `POST /api/v1/payments/verify`, `POST /api/v1/payments/webhook` (constant-time HMAC-SHA256 verification), `POST /api/v1/payments/{paymentId}/refund`, and `GET /api/v1/payments/{paymentId}`.
- Added responsive `frontend/cashier/` POS UI (`index.html`, `styles.css`, `app.js`), added `tests/unit/test_billing.cpp`, and verified **38 / 38** `ctest` unit tests plus live MySQL 8 E2E assertions.

## 2026-12-18 — Task 15: Waiter Dashboard (Service APIs, WebSocket Ready Alerts & Floor UI)

- Added shared `dto::tableToJson` and `dto::orderToJson` helpers in `include/dto/JsonSerializers.h` and `src/dto/JsonSerializers.cpp`.
- Added `WaiterService` (`include/services/WaiterService.h`, `src/services/WaiterService.cpp`) composing `TableService` and `OrderService` with per-table `activeOrderCount` / `readyOrderCount` summaries, ready-order filtering, `READY -> SERVED` transition delegation (`ORDER_SERVED`), and table status updates (`AVAILABLE` / `OCCUPIED` / `RESERVED` / `INACTIVE`).
- Added `WaiterController` (`/api/v1/waiter/dashboard`, `/tables`, `/tables/{tableId}/status`, `/orders`, `/orders/ready`, `/orders/{orderId}/serve`) and `WaiterWebSocketController` (`/ws/waiter`, `/api/v1/ws/waiter`) gated by `orders.read` & `tables.read` with real-time `ORDER_READY` / `ORDER_SERVED` broadcasts and `CONNECTED` / `SYNC_SNAPSHOT` state recovery.
- Added responsive `frontend/waiter/` dashboard UI (`index.html`, `styles.css`, `app.js`) hosted directly by Drogon document root (`./frontend`) with real API login, WebSocket auto-reconnect, live ready-order toast notifications, 1-click mark served, and table status switching.
- Added `tests/unit/test_waiter.cpp` and verified **37 / 37** `ctest` tests (`0.80s`) plus live MySQL 8 + WebSocket E2E tests (`exit code 0`).

## 2026-12-18 — Task 14: Kitchen Display System (KDS & Authenticated WebSockets)

- Added `KitchenTicketRecord`, `KitchenTicketItemRecord`, and `RealtimeOrderEvent` domain models in `include/models/Kitchen.h`.
- Added thread-safe `KitchenEventHub` (`include/services/KitchenEventHub.h`, `src/services/KitchenEventHub.cpp`) managing tenant-scoped WebSocket rooms under `std::mutex` and sending JSON payloads outside the lock, plus `TenantMiddleware::resolve(..., allowQueryToken)` for WebSocket `?token=` or `Authorization: Bearer` authentication.
- Added atomic `createKitchenTicketForOrder` and `syncKitchenTicketStatus` helpers in `OrderSqlHelper` so QR customer orders, Waiter/Cashier POS orders, and `/orders/{id}/status` transitions stay synchronized with `kitchen_tickets` and `kitchen_ticket_items`.
- Added `IKitchenRepository` / `MySqlKitchenRepository`, `KitchenService`, `KitchenController` (`GET /api/v1/kitchen/tickets`, `GET /api/v1/kitchen/orders`, `GET/POST/PATCH /api/v1/kitchen/tickets/{ticketId}*`), and `KitchenWebSocketController` (`/ws/kitchen`, `/api/v1/ws/kitchen`) with initial `CONNECTED` queue snapshot and `PING`/`SYNC` reconnection recovery.
- Fixed missing explicit `COMMIT` before returning in all 15 transactional write methods in `MySqlMenuRepository` to eliminate read-after-write races across pooled MySQL connections.
- Added `tests/unit/test_kitchen.cpp` and verified **36 / 36** `ctest` tests (`0.44s`) plus live MySQL 8 and RFC 6455 WebSocket E2E tests (`UNAUTHORIZED`/`FORBIDDEN` socket closure, isolated tenant rooms, `NEW_ORDER` -> `ORDER_PREPARING` -> `ORDER_READY`, disconnect/reconnect recovery, and MySQL KDS persistence).

## 2026-12-18 — Task 13: Order Management (Staff POS & Lifecycle State Machine)

- Added shared `OrderSqlHelper` (`include/repositories/OrderSqlHelper.h`, `src/repositories/OrderSqlHelper.cpp`) encapsulating integer-cents money conversion, server-side locked menu/variant/add-on pricing, immutable snapshot inserts (`order_items`, `order_item_addons`), hydrated order loading with `order_status_history`, and synchronous `COMMIT`.
- Added `IOrderRepository` / `MySqlOrderRepository` (`include/repositories/OrderRepository.h`, `src/repositories/OrderRepository.cpp`) and `isAllowedOrderTransition` (`PLACED -> ACCEPTED -> PREPARING -> READY -> SERVED -> COMPLETED`, `PLACED`/`ACCEPTED -> CANCELLED`) using `SELECT ... FOR UPDATE` row locking, tenant-scoped `idempotency_keys` (`staff:order:<restaurantId>`), and `audit_logs` (`ORDER_CREATED`, `ORDER_STATUS_UPDATED`, `ORDER_CANCELLED`).
- Added `OrderService` and `OrderController` exposing `GET /api/v1/orders` (`status`, `tableId` filters), `POST /api/v1/orders`, `GET /api/v1/orders/{orderId}`, `PATCH /api/v1/orders/{orderId}/status`, and `POST /api/v1/orders/{orderId}/cancel` with strict per-transition RBAC (`kitchen.update` for `ACCEPTED`/`PREPARING`/`READY`, `orders.serve` for `SERVED`, `orders.serve` or `billing.manage` for `COMPLETED`, `orders.cancel` for `CANCELLED`).
- Added `tests/unit/test_orders.cpp` and verified **34 / 34** `ctest` tests (`0.53s`) plus live MySQL 8 E2E checks across Owner, Chef, Waiter, Cashier, and cross-tenant actors (`201`, idempotency replay `201`, payload conflict `409`, per-transition RBAC `403`, skip/late-cancel `409`, cross-tenant `404`, and MySQL `orders` / `order_status_history` / `audit_logs`).

## 2026-12-18 — Task 12: Customer Ordering (Public QR)

- Added `OrderRecord`, `OrderItemRecord`, `OrderItemAddonSnapshot`, `OrderStatusHistoryRecord`, `PublicMenuPayload`, and order input structs in `include/models/Order.h`.
- Added `IPublicOrderRepository` / `MySqlPublicOrderRepository` enforcing server-side integer-cents pricing (`subtotal`, `taxAmount`, `totalAmount`) from active `menu_items`, `item_variants`, `add_ons`, and `restaurants.tax_rate_percent`, immutable price/name snapshots in `order_items` and `order_item_addons`, `order_status_history` initial `PLACED` row, tenant-scoped `idempotency_keys` (`Idempotency-Replayed` / `409 IDEMPOTENCY_CONFLICT`), and synchronous `COMMIT`.
- Added `PublicOrderService` and `PublicOrderController` exposing rate-limited `/api/v1/public/restaurants/{slug}/menu`, `/table-session`, `/orders`, and session-token-gated `/orders/{orderId}`.
- Added `tests/unit/test_public_orders.cpp` and verified **31 / 31** `ctest` tests (`0.43s`) plus live MySQL 8 E2E checks (public menu, QR session open, server-computed totals ignoring client prices, idempotency replay & conflict, `OUT_OF_STOCK` `409`, cross-tenant item rejection `400`, and session-scoped order tracking `200`/`404`).

## 2026-12-18 — Task 11: Tables, QR Codes & Dining Sessions

- Added `DiningTableRecord`, `DiningSessionRecord`, `TableQrInfo`, and `PublicQrLookupRecord` models in `include/models/Table.h`.
- Added `ITableRepository` / `MySqlTableRepository` with `SELECT ... FOR UPDATE` subscription `max_tables` enforcement (`FREE` = `10`), synchronous `COMMIT` before returning for immediate read-after-write visibility across pooled connections, `SHA-256` hashed QR and session tokens (`qr_token_hash`, `session_token_hash`), active-session deletion guards (`409 TABLE_IN_USE`), and `audit_logs` (`TABLE_*`, `DINING_SESSION_*`).
- Added `TableService` and `TableController` exposing `/api/v1/tables*`, `/api/v1/tables/{tableId}/qr-code*`, `/api/v1/tables/{tableId}/sessions`, `/api/v1/sessions/{sessionId}/close` protected by `RbacGuard` (`tables.read` / `tables.manage`), plus rate-limited public `GET /api/v1/public/qr/validate`.
- Added `tests/unit/test_tables.cpp` and verified **30 / 30** `ctest` tests (`0.43s`) plus live MySQL 8 E2E checks (RBAC enforcement, FREE 10-table limit, QR generation/rotation/revocation & immediate public invalidation, dining session open/close table state transitions, cross-tenant `404`, and MySQL `audit_logs`).

## 2026-12-18 — Task 10: Menu Management (Categories, Items, Variants & Add-ons)

- Added `Menu` domain structs (`MenuCategoryRecord`, `MenuItemRecord`, `ItemVariantRecord`, `AddOnRecord`, and create/update inputs) in `include/models/Menu.h`.
- Added `MenuValidator` enforcing decimal `DECIMAL(12,2)` integer-cents formatting (allowing signed `priceDelta` on variants and non-negative `price` on items/add-ons), dietary labels (`VEG`, `NON_VEG`, `VEGAN`, `EGG`, `OTHER`), availability (`AVAILABLE`, `UNAVAILABLE`, `OUT_OF_STOCK`), UTF-8/control-character bounds, and XSS/protocol-relative image URL rejection.
- Added `IMenuRepository` / `MySqlMenuRepository` with transactional `FOR UPDATE` subscription `max_menu_items` checks (`FREE` = `50`), batch variant & add-on hydration (`item_variants`, `add_ons`, `item_addons`), foreign-key conflict detection (`409 MENU_RESOURCE_IN_USE`), tenant-scoped category/item isolation, and `audit_logs` tracking (`MENU_*`).
- Added `MenuService` and `MenuController` exposing `/api/v1/menu`, `/api/v1/menu/categories*`, `/api/v1/menu/items*`, `/api/v1/menu/items/{itemId}/availability`, `/api/v1/menu/items/{itemId}/variants*`, `/api/v1/menu/addons*`, and `/api/v1/menu/items/{itemId}/addons/{addonId}` protected by `RbacGuard` (`menu.read` / `menu.manage`).
- Added `tests/unit/test_menu.cpp` and verified **29 / 29** `ctest` tests (`0.42s`) plus live MySQL 8 E2E checks (waiter RBAC, duplicate category `409`, item/variant/add-on linking, `OUT_OF_STOCK` toggle, in-use category delete `409`, cross-tenant `404` blocks, and MySQL `audit_logs`).

## 2026-12-18 — Task 9: Employee Management & Staff Invitations

- Added `EmployeeRecord` and `InviteEmployeeInput` models in `include/models/Employee.h`.
- Added `IEmployeeRepository` / `MySqlEmployeeRepository` with row-level `SELECT ... FOR UPDATE` subscription `max_employees` enforcement, active member counting, invite token issuance/acceptance (`sha256` hashed tokens), role assignment/status updates, refresh-token revocation on suspension, last-active-`OWNER` and Manager-vs-Owner protection, soft removal (`REMOVED`), and structured `audit_logs` records (`EMPLOYEE_INVITED`, `EMPLOYEE_INVITE_ACCEPTED`, `EMPLOYEE_ROLE_UPDATED`, `EMPLOYEE_STATUS_UPDATED`, `EMPLOYEE_REMOVED`).
- Added `EmployeeService`, `EmailSender::sendEmployeeInviteEmail`, and `EmployeeController` exposing `/api/v1/employees/invite`, `/api/v1/employees`, `/api/v1/employees/accept-invite`, `/api/v1/employees/{memberId}`, `/api/v1/employees/{memberId}/role`, and `/api/v1/employees/{memberId}/status` protected by `RbacGuard`.
- Added `tests/unit/test_employee.cpp` and verified **27 / 27** `ctest` tests (`0.44s`) plus live MySQL 8 E2E checks (4 additions, FREE plan 6th-employee `403`, waiter denial `403`, cross-tenant isolation `404`, role promotion, suspension revoking access, soft delete, and MySQL `audit_logs`).

## 2026-12-18 — Task 8: Restaurant Profile & Settings Management
- Decision: Added `RestaurantValidator`, `IRestaurantRepository`/`MySqlRestaurantRepository`, `RestaurantService`, and `PATCH /api/v1/restaurants/{current|id}` + `GET/PUT/PATCH /api/v1/restaurants/{current|id}/settings` guarded by `restaurant.settings.manage`.
- Reason: Enables Restaurant Owners to configure business profile, tax rate (`DECIMAL(5,2)` string validation), currency, business hours JSON, and operational key-value settings safely with full audit logs.
- Affected files: `include/models/Restaurant.h`, `include/validators/RestaurantValidator.h`, `src/validators/RestaurantValidator.cpp`, `include/repositories/RestaurantRepository.h`, `src/repositories/RestaurantRepository.cpp`, `include/services/RestaurantService.h`, `src/services/RestaurantService.cpp`, `include/controllers/RestaurantController.h`, `src/controllers/RestaurantController.cpp`, `src/main.cpp`, `CMakeLists.txt`, `tests/unit/test_tenant_isolation.cpp`, `tests/unit/test_restaurant.cpp`.
- Migration / compatibility notes: Uses existing `restaurants` and `restaurant_settings` columns from migration `001`.

## 2026-12-18 — Task 7: RBAC Guards & Platform Super Admin Separation
- Decision: Added `RbacGuard` (`requirePermission`, `requireAnyPermission`, `requireRole`) backed by `TenantContext.permissions`, plus isolated `PlatformAuthMiddleware` and `IPlatformRoleRepository` checking `platform_roles` (`SUPER_ADMIN`) separately from restaurant roles.
- Reason: Ensures least-privilege enforcement across all restaurant staff roles while preventing normal Restaurant Owners from accessing `/api/v1/platform/*` APIs.
- Affected files: `include/middleware/Rbac.h`, `src/middleware/Rbac.cpp`, `include/middleware/PlatformAuthMiddleware.h`, `src/middleware/PlatformAuthMiddleware.cpp`, `include/repositories/PlatformRoleRepository.h`, `src/repositories/PlatformRoleRepository.cpp`, `include/controllers/RbacController.h`, `src/controllers/RbacController.cpp`, `src/main.cpp`, `CMakeLists.txt`, `tests/unit/test_rbac.cpp`.
- Migration / compatibility notes: Uses existing `roles`, `permissions`, `role_permissions`, and `platform_roles` tables seeded in `005_seed_baseline.sql`.

## 2026-12-18 — Task 6: Tenant Isolation Middleware & Trusted TenantContext
- Decision: Added `TenantContext`, `ITenantRepository`/`MySqlTenantRepository`, `TenantMiddleware`, and `RestaurantController` (`/api/v1/restaurants/current` and `/api/v1/restaurants/{restaurantId}`) so every tenant-scoped query requires a server-resolved `TenantContext` and rejects URL/header/body `restaurantId` tampering.
- Reason: Prevents horizontal cross-tenant privilege escalation and enforces active user, membership, and restaurant checks before controller/repository execution.
- Affected files: `include/middleware/TenantContext.h`, `include/middleware/TenantMiddleware.h`, `src/middleware/TenantMiddleware.cpp`, `include/repositories/TenantRepository.h`, `src/repositories/TenantRepository.cpp`, `include/controllers/RestaurantController.h`, `src/controllers/RestaurantController.cpp`, `src/main.cpp`, `CMakeLists.txt`, `tests/unit/test_tenant_isolation.cpp`.
- Migration / compatibility notes: Loads `role_permissions` into `TenantContext.permissions` for RBAC enforcement in Task 7.

## 2026-12-18 — Task 5: Atomic Owner & Free-Plan Tenant Provisioning
- Decision: Upgraded `POST /api/v1/auth/register` to provision `users`, `restaurants`, `restaurant_members` (`OWNER`), `subscriptions` (`FREE`), `email_verification_tokens`, and `audit_logs` inside one ACID MySQL transaction, and exposed `GET /api/v1/restaurants` for workspace lookup.
- Reason: Guarantees zero partial tenant records on any failure while automatically disambiguating default restaurant slugs and rejecting explicit duplicate slugs/emails safely.
- Affected files: `include/models/Restaurant.h`, `include/validators/AuthValidator.h`, `src/validators/AuthValidator.cpp`, `include/repositories/AuthRepository.h`, `src/repositories/AuthRepository.cpp`, `include/services/AuthService.h`, `src/services/AuthService.cpp`, `include/controllers/AuthController.h`, `src/controllers/AuthController.cpp`, `tests/unit/test_auth.cpp`.
- Migration / compatibility notes: Requires `FREE` plan seeded in `plans` (provided by migration `005_seed_baseline.sql`).

## 2026-12-18 — Task 4: Authentication, Argon2id, JWT & Refresh Token Rotation
- Decision: Implemented Argon2id password hashing (`libargon2`), OpenSSL HS256 JWT access tokens (`JwtService`), SHA-256 hashed verification/reset/refresh tokens, atomic refresh-token rotation with replay-reuse revocation, and thread-safe sliding-window rate limiting on `/api/v1/auth/*`.
- Reason: Meets security requirements (`docs/SECURITY.md`) without exposing plaintext tokens/passwords in DB or logs, while keeping dependencies minimal (OpenSSL + libargon2).
- Affected files: `include/{config,controllers,middleware,models,repositories,services,utils,validators}/*`, `src/*`, `tests/unit/test_auth.cpp`, `CMakeLists.txt`, `docker/Dockerfile`, `docker-compose.yml`, `.env.example`.
- Migration / compatibility notes: Requires `JWT_ACCESS_SECRET` and `JWT_REFRESH_SECRET` (>= 32 chars; non-default required when `APP_ENV=production`).

## 2026-12-18 — Task 3: Drogon MySQL Client Pool & Health Readiness
- Decision: Configured Drogon's MySQL client pool via `drogon::orm::MysqlConfig` (`app.addDbClient`) and introduced `IDatabaseHealthProbe` / `DrogonDatabase` for non-blocking `SELECT 1` readiness checks and transactional repository entry points.
- Reason: Decouples `HealthController` from live DB sockets in unit tests while making `GET /api/v1/health` reflect real MySQL pool availability (`200` vs `503`) without leaking internal DB errors.
- Affected files: `include/repositories/Database.h`, `src/repositories/Database.cpp`, `include/controllers/HealthController.h`, `src/controllers/HealthController.cpp`, `include/config/AppConfig.h`, `src/config/AppConfig.cpp`, `src/main.cpp`, `CMakeLists.txt`, `.env.example`, `docker-compose.yml`, `tests/unit/test_foundation.cpp`.
- Migration / compatibility notes: Requires `DB_POOL_SIZE` (default `10`) and `DB_TIMEOUT_SECONDS` (default `5`).

## 2026-12-18 — Task 2: MySQL 8 InnoDB Schema Migrations & Baseline Seed
- Decision: Organized schema into 5 idempotent versioned migrations (`001`–`005`) enforcing composite `(restaurant_id, entity_id)` foreign keys, `DECIMAL` monetary/stock precision, `CHECK (current_quantity >= 0)`, UTC timestamps, and `mysql:8.0` Compose service on host port `3307` (`3306` internal).
- Reason: Database-level composite FKs prevent cross-tenant references even under application bugs, and host port `3307` avoids conflicts with local MySQL services on `3306`.
- Affected files: `migrations/001_identity_tenants_plans.sql` through `005_seed_baseline.sql`, `scripts/migrate.sh`, `docker-compose.yml`, `.env.example`, `README.md`, `TASK_STATUS.md`.
- Migration / compatibility notes: Fresh containers auto-apply `migrations/` via `/docker-entrypoint-initdb.d`; existing DBs can run `scripts/migrate.sh`.

## 2026-12-18 — Task 1: Project Foundation & Dockerized C++20/Drogon Runtime
- Decision: Implemented the C++20/Drogon/CMake backend foundation (`AppConfig`, thread-safe `Logger`, `HealthController`, centralized 404/exception handling) with a multi-stage Docker build on `drogonframework/drogon:latest` and GoogleTest unit testing.
- Reason: Native Windows hosts lack CMake/Drogon/MySQL dev headers; Docker provides a reproducible Linux C++20 + Drogon + MySQL 8 development and verification runtime.
- Affected files: `CMakeLists.txt`, `.env.example`, `docker/Dockerfile`, `docker-compose.yml`, `include/`, `src/`, `tests/unit/test_foundation.cpp`, `README.md`, `TASK_STATUS.md`, `docs/IMPLEMENTATION_ROADMAP.md`.
- Migration / compatibility notes: Database connection and SQL migrations will be added in Tasks 2 and 3.
