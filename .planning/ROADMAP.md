# Roadmap: Multi-Restaurant SaaS Management & Kitchen Automation Platform

## Overview

Milestone 1 delivers the full 12-stage (Phase 0–11) multi-tenant restaurant SaaS platform defined in [`docs/IMPLEMENTATION_ROADMAP.md`](../docs/IMPLEMENTATION_ROADMAP.md): starting from a Dockerized C++20/Drogon/MySQL 8 foundation, layering Argon2id/JWT auth, atomic Free-plan tenant provisioning, strict `TenantContext` + RBAC isolation, workspace/staff management, menu/tables/QR codes, customer ordering, WebSocket Kitchen Display, POS/billing, transactional inventory, tenant reports & platform admin, and finally security hardening & production deployment.

## Phases

**Phase Numbering:** Matches [`docs/IMPLEMENTATION_ROADMAP.md`](../docs/IMPLEMENTATION_ROADMAP.md) (`Phase 0` through `Phase 11`).

- [x] **Phase 0: Foundation** — Docker Compose (C++20, Drogon, CMake, GoogleTest, MySQL 8), folder layout, config/env loading, migrations baseline, centralized errors, and `/api/v1/health` (Tasks 1–3)
- [x] **Phase 1: Authentication** — Argon2id hashing, validation, email verification, login, short-lived JWT access tokens, rotating refresh tokens, logout, password reset, `/auth/me` (Task 4)
- [x] **Phase 2: Automatic Tenant Provisioning** — Single-transaction owner registration creating user, restaurant, owner membership, Free-plan subscription, and verification token; membership/workspace lookup (Task 5)
- [x] **Phase 3: Tenant Security & RBAC** — Trusted `TenantContext` middleware, active membership checks, 8-role RBAC enforcement, Platform Super Admin separation, cross-tenant isolation tests (Tasks 6–7)
- [ ] **Phase 4: Restaurant & Employees** — Restaurant profile/settings, employee invitations, role assignment, membership status, plan limit checks, and audit logs
- [ ] **Phase 5: Menu, Tables & QR** — Categories, items, variants, add-ons, availability toggles, tables, unguessable QR token generation/rotation, and dining sessions
- [ ] **Phase 6: Customer Ordering** — Public QR menu, table session validation, server-side pricing, immutable order/addon snapshots, idempotency keys, and order status history
- [ ] **Phase 7: Kitchen Display System** — Kitchen tickets, authenticated tenant-scoped WebSocket rooms, state transitions (`NEW_ORDER` → `READY`/`CANCELLED`), reconnect DB sync, and Kitchen UI
- [ ] **Phase 8: POS & Billing** — Waiter order workflow, cashier queue, persisted invoice generation, cash payment settlement, and duplicate settlement prevention
- [ ] **Phase 9: Inventory** — Ingredients, suppliers, purchase orders, recipes, stock movements, low-stock alerts, and atomic conditional stock deduction
- [ ] **Phase 10: Reports & Platform Admin** — Tenant-isolated daily/monthly sales, top items, order/inventory reports, plus Super Admin tenant suspension, plan management, metrics, and audit logs
- [ ] **Phase 11: Hardening & Deployment** — Full frontend UX polish across all 6 surfaces, GoogleTest concurrency/security suite, Nginx + HTTPS/TLS + WebSocket proxy, backup/restore verification

---

## Phase Details

### Phase 0: Foundation
**Goal**: Establish the runnable C++20/Drogon + MySQL 8 workspace, layered directory structure, configuration management, base InnoDB schema migrations, and health verification.
**Depends on**: Nothing (first phase)
**Requirements**: `FOUND-01`, `FOUND-02`, `FOUND-03`, `FOUND-04`
**Success Criteria** (what must be TRUE):
  1. `docker compose up` builds and starts the C++20 Drogon backend and MySQL 8 database cleanly.
  2. `GET /api/v1/health` returns `{"status":"ok"}` after verifying database connectivity without exposing secrets or stack traces.
  3. Initial versioned SQL migrations run cleanly on MySQL 8 InnoDB with foreign keys, unique constraints, and indexes.
  4. GoogleTest test binary compiles and passes a smoke test.
**Plans**: TBD

### Phase 1: Authentication
**Goal**: Implement secure identity lifecycle with Argon2id, email verification, JWT access tokens, rotating refresh tokens, logout, and single-use password resets.
**Depends on**: Phase 0
**Requirements**: `AUTH-01`, `AUTH-02`, `AUTH-03`, `AUTH-04`, `AUTH-05`
**Success Criteria** (what must be TRUE):
  1. Passwords are stored exclusively as Argon2id hashes; duplicate emails are rejected and auth endpoints are rate-limited.
  2. Login returns a short-lived JWT access token and rotating refresh token; refresh rotates tokens and revokes the prior one.
  3. Logout and password reset revoke active refresh tokens; verification/reset tokens are single-use, hashed, and expire properly.
  4. `GET /api/v1/auth/me` returns the authenticated user and memberships.
**Plans**: TBD

### Phase 2: Automatic Tenant Provisioning
**Goal**: Guarantee atomic owner onboarding that creates user, restaurant, owner membership, Free subscription, and verification token in one ACID transaction.
**Depends on**: Phase 1
**Requirements**: `PROV-01`, `PROV-02`, `PROV-03`
**Success Criteria** (what must be TRUE):
  1. Owner registration commits user, restaurant, `Owner` membership, configured Free-plan subscription, and verification token atomically.
  2. Simulated or real DB errors mid-transaction roll back all inserts leaving zero partial tenant state.
  3. Retrying a failed or duplicate registration does not create duplicate tenants; plan limits (`max_employees`, `max_tables`) are stored in `plans`.
**Plans**: TBD

### Phase 3: Tenant Security & RBAC
**Goal**: Enforce strict server-side multi-tenant isolation via `TenantContext` middleware, active membership checks, and role-based permissions.
**Depends on**: Phase 2
**Requirements**: `TENANT-01`, `TENANT-02`, `TENANT-03`, `TENANT-04`, `TENANT-05`
**Success Criteria** (what must be TRUE):
  1. Every protected tenant endpoint constructs `TenantContext` from JWT + active `restaurant_members` lookup, ignoring client-supplied `restaurant_id` or role claims.
  2. Restaurant A cannot read or mutate Restaurant B resources even by tampering with URL params, query strings, or JSON bodies.
  3. Suspended memberships are blocked and every role (`Owner`, `Manager`, `Waiter`, `Chef`, `Cashier`, `Inventory Manager`) is restricted to its permitted actions.
  4. Platform Super Admin privileges live in `platform_roles` and reject normal restaurant Owners.
**Plans**: TBD

### Phase 4: Restaurant & Employees
**Goal**: Enable restaurant workspace configuration and tenant-scoped staff management with plan limit enforcement and audit logging.
**Depends on**: Phase 3
**Requirements**: `STAFF-01`, `STAFF-02`, `STAFF-03`
**Success Criteria** (what must be TRUE):
  1. Owners can view and update restaurant profile and `restaurant_settings` for their own tenant only.
  2. Owners/authorized Managers can invite staff, assign/update roles, and activate/deactivate/remove members without exceeding plan `max_employees`.
  3. Staff and role mutations write structured entries to `audit_logs`.
**Plans**: TBD

### Phase 5: Menu, Tables & QR
**Goal**: Deliver full menu catalog CRUD (categories, items, variants, add-ons) plus tables, rotatable unguessable QR codes, and dining sessions.
**Depends on**: Phase 4
**Requirements**: `MENU-01`, `MENU-02`, `TABLE-01`, `TABLE-02`, `TABLE-03`
**Success Criteria** (what must be TRUE):
  1. Staff can CRUD categories, items, variants, add-ons, and toggle item availability within their tenant.
  2. Staff can CRUD tables within plan `max_tables` and generate, rotate, or revoke hashed QR tokens.
  3. QR tokens resolve only to the matching active restaurant/table and never grant employee privileges; revoked or cross-tenant QR tokens are rejected.
**Plans**: TBD

### Phase 6: Customer Ordering
**Goal**: Allow guests to browse a restaurant's public QR menu, open/validate a dining session, and submit idempotent orders with server-computed pricing and snapshots.
**Depends on**: Phase 5
**Requirements**: `ORDER-01`, `ORDER-02`, `ORDER-03`
**Success Criteria** (what must be TRUE):
  1. Public menu and table-session endpoints validate restaurant status, menu availability, and session tokens under rate limits without exposing private tenant data.
  2. Order totals (subtotal, tax, discount, total) are calculated strictly server-side; `order_items` and `order_item_addons` preserve name/price snapshots.
  3. Duplicate order submissions with the same idempotency key return the persisted order without duplicating records.
  4. Order state transitions are validated server-side and recorded in `order_status_history`.
**Plans**: TBD

### Phase 7: Kitchen Display System
**Goal**: Connect order creation to real-time, tenant-isolated Kitchen Display screens backed by authoritative MySQL state.
**Depends on**: Phase 6
**Requirements**: `KDS-01`, `KDS-02`, `KDS-03`, `KDS-04`
**Success Criteria** (what must be TRUE):
  1. Valid orders atomically create `kitchen_tickets` and `kitchen_ticket_items`.
  2. WebSocket connections authenticate JWT + membership and join only their restaurant's room; events never leak to other tenants.
  3. Database transactions commit before WebSocket events are published; reconnecting clients reload authoritative state from `GET /kitchen/tickets`.
  4. `frontend/kitchen/` renders live tickets with accept/start/ready controls and proper loading/empty/error/success states.
**Plans**: TBD

### Phase 8: POS & Billing
**Goal**: Support waiter-assisted ordering, cashier billing queues, persisted invoice generation, and duplicate-safe cash settlement.
**Depends on**: Phase 7
**Requirements**: `POS-01`, `POS-02`, `POS-03`
**Success Criteria** (what must be TRUE):
  1. Waiters can create and manage dine-in orders via `frontend/waiter/` and `/api/v1/orders`.
  2. Cashiers can generate invoices from persisted order totals via `frontend/cashier/` and `/api/v1/billing/orders/:orderId/invoice`.
  3. Cash settlement records payment accurately and rejects duplicate settlement or mismatched amounts.
**Plans**: TBD

### Phase 9: Inventory
**Goal**: Track ingredients, recipes, suppliers, purchase orders, and stock movements with concurrency-safe conditional deductions.
**Depends on**: Phase 8
**Requirements**: `INV-01`, `INV-02`, `INV-03`, `INV-04`
**Success Criteria** (what must be TRUE):
  1. Inventory Managers can manage ingredients, suppliers, purchase orders, recipes, and stock-in/out/wastage/adjustment transactions.
  2. Concurrent stock deductions use conditional atomic SQL (`current_quantity >= ?`) inside transactions and never allow invalid negative stock.
  3. Low-stock queries accurately report ingredients at or below `low_stock_threshold` per tenant.
**Plans**: TBD

### Phase 10: Reports & Platform Admin
**Goal**: Provide tenant-scoped operational reports and Super Admin platform governance over restaurants, plans, metrics, and audit logs.
**Depends on**: Phase 9
**Requirements**: `REP-01`, `PLAT-01`
**Success Criteria** (what must be TRUE):
  1. Sales, top-items, order, and inventory reports reflect only the caller's restaurant data.
  2. Super Admin endpoints support listing restaurants, suspending/activating tenants, managing plans, and viewing metrics/audit logs.
  3. Suspended tenants are blocked from normal operations and non-Super-Admin users receive 403/404 on `/platform/*`.
**Plans**: TBD

### Phase 11: Hardening & Deployment
**Goal**: Complete all 6 frontend operational surfaces, pass the full security/concurrency/testing checklist, and package production deployment with Nginx/TLS and backup verification.
**Depends on**: Phase 10
**Requirements**: `OPS-01`, `OPS-02`, `OPS-03`
**Success Criteria** (what must be TRUE):
  1. All items in `docs/TESTING_CHECKLIST.md` pass automated GoogleTest and integration checks.
  2. All frontend surfaces (`customer`, `owner`, `kitchen`, `waiter`, `cashier`, `shared`) support desktop/tablet layouts, validation, and complete async UI states.
  3. Production Docker/Nginx config enforces HTTPS/TLS, WebSocket upgrades, restricted CORS, rate limiting, secret-free logs, and tested `mysqldump` backup/restore.
**Plans**: TBD

---

## Progress

| Phase | Plans Complete | Status | Completed |
|-------|----------------|--------|-----------|
| 0. Foundation | 0/TBD | Not started | - |
| 1. Authentication | 0/TBD | Not started | - |
| 2. Automatic Tenant Provisioning | 0/TBD | Not started | - |
| 3. Tenant Security & RBAC | 0/TBD | Not started | - |
| 4. Restaurant & Employees | 0/TBD | Not started | - |
| 5. Menu, Tables & QR | 0/TBD | Not started | - |
| 6. Customer Ordering | 0/TBD | Not started | - |
| 7. Kitchen Display System | 0/TBD | Not started | - |
| 8. POS & Billing | 0/TBD | Not started | - |
| 9. Inventory | 0/TBD | Not started | - |
| 10. Reports & Platform Admin | 0/TBD | Not started | - |
| 11. Hardening & Deployment | 0/TBD | Not started | - |
