# Independent catalog generation, against a fresh isolated MySQL, NEVER main data.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
$qa = 'refund-catalog-qa-' + [Guid]::NewGuid().ToString('N').Substring(0,10)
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
    docker exec $qa mkdir -p /tmp/refund-qa/scripts /tmp/refund-qa/migrations
    Require-Success 'Could not create disposable directories'
    docker cp migrations/. "${qa}:/tmp/refund-qa/migrations/"
    Require-Success 'Could not copy migrations'
    docker cp scripts/migrate.sh "${qa}:/tmp/refund-qa/scripts/migrate.sh"
    Require-Success 'Could not copy migration runner'
    docker exec $qa sh -c "sed -i 's/\r$//' /tmp/refund-qa/scripts/migrate.sh /tmp/refund-qa/migrations/*.sql"
    Require-Success 'Could not normalize scripts'
    docker exec -e DB_HOST=127.0.0.1 -e DB_NAME=restaurant_saas -e DB_MIGRATION_USER=restaurant_migrator -e DB_MIGRATION_PASSWORD $qa bash /tmp/refund-qa/scripts/migrate.sh
    Require-Success 'Disposable migrations failed. Do not apply this update to the main database.'
    $env:MYSQL_PWD = $env:DB_MIGRATION_PASSWORD
    $query = [IO.File]::ReadAllText((Join-Path $root 'docker/billing-catalog.sql'))
    $raw = $query | docker exec -i -e MYSQL_PWD $qa mysql --protocol=TCP --host=127.0.0.1 -urestaurant_migrator --batch --raw --skip-column-names restaurant_saas
    Require-Success 'Catalog query failed on disposable schema'
    $env:MYSQL_PWD = $env:MYSQL_ROOT_PASSWORD
    $base = @{}
    foreach ($line in [IO.File]::ReadAllLines((Join-Path $root 'docker/billing-catalog.v014.expected'))) {
        if ($line) { $parts=$line.Split([char]9); $base[$parts[0]]=$parts[1] }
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
        } elseif ($key -notmatch '^(migration:015$|trigger:billing015_refund_gate$|routine:billing015_refund_(request|decide)$|parameter:billing015_refund_(request|decide):|table:refund_requests$|(column|index|constraint|foreign-key|check):refund_requests:)') {
            throw "Unexpected new catalog object: $key"
        }
        if ($key -match '^(trigger|routine|view):' -and $parts[2] -cne 'restaurant_migrator@%') { throw "Unexpected definer: $key" }
        $lines += ($key + [char]9 + $hash)
    }
    foreach ($key in $base.Keys) { if (-not $seen.ContainsKey($key)) { throw "Missing original pin: $key" } }
    foreach ($key in @('migration:015','table:refund_requests','trigger:billing015_refund_gate','routine:billing015_refund_request','routine:billing015_refund_decide')) {
        if (-not $seen.ContainsKey($key)) {throw "Missing new pin: $key"}
    }
    # Execute a full synthetic settlement in the disposable database.
    Run-Sql @'
INSERT INTO restaurants (restaurant_name,slug,currency) VALUES ('Refund QA','refund-catalog-qa','INR');
SET @t=LAST_INSERT_ID();
INSERT INTO users (name,email,password_hash,status,email_verified_at) VALUES ('QA cashier','refund-qa-cashier@example.invalid','fixture-no-login','ACTIVE',UTC_TIMESTAMP()),('QA owner','refund-qa-owner@example.invalid','fixture-no-login','ACTIVE',UTC_TIMESTAMP());
SET @c=(SELECT user_id FROM users WHERE email='refund-qa-cashier@example.invalid');
SET @a=(SELECT user_id FROM users WHERE email='refund-qa-owner@example.invalid');
INSERT INTO restaurant_members (restaurant_id,user_id,role) VALUES (@t,@c,'CASHIER'),(@t,@a,'OWNER');
INSERT INTO orders (restaurant_id,order_number,order_source,subtotal,total_amount) VALUES (@t,'REFUND-CATALOG-QA','WAITER_POS',100,100);
SET @o=LAST_INSERT_ID();
START TRANSACTION;
CALL billing010_price(@t,@o,'REFUND-CATALOG-QA-INV',100,0,0,100,'INR');
SET @i=(SELECT invoice_id FROM invoices WHERE restaurant_id=@t AND order_id=@o);
CALL billing010_start(@t,@o,@c,@i,'CASH','MANUAL','','',100,'INR');
COMMIT;
'@ | Out-Null
    $vars = @'
SET @t=(SELECT restaurant_id FROM restaurants WHERE slug='refund-catalog-qa');
SET @o=(SELECT order_id FROM orders WHERE restaurant_id=@t);
SET @p=(SELECT payment_id FROM payments WHERE restaurant_id=@t AND order_id=@o);
SET @i=(SELECT invoice_id FROM invoices WHERE restaurant_id=@t AND order_id=@o);
SET @c=(SELECT user_id FROM users WHERE email='refund-qa-cashier@example.invalid');
SET @a=(SELECT user_id FROM users WHERE email='refund-qa-owner@example.invalid');
SET @q=(SELECT request_id FROM refund_requests WHERE restaurant_id=@t AND payment_id=@p ORDER BY request_id DESC LIMIT 1);
'@
    $nl = [Environment]::NewLine
    Run-Sql ($vars + $nl + "START TRANSACTION; CALL billing010_finance(@t,@o,@p,@i,'','OFFLINE_REFUND',0,0,@c,'invalid-direct','QA direct attempt'); COMMIT;") $true
    Run-Sql ($vars + $nl + "CALL billing015_refund_request(@t,@p,@a,'QA self approval');") | Out-Null
    Run-Sql ($vars + $nl + "CALL billing015_refund_decide(@t,@p,@q,@a,'APPROVE','QA self','invalid-self');") $true
    Run-Sql ($vars + $nl + "CALL billing015_refund_decide(@t,@p,@q,@c,'APPROVE','QA unauthorized','invalid-cashier');") $true
    Run-Sql ($vars + $nl + "INSERT INTO users(name,email,password_hash,status,email_verified_at) VALUES('QA manager','refund-qa-manager@example.invalid','fixture-no-login','ACTIVE',UTC_TIMESTAMP()); SET @m=LAST_INSERT_ID(); INSERT INTO restaurant_members(restaurant_id,user_id,role) VALUES(@t,@m,'MANAGER'); CALL billing015_refund_decide(@t,@p,@q,@m,'REJECT','QA rejection','unused');") | Out-Null
    Run-Sql ($vars + $nl + "CALL billing015_refund_request(@t,@p,@c,'QA full refund');") | Out-Null
    Run-Sql ($vars + $nl + "CALL billing015_refund_request(@t,@p,@c,'Duplicate');") $true
    $pending = Run-Sql ($vars + $nl + "SELECT CONCAT(p.status,'/',q.status) FROM payments p JOIN refund_requests q ON q.restaurant_id=p.restaurant_id AND q.payment_id=p.payment_id WHERE q.request_id=@q;")
    if ($pending -ne 'SUCCEEDED/PENDING') { throw 'Pending request changed settlement' }
    Run-Sql ($vars + $nl + "CALL billing015_refund_decide(@t,@p,@q,@a,'APPROVE','QA refund recorded','qa-offline-refund');") | Out-Null
    $final = Run-Sql ($vars + $nl + "SELECT CONCAT(p.status,'/',q.status,'/',i.status,'/',o.payment_status) FROM payments p JOIN refund_requests q ON q.restaurant_id=p.restaurant_id AND q.payment_id=p.payment_id JOIN invoices i ON i.invoice_id=p.invoice_id JOIN orders o ON o.order_id=p.order_id WHERE q.request_id=@q;")
    if ($final -ne 'REFUNDED/REFUNDED/VOID/REFUNDED') { throw 'Approval failed to settle atomically' }
    Run-Sql ($vars + $nl + "CALL billing015_refund_decide(@t,@p,@q,@a,'APPROVE','QA replay','invalid-replay');") $true
    [IO.File]::WriteAllLines((Join-Path $root 'docker/billing-catalog.expected'),[string[]]$lines,(New-Object Text.UTF8Encoding($false)))
    Write-Host "Independent catalog verified: $($base.Count) existing pins preserved; $($seen.Count) total. SQL smoke checks passed." -ForegroundColor Green
} finally {
    if ($started) { docker rm -f -v $qa | Out-Null }
    foreach ($k in $names) {[Environment]::SetEnvironmentVariable($k,$oldEnv[$k])}
    Pop-Location
}
