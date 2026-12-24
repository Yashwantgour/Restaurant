# Task 6A.1.3 Public Dining Session Lifetime and Logging Fix

**Date** 2026-12-21  
**Scope** Public order placement, replay, QR credential recovery, tracking, and production Nginx access logging.

## Task 6A.1.5 tracking expiration UI follow-up

Matching expired tracking requests now return `401 SESSION_EXPIRED`. The browser stops polling, clears the expired order view and credentials, and displays a persistent rescan message. Unmatched lookups still return `404 NOT_FOUND`. The status codes in the Task 6A.1.3 test table record the behavior at the time of that run. [Tracking expiration UI fix report](TRACKING_EXPIRATION_UI_FIX_REPORT.md)

## Task 6A.1.4 customer route follow-up

Customer landing responses now share case-insensitive referrer handling at Drogon and Nginx. The customer HTML lives outside the static document root, so normalized aliases use the same handler and receive `Cache-Control: no-store`. Direct HTTP and local TLS checks passed for mixed-case paths, repeated slashes, and dot segments. [Customer route security fix report](CUSTOMER_ROUTE_SECURITY_FIX_REPORT.md)

## Findings and implementation

- Tracking was the only path that applied the 72-hour absolute lifetime. Existing-session placement and both replay paths could still accept an over-age session marked `OPEN`. All four paths now apply the same lifetime calculation to the session status and elapsed times returned by MySQL. Both ages use `UTC_TIMESTAMP(3)` from the same statement. No schema migration is required.
- An `OPEN` session expires at `opened_at + 72 hours`. A `CLOSED` session can track until the earlier of `closed_at + 24 hours` and `opened_at + 72 hours`. The exact deadline is exclusive. A session marked `EXPIRED` is denied immediately. Missing or inconsistent closure timestamps fail closed.
- Placement and replay still require an open session. Existing-session placement checks the policy on the initial locking read and again immediately before commit. An expired session returns HTTP 401 `SESSION_EXPIRED` with instructions to scan the current table QR for a fresh session. The closed-session grace applies to tracking. QR recovery still verifies the current QR, private proof, and original session-token hash before releasing a credential.
- Production Nginx access logs now use fixed method and route labels with status, bytes, and duration. The format does not log request paths, request lines, query parameters, Referer, or credential headers. Customer and public API locations retain their scoped suppression of Nginx error output that could contain a raw request line. Access logging remains enabled, and unrelated error logging remains as configured. [Nginx map directive](https://nginx.org/en/docs/http/ngx_http_map_module.html)

## Clock-controlled unit tests

The tests pass explicit ages to the shared policy. They do not sleep or alter the machine clock.

| Boundary | Result |
|---|---|
| OPEN 1 ms before 72 hours | Allowed |
| OPEN exactly at 72 hours | Expired |
| OPEN 1 ms after 72 hours | Expired |
| CLOSED 1 ms before the 24-hour grace, before the absolute deadline | Tracking allowed |
| CLOSED exactly at the 24-hour grace | Expired |
| CLOSED 1 ms before an earlier 72-hour deadline | Tracking allowed |
| CLOSED exactly at and 1 ms after the earlier 72-hour deadline | Expired |
| EXPIRED with zero elapsed age | Denied |
| Invalid or missing timestamps | Denied |

## Live API, browser, and proxy evidence

| Check | Observed result |
|---|---|
| Clean backend build and full C++ suite | `docker compose --progress plain build --no-cache backend` succeeded. The builder ran `ctest --test-dir build --output-on-failure`. **60/60 passed in 11.88 seconds**, including the lifetime and deadlock-retry tests. |
| OPEN session placement and replay | At 71 hours, tracking returned HTTP 200 and session replay returned HTTP 201. At 73 hours, tracking returned 404, and replay and placement returned 401 `SESSION_EXPIRED`. The rejected placement left no idempotency row. A fresh QR-authorized session accepted a new order. |
| Recovery and closed tracking | In-lifetime QR replay recovered a credential that tracked successfully. QR recovery returned 401 after 72 hours or when the session was marked `EXPIRED`. A closed session tracked at 23 hours after closure, then failed at 25 hours, after the earlier absolute deadline, and after explicit expiration. Closed-session replay remained unavailable. |
| Tenant isolation, idempotency, integrity | Cross-tenant replay returned 401 and cross-tenant tracking returned 404. Five simultaneous duplicate requests produced five HTTP 201 responses, four replays, one order, and one common tracking credential. MySQL verified four completed claims and four matching orders, with no order-item or session-link mismatches. |
| Browser through the production-config proxy | Local Chromium DevTools followed a legacy printed HTTP link. The bridge returned HTTP 200 without a Location header, and the credential reached a trusted HTTPS menu in a fragment before the page scrubbed it. The new HTTPS fragment link also authorized the table and scrubbed the fragment. QR validation and tracking both returned HTTP 200 with credential headers, query-free API URLs, and no Referer. |
| Reload, Back, and Forward | Chrome DevTools confirmed clean navigation URLs on direct backend navigation and with Chromium through the HTTPS proxy. DevTools still exposed the original QR in `userTypedURL` metadata for the tested navigations, including the new fragment link. No credential values were copied into the report. |
| Local TLS and logging | The production Nginx template passed `nginx -t` and ran on a loopback-only proxy. Access logs contained fixed route labels and no fixture QR, session credential, proof, or supplied path/header canary. Log checks were repeated after the browser runs. |

The live tests used isolated fixture workspaces with the prefix `lifeqa-3e5938141d`. Timestamp changes were restricted to those QA sessions. Existing database records were preserved. The Windows trust import was canceled. The browser-through-proxy test used a separate disposable Chromium container with the localhost leaf trusted only inside that container, which was removed afterward. Tests ran against the production **configuration** locally, and did not touch deployed production infrastructure.

## Remaining limitations

- The first request from a legacy printed HTTP link can expose its credential before the HTTPS bridge runs. Replace old HTTP printed codes with HTTPS fragment links. The fragment avoids sending its credential in the initial HTTP request, and address-bar cleanup does not erase the scanner's copy or Chrome's original navigation metadata.
- Reloading an already-scrubbed URL cannot restore a QR credential the page held only in memory. Scan the QR again to authorize a new dining session.
- The live test exercised the expiry decisions with QA timestamps and the real database clock. The exact boundary cases were verified in unit tests. The browser did not use or expose any production credential.
