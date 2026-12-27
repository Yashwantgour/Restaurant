Subscription repository lock fix (MySQL 8). No migrations or grants.
Cancel and renew lock only subscriptions and read the global plan catalog separately. Cancel-to-Free checks quotas before any write, matching Switch-to-Free behavior.
Apply in Restaurant project root, then docker compose build backend billing_catalog; docker compose up -d --no-build backend.
Test: keep 7 employees; Cancel to Free must reject with quota conflict, no SQL 1142. Renew Paid Plan should extend expiry. Reduce unused QA accounts to 5 and test cancellation (do not remove actual staff).
Static source checks performed; C++ build, actual MySQL behavior and concurrent quota operations not tested here.
