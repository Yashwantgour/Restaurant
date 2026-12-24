# Task 6A Transaction and Concurrency Fix Report

**Date** 2026-12-21  
**Scope** POS-01 and OS-01 in the Windows Docker QA environment on `main`.

## Before the fixes

- **POS-01 / TX-COMMIT-01.** Phase 4 recorded intermittent HTTP 500 responses with `Database transaction retained external reference at commit`. The earlier implementation treated any extra transaction owner at commit as a leaked reference. Drogon can still hold a reference while its database I/O callback unwinds after a synchronous query returns. The same failure appeared in public order placement. [Phase 4 QA evidence](FINAL_QA_REPORT.md)
- **OS-01.** The earlier order path locked the idempotency lookup before inserting the key. A locking read of a missing key followed by concurrent inserts can deadlock under InnoDB. Phase 4 saw MySQL 1213 and passed only one of three five-request rounds. [Functional baseline](FUNCTIONAL_TEST_REPORT.md) · [InnoDB locks set by SQL statements](https://dev.mysql.com/doc/refman/8.0/en/innodb-locks-set.html)

## Changes

The working tree already contained callback-based commit synchronization, a weak transaction reference check, bounded deadlock retries around repository transactions, and an insert-first idempotency claim. Task 6A retained that work and completed the following changes.

| Files | Change |
|---|---|
| `include/repositories/Database.h`, `src/repositories/Database.cpp` | Use one ten-second deadline for commit acknowledgement. Release the application reference, allow Drogon’s temporary owner to drain, and wait for the callback before reporting success. If a reference still exists at the deadline, request rollback while holding it. A failed, unacknowledged, or already finished commit reports an error. An unacknowledged commit can have an unknown database outcome and is ineligible for automatic retry. |
| `include/repositories/OrderSqlHelper.h`, `src/repositories/OrderSqlHelper.cpp` | Claim the unique tenant-scoped key with a strict insert before taking business row locks. Handle only MySQL 1062 at the claim statement as a duplicate. End that transaction and read the winner’s committed result outside its old snapshot. Finalize exactly one pending idempotency row in the same transaction as the order. |
| `src/repositories/PublicOrderRepository.cpp`, `src/repositories/OrderRepository.cpp` | Replay matching requests and return HTTP 409 when the same key has a different payload. Retry the full operation in a fresh transaction on recognized deadlocks, with at most five attempts and jittered backoff. Remove the extra claim retry loop. |
| `src/repositories/BillingRepository.cpp` | Reviewed the existing Task 6A wrapping of billing writes in full-transaction deadlock retries. CASH payment creation locks the order before invoice and payment writes, settles both atomically, and returns after commit acknowledgement. |
| `tests/unit/test_foundation.cpp` | Cover a temporary reference that survives beyond the former one-second grace period, persistent reference rollback, double-commit rejection, callback failure, scope rollback, and retry limits. Confirm duplicate-key and unacknowledged-commit errors do not trigger a deadlock retry. |

[Drogon transaction lifecycle](https://github.com/drogonframework/drogon/wiki/ENG/ENG-08-2-Database-Transaction) · [InnoDB error handling](https://dev.mysql.com/doc/refman/8.0/en/innodb-error-handling.html)

## After the fixes

| Verification | Observed result |
|---|---|
| Clean backend build | `docker compose --progress plain build --no-cache backend` succeeded. The rebuilt backend and existing MySQL container both reported healthy. |
| Full C++ suite | Docker ran `ctest --test-dir build --output-on-failure`. **56/56 passed** in **11.92 seconds**. |
| POS-01 | **10/10** CASH payment races returned one HTTP 201 and one HTTP 409 `BILLING_CONFLICT` each. All ten immediate invoice reads returned `PAID`, and settled amounts matched the order totals. |
| OS-01 | **10/10** rounds passed. All 50 requests returned HTTP 201. In each five-request round, one request created the order and four returned `Idempotency-Replayed: true` with the same order ID. |
| MySQL persistence and integrity | All ten keys had one order, one dining session, one invoice, and one successful CASH payment. Database-wide checks found zero orphan or cross-tenant links for order items, invoices, payments, payment-to-invoice associations, and order-to-session associations. |
| Tenant isolation and rollback | Changed payload with the same key returned HTTP 409. The second tenant could use that same key independently. The second tenant could not read the first tenant’s invoice or public order (HTTP 404). A foreign-tenant item was rejected (HTTP 400), and its attempted key was rolled back. |
| Deadlocks and transaction timeouts | Backend logs showed zero deadlocks, lock-wait timeouts, commit timeouts, retained-reference failures, or failed commits. The InnoDB metrics `lock_deadlocks` and `lock_timeouts` and the Performance Schema counts for 1213 and 1205 were all zero at both checks. InnoDB reported no latest deadlock. |

The run used the existing QA MySQL container and new `task6a-f47c5aa3af-a` and `task6a-f47c5aa3af-b` workspaces. Verification tokens were inserted only for the newly registered QA users because the development email sender does not deliver messages. The API consumed those tokens normally. The fixture records were retained. No existing records were deleted, and no external payment gateway was called.

## Remaining verification limits

The live run exercised production repository code against the QA database. The bounded retry also has unit coverage for MySQL 1213, unrelated errors, and exhaustion. The live run did not deliberately induce a deadlock or drop the connection during COMMIT. Results here cover Task 6A. Prior QA does contain separate findings outside this task.
