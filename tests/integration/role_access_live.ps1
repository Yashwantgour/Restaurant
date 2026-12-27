param([string]$BaseUrl='http://localhost:8080')
$ErrorActionPreference='Stop'
if ($BaseUrl -notmatch '^http://(localhost|127\.0\.0\.1)(:\d+)?$') { throw 'Use a local test server only.' }
$cred=Get-Credential -Message 'Sign in with the active QA WAITER account'
$login=Invoke-RestMethod "$BaseUrl/api/v1/auth/login" -Method Post -ContentType 'application/json' -Body (@{email=$cred.UserName;password=$cred.GetNetworkCredential().Password}|ConvertTo-Json)
$m=@($login.memberships | Where-Object {$_.status -eq 'ACTIVE' -and $_.role -eq 'WAITER'})
if($m.Count -ne 1){throw 'Use a QA waiter with exactly one active WAITER membership.'}
$headers=@{Authorization="Bearer $($login.accessToken)";'X-Restaurant-Id'=[string]$m[0].restaurantId}
$ctx=Invoke-RestMethod "$BaseUrl/api/v1/restaurants/current" -Headers $headers
if($ctx.tenantContext.role -ne 'WAITER'){throw 'Server role is not WAITER; stopped before negative tests.'}
$cases=@(
 @('GET','/waiter/dashboard',200),
 @('GET','/menu',200),
 @('GET','/employees',403),
 @('GET','/restaurants/current/settings',403),
 @('GET','/subscriptions/current',403),
 @('GET','/admin/overview',403),
 @('PATCH','/menu/items/0/availability',403),
 @('DELETE','/menu/items/0',403),
 @('PATCH','/employees/0/role',403),
 @('POST','/tables',403),
 @('PATCH','/tables/0',403),
 @('DELETE','/tables/0',403),
 @('POST','/tables/0/qr-code',403),
 @('POST','/tables/0/qr-code/rotate',403),
 @('DELETE','/tables/0/qr-code',403)
)
$fail=0
foreach($case in $cases){
 $method,$path,$expected=$case
 $args=@{Uri="$BaseUrl/api/v1$path";Method=$method;Headers=$headers;UseBasicParsing=$true;ErrorAction='Stop'}
 if($method -in @('POST','PATCH','PUT')){$args.ContentType='application/json';$args.Body='{}'}
 try{$r=Invoke-WebRequest @args;$status=[int]$r.StatusCode}catch{if(-not $_.Exception.Response){throw};$status=[int]$_.Exception.Response.StatusCode}
 $pass=$status -eq $expected
 if(-not $pass){$fail++}
 Write-Host ("{0,-6} {1,-35} HTTP {2} expected {3} {4}" -f $method,$path,$status,$expected,$(if($pass){'PASS'}else{'FAIL'}))
}
Remove-Variable headers,login,cred
if($fail){throw "$fail RBAC checks failed."}
Write-Host 'All live waiter RBAC probes passed. No actual resource IDs were used.'
