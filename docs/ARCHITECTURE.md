# System Architecture

## High-level architecture

``` text
 Customer QR Web     Owner Dashboard     Kitchen Display
       |                    |                    |
       +--------------------+--------------------+
                            |
                     HTTPS REST / WebSocket
                            |
                  C++20 Drogon Backend
                            |
       +--------------------+--------------------+
       |                    |                    |
 Authentication       Tenant + RBAC        Business Services
                                            Menu / Orders
                                            Kitchen / Billing
                                            Inventory / Reports
                            |
                         MySQL 8
                            |
                     Background Workers
```

## Backend layout

``` text
backend/
  src/
    main.cpp
    controllers/
    middleware/
    services/
    repositories/
    models/
    validators/
    utils/
    config/
  include/
  migrations/
  tests/
  CMakeLists.txt
```

## Frontend layout

``` text
frontend/
  customer/
  owner/
  kitchen/
  waiter/
  cashier/
  shared/
```

## Request flow

Route → Authentication → Membership lookup → Trusted TenantContext →
Input validation → Permission check → Controller → Service →
Repository/transaction → Safe response.

Controllers remain thin; business rules belong in services.

## Tenant boundary

A restaurant is a tenant. Validate the access token, identify the user,
verify active membership, load role/permissions and construct a trusted
TenantContext. Every tenant-owned query must include the trusted
restaurant ID. A browser-supplied restaurant ID is not authorization.

## Registration workflow

``` text
Validate owner and restaurant
        |
Hash password
        |
BEGIN TRANSACTION
  Insert user
  Insert restaurant
  Insert owner membership
  Insert Free subscription
  Insert verification token
COMMIT
        |
Send onboarding/verification email
```

If a database write fails, roll back. Use a reliable outbox/background
job for email delivery if needed.

## Kitchen realtime flow

Persist order and ticket → Commit transaction → Publish tenant-scoped
event → Kitchen client receives notification → Chef updates ticket →
Persist status/history → Broadcast authorized update. On reconnect,
reload state from the database.

## Scaling and concurrency

Start with one backend instance. Add Redis Pub/Sub only when multiple
instances need shared event distribution. A C++ mutex is process-local;
use database transactions, constraints and conditional updates for
cross-process consistency.

## Deployment

Browser → HTTPS/Nginx → Drogon API → MySQL. Use TLS, backups, monitoring
and protected environment variables.
