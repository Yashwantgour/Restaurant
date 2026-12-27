Subscription plan feedback update. Requires the password OTP update already applied.
Run from Restaurant project root: powershell -ExecutionPolicy Bypass -File .\subscription-feedback-package\apply-subscription-feedback-update.ps1
Then docker compose build backend billing_catalog; docker compose up -d --no-build backend. No database migration.
Plan switching continues to use the existing server-side usage checks. Cancel to Free retains its existing separate cancellation behavior; do not use it as a downgrade quota test.
