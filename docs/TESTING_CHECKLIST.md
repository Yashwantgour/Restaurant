# Testing Checklist

## Authentication

-   [ ] valid registration
-   [ ] duplicate email rejected
-   [ ] password hash stored, not plaintext
-   [ ] email verification works
-   [ ] expired token rejected
-   [ ] login and logout work
-   [ ] refresh token rotates
-   [ ] reset token is single-use

## Tenant provisioning

-   [ ] user created
-   [ ] restaurant created
-   [ ] owner membership created
-   [ ] Owner role assigned
-   [ ] Free subscription assigned
-   [ ] all writes commit atomically
-   [ ] failure rolls back
-   [ ] retry does not create duplicate tenant

## Tenant isolation

-   [ ] A can access A
-   [ ] A cannot access B
-   [ ] URL restaurant ID tampering blocked
-   [ ] body restaurant ID tampering blocked
-   [ ] employee from A cannot access B
-   [ ] WebSocket rooms are tenant-scoped
-   [ ] reports do not leak data

## RBAC

-   [ ] Owner settings access
-   [ ] Manager permissions limited
-   [ ] Waiter order permissions
-   [ ] Chef kitchen permissions
-   [ ] Cashier billing permissions
-   [ ] Inventory Manager stock permissions
-   [ ] unauthorized actions rejected
-   [ ] suspended membership blocked

## Menu, tables and QR

-   [ ] category/item CRUD
-   [ ] availability toggle
-   [ ] variants/add-ons
-   [ ] table CRUD
-   [ ] QR resolves correct table
-   [ ] revoked QR rejected
-   [ ] cross-tenant QR rejected

## Orders and kitchen

-   [ ] customer order creation
-   [ ] invalid item rejected
-   [ ] server calculates total
-   [ ] price snapshot preserved
-   [ ] duplicate request idempotent
-   [ ] kitchen ticket created
-   [ ] only correct kitchen receives event
-   [ ] valid status transition works
-   [ ] invalid transition rejected
-   [ ] reconnect reloads current state

## Billing and payments

-   [ ] invoice from persisted order
-   [ ] duplicate settlement prevented
-   [ ] payment amount checked
-   [ ] invalid signature rejected
-   [ ] duplicate webhook idempotent
-   [ ] failure leaves consistent state

## Inventory

-   [ ] ingredient CRUD
-   [ ] stock-in/out
-   [ ] recipe mapping
-   [ ] low-stock report
-   [ ] concurrent deduction cannot make stock invalid
-   [ ] stock history auditable

## Platform admin and UX

-   [ ] normal Owner cannot access platform APIs
-   [ ] tenant suspension enforced
-   [ ] plan changes audited
-   [ ] loading/empty/error/success states
-   [ ] input validation
-   [ ] responsive tablet UI
-   [ ] logs contain no secrets
