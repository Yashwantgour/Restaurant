param([Parameter(Mandatory=$true)][string]$Backup)
$ErrorActionPreference = 'Stop'
$root = (Get-Location).Path
if (!(Test-Path (Join-Path $root 'CMakeLists.txt'))) { throw 'Run in the Restaurant project root.' }
$backupPath = (Resolve-Path -LiteralPath $Backup).Path
$manifest = Get-Content -LiteralPath (Join-Path $backupPath 'installed.json') -Raw | ConvertFrom-Json
$allowed = @('frontend/index.html','frontend/owner/index.html','frontend/kitchen/index.html','frontend/waiter/index.html','frontend/cashier/index.html','frontend/customer/index.html','frontend/inventory/index.html','frontend/reports/index.html','frontend/subscriptions/index.html','frontend/admin/index.html','frontend/shared/premium.css','frontend/shared/premium.js')
if (@($manifest).Count -ne $allowed.Count -or @($manifest.path | Select-Object -Unique).Count -ne $allowed.Count) { throw 'Invalid backup manifest.' }
foreach ($r in $manifest) {
    if ($r.path -notin $allowed) { throw 'Unexpected manifest path.' }
    $target = Join-Path $root $r.path
    if (!(Test-Path -LiteralPath $target -PathType Leaf) -or (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $r.sha256) { throw "File changed after installation: $($r.path). No files reverted; review manually." }
    if (!$r.new -and !(Test-Path -LiteralPath (Join-Path $backupPath $r.path) -PathType Leaf)) { throw "Missing backup file: $($r.path)" }
}
foreach ($r in $manifest) {
    $target = Join-Path $root $r.path
    if ($r.new) { Remove-Item -LiteralPath $target -Force }
    else { Copy-Item -LiteralPath (Join-Path $backupPath $r.path) -Destination $target -Force }
}
Write-Host 'Original UI restored. Rebuild backend and billing_catalog to deploy.' -ForegroundColor Green
