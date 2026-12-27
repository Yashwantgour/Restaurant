RESTROCLOUD PREMIUM UI UPDATE — v1
===================================
Works as a presentation layer for the existing Restaurant project.
Includes all ten pages: portal, owner, kitchen, waiter, cashier, customer,
inventory, reports, subscriptions, and platform admin.
Design: forest green, neutral surfaces, compact sticky desktop sidebar,
collapsible mobile navigation, responsive cards, tables and forms, light/dark
mode, visible focus states, reduced-motion preference. Theme preference is
stored locally using a separate UI-only key. Existing print CSS retained.
No external assets, fonts or dependency downloads are required.

This package does NOT modify application JS, backend, database, API endpoints,
auth, QR processing, WebSockets, or subscription logic. It adds two shared
assets and two head references to the existing pages. There is no migration.

INSTALL (Windows PowerShell, in Restaurant project root)
  powershell -ExecutionPolicy Bypass -File .\premium-ui-package\apply-premium-ui.ps1
  docker compose build backend billing_catalog
  docker compose up -d --no-build backend
  Invoke-RestMethod http://localhost:8080/api/v1/health
Hard-refresh the browser (Ctrl+F5). Stop if a command fails.

The installation preflights all pages, refuses an already installed UI, makes
a timestamped backup, and records the installed hashes. On install write error
it attempts to restore originals.

ROLLBACK
  powershell -ExecutionPolicy Bypass -File .\premium-ui-package\rollback-premium-ui.ps1 -Backup .\.premium-ui-backup-YYYYMMDD-HHMMSS
Use the actual backup path shown at installation. Script refuses rollback if
any installed file was later modified. Rebuild both Docker images and restart
backend to deploy the restored UI. No database restore is required.

VALIDATION
Node mock DOM regression passes for theme, theme storage, link, mobile menu
and active section. Static check on reconstructed project confirms the 10
pages retain all original IDs, form IDs and script references. JS syntax and
CSS balance checked. Real Chromium could not launch in the build environment
(missing browser binary). Visual screenshot inspection, PowerShell execution,
live Docker build and end-to-end UI/API testing remain to be done locally.

Smoke test: 1440px desktop, 390px mobile; check all pages, light/dark mode,
mobile menu, sign-in, OTP/reset, QR customer order, KDS and waiter status,
cashier checkout and print, locked Free modules, subscription switch and
Super Admin feature controls. Use existing QA restaurant and test accounts.
