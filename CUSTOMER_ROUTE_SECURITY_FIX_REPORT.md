# Task 6A.1.4 Customer Route Security Fix

**Date** 2026-12-22  
**Result** Both findings fixed and verified on the local Docker stack.

## Changes

- Drogon keeps a case-insensitive customer landing route. Before routing, it normalizes repeated slashes and dot segments when the normalized path matches that landing route. The backend selects `Referrer-Policy` using case-insensitive customer, menu, and public API path matching. The customer bootstrap reads slugs from mixed-case menu paths and uses the lowercase slug for lookup.
- The customer document moved from `frontend/customer/index.html` to `templates/customer/index.html`, outside Drogon's static document root. The Docker runtime packages both directories. One handler serves the customer document with `Cache-Control: no-store`. Customer JavaScript and CSS still use the static file handler.
- Nginx applies its customer referrer policy case-insensitively and sends one `Referrer-Policy` value. The TLS proxy forwards Drogon's `Cache-Control` header. The plain HTTP bridge supplies its own `no-store` because it generates the response locally, and it also recognizes mixed-case landing paths. [Nginx map directive](https://nginx.org/en/docs/http/ngx_http_map_module.html)

## Direct HTTP and Nginx TLS

The test client sent raw request paths to Drogon at `http://localhost:18080` and to Nginx at `https://localhost:18443`. It verified the TLS hostname against the disposable local certificate. Every GET below returned the exact bytes of the customer template with `Content-Type: text/html; charset=utf-8`, exactly one `Cache-Control: no-store`, exactly one `Referrer-Policy: no-referrer`, and no `Expires` header. The HEAD check returned the same headers and document length with an empty body.

| Request | Direct Drogon | Nginx TLS |
|---|---:|---:|
| GET `/customer/` | 200 | 200 |
| GET `/Customer/` | 200 | 200 |
| GET `/CUSTOMER/` | 200 | 200 |
| GET `/menu/demo` | 200 | 200 |
| GET `/Menu/demo` | 200 | 200 |
| GET `/MENU/demo` | 200 | 200 |
| GET `/customer//index.html` | 200 | 200 |
| GET `/customer/index.html` | 200 | 200 |
| GET `/customer` | 200 | 200 |
| GET `//CuStOmEr///INDEX.HTML` | 200 | 200 |
| GET `/customer/./index.html` | 200 | 200 |
| GET `/customer/unused/../index.html` | 200 | 200 |
| GET `/customer/%2Findex.html` | 200 | 200 |
| GET `/MENU//Demo/` | 200 | 200 |
| HEAD `/CUSTOMER//INDEX.HTML` | 200 | 200 |

## Regression checks

| Request | Direct Drogon | Nginx TLS |
|---|---|---|
| GET `/customer/app.js` and `/customer/styles.css` | 200, exact asset bytes, correct MIME types, `Expires`, no `Cache-Control` or `Referrer-Policy` header | 200, same asset bytes and caching, one `no-referrer` header |
| GET `/owner/` | 200 owner HTML, `Expires`, no explicit referrer header | 200 owner HTML, `Expires`, one `strict-origin-when-cross-origin` header |
| GET `/api/v1/health` | 200 JSON, `strict-origin-when-cross-origin` | Same |
| GET `/api/v1/menu` without authorization | 401 JSON, `strict-origin-when-cross-origin` | Same |
| GET `/api/v1/public/restaurants/demo/menu` | 404 JSON for the absent demo tenant, `no-referrer` | Same |
| GET `/api/v1/public/qr/validate` and `/API/v1/Public/QR/Validate` without a credential | 401 JSON `INVALID_QR_CODE`, `no-store`, `no-referrer` | Same |
| GET `/templates/customer/index.html` and `/customer/../templates/customer/index.html` | 404 JSON | 404 JSON |
| OPTIONS `/api/v1/public/restaurants/demo/orders` | 204, one `no-referrer` header, allowlisted origin echoed, and all requested content-type, QR, session, order-recovery, and idempotency headers allowed | Same |

The plain HTTP proxy on port `18081` served the upgrade document for `/MENU/demo?qr=route-test-placeholder` and `/CUSTOMER//index.html?token=route-test-placeholder`. Both returned 200, one `no-store` header, one `no-referrer` header, and no `Location` header or echoed fixture value. Four JavaScript bootstrap checks exercised a mixed-case menu path, a repeated-slash fragment link, a legacy QR query link, and the legacy customer `token` alias. The bootstrap scrubbed credentials from the resulting URL in each credential-bearing case.

## Verification scope

- The Docker backend build passed **60/60 C++ tests** in 12.10 seconds. The built proxy passed `nginx -t`. The HTTP suite passed **54/54 checks**, including direct HTTP, local TLS, and the plain HTTP bridge. All **4/4 bootstrap JavaScript checks** passed.
- The running backend image contained the template outside the document root. Across the HTTP runs, Nginx recorded 32 fixed-label customer landing log lines without the fixture credential. The three task-specific containers were stopped after verification.
- The HTTP checks used an isolated MySQL instance and the production Nginx configuration on loopback. Existing database records were untouched. The browser bootstrap ran in a JavaScript test harness. This run did not perform a full browser checkout or exercise deployed production infrastructure.
- Previously printed links with credentials in the query still transmit that query on the initial request. The bridge and bootstrap protect subsequent navigation. Existing upstream copies of the original request remain outside their control.
