# Main DB upgrade: run only after independent catalog preflight AND successful Docker build.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
$names = @('MYSQL_PWD','DB_NAME','DB_MIGRATION_USER','DB_MIGRATION_PASSWORD')
$oldEnv = @{}
foreach ($k in $names) { $oldEnv[$k] = [Environment]::GetEnvironmentVariable($k) }
$temp = '/tmp/features017-' + [Guid]::NewGuid().ToString('N').Substring(0,10)
$stopped = $false
function Require-Success([string]$message) {
    if ($LASTEXITCODE -ne 0) { throw $message }
}
try {
    $pins = Get-Content .\docker\billing-catalog.expected -Raw
    if ($pins -notmatch 'migration:017\s' -or $pins -notmatch 'table:password_reset_otps\s' -or $pins -notmatch 'migration:015\s') {
        throw 'Run scripts/prepare-feature-catalog.ps1 and build first.'
    }
    $cfgJson = docker compose config --format json
    Require-Success 'Compose configuration could not be read'
    $cfg = $cfgJson | ConvertFrom-Json
    $env:DB_NAME = $cfg.services.billing_catalog.environment.DB_NAME
    $env:DB_MIGRATION_USER = $cfg.services.billing_catalog.environment.DB_MIGRATION_USER
    $env:DB_MIGRATION_PASSWORD = $cfg.services.billing_catalog.environment.DB_MIGRATION_PASSWORD
    $billingUser = $cfg.services.backend.environment.DB_BILLING_USER
    Remove-Variable cfg,cfgJson
    if ($env:DB_NAME -ne 'restaurant_saas' -or $env:DB_MIGRATION_USER -ne 'restaurant_migrator' -or
        $billingUser -ne 'restaurant_billing' -or -not $env:DB_MIGRATION_PASSWORD) {
        throw 'Unexpected main database configuration. Do not continue.'
    }
    $secure = Read-Host 'MySQL root password' -AsSecureString
    $env:MYSQL_PWD = [System.Net.NetworkCredential]::new('', $secure).Password
    Remove-Variable secure
    $migration016 = docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B restaurant_saas -e "SELECT COUNT(*) FROM schema_migrations WHERE version='016';"
    Require-Success 'Could not verify MySQL root credentials'
    if ($migration016 -ne '1') { throw 'Migration 016 must already be applied.' }
    docker compose stop backend billing_catalog
    Require-Success 'Could not stop backend services'
    $stopped = $true
    New-Item -ItemType Directory -Force backups | Out-Null
    docker exec restaurant_saas_mysql mkdir -p "$temp/migrations" "$temp/scripts"
    Require-Success 'Could not create migration directory'
    $dump = "$temp/restaurant_before_features017.sql"
    docker exec -e MYSQL_PWD restaurant_saas_mysql mysqldump -uroot --single-transaction --routines --triggers --set-gtid-purged=OFF "--result-file=$dump" restaurant_saas
    Require-Success 'Database backup failed'
    $backup = Join-Path $root ('backups/restaurant_before_features017-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.sql')
    docker cp "restaurant_saas_mysql:${dump}" $backup
    Require-Success 'Could not copy database backup'
    if ((Get-Item -LiteralPath $backup).Length -le 0) { throw 'Database backup is empty' }
    Write-Host "Database backup saved: $backup" -ForegroundColor Green
    docker cp migrations/017_plan_entitlements.sql "restaurant_saas_mysql:$temp/migrations/017_plan_entitlements.sql"
    Require-Success 'Migration copy failed'
    docker cp scripts/migrate.sh "restaurant_saas_mysql:$temp/scripts/migrate.sh"
    Require-Success 'Migration runner copy failed'
    docker exec restaurant_saas_mysql sh -c "sed -i 's/\r$//' $temp/scripts/migrate.sh $temp/migrations/*.sql"
    Require-Success 'Could not normalize migration files'
    docker exec -e DB_HOST=127.0.0.1 -e DB_NAME -e DB_MIGRATION_USER -e DB_MIGRATION_PASSWORD restaurant_saas_mysql bash "$temp/scripts/migrate.sh"
    Require-Success 'Migration 017 failed'
    $done = docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B restaurant_saas -e "SELECT COUNT(*) FROM schema_migrations WHERE version='017';"
    Require-Success 'Could not verify migration 017'
    if ($done -ne '1') { throw 'Migration 017 is not recorded' }
    $check = @(docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B restaurant_saas -e "SELECT CONCAT(plan_code,':',JSON_UNQUOTE(JSON_EXTRACT(features_json,'$.inventory')),':',JSON_UNQUOTE(JSON_EXTRACT(features_json,'$.reports'))) FROM plans WHERE plan_code IN ('FREE','STARTER','PRO') ORDER BY plan_code;")
    Require-Success 'Could not verify default feature configuration'
    if (($check -join '|') -ne 'FREE:false:false|PRO:true:true|STARTER:true:false') { throw 'Default feature plan verification failed' }
    docker exec restaurant_saas_mysql rm -rf $temp
    Require-Success 'Temporary file cleanup failed'
    Write-Host 'Migration 017 and default plan features configured successfully. Start the new backend with docker compose up -d --no-build backend.' -ForegroundColor Green
} catch {
    if ($stopped) { Write-Warning 'Backend was stopped. Do not restart an old image against the changed schema. Send the error for review.' }
    throw
} finally {
    foreach ($k in $names) { [Environment]::SetEnvironmentVariable($k,$oldEnv[$k]) }
    Pop-Location
}
