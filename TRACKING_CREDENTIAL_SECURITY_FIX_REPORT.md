# Task 6A.1.2 Tracking Credential Security Fix Report

**Date** 2026-12-21  
**Scope** Public customer QR entry, QR validation, tracking, and the production Nginx template.

## Findings and changes

- The customer page previously sent the QR validation credential in the API query and put the tracking bearer token in every polling URL. Validation now requires `X-QR-Token` and tracking requires `X-Session-Token`. Both reject legacy credential query parameters with HTTP 400, including requests that also send a valid header. The API still permits credential-bearing JSON bodies for order placement and session creation. Errors carry generic messages without credential values.
- Existing printed `/menu/{slug}?qr=…` links and older customer landing aliases remain valid. The browser reads the credential in an early, no-referrer bootstrap, removes it from the address bar with `history.replaceState`, and keeps it in memory for header-based validation. New owner and portal links put the QR credential in a URL fragment. The owner QR API returns a plain landing URL and the QR token as separate fields.
- Plain HTTP printed links use a static upgrade page that moves the QR into the HTTPS fragment in the browser. It does not echo credentials in an HTTP Location header. Public API redirects strip their query strings. The first request from a legacy printed HTTP or HTTPS query link still reaches the receiving server in its original form. Previously printed links cannot retroactively change that request.
- Production Nginx keeps access logging enabled with a path-only format based on `$uri`. It omits query strings, Referer, and credential headers. The customer and public API locations suppress raw request-line error logging. Customer routes send `Referrer-Policy: no-referrer`. Proxy caching is disabled, and the tracking handler returns `Cache-Control: no-store` on both success and errors.
- CORS permits the QR and session header names from configured allowed origins. The public validators continue to compare hashes within the authorized restaurant. No schema migration or billing changes were needed.

## Tracking lifetime policy

Tracking after checkout is intentional. A valid token may still track an active order or view its final status for **24 hours after the session closes**, subject to an absolute **72-hour limit from session opening**. A session marked `EXPIRED` is immediately ineligible. Restaurant deactivation also denies access. These rules use the existing `status`, `opened_at`, and `closed_at` columns. Closing a session ends replay authorization and starts the tracking grace period. Changing a table QR does not revoke already issued tracking tokens.

## Verification

| Check | Observed result |
|---|---|
| Backend and unit tests | Docker build succeeded. **57/57** C++ tests passed in **11.98 seconds**. JavaScript syntax checks passed for the customer, owner, and landing scripts. |
| Chrome DevTools network | In the local backend browser session, a legacy printed link opened the fixture menu, and the browser scrubbed the QR before subsequent requests. Actual UI checkout and tracking produced HTTP 200 QR validation and tracking requests on query-free URLs. DevTools showed `X-QR-Token` and `X-Session-Token` on the respective requests, no Referer value, and `no-store` / `no-referrer` responses. The older customer `token` alias and new fragment links also loaded and scrubbed successfully. |
| Production proxy configuration on local QA | Built the production Nginx Dockerfile and started its actual template and entrypoint on loopback. `nginx -t` passed. TLS tests pinned the certificate from that QA container. The legacy HTTPS menu returned HTTP 200 without a credential-bearing Location. The HTTP bridge preserved the QR in the HTTPS fragment when its delivered script was exercised. Public API HTTP redirects did not echo query credentials. |
| Proxy access logs | The local production-config proxy logged ordinary landing and API paths. The captured log window contained zero raw QR, proof, tracking-token, or query-string matches, including after rejected query requests and a deliberately credential-bearing Referer. |
| Replay and tenant isolation | A simulated lost response was followed by HTTP 201 replay. The recovered token returned HTTP 200 through the proxy using the tracking header. Invalid QR and malformed session credentials returned HTTP 401. Unknown and cross-tenant tracking credentials returned HTTP 404. Legacy API query credentials returned HTTP 400. MySQL showed one order and one dining session for the recovery key. |
| Tracking lifetime and caching | An active order remained trackable immediately after the session closed. A 25-hour-old closed session, a 73-hour-old open session, and an `EXPIRED` session all denied tracking. Both successful and rejected tracking requests returned `no-store`. |

The browser session and TLS proxy tests ran locally. No deployed production instance or upstream logging infrastructure was verified. No screenshot or credential value is included in this report. The tests retained isolated QA records, including the sessions used to exercise expiration. Existing database records and BillingRepository were preserved.

## Task 6A.1.3 follow-up

Placement, existing-session replay, QR recovery, and tracking now use one lifetime policy. Proxy access logs use fixed route labels in place of request paths. The local browser-through-HTTPS test covered legacy QR navigation, new fragment links, Reload, Back, and Forward. Visible history URLs were clean, while Chromium retained the original navigation value in DevTools metadata. Replace old printed HTTP QR codes with HTTPS fragment links. [Session lifetime security fix report](SESSION_LIFETIME_SECURITY_FIX_REPORT.md)

## Task 6A.1.5 follow-up

The tracker now reacts to an explicit `401 SESSION_EXPIRED` by clearing the expired context and stopping its polling timer. Chrome verified that temporary failures preserve the current order and that fresh QR scans and lost-response recovery still work. [Tracking expiration UI fix report](TRACKING_EXPIRATION_UI_FIX_REPORT.md)

## Remaining limits

- Existing QR query links may be visible to the scan application or an upstream intermediary on their first navigation. The browser scrub and proxy policy protect subsequent use and this proxy's logs. Newly issued links should use the fragment format.
- The HTTP bridge requires JavaScript and cannot make the initial plaintext request of an old HTTP link confidential. Use HTTPS for newly printed links.
- Customers lose order tracking when either configured lifetime boundary is reached, even if the order remains active. The existing QR-only lost-response recovery still requires its private proof and the original open dining session.
