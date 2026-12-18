# Task Status

Tracks incremental, dependency-aware implementation using the Ralph Loop workflow.

## Dependency-Aware Execution Plan (24 Tasks)

### Phase 1 — Foundation
- [x] **Task 1: Project Foundation** *(COMPLETED 2026-12-18)* — C++20, CMake, Drogon integration, initial folder structure, configuration handling, `.env.example`, `GET /api/v1/health`, logging, Docker build & run guide.
- [x] **Task 2: Database Design & Migrations** *(COMPLETED 2026-12-18)* — MySQL 8 InnoDB schema migrations (`001`–`005`, 39 tables) with composite `(restaurant_id, id)` tenant foreign keys, `DECIMAL` monetary/stock types, UTC timestamps, `FREE`/`PRO` plan + RBAC permission seeds, and MySQL 8 Docker Compose service.
- [x] **Task 3: Database Connection & Health Readiness** *(COMPLETED 2026-12-18)* — Drogon `MysqlConfig` client pool (`addDbClient`), `IDatabaseHealthProbe` / `DrogonDatabase` repository abstraction, async `SELECT 1` DB readiness in `GET /api/v1/health` (`200 OK` vs `503 Service Unavailable`), and 8/8 GoogleTest unit tests.

### Phase 2 — Authentication & Tenant Security
- [x] **Task 4: Registration, Email Verification & Login** *(COMPLETED 2026-12-18)* — Argon2id (`libargon2`) password hashing, OpenSSL CSPRNG + SHA-256 hashed verification/reset/refresh tokens, HS256 JWT access tokens, refresh token rotation with replay revocation, per-IP sliding-window rate limiter, `/api/v1/auth/*` endpoints, 15/15 unit tests, and live MySQL 8 E2E suite.
- [x] **Task 5: Automatic Tenant Provisioning** *(COMPLETED 2026-12-18)* — Atomic single-transaction owner signup creating `users`, `restaurants` (with unique slug auto-disambiguation), `restaurant_members` (`OWNER`), `subscriptions` (`FREE`), `email_verification_tokens`, and `audit_logs`; workspace lookup via `GET /api/v1/restaurants`; rollback-on-failure unit & live MySQL E2E verified (19/19 unit tests).
- [x] **Task 6: Tenant Isolation Middleware** *(COMPLETED 2026-12-18)* — Server-resolved `TenantContext` (`ITenantRepository` / `MySqlTenantRepository` + `TenantMiddleware`), blocking cross-tenant URL/header/body tampering (`403`), suspended memberships/tenants (`403`), and multi-workspace ambiguity (`400`), exposed via `GET /api/v1/restaurants/current` and `GET /api/v1/restaurants/{restaurantId}` (22/22 unit tests + live E2E).
- [x] **Task 7: Roles & Permissions (RBAC)** *(COMPLETED 2026-12-18)* — Canonical RBAC permission constants + `RbacGuard` (`requirePermission`, `requireAnyPermission`, `requireRole`), isolated `PlatformAuthMiddleware` (`platform_roles` table) + `IPlatformRoleRepository`, `RbacController` (`/api/v1/rbac/roles`, `/api/v1/rbac/me`, `/api/v1/platform/metrics`), 24/24 unit tests, and live MySQL 8 E2E checks.

### Phase 3 — Restaurant Management
- [x] **Task 8: Restaurant Settings & Profile** *(COMPLETED 2026-12-18)* — `RestaurantValidator`, tenant-scoped `IRestaurantRepository` / `MySqlRestaurantRepository`, `RestaurantService`, `PATCH /api/v1/restaurants/{current|id}` (name, slug, type, address, phone, email, logoUrl, timezone, currency, decimal taxRatePercent, businessHours JSON), `GET/PUT/PATCH /api/v1/restaurants/{current|id}/settings`, audit logging, 26/26 unit tests, and live MySQL 8 E2E checks.
- [x] **Task 9: Employee Management** *(COMPLETED 2026-12-18)* — `EmployeeRecord` / `InviteEmployeeInput`, `IEmployeeRepository` / `MySqlEmployeeRepository` (transactional `FOR UPDATE` plan `max_employees` check, role escalation & last-active-OWNER protection, refresh-token revocation on suspension, soft removal, and `audit_logs`), `EmployeeService`, `EmailSender::sendEmployeeInviteEmail`, `EmployeeController` (`/api/v1/employees/invite`, `/employees`, `/employees/accept-invite`, `/employees/{memberId}`, `/role`, `/status`), 27/27 unit tests, and live MySQL 8 E2E checks.
- [x] **Task 10: Menu Management** *(COMPLETED 2026-12-18)* — `Menu` domain models, `MenuValidator` (decimal money arithmetic, UTF-8/XSS image guards, `VEG`/`NON_VEG`/`VEGAN`/`EGG`/`OTHER` & `AVAILABLE`/`UNAVAILABLE`/`OUT_OF_STOCK`), `IMenuRepository` / `MySqlMenuRepository` (transactional `FOR UPDATE` plan `max_menu_items` limit, batch hydrated variants & add-ons, composite-FK category/item isolation, and `audit_logs`), `MenuService`, `MenuController` (`/api/v1/menu`, `/menu/categories*`, `/menu/items*`, `/variants*`, `/addons*`), 29/29 unit tests, and live MySQL 8 E2E checks.
- [x] **Task 11: Tables & QR Codes** *(COMPLETED 2026-12-18)* — `Table` / `DiningSession` / `PublicQrLookupRecord` models, `ITableRepository` / `MySqlTableRepository` (transactional `FOR UPDATE` plan `max_tables=10` limit, synchronous `COMMIT`, `SHA-256` hashed opaque QR/session tokens, `ON DELETE RESTRICT` session guard, and `audit_logs`), `TableService`, `TableController` (`/api/v1/tables*`, `/tables/{id}/qr-code*`, `/tables/{id}/sessions`, `/sessions/{id}/close`, `/api/v1/public/qr/validate`), 30/30 unit tests, and live MySQL 8 E2E checks.

### Phase 4 — Operations
- [x] **Task 12: Customer Ordering (Public QR)** *(COMPLETED 2026-12-18)* — `Order` / `PublicMenuPayload` models, `IPublicOrderRepository` / `MySqlPublicOrderRepository` (transactional server-side integer-cents pricing, immutable `order_items` + `order_item_addons` + `order_status_history` snapshots, tenant-scoped `idempotency_keys` replay/conflict detection, `OUT_OF_STOCK`/`UNAVAILABLE` rejection, synchronous `COMMIT`, `audit_logs`), `PublicOrderService`, `PublicOrderController` (`/api/v1/public/restaurants/{slug}/menu`, `/table-session`, `/orders`, `/orders/{orderId}`), 31/31 unit tests, and live MySQL 8 E2E checks.
- [x] **Task 13: Order Management** *(COMPLETED 2026-12-18)* — `OrderSqlHelper` (shared integer-cents pricing, snapshots, hydration, synchronous `COMMIT`), `IOrderRepository` / `MySqlOrderRepository` (staff POS order creation with `WAITER_POS`/`CASHIER_POS`, `FOR UPDATE` transition locking, `order_status_history`, `audit_logs`, tenant-scoped `idempotency_keys`), `isAllowedOrderTransition` state machine (`PLACED -> ACCEPTED -> PREPARING -> READY -> SERVED -> COMPLETED`, `PLACED`/`ACCEPTED -> CANCELLED`), `OrderService` (per-transition RBAC permissions), `OrderController` (`GET /api/v1/orders`, `POST /api/v1/orders`, `GET /api/v1/orders/{orderId}`, `PATCH /api/v1/orders/{orderId}/status`, `POST /api/v1/orders/{orderId}/cancel`), 34/34 unit tests, and live MySQL 8 E2E checks.
- [x] **Task 14: Kitchen Display System (KDS)** *(COMPLETED 2026-12-18)* — `Kitchen` domain models (`KitchenTicketRecord`, `KitchenTicketItemRecord`, `RealtimeOrderEvent`), thread-safe `KitchenEventHub` (tenant-scoped WebSocket rooms, lock-free socket writes, `PING`/`PONG` & `SYNC` recovery), `OrderSqlHelper` ticket creation/sync across QR + staff orders, `IKitchenRepository` / `MySqlKitchenRepository` (`FOR UPDATE` ticket+order locking), `KitchenService`, `KitchenController` (`GET /api/v1/kitchen/tickets`, `GET /api/v1/kitchen/orders`, `GET/POST/PATCH /api/v1/kitchen/tickets/{ticketId}*`), `KitchenWebSocketController` (`/ws/kitchen` & `/api/v1/ws/kitchen`), `MenuRepository` synchronous `COMMIT` fix, 36/36 unit tests, and live MySQL 8 + WebSocket E2E checks.
- [x] **Task 15: Waiter Dashboard** *(COMPLETED 2026-12-18)* — `dto/JsonSerializers`, `WaiterService` (composing `TableService` & `OrderService` with per-table active/ready order summaries), `WaiterController` (`GET /api/v1/waiter/dashboard`, `/tables`, `PATCH /tables/{id}/status`, `GET /orders`, `/orders/ready`, `POST /orders/{id}/serve`), `WaiterWebSocketController` (`/ws/waiter` & `/api/v1/ws/waiter` with ready-order push + reconnect `SYNC` recovery), responsive `frontend/waiter/` SaaS UI hosted via Drogon document root, 37/37 unit tests, and live MySQL 8 + WebSocket E2E checks.
- [ ] **Task 16: POS & Billing** *(NEXT — Depends on: Task 13, Task 15)* — Cashier checkout, invoice generation, tax/discount calculation, cash/card/UPI payment records, refund & webhook verification hooks, Cashier UI.

### Phase 5 — Business Management
- [ ] **Task 17: Inventory Management** *(Depends on: Task 13)* — Ingredients, suppliers, purchase orders, recipes, transactional conditional stock deduction, low-stock alerts.
- [ ] **Task 18: Reports & Analytics** *(Depends on: Task 16, Task 17)* — Tenant-isolated daily/weekly/monthly sales, top items, category sales, payment & inventory reports.
- [ ] **Task 19: Subscription Management** *(Depends on: Task 8, Task 10, Task 11)* — Free & paid plan entitlements, usage tracking, upgrades, renewals, expiry enforcement.
- [ ] **Task 20: Super Admin Dashboard** *(Depends on: Task 18, Task 19)* — Separate platform-level authorization, tenant listing, suspension/reactivation, platform metrics, Super Admin UI.

### Phase 6 — Final Application
- [ ] **Task 21: Frontend Integration & Polish** *(Depends
 on: Task 14–20)* — Full responsive SaaS UI polish across Customer, Owner, Kitchen, Waiter, Cashier, and Super Admin surfaces.
- [ ] **Task 22: Testing & Security Audit** *(Depends on: Task 21)* — Full GoogleTest unit, integration, security, and concurrency suites; CodeRabbit / static analysis audit.
- [ ] **Task 23: Deployment** *(Depends on: Task 22)* — Production Dockerfile, Nginx reverse proxy with HTTPS/TLS & WebSocket upgrade, backup/restore verification.
- [ ] **Task 24: Final Documentation** *(Depends on: Task 23)* — Finalize README, API docs, CN/OS/OOP/DBMS architecture notes, changelog, and end-to-end acceptance walkthrough.

---

## Current Task Log

- **Last Completed Task:** Task 15 — Waiter Dashboard (2026-12-18)
  - Build: Clean C++20 Docker build (`g++ 11.4.0 -std=c++20`, 65 build targets, 0 errors).
  - Unit Tests: `ctest` passed **37 / 37** tests (`0.80 sec`), including `WaiterDashboardTest.SummarizesTablesTracksReadyOrdersServesAndIsolatesTenants`.
  - Live E2E Tests: Verified static hosting (`/waiter/index.html`, `styles.css`, `app.js` returning `200`), `/ws/waiter` & `/api/v1/ws/waiter` RBAC (`403` Chef rejection) + isolated tenant rooms, real-time `NEW_ORDER` -> `ORDER_PREPARING` -> `ORDER_READY` -> `ORDER_SERVED` push, `GET /waiter/dashboard` & `/waiter/orders/ready`, Cashier `403` & cross-tenant `404` checks, `POST /waiter/orders/{id}/serve`, `PATCH /waiter/tables/{id}/status` (`OCCUPIED` / `AVAILABLE`), `SYNC_SNAPSHOT` recovery, and MySQL `orders` / `restaurant_tables` / `order_status_history` state.
- **Next Task:** Task 16 — POS & Billing (awaiting user approval)
