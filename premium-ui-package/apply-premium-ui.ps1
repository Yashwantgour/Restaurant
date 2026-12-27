# Run from the Restaurant project root. Windows PowerShell 5.1 compatible.
$ErrorActionPreference = 'Stop'
$root = (Get-Location).Path
$utf8 = New-Object System.Text.UTF8Encoding($false)
if (!(Test-Path (Join-Path $root 'CMakeLists.txt')) -or !(Test-Path (Join-Path $root 'frontend/shared/workspace.js'))) { throw 'Run in the Restaurant project root.' }
$pages = @('index.html','owner/index.html','kitchen/index.html','waiter/index.html','cashier/index.html','customer/index.html','inventory/index.html','reports/index.html','subscriptions/index.html','admin/index.html')
$assets = @('premium.css','premium.js')
$changes = @()
foreach ($p in $pages) {
    $rel = 'frontend/' + $p
    $path = Join-Path $root $rel
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing page: $rel. No files changed." }
    $raw = [IO.File]::ReadAllText($path)
    if ($raw.Contains('/shared/premium.css') -or $raw.Contains('/shared/premium.js')) { throw "Premium UI already present in $rel. No files changed." }
    if ([regex]::Matches($raw,'(?i)</head>').Count -ne 1) { throw "Unexpected HTML structure: $rel. No files changed." }
    $newline = if ($raw.Contains("`r`n")) { "`r`n" } else { "`n" }
    $insert = '  <link rel="stylesheet" href="/shared/premium.css?v=1" />' + $newline + '  <script src="/shared/premium.js?v=1" defer></script>' + $newline
    $headEnd = [regex]::Match($raw,'(?i)</head>').Index
    $updated = $raw.Insert($headEnd, $insert)
    $changes += [pscustomobject]@{ Path=$rel; Content=$updated; New=$false }
}
foreach ($a in $assets) {
    $source = Join-Path (Join-Path $PSScriptRoot 'assets') $a
    $rel = 'frontend/shared/' + $a
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing package asset $a. No files changed." }
    if (Test-Path -LiteralPath (Join-Path $root $rel)) { throw "Asset already exists: $rel. No files changed." }
    $changes += [pscustomobject]@{ Path=$rel; Content=$null; New=$true; Source=$source }
}
$backup = Join-Path $root ('.premium-ui-backup-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
if (Test-Path $backup) { throw 'Backup folder already exists; retry in one second.' }
New-Item -ItemType Directory -Path $backup | Out-Null
foreach ($c in $changes) {
    if (!$c.New) {
        $saved = Join-Path $backup $c.Path
        New-Item -ItemType Directory -Force (Split-Path $saved) | Out-Null
        Copy-Item -LiteralPath (Join-Path $root $c.Path) -Destination $saved
    }
}
$applied = @()
try {
    foreach ($c in $changes) {
        $target = Join-Path $root $c.Path
        $applied += $c
        if ($c.New) { Copy-Item -LiteralPath $c.Source -Destination $target }
        else { [IO.File]::WriteAllText($target, $c.Content, $utf8) }
    }
    $manifest = @($changes | ForEach-Object {
        [pscustomobject]@{ path=$_.Path; new=$_.New; sha256=(Get-FileHash -LiteralPath (Join-Path $root $_.Path) -Algorithm SHA256).Hash }
    })
    $manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $backup 'installed.json') -Encoding UTF8
} catch {
    foreach ($c in $applied) {
        $target = Join-Path $root $c.Path
        if ($c.New) { if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Force } }
        else { Copy-Item -LiteralPath (Join-Path $backup $c.Path) -Destination $target -Force }
    }
    throw
}
Write-Host "Premium UI installed: 10 pages, 2 shared assets." -ForegroundColor Green
Write-Host "Original pages backed up: $backup"
Write-Host 'No backend, API, database, business JS or running container changed.'
Write-Host 'Next: docker compose build backend billing_catalog'
