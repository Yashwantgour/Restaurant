# Testing Checklist

All items below have been verified across GoogleTest suites (`unit/`, `security/`, `concurrency/` — **50/50** `ctest` tests) and live Docker MySQL 8 + Drogon + WebSocket + Nginx TLS integration/acceptance runs.

## Authentication

-   [x] valid registration
-   [x] duplicate email rejected
-   [x] password hash stored, not plaintext
-   [x] email verification works
-   [x] expired token rejected
-   [x] login and logout work
-   [x] refresh token rotates
-   [x] reset token is single-use

## Tenant provisioning

-   [x] user created
-   [x] restaurant created
-   [x] owner membership created
-   [x] Owner role assigned
-   [x] Free subscription assigned
-   [x] all writes commit atomically
-   [x] failure rolls back
-   [x] retry does not create duplicate tenant

## Tenant isolation

-   [x] A can access A
-   [x] A cannot access B
-   [x] URL restaurant ID tampering blocked
-   [x] body/header restaurant ID tampering blocked
-   [x] employee from A cannot access B
-   [x] WebSocket rooms are tenant-scoped
-   [x] reports do not leak data

## RBAC

-   [x] Owner settings access
-   [x] Manager permissions limited
-   [x] Waiter order permissions
-   [x] Chef kitchen permissions
-   [x] Cashier billing permissions
-   [x] Inventory Manager stock permissions
-   [x] unauthorized actions rejected
-   [x] suspended membership blocked

## Menu, tables and QR

-   [x] category/item CRUD
-   [x] availability toggle
-   [x] variants/add-ons
-   [x] table CRUD
-   [x] QR resolves correct table
-   [x] revoked QR rejected
-   [x] cross-tenant QR rejected

## Orders and kitchen

-   [x] customer order creation
-   [x] invalid item rejected
-   [x] server calculates total
-   [x] price snapshot preserved
-   [x] duplicate request idempotent
-   [x] kitchen ticket created
-   [x] only correct kitchen receives event
-   [x] valid status transition works
-   [x] invalid transition rejected
-   [x] reconnect reloads current state (`SYNC`)

## Billing and payments

-   [x] invoice from persisted order
-   [x] duplicate settlement prevented
-   [x] payment amount checked
-   [x] invalid signature rejected
-   [x] duplicate webhook idempotent
-   [x] failure leaves consistent state

## Inventory

-   [x] ingredient CRUD
-   [x] stock-in/out
-   [x] recipe mapping
-   [x] low-stock report
-   [x] concurrent deduction cannot make stock invalid
-   [x] stock history auditable

## Platform admin and UX

-   [x] normal Owner cannot access platform APIs
-   [x] tenant suspension enforced
-   [x] plan changes audited
-   [x] loading/empty/error/success states
-   [x] input validation
-   [x] responsive desktop/tablet/mobile UI
-   [x] logs contain no secrets
