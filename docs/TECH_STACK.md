# Technology Stack Rules

## Core stack

### Backend

-   C++20
-   Drogon web framework
-   CMake
-   Drogon JSON support and ORM or parameterized SQL

### Database

-   MySQL 8
-   InnoDB
-   Foreign keys, unique constraints and indexes
-   Transactions for registration, orders, payments and stock

### Frontend

-   HTML5, CSS3 and JavaScript
-   React is optional for richer dashboards
-   Frontend calls the C++ backend through REST and WebSockets

### Realtime and security

-   Authenticated WebSockets for kitchen/order updates
-   JWT access tokens and rotating refresh tokens
-   Argon2id password hashing
-   HTTPS/TLS in deployed environments
-   Backend tenant membership and permission checks

### Development

-   Git, GoogleTest, Docker and Linux

## Optional integrations

Email provider, QR generation library, payment gateway, object storage
and Redis Pub/Sub when justified.

## Avoid

Do not replace the C++ backend with Node.js, introduce MongoDB as
primary storage, store plaintext passwords, hardcode secrets or add
infrastructure without a demonstrated requirement.

## Dependency review

Before adding a dependency, check necessity, maintenance, security,
licensing and whether the existing stack already solves the problem.

## Layering

Controllers parse requests and return responses. Validators check input.
Services implement workflows. Repositories encapsulate database access.
Middleware handles authentication, tenant context and request concerns.
Tests cover services and API behavior.
