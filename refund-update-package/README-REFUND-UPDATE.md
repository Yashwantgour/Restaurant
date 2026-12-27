# Refund approval update (migration 015) — validation required

This source overlay is based on the exact Restaurant-source-update.zip supplied by the operator. It is not a production-tested release.

## Changes
- Payment History invoice and receipt actions replace the direct refund action. Only rows with an invoice have receipt actions. Each action fetches the selected row's invoice.
- Separate Refund Requests section. Reason mandatory. Active cashier, owner or manager with refund request permission may submit a full offline refund request.
- Owner / manager with the dedicated approval permission may approve or reject **another** user's request. A rejected request may be resubmitted as a fresh request ID. Approving records an offline refund only after actual customer repayment has been confirmed; it does not send bank funds.
- The legacy POST /payments/{id}/refund cannot mutate a payment. DB migration 015 adds a protected refund request table, definer routines, explicit transaction boundaries, and a trigger requiring independent approval before a successful offline payment may change to REFUNDED. Online provider-signed reconciliation stays on the existing path.
- Dedicated request/approval permissions, audit events, existing tenant scoping, original invoice currency and settlement checks. No existing payment or restaurant rows are deleted or backfilled.
- Owner and Manager receive approval permission by default; Cashier can request only. Self-approval is forbidden even for Owner. Two different active users are necessary.

## Stage 1: verify and build without touching the running database
1. Extract this package outside the project. In PowerShell, cd to the actual Restaurant project root.
2. Run the package's apply-refund-update.ps1 via its absolute path.
   It checks the source hashes from the upload before copying, and saves original files to a source backup directory. If any hash differs, stop; do not bypass the check.
3. Run:
   `powershell -ExecutionPolicy Bypass -File .\scripts\prepare-refund-catalog.ps1`
   This starts a randomly named disposable MySQL container using the exact installed main MySQL image, no host port and no connection to the main network. It applies migrations to a new empty database, checks every original 014 catalog pin, tests approval/rejection/direct-refund blocking/self-approval/duplicate/replay against synthetic records, generates new independent pins only if all checks pass and removes its own isolated container. DO NOT replace the catalog with values from the live database.
4. Run `docker compose config --quiet` and `docker compose build backend billing_catalog`.
   CMake fails closed if the 015 catalog pins have not been prepared. Dockerfile runs the C++ unit test suite.
5. Stop and inspect the results. Send the full preflight/build output (no secrets) before applying migration 015 or changing grants on the main database.

## Stage 2: main database rollout (only after Stage 1 passes)
Take a new database backup and verify it. Quiesce all main application writers, including the backend and catalog. Verify there is no other writer connected to the main database. Use scoped migrator to apply migration 015 using scripts/migrate.sh, temporarily enabling and restoring the current log_bin_trust_function_creators value as required for trigger creation. Grant EXECUTE on the two new procedures to the existing restaurant_billing account (no additional table write privileges), following docker/billing-grants.conf. The independent catalog verifier must pass after rebuild and before reopening application traffic. Use exact preflight-generated pins. Do not use the old image after migration; it lacks the new approval paths. Do not remove previous triggers or permissions to fix a readiness failure. Forward-repair or restore from a verified backup after deliberate recovery review.

## Validation required
JavaScript syntax was checked in the authoring workspace. Docker, MySQL 8.0 and the complete C++ build toolchain were unavailable in that workspace, so actual migration, compile, SQL smoke, browser print rendering and integration suites still need to run in the operator's environment. The updated unit and regression sources are included but not executed. Test on synthetic data before any real refund. Verify that a pending request leaves the order/invoice paid, cashier cannot approve, self-approval is denied, another tenant cannot see or decide a request, owner or manager can reject and approve another actor's request, and retry creates no second refund.
