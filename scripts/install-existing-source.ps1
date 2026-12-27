# Optional source-only installation into an already migrated v017 development workspace.
param([Parameter(Mandatory=$true)][string]$TargetRoot,[switch]$ConfirmOverwriteSource)
$ErrorActionPreference = 'Stop'
if (!$ConfirmOverwriteSource) { throw 'This replaces managed source files. Inspect the release and use -ConfirmOverwriteSource if intended.' }
$sourceRoot = (Resolve-Path -LiteralPath (Split-Path $PSScriptRoot -Parent)).Path
$target = (Resolve-Path -LiteralPath $TargetRoot).Path
if ($target -eq $sourceRoot) { throw 'Extract the release separately from the existing project.' }
if (!(Test-Path (Join-Path $target 'CMakeLists.txt')) -or !(Test-Path (Join-Path $target '.env')) -or !(Test-Path (Join-Path $target 'docker-compose.yml'))) { throw 'Target is not an existing configured Restaurant project.' }

# Reuse the locally verified final pin file. Never overwrite it with the supplied 014 baseline.
$catalog = Join-Path $target 'docker/billing-catalog.expected'
$pins = @{}
foreach ($line in [IO.File]::ReadAllLines($catalog)) {
    if (!$line) { continue }
    $parts = $line.Split([char]9)
    if ($parts.Count -ne 2 -or $parts[1] -notmatch '^[a-f0-9]{64}$' -or $pins.ContainsKey($parts[0])) { throw 'Invalid existing catalog' }
    $pins[$parts[0]] = $parts[1]
}
if ($pins.Count -ne 631 -or !$pins.ContainsKey('migration:017') -or !$pins.ContainsKey('table:password_reset_otps') -or !$pins.ContainsKey('routine:billing015_refund_decide')) { throw 'Existing verified migration 017 catalog required. No source files changed.' }
foreach ($line in [IO.File]::ReadAllLines((Join-Path $sourceRoot 'docker/billing-catalog.v014.expected'))) {
    if (!$line) { continue }
    $parts = $line.Split([char]9)
    if (!$pins.ContainsKey($parts[0]) -or $pins[$parts[0]] -cne $parts[1]) { throw 'Existing catalog baseline differs. No files changed.' }
}
$manifest = Get-Content -LiteralPath (Join-Path $sourceRoot 'release-files.json') -Raw | ConvertFrom-Json
$changes = @()
foreach ($row in $manifest) {
    $rel = $row.path
    if ($rel -eq 'docker/billing-catalog.expected' -or $rel -in @('docker-compose.yml','docker-compose.prod.yml','.env.example','.gitignore','.gitattributes','.dockerignore','README.md')) { continue }
    if ($rel -notmatch '^(CMakeLists\.txt$|(src|include|frontend|docker|migrations|scripts|templates|tests)/[a-zA-Z0-9_. /-]+$)' -or $rel -match '(^|/)\.\.(/|$)') { throw "Unexpected release path: $rel" }
    $src = Join-Path $sourceRoot $rel
    if (!(Test-Path -LiteralPath $src -PathType Leaf) -or (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash -ine $row.sha256) { throw "Release file differs: $rel" }
    $dest = Join-Path $target $rel
    if ((Test-Path -LiteralPath $dest) -and !(Test-Path -LiteralPath $dest -PathType Leaf)) { throw "Target path is not a file: $rel" }
    if ((Test-Path -LiteralPath $dest -PathType Leaf) -and (Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ieq $row.sha256) { continue }
    $changes += [pscustomobject]@{rel=$rel;src=$src;dest=$dest;had=(Test-Path -LiteralPath $dest -PathType Leaf)}
}
$backup = Join-Path $target ('.complete-release-source-backup-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $backup | Out-Null
foreach ($c in $changes) {
    if ($c.had) {
        $saved = Join-Path $backup $c.rel
        New-Item -ItemType Directory -Force (Split-Path $saved) | Out-Null
        Copy-Item -LiteralPath $c.dest -Destination $saved
    }
}
$applied = @()
try {
    foreach ($c in $changes) {
        New-Item -ItemType Directory -Force (Split-Path $c.dest) | Out-Null
        $applied += $c
        Copy-Item -LiteralPath $c.src -Destination $c.dest -Force
    }
} catch {
    foreach ($c in $applied) {
        if ($c.had) { Copy-Item -LiteralPath (Join-Path $backup $c.rel) -Destination $c.dest -Force }
        elseif (Test-Path -LiteralPath $c.dest -PathType Leaf) { Remove-Item -LiteralPath $c.dest -Force }
    }
    throw
}
$changes | Select-Object rel,had | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $backup 'changed-files.json') -Encoding UTF8
Write-Host "Installed $($changes.Count) changed source files; original files: $backup" -ForegroundColor Green
Write-Host 'Existing .env, Compose configuration, catalog, database and volumes left untouched.'
Write-Host 'Run docker compose build backend billing_catalog and docker compose up -d --no-build backend FROM THE EXISTING PROJECT ROOT.'
