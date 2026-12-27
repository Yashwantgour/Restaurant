# Windows PowerShell 5.1, run from the extracted release; never modifies DB or environment.
param([Parameter(Mandatory=$true)][string]$TargetRoot)
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath (Split-Path $PSScriptRoot -Parent)).Path
$target = (Resolve-Path -LiteralPath $TargetRoot).Path
if ($source -eq $target) { throw 'Extract the new release separately; TargetRoot must be your existing Restaurant project.' }
if (!(Test-Path -LiteralPath (Join-Path $target 'CMakeLists.txt')) -or !(Test-Path -LiteralPath (Join-Path $target 'frontend/shared/workspace.js'))) { throw 'Invalid Restaurant project.' }
$rows = @(Get-Content -LiteralPath (Join-Path $PSScriptRoot 'enterprise-ui-files.json') -Raw | ConvertFrom-Json)
if ($rows.Count -ne 12) { throw 'Invalid UI manifest.' }
$allowed = @('frontend/index.html','frontend/owner/index.html','frontend/kitchen/index.html','frontend/waiter/index.html','frontend/cashier/index.html','frontend/customer/index.html','frontend/inventory/index.html','frontend/reports/index.html','frontend/subscriptions/index.html','frontend/admin/index.html','frontend/shared/premium.js','frontend/shared/premium.css')
$changes = @()
$seen = @{}
foreach ($row in $rows) {
    if ($row.path -cnotin $allowed -or $seen.ContainsKey($row.path)) { throw 'Invalid manifest path.' }
    $seen[$row.path] = $true
    $src = Join-Path $source $row.path
    $dest = Join-Path $target $row.path
    if (!(Test-Path -LiteralPath $src -PathType Leaf) -or !(Test-Path -LiteralPath $dest -PathType Leaf)) { throw "Missing source or target: $($row.path). No project files changed." }
    if ((Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash -ine $row.after) { throw "Release hash mismatch: $($row.path). No project files changed." }
    $hash = (Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash
    if ($hash -ieq $row.after) { continue }
    if ($hash -ine $row.before) { throw "Local file differs from the supplied Premium v1 baseline: $($row.path). No project files changed. Do not force overwrite; request a merge." }
    $changes += $row
}
if (!$changes.Count) { Write-Host 'Enterprise UI already installed.'; return }
$backup = Join-Path $target ('.enterprise-ui-backup-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $backup | Out-Null
foreach ($row in $changes) {
    $saved = Join-Path $backup $row.path
    New-Item -ItemType Directory -Force (Split-Path $saved) | Out-Null
    Copy-Item -LiteralPath (Join-Path $target $row.path) -Destination $saved
}
$applied = @()
try {
    foreach ($row in $changes) {
        $applied += $row
        Copy-Item -LiteralPath (Join-Path $source $row.path) -Destination (Join-Path $target $row.path) -Force
        if ((Get-FileHash -LiteralPath (Join-Path $target $row.path) -Algorithm SHA256).Hash -ine $row.after) { throw "Copy verification failed: $($row.path)" }
    }
    ConvertTo-Json -InputObject @($changes) -Depth 4 | Set-Content -LiteralPath (Join-Path $backup 'manifest.json') -Encoding UTF8
} catch {
    foreach ($row in $applied) {
        Copy-Item -LiteralPath (Join-Path $backup $row.path) -Destination (Join-Path $target $row.path) -Force
    }
    throw
}
Write-Host "Enterprise UI 2.0 installed. Changed $($changes.Count) presentation files." -ForegroundColor Green
Write-Host "Backup: $backup"
Write-Host 'No .env, catalog, DB, migrations, Compose config or application JS changed.'
Write-Host 'From your EXISTING project: docker compose build backend ; docker compose up -d --no-build --no-deps backend'
