# Email verification with Mailpit

Owner registration now delivers verification mail to Mailpit in development Compose. Verified against a separate Compose project, using an isolated MySQL 8 database and synthetic `example.test` addresses. The QA application is available at [localhost:18880](http://localhost:18880/) and the inbox at [localhost:8025](http://localhost:8025/). The standard development application port is 8080.

## Implementation

- Development Compose sends SMTP to `mailpit:1025` on its internal network. The inbox binds to `127.0.0.1:8025`. The development verification link defaults to `http://localhost:${APP_PORT}` and respects `DEV_FRONTEND_BASE_URL`. [Development Compose](docker-compose.yml)
- The backend uses libcurl for SMTP and caps each send at five seconds. Production Compose accepts its own SMTP host, port, sender, TLS mode and optional credentials. Production and authenticated SMTP require TLS. Production link generation uses `FRONTEND_BASE_URL` and requires an HTTPS base when SMTP is enabled. [SMTP sender](src/services/EmailSender.cpp) · [Configuration](src/config/AppConfig.cpp) · [Production Compose](docker-compose.prod.yml)
- Registration commits the pending workspace and a SHA-256 token digest before attempting delivery. The email link opens the verification form and the user confirms there. The browser removes the token fragment from the address bar and submits the token in a POST body. An expired or previously used token cannot activate the account. After the first success, sibling links for the same account are also rejected. [Auth service](src/services/AuthService.cpp) · [Token repository](src/repositories/AuthRepository.cpp) · [Verification form](frontend/app.js)
- A delivery failure leaves the workspace pending and the registration response points to resend. The resend endpoint returns the same HTTP 202 message for eligible, unknown, verified and cooling-down addresses. It reuses the request rate limiter and serializes the one-minute account cooldown in MySQL. Earlier unexpired links stay usable until verification succeeds. [Resend endpoint](src/controllers/AuthController.cpp#L285) · [Account cooldown](src/repositories/AuthRepository.cpp#L294)

## Verification results

| Check | Observed result |
| --- | --- |
| Clean build and C++ suite | `docker compose build --no-cache backend` succeeded for the isolated project. CTest passed all 64 tests, including the SMTP failure and verification resend regression. |
| Development Compose | Fresh MySQL applied migrations 001–013 and used separate scoped database identities. Backend readiness returned HTTP 200. The Mailpit web inbox opened at `http://localhost:8025/`. |
| Browser registration and delivery | Registered an owner through the app, saw the matching email in the Mailpit inbox, and opened its verification link. The form was prefilled and the address-bar fragment cleared. Login returned HTTP 403 before verification. Clicking **Verify Owner Email** activated the owner, and normal sign-in returned an `ACTIVE` session. |
| Real SMTP API smoke test | Registration returned HTTP 201 with a pending owner. A single email reached Mailpit, no token appeared in the registration response, and the same link could not be used a second time. A cooldown request and a request for an unknown email returned identical HTTP 202 responses. The verified owner could sign in. |
| SMTP outage and resend | Stopped only the isolated Mailpit service. Registration still returned HTTP 201, reported the delivery failure, and left login blocked. After Mailpit restarted and the cooldown passed, concurrent resend requests delivered exactly one email. The owner verified and signed in. |
| Stored token and expiry | A separate synthetic owner's emailed token matched the stored SHA-256 digest and its initial lifetime was 24 hours. After aging that QA token to its past expiry, verification returned HTTP 400 and the owner stayed pending. |
| Production separation and diagnostics | Production Compose rendered with synthetic external SMTP settings and no Mailpit service. The QA log scan found the generic delivery-failure warning and no verification URL in backend logs. Production SMTP verification was limited to configuration rendering. |
| Source checks | `git diff --check` and Node syntax checks passed. Setup and the browser workflow are documented in the README. |

The [integration smoke test](tests/integration/mailpit_verification_qa.cjs) supports the normal workflow and explicit outage and recovery phases. Test scope was owner verification. Password-reset and employee-invitation browser flows were outside the end-to-end checks. The existing services and databases were left in place.
