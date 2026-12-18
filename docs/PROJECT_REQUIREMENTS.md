# Project Requirements

## Product goal

Create a multi-tenant restaurant SaaS platform. Any eligible owner can
register independently and automatically receive a restaurant workspace
with the Free plan.

## Roles and permissions

### Platform Super Admin

Manage restaurant tenants, plans, platform configuration, audit logs and
platform metrics. Platform privileges are separate from restaurant
roles.

### Restaurant Owner

Manage restaurant profile, employees, roles, menu, tables, orders,
kitchen, billing, inventory and reports.

### Manager

Manage daily operations according to assigned permissions.

### Waiter

View tables, create orders, add items, send orders to kitchen and view
preparation status.

### Chef

View restaurant kitchen tickets and update preparation state. No access
to unrelated tenant data or owner-only settings.

### Cashier

View payable orders, generate invoices and record permitted payment
methods.

### Inventory Manager

Manage ingredients, suppliers, stock movements, recipes and low-stock
alerts.

### Customer

View a public restaurant menu, submit an order using a valid
table/session context and view permitted order status.

## Owner registration

1.  Validate owner and restaurant details.
2.  Enforce unique email and rate limits.
3.  Hash password with Argon2id.
4.  Verify email.
5.  Create user, restaurant, owner membership and Free subscription in
    one transaction.
6.  Commit all records together; roll back on failure.
7.  Send verification/onboarding email reliably after commit.

## Restaurant profile

Name, unique slug, restaurant type, address, phone, logo, timezone,
status and timestamps.

## Menu

Categories, items, descriptions, prices, images, dietary labels,
availability, variants and add-ons. Preserve item name and price
snapshots on order items.

## Tables and QR

Create/edit tables, generate unguessable QR tokens, rotate/revoke tokens
and manage dining sessions. QR tokens must not grant employee access.

## Orders

Support customer QR, waiter/POS and cashier-assisted orders. Lifecycle:
`PENDING → ACCEPTED → PREPARING → READY → SERVED → COMPLETED`, with
explicit cancellation/failure states. Calculate prices on the server.

## Kitchen

Create tickets for valid orders, show tenant-only tickets, support
accept/start/ready actions, and publish restaurant-scoped realtime
updates. Database state remains authoritative.

## Billing and payments

Generate invoices from persisted order data. Cash payment records can be
part of MVP. Online payment is later scope and must use server-side
creation, signature verification, webhooks and idempotency.

## Inventory

Ingredients, units, recipes, stock-in/out, wastage, adjustments,
purchase records and low-stock thresholds. Prevent invalid negative
stock with transactional conditional updates.

## Subscription

Every new restaurant receives the configured Free plan. Store plan
limits/features in the database and enforce them on the backend.

## Non-functional

Tenant isolation, RBAC, validation, transaction integrity, responsive
UI, safe logging, backups and automated tests.
