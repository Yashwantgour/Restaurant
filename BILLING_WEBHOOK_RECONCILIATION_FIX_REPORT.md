# Task 6A.3 Payment Webhook Ordering and Reconciliation

## Root causes

The webhook previously used a globally unique event ID and compared only selected fields on replay. A later authenticated payload could reuse an identity with different content. Refunds without a recorded capture were rejected, and earlier failure events prevented later captures. Captures that lost to CASH or another ONLINE attempt left an event in the audit history without a durable compensation item.

## Event identity and transaction rules

The provider signature is verified against the exact request bytes before parsing. The parser rejects ambiguous JSON, validates the configured account and provider, and checks the provider's order and payment identifiers. Authenticated verification also requires the requesting tenant and payment to match the server-side binding. The service stores a SHA-256 digest of the exact authenticated bytes and a projection of the verified payment fields. Signatures, secrets, authorization headers and unrecognized event fields are excluded from new event records.

The database records identity as `(provider, provider_account_id, event_key)` using byte comparisons. An identical delivery returns the committed disposition. A different payload for the same identity returns HTTP 409 and records the conflicting digest once per identity and digest. An authenticated event with a known order that fails amount or currency validation records its rejected disposition. A corrected delivery requires its own event ID. Events rejected before authentication or tenant/account/payment binding do not reserve an identity.

The transaction locks order, invoice and payment before touching the event receipt or reconciliation item. Unique indexes serialize the same event or capture reference across requests, including requests that initially lock different orders. The receipt, financial state, reconciliation and audit changes commit before a successful response. Recognized deadlocks use a fresh transaction through the existing bounded retry wrapper. A failed or uncertain COMMIT is propagated. Provider redelivery can check the durable receipt. [MySQL InnoDB locking rules](https://dev.mysql.com/doc/refman/8.0/en/innodb-locks-set.html)

## Event transitions

| Authenticated event and current state | Financial state and reconciliation | HTTP result |
| --- | --- | --- |
| First matching capture, payable order, no settled attempt | Stores payment `SUCCEEDED`, invoice `PAID`, and reconciliation `SETTLED`. | 200 `SETTLED` |
| Failure on a pending attempt | Stores `FAILED`. A later matching capture can settle an eligible order. Late failure leaves confirmed settlement intact. | 200 `APPLIED` or `DUPLICATE` |
| Full refund before its capture | Links the refund event to a `PENDING` reconciliation item. The payment, order and invoice retain their state. | 200 `PENDING` |
| Capture arrives after its full refund, with the order still payable | Stores payment and order `REFUNDED`, invoice `VOID`, and reconciliation `RESOLVED` in one transaction. It skips paid-order completion. | 200 `RESOLVED` |
| Capture arrives after CASH, another ONLINE attempt, or cancellation won | Preserves the existing financial state and records the external capture, amount, currency and `REQUIRES_COMPENSATION`. If the corresponding refund was already confirmed, it records `RESOLVED`. | 409 when compensation is required, 200 when already refunded |
| Full refund after a matched capture | Voids the invoice only for the winning settlement. A refund for a losing capture resolves its reconciliation item without changing the winning payment, invoice or order. | 200 `RESOLVED` |
| Matching provider refund with inconsistent local settlement state | Retains refund evidence and leaves local financial state intact for `MANUAL_REVIEW`. | 200 `MANUAL_REVIEW` |
| Repeat delivery of an already processed identity | Replays the original disposition. A second refund event ID for an already refunded capture adds an audit receipt and leaves the single refund link intact. | Original status for exact event replay, 200 `DUPLICATE` for a redundant refund |
| Same provider/account/event ID, changed authenticated bytes | Stores a security conflict and preserves the original receipt and financial state. | 409 |
| Wrong account, cross-tenant verification, wrong currency or amount | Rejects the delivery. Authenticated evidence bound to the correct order that fails the financial checks remains in the event ledger. | 401, 404 or 400 as appropriate |

The status on an exact replay describes the stored event disposition. The payment and invoice in a successful response reflect their current state. A 200 `PENDING` confirms receipt of evidence and means the corresponding capture is still outstanding.

## Migration 008 and recovery

`008_payment_webhook_reconciliation.sql` changes `payment_events` in place, preserving its original IDs, payloads, timestamps and payment links. The replacement unique indexes scope provider events and retain uniqueness for local events. The security-conflict and reconciliation tables add payment, order and event foreign keys. A unique provider/account/capture key guards the reconciliation workflow. Previous migrations 006 and 007 remain intact.

Use one migrator with billing and webhook writers paused. Before applying the migration, review tenant-aware payment/event links and account-scoped provider bindings. The prior global event uniqueness makes the scoped backfill non-conflicting for consistent history. Apply through `scripts/migrate.sh`. Each DDL statement commits separately. The historical scope update, reconciliation backfill and 008 version marker share a transaction. [MySQL implicit commits](https://dev.mysql.com/doc/refman/8.0/en/implicit-commit.html)

| Verification result | Recovery |
| --- | --- |
| Legacy event schema and no 008 marker | Run the migration normally. |
| Scoped indexes exist, one or both tables are absent, and there is no 008 marker | Verify the event columns and indexes against migration 008, then rerun the same migration runner. It skips the completed ALTER and creates the missing tables. |
| All DDL exists and there is no 008 marker | Verify both table definitions, then rerun the migration to complete the transactional backfill and marker. |
| Marker and expected DDL exist | The migration runner skips 008. Review the reconciliation queue before reopening webhook traffic. |
| Unexpected schema or missing DDL with a recorded marker | Keep writers paused, inspect `SHOW CREATE TABLE` and the marker, and repair forward. Keep the new tables and event history if an application rollback is needed. |

Legacy normalized JSON does not retain exact request bytes. When enough historical fields match the payment binding, the migration imports the event into its provider scope. The first authenticated replay must match the complete stored legacy JSON using the supported event fields. That replay pins its exact digest for later deliveries. Records with unprovable bindings or unsupported historic payloads require manual review. Historical capture collisions across different payments are flagged `MANUAL_REVIEW` if the relevant evidence can be scoped.

## Reconciliation operations

Use the restricted operations database account to review open `payment_reconciliations` rows and their linked event IDs. `PENDING` waits for matching capture evidence. `REQUIRES_COMPENSATION` means confirmed external capture with no matching refund and no local winning settlement for that attempt. `COMPENSATION_PENDING` represents a verified external submission awaiting signed evidence. `MANUAL_REVIEW` requires a human review of the provider and local records. `RESOLVED` links capture and refund evidence. `SETTLED` records a matched winning capture awaiting any later refund.

For a compensation item, verify the provider account, capture ID, original currency and full amount against the provider's records. Check for an existing refund before arranging any external submission. Where an authorized provider workflow supports idempotency keys, use a stable key derived from the reconciliation ID for all retries. If submission is uncertain, keep the item pending and query the provider before retrying. Maintain an operator audit reference outside the webhook payload. Never record a successful refund from an operator assertion. Only matching authenticated full-refund evidence resolves the item in this application. The current backend has no refund-dispatch worker or gateway client.

## Files changed

- `src/repositories/BillingRepository.cpp` and `include/repositories/BillingRepository.h` implement receipt identity, transactional transitions and reconciliation.
- `src/services/BillingService.cpp`, `include/services/BillingService.h` and `src/controllers/BillingController.cpp` authenticate and project evidence, provide event disposition and avoid logging exception details from webhook handling.
- `migrations/008_payment_webhook_reconciliation.sql` adds the indexes, event metadata, conflict history and reconciliation queue.
- `tests/unit/test_billing.cpp` covers exact-byte authentication and parsing. `tests/integration/billing_webhook_reconciliation_qa.cjs` covers the migration, repository, HTTP and concurrency. The settlement and currency regressions now give corrected evidence its own event ID and expect capture after failure.

## Verification results

The clean build ran with `docker build --no-cache --progress plain -t restaurant-billing-webhook-qa:final -f docker/Dockerfile .` and exited 0. The new authentication test passed, including signature mismatch, repeated fields, trailing comma rejection and exclusion of extra fields from persistence. The failed and missing COMMIT acknowledgement test verified a single transaction attempt using a controlled test double.

```text
100% tests passed, 0 tests failed out of 63
Total Test time (real) = 22.61 sec
```

The isolated migration test ended the SQL client after the first ALTER. It verified a scoped index, absent new tables and an absent version marker. The full rerun completed the migration, and replaying the SQL again left the result intact. Original event fields, payment rows and provider bindings, invoice rows and the audit row count were preserved.

```text
historical_reconciliation    SETTLED                  34
historical_reconciliation    REQUIRES_COMPENSATION    50
historical_reconciliation    RESOLVED                  3
```

The repository ran through the actual HTTP backend on local Docker and MySQL. Ports 18080 and 18082 served independently signed provider accounts, and port 18081 served the production-mode backend with provider credentials disabled. All three health checks returned HTTP 200 with a connected database.

- Webhook and reconciliation fixture `billqa-6b03c1a4981e` passed **61 HTTP checks**. Eight simultaneous identical captures produced one first application and seven replays. Concurrent identity reuse across orders produced one HTTP 200 and one HTTP 409. Eight capture/refund races finished with order and payment `REFUNDED` and invoice `VOID`. The same event and capture IDs succeeded independently in a second provider account. Reusing one identity with changed bytes produced HTTP 409 and a durable record per conflicting digest.
- Settlement fixture `billqa-67ada9fe9db1` passed **87 grouped HTTP checks**. Its ten settled refunds totaled INR 1,255.00. The regression reported zero duplicate settlements, invalid invoice states, orphan or total mismatches, paid orders with an invalid successful-payment count, or second-tenant payments.
- Currency fixture `billqa-0a86820ff5ee` passed **26 HTTP checks**. INR remained the currency on historical invoices, captures and refunds after changing the restaurant profile to USD. CASH worked with ONLINE disabled.

```text
duplicate_successful_settlements    0
orphan_or_wrong_order_refs          0
orphan_events                      0
untracked_losing_captures           0
false_or_duplicate_refunds          0
cross_tenant_payments               0
```

The reconciliation fixture exercised authenticated capture after failure, early refund both with and without an intervening CASH settlement, compensation retry and resolution, and legacy replay. It simulated a verified manual submission by putting one fixture item into `COMPENSATION_PENDING`. No provider submission occurred. JavaScript syntax checks and `git diff --check` passed.

MySQL 8.0.46 reported migration markers `006`, `007`, `008` and zero orphan payments or events across the QA database. The first log probe's shell invocation changed the request bytes, so signature checking returned 401. A Node request resent the intended exact bytes and received HTTP 400 for missing event fields. An unauthorized verification request returned HTTP 401. The backend logs contained none of the tested signing secrets, signature, authorization header or raw-body credential marker.

## Remaining scope

The backend is configured for one provider account and signing secret per instance. Account-scoped uniqueness was exercised using separately configured instances sharing one isolated MySQL database. Events referencing unknown provider orders return 404 and cannot be associated with a tenant or payment. Losing-capture retries retain the recorded HTTP 409 disposition, so a future provider adapter must account for its provider's retry rules. Partial refunds, external compensation dispatch and provider-side idempotency behavior require a real-provider integration. QA used synthetic evidence, a controlled COMMIT test double and a migration client interrupted at a DDL boundary. Production, a server interruption during live COMMIT and the operator's external refund submission were outside this verification.
