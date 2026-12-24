# Functional Test Report — RestroCloud Multi-Restaurant SaaS

**Date:** 2026-12-19  
**Target Environment:** `http://localhost:8080/` (`restaurant_saas_backend` C++20/Drogon + `restaurant_saas_mysql` MySQL 8.0 on Docker/Windows)  
**Browser Verification:** Chrome DevTools MCP (`1280×800` desktop + `390×844` mobile emulation)  
**Test Scope:** Functional, Database, API/Network, Concurrency, Security, and Responsive UI QA across Phases 1–13 (zero source-code modifications; zero deletion of existing database records).

> **Production-Readiness Verdict:** **`DEVELOPMENT READY`** *(Phase 4 Final Verification complete — see [FINAL_QA_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/FINAL_QA_REPORT.md) & [BUG_FIX_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/BUG_FIX_REPORT.md))* — `OWN-01`, `OWN-02`, `DB-03`, `SEC-02`, `UI-03`, `WAIT-03`, `POS-03`, and `UI-04` passed Phase 4 verification, while Phase 4 exposed intermittent `500` failures under `TransactionScope::commit()` (`use_count() > 1` on `POS-01`/`OS-01`) + InnoDB `1213` deadlock (`OS-01`), authenticated `/owner/` (`702px`) & `/inventory/` (`502px`) mobile overflow (`UI-02`), and Drogon `1062` SQL hash logging (`SEC-03`).


## Task 6A.2.1 currency and signing secret results

After the restaurant changed from INR to USD, existing invoices, payments and refunds retained INR, and new invoices used USD. The API returned `null` for unknown historical currency and rejected cross-tenant requests. Synthetic provider evidence in the current profile currency was rejected for an INR invoice. Production-mode fixtures rejected seven invalid credentials and allowed CASH with ONLINE disabled. The clean Docker build passed 62 C++ tests, and local HTTP regressions passed 26 currency and configuration checks plus 87 grouped settlement checks. [Currency and signing secret fix report](BILLING_CURRENCY_AND_SECRET_SECURITY_FIX_REPORT.md)

## Task 6A.2 billing settlement follow-up

The live MySQL regression passed 87 grouped HTTP checks, and the Docker build passed 61 C++ tests. Each of eight rounds per race category preserved one order-level settlement across CASH and ONLINE verification, webhook capture, competing ONLINE attempts, and refunds. The completed fixture had zero duplicate settlements or paid invoices, zero orphan or total mismatches, and zero payments in the second tenant. Provider events were simulated. [Billing settlement fix report](BILLING_SETTLEMENT_FIX_REPORT.md)

## Task 6A.1.5 tracking expiration results — 2026-12-22

Chrome confirmed that an automatic `401 SESSION_EXPIRED` clears the order snapshot and credentials, displays the expiration notice, and stops polling. Temporary failures preserved tracking. The 24-hour and 72-hour rules, same-tab rescanning, stale-response rejection, and checkout recovery passed against the local TLS proxy. The Docker suite passed all 60 C++ tests. [Tracking expiration UI fix report](TRACKING_EXPIRATION_UI_FIX_REPORT.md)

## Task 6A.1.4 customer route results — 2026-12-22

All 54 local HTTP checks passed. The eight required landing paths returned the customer HTML with one `Cache-Control: no-store` and one `Referrer-Policy: no-referrer` directly and through Nginx TLS. The regression also covered normalized aliases, HEAD, customer assets, JSON APIs, CORS, and the HTTP upgrade bridge. All 60 C++ tests and four JavaScript bootstrap checks passed. [Customer route security fix report](CUSTOMER_ROUTE_SECURITY_FIX_REPORT.md)

## UI-02 responsive retest

Headless Chrome submitted each portal's sign-in form against local API fixtures and rendered populated workspaces. The fixtures included long workspace and account names, a workspace switcher, and an owner QR preview. The live backend was unavailable during this run.

| Viewport | Owner page overflow | Inventory page overflow |
|---|---:|---:|
| 360 × 800 | 0 px | 0 px |
| 390 × 844 | 0 px | 0 px |
| 768 × 1024 | 0 px | 0 px |
| 1280 × 800 | 0 px | 0 px |

The original styles reproduced horizontal overflow at both mobile widths. With the updated styles, wide tables scrolled within their wrappers at all four sizes.

## Task 6A.1.3 session lifetime results — 2026-12-21

- **Lifetime and API regression passed.** The clock-controlled tests covered the exact deadlines. Live MySQL checks verified pre-expiry tracking and replay, rejected expired placement and recovery, and preserved fresh-session ordering and tenant isolation. Five concurrent submissions created one order.
- **Proxy and browser regression passed.** The production Nginx configuration ran on a local TLS proxy and logged fixed labels without credential data. Browser checks covered legacy HTTP-to-HTTPS, fragment QR links, Reload, Back, and Forward. The clean Docker build passed all 60 C++ tests. [Session lifetime security fix report](SESSION_LIFETIME_SECURITY_FIX_REPORT.md)

## Task 6A.1.2 tracking credential results — 2026-12-21

- **Browser and API passed.** Chrome verified query-free QR validation and tracking requests, the correct credential headers, no Referer value, and `no-store`. Existing printed links and fragment links loaded successfully.
- **Local production-config proxy passed.** TLS regression verified legacy query rejection, recovered-token tracking, cross-tenant denial, and no raw credentials or query strings in sanitized access logs. Active-order tracking survived closure and expired at the documented boundaries. The Docker build passed **57/57** C++ tests. [Tracking Credential Security Fix Report](TRACKING_CREDENTIAL_SECURITY_FIX_REPORT.md)

## Task 6A.1 public-order replay results — 2026-12-21

- **Authorized replay and lost-response recovery passed.** The same authorized session received the original order. A QR-only checkout recovered its tracking token using the private proof, and the existing tracking API accepted it.
- **Isolation and conflicts passed.** Changed customer data, a different valid session, and a different valid QR table returned HTTP 409. Invalid credentials and cross-tenant requests disclosed no order. Inactive-table replays matched new-order errors.
- **Concurrency and persistence passed.** Five requests produced one order and four replays. The MySQL check found no orphan or tenant mismatches. All 57 C++ tests passed. [Task 6A.1 public-order replay report](PUBLIC_ORDER_REPLAY_SECURITY_FIX_REPORT.md)

## Task 6A regression results — 2026-12-21

| Test | Task 6A result |
|---|---|
| POS-01 | PASS. Ten CASH payment races each returned one HTTP 201 and one HTTP 409 duplicate rejection. The invoice was immediately readable as `PAID` in all ten rounds. |
| OS-01 | PASS. Ten five-request rounds each returned HTTP 201 for one order ID, including four replay responses. MySQL confirmed one order and one dining session per key. |
| C++ and database | 56/56 C++ tests passed. MySQL found no duplicate payments or invoices for the test orders, no orphan or cross-tenant links in the integrity queries, and no deadlocks or timeouts during the retest. |

The detailed Phase 4 results below show the original failures. [Task 6A transaction and concurrency report](TRANSACTION_CONCURRENCY_FIX_REPORT.md)

---

## Executive Summary Metrics

| Metric | Value |
|---|---|
| **Total Test Cases** | **59** |
| **Passed (`PASS`)** | **51** |
| **Failed (`FAIL`)** | **3** |
| **Blocked (`BLOCKED`)** | **1** |
| **Not Implemented (`NOT IMPLEMENTED`)** | **3** |
| **Not Tested (`NOT TESTED`)** | **1** |
| **Overall Pass Percentage (All 59 Cases)** | **86.4%** (`51 / 59`) |
| **Executed Applicable Pass Rate (`51 / 54`)** | **94.4%** |

*(Phase 4 clean `--no-cache` C++ test suite reference: `ctest` **`51 / 51`** passed in `1.39 sec`, `11 / 11` JS scripts passed `node --check`.)*

---

## Complete Functional Test Matrix (Phases 1–13)

| Test ID | Module | Test Scenario | Expected Result | Actual Result | Status |
|---|---|---|---|---|---|
| ENV-01 | Environment | Docker containers running and healthy | MySQL 8 and backend containers `healthy` | `restaurant_saas_backend` and `restaurant_saas_mysql` both `Up (healthy)` | PASS |
| ENV-02 | Environment | Backend health and DB connectivity (`GET /api/v1/health`) | HTTP `200`, `database: connected`, schema seeded | HTTP `200`, `status: ok`, `database: connected`, `39` tables in `restaurant_saas` | PASS |
| ENV-03 | Environment | Portal routes & Chrome DevTools MCP access | All UI routes load and MCP connected | `http://localhost:8080/` (`200`), Chrome DevTools MCP active | PASS |
| AUTH-01 | Auth | Registration with empty fields | HTTP `400` validation error | HTTP `400` validation error | PASS |
| AUTH-02 | Auth | Registration with invalid email | HTTP `400` validation error | HTTP `400` validation error | PASS |
| AUTH-03 | Auth | Registration with weak password (`"123"`) | HTTP `400` password policy error | HTTP `400` password policy error | PASS |
| AUTH-04 | Auth | Owner registration & atomic FREE workspace creation (API + UI) | HTTP `201`, workspace + `FREE` plan created, UI success notice | API HTTP `201` (`plan=FREE`); `/` UI displayed Free plan success notice | PASS |
| AUTH-05 | Auth | Duplicate email registration (API + UI) | HTTP `409 Conflict` + UI error alert | API HTTP `409`; `/` UI displayed `"An account with this email already exists"` | PASS |
| AUTH-06 | Auth | Login before email verification | HTTP `403 EMAIL_NOT_VERIFIED` | HTTP `403` | PASS |
| AUTH-07 | Auth | Email verification with invalid token | HTTP `400`/`404` rejected | HTTP `400` | PASS |
| AUTH-08 | Auth | Login with empty credentials (API + UI) | Client validation block + API rejects unauthenticated call | API HTTP `401 (INVALID_CREDENTIALS)`; UI HTML5 `required` blocked submit (`0` requests) | PASS |
| AUTH-09 | Auth | Login with invalid email format (API + UI) | Client email check + API rejects invalid login | API HTTP `401 (INVALID_CREDENTIALS)`; UI HTML5 `type="email"` blocked submit | PASS |
| AUTH-10 | Auth | Login with wrong password (API + UI) | HTTP `401 Unauthorized` + UI alert | API HTTP `401`; `/` UI displayed `"Invalid email or password"` | PASS |
| AUTH-11 | Auth | Valid owner login returns JWT + refresh token + UI memberships | HTTP `200` with tokens; UI lists restaurant & role | HTTP `200` (`accessToken` + `refreshToken`); `/` UI rendered active membership launcher | PASS |
| AUTH-12 | Auth | Session `GET /api/v1/auth/me` without credential leak | HTTP `200`, no `password_hash` or Argon2 hash exposed | HTTP `200`, `leak=False` | PASS |
| AUTH-13 | Auth | Refresh token rotation & replay block | New token returns `200`; old token replay returns `401` | Rotate HTTP `200`; replay HTTP `401` | PASS |
| AUTH-14 | Auth | Logout revokes refresh token & UI clears session | Logout `200`, post-logout refresh `401`; UI returns to Sign In | Logout HTTP `200`, post-logout refresh HTTP `401`; `/owner/` Sign Out cleared session | PASS |
| AUTH-15 | Auth/Sec | Per-IP sliding-window rate limiter on `/auth/login` | Exceeding 20/min triggers HTTP `429 RATE_LIMITED` | HTTP `429` triggered reliably under burst | PASS |
| AUTHZ-01 | AuthZ | RBAC cross-role isolation (`Waiter`, `Cashier`, `Chef`, `Owner` vs protected/admin APIs) | HTTP `403` on all unauthorized role probes | `Waiter->Admin=403`, `Waiter->Bill=403`, `Waiter->Inv=403`, `Cashier->KDS=403`, `Chef->Bill=403` | PASS |
| AUTHZ-02 | Tenant | Cross-tenant `X-Restaurant-Id` header & URL tampering blocked | HTTP `403` on cross-tenant access attempts | Header tampering `403`, URL `/restaurants/{otherId}` `403` | PASS |
| AUTHZ-03 | Super Admin | Authenticated Super Admin platform controls (`/admin/overview`, tenant suspension, plan CRUD) | Admin login loads platform telemetry & tenant management | Blocked: `platform_roles` has `0` seeded `SUPER_ADMIN` rows (only unauthorized `403` verified) | BLOCKED |
| AUTHZ-04 | Auth | Password reset email delivery (`forgot-password` / `reset-password` via SMTP/API provider) | Live password-reset email & token flow | Not tested end-to-end (`EMAIL_PROVIDER_API_KEY` empty in dev container) | NOT TESTED |
| OWN-01 | Owner | Update & persist restaurant profile (`PATCH /restaurants/current` immediate API read) | Immediate `GET /restaurants/current` returns updated name | Fixed (`TransactionScope`): Phase 4 verified `5 / 5` repeated `PATCH` → `0ms` `GET` updates match | PASS |
| OWN-02 | Owner | Update & persist restaurant settings (`PUT /restaurants/current/settings` immediate API read) | Immediate `GET /restaurants/current/settings` includes updated setting | Fixed (`TransactionScope`): Phase 4 verified `5 / 5` repeated `PUT` → `0ms` `GET` settings + Unicode footer match | PASS |
| OWN-03 | Owner UI | Owner `/owner/` reload persistence, profile update reload, settings, menu, tables & QR UI | Reload keeps session; updates/items/tables/QR persist | Session, updated name (`"UI QA Bistro Edited"`), `receipt_footer`, `Beverages`, `Cold Coffee`, `UI-T2`, and QR all persisted | PASS |
| OWN-04 | Owner | Create/invite staff, role assignment & FREE plan 5-seat cap | Staff created, invite `201`, 6th member blocked `403` | Created 3 roles + 1 invite (`5/5` used), 6th blocked (`403`) | PASS |
| OWN-05 | Owner/Sub | Subscription `/subscriptions/` UI & `/subscriptions/usage` quotas | Displays `FREE` plan and `5 / 5` employees used | `FREE` (`ACTIVE`), `Employees: 5 / 5`, `Tables: 2 / 10`, `Menu Items: 2 / 50`, entitlements & history rendered | PASS |
| OWN-06 | Owner/Menu | Menu Builder CRUD (category, item, variant, add-on link) | All endpoints return `200`/`201` and list in UI | API (`201`/`200`) and `/owner/` UI rendered categories, items, variants, and add-ons | PASS |
| OWN-07 | Owner/Tables | Dining table creation & QR code generation | Table `201`, QR token generated & active | API (`201`/`200`) and `/owner/` UI updated row to `QR Active` | PASS |
| OWN-08 | Reports | Reports `/reports/` UI & `/reports/overview` BI metrics | Shows accurate gross revenue, top items, categories, payments & inventory usage | `/reports/` displayed `Gross Revenue: INR 399.00`, `UI Paneer Roll (2 units)`, `CASH`, `Cancelled: 1`, `Base Flour` & `Tomato Sauce` | PASS |
| KDS-01 | Kitchen | Chef login, `/ws/kitchen` connection, incoming ticket & `ACCEPT` -> `PREPARING` -> `READY` | Live ticket appears in KDS and transitions cleanly | `WebSocket: Connected`; ticket `#13` transitioned `PLACED -> ACCEPTED -> PREPARING -> READY` (`200`) | PASS |
| KDS-02 | Kitchen | Multi-order handling & WebSocket sync to Waiter (`/ws/waiter`) & Customer | Multiple tickets tracked; `ORDER_READY` pushed in real time | `T1` & `T2` created, `/ws/kitchen` & `/ws/waiter` received live pushes (`ORDER_READY=True`) | PASS |
| WAIT-01 | Waiter | Waiter login, `/ws/waiter`, `Ready for Pickup`, table status change, `Serve`, backward guard | Status transitions `200`, `READY -> SERVED`, table updates, backward jump `400` | `UI-T2` toggled `AVAILABLE <-> OCCUPIED`, order `#13` marked `SERVED`, `PLACED` jump rejected (`400`) | PASS |
| WAIT-02 | Waiter/API | Staff POS order creation (`POST /api/v1/orders` `WAITER_POS`) & invalid jump `PLACED->COMPLETED` | Order created `201`; invalid jump rejected `400`/`409` | `PosOrd=201`, `PLACED->COMPLETED` rejected (`400`) | PASS |
| WAIT-03 | Waiter UI | `Orders Tracker` displays accurate item count per order | Order items count/quantity renders accurately (`0` only when empty) | Fixed in Phase 3 Task 4 (`WAITER_CASHIER_FIX_REPORT.md`): batch-hydrated `order_items` in `MySqlOrderRepository::listOrders`, shows `1`, `2 (1 item)`, `5 (2 items)` & persists on reload | PASS |
| WAIT-04 | Waiter UI | In-UI Waiter POS order creator (create order, add/edit/remove items directly on `/waiter/`) | Interactive order composer form on `/waiter/` | Feature absent in `/waiter/` UI (only Ready Pickup, Tables, and Tracker exist) | NOT IMPLEMENTED |
| POS-01 | Cashier | Pending bills, invoice with discount + GST tax, `CASH` payment, dup-pay block, receipt & reload | Exact math, `SUCCEEDED`, dup `409`, persists after reload | Intermittent `500` in Phase 4 (`task-3642`: `createPayment` hit `TransactionScope` `retained external reference at commit`; subsequent attempt succeeded `201`) | FAIL |
| POS-02 | Cashier | Refund settled payment (`POST /api/v1/payments/:id/refund`) | HTTP `200` and status transitions to `REFUNDED` | HTTP `200`, `status=REFUNDED` | PASS |
| POS-03 | Cashier UI | Pre-invoice select lookup, receipt footer display & reload badge state | Zero `404` on un-invoiced select, renders `receipt_footer`, preserves sidebar badge & clears on expiry | Fixed in Phase 3 Task 4 (`WAITER_CASHIER_FIX_REPORT.md`): `hasInvoice` skips un-invoiced GET (`0` `404`s), safe `.receipt-footer`, `/auth/me` badge persistence & expiry reset | PASS |
| POS-04 | Cashier | Live external online payment gateway (`ONLINE` Razorpay/Stripe checkout) | Real gateway payment settlement | Deferred gateway integration (`ONLINE` remains gateway-pending; only `CASH` tested per QA scope) | NOT IMPLEMENTED |
| INV-01 | Inventory | Add ingredient, low-stock filter, stock-in, stock-out, negative guard (`-999`), ledger | All succeed cleanly; negative stock blocked (`409`); ledger updated | `Tomato Sauce` created, low-stock filtered, `+5.000`/`-1.000` OK, `-999.000` blocked (`409`), ledger showed all txns | PASS |
| INV-02 | Inventory | Suppliers, PO create/receive, recipe deduction (`ACCEPTED`) & `ACCEPTED->CANCELLED` restore | Stock deducts on accept and restores cleanly on eligible cancellation | PO received (`+1.000`); `10.000 -> 8.000` on UI order (`2x1.000`), `10.000 -> 9.000 -> 10.000` on `ACCEPTED -> CANCELLED` | PASS |
| INV-03 | Inventory/API | Update existing ingredient metadata (`PATCH /api/v1/inventory/ingredients/:id`) | HTTP `200` with updated ingredient name/threshold | HTTP `200` updated `"Ops Cheese"` -> `"Ops Mozzarella"` | PASS |
| INV-04 | Inventory UI | Edit/update existing ingredient form in `/inventory/` UI | Edit modal/form to rename or edit threshold in `/inventory/` | Only Create Ingredient and Adjust Stock forms exist in `/inventory/` UI | NOT IMPLEMENTED |
| CUST-01 | Customer | Invalid slug & invalid QR token rejection in `/customer/` UI + API | Visible error toast + HTTP `404` | Invalid slug -> `"Restaurant not found"` (`404`); invalid QR -> `"Invalid or expired QR code"` (`404`) | PASS |
| CUST-02 | Customer | Valid QR menu load, dietary/modal customization, cart add/qty `+`/`-`/remove & place order | Cart recalculates cleanly, `Remove` empties cart, order `201` | Modal qty controls, `Remove`, and `Place Dine-In Order` (`201`, `Subtotal 400 + Tax 20 = 420.00`) all passed | PASS |
| CUST-03 | Customer | Server pricing, `sessionToken`-protected tracking & live kitchen status sync | `noTok=401`, `withTok=200`, syncs `PLACED -> READY` | Verified `noTok=401`, `withTok=200`, synced `Status=READY` | PASS |
| DB-01 | Database | Schema integrity (`PK`, `FK`, `UNIQUE`, `CHECK`) & transactional `ROLLBACK` | Constraints enforced & rolled-back write leaves `0` rows | `PK=39`, `FK=51`, `UQ=39`, `CHECK=10`, `RollbackRowCount=0` | PASS |
| DB-02 | Database | `NOT NULL` rejection & duplicate table `UNIQUE` constraint | MySQL error `1048` on NULL; HTTP `409` on duplicate table | `NullErr=True`, `DupTbl=409` | PASS |
| DB-03 | Database | Immediate login right after `POST /api/v1/employees` (`EMP-RACE-01`) | Immediate `POST /auth/login` succeeds (`200`) | Fixed (`TransactionScope`): Phase 4 verified `4 / 4` immediate logins (`CHEF`, `WAITER`, `CASHIER`, `INVENTORY_MANAGER` all `200`) | PASS |
| NET-01 | Network | CORS origin allowlist (`Vary: Origin`) & baseline security headers | Evil origin denied (`no ACAO`), trusted allowed, `nosniff` present | Evil `OPTIONS` `403`, trusted `http://localhost:5173` `204`, `X-Content-Type-Options: nosniff` | PASS |
| NET-02 | Network | Authenticated `/ws/kitchen` & `/ws/waiter` upgrades over TCP | Authenticated clients receive live frames; unauth rejected | Phase 4 confirmed live `WebSocket: Connected` on both `/kitchen/` & `/waiter/` | PASS |
| OS-01 | OS/Concurrency | 5 parallel duplicate idempotent QR order submissions | Single `orderId` created, zero HTTP `500` errors | Passed 1/3 runs (`orderId=22`); failed 2/3 runs with HTTP `500` (MySQL `1213` deadlock + `TransactionScope` external-ref error) | FAIL |
| SEC-01 | Security | Reject `alg:none` JWT, tampered JWT, SQLi login & verify log hygiene | All rejected (`401`); no secrets/tokens in backend logs | `AlgNone=401`, `Tamper=401`, `SQLi=401`, `SecretLeak=False` | PASS |
| SEC-02 | Security | Reject `<script>alert(1)</script>`, HTML tags & script payloads in menu APIs (`MenuValidator`) | HTTP `400` validation rejection + safe escaped UI rendering | Fixed in Phase 3 Task 2 (`SECURITY_FIX_REPORT.md`): `19 / 19` unsafe/control payloads rejected `400` (`0` DB rows); `9 / 9` Unicode/punctuation names accepted `201`; `0` Chrome XSS execution | PASS |
| UI-01 | Responsive | Desktop `1280×800` across `/`, `/admin/`, `/kitchen/`, `/owner/`, `/waiter/`, `/cashier/`, `/inventory/`, `/reports/`, `/subscriptions/`, `/customer/` | Zero horizontal overflow, `/favicon.ico` `200`, zero JS errors | All 10 routes passed `scrollWidth <= innerWidth`, `/favicon.ico` `200`, `0` runtime errors | PASS |
| UI-02 | Responsive | Mobile `390×844` & `360×800` on `/`, `/admin/`, `/kitchen/`, `/owner/`, `/cashier/`, `/inventory/` | Zero horizontal overflow (`scrollWidth <= clientWidth`) | `/`, `/admin/`, `/kitchen/`, `/cashier/` passed `0` overflow across all 4 viewports; authenticated `/owner/` (`702px`) & `/inventory/` (`502px`) overflowed at `390×844` | FAIL |
| UI-03 | Responsive | Mobile `390×844` & `360×800` on active authenticated `/reports/` & `/subscriptions/` | Zero horizontal overflow (`scrollWidth <= clientWidth`), tables contained | Fixed in Phase 3 Task 3 (`RESPONSIVE_FIX_REPORT.md`): `390/390` & `360/360` on both routes, controlled `.table-wrap` scrolling, `0` console errors | PASS |
| UI-04 | Responsive | Mobile `390×844` `evaluate_script` overflow check on `/waiter/` | Verify `scrollWidth <= 390` on mobile viewport | Fixed & verified in Phase 3 Task 4 (`waiter/styles.css`): `scrollWidth=390`, `clientWidth=390`, `body.scrollWidth=390`, controlled `.table-wrap` scroll | PASS |

---

## Detailed Defect Reports (All `FAIL` Test Cases)

### 1. `OWN-01` — Stale Profile Returned on Immediate Read-After-Write *(RESOLVED — Task 1; Re-verified Phase 4 `5/5`)*
### 2. `OWN-02` — Stale Settings Returned on Immediate Read-After-Write *(RESOLVED — Task 1; Re-verified Phase 4 `5/5`)*
### 3. `DB-03` (`EMP-RACE-01`) — Immediate Login After Employee Creation *(RESOLVED — Task 1; Re-verified Phase 4 `4/4`)*
- *(See [BUG_FIX_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/BUG_FIX_REPORT.md) and [FINAL_QA_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/FINAL_QA_REPORT.md) for remaining Phase 4 failures `POS-01`/`OS-01` concurrency & `TransactionScope` ref-count `500`s, `UI-02` authenticated `/owner/` & `/inventory/` mobile overflow, and `SEC-03` SQL error log hash exposure.)*

### 4. `SEC-02` — Menu Category Endpoint Accepts `<script>` HTML Payload *(RESOLVED — Phase 3 Task 2)*
- **Test ID:** `SEC-02`
- **Module:** Security / Menu Input Validation (`MenuValidator`)
- **Resolution Summary:** Fixed in [src/validators/MenuValidator.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/validators/MenuValidator.cpp) (`containsUnsafeMarkupOrScript`, `hasMeaningfulText`, Unicode C1/Bidi rejection) and verified via `50 / 50` `ctest` tests, live `POST`/`PATCH`/`GET` API + MySQL persistence checks (`19 / 19` unsafe payloads -> `400`, `0` unsafe DB rows; `9 / 9` Unicode/punctuation categories -> `201`), and Chrome DevTools MCP (`0` alert dialogs, `0` script execution, escaped `&amp;` UI rendering). See [SECURITY_FIX_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/SECURITY_FIX_REPORT.md).

### 5. `WAIT-03` — Waiter Dashboard Displays `Items: 0` in Orders Tracker *(RESOLVED — Phase 3 Task 4)*
- **Test ID:** `WAIT-03`
- **Module:** Waiter Frontend (`/waiter/`) & Order Repository
- **Resolution Summary:** Added batch hydration of `order_items` and `order_item_addons` in `MySqlOrderRepository::listOrders()` ([src/repositories/OrderRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/OrderRepository.cpp)) and defensive quantity/line-item formatting `formatOrderItemsCount()` in [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js). Verified with `51 / 51` `ctest` tests, live API hydration, edge-case harness, and Chrome DevTools MCP (`1`, `2 (1 item)`, `5 (2 items)` persisted across reloads). See [WAITER_CASHIER_FIX_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/WAITER_CASHIER_FIX_REPORT.md).

### 6. `POS-03` — Cashier UI Pre-Invoice `404`, Missing Receipt Footer & Reload Sidebar Label Reset *(RESOLVED — Phase 3 Task 4)*
- **Test ID:** `POS-03`
- **Module:** Cashier Frontend (`/cashier/`) & Billing Repository/DTO
- **Resolution Summary:** Added `hasInvoice` to `OrderRecord` / `orderToJson()` ([src/repositories/OrderRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/OrderRepository.cpp), [src/dto/JsonSerializers.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/dto/JsonSerializers.cpp)), added `receiptFooter` (`restaurant_settings.setting_key = 'receipt_footer'`) to `fetchInvoiceHydrated()` / `invoiceToJson()` ([src/repositories/BillingRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/BillingRepository.cpp)), updated [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js) to skip `GET .../invoice` when `hasInvoice === false`, safely render `.receipt-footer` via `.textContent`, restore `#restaurantBadge` via `/auth/me`, and reset cleanly on expired tokens or logout. Verified in Chrome DevTools MCP with `0` `404`s and `0` console errors. See [WAITER_CASHIER_FIX_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/WAITER_CASHIER_FIX_REPORT.md).

### 7. `UI-03` — Mobile Horizontal Overflow (`390×844`) on Active `/reports/` and `/subscriptions/` *(RESOLVED — Phase 3 Task 3)*
- **Test ID:** `UI-03`
- **Module:** Responsive UI (`/reports/`, `/subscriptions/`)
- **Resolution Summary:** Fixed in [frontend/reports/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/reports/styles.css) and [frontend/subscriptions/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/subscriptions/styles.css) using `minmax(0, 1fr)` grid tracks, `min-width: 0` on ancestor containers, controlled `.table-wrap` horizontal scrolling, and mobile card/control breakpoints (`<= 960px`, `<= 640px`). Verified via Chrome DevTools MCP across `1280×800`, `768×1024`, `390×844` (`scrollWidth === 390`), and `360×800` (`scrollWidth === 360`) with `0` console errors and `0` failed requests. See [RESPONSIVE_FIX_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/RESPONSIVE_FIX_REPORT.md).

---

## Summary of Issues, Gaps & Risk Areas

### Critical Security Issues
- **None found (`0` Critical, `SEC-02` Resolved).** JWT validation (`alg:none`/tampered), Argon2id password hashing, cross-tenant `X-Restaurant-Id` + URL isolation, `SUPER_ADMIN` separation (`403`), rate limiting (`429`), CORS origin enforcement, SQL injection resistance (`400`/`401`), log secret hygiene, and menu HTML/script input validation (`SEC-02`) all passed.

### Database Issues
- **Async Transaction `COMMIT` Race (`OWN-01`, `OWN-02`, `DB-03` — High):** While schema constraints (`39 PK`, `51 FK`, `39 UNIQUE`, `10 CHECK`), `ROLLBACK`, `NOT NULL`, and `idempotency_keys` concurrency are solid, `RestaurantRepository`, `EmployeeRepository`, and 7 sibling repositories do not call `tx->execSqlSync("COMMIT")` before returning. Immediate cross-connection reads can observe stale data or fail login (`401`).

### Backend Issues
- No crashes, deadlocks, or HTTP `500` errors occurred in any test or under 5-way concurrent duplicate order stress. (`MySqlOrderRepository::listOrders` item/addon hydration fixed in Phase 3 Task 4.)

### Frontend Issues
- **`WAIT-03` (`Orders Tracker` `Items: 0`), `POS-03` (Cashier `404` / receipt footer / reload badge), `UI-03`, and `UI-04` (`/waiter/` & `/cashier/` mobile `390×844`):** **RESOLVED** in Phase 3 Tasks 3 & 4.
- **DevTools `[issue]` notices** reported missing `name`/`id` attributes on dynamic/unlabeled sub-controls (`30` on `/owner/`, `8` on `/waiter/` initially, `1` observed on `/waiter/`).

### Not Implemented Features
1. **Waiter In-UI Order Composer (`WAIT-POS-UI`):** `/waiter/` UI lacks interactive order creation / item add-edit-remove controls (supported only via backend `POST /api/v1/orders` and customer `/customer/` UI).
2. **Inventory UI Edit Ingredient Form (`INV-EDIT-UI`):** `/inventory/` UI lacks an edit form/button for existing ingredients (supported via backend `PATCH /api/v1/inventory/ingredients/:id`).
3. **Live External Online Payment Gateway (`POS-04`):** External gateway capture (e.g., Razorpay) is intentionally deferred (`docs/FUTURE_IMPLEMENTATION.md`); local `CASH` settlement + webhook HMAC verification + refund are implemented.

### Blocked / Not Tested Items
1. **`AUTHZ-03` (`BLOCKED`):** Authenticated Super Admin dashboard UI/API checks require a provisioned `SUPER_ADMIN` user (`platform_roles` count = `0` by design).
2. **`AUTHZ-04` (`NOT TESTED`):** End-to-end SMTP/API password-reset email delivery (`EMAIL_PROVIDER_API_KEY` not configured in dev stack).

---

## Chrome DevTools MCP Evidence Index (Screenshots & Recordings)

- **Owner Console (`/owner/`):** [steps/416/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/416/media_0.png)
- **Customer QR Menu & Order Tracker (`/customer/`):** [steps/476/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/476/media_0.png)
- **Kitchen Display System (`/kitchen/`):** [steps/505/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/505/media_0.png)
- **Waiter Floor Console (`/waiter/`):** [steps/537/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/537/media_0.png)
- **Cashier POS & Receipt (`/cashier/`):** [steps/568/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/568/media_0.png)
- **Inventory Control (`/inventory/`):** [steps/622/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/622/media_0.png)
- **Reports BI (`/reports/`):** [steps/637/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/637/media_0.png)
- **Subscriptions (`/subscriptions/`):** [steps/658/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/658/media_0.png)
- **Mobile Overflow Reproduction (`/reports/` `390×844`):** [steps/679/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/679/media_0.png)
- **Mobile Pass Sample (`/inventory/` `390×844`):** [steps/714/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/714/media_0.png)
- **Session Video Recording:** [recording_4.mp4](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/recording_4.mp4)

---

## Recommended Next Development Phase (Pre-Staging Stabilization)

1. **Fix `TransactionScope::commit()` External-Ref Abort & `placePublicOrder` Deadlock (`POS-01` / `OS-01` — High):** Remove/relax the strict `tx_.use_count() > 1` abort in `Database.cpp` and fix gap-lock / lock ordering + `1213` retry in `PublicOrderRepository.cpp`.
2. **Fix Authenticated Mobile Overflow on `/owner/` & `/inventory/` (`UI-02` — Medium):** Apply `minmax(0, 1fr)` / `min-width: 0` / `.table-wrap` containment in `frontend/owner/styles.css` & `frontend/inventory/styles.css` and complete `/inventory/` `360×800` verification.
3. **Eliminate `$argon2id$` Hash Appearance in `1062` SQL Error Logs (`SEC-03` — Low/Medium):** Pre-check email existence inside `AuthRepository` registration transaction before `INSERT INTO users`.
4. **Provision External Integrations:** Seed `SUPER_ADMIN` onboarding for `/admin/` QA (`AUTHZ-03`), configure `EMAIL_PROVIDER_API_KEY` (`AUTHZ-04`), and wire live payment gateway (`POS-04`) when ready.
