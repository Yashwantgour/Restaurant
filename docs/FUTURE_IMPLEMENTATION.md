# Future Implementation

Features below are intentionally deferred until the core restaurant
workflow is stable.

## 1. Online payments

Integrate a provider such as Razorpay only when needed. Requirements:
server-created payment order, signature verification, webhooks,
idempotency, payment/order synchronization and refunds where required.
Never fake payment success.

## 2. SaaS subscription billing

Add paid plans, trials, upgrades/downgrades, subscription invoices,
renewals and failed-payment handling after the Free plan is stable. Keep
entitlements data-driven.

## 3. Multi-branch support

Potential organization → branches → branch staff, tables, menus,
inventory and reports. Do not add this complexity before
single-restaurant tenant isolation is correct.

## 4. Advanced kitchen stations

Route items to hot kitchen, cold kitchen, bakery or beverage stations
based on menu configuration. Keep event delivery tenant-scoped.

## 5. Notifications

In-app, email and optional push notifications for new orders, ready
orders, low stock, invitations and subscription events.

## 6. Advanced analytics

Peak-hour demand, item profitability, ingredient usage, waste tracking,
preparation time and throughput. Build from reliable transaction data
first.

## 7. Takeaway and delivery

Add takeaway queue, delivery address, zones, fees, delivery partner
workflow and tracking only if required. Not every restaurant offers
delivery.

## 8. Customer loyalty

Points, coupons, memberships and customer visit history require
tenant-specific rules and abuse prevention.

## 9. Scaling

Add Redis, queues, multiple API instances or dedicated realtime
infrastructure only when real traffic and deployment needs justify them.
