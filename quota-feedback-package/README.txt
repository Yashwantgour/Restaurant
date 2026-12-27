Owner quota and form feedback update
Requires Restaurant-order-cancel-update.zip already applied.
Run from the Restaurant project root: powershell -ExecutionPolicy Bypass -File .\quota-feedback-package\apply-quota-feedback-update.ps1
Then docker compose build backend billing_catalog; docker compose up -d --no-build backend.
No migration or database changes. Existing quotas remain enforced by backend.
Test adding sixth employee on Free plan, check inline error, preserved inputs, and plan link.
