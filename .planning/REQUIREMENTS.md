# Requirements: Multi-Restaurant SaaS Management & Kitchen Automation Platform

**Defined:** 2026-12-18
**Core Value:** Strict multi-tenant isolation, atomic owner onboarding with Free-plan provisioning, and reliable end-to-end restaurant operations in C++20 + Drogon + MySQL 8.

## v1 Requirements (Milestone 1)

### Foundation & Infrastructure

- [ ] **FOUND-01**: Project repository uses layered backend (`backend/src/{controllers,middleware,services,repositories,models,validators,utils,config}`, `include/`, `migrations/`, `tests/`, `CMakeLists.txt`) and multi-app static frontend (`frontend/{customer,owner,kitchen,waiter,cashier,shared}`).
- [ ] **FOUND-02**: Docker Compose development environment runs Linux C++20 + Drogon + CMake + GoogleTest backend alongside MySQL 8 (InnoDB) database with `.env.example` configuration loading.
- [ ] **FOUND-03**: Centralized error handling, structured logging (masking secrets/passwords/tokens), and `GET /api/v1/health` endpoint verify application and database connectivity.
- [ ] **FOUND-04**: Versioned MySQL 8 InnoDB migrations establish core schema with composite tenant foreign keys, unique constraints, and indexes.

### Authentication

- [ ] **AUTH-01**: User registration validates inputs, enforces unique email, rate-limits attempts, and hashes passwords with Argon2id (never storing plaintext).
- [ ] **AUTH-02**: Email verification issues single-use, expiring hashed tokens (`POST /api/v1/auth/verify-email`) and triggers onboarding/verification email delivery reliably after commit.
- [ ] **AUTH-03**: Login (`POST /api/v1/auth/login`) issues short-lived JWT access tokens and rotating refresh tokens (`POST /api/v1/auth/refresh`) stored as hashes in `refresh_tokens`.
- [ ] **AUTH-04**: Logout (`POST /api/v1/auth/logout`) revokes refresh tokens; password reset (`forgot-password` / `reset-password`) uses single-use hashed tokens and revokes active refresh tokens.
- [ ] **AUTH-05**: `GET /api/v1/auth/me` returns authenticated user profile and active restaurant memberships.

### Atomic Tenant Provisioning

- [ ] **PROV-01**: Owner registration creates `users`, `restaurants`, `restaurant_members` (Owner role), `subscriptions` (configured Free plan), and `email_verification_tokens` inside a single ACID database transaction.
- [ ] **PROV-02**: Database failure during onboarding rolls back all writes so no partial user/restaurant/subscription exists; duplicate/retry submissions are safe.
- [ ] **PROV-03**: `plans` and `subscriptions` store plan limits (`max_employees`, `max_tables`, `features_json`) and backend enforces active plan entitlements.

### Tenant Isolation & RBAC

- [ ] **TENANT-01**: Authentication middleware validates JWT signature, expiry, and token type, then loads active membership from `restaurant_members` to construct a trusted `TenantContext`.
- [ ] **TENANT-02**: Backend never trusts client-supplied `restaurant_id`, role, or owner flag in URL/headers/body as authorization; inaccessible cross-tenant resources return 403/404 consistently.
- [ ] **TENANT-03**: Every tenant-owned repository query requires `TenantContext` and filters by `restaurant_id`.
- [ ] **TENANT-04**: Backend enforces RBAC for all 7 restaurant roles (`Owner`, `Manager`, `Waiter`, `Chef`, `Cashier`, `Inventory Manager`, `Customer` public scope) and blocks suspended memberships.
- [ ] **TENANT-05**: `Platform Super Admin` is stored in `platform_roles`, separated from restaurant roles, and cannot be accessed by restaurant Owners.

### Restaurant Workspace & Employees

- [ ] **STAFF-01**: Owners can read/update restaurant profile (`name`, unique `slug`, `restaurant_type`, `address`, `phone`, `logo_url`, `timezone`, `status`) and key-value `restaurant_settings`.
- [ ] **STAFF-02**: Owners/authorized Managers can invite employees, list members, assign/change roles, activate/deactivate membership status, and delete/remove members subject to plan `max_employees` limit.
- [ ] **STAFF-03**: Employee lifecycle and role changes record entries in `audit_logs`.

### Menu, Tables & QR Codes

- [ ] **MENU-01**: Authorized staff can CRUD `menu_categories` (name, display_order, is_active) scoped to their restaurant.
- [ ] **MENU-02**: Authorized staff can CRUD `menu_items` (description, price, image_url, dietary_label, availability_status) plus `item_variants` and `add_ons` / `item_addons`.
- [ ] **TABLE-01**: Authorized staff can CRUD `restaurant_tables` (name, capacity, status) subject to plan `max_tables` limit.
- [ ] **TABLE-02**: System generates cryptographically random / unguessable QR tokens (`qr_token_hash`), supports token rotation/revocation, and manages `dining_sessions` open/close lifecycle.
- [ ] **TABLE-03**: QR and dining session tokens never grant employee privileges and validate restaurant + table + session association.

### Customer Ordering

- [ ] **ORDER-01**: Public endpoints (`GET /public/restaurants/:slug/menu`, `POST /public/restaurants/:slug/table-session`) validate active restaurant status, menu availability, and valid table/session token under rate limits without leaking employee/private data.
- [ ] **ORDER-02**: Public order creation (`POST /public/restaurants/:slug/orders`) validates items/variants/addons, computes subtotal/tax/discount/total strictly on the server, preserves `item_name_snapshot` and `unit_price_snapshot` (plus addon snapshots), and supports `idempotency_keys`.
- [ ] **ORDER-03**: Orders follow enforced server-side lifecycle (`PENDING → ACCEPTED → PREPARING → READY → SERVED → COMPLETED` plus cancellation/failure states) with every transition recorded in `order_status_history`.

### Real-time Kitchen Display System (KDS)

- [ ] **KDS-01**: Valid orders atomically create `kitchen_tickets` and `kitchen_ticket_items` scoped to `restaurant_id`.
- [ ] **KDS-02**: Authenticated WebSocket connections authorize restaurant membership and bind to tenant-scoped rooms; events (`NEW_ORDER`, `ORDER_ACCEPTED`, `ORDER_PREPARING`, `ORDER_READY`, `ORDER_SERVED`, `ORDER_CANCELLED`) never broadcast across tenants.
- [ ] **KDS-03**: Chefs/staff can view tickets and trigger accept/start/ready transitions (`GET /kitchen/tickets`, `POST .../start`, `POST .../ready`, `PATCH .../status`); DB state commits before publishing WebSocket events, and client reconnect reloads authoritative DB state.
- [ ] **KDS-04**: Kitchen UI (`frontend/kitchen/`) displays readable live tickets, quick status controls, and loading/empty/error/success states.

### POS & Billing

- [ ] **POS-01**: Waiters and Cashiers can create/manage orders (`POST /orders`, `GET /orders`, `PATCH /orders/:orderId/status`, `POST /orders/:orderId/cancel`) via tablet-friendly Waiter/Cashier UIs.
- [ ] **POS-02**: Cashiers can generate persisted invoices (`POST /billing/orders/:orderId/invoice`, `GET /billing/orders/:orderId/invoice`) derived strictly from persisted order data.
- [ ] **POS-03**: Cashiers can record cash payment settlement and close bills (`payments` table), preventing duplicate settlement or invalid payment amounts.

### Inventory & Recipes

- [ ] **INV-01**: Inventory Managers/Owners can CRUD `ingredients` (unit, current_quantity, low_stock_threshold, is_active) and `suppliers` / `purchase_orders`.
- [ ] **INV-02**: Authorized staff can map `recipes` (`menu_item_id` → `ingredient_id` + `quantity_required`) and record stock-in/out, wastage, and adjustments in `inventory_transactions`.
- [ ] **INV-03**: Stock deductions execute conditional atomic SQL updates (`WHERE restaurant_id = ? AND ingredient_id = ? AND current_quantity >= ?`) inside transactions so concurrent operations cannot produce invalid negative stock.
- [ ] **INV-04**: `GET /api/v1/inventory/low-stock` accurately flags ingredients at or below threshold per restaurant.

### Reports & Platform Admin

- [ ] **REP-01**: Tenant-isolated reporting endpoints serve daily/monthly sales (`GET /reports/sales/daily`, `/monthly`), top items (`/top-items`), order summaries (`/orders`), and inventory reports (`/inventory`).
- [ ] **PLAT-01**: Super Admin endpoints (`/platform/restaurants`, `/platform/restaurants/:id/status`, `/platform/metrics`, `/platform/plans`, `/platform/audit-logs`) allow tenant listing, tenant suspension/activation, plan management, metrics, and audit log inspection.

### Hardening, Security & Deployment

- [ ] **OPS-01**: Frontend surfaces (`customer`, `owner`, `kitchen`, `waiter`, `cashier`, `shared`) implement input validation, disabled submit while processing, loading/empty/success/error states, and responsive desktop/tablet layouts.
- [ ] **OPS-02**: Automated GoogleTest unit, service, repository, RBAC, concurrency, and cross-tenant isolation test suites cover all items in `docs/TESTING_CHECKLIST.md`.
- [ ] **OPS-03**: Production deployment artifacts (Release Dockerfile, Nginx reverse proxy with HTTPS/TLS & WebSocket upgrade, restricted CORS, rate limits, backup/restore script & verification) pass `docs/DEPLOYMENT.md` and `docs/SECURITY.md` checklists.

## Future Requirements (Deferred — Milestone 2+)

- **PAY-F01**: Online payment gateway integration (e.g., Razorpay) with server-created orders, signature verification, webhooks, idempotency, and refunds.
- **BILL-F01**: Paid SaaS subscription billing, trials, upgrades/downgrades, and automated renewals.
- **BRANCH-F01**: Multi-branch restaurant organizations.
- **KDS-F01**: Station-specific kitchen routing (hot, cold, bakery, beverage) and prep timers.
- **COMM-F01**: Extended email/in-app/push notification center, takeaway/delivery workflows, and customer loyalty/coupons.
- **SCALE-F01**: Horizontal multi-instance scaling with Redis Pub/Sub and background worker queues.

## Traceability

| Requirement | Phase | Status |
|-------------|-------|--------|
| FOUND-01, FOUND-02, FOUND-03, FOUND-04 | Phase 0: Foundation | Pending |
| AUTH-01, AUTH-02, AUTH-03, AUTH-04, AUTH-05 | Phase 1: Authentication | Pending |
| PROV-01, PROV-02, PROV-03 | Phase 2: Automatic Tenant Provisioning | Pending |
| TENANT-01, TENANT-02, TENANT-03, TENANT-04, TENANT-05 | Phase 3: Tenant Security & RBAC | Pending |
| STAFF-01, STAFF-02, STAFF-03 | Phase 4: Restaurant & Employees | Pending |
| MENU-01, MENU-02, TABLE-01, TABLE-02, TABLE-03 | Phase 5: Menu, Tables & QR | Pending |
| ORDER-01, ORDER-02, ORDER-03 | Phase 6: Customer Ordering | Pending |
| KDS-01, KDS-02, KDS-03, KDS-04 | Phase 7: Kitchen Display System | Pending |
| POS-01, POS-02, POS-03 | Phase 8: POS & Billing | Pending |
| INV-01, INV-02, INV-03, INV-04 | Phase 9: Inventory | Pending |
| REP-01, PLAT-01 | Phase 10: Reports & Platform Admin | Pending |
| OPS-01, OPS-02, OPS-03 | Phase 11: Hardening & Deployment | Pending |

**Coverage:**
- v1 requirements: 36 total
- Mapped to phases: 36 (100% coverage)
- Unmapped: 0

---
*Requirements defined: 2026-12-18*
*Last updated: 2026-12-18 after initial definition*
