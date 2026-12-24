# Task 6A.2 One Settlement Per Order

## Task 6A.2.1 follow-up

Invoices now record their original currency. Migration 007 recovered it only from unambiguous settled payment evidence, and unresolved historical invoices expose an unknown currency. A configured provider account requires a strong private signing secret at startup. Local verification passed 62 C++ tests, 26 currency and configuration HTTP checks, and all 87 grouped settlement regression checks. The results below are the earlier Task 6A.2 run. [Currency and signing secret fix report](BILLING_CURRENCY_AND_SECRET_SECURITY_FIX_REPORT.md)

## Root cause and rules

Payment creation checked whether the invoice was paid. ONLINE verification and callbacks checked only the status of their own payment attempt. An ONLINE attempt left pending by a successful CASH payment could therefore settle the same order again. The refund paths could then void the invoice even when another payment remained successful.

- Settlement and refund paths lock the tenant’s order first, then the invoice and the payment rows. CASH, CARD, and UPI record offline settlement. An ONLINE capture can settle only a payable order with an issued invoice and no existing successful or refunded settlement. The application also checks payment records when order or invoice flags disagree. [InnoDB locking reads](https://dev.mysql.com/doc/refman/8.0/en/innodb-locking-reads.html)
- ONLINE attempts are created as `PENDING` for the server-configured `PAYMENT_PROVIDER_ACCOUNT_ID`. The webhook and authenticated verification endpoint share the same signed-event handler. The event must identify the configured provider and account, its provider order and payment references, and the confirmed amount and currency. The amount must match the attempt, invoice, and order. The browser’s earlier two-ID verification payload cannot establish that evidence.
- A capture for a losing attempt returns HTTP 409. The attempt and signed `payment.capture_conflict` event remain available for reconciliation. A failed event can transition `PENDING → FAILED`. Neither flow invents a payment status or calls a provider. Repeated delivery of the same valid event returns the committed result, and a repeated losing capture still conflicts.
- A full refund must target the sole successful payment for a paid order and invoice. A local refund records the full offline amount. An ONLINE refund requires a signed provider confirmation for the full captured amount. Partial refunds and reopening a refunded order for a new payment are outside this flow. Payment, invoice, order, event, and audit changes commit together before success is returned.
- The existing transaction wrapper still retries only recognized deadlocks with a fresh transaction per attempt. A failed or unacknowledged COMMIT is returned as an error without retrying.

## Database and compatibility

Migration `006_billing_provider_account.sql` adds a nullable account binding and unique account-scoped provider order and capture indexes. It was applied to the existing isolated QA database. Existing rows are kept. Older ONLINE attempts without an account binding fail closed and need reconciliation. Offline payment and full offline refund requests retain their existing contract. The order-level invariant is enforced by the shared repository lock protocol. The migration does not rewrite or repair historical settlements.

For the simulated provider contract, configure `PAYMENT_PROVIDER_ACCOUNT_ID` with the trusted event signing secret. `POST /api/v1/payments/webhook` authenticates the exact raw JSON using `X-Payment-Signature`. `POST /api/v1/payments/verify` takes `paymentId`, `providerEvent` as the exact signed JSON string, and `signature`, and additionally checks the requesting tenant and payment. The signed event includes `eventId`, `eventType`, `provider`, `providerAccountId`, `providerOrderId`, `providerPaymentId`, `amount` as a decimal string, and `currency`. This contract is for a trusted event source or adapter. It does not implement a live gateway.

## Local QA results

The live suite used the rebuilt backend on loopback and isolated MySQL fixtures under `billqa-9a671593d1c4`. The first run stopped because the test expected a false replay flag where the serializer omits it. The corrected full run passed **87 grouped HTTP checks**. All attempted fixture records were retained.

| Regression | Observed result |
|---|---|
| CASH success and duplicate | HTTP 201 then 409. Two simultaneous CASH requests also produced 201 and 409. |
| CASH wins with ONLINE pending | CASH 201. Late verify and webhook both returned 409. Refunding the losing pending payment returned 409. |
| CASH versus ONLINE verification | 8/8 races returned CASH 201 and verify 409. |
| CASH versus ONLINE webhook | 8/8 races returned CASH 409 and webhook 200. |
| Two pending ONLINE attempts | 8/8 concurrent pairs returned one capture 200 and one 409. |
| Concurrent refund and losing capture | 8/8 rounds returned refund 200 and capture 409. A simultaneous duplicate offline refund returned 200 and 409. |
| Provider evidence and isolation | Wrong amount and currency returned 400. Wrong provider or account returned 401. Cross-tenant create, verify, and refund returned 404. The old browser verification payload returned 400. |
| Webhook replay, failure, and ONLINE refund | A concurrent webhook and verification of the same capture returned two 200s with exactly one replay. A signed failure returned 200 and blocked later verification and refund with 409. Local ONLINE refund returned 409. An excessive signed refund returned 400. A valid full signed refund and its replay each returned 200. |

| MySQL check for the completed fixture | Result |
|---|---:|
| Orders paid with one valid paid invoice each | 26, totaling INR 3,263.00 |
| Orders refunded with void invoices | 10, totaling INR 1,255.00 |
| Matched signed ONLINE captures, including the subsequently refunded capture | 17, totaling INR 2,133.50 |
| Audited losing capture events | 26 |
| Duplicate settlements or paid invoices | 0 |
| Invalid invoice states, orphan or total mismatches, paid orders without exactly one successful payment | 0 |
| Payments in the second fixture tenant | 0 |

The QA database also returned zero orphan payments and zero orphan payment events in tenant-aware joins across all fixtures. The final Docker build passed **61/61 C++ tests** in 22.08 seconds. The new test exercised both a negative commit callback and a COMMIT with no acknowledgement, and verified one attempt in each case. The suite used synthetic signatures and made no gateway calls, real charges, or real refunds. It did not interrupt a live MySQL COMMIT.

## Files changed

- Billing API and implementation: `include/repositories/BillingRepository.h`, `include/services/BillingService.h`, `src/repositories/BillingRepository.cpp`, `src/services/BillingService.cpp`, and `src/controllers/BillingController.cpp`.
- Configuration and migration: `.env.example`, `docker-compose.yml`, `docker-compose.prod.yml`, `include/config/AppConfig.h`, `src/config/AppConfig.cpp`, `src/main.cpp`, and `migrations/006_billing_provider_account.sql`.
- Tests: `tests/integration/billing_settlement_qa.cjs`, `tests/unit/test_billing.cpp`, `tests/unit/test_foundation.cpp`, `tests/concurrency/test_concurrency_audit.cpp`, and `tests/security/test_security_audit.cpp`.
- QA documentation: `FUNCTIONAL_TEST_REPORT.md`, `FINAL_QA_REPORT.md`, and `docs/CHANGELOG.md`.
