# Multi-Restaurant SaaS Management & Kitchen Automation Platform

## What This Is

A multi-tenant restaurant SaaS platform where independent restaurant owners register, verify their email, and automatically receive an isolated restaurant workspace provisioned on the Free plan in a single atomic transaction. Restaurants manage their profile, staff & roles, menus, tables & QR dining sessions, customer QR ordering, real-time Kitchen Display System (KDS), POS & billing, inventory & recipes, and operational reports, while Platform Super Admins oversee tenants, plans, and audit logs.

## Core Value

**One platform, strict tenant isolation, atomic onboarding, and reliable end-to-end restaurant operations** — from QR/waiter order placement through real-time kitchen preparation to billing, inventory deduction, and reporting, while demonstrating DBMS, OOPS, Computer Networks, and Operating Systems concepts in a production-grade C++20 system.

## Source Specification

All detailed specifications live in [`docs/`](../docs/):
- [`docs/README.md`](../docs/README.md) — project identity and engineering rules
- [`docs/PROJECT_REQUIREMENTS.md`](../docs/PROJECT_REQUIREMENTS.md) — functional & non-functional requirements
- [`docs/TECH_STACK.md`](../docs/TECH_STACK.md) — technology stack constraints
- [`docs/ARCHITECTURE.md`](../docs/ARCHITECTURE.md) — layered architecture, tenant boundary, workflows
- [`docs/DATABASE_SCHEMA.md`](../docs/DATABASE_SCHEMA.md) — MySQL 8 / InnoDB logical schema
- [`docs/API_SPEC.md`](../docs/API_SPEC.md) — `/api/v1` REST & WebSocket contract
- [`docs/SECURITY.md`](../docs/SECURITY.md) — authentication, RBAC, tenant security checklist
- [`docs/IMPLEMENTATION_ROADMAP.md`](../docs/IMPLEMENTATION_ROADMAP.md) — Phase 0–11 sequence
- [`docs/TESTING_CHECKLIST.md`](../docs/TESTING_CHECKLIST.md) — verification gates
- [`docs/AI_WORKING_RULES.md`](../docs/AI_WORKING_RULES.md) — engineering & agent rules

## Requirements

### Validated

(None yet — greenfield project initialized from specification baseline.)

### Active

- [ ] **Phase 0–3: Foundation, Auth, Atomic Provisioning & Tenant RBAC** — C++20 Drogon + MySQL 8 Docker environment, Argon2id + JWT/rotating refresh tokens + email verification, atomic owner registration (user + restaurant + owner membership + Free subscription), trusted `TenantContext` middleware, and 8-role RBAC enforcement.
- [ ] **Phase 4–5: Workspace, Staff, Menu, Tables & QR** — Restaurant settings/profile, employee invites & role management, menu categories/items/variants/add-ons, table management, unguessable QR token generation/rotation, and dining sessions.
- [ ] **Phase 6–7: Ordering & Real-time Kitchen Display** — Public customer QR menu & ordering, server-side pricing & immutable item snapshots, idempotency, order lifecycle state machine, and authenticated tenant-scoped WebSocket kitchen tickets with reconnect sync.
- [ ] **Phase 8–10: POS, Billing, Inventory, Reports & Platform Admin** — Waiter/cashier POS flows, invoice generation & cash settlement, ingredients/recipes/stock movements with atomic conditional stock deduction, tenant-scoped sales/inventory reports, and Super Admin tenant/plan/audit management.
- [ ] **Phase 11: Hardening & Deployment** — Security audit, concurrency & tenant-isolation tests, Nginx + HTTPS reverse proxy, backup/restore verification, and production deployment readiness.

### Out of Scope (Deferred to Future Milestones)

- Online payment gateway integration (e.g., Razorpay) & webhooks — *cash payment records cover MVP billing*
- Paid SaaS subscription billing, trials, upgrades/downgrades & automated renewals — *Free plan entitlement enforcement is MVP*
- Multi-branch restaurant organizations — *single-restaurant tenant isolation must be proven first*
- Station-specific kitchen routing (hot/cold/bakery/bar) & prep timers
- External email/push notification expansions beyond core onboarding/verification/reset
- Takeaway and delivery workflows (zones, fees, driver tracking)
- Customer loyalty, coupons, and points
- Horizontal multi-instance scaling / Redis Pub/Sub (add only when multiple backend instances are required)

## Context & Architectural Decisions

| Decision | Choice | Rationale |
|----------|--------|-----------|
| Backend runtime | C++20 + Drogon + CMake + GoogleTest | High-performance networking, OOP, DBMS, and OS demonstration (`docs/TECH_STACK.md`) |
| Database | MySQL 8 (InnoDB) | Relational integrity, composite tenant FKs, ACID transactions, conditional stock updates |
| Frontend | Vanilla HTML5 / CSS3 / JavaScript | Multi-app static surfaces (`customer/`, `owner/`, `kitchen/`, `waiter/`, `cashier/`, `shared/`) with zero unnecessary build complexity |
| Local Dev Environment | Docker / Docker Compose (Linux) | Consistent Linux C++20 + Drogon + MySQL 8 toolchain from Windows host |
| Auth & Passwords | Argon2id + short-lived JWT access + rotating refresh tokens | Strong password security, token revocation, and stateless API auth |
| Realtime | Authenticated tenant-scoped Drogon WebSockets | Live kitchen ticket updates while keeping MySQL authoritative on reconnect |
| Milestone 1 Scope | Full 11-phase roadmap (Phase 0–11) | Complete end-to-end multi-tenant SaaS MVP matching `docs/IMPLEMENTATION_ROADMAP.md` |

## Constraints

- **Backend Layering**: Controllers stay thin; validators check input; services hold business rules; repositories encapsulate parameterized SQL & transactions; middleware resolves `TenantContext`.
- **Strict Tenant Isolation**: Every tenant-owned query filters by trusted `restaurant_id` from authenticated membership — never trust client-supplied `restaurant_id`, role, or owner flag.
- **No Fake Data in Production**: Real DB persistence for all production flows; mocks strictly confined to tests/isolated UI dev.
- **No Stack Substitutions**: Keep C++20 + Drogon + MySQL 8; do not replace with Node.js or MongoDB.
- **Secrets Hygiene**: `.env` stays out of Git; `.env.example` contains placeholders only; never log secrets, passwords, or tokens.

## Key Milestones

- **Milestone 1 (v1.0 MVP)**: Phases 0–11 (Foundation → Hardening & Deployment)

---
*Last updated: 2026-12-18 after GSD project initialization*
