# Task Status

Tracks incremental, dependency-aware implementation using the Ralph Loop workflow.

## Dependency-Aware Execution Plan (24 Tasks)

### Phase 1 — Foundation
- [x] **Task 1: Project Foundation** *(COMPLETED 2026-12-18)* — C++20, CMake, Drogon integration, initial folder structure, configuration handling, `.env.example`, `GET /api/v1/health`, logging, Docker build & run guide.
- [x] **Task 2: Database Design & Migrations** *(COMPLETED 2026-12-18)* — MySQL 8 InnoDB schema migrations (`001`–`005`, 39 tables) with composite `(restaurant_id, id)` tenant foreign keys, `DECIMAL` monetary/stock types, UTC timestamps, `FREE`/`PRO` plan + RBAC permission seeds, and MySQL 8 Docker Compose service.
- [ ] **Task 3: Database Connection & Health Readiness** *(NEXT — Depends on: Task 2)* — Drogon MySQL client integration, connection pool config, transaction/repository base helpers, DB readiness check in `/api/v1/health`.

### Phase 2 — Authentication & Tenant Security
- [ ] **Task 4: Registration, Email Verification & Login** *(Depends on: Task 3)* — Argon2id hashing, validation, rate limiting, email verification tokens, JWT access + rotating refresh tokens, logout, password reset.
- [ ] **Task 5: Automatic Tenant Provisioning** *(Depends on: Task 4)* — Atomic single-transaction owner signup creating user, restaurant, Owner membership, Free subscription, and verification token.
- [ ] **Task 6: Tenant Isolation Middleware** *(Depends on: Task 5)* — Trusted `TenantContext` resolution from JWT + active membership, repository tenant-scoping, cross-tenant isolation tests.
- [ ] **Task 7: Roles & Permissions (RBAC)** *(Depends on: Task 6)* — Role/permission middleware for Super Admin, Owner, Manager, Waiter, Chef, Cashier, Inventory Manager, and Customer scopes.

### Phase 3 — Restaurant Management
- [ ] **Task 8: Restaurant Settings & Profile** *(Depends on: Task 7)* — Restaurant profile CRUD, slug uniqueness, currency/tax/business hours/settings endpoints.
- [ ] **Task 9: Employee Management** *(Depends on: Task 8)* — Staff invitations, registration, role assignment, activation/deactivation, removal, plan employee limits, audit logs.
- [ ] **Task 10: Menu Management** *(Depends on: Task 8)* — Categories, items, dietary classification, availability, variants, and add-on groups.
- [ ] **Task 11: Tables & QR Codes** *(Depends on: Task 8)* — Dining tables, unguessable hashed QR tokens, rotation/revocation, dining sessions, plan table limits.

### Phase 4 — Operations
- [ ] **Task 12: Customer Ordering (Public QR)** *(Depends on: Task 10, Task 11)* — Public menu API, table session validation, server-side pricing, immutable order/addon snapshots, idempotency.
- [ ] **Task 13: Order Management** *(Depends on: Task 12)* — Order lifecycle state machine (`PLACED -> ACCEPTED -> PREPARING -> READY -> SERVED -> COMPLETED`), cancellation, status history.
- [ ] **Task 14: Kitchen Display System (KDS)** *(Depends on: Task 13)* — Kitchen tickets, authenticated tenant-scoped WebSocket rooms (`/ws/kitchen`), reconnect state recovery, Kitchen UI.
- [ ] **Task 15: Waiter Dashboard** *(Depends on: Task 14)* — Table status, active/ready order tracking, mark served, Waiter UI.
- [ ] **Task 16: POS & Billing** *(Depends on: Task 13, Task 15)* — Cashier checkout, invoice generation, tax/discount calculation, cash/card/UPI payment records, refund & webhook verification hooks, Cashier UI.

### Phase 5 — Business Management
- [ ] **Task 17: Inventory Management** *(Depends on: Task 13)* — Ingredients, suppliers, purchase orders, recipes, transactional conditional stock deduction, low-stock alerts.
- [ ] **Task 18: Reports & Analytics** *(Depends on: Task 16, Task 17)* — Tenant-isolated daily/weekly/monthly sales, top items, category sales, payment & inventory reports.
- [ ] **Task 19: Subscription Management** *(Depends on: Task 8, Task 10, Task 11)* — Free & paid plan entitlements, usage tracking, upgrades, renewals, expiry enforcement.
- [ ] **Task 20: Super Admin Dashboard** *(Depends on: Task 18, Task 19)* — Separate platform-level authorization, tenant listing, suspension/reactivation, platform metrics, Super Admin UI.

### Phase 6 — Final Application
- [ ] **Task 21: Frontend Integration & Polish** *(Depends on: Task 14–20)* — Full responsive SaaS UI polish across Customer, Owner, Kitchen, Waiter, Cashier, and Super Admin surfaces.
- [ ] **Task 22: Testing & Security Audit** *(Depends on: Task 21)* — Full GoogleTest unit, integration, security, and concurrency suites; CodeRabbit / static analysis audit.
- [ ] **Task 23: Deployment** *(Depends on: Task 22)* — Production Dockerfile, Nginx reverse proxy with HTTPS/TLS & WebSocket upgrade, backup/restore verification.
- [ ] **Task 24: Final Documentation** *(Depends on: Task 23)* — Finalize README, API docs, CN/OS/OOP/DBMS architecture notes, changelog, and end-to-end acceptance walkthrough.

---

## Current Task Log

- **Last Completed Task:** Task 2 — Database Design & Migrations (2026-12-18)
  - Migrations: `001`–`005` created and verified on live `mysql:8.0` container (39 tables, `schema_migrations` tracked, idempotent re-run passed).
  - Constraints verified: Composite cross-tenant FK rejection (`ERROR 1452`) and negative stock check constraint (`ERROR 3819`).
  - Baseline seed verified: `FREE` & `PRO` plans and RBAC permissions for all 7 roles.
- **Next Task:** Task 3 — Database Connection & Health Readiness (awaiting user approval)
