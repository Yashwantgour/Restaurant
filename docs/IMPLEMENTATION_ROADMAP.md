# Implementation Roadmap

## Phase 0 --- Foundation

Set up Git, C++20, CMake, Drogon, MySQL, configuration loading, folder
structure, centralized errors and health endpoint. **Acceptance:**
application builds, starts and connects to development database.

## Phase 1 --- Authentication

Implement validation, Argon2id, email verification, login, JWT access
token, refresh rotation, logout and password reset. **Acceptance:**
secure register/login/refresh/logout flow works.

## Phase 2 --- Automatic tenant provisioning

Create user, restaurant, owner membership and Free subscription in one
transaction. Add membership lookup and active restaurant selection.
**Acceptance:** successful registration creates one complete workspace;
failure leaves no partial tenant.

## Phase 3 --- Tenant security and RBAC

Build tenant middleware/context, membership validation, permission
checks and tenant-scoped repositories. **Acceptance:** Restaurant A
cannot access B by changing URL/body IDs.

## Phase 4 --- Restaurant and employees

Restaurant profile/settings, employee invitations, role assignment,
membership status and audit records. **Acceptance:** owner manages only
their restaurant's staff.

## Phase 5 --- Menu and tables

Categories, items, variants, add-ons, availability, tables, QR tokens
and dining sessions. **Acceptance:** restaurant publishes menu and valid
QR codes.

## Phase 6 --- Customer ordering

Public menu, session validation, cart/order endpoint, server-side
pricing, order number and history. **Acceptance:** valid customer order
persists consistently.

## Phase 7 --- Kitchen display

Kitchen tickets, authenticated WebSockets, tenant-scoped rooms, state
transitions and reconnect behavior. **Acceptance:** new order appears
only in the correct restaurant's kitchen.

## Phase 8 --- POS and billing

Waiter order workflow, cashier queue, invoices, payment records and bill
settlement. **Acceptance:** no duplicate bill settlement.

## Phase 9 --- Inventory

Ingredients, recipes, stock movement, low-stock reports and
transactional deduction. **Acceptance:** concurrent operations cannot
create invalid negative stock.

## Phase 10 --- Reports and platform admin

Sales reports, top items, platform metrics, plan management, tenant
suspension and audit. **Acceptance:** tenant reports are isolated and
platform actions require Super Admin.

## Phase 11 --- Hardening and deployment

Security review, load/concurrency tests, backup/restore, Docker, HTTPS,
monitoring and docs. **Acceptance:** deployment checklist and critical
tests pass.

## Definition of done

A feature is not complete because its UI exists. Verify UI, API,
database, validation, authorization, error/loading/empty states and
tests.

## Granular 24-Task Execution Sequence (Ralph Loop)

Each phase above breaks down into 24 sequential tasks tracked in `../TASK_STATUS.md`:

- **Phase 0 (Foundation):** Tasks 1–3 (Project Foundation, Database Design & Migrations, DB Connection & Readiness)
- **Phase 1–3 (Auth, Provisioning, Tenant Security & RBAC):** Tasks 4–7 (Registration/Login, Atomic Tenant Provisioning, Tenant Isolation Middleware, Roles & Permissions)
- **Phase 4–5 (Restaurant, Staff, Menu, Tables & QR):** Tasks 8–11 (Restaurant Settings, Employee Management, Menu Management, Tables & QR Codes)
- **Phase 6–8 (Customer Ordering, KDS, Waiter & POS Billing):** Tasks 12–16 (Customer Ordering, Order Management, Kitchen Display System, Waiter Dashboard, POS & Billing)
- **Phase 9–10 (Inventory, Reports, Subscriptions & Super Admin):** Tasks 17–20 (Inventory Management, Reports & Analytics, Subscription Management, Super Admin Dashboard)
- **Phase 11 (Hardening, Integration & Deployment):** Tasks 21–24 (Frontend Integration, Testing & Security Audit, Deployment, Final Documentation)
