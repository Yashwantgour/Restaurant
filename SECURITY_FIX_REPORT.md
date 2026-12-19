# Security Fix Report — `SEC-02` Menu Input Validation & XSS Defense

**Date:** 2026-12-19  
**Task:** Phase 3, Task 2 (`SEC-02`)  
**Target Environment:** `http://localhost:8080/` (`restaurant_saas_backend` C++20/Drogon + `restaurant_saas_mysql` MySQL 8.0)  
**Scope:** Backend menu text validation (`MenuValidator`) and frontend category/menu output escaping verification.

---

## 1. Vulnerability Classification & Impact Assessment

- **Finding ID:** `SEC-02` (from [FUNCTIONAL_TEST_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/FUNCTIONAL_TEST_REPORT.md))
- **Classification:** **Server-Side Input Validation Weakness** (Medium Severity)
- **XSS Execution Assessment:**
  - **Stored XSS Execution in Bundled UI:** **Not triggered / Not exploitable** in the bundled vanilla-JS SPAs (`frontend/owner/app.js`, `frontend/customer/app.js`, `frontend/kitchen/app.js`, `frontend/waiter/app.js`, `frontend/reports/app.js`) because all rendered category, item, variant, add-on, and description fields are escaped via `escapeHtml` / `esc` (`&`, `<`, `>`, `"`, `'`) or assigned via DOM `.textContent`.
  - **Reflected / DOM-Based XSS:** **None observed** across `/owner/` and `/customer/` category flows; Chrome DevTools MCP testing confirmed `0` alert dialogs and `0` injected DOM nodes or scripts.
  - **Why Backend Fix Was Still Required:** Relying solely on frontend output encoding violates defense-in-depth. Storing `<script>alert(1)</script>` via `POST /api/v1/menu/categories` (`201 Created`) exposed downstream third-party API integrations, future export templates, or non-escaping clients to stored markup payloads.

---

## 2. Root Cause Analysis

- **Relevant Code:** [src/validators/MenuValidator.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/validators/MenuValidator.cpp) (`isValidUtf8Text`, `validateBoundedTitle`, `isValidDescription`)
- **Cause:** `MenuValidator::validateBoundedTitle()` (used by `isValidCategoryName`, `isValidItemName`, and `isValidOptionName`) and `MenuValidator::isValidDescription()` only verified byte-length bounds, valid UTF-8 sequences, and rejection of ASCII control characters (`< 0x20`, `0x7F`). They did not reject angle brackets (`<`, `>`), encoded HTML entities (`&lt;`, `&#60;`, `&#x3c;`), dangerous URI schemes (`javascript:`, `vbscript:`, `data:text/html`), inline DOM event handler attributes (`onerror=`, `onload=`), DOM script sinks (`eval(`, `document.cookie`), or Unicode Bidi/C1 controls.

---

## 3. Affected Files

### Modified
- [src/validators/MenuValidator.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/validators/MenuValidator.cpp) — Implemented `containsUnsafeMarkupOrScript()`, `hasMeaningfulText()`, and stricter `isValidUtf8Text()` control checks across `validateBoundedTitle()` and `isValidDescription()`.
- [tests/unit/test_menu.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/tests/unit/test_menu.cpp) — Added unit and controller-level tests for legitimate Unicode/punctuation inputs, boundary lengths, control bytes, invalid UTF-8, HTML tags, encoded entities, script URI schemes, and event handlers.
- [FUNCTIONAL_TEST_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/FUNCTIONAL_TEST_REPORT.md) — Updated `SEC-02` status to `PASS` and updated security/test counts.
- [docs/CHANGELOG.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/docs/CHANGELOG.md) — Recorded Phase 3 Task 2 security fix and test evidence.

### Inspected & Verified Intact (Unchanged)
- [include/validators/MenuValidator.h](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/include/validators/MenuValidator.h)
- [include/controllers/MenuController.h](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/include/controllers/MenuController.h)
- [src/controllers/MenuController.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/controllers/MenuController.cpp) (`POST /api/v1/menu/categories`, `PATCH /api/v1/menu/categories/{categoryId}`, `GET /api/v1/menu/categories`, `GET /api/v1/menu`; note there is no `PUT` category endpoint—updates use HTTP `PATCH`)
- [src/services/MenuService.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/services/MenuService.cpp)
- [migrations/002_menu_tables_qr_customers.sql](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/migrations/002_menu_tables_qr_customers.sql) (`menu_categories.name VARCHAR(120) NOT NULL`, `utf8mb4_unicode_ci`)
- [frontend/owner/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/owner/app.js), [frontend/customer/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/customer/app.js), [frontend/kitchen/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/kitchen/app.js), [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js), [frontend/reports/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/reports/app.js), [frontend/shared/workspace.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/shared/workspace.js)

---

## 4. Security Fix Implemented

In [src/validators/MenuValidator.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/validators/MenuValidator.cpp):

1. **Unicode Control & Bidi Hardening (`isValidUtf8Text`):**
   - Continues rejecting malformed UTF-8, surrogates, overlong sequences, ASCII DEL (`0x7F`), and disallowed ASCII controls (`< 0x20`).
   - Added rejection of C1 control code points (`U+0080`–`U+009F`), Unicode bidirectional override characters (`U+202A`–`U+202E`, `U+2066`–`U+2069`), and line/paragraph separators (`U+2028`–`U+2029`) in single-line titles.
2. **Meaningful Character Requirement (`hasMeaningfulText`):**
   - Ensures category, item, and option titles contain at least one ASCII alphanumeric character or multi-byte UTF-8 character (`>= 0x80`), rejecting punctuation-only noise (`---`).
3. **Context-Appropriate Markup & Script Rejection (`containsUnsafeMarkupOrScript`):**
   - Rejects ASCII angle brackets (`<`, `>`) and Unicode fullwidth angle brackets (`U+FF1C`, `U+FF1E`).
   - Rejects HTML bracket/character entity obfuscation (`&lt;`, `&gt;`, `&#<digits>`, `&#x<hex>`) while preserving culinary ampersands (`Appetizers & Sides`, `Fish & Chips`).
   - Rejects whitespace-collapsed dangerous URI schemes (`javascript:`, `vbscript:`, `data:text/html`, `data:text/javascript`, `data:application/xhtml`, `data:image/svg+xml`).
   - Rejects word-bounded inline DOM event handlers (`onerror=`, `onload=`, `onclick=`, `onmouseover=`, etc.) and common script sinks (`eval(`, `expression(`, `document.cookie`, `document.write`, `document.domain`, `window.location`) without blocking normal menu words such as `"Allergy Alert (Nuts)"`.
4. **Broad Menu Coverage:** Applied uniformly to category names, item names, variant/add-on option names (`validateBoundedTitle`), and item descriptions (`isValidDescription`), while keeping frontend HTML escaping active in all UI templates.

---

## 5. Verification Results

### A. Docker Build & GoogleTest (`ctest`)
- Rebuilt `restaurant_saas_backend` (`docker compose up -d --build`) cleanly in Release mode with zero compiler errors.
- `ctest --test-dir build --output-on-failure`: **`50 / 50` tests passed (`1.44 sec`)**, including updated `MenuValidatorTest` and `MenuControllerTest`.

### B. Live API & MySQL 8 Regression Tests
Verified against `http://localhost:8080/api/v1` and `restaurant_saas_mysql`:

| Test Category | Input Sample | Expected HTTP | Actual Result | DB Persisted Rows |
|---|---|---|---|---|
| Script tag (`POST`) | `<script>alert(1)</script>` | `400` | `400` | `0` |
| Img event (`POST`) | `<img src=x onerror=alert(1)>` | `400` | `400` | `0` |
| Formatting tag (`POST`) | `<b>Bold</b>` | `400` | `400` | `0` |
| Encoded HTML (`POST`) | `&lt;script&gt;alert(1)&lt;/script&gt;`, `&#60;script&#62;`, `&#x3c;script&#x3e;` | `400` | `400` (all 3) | `0` |
| Script URI schemes (`POST`) | `javascript:alert(1)`, `JaVa ScRiPt:alert(1)`, `vbscript:msgbox(1)`, `data:text/html,<script>alert(1)</script>` | `400` | `400` (all 4) | `0` |
| Inline JS handler / sink (`POST`) | `onerror=alert(1)`, `eval(document.cookie)` | `400` | `400` (both) | `0` |
| Empty / Bounds / Controls (`POST`) | `""`, `"   "`, `"A"`, 121 `'A'`s, `\n`, `\t`, `\x7F` | `400` | `400` (all 7) | `0` |
| Normal & Punctuation (`POST`) | `"Main Course"`, `"Appetizers & Sides"`, `"Chef's Specials"`, `"24/7 Combos"`, `"Thali #1 (Veg)"`, `"Allergy Alert (Nuts)"` | `201` | `201` (all 6) | `6` |
| Unicode UTF-8 (`POST`) | `"Café & Crêpes"`, `"बिरयानी & कबाब"` | `201` | `201` (both) | `2` |
| Max boundary (`POST`) | 120 `'Z'`s | `201` | `201` | `1` |
| Category `PATCH` unsafe | `<script>alert(2)</script>`, `javascript:alert(2)` | `400` | `400` (both) | Unchanged |
| Category `PATCH` valid | `"Chef's Grill & Curry"` | `200` | `200` | Updated |
| Category `GET` & Menu `GET` | `/api/v1/menu/categories`, `/api/v1/menu` | `200` | `200` (`count=9`) | `DB_COUNT: total=9 unsafe=0` |

### C. Chrome DevTools MCP Browser Verification (`1280×800`)
- **`/owner/` (`#createCategoryForm`):**
  - Submitting `<script>alert(1)</script>` returned `POST /api/v1/menu/categories [400]`, rendered `"Input must not contain HTML tags or script expressions"` in toast UI, triggered `0` dialogs / `0` script execution, and did not add the payload to `#categoriesBody` or `#itemCatSelect`.
  - Submitting `"Chef's Grill & Café"` returned `POST /api/v1/menu/categories [201]`; `#categoriesBody` and `#itemCatSelect` rendered literal `textContent` (`Chef's Grill & Café`) with proper HTML encoding (`Chef's Grill &amp; Café`) in `innerHTML`.
- **`/customer/?slug=sec02-browser-cafe-1797677517`:**
  - `#categoryTabs` rendered `"All"`, `"Chef's Grill & Café"`, and `"Biryani & Kebabs"` using escaped HTML (`&amp;`).
  - `#menuItemsContainer` rendered `"Biryani & Kebabs"` and `"Paneer & Herb Calzone"` with `0` browser console errors, `0` warnings, `0` failed network requests, and `GET /favicon.ico [200]`.

---

## 6. Remaining Security & Project Risks

1. **CSP Header Not Enabled by Default on Origin:** `src/main.cpp` sets `X-Content-Type-Options: nosniff`, `X-Frame-Options: SAMEORIGIN`, and `Referrer-Policy`, but does not yet emit a `Content-Security-Policy` header at the application layer (recommended alongside reverse-proxy TLS configuration for defense-in-depth).
2. **Other Non-Menu Free-Text Validators (`RestaurantValidator`, etc.):** Only `MenuValidator` was modified in Task 2 (`SEC-02`). Other entity text fields (`employees`, `tables`, `inventory`) rely on their respective validators plus frontend `escapeHtml`/`textContent`; applying similar markup checks across sibling text validators can be done cleanly if desired.
3. **Remaining Non-Security Open QA Items (Outside Task 2 Scope):** `UI-03` mobile overflow on `/reports/` and `/subscriptions/` (Task 3), plus `WAIT-03` and `POS-03` frontend polish (Task 4).
