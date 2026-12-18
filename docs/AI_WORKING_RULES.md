# AI Working Rules

This repository should be understandable and safely extendable by
another AI coding agent.

## Before coding

Read `README.md`, `PROJECT_REQUIREMENTS.md`, `TECH_STACK.md`,
`ARCHITECTURE.md`, `IMPLEMENTATION_ROADMAP.md` and the relevant
feature/database/API/security documents. Then inspect the actual
repository.

## Never assume

-   a UI screen means a feature is complete
-   dummy restaurant/order data is acceptable in production
-   frontend authorization is enough
-   every user is an Owner
-   all restaurants have identical plan limits
-   all restaurants offer delivery or online payment
-   WebSocket events are authoritative state
-   a C++ mutex protects multiple processes
-   a new dependency is automatically acceptable

## Data rules

Production flows use real database records. Mock data is allowed only
for isolated UI development, automated tests or explicitly requested
demos. Do not silently leave fake data in production.

## Coding rules

Prefer small reusable components, thin controllers, clear services,
repository separation, centralized error handling, validation,
parameterized SQL, transactions, meaningful names and predictable
responses.

Avoid giant controllers, duplicated SQL, hardcoded secrets, business
logic in UI, missing tenant filters and unnecessary abstractions.

## Tenant security

Resolve access from authenticated membership. Never trust
client-supplied restaurant ID as authorization. Scope every tenant
query, validate related record ownership and keep WebSocket rooms
tenant-specific. Test cross-tenant access attempts.

## UI rules

Important async screens need loading, success, empty and error states.
Forms need validation, disabled submit while processing and
understandable errors. Kitchen screens prioritize readability and quick
actions.

## Payment rules

Create and verify payments server-side, process webhooks and use
idempotency. Never trust client-only payment status.

## Realtime rules

Persist business state before publishing events. Database remains
authoritative. Add a shared event broker only when multiple backend
instances require it.

## Change rules

Inspect existing implementation, preserve working behavior, update
related docs after architecture changes, test affected paths and avoid
unrelated refactors.

## Documentation

Major decisions update README, architecture, stack, related
schema/API/roadmap files and CHANGELOG.

## Completion report

Report implementation, changed files, database migrations, required
environment variables, tests/results, known limitations and next phase.
