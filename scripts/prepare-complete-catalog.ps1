# Prepare schema pins in THREE fresh, isolated MySQL containers; never read main data.
# Requires restaurant_saas_mysql to exist (for its exact MySQL image ID).
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$stage = Join-Path ([IO.Path]::GetTempPath()) ('restaurant-complete-catalog-' + [Guid]::NewGuid().ToString('N'))
function Read-Pins([string]$path) {
    $pins = @{}
    foreach ($line in [IO.File]::ReadAllLines($path)) {
        if (!$line) { continue }
        $parts = $line.Split([char]9)
        if ($parts.Count -ne 2 -or $parts[1] -notmatch '^[a-f0-9]{64}$' -or $pins.ContainsKey($parts[0])) { throw 'Invalid pin file' }
        $pins[$parts[0]] = $parts[1]
    }
    return $pins
}
$base = Read-Pins (Join-Path $root 'docker/billing-catalog.v014.expected')
if ($base.Count -ne 569 -or !$base.ContainsKey('migration:014')) { throw 'Unexpected migration 014 baseline' }
try {
    foreach ($dir in @('docker','scripts','migrations')) { New-Item -ItemType Directory -Force (Join-Path $stage $dir) | Out-Null }
    foreach ($f in @('billing-catalog.sql','billing-catalog.v014.expected')) {
        Copy-Item -LiteralPath (Join-Path $root "docker/$f") -Destination (Join-Path $stage "docker/$f")
    }
    Copy-Item -LiteralPath (Join-Path $stage 'docker/billing-catalog.v014.expected') -Destination (Join-Path $stage 'docker/billing-catalog.expected')
    foreach ($f in @('prepare-refund-catalog.ps1','prepare-password-otp-catalog.ps1','prepare-feature-catalog.ps1','migrate.sh')) {
        Copy-Item -LiteralPath (Join-Path $root "scripts/$f") -Destination (Join-Path $stage "scripts/$f")
    }
    $steps = @(
        @{version=15; script='prepare-refund-catalog.ps1'; count=613},
        @{version=16; script='prepare-password-otp-catalog.ps1'; count=630},
        @{version=17; script='prepare-feature-catalog.ps1'; count=631}
    )
    $prior = $base
    foreach ($step in $steps) {
        foreach ($f in (Get-ChildItem (Join-Path $root 'migrations') -Filter '*.sql' -File)) {
            if ($f.Name -match '^([0-9]{3})_' -and [int]$Matches[1] -le $step.version) {
                Copy-Item -LiteralPath $f.FullName -Force -Destination (Join-Path $stage 'migrations')
            }
        }
        Write-Host "Verifying migration $($step.version) in an independent MySQL database..."
        & (Join-Path $stage "scripts/$($step.script)")
        $next = Read-Pins (Join-Path $stage 'docker/billing-catalog.expected')
        $key = 'migration:' + $step.version.ToString('000')
        if ($next.Count -ne $step.count -or !$next.ContainsKey($key)) { throw "Unexpected pin count or migration $key" }
        foreach ($k in $prior.Keys) { if (!$next.ContainsKey($k) -or $next[$k] -cne $prior[$k]) { throw "Original pin differs: $k" } }
        $prior = $next
    }
    $target = Join-Path $root 'docker/billing-catalog.expected'
    $current = Read-Pins $target
    foreach ($k in $current.Keys) { if (!$prior.ContainsKey($k) -or $prior[$k] -cne $current[$k]) { throw "Existing pin differs: $k. No catalog replaced." } }
    $backupDir = Join-Path $root 'backups'
    New-Item -ItemType Directory -Force $backupDir | Out-Null
    $backup = Join-Path $backupDir ('billing-catalog-before-complete-' + [Guid]::NewGuid().ToString('N') + '.expected')
    Copy-Item -LiteralPath $target -Destination $backup
    Copy-Item -LiteralPath (Join-Path $stage 'docker/billing-catalog.expected') -Destination $target -Force
    Write-Host 'Verified all 631 schema pins through migration 017; original catalog backed up.' -ForegroundColor Green
} finally {
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
}
