# API Specification

Base path: `/api/v1`. Protected endpoints require a valid access token,
active restaurant membership and the relevant permission. Tenant context
is resolved server-side.

## Authentication

``` text
POST /auth/register
POST /auth/verify-email
POST /auth/login
POST /auth/refresh
POST /auth/logout
POST /auth/forgot-password
POST /auth/reset-password
GET  /auth/me
```

## Restaurants

``` text
GET   /restaurants
POST  /restaurants
GET   /restaurants/:restaurantId
PATCH /restaurants/:restaurantId
GET   /restaurants/:restaurantId/settings
PUT   /restaurants/:restaurantId/settings
```

## Employees

``` text
POST   /employees/invite
GET    /employees
GET    /employees/:memberId
PATCH  /employees/:memberId/role
PATCH  /employees/:memberId/status
DELETE /employees/:memberId
```

## Menu

``` text
GET    /menu/categories
POST   /menu/categories
PATCH  /menu/categories/:categoryId
DELETE /menu/categories/:categoryId
GET    /menu/items
POST   /menu/items
GET    /menu/items/:itemId
PATCH  /menu/items/:itemId
DELETE /menu/items/:itemId
PATCH  /menu/items/:itemId/availability
```

## Tables and QR

``` text
GET    /tables
POST   /tables
PATCH  /tables/:tableId
DELETE /tables/:tableId
POST   /tables/:tableId/qr-code
POST   /tables/:tableId/qr-code/rotate
POST   /tables/:tableId/sessions
POST   /sessions/:sessionId/close
```

## Public customer

``` text
GET  /public/restaurants/:slug/menu
POST /public/restaurants/:slug/table-session
POST /public/restaurants/:slug/orders
GET  /public/restaurants/:slug/orders/:orderId
```

Validate restaurant status, menu availability, table/session token and
rate limits. Do not expose employee/private data.

## Orders

``` text
GET   /orders
POST  /orders
GET   /orders/:orderId
PATCH /orders/:orderId/status
POST  /orders/:orderId/cancel
```

Validate every status transition server-side.

## Kitchen

``` text
GET   /kitchen/tickets
GET   /kitchen/orders
GET   /kitchen/tickets/:ticketId
POST  /kitchen/tickets/:ticketId/start
POST  /kitchen/tickets/:ticketId/ready
PATCH /kitchen/tickets/:ticketId/status
WS    /ws/kitchen
WS    /api/v1/ws/kitchen
```

## Waiter

``` text
GET   /waiter/dashboard
GET   /waiter/tables
PATCH /waiter/tables/:tableId/status
GET   /waiter/orders
GET   /waiter/orders/ready
POST  /waiter/orders/:orderId/serve
WS    /ws/waiter
WS    /api/v1/ws/waiter
```

## Billing and payments

``` text
GET  /billing/orders
POST /billing/orders/:orderId/invoice
GET  /billing/orders/:orderId/invoice
GET  /payments
POST /payments/create
POST /payments/verify
POST /payments/webhook
POST /payments/:paymentId/refund
GET  /payments/:paymentId
```

Online payment integration is a later phase. Verify signatures and
webhook authenticity server-side; process events idempotently.

## Inventory

``` text
GET    /inventory
PATCH  /inventory/settings
GET    /inventory/ingredients
POST   /inventory/ingredients
PATCH  /inventory/ingredients/:ingredientId
GET    /inventory/low-stock
GET    /inventory/transactions
POST   /inventory/transactions
POST   /inventory/recipes
GET    /inventory/recipes/:menuItemId
PUT    /inventory/recipes/:menuItemId
DELETE /inventory/recipes/:menuItemId/:ingredientId
GET    /inventory/suppliers
POST   /inventory/suppliers
PATCH  /inventory/suppliers/:supplierId
GET    /inventory/purchase-orders
POST   /inventory/purchase-orders
POST   /inventory/purchase-orders/:poId/receive
POST   /inventory/purchase-orders/:poId/cancel
```

## Reports

``` text
GET /reports/overview
GET /reports/sales
GET /reports/sales/daily
GET /reports/sales/weekly
GET /reports/sales/monthly
GET /reports/top-items
GET /reports/products
GET /reports/categories
GET /reports/payments
GET /reports/orders
GET /reports/inventory
```

## Subscriptions

``` text
GET  /subscription-plans
GET  /subscriptions/plans
GET  /subscriptions/current
GET  /subscriptions/usage
POST /subscriptions/upgrade
POST /subscriptions/renew
POST /subscriptions/cancel
```

## Platform admin

``` text
GET   /admin/overview
GET   /admin/restaurants
GET   /admin/restaurants/:restaurantId
PATCH /admin/restaurants/:restaurantId/status
GET   /platform/overview
GET   /platform/restaurants
GET   /platform/restaurants/:restaurantId
PATCH /platform/restaurants/:restaurantId/status
GET   /platform/metrics
GET   /platform/plans
POST  /platform/plans
PATCH /platform/plans/:planId
GET   /platform/audit-logs
```

Require a platform-level Super Admin role.

## Realtime events

`NEW_ORDER`, `ORDER_ACCEPTED`, `ORDER_PREPARING`, `ORDER_READY`,
`ORDER_SERVED`, `ORDER_CANCELLED`. Authenticate WebSocket connections
and authorize restaurant rooms. Never broadcast tenant data globally.

## API rules

Validate input, authenticate, authorize, enforce tenant scope, use safe
database access, return consistent HTTP status codes, provide safe
errors, log unexpected failures without secrets and use idempotency for
retry-sensitive operations.
