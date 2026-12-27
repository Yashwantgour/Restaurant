# Main DB upgrade: run only after independent catalog preflight AND successful Docker build.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
$names = @('MYSQL_PWD','DB_NAME','DB_MIGRATION_USER','DB_MIGRATION_PASSWORD')
$oldEnv = @{}
foreach ($k in $names) { $oldEnv[$k] = [Environment]::GetEnvironmentVariable($k) }
$temp = '/tmp/otp016-' + [Guid]::NewGuid().ToString('N').Substring(0,10)
$stopped = $false
function Require-Success([string]$message) {
    if ($LASTEXITCODE -ne 0) { throw $message }
}
try {
    $pins = Get-Content .\docker\billing-catalog.expected -Raw
    if ($pins -notmatch 'migration:016\s' -or $pins -notmatch 'table:password_reset_otps\s' -or $pins -notmatch 'migration:015\s') {
        throw 'Run scripts/prepare-password-otp-catalog.ps1 and build first.'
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
    $migration015 = docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B restaurant_saas -e "SELECT COUNT(*) FROM schema_migrations WHERE version='015';"
    Require-Success 'Could not verify MySQL root credentials'
    if ($migration015 -ne '1') { throw 'Migration 015 must already be applied.' }
    docker compose stop backend billing_catalog
    Require-Success 'Could not stop backend services'
    $stopped = $true
    New-Item -ItemType Directory -Force backups | Out-Null
    docker exec restaurant_saas_mysql mkdir -p "$temp/migrations" "$temp/scripts"
    Require-Success 'Could not create migration directory'
    $dump = "$temp/restaurant_before_otp016.sql"
    docker exec -e MYSQL_PWD restaurant_saas_mysql mysqldump -uroot --single-transaction --routines --triggers --set-gtid-purged=OFF "--result-file=$dump" restaurant_saas
    Require-Success 'Database backup failed'
    $backup = Join-Path $root ('backups/restaurant_before_otp016-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.sql')
    docker cp "restaurant_saas_mysql:${dump}" $backup
    Require-Success 'Could not copy database backup'
    if ((Get-Item -LiteralPath $backup).Length -le 0) { throw 'Database backup is empty' }
    Write-Host "Database backup saved: $backup" -ForegroundColor Green
    docker cp migrations/016_password_reset_otp.sql "restaurant_saas_mysql:$temp/migrations/016_password_reset_otp.sql"
    Require-Success 'Migration copy failed'
    docker cp scripts/migrate.sh "restaurant_saas_mysql:$temp/scripts/migrate.sh"
    Require-Success 'Migration runner copy failed'
    docker exec restaurant_saas_mysql sh -c "sed -i 's/\r$//' $temp/scripts/migrate.sh $temp/migrations/*.sql"
    Require-Success 'Could not normalize migration files'
    docker exec -e DB_HOST=127.0.0.1 -e DB_NAME -e DB_MIGRATION_USER -e DB_MIGRATION_PASSWORD restaurant_saas_mysql bash "$temp/scripts/migrate.sh"
    Require-Success 'Migration 016 failed'
    docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -e "GRANT INSERT, UPDATE ON restaurant_saas.password_reset_otps TO 'restaurant_billing'@'%';"
    Require-Success 'OTP database grant failed'
    $done = docker exec -e MYSQL_PWD restaurant_saas_mysql mysql -uroot -N -B restaurant_saas -e "SELECT COUNT(*) FROM schema_migrations WHERE version='016';"
    Require-Success 'Could not verify migration 016'
    if ($done -ne '1') { throw 'Migration 016 is not recorded' }
    docker exec restaurant_saas_mysql rm -rf $temp
    Require-Success 'Temporary file cleanup failed'
    Write-Host 'Migration 016 and OTP grant configured successfully. Start the new backend with docker compose up -d --no-build backend.' -ForegroundColor Green
} catch {
    if ($stopped) { Write-Warning 'Backend was stopped. Do not restart an old image against the changed schema. Send the error for review.' }
    throw
} finally {
    foreach ($k in $names) { [Environment]::SetEnvironmentVariable($k,$oldEnv[$k]) }
    Pop-Location
}
