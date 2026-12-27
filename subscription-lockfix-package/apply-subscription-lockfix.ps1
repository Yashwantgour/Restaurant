# Run with the CURRENT DIRECTORY set to the Restaurant project root.
$ErrorActionPreference = 'Stop'
$root = (Get-Location).Path
if (-not (Test-Path (Join-Path $root 'CMakeLists.txt')) -or -not (Test-Path (Join-Path $root 'src/repositories/SubscriptionRepository.cpp'))) {
    throw 'Run from the Restaurant project root.'
}
$rows = Get-Content (Join-Path $PSScriptRoot 'manifest.json') -Raw | ConvertFrom-Json
foreach ($row in $rows) {
    $rel = $row.path.Replace('/','\')
    $target = Join-Path $root $rel
    $source = Join-Path (Join-Path $PSScriptRoot 'changes') $rel
    if ((Get-FileHash $source -Algorithm SHA256).Hash.ToLower() -ne $row.after) { throw "Damaged update file: $rel" }
    if ($row.before) {
        if (-not (Test-Path $target) -or (Get-FileHash $target -Algorithm SHA256).Hash.ToLower() -ne $row.before) {
            throw "Project file changed since the upload: $rel. Nothing has been copied."
        }
    } elseif (Test-Path $target) { throw "New update file already exists: $rel. Nothing has been copied." }
}
$backup = Join-Path $root ('.subscription-lockfix-source-backup-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
foreach ($row in $rows) {
    $rel = $row.path.Replace('/','\')
    $target = Join-Path $root $rel
    $source = Join-Path (Join-Path $PSScriptRoot 'changes') $rel
    if ($row.before) {
        $saved = Join-Path $backup $rel
        New-Item -ItemType Directory -Force (Split-Path $saved) | Out-Null
        Copy-Item -LiteralPath $target -Destination $saved
    }
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    Copy-Item -LiteralPath $source -Destination $target -Force
}
Write-Host "Source update copied. Original files saved at $backup" -ForegroundColor Green
Write-Host 'No running service or database was changed. Next: docker compose build backend billing_catalog. No migration is needed.'
