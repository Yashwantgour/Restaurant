# Task 6A.1.5 Customer Tracking Expiration UI Fix

**Date** 2026-12-22  
**Result** Passed the customer browser regression and all 60 C++ tests.

## Behavior

- Tracking returns HTTP 401 with `SESSION_EXPIRED` only after the active restaurant, requested order, and supplied session credential match a session that fails the existing lifetime policy. Unmatched lookups still return `404 NOT_FOUND`. Expiration responses contain a generic message and carry `Cache-Control: no-store`.
- The customer page responds to that exact status and code for its current tracking context. It stops polling, removes the order summary, status steps and history, clears the in-memory session and QR credentials and pending recovery data, and disables checkout until the next valid scan. The persistent message tells the customer that tracking has expired and their order is still saved.
- Temporary failures preserve the order display and authorization. The page ignores late responses from invalidated contexts. A valid scan starts a fresh dining context. Creating an order still requires explicit checkout.

## Chrome and live API results

Chrome DevTools MCP used the locally built Drogon backend through the loopback TLS Nginx proxy at `https://localhost:18443`. The run used one new restaurant with two tables in the isolated QA database.

| Scenario | Exact result |
|---|---|
| Active tracking | The normalized fragment link authorized table EXP-A. Customized checkout created order 3 for INR 283.50. Tracking returned `200` with `X-Session-Token` and displayed the summary, six status steps, and one history entry. |
| Temporary or unrelated failures | Injected network rejection, `404 NOT_FOUND`, an unrelated `401`, and `429` all preserved the displayed snapshot, table authorization, and enabled checkout for an existing draft cart. The next real tracking refresh returned `200`. |
| Automatic expiration | With the QA session closed 25 hours earlier, an automatic poll received `401 SESSION_EXPIRED`. The summary, steps, history, table details, prior order toast, and QR field cleared. The message remained visible, and checkout stayed disabled with a draft item still in the cart. |
| Polling and no automatic order | Over 11.2 seconds after the notice appeared, the browser's tracking attempt count stayed at 14 and order POST count stayed at one. A manual refresh attempt and an attempted click on the disabled checkout caused no requests. |
| QR rescan and late response | An invalid QR returned `401` and left the expiration notice and disabled checkout in place. Rescanning EXP-A returned `201` for a fresh session and cleared the notice. Delivering a held, successful tracking response to the UI after that rescan left the old tracker cleared and the new authorization active. |
| Lost-response recovery | On EXP-B, the browser test bypassed the eager session request and discarded the first order response after the server returned `201`. Checkout retry reused the proof and idempotency key. It returned order 4 and the same tracking credential with `Idempotency-Replayed: true`. Tracking order 4 returned `200`. |
| Stored records | MySQL retained orders 3 and 4 as `PLACED` and `UNPAID`, with two committed idempotency rows, three distinct dining sessions, and zero payments. Neither stored idempotency response contained a session credential. |

The real tracking API returned these results when the QA clock ages were set on the session linked to order 3.

| Fixture session age or status | Result |
|---|---|
| OPEN for 71 hours | `200`, order returned |
| OPEN for 73 hours | `401 SESSION_EXPIRED`, no order body |
| CLOSED 23 hours earlier, opened 30 hours earlier | `200`, order returned |
| CLOSED 25 hours earlier, opened 30 hours earlier | `401 SESSION_EXPIRED`, no order body |
| CLOSED 1 hour earlier, opened 73 hours earlier | `401 SESSION_EXPIRED`, no order body |
| Explicitly `EXPIRED` | `401 SESSION_EXPIRED`, no order body |
| Wrong credential, wrong slug, or wrong order ID | `404 NOT_FOUND` in all three cases |

## Security and verification

- Chrome inspected 37 API requests. Their URLs had no query string, and no request carried a Referer value. Tracking used `X-Session-Token`, QR validation used `X-QR-Token`, and both recovery checkout attempts used `X-Order-Recovery-Token`. None of the six fixture credential values appeared in the inspected proxy or backend logs. The denial probes found no credential echoed in the error bodies.
- Canonical and normalized documents each returned one `Cache-Control: no-store` and one `Referrer-Policy: no-referrer`. Chrome loaded the customer JS and CSS with `200` and revalidated them with `304`. Console diagnostics consisted of six expected `401` results and three expected `404` results from denial checks.
- The Docker build passed **60/60 C++ tests** in 12.06 seconds, including the expanded public-order controller assertions and lifetime boundary tests. The customer route retest passed **54/54 HTTP checks** and **4/4 JavaScript bootstrap checks**. `node --check frontend/customer/app.js` and `git diff --check` passed.
- Lifetime ages were simulated by changing only an isolated QA session. The browser injected temporary failures and discarded a committed checkout response. Testing used local infrastructure and kept the database fixtures.
