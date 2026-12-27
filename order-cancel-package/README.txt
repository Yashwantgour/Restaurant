Restaurant SaaS - Owner/Manager Order Cancellation
==================================================
Based on the latest deployed OTP update (migration 016). Existing OTP login link,
KDS fix, refund approval, catalog pins and DB grants are preserved.

1. Extract the ZIP into .\order-cancel-package.
2. From C:\Users\HP\OneDrive\Desktop\Restaurant run:
   powershell -ExecutionPolicy Bypass -File .\order-cancel-package\apply-order-cancel-update.ps1
3. docker compose build backend billing_catalog
4. docker compose up -d --no-build backend
5. Invoke-RestMethod http://localhost:8080/api/v1/health

No migration or catalog regeneration is required. The apply script checks all
base hashes before copying and saves the original files in a timestamped backup.

Open /owner/ and refresh. Under Recent Workspace Orders, Owner and Manager
accounts see Cancel Order for unpaid PLACED or ACCEPTED orders. Older eligible
orders are also included. Click Cancel Order, enter reason, then confirm or
keep order. The server rechecks payment status under the existing order lock.
Operational cancellation is NOT a payment refund. Existing online pending
payment reconciliation behavior is unchanged. Paid, partial and refunded
orders cannot undergo this operational cancellation.

QA: Use existing accepted unpaid test order, confirm cancellation, check order
status CANCELLED, reason in history/report, stock restoration and KDS removal.
Never cancel a real customer's order purely for testing.
