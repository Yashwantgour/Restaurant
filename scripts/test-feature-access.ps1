param(
    [Parameter(Mandatory=$true)][UInt64]$RestaurantId,
    [Parameter(Mandatory=$true)][ValidateSet('FREE','STARTER','STARTER_QA','PRO')][string]$ExpectedPlan
)
$ErrorActionPreference = 'Stop'
$base = 'http://localhost:8080/api/v1'
$email = Read-Host 'Restaurant owner email'
$secure = Read-Host 'Restaurant owner password' -AsSecureString
try {
    $login = Invoke-RestMethod -Uri "$base/auth/login" -Method POST -ContentType 'application/json' -Body (@{
        email=$email; password=[System.Net.NetworkCredential]::new('', $secure).Password
    } | ConvertTo-Json -Compress)
    $member = @($login.memberships | Where-Object { [UInt64]$_.restaurantId -eq $RestaurantId -and $_.role -eq 'OWNER' -and $_.status -eq 'ACTIVE' })
    if ($member.Count -ne 1) { throw 'The login is not an active owner of the requested QA restaurant.' }
    $headers = @{ Authorization = "Bearer $($login.accessToken)"; 'X-Restaurant-Id' = "$RestaurantId" }
    $sub = Invoke-RestMethod -Uri "$base/subscriptions/current" -Headers $headers
    $effective = $sub.subscription.effectivePlanCode
    if ($effective -ne $ExpectedPlan) { throw "Expected effective plan $ExpectedPlan; actual $effective. Switch plans in the UI first." }
    $inv = ($ExpectedPlan -ne 'FREE')
    $reports = ($ExpectedPlan -eq 'PRO')
    if ($sub.subscription.features.inventory -ne $inv -or $sub.subscription.features.reports -ne $reports) {
        throw 'Default feature flags do not match the expected tier; inspect Super Admin catalog.'
    }
    $tests = @(
        @{ Path='/menu'; Allowed=$true },
        @{ Path='/orders'; Allowed=$true },
        @{ Path='/kitchen/tickets'; Allowed=$true },
        @{ Path='/waiter/dashboard'; Allowed=$true },
        @{ Path='/billing/orders'; Allowed=$true },
        @{ Path='/inventory'; Allowed=$inv },
        @{ Path='/inventory/suppliers'; Allowed=$inv },
        @{ Path='/inventory/purchase-orders'; Allowed=$inv },
        @{ Path='/reports/overview'; Allowed=$reports }
    )
    $failed = 0
    foreach ($t in $tests) {
        $status = 0; $code = ''
        try {
            $r = Invoke-WebRequest -UseBasicParsing -Uri ($base + $t.Path) -Headers $headers -Method GET
            $status = [int]$r.StatusCode
        } catch {
            if (-not $_.Exception.Response) { throw }
            $status = [int]$_.Exception.Response.StatusCode
            $raw = $_.ErrorDetails.Message
            if (-not $raw) {
                $stream = $_.Exception.Response.GetResponseStream()
                if ($stream) { $reader = New-Object IO.StreamReader($stream); try { $raw = $reader.ReadToEnd() } finally { $reader.Dispose() } }
            }
            try { $code = ($raw | ConvertFrom-Json).error.code } catch { $code = '' }
        }
        $ok = ($t.Allowed -and $status -eq 200) -or (-not $t.Allowed -and $status -eq 403 -and $code -eq 'PLAN_FEATURE_REQUIRED')
        if (-not $ok) { $failed++ }
        Write-Host ("{0,-34} HTTP {1} {2} {3}" -f $t.Path,$status,$code,$(if ($ok) {'PASS'} else {'FAIL'}))
    }
    if ($failed) { throw "$failed API access checks failed. Review the result." }
    Write-Host "All read-only entitlement checks passed for $effective." -ForegroundColor Green
} finally {
    Remove-Variable login,secure,headers,sub -ErrorAction SilentlyContinue
}
