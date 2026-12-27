Restaurant SaaS - Email OTP Password Reset (migration 016)
=========================================================
This update is based on the deployed source through migration 015 and the KDS fix.
It does not change any order, payment, refund or kitchen source files.

Install from C:\Users\HP\OneDrive\Desktop\Restaurant:
1. Extract this ZIP into .\password-otp-package.
2. powershell -ExecutionPolicy Bypass -File .\password-otp-package\apply-password-otp-update.ps1
3. powershell -ExecutionPolicy Bypass -File .\scripts\prepare-password-otp-catalog.ps1
   This starts isolated disposable MySQL and checks every existing catalog pin.
4. docker compose build backend billing_catalog
   Do not proceed unless the build and included C++ tests pass.
5. powershell -ExecutionPolicy Bypass -File .\scripts\apply-password-otp-db.ps1
   This stops backend/catalog, makes a MySQL backup, applies migration 016 using
   the migration account, and grants only INSERT/UPDATE on the new OTP table to
   the existing billing account. Root password is requested without echo.
6. docker compose up -d --no-build backend
7. Invoke-RestMethod http://localhost:8080/api/v1/health

If any command fails, stop and share its output, excluding passwords and OTPs.
Do not delete volumes, reset the database or restart an old image after migration.

QA:
- Open http://localhost:8080/#forgot-password and use a VERIFIED test staff email.
- Click Send Email OTP. In local development, check Mailpit on port 8026
  (or the actual configured port from docker compose ps).
- The email should contain a six-digit OTP. Enter it, set and confirm a new password.
- Sign in with the new password. Old password and previously used OTP must fail.
- For another test, deliberately enter five wrong codes; the original code must fail.
- A new code can be requested after 60 seconds, at most 5 per account per one-hour
  window. A resend invalidates the previous OTP. Expiry is 10 minutes.
- Unknown/pending/suspended users get the same generic request message.
- Existing refresh tokens are revoked after reset; already issued access JWTs
  may remain valid until their configured expiration.

Mailpit catches development email, not actual public email delivery. Real email
requires a working production SMTP configuration. The old password reset link/token
API has been replaced by the email + otp + newPassword API; verification and employee
invitation endpoints are unchanged. This is not a two-factor login requirement.
