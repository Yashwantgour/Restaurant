# RestroCloud Enterprise UI 2.0

This release builds on the supplied complete Restaurant source with Premium UI v1.
It is an incremental frontend enhancement, not a React rewrite. It covers all ten
existing portal pages and does not modify the C++ backend, API business logic,
database schema, migrations, authentication, QR tokens, WebSocket handling,
billing catalog, subscription entitlements or application JavaScript.

## Highlights

- Consistent desktop/tablet/mobile visual system with redesigned app shell,
  cards, navigation, login forms, tables, buttons and theme tokens.
- Light/dark theme uses the existing local presentation preference.
- Ctrl+K / Cmd+K navigation palette on staff portals, with section search,
  arrow keys, Enter and Escape (navigation only; permissions are enforced as before).
- Desktop focus (hide/show sidebar) and mobile collapsible menu.
- Owner shortcuts and order status breakdown derived only from rows actually
  presented in Recent Workspace Orders, not full historical analytics.
- Waiter dining-table status filter and visible/total table count.
- Kitchen fullscreen control on supported browsers; larger ticket touches.
- Improved reports, plan cards, public menu, checkout and platform admin styling.
- No remote assets or new runtime dependencies.

## Existing Windows/Docker deployment — recommended update

1. Extract this ZIP to a **separate directory**. Do not overwrite the existing
   project or copy its Compose, .env or billing-catalog files.
2. In PowerShell, navigate to the extracted `Restaurant` folder and run:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\scripts\install-enterprise-ui.ps1 -TargetRoot "C:\Users\HP\OneDrive\Desktop\Restaurant"
   ```

   The installer checks the uploaded Premium v1 file hashes and the release
   hashes, makes a backup, and changes **only 12 presentation files**. If any
   source or target hash differs, stop and request a merge; do not force it.

3. Return to the existing project and rebuild only the backend image:

   ```powershell
   Set-Location "C:\Users\HP\OneDrive\Desktop\Restaurant"
   docker compose build backend
   docker compose up -d --no-build --no-deps backend
   docker compose ps
   Invoke-RestMethod http://localhost:8080/api/v1/health
   ```

   Stop on an error. Use your configured backend URL if different. No DB
   migration, catalog preparation, container volume removal, or fresh setup is
   needed. Hard-refresh (Ctrl+F5) after deployment.

## Rollback

Run from the extracted release; use the actual backup path printed by the
installer and the existing project root. The rollback preflights file hashes
and refuses to overwrite later modifications.

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\rollback-enterprise-ui.ps1 -TargetRoot "C:\Users\HP\OneDrive\Desktop\Restaurant" -Backup "ACTUAL_BACKUP_PATH"
```

Rebuild and restart only backend using step 3. Keep the backup until QA passes.

## QA and limits

The Node mock DOM test covers theme, persistence, desktop sidebar focus,
mobile menu, active section, owner breakdown and waiter filter. Run:

```powershell
node .\tests\ui\test-premium-ui.cjs
```

A separate Playwright browser script serves ONLY the bundled frontend on
loopback, uses synthetic layout rows in test memory and never connects to a
real account or database. Install Playwright as an optional local QA tool, then
run `node tests/ui/test-enterprise-browser.cjs`. It checks 1440 and 390px
layouts, captures screenshots in an OS temporary folder, tests theme state,
navigation palette and controls. A runnable Chromium executable is required.

The execution environment had a Chromium wrapper but no underlying binary,
and no Docker or Windows PowerShell. Browser screenshots, actual installation,
real backend flows and visual accessibility verification remain unverified.
Before production, test sign-in, OTP, QR ordering, kitchen updates, waiter
status, payment/refunds/receipt print, plan lock and quota, analytics,
subscription switches and platform admin on an existing QA restaurant.

Interactive floor-plan editing, image-based menu management, new POS ordering,
new chart data, new backend entities, and role-specific redesign beyond the
existing console features are not introduced in this release.
