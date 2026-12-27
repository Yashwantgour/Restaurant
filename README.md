# RestroCloud Restaurant SaaS — Complete source release

Consolidated source through migration 017, with Premium UI v1 installed on all ten screens. Contains C++20/Drogon backend, MySQL migrations, HTML/CSS/JS frontend, Docker Compose, local Mailpit, tests, QR vendor library and nginx production configuration. All eight previous source patches (refund, KDS, OTP, cancellation, quota feedback, subscription feedback, subscription lock and feature entitlements) were applied in order against the original source archive, with exact SHA-256 pre/post conditions checked.

## IMPORTANT — choose ONE path

- Existing tested Restaurant project (migration 017 already applied): use A. Keep your existing .env, project name, generated 631-pin catalog and database volume.
- Completely new local development machine: use B. It generates unique local secrets, verifies schema pins in disposable databases and provisions separate database users.
- Upgrading an older live database (migration 014–016): follow the original incremental migration and backup procedures; neither shortcut automatically upgrades an unknown database.

Do not delete Docker volumes or overwrite your existing .env. Private credentials, actual restaurant data, Docker images, TLS private keys and generated 015–017 catalog pins are not included.

## A. Existing Windows project (already at migration 017)

Extract into a separate folder, e.g. Downloads/Restaurant-complete-release/Restaurant. Open PowerShell in the extracted Restaurant directory, then run:

    powershell -ExecutionPolicy Bypass -File .\scripts\install-existing-source.ps1 -TargetRoot "$env:USERPROFILE\OneDrive\Desktop\Restaurant" -ConfirmOverwriteSource

This checks the existing 631-pin catalog against the supplied original 014 baseline, checks release source hashes, backs up changed source files, and copies changed managed source files only. It preserves the local .env, Compose files, generated catalog, database volume and other files. It may replace local edits in managed paths; review the backup. It does not change a running service or database, and expects an already tested migration 017 database.

Then return to your ORIGINAL project:

    cd "$env:USERPROFILE\OneDrive\Desktop\Restaurant"
    docker compose build backend billing_catalog
    docker compose up -d --no-build backend
    Invoke-RestMethod http://localhost:8080/api/v1/health

Stop if any command fails. Ctrl+F5 in the browser. Use the original Compose workspace to preserve the original data volume and service settings.

## B. Fresh local setup (Windows, Docker Desktop)

Extract this archive, open PowerShell in the contained Restaurant folder, and run:

    powershell -ExecutionPolicy Bypass -File .\scripts\setup-fresh-local.ps1 -ConfirmFresh

This is for a new, empty local environment only. It refuses existing .env, Restaurant containers or likely existing MySQL data volumes. A partial failure must be reviewed; do not delete a volume to force a retry. It generates cryptographic random local secrets in .env, starts MySQL, independently verifies the catalog through migrations 015, 016 and 017 in disposable databases, builds images with existing C++ unit tests, provisions the migration account, applies 001–017, restores MySQL's trust setting, provisions restricted runtime and billing accounts, and starts the backend. Internet is required to obtain Docker base images and packages.

The package includes the original 569-pin v014 baseline, not fabricated v017 hashes. The prepare-complete-catalog.ps1 script verifies 613, 630 and 631 pins at each stage, including previous refund/OTP/feature smoke checks, against the exact MySQL image ID of the local MySQL container. CMake refuses a pre-017 catalog. For manual fresh setup, start MySQL before the catalog script. For existing v017 installations, retain the locally verified final catalog.

After completion:

    Invoke-RestMethod http://localhost:8080/api/v1/health
    docker compose ps

Expected: database connected, status ok. Home: http://localhost:8080/ ; Mailpit: http://localhost:8026/. Register an owner, verify the link in Mailpit, then sign in. Fresh setup does not create owner or Super Admin credentials.

## First Super Admin (fresh only, after health succeeds)

Use a separate DB provisioning account, temporary and granted only EXECUTE on the bootstrap procedure. Run in interactive PowerShell from project root. The root password is in your own .env; do not send it to anyone.

    $env:DB_NAME = 'restaurant_saas'
    $env:DB_MIGRATION_USER = 'restaurant_migrator'
    $env:DB_RUNTIME_USER = 'restaurant_app'
    $env:DB_BILLING_USER = 'restaurant_billing'
    $env:DB_BOOTSTRAP_USER = 'restaurant_bootstrap'
    $env:DB_ADMIN_USER = 'root'
    $secret = Read-Host 'MySQL root password (from local .env)' -AsSecureString
    $env:DB_ADMIN_PASSWORD = [System.Net.NetworkCredential]::new('', $secret).Password
    try {
        docker exec restaurant_saas_mysql mkdir -p /tmp/restaurant-admin/scripts /tmp/restaurant-admin/docker
        if ($LASTEXITCODE -ne 0) { throw 'Prepare bootstrap folder failed' }
        docker cp scripts/provision-billing-db.sh restaurant_saas_mysql:/tmp/restaurant-admin/scripts/provision-billing-db.sh
        if ($LASTEXITCODE -ne 0) { throw 'Copy bootstrap script failed' }
        docker cp docker/billing-grants.conf restaurant_saas_mysql:/tmp/restaurant-admin/docker/billing-grants.conf
        if ($LASTEXITCODE -ne 0) { throw 'Copy grant policy failed' }
        docker exec restaurant_saas_mysql sh -c "sed -i 's/\r$//' /tmp/restaurant-admin/scripts/provision-billing-db.sh"
        if ($LASTEXITCODE -ne 0) { throw 'Normalize bootstrap script failed' }
        docker compose exec -e DB_HOST=127.0.0.1 -e DB_NAME -e DB_MIGRATION_USER -e DB_RUNTIME_USER -e DB_BILLING_USER -e DB_BOOTSTRAP_USER -e DB_ADMIN_USER -e DB_ADMIN_PASSWORD mysql bash /tmp/restaurant-admin/scripts/provision-billing-db.sh bootstrap-admin
        if ($LASTEXITCODE -ne 0) { throw 'Provisioning failed' }
    } finally {
        Remove-Item Env:DB_ADMIN_PASSWORD -ErrorAction SilentlyContinue
        Remove-Variable secret -ErrorAction SilentlyContinue
    }

Enter a separate generated provisioning password (24+ characters), then:

    $mysql = (docker inspect restaurant_saas_mysql | ConvertFrom-Json)[0]
    $network = $mysql.NetworkSettings.Networks.PSObject.Properties.Name | Where-Object { $_ -like '*_default' } | Select-Object -First 1
    $image = docker inspect --format '{{.Image}}' restaurant_saas_backend
    if (-not $network -or -not $image) { throw 'Start the local Compose stack first' }
    $adminEmail = Read-Host 'First Super Admin email'
    docker run --rm -it --network $network --entrypoint /app/restaurant-bootstrap-admin -e DB_HOST=mysql -e DB_PORT=3306 -e DB_NAME -e DB_BOOTSTRAP_USER $image --email $adminEmail

CLI prompts for the unique initial Super Admin password (16+ characters), confirmation and provisioning password. After successful creation retire the temporary account:

    docker exec -it restaurant_saas_mysql mysql -uroot -p -e "DROP USER IF EXISTS 'restaurant_bootstrap'@'%';"

Sign in at http://localhost:8080/admin/. Existing installs with Super Admin already created should skip bootstrap.

## Plan matrix

| Plan | Employees | Tables | Menu items | Inventory & PO | Reports |
|---|---:|---:|---:|---|---|
| FREE | 5 | 10 | 50 | Locked | Locked |
| STARTER | 15 | 30 | 200 | Enabled | Locked |
| PRO | 50 | 100 | 1000 | Enabled | Enabled |

Core QR, menu, kitchen, waiter and cash POS remain enabled subject to RBAC/settings. Expiry uses Free effective features. Downgrade preserves historical data. Automatic stock deduction pauses without inventory entitlement. Cancellation restoration of prior deductions remains. Offline refund approval records a refund; it does not move bank funds. Live subscription gateway and production hardening are not certified.

## Tests and known limits

    node .\tests\ui\test-premium-ui.cjs
    powershell -ExecutionPolicy Bypass -File .\scripts\test-feature-access.ps1 -RestaurantId 57 -ExpectedPlan PRO

Second command requires an existing QA owner/restaurant; substitute your own ID and active plan. This is read-only entitlement testing. Legacy integration tests that assume Free inventory/reports need paid-plan fixtures and review. UI assets are already included on all 10 pages. Business JS is unchanged by UI upgrade.

Consolidation checks: patch manifest pre/post hashes, source inventory, migration continuity, JavaScript syntax, HTML references and mock UI controls. Docker/MySQL/PowerShell and real browser rendering were unavailable during packaging; new complete-release helper scripts and full Docker build need local runtime validation. Previous individual functional tests were reported by the user, not rerun on this combined package. Production requires reviewed infrastructure, real SMTP, protected DB network, HTTPS certificates, secrets, backup and load/security testing. The production Compose/nginx files are inherited, not a certified deployment.

For local use only; development Compose retains the original application's host port bindings. Do not expose the development stack to the Internet.
