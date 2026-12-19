# System Architecture

## High-level architecture

``` text
 Customer QR Web     Owner Dashboard     Kitchen Display
       |                    |                    |
       +--------------------+--------------------+
                            |
                     HTTPS REST / WebSocket
                            |
                  C++20 Drogon Backend
                            |
       +--------------------+--------------------+
       |                    |                    |
 Authentication       Tenant + RBAC        Business Services
                                            Menu / Orders
                                            Kitchen / Billing
                                            Inventory / Reports
                            |
                         MySQL 8
                            |
                     Background Workers
```

## Backend layout

``` text
backend/
  src/
    main.cpp
    controllers/
    middleware/
    services/
    repositories/
    models/
    validators/
    utils/
    config/
  include/
  migrations/
  tests/
  CMakeLists.txt
```

## Frontend layout

``` text
frontend/
  index.html         # Unified Portal Hub (Registration, Verify, Invite, Login, Launcher)
  shared/            # workspace.js (Multi-workspace X-Restaurant-Id switcher & portal nav)
  customer/          # QR Digital Menu, Cart & Live Order Tracker
  owner/             # Restaurant Profile, Settings, Menu Builder, Staff, Tables/QR
  kitchen/           # Live KDS (/ws/kitchen, SYNC recovery, elapsed timers)
  waiter/            # Live Floor & Ready Orders (/ws/waiter)
  cashier/           # POS Checkout, Invoices, Payments & Refunds
  inventory/         # Ingredients, Recipes, Suppliers, Purchase Orders & Stock Ledger
  reports/           # Daily/Weekly/Monthly Revenue & Inventory Analytics
  subscriptions/     # Plan Quotas, Upgrades, Renewals & Billing Cycles
  admin/             # Super Admin Control Plane (/api/v1/admin/*, /platform/*)
```

## Request flow

Route → Authentication → Membership lookup → Trusted TenantContext →
Input validation → Permission check → Controller → Service →
Repository/transaction → Safe response.

Controllers remain thin; business rules belong in services.

## Tenant boundary

A restaurant is a tenant. Validate the access token, identify the user,
verify active membership, load role/permissions and construct a trusted
TenantContext. Every tenant-owned query must include the trusted
restaurant ID. A browser-supplied restaurant ID is not authorization.

## Registration workflow

``` text
Validate owner and restaurant
        |
Hash password
        |
BEGIN TRANSACTION
  Insert user
  Insert restaurant
  Insert owner membership
  Insert Free subscription
  Insert verification token
COMMIT
        |
Send onboarding/verification email
```

If a database write fails, roll back. Use a reliable outbox/background
job for email delivery if needed.

## Kitchen realtime flow

Persist order and ticket → Commit transaction → Publish tenant-scoped
event → Kitchen client receives notification → Chef updates ticket →
Persist status/history → Broadcast authorized update. On reconnect,
reload state from the database.

## Scaling and concurrency

Start with one backend instance. Add Redis Pub/Sub only when multiple
instances need shared event distribution. A C++ mutex is process-local;
use database transactions, constraints and conditional updates for
cross-process consistency.

## Deployment

Browser → HTTPS/Nginx (`TLS 1.2/1.3`, HSTS, `wss://`) → Drogon API (`APP_ENV=production`) → MySQL 8 (`InnoDB`). Use `docker-compose.prod.yml`, mode-0600 `scripts/backup.sh`/`scripts/restore.sh`, structured logging without secrets, and protected environment variables.

## CS Engineering Principles Demonstrated

- **Object-Oriented Programming (C++20):** Clean domain models (`include/models/`), pure-virtual repository contracts (`I*Repository`), service dependency injection, RAII (`std::lock_guard`, transactional rollback guards), `std::shared_ptr` ownership, and `const`-correct DTO serialization (`JsonSerializers`).
- **Database Management Systems (MySQL 8 InnoDB):** Normalized 39-table relational schema (`migrations/001–005`), composite `(restaurant_id, id)` tenant foreign keys preventing cross-tenant pointers, `DECIMAL` monetary/quantity arithmetic, `CHECK (current_quantity >= 0)`, UTC timestamps, transactional owner onboarding, and `idempotency_keys` / `payment_events` replay safety.
- **Computer Networks:** HTTP/HTTPS with TLS 1.2/1.3 (`!kRSA`), HTTP->HTTPS `301` redirects, RESTful JSON status/error contracts, CORS origin allowlisting (`Vary: Origin`), security headers, authenticated WebSocket upgrades (`/ws/kitchen`, `/ws/waiter`), heartbeat `PING`/`PONG` & `SYNC` recovery, and Docker runtime DNS re-resolution (`127.0.0.11`).
- **Operating Systems & Concurrency:** Multi-threaded Drogon event loop (`APP_THREADS`), intra-process `std::mutex` synchronization (`Logger`, sliding-window `RateLimiter`, `KitchenEventHub`), graceful shutdown, and cross-connection deadlock prevention using ascending `ingredient_id` InnoDB `SELECT ... FOR UPDATE` row locks.
