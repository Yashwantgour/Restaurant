# Feature Specification

## MVP

### Authentication

Signup, email verification, login/logout, refresh tokens, password
reset, profile, restaurant selection and automatic tenant provisioning.

### Restaurant workspace

Restaurant profile, logo, contact details, timezone, settings and
employee list.

### Employee and roles

Invite employees, assign role, activate/deactivate membership and
enforce permissions in backend.

### Menu

Categories, items, descriptions, prices, images, variants, add-ons and
availability controls.

### Tables and QR

Table management, QR generation/rotation and dining sessions.

### Customer ordering

Public menu, table/session validation, cart, order submission,
server-side pricing and order status.

### Kitchen Display System

Live ticket queue, accept/start/ready workflow, order history and
reconnect synchronization.

### POS, billing, and payment webhooks

Waiter-assisted POS order entry, cashier checkout queue, server-calculated
invoices with discounts/GST, multi-method payment settlement (Cash, Card, UPI,
Online), HMAC-SHA256 webhook verification (`X-Payment-Signature`), payment
history, and full/partial void refunds.

### Subscriptions and quotas

Free starter plan provisioned automatically on owner signup, Starter/Pro plan
catalog, live employee/table/menu usage tracking, atomic upgrades, downgrade
quota checks, renewals, lazy expiry fallback, and cancellation to Free.

### Inventory

Ingredients, recipe ingredient mapping, configurable order lifecycle stage
deduction (`PLACED`/`ACCEPTED`/`PREPARING`/`READY`/`SERVED`/`COMPLETED`),
duplicate-deduction guard, cancellation restoration, low-stock alerts,
suppliers, purchase orders, and stock ledger history.

### Reports

Daily/weekly/monthly sales trends, top items, category-wise sales, payment
breakdowns, cancelled order tracking, and inventory consumption reports.

### Platform admin

Restaurant counts, active/suspended tenants, plan catalog management,
immutable audit logs, and platform health strictly gated by `SUPER_ADMIN`.

## Future Enhancements

-   Multi-branch restaurant organizations and centralized kitchen routing.
-   Production SMTP/SMS provider delivery adapter (replacing dev log sender).
-   Takeaway and delivery dispatch workflows.
-   Customer loyalty, coupons, and reward points.
-   Redis Pub/Sub adapter for multi-instance WebSocket scaling.

## Product principles

Keep screens clear and operationally fast. Kitchen screens need readable
tickets and clear status controls. Support desktop/tablet layouts,
role-aware navigation and loading/empty/success/error states. Never show
another tenant's data.
