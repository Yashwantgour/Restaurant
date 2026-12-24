# Task 6A.5 Production Billing Database Security Hardening

## Root causes and changes

| Audit blocker | Change |
| --- | --- |
| Distinct configuration names could select the same privileged database account. | Provision separate schema-scoped migration, ordinary runtime and trusted billing accounts. Production loads `DB_RUNTIME_*` explicitly. Startup verifies each connected principal using `CURRENT_USER()`, the complete `SHOW GRANTS` result and the active and mandatory role state. The backend receives the migrator's expected name only. |
| An alternate writer could use revision-aware DML to create a first settlement, refund, event or compensation result. | The two backend accounts have no direct billing-table DML. The ordinary runtime cannot execute mutating routines. `BillingRepository` uses the separate trusted billing pool and nine narrow definer procedures under the existing caller-managed transaction. Provider financial transitions and compensation resolution require matching evidence in SQL. |
| Marker/column-only readiness could accept missing or altered protections. | Migration 010 seals metadata. Migration 011 adds a read-only definer probe. It checks version markers, required keys and foreign key structure, exact trigger and procedure bodies pinned into the backend build, expected routine definers and the live schema fingerprint. The installer metadata privileges are absent from both application accounts. |

## Enforcement boundaries

**Application.** Billing controllers continue to enforce tenant context and permissions. The webhook verifies HMAC over the exact received bytes before parsing or creating a receipt. The trusted billing pool attests that verified evidence. The digest used for duplicate/changed payload detection remains over the original bytes. Fresh database transactions retain order → invoice → payment locking. Deadlock retries still exclude failed or uncertain COMMIT outcomes.

**Database.** `billing010_price` and `billing010_start` check invoice/order eligibility and the attempt snapshot. CASH and other offline methods follow the active-tenant-member path without provider evidence. The repository writes the existing actor audit in the same transaction. `billing010_finance` verifies the scoped receipt, exact provider account/order/capture, expected event type, amount, currency, invoice, order and payment state. Early refunds require linked capture and refund evidence. `billing010_reconcile` protects capture/refund references and requires both matching proofs for resolution. Existing migration 009 claims and revision triggers still apply. Kitchen and order lifecycle operations keep ordinary access to `orders.status`. Their SQL credentials have no update permission on the order's financial status or totals.

**Privilege.** Ordinary runtime cannot insert or update `payments`, `invoices`, `payment_events`, `payment_reconciliations`, review rows, conflict rows or settlement claims. It cannot write migration markers or the fingerprint table. Its sole routine grant is the read-only `billing011_verify` probe. The separate trusted billing login also has no direct billing-table DML. Its routine grants permit the application to attest validated evidence and execute bounded operations. Both runtime users lack schema DDL, administrative privileges, grants and role membership. The migrator's DDL is scoped to the application schema, with no grant option. [MySQL stored object access control](https://dev.mysql.com/doc/refman/8.0/en/stored-objects-security.html)

The SQL server does not independently validate provider signatures. The trusted billing account is the provider-verification trust boundary. Its credential must be limited to the backend billing pool. An attacker who obtains that credential can invoke the attestation routine. The ordinary account remains unable to do so even with knowledge of a valid provider identifier or an existing payment ID. A compromise of the account that manages users and memberships is also outside the existing application tenant-authentication boundary.

**Deployment.** Fully privileged administration and definer custody remain operational roles. The backend gates all HTTP traffic other than `/api/v1/live` until the probe succeeds. A live process with an incorrect login, excess grants or invalid schema returns 503 for `/api/v1/health` and billing routes. Missing or shared configured login names fail configuration validation. The backend never installs or repairs schema objects.

## Observed isolated MySQL grants

The live `SHOW GRANTS` outputs below use synthetic isolated QA identities. No passwords, hashes, or connection strings are included. Runtime's ordinary table DML is the per-table list in `docker/billing-grants.conf`. The startup verifier compares the entire actual grant set, including those ordinary grants, against this versioned policy.

```sql
GRANT USAGE ON *.* TO `billing_qa_migration`@`%`
GRANT SELECT, INSERT, UPDATE, CREATE, DROP, REFERENCES, INDEX, ALTER, EXECUTE, CREATE VIEW, SHOW VIEW, CREATE ROUTINE, TRIGGER ON `restaurant_saas`.* TO `billing_qa_migration`@`%`
GRANT USAGE ON *.* TO `billing_qa_runtime`@`%`
GRANT SELECT ON `restaurant_saas`.* TO `billing_qa_runtime`@`%`
GRANT INSERT, UPDATE (`status`) ON `restaurant_saas`.`orders` TO `billing_qa_runtime`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing011_verify` TO `billing_qa_runtime`@`%`
GRANT USAGE ON *.* TO `billing_qa_worker`@`%`
GRANT SELECT ON `restaurant_saas`.* TO `billing_qa_worker`@`%`
GRANT INSERT ON `restaurant_saas`.`audit_logs` TO `billing_qa_worker`@`%`
GRANT UPDATE ON `restaurant_saas`.`ingredients` TO `billing_qa_worker`@`%`
GRANT INSERT ON `restaurant_saas`.`inventory_transactions` TO `billing_qa_worker`@`%`
GRANT INSERT ON `restaurant_saas`.`order_status_history` TO `billing_qa_worker`@`%`
GRANT UPDATE (`status`) ON `restaurant_saas`.`orders` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_conflict` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_event_state` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_finance` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_lock` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_price` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_receive` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_reconcile` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_review` TO `billing_qa_worker`@`%`
GRANT EXECUTE ON PROCEDURE `restaurant_saas`.`billing010_start` TO `billing_qa_worker`@`%`
```

On a fresh QA schema MySQL also assigned the installer `EXECUTE, ALTER ROUTINE` on each routine it created. Those automatic object grants belonged to the installer only. DDL denial for ordinary runtime was confirmed by both grant inspection and harmless isolated negative probes. [MySQL SHOW GRANTS](https://dev.mysql.com/doc/refman/8.0/en/show-grants.html)

## Deployment and rollback

1. Drain old billing writers and webhook traffic. Take a verified backup. Start only MySQL with the selected Compose configuration. It creates the database on a fresh volume and no longer runs migrations as root through the initializer.
2. Use protected environment inputs for `DB_ADMIN_USER`, `DB_ADMIN_PASSWORD`, `DB_MIGRATION_USER` and `DB_MIGRATION_PASSWORD`. Run `scripts/provision-billing-db.sh migration` from an administrator session that can reach the private MySQL service. The script creates a new account and refuses silently adopting an existing grant set. Keep the migrator as the stable stored-object definer.
3. Apply all pending migrations using `scripts/migrate.sh` as that migrator. Development and production require migrations through 011. Run a single migrator while writers remain paused. On a fresh MySQL server that otherwise requires the global `SUPER` privilege to create the existing 009 triggers with binary logging, the DBA can temporarily enable `log_bin_trust_function_creators` for the isolated migration window before any runtime login is provisioned, then restore its original value. The tested fresh QA migration used this route and restored the value to OFF. The migrator does not receive global privileges. [MySQL trigger privileges](https://dev.mysql.com/doc/refman/8.0/en/create-trigger.html)
4. Run `scripts/provision-billing-db.sh runtime` as the administrator with `DB_RUNTIME_USER`, `DB_RUNTIME_PASSWORD`, `DB_BILLING_USER` and `DB_BILLING_PASSWORD`. Use different generated passwords and keep all three identities separate. The development backend uses `DB_USER` and `DB_PASSWORD` for the provisioned ordinary runtime identity. The production backend uses `DB_RUNTIME_USER` and `DB_RUNTIME_PASSWORD`. Pass the trusted billing login and the expected migration name to either backend. Keep migration and administrator passwords out of the backend container. Keep MySQL on the private network.
5. Review `SHOW GRANTS` using the actual authenticated accounts and expected `%` account suffix. Start compatible backends. Check `/api/v1/live` and `/api/v1/health`. Only route traffic after readiness succeeds. Password rotation should preserve definer identity. Preserve and validate existing 009 trigger definers during migration and restore. Revoke or retire former application credentials after checking that no stored object relies on them as its definer.

The 010 DDL steps are repeatable under the same installer. The manifest and marker commit together. The 011 procedure and marker are separate and creation can be repeated if stopped before marking. Keep writers paused after a failure, inspect actual definitions and resume with the same installer. A recorded version or same-named object alone is insufficient. Keep the newer protections in place on rollback and use a compatible application image. Pause billing if no compatible image is available. [MySQL implicit DDL commits](https://dev.mysql.com/doc/refman/8.0/en/implicit-commit.html)

## Verification

| Check | Actual isolated result |
| --- | --- |
| Clean final Docker build and C++ suite | **63/63**, 22.07 seconds. |
| Effective privilege and authorized workflow checks | **23 passed**. Verified distinct authenticated logins, denial of runtime DDL, marker and manifest changes, grants, status changes, fabricated receipts and settlement/compensation writes. Verified no direct billing-worker payment or receipt writes, refusal of its capture routine without proof, authorized ONLINE and CASH, tenant denial and exactly two claims for the two fixtures. |
| Negative schema definitions | **7 fixtures passed**, one healthy and six deficiencies. Missing order claim uniqueness, missing exact invoice FK, missing trigger, changed trigger body, missing procedure and incorrect definer each failed database readiness verification. Interruption after the first 010 routine left the marker absent. Resume and repeat succeeded. |
| Production-mode startup probes | Missing credentials and a shared runtime/migration identity exited 1. Excess runtime grants and wrong runtime credentials produced live 200, readiness 503 and billing 503. An incorrect expected migration definer also produced live 200 and readiness 503. Correct isolated restricted grants reached readiness 200. |
| Billing regressions | **40 billing integrity checks**, **61 webhook HTTP checks**, **87 grouped settlement checks** and **26 currency/configuration HTTP checks** passed. The suites include two independent current backend instances, an older backend using the restricted account, duplicate delivery, changed payloads, early refunds, losing captures, and currency preservation. |
| Migration and history | The scoped migration account installed 010 and 011 on the existing isolated database. It also installed all **11 migrations** on a separate empty MySQL 8.0.46 schema. The historical losing-capture queue counted **50 before and 50 after** in the existing QA database. Applied 006–009 source files were untouched. |

The original full regression command reported a failing test assertion because MySQL used error 1419 for the denied trigger operation. Grant inspection confirmed no runtime `TRIGGER` permission, and the corrected privilege test passed independently. The first prototype readiness probe also failed under limited metadata visibility. Migration 011 corrected the design, with app liveness and readiness verified again. `git diff --check`, Bash and Node syntax checks, and quiet configuration checks for both Compose files passed. Sampled database and provider credentials were absent from the checked QA backend logs.

Testing used isolated local MySQL and synthetic provider events. A real gateway, external compensation dispatch, production grants and rollout were outside verification. The readiness attestation runs at startup. Platform operations should treat later DBA changes to grants, trigger definers or schema as a maintenance event and restart and revalidate the backends before accepting billing traffic. The separate unknown-order review identity noted in the previous audit was outside the three HIGH findings in this task.
