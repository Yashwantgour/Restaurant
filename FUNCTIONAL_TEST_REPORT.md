# Functional Test Report — RestroCloud Multi-Restaurant SaaS

**Date:** 2026-12-19  
**Target Environment:** `http://localhost:8080/` (`restaurant_saas_backend` C++20/Drogon + `restaurant_saas_mysql` MySQL 8.0 on Docker/Windows)  
**Browser Verification:** Chrome DevTools MCP (`1280×800` desktop + `390×844` mobile emulation)  
**Test Scope:** Functional, Database, API/Network, Concurrency, Security, and Responsive UI QA across Phases 1–13 (zero source-code modifications; zero deletion of existing database records).

> **Production-Readiness Verdict:** **Not ready for production deployment as-is** due to confirmed **High-severity** asynchronous transaction commit race conditions (`OWN-01`, `OWN-02`, `DB-03`) causing stale read-after-write behavior and immediate post-creation employee login `401` failures, plus **Medium-severity** backend HTML-tag acceptance on menu names (`SEC-02`) and active-table mobile overflow (`UI-03`).

---

## Executive Summary Metrics

| Metric | Value |
|---|---|
| **Total Test Cases** | **59** |
| **Passed (`PASS`)** | **46** |
| **Failed (`FAIL`)** | **7** |
| **Blocked (`BLOCKED`)** | **2** |
| **Not Implemented (`NOT IMPLEMENTED`)** | **3** |
| **Not Tested (`NOT TESTED`)** | **1** |
| **Overall Pass Percentage (All 59 Cases)** | **78.0%** (`46 / 59`) |
| **Executed Applicable Pass Rate (`46 / 53`)** | **86.8%** |

*(Baseline C++ test suite reference: `ctest` `50 / 50` unit, security, and concurrency tests passed prior to this live functional QA phase.)*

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
| OWN-01 | Owner | Update & persist restaurant profile (`PATCH /restaurants/current` immediate API read) | Immediate `GET /restaurants/current` returns updated name | `PATCH` returned `200`, immediate `GET` returned stale name (`QA Bistro A ...`); `500ms` later updated name appeared | FAIL |
| OWN-02 | Owner | Update & persist restaurant settings (`PUT /restaurants/current/settings` immediate API read) | Immediate `GET /restaurants/current/settings` includes updated setting | `PUT` returned `200`, immediate `GET` omitted `GST` (`ImmediateHasGST=False`); `500ms` later `DelayedHasGST=True` | FAIL |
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
| WAIT-03 | Waiter UI | `Orders Tracker` displays accurate item count per order | Order `ORD-1797671366953-89E863` (2 items) shows `2` (non-zero) | `Orders Tracker` row displayed `Items: 0` | FAIL |
| WAIT-04 | Waiter UI | In-UI Waiter POS order creator (create order, add/edit/remove items directly on `/waiter/`) | Interactive order composer form on `/waiter/` | Feature absent in `/waiter/` UI (only Ready Pickup, Tables, and Tracker exist) | NOT IMPLEMENTED |
| POS-01 | Cashier | Pending bills, invoice with discount + GST tax, `CASH` payment, dup-pay block, receipt & reload | Exact math (`400 - 20 + 19 = 399.00`), `SUCCEEDED`, dup `409`, persists after reload | UI invoice `INR 399.00`, `Payment #3 SUCCEEDED`, dup `409`, persisted after reload | PASS |
| POS-02 | Cashier | Refund settled payment (`POST /api/v1/payments/:id/refund`) | HTTP `200` and status transitions to `REFUNDED` | HTTP `200`, `status=REFUNDED` | PASS |
| POS-03 | Cashier UI | Pre-invoice select lookup, receipt footer display & reload badge state | Clean lookup without 404 console error, shows `receipt_footer`, preserves sidebar badge | Clicking `Select` triggered `GET .../invoice [404]`; `receipt_footer` omitted; reload reset sidebar subtitle to `"Not signed in"` | FAIL |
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
| DB-03 | Database | Immediate login right after `POST /api/v1/employees` (`EMP-RACE-01`) | Immediate `POST /auth/login` succeeds (`200`) | Immediate login returned HTTP `401`; login succeeded after `400ms` delay | FAIL |
| NET-01 | Network | CORS origin allowlist (`Vary: Origin`) & baseline security headers | Evil origin denied (`no ACAO`), trusted allowed, `nosniff` present | Evil `OPTIONS` `403` (no `ACAO`), allowed origin present, `X-Content-Type-Options: nosniff` | PASS |
| NET-02 | Network | Authenticated `/ws/kitchen` & `/ws/waiter` upgrades over TCP | Authenticated clients receive live frames; unauth rejected | Connected & synced events on both WebSocket channels | PASS |
| OS-01 | OS/Concurrency | 5 parallel duplicate idempotent QR order submissions | Single `orderId` created, zero HTTP `500` errors | `Codes=[201,201,201,201,201]`, `UniqueOrderIds=[9]` (`1` order row) | PASS |
| SEC-01 | Security | Reject `alg:none` JWT, tampered JWT, SQLi login & verify log hygiene | All rejected (`401`); no secrets/tokens in backend logs | `AlgNone=401`, `Tamper=401`, `SQLi=401`, `SecretLeak=False` | PASS |
| SEC-02 | Security | Reject or strip `<script>alert(1)</script>` XSS payload in menu category API | HTTP `400` validation rejection (or HTML-stripped storage) | `POST /api/v1/menu/categories` returned HTTP `201` storing `<script>` verbatim | FAIL |
| UI-01 | Responsive | Desktop `1280×800` across `/`, `/admin/`, `/kitchen/`, `/owner/`, `/waiter/`, `/cashier/`, `/inventory/`, `/reports/`, `/subscriptions/`, `/customer/` | Zero horizontal overflow, `/favicon.ico` `200`, zero JS errors | All 10 routes passed `scrollWidth <= innerWidth`, `/favicon.ico` `200`, `0` runtime errors | PASS |
| UI-02 | Responsive | Mobile `390×844` on `/`, `/admin/`, `/kitchen/`, `/owner/`, `/cashier/`, `/inventory/` | Zero horizontal overflow (`scrollWidth === 390`) | All 6 routes measured `scrollWidth === 390` (`overflow: false`) | PASS |
| UI-03 | Responsive | Mobile `390×844` on active authenticated `/reports/` & `/subscriptions/` | Zero horizontal overflow (`scrollWidth <= 390`) | Active `/reports/` overflowed to `660px`; active `/subscriptions/` overflowed (`502px` / `bodyWidth 390.4`) | FAIL |
| UI-04 | Responsive | Mobile `390×844` `evaluate_script` overflow check on `/waiter/` | Verify `scrollWidth <= 390` on mobile viewport | `evaluate_script` timed out awaiting tool permission prompt | BLOCKED |

---

## Detailed Defect Reports (All `FAIL` Test Cases)

### 1. `OWN-01` — Stale Profile Returned on Immediate Read-After-Write
- **Test ID:** `OWN-01`
- **Module:** Owner / Restaurant Profile (`RestaurantRepository`)
- **Problem description:** Calling `GET /api/v1/restaurants/current` immediately after `PATCH /api/v1/restaurants/current` returns the old `restaurantName` instead of the newly saved value because the MySQL transaction commits asynchronously after the method returns.
- **Steps to reproduce:**
  1. Register/verify an owner and authenticate.
  2. Send `PATCH /api/v1/restaurants/current` with `{"restaurantName": "QA Bistro A Updated"}`.
  3. Immediately send `GET /api/v1/restaurants/current` without delay, then repeat after `500ms`.
- **Expected result:** Both immediate and delayed `GET` responses return `"QA Bistro A Updated"`.
- **Actual result:** `PATCH` returned `200`, immediate `GET` returned old `"QA Bistro A 1797670810"`, and `GET` after `500ms` returned `"QA Bistro A Updated"`.
- **Severity:** **High**
- **Likely root cause:** In `src/repositories/RestaurantRepository.cpp` (`MySqlRestaurantRepository::updateProfile`, lines 141–220), `fetchProfile(tx, ctx)` runs and returns while `tx` (`std::shared_ptr<drogon::orm::Transaction>`) drops out of scope asynchronously without an explicit synchronous `tx->execSqlSync("COMMIT")`.
- **Relevant file or API endpoint:** [src/repositories/RestaurantRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/RestaurantRepository.cpp#L138-L230), `PATCH /api/v1/restaurants/current`, `GET /api/v1/restaurants/current`
- **Recommended fix:** Add `tx->execSqlSync("COMMIT");` explicitly before returning from `updateProfile` (matching `MenuRepository.cpp`, `TableRepository.cpp`, and `OrderSqlHelper.cpp`).

### 2. `OWN-02` — Stale Settings Returned on Immediate Read-After-Write
- **Test ID:** `OWN-02`
- **Module:** Owner / Restaurant Settings (`RestaurantRepository`)
- **Problem description:** Immediate `GET /api/v1/restaurants/current/settings` after `PUT /api/v1/restaurants/current/settings` misses newly saved settings due to asynchronous transaction commit.
- **Steps to reproduce:**
  1. Send `PUT /api/v1/restaurants/current/settings` with `{"settings": {"tax_label": "GST", "receipt_footer": "Thank you!"}}`.
  2. Immediately send `GET /api/v1/restaurants/current/settings`, then repeat after `500ms`.
- **Expected result:** Immediate `GET` contains `"GST"`.
- **Actual result:** `PUT` returned `200`, immediate `GET` did not contain `"GST"` (`ImmediateHasGST=False`), while delayed `GET` after `500ms` returned `"GST"` (`DelayedHasGST=True`).
- **Severity:** **High**
- **Likely root cause:** `MySqlRestaurantRepository::upsertSettings` (lines 237–268) returns `fetchSettings(tx, ctx.restaurantId)` without calling `tx->execSqlSync("COMMIT")` first.
- **Relevant file or API endpoint:** [src/repositories/RestaurantRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/RestaurantRepository.cpp#L237-L268), `PUT/PATCH /api/v1/restaurants/current/settings`
- **Recommended fix:** Execute `tx->execSqlSync("COMMIT");` after `fetchSettings(tx, ...)` (or right after the audit insert before fetching/returning) across `RestaurantRepository` and audit all remaining repositories without explicit `COMMIT`.

### 3. `DB-03` (`EMP-RACE-01`) — Immediate Login After Employee Creation Returns `401`
- **Test ID:** `DB-03` (`EMP-RACE-01`)
- **Module:** Database / Employee Management (`EmployeeRepository`)
- **Problem description:** Logging in immediately with an employee's credentials after `POST /api/v1/employees` returns `201 Created` fails with `401 Unauthorized` across pool connections until async `COMMIT` completes.
- **Steps to reproduce:**
  1. As Owner, send `POST /api/v1/employees` creating a `CHEF` account with password.
  2. Immediately send `POST /api/v1/auth/login` with that `CHEF` email/password.
  3. Wait `400ms` and retry `POST /api/v1/auth/login`.
- **Expected result:** Immediate `POST /api/v1/auth/login` succeeds (`200`).
- **Actual result:** Immediate login returned HTTP `401`; login after `400ms` succeeded (`200`).
- **Severity:** **High**
- **Likely root cause:** `MySqlEmployeeRepository::inviteOrCreateEmployee` ([src/repositories/EmployeeRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/EmployeeRepository.cpp#L108-L249)) does not call `tx->execSqlSync("COMMIT")` before returning, leaving the new `users` and `restaurant_members` rows uncommitted when the next pool connection queries `users`. *(Same async-commit pattern also exists in `AuthRepository`, `BillingRepository`, `InventoryRepository`, `KitchenRepository`, `OrderRepository`, `PlatformAdminRepository`, and `SubscriptionRepository`.)*
- **Relevant file or API endpoint:** [src/repositories/EmployeeRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/EmployeeRepository.cpp#L108-L249), `POST /api/v1/employees`, `POST /api/v1/auth/login`
- **Recommended fix:** Add explicit `tx->execSqlSync("COMMIT");` before every non-rollback `return` in `EmployeeRepository` and the other transactional repositories.

### 4. `SEC-02` — Menu Category Endpoint Accepts `<script>` HTML Payload
- **Test ID:** `SEC-02`
- **Module:** Security / Menu Input Validation (`MenuValidator`)
- **Problem description:** `POST /api/v1/menu/categories` accepts raw HTML/script tags (`"<script>alert(1)</script>"`) and returns `201 Created`. *(Frontend SPAs escape via `escapeHtml`, preventing execution in current UI, but third-party/API consumers remain exposed to stored XSS payloads.)*
- **Steps to reproduce:**
  1. Authenticate as restaurant Owner.
  2. Send `POST /api/v1/menu/categories` with `{"name": "<script>alert(1)</script>", "displayOrder": 99}`.
- **Expected result:** HTTP `400 VALIDATION_ERROR` rejecting HTML angle brackets / script markup.
- **Actual result:** Returned HTTP `201 Created` and persisted `<script>alert(1)</script>`.
- **Severity:** **Medium**
- **Likely root cause:** `MenuValidator::isValidUtf8Text` ([src/validators/MenuValidator.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/validators/MenuValidator.cpp#L19-L71)) validates UTF-8 encoding and control bytes (`< 0x20`, `0x7F`), without rejecting `<` or `>`.
- **Relevant file or API endpoint:** [src/validators/MenuValidator.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/validators/MenuValidator.cpp#L19-L90), `POST /api/v1/menu/categories`
- **Recommended fix:** Reject `<` and `>` (or dangerous HTML/script patterns) in `validateBoundedTitle` for menu category/item/variant/add-on names.

### 5. `WAIT-03` — Waiter Dashboard Displays `Items: 0` in Orders Tracker
- **Test ID:** `WAIT-03`
- **Module:** Waiter Frontend (`/waiter/`)
- **Problem description:** Waiter Console `Orders Tracker` table shows `0` under the `Items` column for active/served orders that contain items.
- **Steps to reproduce:**
  1. Place an order with 2 items (`2x UI Paneer Roll`), mark ready in `/kitchen/`, and mark served in `/waiter/`.
  2. Inspect the `Orders Tracker` table on `/waiter/`.
- **Expected result:** `Items` column displays `2` (or item count `1` line / `2` qty).
- **Actual result:** `Orders Tracker` row for `ORD-1797671366953-89E863` displayed `Items: 0`.
- **Severity:** **Low**
- **Likely root cause:** [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js#L188) computes `String((o.items || []).length)`, while `/api/v1/waiter/dashboard` order summaries either omit `items` or use an alternate summary count field.
- **Relevant file or API endpoint:** [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js#L182-L197), `GET /api/v1/waiter/dashboard`
- **Recommended fix:** Include `items` (or `itemCount`) in `WaiterService` summary payloads and render the matching property in `frontend/waiter/app.js`.

### 6. `POS-03` — Cashier UI Pre-Invoice `404`, Missing Receipt Footer & Reload Sidebar Label Reset
- **Test ID:** `POS-03`
- **Module:** Cashier Frontend (`/cashier/`)
- **Problem description:** Clicking `Select` on an un-invoiced order triggers an unguarded `404` network/console error; `Invoice Receipt` omits the restaurant's configured `receipt_footer`; and reloading `/cashier/` resets the sidebar restaurant badge to `"Not signed in"` even when authenticated.
- **Steps to reproduce:**
  1. Open `/cashier/`, sign in, and click `Select` on an `UNPAID` order before generating its invoice.
  2. Generate an invoice (`receipt_footer` configured in Owner settings) and observe the `Invoice Receipt` pane.
  3. Reload `/cashier/` in the browser.
- **Expected result:** No `404` console error when selecting an un-invoiced order; receipt footer shown if configured; sidebar badge shows signed-in workspace after reload.
- **Actual result:** `GET /api/v1/billing/orders/13/invoice` logged `404`; `receipt_footer` not displayed; sidebar subtitle reverted to `"Not signed in"` after reload while `Payment #3` data loaded.
- **Severity:** **Low**
- **Likely root cause:** [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js#L185-L224) calls `loadExistingInvoice(orderId)` unconditionally on select and `renderReceipt` renders only line items + totals without fetching settings or updating `#restaurantBadge` from restored `sessionStorage` state.
- **Relevant file or API endpoint:** [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js#L185-L225)
- **Recommended fix:** Track `hasInvoice` / handle un-invoiced selection without calling `/invoice` eagerly (or catch gracefully without noise), fetch/pass `receipt_footer`, and hydrate `#restaurantBadge` on reload.

### 7. `UI-03` — Mobile Horizontal Overflow (`390×844`) on Active `/reports/` and `/subscriptions/`
- **Test ID:** `UI-03`
- **Module:** Responsive UI (`/reports/`, `/subscriptions/`)
- **Problem description:** In authenticated active state on a `390×844` mobile viewport, wide multi-column data tables overflow horizontally past `390px`.
- **Steps to reproduce:**
  1. Sign in as Owner on `/reports/` and `/subscriptions/`.
  2. Emulate mobile viewport `390×844`.
- **Expected result:** Document width fits cleanly within `390px` (`scrollWidth <= 390`), with wide tables scrolling inside `.table-wrap`.
- **Actual result:** `/reports/` (`Sales Trend` & `Inventory Usage`) expanded to `660px` (`scrollWidth: 660`); `/subscriptions/` (`Subscription History`) overflowed (`scrollWidth: 502`, `bodyWidth: 390.4`, `overflow390: true`).
- **Severity:** **Medium**
- **Likely root cause:** Grid/card parents on `/reports/` and `/subscriptions/` allow `.table-wrap` or `.app-shell > main` to expand beyond `100%` without `min-width: 0` on flex/grid containers and `overflow-x: auto` containment on `.table-wrap`.
- **Relevant file or API endpoint:** [frontend/reports/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/reports/styles.css), [frontend/subscriptions/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/subscriptions/styles.css)
- **Recommended fix:** Add `min-width: 0` to `.main-content`, `.card`, and `.section-card`, and ensure `.table-wrap { max-width: 100%; overflow-x: auto; }` on both stylesheets.

---

## Summary of Issues, Gaps & Risk Areas

### Critical Security Issues
- **None found (`0` Critical).** JWT validation (`alg:none`/tampered), Argon2id password hashing, cross-tenant `X-Restaurant-Id` + URL isolation, `SUPER_ADMIN` separation (`403`), rate limiting (`429`), CORS origin enforcement, SQL injection resistance (`400`/`401`), and log secret hygiene all passed.
- **1 Medium Security Validation Gap:** `SEC-02` — `MenuValidator` allows `<script>` tags to be stored via `POST /api/v1/menu/categories` (`201`). Mitigated in the bundled UI by `escapeHtml`, but should be rejected/sanitized at the validator boundary.

### Database Issues
- **Async Transaction `COMMIT` Race (`OWN-01`, `OWN-02`, `DB-03` — High):** While schema constraints (`39 PK`, `51 FK`, `39 UNIQUE`, `10 CHECK`), `ROLLBACK`, `NOT NULL`, and `idempotency_keys` concurrency are solid, `RestaurantRepository`, `EmployeeRepository`, and 7 sibling repositories do not call `tx->execSqlSync("COMMIT")` before returning. Immediate cross-connection reads can observe stale data or fail login (`401`).

### Backend Issues
- No crashes, deadlocks, or HTTP `500` errors occurred in any test or under 5-way concurrent duplicate order stress.
- `WaiterService` dashboard order summary omits item line arrays needed by `/waiter/`'s `Orders Tracker` `Items` column (`WAIT-03`).

### Frontend Issues
- **Waiter `Orders Tracker` `Items: 0` display** (`WAIT-03`).
- **Cashier pre-invoice `404` fetch, missing `receipt_footer`, and reload badge reset** (`POS-03`).
- **Mobile `390×844` table overflow** on active `/reports/` and `/subscriptions/` (`UI-03`).
- **DevTools `[issue]` notices** reported missing `name`/`id` attributes on dynamic/unlabeled sub-controls (`30` on `/owner/`, `8` on `/waiter/`).

### Not Implemented Features
1. **Waiter In-UI Order Composer (`WAIT-POS-UI`):** `/waiter/` UI lacks interactive order creation / item add-edit-remove controls (supported only via backend `POST /api/v1/orders` and customer `/customer/` UI).
2. **Inventory UI Edit Ingredient Form (`INV-EDIT-UI`):** `/inventory/` UI lacks an edit form/button for existing ingredients (supported via backend `PATCH /api/v1/inventory/ingredients/:id`).
3. **Live External Online Payment Gateway (`POS-04`):** External gateway capture (e.g., Razorpay) is intentionally deferred (`docs/FUTURE_IMPLEMENTATION.md`); local `CASH` settlement + webhook HMAC verification + refund are implemented.

### Blocked / Not Tested Items
1. **`AUTHZ-03` (`BLOCKED`):** Authenticated Super Admin dashboard UI/API checks require a provisioned `SUPER_ADMIN` user (`platform_roles` count = `0` by design).
2. **`UI-04` (`BLOCKED`):** `/waiter/` active mobile `390×844` JS overflow measurement timed out waiting for Chrome DevTools permission prompt.
3. **`AUTHZ-04` (`NOT TESTED`):** End-to-end SMTP/API password-reset email delivery (`EMAIL_PROVIDER_API_KEY` not configured in dev stack).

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

## Recommended Next Development Phase (Stabilization Sprint)

1. **P0 — Fix Synchronous MySQL `COMMIT` Consistency Across All Repositories:** Add `tx->execSqlSync("COMMIT");` before returning in `RestaurantRepository`, `EmployeeRepository`, `AuthRepository`, `BillingRepository`, `InventoryRepository`, `KitchenRepository`, `OrderRepository`, `PlatformAdminRepository`, and `SubscriptionRepository` (eliminates `OWN-01`, `OWN-02`, and `DB-03` races).
2. **P1 — Harden Menu Text Validation (`SEC-02`) & Fix Mobile Table Overflow (`UI-03`):** Reject `<` / `>` in `MenuValidator` and add `min-width: 0` + scrollable `.table-wrap` containment on `/reports/` and `/subscriptions/` (also re-verify `/waiter/` active mobile layout `UI-04`).
3. **P2 — Frontend UX Polish & Remaining Features:** Fix Waiter `Items: 0` count (`WAIT-03`), Cashier pre-invoice `404` / receipt footer / reload badge (`POS-03`), and optionally add Waiter POS order-create UI + Inventory edit-ingredient UI if required for evaluation.
4. **P3 — Super Admin & Email/Payment Integration Testing:** Document/seed a dev-only `SUPER_ADMIN` onboarding script for live `/admin/` UI QA (`AUTHZ-03`) and test password-reset / payment gateway callbacks when external keys are connected.
