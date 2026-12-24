# Task 6A.9 — Address the independent billing audit

Work in the existing Restaurant SaaS repository. Use [the independent audit](BILLING_INDEPENDENT_SECURITY_AUDIT_REPORT.md) as the finding register and verify every cited control against the current implementation before changing it. Preserve the working tree, existing reports, applied migration files, historical financial records and all unresolved reconciliation items. Use new isolated QA databases and synthetic provider and mail fixtures. Use production credentials or services only in a separately authorized rollout.

## Release blockers

1. **H1 — Reject public and weak signing keys.** Remove usable secrets from examples and reject sample, weak and reused production keys before serving traffic. Preserve the supported session lifecycle and document rotation and revocation. Test production startup with the shipped placeholders and independently generated keys.
2. **H2 — Implement the native provider contract.** Keep provider checkout disabled until the release can bind actual provider-created order identifiers. Verify a native webhook on its exact bytes before normalization and bind identity, provider account, tenant, currency, amount, capture and refund references. Keep a durable distinction between delivery acknowledgment and financial disposition. Exercise documented payload shapes, currency unit conversion, duplicate delivery, refunds, out-of-order capture and safe checkout retries with synthetic or approved provider test fixtures.
3. **H3 — Enforce separate authority for credentials and financial evidence.** Split the shared capabilities for identity writes, receipt attestation and finance. Require a verifiable, scoped attestation at the financial boundary. Validate the current staff member, tenant status and exact billing permission in staff financial operations. Preserve immutable receipt evidence and negative tests for cross-tenant access and incompatible capture/refund proof.
4. **H4 — Deliver account email through a production transport.** Implement auditable delivery and retry with sanitized telemetry. Verify registration, invitation acceptance and password reset end to end through a controlled mailbox. Show that role removal and tenant suspension take effect for already-issued sessions.
5. **H5 — Make financial totals currency-aware.** Return separate amounts for stored currencies in reports and exports. Retain a visible bucket for unknown historical currencies. Test a profile currency change across payments, refunds, and report periods, including a mixed-currency response.

## Remaining findings

- **M1.** Limit the lifespan of readiness decisions and revalidate after database reconnect or verification failure. Demonstrate both startup rejection and loss of readiness after a healthy process observes drift or loses verification. Preserve HTTP 200 liveness and HTTP 503 readiness and billing routes under failure.
- **M2.** Make public financial routines atomic or require an enforceable transaction contract. Keep order → invoice → payment locking, enforce permitted transitions with exact evidence, and include actor audit in the transaction. Cover late failures, concurrent refund/capture and commit ambiguity.
- **M3.** Reserve account-scoped event identity and exact digest before attempting order resolution. Test conflicting deliveries in both bound/unbound orders and concurrently. Preserve links from review and reconciliation records.
- **M4.** Add verified recovery for a 006 DDL/marker interruption using forward-safe tooling. Serialize migration execution, validate applied definitions and maintain migration fingerprints. Make account provisioning recoverable. Rehearse partial migration and provisioning in fresh QA databases.
- **M5.** Narrow schema-wide reads and move protected financial audit recording behind a validated append path. Fence order-item mutations after billing line snapshots are fixed. Verify that historical invoices and audit records remain consistent.
- **M6.** Add tenant-scoped idempotency for online initiation and reuse the bound provider order for identical retries. Retain deliberate new attempts and prove that losing captures remain separately reconcilable.
- **L1.** Remove root credentials from health-check arguments and sanitize health diagnostics. Verify logs and process telemetry with synthetic credentials.

## Verification and handoff

Run a clean Docker build, the full C++ suite, isolated production-mode privilege checks, provider and mail contract fixtures, settlement/refund and currency regression tests, readiness tampering and drift tests, migration recovery checks, and `git diff --check`. Record actual outcomes and any skipped scenarios. Compare the historical reconciliation inventory before and after the forward migration and keep any item open until verified compensation evidence supports its transition. Produce a new fix report and hand the release back for independent review.
