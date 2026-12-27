# First Super Admin bootstrap

The first platform administrator can be provisioned using `restaurant-bootstrap-admin --email EMAIL`. The operator supplies an explicit address and enters the initial password and provisioning database password at hidden prompts. The CLI uses the existing Argon2id hasher. The selected email is marked operator-verified when the active platform account is created, so the operator must control that address. Existing login and platform authorization paths serve the new account.

## Changed files

| File | Change |
| --- | --- |
| [BootstrapSuperAdmin.cpp](src/cli/BootstrapSuperAdmin.cpp) | Standalone terminal entry point with email and password validation, no-echo input and confirmation, exact database grant checks, and fixed diagnostic messages. |
| [014_first_super_admin.sql](migrations/014_first_super_admin.sql) | Adds a one-row transactional gate and an `SQL SECURITY DEFINER` procedure. The procedure locks the gate, checks for prior completion, an existing Super Admin and an existing email, then inserts the account and role and marks the gate complete in the same transaction. |
| [provision-billing-db.sh](scripts/provision-billing-db.sh) | Adds an interactive `bootstrap-admin` mode that creates a distinct MySQL login with only procedure execution. |
| [billing-catalog.sql](docker/billing-catalog.sql) and [billing-catalog.expected](docker/billing-catalog.expected) | Pin the new procedure, parameters, table structure and migration marker in the existing independent readiness manifest. The prior fingerprints all matched during regeneration from a fresh MySQL 8.0.46 schema. The manifest grew from 558 to 569 entries. |
| [CMakeLists.txt](CMakeLists.txt) and [Dockerfile](docker/Dockerfile) | Build the standalone CLI and package it in the backend image. The image still starts the existing web binary by default. |
| [first_admin_qa.py](tests/integration/first_admin_qa.py) | Exercises hidden prompts in a Linux pseudo-terminal, concurrent bootstrap, and actual login and role enforcement through Docker QA. |
| [README.md](README.md#provision-the-first-super-admin-with-powershell-and-docker) | Documents migration 014, the exact PowerShell and Docker setup, and operator account retirement. |

## Rollout and local commands

Apply migration 014 with the scoped migrator before starting the rebuilt backend and verifier. The release manifest checks the installed migration version. Use the separate DBA step in the README to create the operator login. The application logins keep their existing grants, and only the operator invokes the new procedure. The procedure creates no restaurant or membership rows. Reapplying the migration preserves the completion marker.

The README includes the network and image discovery commands. The two operator commands are below. `DB_ADMIN_PASSWORD` is supplied only for DBA provisioning and cleared afterward. The CLI run receives the operator username and database address through its environment and prompts for both passwords in the terminal.

```powershell
docker compose exec -e DB_HOST=127.0.0.1 -e DB_NAME -e DB_MIGRATION_USER `
    -e DB_RUNTIME_USER -e DB_BILLING_USER -e DB_BOOTSTRAP_USER `
    -e DB_ADMIN_USER -e DB_ADMIN_PASSWORD mysql bash /tmp/provision-first-admin.sh bootstrap-admin

docker run --rm -it --network $network --entrypoint /app/restaurant-bootstrap-admin `
    -e DB_HOST=mysql -e DB_PORT=3306 -e DB_NAME -e DB_BOOTSTRAP_USER $image --email $adminEmail
```

The CLI refuses to send the password hash when MySQL general or slow query logging is enabled. Keep credential-bearing SQL arguments out of any additional audit or tracing configuration. Database backups and replication contain sensitive credential records and require the existing database access controls. Use a private database network or secured local tunnel for operator access.

## Verification

The tests ran against disposable MySQL schemas, localhost-only application ports, synthetic accounts, and a local Mailpit inbox. No existing application database or production service was used.

| Check | Observed result |
| --- | --- |
| Docker and C++ | The clean build and final rebuild succeeded. The Docker build ran all 64 C++ tests successfully in both images. |
| Invalid input and terminal handling | Invalid email and weak password returned exit code 2 before database access. The DBA account setup and CLI prompts hid the supplied passwords. No Argon2id hash appeared in the CLI transcript. |
| Existing account and tenant permissions | The CLI refused an existing verified restaurant owner. The owner's original password and membership worked afterward, and both platform endpoints returned HTTP 403. |
| First admin and concurrency | Two simultaneous invocations returned exit codes 0 and 3. The losing email could not sign in. The winning active administrator had zero memberships and received HTTP 200 from `/api/v1/admin/overview` and `/api/v1/platform/metrics`. |
| One-time state | A later bootstrap attempt with another address returned exit code 3, and the address had no login. Migration 014 replay preserved one platform administrator, zero admin memberships, and the completed gate. |
| Database privileges | The operator account had only `USAGE` and procedure `EXECUTE`, and was denied direct identity and gate-table access. Ordinary and billing identities were denied routine execution. The finalized CLI independently refused the ordinary database login even though its credentials were valid. |
| Independent readiness | The healthy backend accepted the new manifest. The existing Docker fixtures still rejected fake readiness, missing or modified routines and triggers, invalid constraints, and excess runtime grants. Migration recovery fixtures also passed. |
| Source checks | `git diff --check` and Python syntax parsing passed. |

Build commands executed from the repository root. The Dockerfile runs CTest during the builder stage.

```powershell
docker build --no-cache --file docker/Dockerfile --tag restaurant-firstadmin-qa:clean .
docker build --file docker/Dockerfile --tag restaurant-firstadmin-qa:final .
git -c core.safecrlf=false diff --check
```

To rerun the integration script, use an empty migrated schema with a provisioned operator account, a healthy backend, and a local Mailpit instance on the same disposable network. Set `FIRST_ADMIN_QA_DB_PASSWORD` from the synthetic operator credential for this test driver only. Remove it from the environment afterward. The script feeds it to a pseudo-terminal and omits it from the CLI child process environment.

```powershell
$mount = 'type=bind,source=' + (Resolve-Path tests/integration/first_admin_qa.py).Path + ',target=/tmp/first_admin_qa.py,readonly'
docker run --rm --network $qaNetwork --no-healthcheck --mount $mount `
    -e DB_HOST -e DB_NAME -e DB_BOOTSTRAP_USER -e FIRST_ADMIN_QA_APP_URL `
    -e FIRST_ADMIN_QA_MAIL_URL -e FIRST_ADMIN_QA_DB_PASSWORD `
    --entrypoint python3 restaurant-firstadmin-qa:final /tmp/first_admin_qa.py
```
