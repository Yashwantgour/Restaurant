# Restore only the files installed by the Enterprise UI installer.
param([Parameter(Mandatory=$true)][string]$TargetRoot,[Parameter(Mandatory=$true)][string]$Backup)
$ErrorActionPreference = 'Stop'
$target = (Resolve-Path -LiteralPath $TargetRoot).Path
$saved = (Resolve-Path -LiteralPath $Backup).Path
if (!(Test-Path -LiteralPath (Join-Path $target 'CMakeLists.txt')) -or !(Test-Path -LiteralPath (Join-Path $saved 'manifest.json'))) { throw 'Invalid target or backup.' }
$allowed = @('frontend/index.html','frontend/owner/index.html','frontend/kitchen/index.html','frontend/waiter/index.html','frontend/cashier/index.html','frontend/customer/index.html','frontend/inventory/index.html','frontend/reports/index.html','frontend/subscriptions/index.html','frontend/admin/index.html','frontend/shared/premium.js','frontend/shared/premium.css')
$rows = @(Get-Content -LiteralPath (Join-Path $saved 'manifest.json') -Raw | ConvertFrom-Json)
if (!$rows.Count -or $rows.Count -gt 12) { throw 'Invalid backup manifest.' }
$seen = @{}
foreach ($row in $rows) {
    if ($row.path -cnotin $allowed -or $seen.ContainsKey($row.path)) { throw 'Invalid manifest path.' }
    $seen[$row.path] = $true
    $original = Join-Path $saved $row.path
    $dest = Join-Path $target $row.path
    if (!(Test-Path -LiteralPath $original -PathType Leaf) -or !(Test-Path -LiteralPath $dest -PathType Leaf)) { throw "Missing file: $($row.path)" }
    if ((Get-FileHash -LiteralPath $original -Algorithm SHA256).Hash -ine $row.before) { throw "Backup hash mismatch: $($row.path)" }
    if ((Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ine $row.after) { throw "Current file differs: $($row.path). No files restored; request merge." }
}
foreach ($row in $rows) {
    Copy-Item -LiteralPath (Join-Path $saved $row.path) -Destination (Join-Path $target $row.path) -Force
}
Write-Host 'UI files restored. Rebuild and restart backend from the existing project.' -ForegroundColor Green
