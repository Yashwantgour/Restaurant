
# Multi-Restaurant SaaS Management & Kitchen Automation Platform

A multi-tenant restaurant SaaS platform built in **C++20 + Drogon** with **MySQL 8 (InnoDB)**, **REST APIs**, **authenticated WebSockets**, and **HTML5/CSS3/JavaScript** role-based dashboards.

## Current Status

- **Completed:**
  - Task 1 — Project Foundation (`C++20`, `CMake`, `Drogon`, `AppConfig`, `Logger`, `GET /api/v1/health`, `GoogleTest`, `Docker`)
  - Task 2 — Database Design & Migrations (`MySQL 8.0 InnoDB`, `migrations/001–005`, 39 tables, composite tenant FKs, `FREE`/`PRO` & RBAC seeds)
  - Task 3 — Database Connection & Health Readiness (Drogon MySQL client pool, `DrogonDatabase` helper, async DB health check in `GET /api/v1/health`)
  - Task 4 — Authentication & User Management (Argon2id, HS256 JWT, rotating refresh tokens with replay protection, email verification, password reset, rate limiting)
  - Task 5 — Automatic Tenant Provisioning (atomic single-transaction user + restaurant + `OWNER` membership + `FREE` subscription + `GET /api/v1/restaurants`)
  - Task 6 — Tenant Isolation Middleware (`TenantContext`, `TenantMiddleware`, `TenantRepository`, `GET /api/v1/restaurants/current`, `GET /api/v1/restaurants/{id}`, cross-tenant tampering protection)
  - Task 7 — Roles & Permissions (RBAC) (`RbacGuard`, `PlatformAuthMiddleware` separating `SUPER_ADMIN`, `RbacController`, `/api/v1/rbac/*` & `/api/v1/platform/metrics`)
  - Task 8 — Restaurant Settings & Profile (`RestaurantValidator`, `RestaurantRepository`, `RestaurantService`, `PATCH /restaurants/{current|id}` & `GET/PUT/PATCH /settings`, audit logging)
  - Task 9 — Employee Management (`EmployeeRepository`, `EmployeeService`, `EmployeeController`, staff invitations, role/status lifecycle, FREE plan employee limits, audit logging)
  - Task 10 — Menu Management (`MenuValidator`, `MenuRepository`, `MenuService`, `MenuController`, categories, items, variants, add-ons, availability toggles, FREE plan item limits, audit logging)
  - Task 11 — Tables & QR Codes (`TableRepository`, `TableService`, `TableController`, dining tables, unguessable hashed QR generation/rotation/revocation, public QR validation, dining sessions, FREE plan table limits)
  - Task 12 — Customer Ordering (Public QR) (`PublicOrderRepository`, `PublicOrderService`, `PublicOrderController`, public menu, QR session open, server-side cents pricing, immutable snapshots, `idempotency_keys` replay protection)
  - Task 13 — Order Management (`OrderSqlHelper`, `OrderRepository`, `OrderService`, `OrderController`, staff POS order creation, strict server-side state machine, per-transition RBAC, `FOR UPDATE` locking, cancellation, status history)
  - Task 14 — Kitchen Display System (KDS) (`KitchenRepository`, `KitchenService`, `KitchenEventHub`, `KitchenController`, `KitchenWebSocketController`, authenticated `/ws/kitchen` rooms, real-time `NEW_ORDER`/`ORDER_*` events, reconnect `SYNC` recovery)
  - Task 15 — Waiter Dashboard (`JsonSerializers`, `WaiterService`, `WaiterController`, `WaiterWebSocketController`, `/api/v1/waiter/*`, `/ws/waiter`, ready-order notifications, mark-served workflow, table status management, and `frontend/waiter/` SaaS UI)
  - Task 16 — POS & Billing (`BillingRepository`, `BillingService`, `BillingController`, `/api/v1/billing/orders*`, `/api/v1/payments*`, invoice generation, discount/tax calculation, cash/card/UPI/online checkout, HMAC-SHA256 webhooks, refunds, and `frontend/cashier/` POS UI)
  - Task 17 — Inventory Management (`InventoryRepository`, `InventoryService`, `InventoryController`, `/api/v1/inventory/*`, `OrderSqlHelper` transactional recipe auto-deduction & cancellation restoration, suppliers, purchase orders, low-stock alerts, and `frontend/inventory/` UI)
  - Task 18 — Reports & Analytics (`ReportRepository`, `ReportService`, `ReportsController`, `/api/v1/reports/*`, daily/weekly/monthly sales, top items, category sales, payment breakdown, cancelled orders, inventory consumption, and `frontend/reports/` BI UI)
  - Task 19 — Subscription Management (`SubscriptionRepository`, `SubscriptionService`, `SubscriptionController`, `/api/v1/subscription-plans`, `/api/v1/subscriptions/*`, live usage quotas, upgrades/downgrades, renewals, real-time expiry fallback, and `frontend/subscriptions/` UI)
  - Task 20 — Super Admin Dashboard (`PlatformAdminRepository`, `PlatformAdminService`, `PlatformAdminController`, `/api/v1/admin/*` & `/api/v1/platform/*` with isolated `SUPER_ADMIN` auth, tenant suspension/reactivation, plan catalog administration, audit logs, and `frontend/admin/` SPA)
  - Task 21 — Frontend Integration & Polish (Unified Portal Hub `/`, shared multi-workspace switcher `frontend/shared/workspace.js`, Owner Console `/owner/`, Kitchen Display `/kitchen/` + `/ws/kitchen`, Customer QR Ordering `/customer/`, and multi-workspace updates across all role SPAs)
  - Task 22 — Testing & Security Audit (HTTP security headers, origin-restricted CORS + `Vary: Origin`, `tests/security/test_security_audit.cpp`, `tests/concurrency/test_concurrency_audit.cpp`, **50/50** `ctest`, and live MySQL 8 concurrency/security E2E)
  - Task 23 — Deployment (`docker-compose.prod.yml`, `docker/nginx/` TLS 1.2/1.3 & `wss://` proxy with HTTP->HTTPS redirect and HSTS, plus atomic mode-0600 `scripts/backup.sh` and checksum-verified `scripts/restore.sh`)
  - Task 24 — Final Documentation & 22-Step End-to-End Acceptance Verification (README, architecture/CN/OS/OOP/DBMS summary, synced feature/security/testing checklists, and full end-to-end SaaS acceptance run)
- See [TASK_STATUS.md](./TASK_STATUS.md) for all **24/24** completed tasks.

## Repository Structure

```text
Restaurant/
├── CMakeLists.txt
├── .env.example
├── .gitattributes
├── .gitignore
├── docker-compose.yml
├── docker-compose.prod.yml
├── TASK_STATUS.md
├── docker/
│   ├── Dockerfile
│   └── nginx/             # Nginx TLS 1.2/1.3 & wss:// reverse proxy (nginx.conf, entrypoint.sh)
├── docs/                  # Architecture, DB schema, API spec, security & roadmap
├── include/
│   ├── config/            # AppConfig
│   ├── controllers/       # HealthController, AuthController, RestaurantController, RbacController, EmployeeController, MenuController, TableController, PublicOrderController, OrderController, KitchenController, KitchenWebSocketController, WaiterController, WaiterWebSocketController, BillingController, InventoryController, ReportsController, SubscriptionController, PlatformAdminController
│   ├── dto/               # Shared JsonCpp serializers (JsonSerializers)
│   ├── middleware/        # RateLimiter, TenantContext, TenantMiddleware, RbacGuard, PlatformAuthMiddleware
│   ├── models/            # Domain models (User, RestaurantSummary, RestaurantProfilePatch, RestaurantSettingItem, EmployeeRecord, Menu*, DiningTable*, Order*, Kitchen*, Billing, Inventory, Report, Subscription, PlatformAdmin)
│   ├── repositories/      # DrogonDatabase, AuthRepository, TenantRepository, PlatformRoleRepository, RestaurantRepository, EmployeeRepository, MenuRepository, TableRepository, PublicOrderRepository, OrderSqlHelper, OrderRepository, KitchenRepository, BillingRepository, InventoryRepository, ReportRepository, SubscriptionRepository, PlatformAdminRepository
│   ├── services/          # AuthService, EmailSender, RestaurantService, EmployeeService, MenuService, TableService, PublicOrderService, OrderService, KitchenEventHub, KitchenService, WaiterService, BillingService, InventoryService, ReportService, SubscriptionService, PlatformAdminService
│   ├── utils/             # Logger, Crypto, PasswordHasher (Argon2id), JwtService
│   └── validators/        # AuthValidator, RestaurantValidator, MenuValidator
├── frontend/
│   ├── index.html         # Unified SaaS Landing Hub, Registration & Portal Directory
│   ├── shared/            # Shared multi-workspace switcher & portal navigation (workspace.js)
│   ├── admin/             # Responsive Super Admin Platform Console SPA (HTML5/CSS3/JS)
│   ├── cashier/           # Responsive Cashier POS & Billing SPA (HTML5/CSS3/JS)
│   ├── customer/          # Responsive Public QR Digital Menu & Order Tracker SPA (HTML5/CSS3/JS)
│   ├── inventory/         # Responsive Inventory & Stock Control SPA (HTML5/CSS3/JS)
│   ├── kitchen/           # Responsive Kitchen Display System SPA (HTML5/CSS3/JS + WebSockets)
│   ├── owner/             # Responsive Restaurant Owner Console SPA (HTML5/CSS3/JS)
│   ├── reports/           # Responsive Reports & Analytics BI SPA (HTML5/CSS3/JS)
│   ├── subscriptions/     # Responsive Subscription Plans & Quotas SPA (HTML5/CSS3/JS)
│   └── waiter/            # Responsive Waiter Dashboard SPA (HTML5/CSS3/JS + WebSockets)
├── migrations/            # Versioned MySQL 8 InnoDB migrations (001-005)
├── scripts/
│   ├── backup.sh          # Atomic mode-0600 gzipped mysqldump + SHA-256 checksum
│   ├── migrate.sh         # Idempotent SQL migration runner
│   └── restore.sh         # Checksum-verified MySQL 8 restore runner
├── src/
│   ├── config/
│   ├── controllers/
│   ├── repositories/
│   ├── utils/
│   └── main.cpp
└── tests/
    ├── concurrency/       # Multi-threaded rate limiter, EventHub, order & stock race tests
    ├── security/          # JWT, SQLi validator, RBAC, tenant, WS & webhook audit tests
    └── unit/              # GoogleTest unit tests
```

## Build & Run Guide

### Option 1: Docker Compose (Recommended on Windows / macOS / Linux)

1. Copy `.env.example` to `.env` and configure the database identities before starting the backend. Never commit `.env`.
   ```bash
   cp .env.example .env
   ```
2. Start MySQL separately with `docker compose up -d mysql`. Apply migrations through 013 and provision the runtime and trusted accounts using the [billing database setup](BILLING_IDENTITY_AND_TRUST_BOUNDARY_FIX_REPORT.md#deployment-and-rollback). Set development `DB_USER` and `DB_PASSWORD` to the provisioned runtime login and set a generated `BILLING_CATALOG_KEY`. Compose starts the private verifier with the backend.
   ```bash
   docker compose up --build
   ```
3. Verify the health endpoint:
   ```bash
   curl http://localhost:8080/api/v1/health
   ```
   Expected JSON (`200 OK`):
   ```json
   {
     "database": "connected",
     "environment": "development",
     "service": "restaurant-saas",
     "status": "ok",
     "version": "0.1.0"
   }
   ```

#### Test owner verification with Mailpit

1. Open the app at `http://localhost:8080/` and register a test owner with an address such as `owner@example.test`.
2. Open the [Mailpit inbox](http://localhost:8025/) and select **Verify your Restaurant SaaS email** for that address. Open the link and select **Verify Owner Email**, then sign in with the password used at registration.
3. If the email is delayed or SMTP is unavailable, open **Verify / Invite**, enter the owner email, and select **Resend Verification Email**. Wait at least one minute between delivery attempts. The account stays pending until a valid link is used. Verification links expire after 24 hours.

Compose uses `mailpit:1025` inside its network and binds the web inbox to localhost on port `8025`. SMTP stays on the Compose network. If you change `APP_PORT`, verification links use the new port. Set `DEV_FRONTEND_BASE_URL` only when the browser uses another base URL. `MAILPIT_WEB_PORT` changes the host inbox port. The disposable-stack smoke test is `node tests/integration/mailpit_verification_qa.cjs` with optional `MAILPIT_QA_APP_URL` and `MAILPIT_QA_INBOX_URL` overrides.

### Option 2: Production Deployment with Nginx HTTPS/TLS & WebSockets

1. Set non-default database and JWT credentials, `FRONTEND_BASE_URL` and `CORS_ALLOWED_ORIGINS`. For ONLINE payments, configure the provider account and its private signing secret. Mount CA certificates at `/etc/nginx/certs/server.{crt,key}` for production TLS.
   Configure your production SMTP server with `SMTP_HOST`, `SMTP_PORT`, `SMTP_FROM_ADDRESS` and `SMTP_TLS_MODE`. Use `starttls` or `implicit` TLS and supply `SMTP_USERNAME` and `SMTP_PASSWORD` together if the server requires authentication. Set `FRONTEND_BASE_URL` to the public HTTPS app URL. The production Compose file uses these SMTP settings and does not start Mailpit.
2. Start MySQL, provision and run the scoped migrator through 013, then provision or update the restricted runtime and trusted billing accounts. Follow the [billing rollout and rollback procedure](BILLING_IDENTITY_AND_TRUST_BOUNDARY_FIX_REPORT.md#deployment-and-rollback) before starting the verifier and backend.
   ```bash
   docker compose -f docker-compose.prod.yml up -d mysql
   # Provision the database identities and apply migrations before proceeding.
   docker compose -f docker-compose.prod.yml up -d --build
   ```
3. Back up and restore MySQL 8 using the provided scripts.
   ```bash
   DB_PASSWORD=... ./scripts/backup.sh backups/restaurant_saas.sql.gz
   DB_PASSWORD=... ./scripts/restore.sh backups/restaurant_saas.sql.gz
   ```

### Option 3: Native Linux Build (Ubuntu / Debian with Drogon installed)

1. Install dependencies: C++20 compiler (`g++` / `clang++`), `cmake` (>= 3.20), `ninja-build`, `libdrogon-dev` (or Drogon built from source), `libcurl4-openssl-dev`, and `libgtest-dev`.
2. Configure, build, and run tests:
   ```bash
   cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
   cmake --build build --parallel
   ctest --test-dir build --output-on-failure
   ```
3. Apply the same database provisioning and migrations, then run the server.
   ```bash
   ./build/restaurant_saas
   ```

## Documentation

All system specifications are maintained in [`docs/`](./docs/):
- [Project Requirements](./docs/PROJECT_REQUIREMENTS.md)
- [Tech Stack](./docs/TECH_STACK.md)
- [System Architecture](./docs/ARCHITECTURE.md)
- [Database Schema](./docs/DATABASE_SCHEMA.md)
- [API Specification](./docs/API_SPEC.md)
- [Security Requirements](./docs/SECURITY.md)
- [Implementation Roadmap](./docs/IMPLEMENTATION_ROADMAP.md)
- [Testing Checklist](./docs/TESTING_CHECKLIST.md)
- [AI Working Rules](./docs/AI_WORKING_RULES.md)
- [Changelog](./docs/CHANGELOG.md)
