# Security Requirements

## Authentication

Use Argon2id password hashing. Never store plaintext passwords. Validate
JWT signature, expiry and token type. Use short-lived access tokens and
rotating refresh tokens. Revoke refresh tokens on logout and password
reset. Rate-limit authentication endpoints.

## Tenant authorization

Authentication identifies the user; authorization decides whether the
user can perform an action for a restaurant. Verify current active
membership, resolve trusted tenant context, check permissions and scope
every query by `restaurant_id`. Never trust a client-supplied restaurant
ID, role or owner flag. Consider 404 for inaccessible tenant resources.

## Database

Use parameterized queries or safe ORM binding, least-privilege
credentials, transactions, foreign keys and tenant-aware relationships.
Back up data and test restoration. Do not expose SQL or database errors
to clients.

## API

Use HTTPS/TLS, input validation, restricted CORS, rate limiting,
request-size limits, secure headers and safe error responses. Do not log
passwords, tokens or payment secrets.

## QR and public access

Use cryptographically random or signed QR/session tokens. Store token
hashes where practical. Support rotation/revocation. Validate
restaurant/table/session association. QR access must not grant employee
privileges.

## Payments

Create payment orders server-side, verify signatures, verify webhooks
and use idempotency. Never trust a frontend success flag or store card
data unnecessarily.

## Business integrity

Use transactions for orders, payments and stock changes. Conditional
stock updates must prevent invalid negative quantities. Validate state
transitions and record audit/history entries.

## Secrets

Keep database credentials, JWT keys, email credentials and payment
secrets in environment variables or a secret manager. Never commit
`.env` or expose backend secrets in frontend bundles.

## Checklist

-   [ ] Argon2id configured
-   [ ] JWT validation and refresh rotation
-   [ ] email verification
-   [ ] active membership and RBAC checks
-   [ ] all tenant queries scoped
-   [ ] tenant-aware foreign keys reviewed
-   [ ] prepared statements used
-   [ ] rate limits and CORS configured
-   [ ] HTTPS enabled
-   [ ] QR token tests pass
-   [ ] payment/webhook verification tested if enabled
-   [ ] secrets excluded from Git and logs
-   [ ] backup restoration tested
