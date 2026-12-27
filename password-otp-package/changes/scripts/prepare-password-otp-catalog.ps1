# Independent catalog generation, against a fresh isolated MySQL, NEVER main data.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
$qa = 'otp-catalog-qa-' + [Guid]::NewGuid().ToString('N').Substring(0,10)
$started = $false
function New-QASecret {
    $b = New-Object byte[] 32
    $r = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $r.GetBytes($b) } finally { $r.Dispose() }
    [BitConverter]::ToString($b).Replace('-','').ToLower()
}
$names = @('MYSQL_ROOT_PASSWORD','MYSQL_PWD','DB_MIGRATION_PASSWORD')
$oldEnv = @{}
foreach ($k in $names) { $oldEnv[$k] = [Environment]::GetEnvironmentVariable($k) }
function Require-Success([string]$description) {
    if ($LASTEXITCODE -ne 0) { throw $description }
}
function Run-Sql([string]$sql,[bool]$expectFailure=$false) {
    $result = $sql | docker exec -i -e MYSQL_PWD $qa mysql -uroot --batch --raw --skip-column-names restaurant_saas
    $code = $LASTEXITCODE
    if ($expectFailure) {
        if ($code -eq 0) { throw 'A forbidden SQL operation unexpectedly succeeded' }
        return
    }
    if ($code -ne 0) { throw 'Disposable SQL command failed' }
    $result
}
try {
    $image = docker inspect --format '{{.Image}}' restaurant_saas_mysql
    Require-Success 'Could not resolve installed MySQL image'
    $env:MYSQL_ROOT_PASSWORD = New-QASecret
    $env:MYSQL_PWD = $env:MYSQL_ROOT_PASSWORD
    $env:DB_MIGRATION_PASSWORD = New-QASecret
    docker run -d --name $qa --network none -e MYSQL_ROOT_PASSWORD -e MYSQL_DATABASE=restaurant_saas $image --default-authentication-plugin=mysql_native_password --character-set-server=utf8mb4 --collation-server=utf8mb4_unicode_ci --default-time-zone=+00:00 --log-bin-trust-function-creators=1 | Out-Null
    Require-Success 'Could not start disposable MySQL'
    $started = $true
    $ok = $false
    for ($i=0; $i -lt 90; $i++) {
        $priorPreference = $ErrorActionPreference
        try {
            $ErrorActionPreference = 'Continue'
            docker exec -e MYSQL_PWD $qa mysql --protocol=TCP --host=127.0.0.1 -uroot -N -e 'SELECT 1' 2>$null | Out-Null
            $probeExit = $LASTEXITCODE
        } finally { $ErrorActionPreference = $priorPreference }
        if ($probeExit -eq 0) { $ok=$true; break }
        Start-Sleep -Seconds 2
    }
    if (-not $ok) { throw 'Disposable MySQL did not become ready' }
    $sql = "CREATE USER 'restaurant_migrator'@'%' IDENTIFIED BY '$env:DB_MIGRATION_PASSWORD'; GRANT SELECT, INSERT, UPDATE, CREATE, DROP, ALTER, INDEX, REFERENCES, TRIGGER, CREATE VIEW, SHOW VIEW, CREATE ROUTINE, EXECUTE ON restaurant_saas.* TO 'restaurant_migrator'@'%';"
    Run-Sql $sql | Out-Null
    docker exec $qa mkdir -p /tmp/otp-qa/scripts /tmp/otp-qa/migrations
    Require-Success 'Could not create disposable directories'
    docker cp migrations/. "${qa}:/tmp/otp-qa/migrations/"
    Require-Success 'Could not copy migrations'
    docker cp scripts/migrate.sh "${qa}:/tmp/otp-qa/scripts/migrate.sh"
    Require-Success 'Could not copy migration runner'
    docker exec $qa sh -c "sed -i 's/\r$//' /tmp/otp-qa/scripts/migrate.sh /tmp/otp-qa/migrations/*.sql"
    Require-Success 'Could not normalize scripts'
    docker exec -e DB_HOST=127.0.0.1 -e DB_NAME=restaurant_saas -e DB_MIGRATION_USER=restaurant_migrator -e DB_MIGRATION_PASSWORD $qa bash /tmp/otp-qa/scripts/migrate.sh
    Require-Success 'Disposable migrations failed. Do not apply this update to the main database.'
    $env:MYSQL_PWD = $env:DB_MIGRATION_PASSWORD
    $query = [IO.File]::ReadAllText((Join-Path $root 'docker/billing-catalog.sql'))
    $raw = $query | docker exec -i -e MYSQL_PWD $qa mysql --protocol=TCP --host=127.0.0.1 -urestaurant_migrator --batch --raw --skip-column-names restaurant_saas
    Require-Success 'Catalog query failed on disposable schema'
    $env:MYSQL_PWD = $env:MYSQL_ROOT_PASSWORD
    $base = @{}
    foreach ($line in [IO.File]::ReadAllLines((Join-Path $root 'docker/billing-catalog.expected'))) {
        if ($line) { $parts=$line.Split([char]9); $base[$parts[0]]=$parts[1] }
    }
    if (-not $base.ContainsKey('migration:015') -or -not $base.ContainsKey('table:refund_requests') -or $base.Count -lt 613) {
        throw 'Existing migration 015 catalog is missing or incomplete. Do not build or deploy.'
    }
    $seen = @{}
    $lines = @()
    foreach ($line in $raw) {
        $parts = $line.Split([char]9)
        if ($parts.Count -ne 3 -or $parts[1] -notmatch '^[a-f0-9]{64}$') {throw 'Invalid catalog row'}
        $key=$parts[0]; $hash=$parts[1]
        if ($seen.ContainsKey($key)) { throw "Duplicate catalog key: $key" }
        $seen[$key]=$hash
        if ($base.ContainsKey($key)) {
            if ($base[$key] -cne $hash) { throw "Existing pinned object differs: $key" }
        } elseif ($key -notmatch '^(migration:016$|table:password_reset_otps$|(column|index|constraint|foreign-key|check):password_reset_otps:)') {
            throw "Unexpected new catalog object: $key"
        }
        if ($key -match '^(trigger|routine|view):' -and $parts[2] -cne 'restaurant_migrator@%') { throw "Unexpected definer: $key" }
        $lines += ($key + [char]9 + $hash)
    }
    foreach ($key in $base.Keys) { if (-not $seen.ContainsKey($key)) { throw "Missing original pin: $key" } }
    foreach ($key in @('migration:016','table:password_reset_otps','column:password_reset_otps:attempts_left','column:password_reset_otps:otp_digest','constraint:password_reset_otps:ck_password_reset_otp_attempts','constraint:password_reset_otps:ck_password_reset_otp_sends')) {
        if (-not $seen.ContainsKey($key)) {throw "Missing new pin: $key"}
    }
    # Smoke-test the new schema with disposable records. No real user or password is used.
    Run-Sql @'
INSERT INTO users(name,email,password_hash,status,email_verified_at)
VALUES('OTP fixture','otp-qa@example.invalid','fixture-no-login','ACTIVE',UTC_TIMESTAMP(3));
SET @u=LAST_INSERT_ID();
INSERT INTO password_reset_otps(user_id,otp_digest,expires_at,attempts_left,last_sent_at,window_started_at,send_count)
VALUES(@u,REPEAT('a',64),UTC_TIMESTAMP(3)+INTERVAL 10 MINUTE,5,UTC_TIMESTAMP(3),UTC_TIMESTAMP(3),1);
UPDATE password_reset_otps SET attempts_left=attempts_left-1 WHERE user_id=@u;
'@ | Out-Null
    $check = Run-Sql "SELECT CONCAT(attempts_left,'/',send_count,'/',expires_at>UTC_TIMESTAMP(3)) FROM password_reset_otps;"
    if ($check -ne '4/1/1') { throw 'OTP schema smoke check failed' }
    $file = Join-Path $root 'docker/billing-catalog.expected'
    $backup = Join-Path $root ('backups/billing-catalog-before-otp-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.expected')
    New-Item -ItemType Directory -Force (Split-Path $backup) | Out-Null
    Copy-Item -LiteralPath $file -Destination $backup
    [IO.File]::WriteAllLines($file,[string[]]$lines,(New-Object Text.UTF8Encoding($false)))
    Write-Host "Independent catalog verified: $($base.Count) existing pins preserved; $($seen.Count) total. OTP schema smoke check passed." -ForegroundColor Green
} finally {
    if ($started) { docker rm -f -v $qa | Out-Null }
    foreach ($k in $names) {[Environment]::SetEnvironmentVariable($k,$oldEnv[$k])}
    Pop-Location
}
