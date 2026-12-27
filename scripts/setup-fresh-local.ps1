# Fresh local development only. Refuses an existing project DB/container/volume.
param([switch]$ConfirmFresh)
$ErrorActionPreference = 'Stop'
if (!$ConfirmFresh) { throw 'This creates a NEW database. Run with -ConfirmFresh only on a machine without an existing Restaurant stack.' }
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
$vars = @('MYSQL_PWD','DB_ADMIN_PASSWORD','DB_MIGRATION_PASSWORD','DB_RUNTIME_PASSWORD','DB_BILLING_PASSWORD')
$old = @{}
foreach ($k in $vars) { $old[$k] = [Environment]::GetEnvironmentVariable($k) }
$trustChanged = $false
$trust = $null
function Require-Success([string]$message) { if ($LASTEXITCODE -ne 0) { throw $message } }
function New-Secret {
    $b = New-Object byte[] 32
    $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $rng.GetBytes($b) } finally { $rng.Dispose() }
    return [BitConverter]::ToString($b).Replace('-','').ToLowerInvariant()
}
try {
    if (Test-Path -LiteralPath '.env') { throw 'Existing .env found. This script will not overwrite it.' }
    $containers = @(docker ps -a --format '{{.Names}}')
    Require-Success 'Docker Desktop must be running'
    if ($containers -contains 'restaurant_saas_mysql' -or $containers -contains 'restaurant_saas_backend') { throw 'Existing Restaurant containers found. Use the existing-project instructions instead.' }
    $volumes = @(docker volume ls --format '{{.Name}}')
    Require-Success 'Could not inspect Docker volumes'
    if ($volumes -match '(^|_)mysql_data$') { throw 'A possible existing MySQL data volume was found. Do not run fresh setup; review the volume first.' }

    $values = @{
        DB_ROOT_PASSWORD=(New-Secret); DB_PASSWORD=(New-Secret); DB_BILLING_PASSWORD=(New-Secret);
        DB_MIGRATION_PASSWORD=(New-Secret); BILLING_CATALOG_KEY=(New-Secret);
        JWT_ACCESS_SECRET=(New-Secret); JWT_REFRESH_SECRET=(New-Secret);
        DB_RUNTIME_USER='restaurant_app'; DB_USER='restaurant_app'; DB_NAME='restaurant_saas';
        DB_BILLING_USER='restaurant_billing'; DB_MIGRATION_USER='restaurant_migrator';
        APP_ENV='development'; MAILPIT_WEB_PORT='8026';
    }
    $values.DB_RUNTIME_PASSWORD = $values.DB_PASSWORD
    $lines = foreach ($line in [IO.File]::ReadAllLines((Join-Path $root '.env.example'))) {
        if ($line -match '^([A-Z_][A-Z0-9_]*)=' -and $values.ContainsKey($Matches[1])) { $Matches[1] + '=' + $values[$Matches[1]] } else { $line }
    }
    [IO.File]::WriteAllLines((Join-Path $root '.env'),[string[]]$lines,(New-Object Text.UTF8Encoding($false)))
    $json = docker compose config --format json
    Require-Success 'Compose configuration failed'
    $cfg = $json | ConvertFrom-Json
    $be = $cfg.services.backend.environment
    $cat = $cfg.services.billing_catalog.environment
    $my = $cfg.services.mysql.environment
    if ($my.MYSQL_DATABASE -ne 'restaurant_saas' -or $my.MYSQL_ROOT_PASSWORD -cne $values.DB_ROOT_PASSWORD -or
        $be.DB_USER -ne 'restaurant_app' -or $be.DB_PASSWORD -cne $values.DB_PASSWORD -or
        $be.DB_NAME -ne 'restaurant_saas' -or $cat.DB_NAME -ne 'restaurant_saas' -or
        $be.DB_BILLING_USER -ne 'restaurant_billing' -or $be.DB_BILLING_PASSWORD -cne $values.DB_BILLING_PASSWORD -or
        $cat.DB_MIGRATION_USER -ne 'restaurant_migrator' -or $cat.DB_MIGRATION_PASSWORD -cne $values.DB_MIGRATION_PASSWORD -or
        $be.BILLING_CATALOG_KEY -cne $values.BILLING_CATALOG_KEY -or $cat.BILLING_CATALOG_KEY -cne $values.BILLING_CATALOG_KEY -or
        $be.JWT_ACCESS_SECRET -cne $values.JWT_ACCESS_SECRET -or $be.JWT_REFRESH_SECRET -cne $values.JWT_REFRESH_SECRET -or
        $be.APP_ENV -ne 'development') { throw 'Unexpected Compose override. No services started. Review shell environment and .env.' }
    $volumeName = $cfg.volumes.mysql_data.name
    if (!$volumeName -or $volumes -contains $volumeName) { throw 'Possible existing data volume. No services started.' }
    Remove-Variable cfg,json,be,cat,my
    Write-Host 'Generated local-only secrets in .env. Do not share this file.'
    docker compose up -d --wait mysql
    Require-Success 'MySQL did not become healthy'
    & (Join-Path $PSScriptRoot 'prepare-complete-catalog.ps1')
    docker compose build backend billing_catalog
    Require-Success 'Docker build or unit tests failed'

    $env:MYSQL_PWD = $values.DB_ROOT_PASSWORD
    $env:DB_ADMIN_PASSWORD = $values.DB_ROOT_PASSWORD
    $env:DB_MIGRATION_PASSWORD = $values.DB_MIGRATION_PASSWORD
    $env:DB_RUNTIME_PASSWORD = $values.DB_RUNTIME_PASSWORD
    $env:DB_BILLING_PASSWORD = $values.DB_BILLING_PASSWORD
    # Confirm the main database is genuinely empty before provisioning.
    $existing = docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B -e "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema='restaurant_saas';"
    Require-Success 'Could not inspect fresh database'
    if ($existing -ne '0') { throw 'Database is not empty. No migrations were applied.' }
    docker exec restaurant_saas_mysql mkdir -p /tmp/restaurant-fresh/scripts /tmp/restaurant-fresh/migrations /tmp/restaurant-fresh/docker
    Require-Success 'Could not prepare setup directory'
    docker cp scripts/provision-billing-db.sh restaurant_saas_mysql:/tmp/restaurant-fresh/scripts/provision-billing-db.sh
    Require-Success 'Could not copy provisioning script'
    docker cp scripts/migrate.sh restaurant_saas_mysql:/tmp/restaurant-fresh/scripts/migrate.sh
    Require-Success 'Could not copy migration script'
    docker cp migrations/. restaurant_saas_mysql:/tmp/restaurant-fresh/migrations/
    Require-Success 'Could not copy migrations'
    docker cp docker/billing-grants.conf restaurant_saas_mysql:/tmp/restaurant-fresh/docker/billing-grants.conf
    Require-Success 'Could not copy grant policy'
    docker exec restaurant_saas_mysql sh -c "sed -i 's/\r$//' /tmp/restaurant-fresh/scripts/*.sh /tmp/restaurant-fresh/migrations/*.sql /tmp/restaurant-fresh/docker/billing-grants.conf"
    Require-Success 'Could not normalize scripts'
    $trust = docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B -e 'SELECT @@GLOBAL.log_bin_trust_function_creators;'
    Require-Success 'Could not inspect MySQL trust setting'
    if ($trust -notin @('0','1')) { throw 'Unexpected trust setting' }
    docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -e 'SET GLOBAL log_bin_trust_function_creators=1;'
    Require-Success 'Could not prepare scoped migrations'
    $trustChanged = $true
    docker exec -e DB_HOST=127.0.0.1 -e DB_PORT=3306 -e DB_NAME=restaurant_saas -e DB_ADMIN_USER=root -e DB_ADMIN_PASSWORD -e DB_MIGRATION_USER=restaurant_migrator -e DB_MIGRATION_PASSWORD restaurant_saas_mysql bash /tmp/restaurant-fresh/scripts/provision-billing-db.sh migration
    Require-Success 'Could not provision migration-only login'
    docker exec -e DB_HOST=127.0.0.1 -e DB_PORT=3306 -e DB_NAME=restaurant_saas -e DB_MIGRATION_USER=restaurant_migrator -e DB_MIGRATION_PASSWORD restaurant_saas_mysql bash /tmp/restaurant-fresh/scripts/migrate.sh
    Require-Success 'Migration failed'
    docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -e "SET GLOBAL log_bin_trust_function_creators=$trust;"
    Require-Success 'Could not restore MySQL trust setting'
    $trustChanged = $false
    docker exec -e DB_HOST=127.0.0.1 -e DB_PORT=3306 -e DB_NAME=restaurant_saas -e DB_ADMIN_USER=root -e DB_ADMIN_PASSWORD -e DB_MIGRATION_USER=restaurant_migrator -e DB_MIGRATION_PASSWORD -e DB_RUNTIME_USER=restaurant_app -e DB_RUNTIME_PASSWORD -e DB_BILLING_USER=restaurant_billing -e DB_BILLING_PASSWORD restaurant_saas_mysql bash /tmp/restaurant-fresh/scripts/provision-billing-db.sh runtime
    Require-Success 'Could not provision restricted runtime and billing logins'
    $migrationCount = docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B restaurant_saas -e 'SELECT COUNT(*) FROM schema_migrations;'
    Require-Success 'Could not check migrations'
    if ($migrationCount -ne '17') { throw 'Expected exactly 17 migrations' }
    docker exec restaurant_saas_mysql rm -rf /tmp/restaurant-fresh
    Require-Success 'Could not clean setup directory'
    docker compose up -d --no-build backend
    Require-Success 'Backend startup failed'
    Write-Host 'Setup commands complete. Check health at http://localhost:8080/api/v1/health and open Mailpit at http://localhost:8026/.' -ForegroundColor Green
} catch {
    Write-Warning 'Setup stopped. No volumes are deleted. If .env or a container was created, do not rerun blindly; retain the output for diagnosis.'
    throw
} finally {
    if ($trustChanged) {
        docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -e "SET GLOBAL log_bin_trust_function_creators=$trust;"
        if ($LASTEXITCODE -ne 0) { Write-Warning 'Could not restore MySQL trust setting; restore it before continuing.' }
    }
    foreach ($k in $vars) { [Environment]::SetEnvironmentVariable($k,$old[$k]) }
    Pop-Location
}
