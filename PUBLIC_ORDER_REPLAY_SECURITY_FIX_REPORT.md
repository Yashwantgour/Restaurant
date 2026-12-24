# Task 6A.1 Public Order Replay Security Fix Report

## Design recorded before implementation

Both public order replay paths branch before the repository validates the selected dining credential. The old request fingerprint omits the credential and customer details. QR order creation also returns a randomly generated session credential only in the initial response, which leaves a retry unable to recover tracking if that response is lost.

The tenant-scoped unique key remains the order claim. Replay must resolve an active restaurant and verify the selected session or current QR before returning a stored order. The fingerprint uses structured, versioned data from the normalized request, including the credential digest, customer fields, notes, and cart selections. A supplied and authorized dining context that differs from the original request returns a conflict.

A shared table QR is sufficient to start an order. To recover a QR-only order, the client also needs a private 32-byte random proof generated before the first request and retained with the idempotency key. The proof travels in the X-Order-Recovery-Token header. The server derives the same 256-bit tracking credential on replay using its existing HMAC-SHA256 implementation and a purpose-specific key derived from the configured access-token secret. The repository returns it only after confirming the original order, table, open dining session, and persisted session-token hash. Neither the proof nor the credential is stored in plaintext. Concurrent replays return the same credential, so they cannot invalidate each other by rotating it.

Direct QR orders without a recovery proof can still be placed and receive a random tracking credential on the first response. A QR by itself cannot recover a committed order. Existing-session requests use the session credential already held by the customer. Old snapshots without the expanded fingerprint fail closed, and rotating the configured access-token secret prevents deriving a lost credential issued under the prior secret. Existing tracking credentials continue to use the persisted session hash.

Background guidance on [HMAC](https://www.rfc-editor.org/rfc/rfc2104) and [session identifier storage](https://cheatsheetseries.owasp.org/cheatsheets/Session_Management_Cheat_Sheet.html).

## Implementation

- Both the committed fast lookup and the racing duplicate-key path now send their result through the same replay authorization check. Existing-session replay requires the original active session and table. QR replay requires the current QR and the private proof, then verifies the exact committed order, original open session, and token digest.
- The versioned fingerprint uses normalized customer name, phone and email, order and line notes, and the ordered cart with item IDs, quantities, variants, and add-ons. It binds the selected credential and, for QR recovery, the digest of the proof. The active dining session is authoritative when a client supplies both session and QR fields.
- QR recovery derives a purpose-specific HMAC key from the configured access-token secret. Its input includes the private proof itself, the normalized idempotency key, and the fingerprint. A replay response carries the tracking token only after the MySQL session check succeeds. The browser sends the proof for QR-only checkout and retains it with the pending request. Successful order responses use `Cache-Control: no-store`.
- The existing unique index, insert-first claim, transaction boundaries, and bounded deadlock retry remain in use. No schema migration is required.

## Verification

The final Docker build ran `ctest --test-dir build --output-on-failure` on 2026-12-21. **57/57 passed** in **11.88 seconds**, including the public-order, concurrent duplicate-order, and deadlock retry tests. `node --check frontend/customer/app.js` passed.

| Live API or MySQL check | Observed result |
|---|---|
| Same authorized session, key, and normalized payload | HTTP 201 replay of the original order. The HTTP response omitted a redundant tracking token because the caller already held the session credential. |
| Different authorized session at the same table, different authorized QR table, or changed customer email | HTTP 409 `IDEMPOTENCY_CONFLICT` in each case. |
| Invalid or revoked QR, unknown session, or session presented to another tenant | HTTP 401, with no order or credential. Cross-tenant tracking with a recovered credential returned HTTP 404. |
| Lost-response recovery | The harness discarded the first QR order response. The retry returned HTTP 201 and a tracking token, and the existing tracking API returned HTTP 200 for that order. |
| Missing or wrong private proof | HTTP 409 for a previously protected order. A QR order originally placed without proof still returned HTTP 201 on creation and rejected credential recovery with HTTP 401 on the initial live run. |
| Concurrent duplicates | Five submissions returned HTTP 201 with one order ID and one shared tracking token. Four responses carried `Idempotency-Replayed: true`. |
| Inactive table | An existing key and a new key returned identical HTTP 404 responses. |
| Persistence and isolation | The final MySQL run found four completed claims with one order each, no claims or orders in the second workspace, no orphan or tenant mismatches in orders, customers, sessions, and order items, and no raw proof or tracking token in saved snapshots. The tracking verifiers matched the returned credentials' SHA-256 digests. |
| Deadlock behavior | The existing retry unit test passed. InnoDB's deadlock and lock-wait timeout counters stayed at zero during live testing. |

The live checks used isolated QA workspaces under `task6a1-48a12f8323` and `task6a1-f5333f01b5`. The fixtures were retained. No external payments were made.

### Files changed

- Public-order request and response types in `include/models/Order.h`, `include/repositories/PublicOrderRepository.h`, and `include/services/PublicOrderService.h`
- Replay authorization, fingerprinting, and recovery in `src/repositories/PublicOrderRepository.cpp`, `src/services/PublicOrderService.cpp`, and `src/controllers/PublicOrderController.cpp`
- Service key and CORS wiring in `src/main.cpp`, and private proof handling in `frontend/customer/app.js`
- Regression coverage in `tests/unit/test_public_orders.cpp` and `tests/concurrency/test_concurrency_audit.cpp`
- The functional QA report and changelog

## Task 6A.1.2 follow-up — tracking transport

The customer tracker now sends the recovered tracking credential in `X-Session-Token`. QR validation uses `X-QR-Token`. Both routes reject legacy credential query parameters, and tracking responses carry `Cache-Control: no-store`. Chrome confirmed header-only requests and no Referer value. The production Nginx configuration, tested on a loopback proxy, logged paths without credentials or query strings. Tracking remains available for 24 hours after session close, up to 72 hours from opening. [Tracking Credential Security Fix Report](TRACKING_CREDENTIAL_SECURITY_FIX_REPORT.md)

## Task 6A.1.3 follow-up — session lifetime

Existing-session replay and QR lost-response recovery require an open dining session within its 72-hour lifetime. A new order using an over-age session returns HTTP 401 `SESSION_EXPIRED`. Recovered-token tracking still worked within the lifetime. The 24-hour post-close grace applies to tracking and remains capped by the original 72-hour deadline. [Session lifetime security fix report](SESSION_LIFETIME_SECURITY_FIX_REPORT.md)

## Operational limitations

- A QR-only API client must generate and retain a private 32-byte CSPRNG proof, send its lowercase hex representation in `X-Order-Recovery-Token` with the original order, and repeat the same proof and idempotency key on retry. The customer page retains the proof in memory for retries of the current checkout.
- An order created without a proof can still be placed and tracked using its initial response. A lost QR-only response without a proof cannot be recovered. Older idempotency responses that lack the versioned fingerprint fail closed to replay. Ordinary tracking with a session token already held by the customer continues to work.
- Revoking or rotating a QR blocks replay with the old QR. A closed original session also blocks QR recovery. Rotating the access-token secret prevents deriving a lost token from before that rotation, while existing tracking tokens still use the database verifier.
- The live run discarded a successful response and retried through the public API. It did not interrupt an in-flight COMMIT or deliberately induce a MySQL deadlock. Browser checkout code received a syntax check, and the recovery flow was exercised through the live API.
