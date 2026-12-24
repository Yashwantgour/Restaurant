# Task 6A.2.1 Billing Currency and Signing Secret

## Root causes and fixes

Invoices lacked a stored currency. Invoice reads, provider validation and refund eligibility consulted the current restaurant profile. A profile update could relabel a receipt and cause valid INR capture or refund evidence to fail. Invoices now snapshot the configured currency at creation. Payment attempts copy that snapshot. Signed events must match the stored payment and invoice currencies and the amounts on the payment, invoice and order. Offline refunds record the original successful payment's amount and currency. Updating the restaurant profile affects new invoices. Invoice reads and receipts use the snapshot, and the tenant, order and invoice bindings remain in the billing queries.

The application and development Compose file supplied a predictable signing secret. Production Compose required a nonempty value, and the service used a 16-character length check. Both Compose files and the application now default to an empty secret. Startup rejects a configured account with a missing, predictable or reused account identifier as its secret in every environment. BillingService applies the same secret policy and requires a valid account identifier before enabling ONLINE. An unconfigured account allows CASH and disables ONLINE creation and signed-event processing. Invalid configuration logs name the setting and omit its value.

The policy requires at least 32 visible ASCII characters and 12 distinct characters after case folding. It rejects known placeholder markers, common sequences and repeating patterns. Use a provider-issued secret that meets the policy or a provider-compatible secret generated from 32 random bytes. A startup check can detect common weak values. Secret entropy still depends on how the credential was generated.

## Migration and recovery

`007_invoice_currency_snapshot.sql` adds `invoices.currency CHAR(3) CHARACTER SET ascii COLLATE ascii_bin NULL DEFAULT NULL`. The backfill accepts a single consistent uppercase, three-letter currency from `SUCCEEDED` or `REFUNDED` payments linked to the same tenant, order and invoice. It uses neither current restaurant currency nor pending payment attempts as evidence. Missing, conflicting or malformed evidence leaves the field `NULL`. Invoice JSON returns `currency: null` and receipts identify the missing currency. Billing mutations that require an unknown snapshot fail with HTTP 409. Historical reconciliation requires independent transaction evidence.

Use the existing migration runner with a single migrator. Pause billing writers during the migration and deploy the new backend after verifying the schema. Migration 006 remains applied with its provider bindings and unique indexes. Migration 007 changes invoice currency data and leaves payment records intact. MySQL commits `ALTER TABLE` separately. The backfill and 007 marker commit together in a subsequent transaction. [MySQL 8.0 implicit commits](https://dev.mysql.com/doc/refman/8.0/en/implicit-commit.html)

| Schema and version marker | Recovery |
| --- | --- |
| Column absent, no 007 marker | Apply pending migrations through `scripts/migrate.sh`. |
| Expected nullable `CHAR(3)` with `ascii_bin` collation and a `NULL` default, no 007 marker | Run the same migration runner. The guarded DDL skips column creation and the transaction resumes the backfill. |
| Expected column present, 007 recorded | Migration is complete. The runner skips it. Verify currency coverage and reconcile unresolved records as needed. |
| Unexpected column definition or 007 recorded with the column absent | Keep billing writes paused. Investigate the schema against the migration and repair forward before serving billing traffic. |

Rollback of the backfill transaction leaves the nullable column in place. Keep the column and existing payment history when recovering the application. The prior backend reads mutable profile currency and has weaker signing-secret validation, so keep billing traffic paused if the prior backend must be reinstated until a compatible build is ready.

## Test evidence

Clean build command `docker build --no-cache --progress plain -t restaurant-billing-currency-qa:local -f docker/Dockerfile .` exited 0. Docker ran the complete C++ suite, including the billing tests, startup secret validation, transaction acknowledgement, rollback and bounded deadlock retries.

```text
100% tests passed, 0 tests failed out of 62
Total Test time (real) = 22.72 sec
```

`DeadlockRetryTest.CommitFailuresDoNotStartAnotherTransaction` passed with a simulated negative acknowledgement and a simulated missing acknowledgement. Each case asserted exactly one execution of the transaction body. The test used a controlled ORM test double.

MySQL 8.0.46 in the isolated `restaurant-route-qa-db` container reported markers 006 and 007. The migration test ran the schema step in a client that ended before the backfill, verified the nullable column and missing marker, then ran the full migration. A subsequent replay preserved the resulting snapshots. The test compared all existing payment rows and provider bindings before and after both runs.

```text
Interruption after DDL => column present, 007 absent, four fixture currencies NULL
Resume and harmless replay => INR, NULL, NULL, NULL; all existing payments and bindings unchanged
Migration fixture billqa-72a6c4ed981b retained.
```

The currency suite ran against local Docker HTTP on port 18080, with the provider-disabled production configuration on port 18081. The independent strong-secret production startup was on port 18082. All three health endpoints returned HTTP 200 with a connected MySQL database.

| Currency and access checks | Observed result |
| --- | --- |
| Issue invoice, settle CASH, start ONLINE | 200 INR, 201 INR, 201 INR pending |
| Change restaurant profile, read existing invoice and payment, issue a new invoice | 200 USD, 200 INR, 200 INR, 200 USD |
| Refund original CASH payment after profile change | 200 INR, payment `REFUNDED`, invoice `VOID` |
| Signed capture in USD or for the wrong amount | 400 each |
| Signed capture and signed refund in original INR | 200 INR each |
| Second tenant reads an invoice or payment, or attempts a refund | 404 each |
| Legacy unambiguous, missing, ambiguous and pending-only invoices | 200 INR, then 200 JSON `null` for each unresolved case |
| Create payment or change a discount on unresolved invoice | 409 each |
| Second tenant reads a legacy invoice | 404 |
| Production without provider credentials | Health 200, ONLINE 400, webhook 401, CASH 201 USD |

```text
settlement                REFUNDED    VOID    INR    REFUNDED    INR    125.50
settlement                REFUNDED    VOID    INR    REFUNDED    INR    125.50
settlement                PAID        PAID    USD    SUCCEEDED   USD    125.50
refund_currency           INR
refund_currency           INR
wrong_tenant_payments     0
missing_or_mismatched     0
duplicate_settlements     0
Fixture billqa-3018a6be013f retained. 26 HTTP checks passed.
```

Seven isolated production startup fixtures exited 1 with the generic configuration error. The inputs covered an empty value, the prior example, a placeholder, a predictable sequence, whitespace, the prior development default and a periodic string. Captured output contained none of the nonempty fixture credentials. Strong-secret production startup and local billing HTTP regression logs also contained no signing credential. The startup cases used the built Docker image.

The existing settlement integration suite exercised eight rounds per race category, late capture after CASH, duplicate delivery, competing ONLINE attempts, refund versus losing capture and excessive refund amount rejection. The rerun reported the following results.

```text
refund_events                 10    1255.00
duplicate_settlements          0
invalid_invoice_state          0
orphans_or_total_mismatches    0
invalid_success_count          0
other_tenant_payments          0
Fixture billqa-0d7fffa2bbe1 retained. 87 HTTP regression checks passed.
```

A Node DOM fixture exercised the actual cashier receipt renderer with INR, USD, and unknown currency. The amounts used the stored currency when present, and the unknown receipt displayed `Historical invoice currency is unavailable.` without a currency label. JavaScript syntax checks, `git diff --check` and `docker compose config --quiet` for both Compose files with `.env.example` passed.

## Verification scope

Provider evidence was synthetic. Testing used isolated local Docker containers and MySQL, and the receipt was checked with a DOM fixture. No external charges or refunds, production deployment, gateway integration or browser print behavior were tested. QA records were retained. Migration 006 was not rerun. Task 6A.3 remains open for provider event namespacing, webhook replay and out-of-order handling, and external reconciliation.
