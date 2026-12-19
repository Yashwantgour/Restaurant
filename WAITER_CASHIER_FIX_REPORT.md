# Waiter & Cashier Functional UI Fix Report — `WAIT-03`, `POS-03` & `UI-04`

**Date:** 2026-12-19  
**Task:** Phase 3, Task 4 (`WAIT-03`, `POS-03`, plus mobile `UI-04` & `/cashier/` layout containment)  
**Target Environment:** `http://localhost:8080/` (`restaurant_saas_backend` C++20/Drogon + `restaurant_saas_mysql` MySQL 8.0 on Docker/Windows)  
**Verification:** GoogleTest (`ctest` `51 / 51`), Node.js syntax & edge-case checks, live MySQL/REST API regression, and Chrome DevTools MCP (`1280×800` desktop + `390×844` mobile)

---

## 1. Root Causes & Fixes Implemented

### Finding 1 (`WAIT-03`): Waiter Orders Tracker Displayed `Items: 0`
- **Root Cause:**
  1. `MySqlOrderRepository::listOrders()` ([src/repositories/OrderRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/OrderRepository.cpp)) queried only header rows from `orders` without hydrating `order_items` or `order_item_addons`, so `GET /api/v1/waiter/dashboard`, `/ws/waiter` snapshots, `/api/v1/waiter/orders`, `/api/v1/orders`, and `/api/v1/billing/orders` returned `"items": []`.
  2. [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js) computed `String((o.items || []).length)`, which always evaluated to `"0"` and ignored item quantities / defensive filtering.
- **Fix:**
  - Hydrated `ord.items` and `item.addons` in `MySqlOrderRepository::listOrders()` via two tenant-scoped batch queries (`order_items` and `order_item_addons` bounded by `restaurant_id = ? AND order_id BETWEEN ? AND ?`), preserving O(1) indexed performance with zero SQL concatenation.
  - Added `formatOrderItemsCount(order)` in [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js) to safely handle empty (`[]`) and missing/`null` item arrays, exclude `CANCELLED` / `deletedAt` / `isCancelled` / `quantity <= 0` entries, and format unit quantities cleanly (`"1"`, `"2"`, `"2 (1 item)"`, `"5 (2 items)"`).

### Finding 2 (`POS-03` Part A): Unnecessary `404` `GET .../invoice` on Un-Invoiced Order Select
- **Root Cause:** Clicking `Select` in [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js) unconditionally called `loadExistingInvoice(o.orderId)` (`GET /api/v1/billing/orders/{orderId}/invoice`), triggering an HTTP `404` whenever an `UNPAID` order had no generated invoice yet.
- **Fix:**
  - Added `bool hasInvoice{false};` to `models::OrderRecord` ([include/models/Order.h](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/include/models/Order.h)), populated via `LEFT JOIN invoices inv ON inv.restaurant_id = o.restaurant_id AND inv.order_id = o.order_id` in `MySqlOrderRepository::listOrders()` and `order_sql::fetchOrderHydrated()` ([src/repositories/OrderSqlHelper.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/OrderSqlHelper.cpp)), and serialized `"hasInvoice"` in `dto::orderToJson()` ([src/dto/JsonSerializers.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/dto/JsonSerializers.cpp)).
  - Updated `Select` click handling in [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js) so `o.hasInvoice === false` immediately calls `renderReceipt(null)` with zero network requests, while `o.hasInvoice === true` invokes `loadExistingInvoice(o.orderId)` (`200 OK`).

### Finding 3 (`POS-03` Part B): Configured `receipt_footer` Missing from Receipt
- **Root Cause:** `fetchInvoiceHydrated()` in [src/repositories/BillingRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/BillingRepository.cpp) and `InvoiceRecord` did not fetch `restaurant_settings` (`setting_key = 'receipt_footer'`), and `renderReceipt()` in [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js) only rendered header, line items, and totals. (Moreover, `CASHIER` role users cannot rely on owner settings endpoints.)
- **Fix:**
  - Added `std::optional<std::string> receiptFooter;` to `models::InvoiceRecord` ([include/models/Billing.h](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/include/models/Billing.h)), joined `restaurant_settings` (`setting_key = 'receipt_footer'`) in `fetchInvoiceHydrated()`, and serialized `receiptFooter` in `dto::invoiceToJson()` only when non-empty.
  - Updated `renderReceipt(inv)` in [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js) to append `.receipt-footer` via DOM `.textContent` when non-empty after trim — safely preserving Unicode/special characters while preventing HTML injection.

### Finding 4 (`POS-03` Part C) & Waiter Session Badge / Mobile Layout Containment (`UI-04`)
- **Root Cause:**
  1. [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js) and [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js) only updated `#restaurantBadge` inside the `#loginForm` submit handler, never persisted `restaurantName` in `sessionStorage`, never called `GET /api/v1/auth/me` on reload to verify token validity / handle expired tokens, and used `sessionStorage.clear()` on logout (wiping sibling portal sessions in the same tab).
  2. During responsive verification at `390×844`, active authenticated `/waiter/` (`606px`) and `/cashier/` (`649px`) overflowed horizontally due to `grid-template-columns: 260px 1fr` / `1fr` lacking `minmax(0, 1fr)` and `min-width: 0` container bounds.
- **Fix:**
  - Added `restoreSession()` via `GET /api/v1/auth/me` + `WorkspacePortal.resolveInitialMembership(...)`, scoped `sessionStorage` keys (`cashier_restaurant_name` / `waiter_restaurant_name`), `401` expired-session reset back to `"Not signed in"` (`resetToSignedOut()` / `logout()`), and scoped `sessionStorage.removeItem(...)` on logout in both [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js) and [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js).
  - Applied `minmax(0, 1fr)`, `min-width: 0`, `.table-wrap` scroll containment (`white-space: nowrap` cells), and `<= 640px` mobile rules in [frontend/waiter/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/styles.css) and [frontend/cashier/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/styles.css).

---

## 2. Files Modified
- **Backend Models, DTOs & Repositories:** [include/models/Order.h](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/include/models/Order.h), [include/models/Billing.h](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/include/models/Billing.h), [src/dto/JsonSerializers.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/dto/JsonSerializers.cpp), [src/repositories/OrderRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/OrderRepository.cpp), [src/repositories/OrderSqlHelper.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/OrderSqlHelper.cpp), [src/repositories/BillingRepository.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/src/repositories/BillingRepository.cpp)
- **Frontend Waiter & Cashier:** [frontend/waiter/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/app.js), [frontend/waiter/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/waiter/styles.css), [frontend/cashier/app.js](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/app.js), [frontend/cashier/styles.css](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/frontend/cashier/styles.css)
- **Tests & Docs:** [tests/unit/test_waiter.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/tests/unit/test_waiter.cpp), [tests/unit/test_billing.cpp](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/tests/unit/test_billing.cpp), [FUNCTIONAL_TEST_REPORT.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/FUNCTIONAL_TEST_REPORT.md), [docs/CHANGELOG.md](file:///C:/Users/HP/OneDrive/Desktop/Restaurant/docs/CHANGELOG.md)

---

## 3. Test Execution & Results

| Check / Scenario | Target | Actual Observed Result | Status |
|---|---|---|---|
| Docker C++20 Release Build + `ctest` | All unit/security/concurrency tests | `51 / 51` passed (`0.69 sec`), `0` failures (`WaiterDashboardTest` & `BillingSerializationTest` included) | PASS |
| JS Syntax Validation (`node --check`) | `waiter/app.js`, `cashier/app.js` | `waiter_exit=0`, `cashier_exit=0` | PASS |
| Waiter Item Count Edge Cases (`node -e`) | 1 item, 2 items, multi-qty, `[]`, `{}`/`null`, cancelled/deleted/0-qty filtered | `1`, `2`, `5 (2 items)`, `0`, `0`, `0`, `2 (1 item)` (`WAITER_FORMAT_EDGE_CASES_PASS`) | PASS |
| Waiter Live API Hydration | `GET /api/v1/waiter/dashboard` | Order `#15`: `A_lines=1, A_qty=1`; Order `#16`: `B_lines=2, B_qty=5` | PASS |
| Billing Live API `hasInvoice` | `GET /api/v1/billing/orders` | Order `#14`: `True`, Order `#16`: `False` | PASS |
| Configured vs Empty `receipt_footer` API | `PUT /restaurants/current/settings` + `GET /billing/orders/14/invoice` | Empty: `receiptFooter` omitted; Configured Unicode/special: `"Thank you & visit again • Café <No HTML> 🙏"` returned verbatim | PASS |
| Waiter UI Tracker & Reload (Chrome MCP) | `/waiter/` (`1280×800`) | `#16` `5 (2 items)`, `#15` `1`, `#14` `2 (1 item)`; persisted after reload with `#restaurantBadge` intact (`WebSocket: Connected`) | PASS |
| Waiter UI Layout (Chrome MCP) | `/waiter/` `1280×800` & `390×844` | Desktop `1265 / 1265`, Mobile `390 / 390` (`table-wrap` `333px` scrolls `653px`), `0` console errors, `0` failed requests | PASS |
| Cashier Un-Invoiced Select & Generate Invoice | `/cashier/` `#16` & `#15` | Selecting `#16` triggered `0` `404` requests (`"No invoice generated yet..."`); issuing `#15` returned `200`, rendered escaped `.receipt-footer` (`innerHTML` `&amp;`/`&lt;`, `children.length=0`); reload + select `#15` & `#14` returned `200` | PASS |
| Cashier Badge Reload, Cross-Nav, Expired Session & Logout | `/cashier/` -> reload -> `/waiter/` -> `/cashier/` -> expired JWT -> login -> Sign Out | Reload & cross-page nav preserved `"Sec02 Browser Cafe 1797677517"`; expired JWT returned `401` and reset badge to `"Not signed in"`; re-login restored badge; `Sign Out` reset badge; `0` unexpected console errors | PASS |
| Cashier UI Layout (Chrome MCP) | `/cashier/` `1280×800` & `390×844` | Desktop `1265 / 1265`, Mobile `390 / 390` (`table-wrap` `333px` scrolls `738px` & `547px`), `0` console errors, `0` `404`s | PASS |

### Chrome DevTools MCP Screenshots
- `/waiter/` Desktop (`1280×800` Orders Tracker): [steps/1126/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/1126/media_0.png)
- `/waiter/` Mobile (`390×844`): [steps/1138/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/1138/media_0.png)
- `/cashier/` Desktop (`1280×800` Receipt + Footer): [steps/1000/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/1000/media_0.png)
- `/cashier/` Mobile (`390×844`): [steps/1102/media_0.png](file:///C:/Users/HP/.gemini/antigravity/brain/d36ebb7d-30a0-4b26-a1a4-ed0cb479fc52/.system_generated/steps/1102/media_0.png)

---

## 4. Remaining Issues
- **Task 4 (`WAIT-03`, `POS-03`) & Waiter Mobile (`UI-04`):** None remaining.
- **Outside Task 4 Scope:** Task 1 (`OWN-01`, `OWN-02`, `DB-03`) awaits final consolidated `BUG_FIX_REPORT.md` / `FUNCTIONAL_TEST_REPORT.md` sign-off in Task 5; `AUTHZ-03` (`SUPER_ADMIN` provisioned user), `AUTHZ-04` (live SMTP/API reset email), and `NOT IMPLEMENTED` optional features (`WAIT-04`, `POS-04`, `INV-04`) remain unchanged per roadmap.
