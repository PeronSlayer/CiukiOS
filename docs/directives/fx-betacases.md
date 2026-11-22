# fx-betacases — missing beta acceptance cases (bundled uninstall, Win16) and inventory hygiene (2026-11-22 23:55)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-betacases (branch wt/betacases, integration
head). No commits, no QEMU, no image builds (the lead runs QEMU). Beta items 9, 12 and the inventory hygiene of
build/codex/beta-gap-audit-2026-11-22.md (in the main checkout) — read its sections 2, 3 and 6. Not part of tonight's
package: the lead merges this after upd12o.

1. acc-uninstall-bundled (tests/suites/acc-t23.json, today `pending`): implement the case — uninstall one bundled
   freeware/shareware game of the image through the installed-programs manager (Add/Remove Programs) as a user does,
   check its files, shortcuts and registry/uninstall records are gone and the rest of the system untouched, then the
   cases that already exist for DOS/Win32 uninstall as reference (acc-uninstall-dos, -dos-custom, -win32). Records the
   runner can wait on; host tests of the case schema (acceptance.py validate).
2. Win16 on the canonical image: an acceptance case that installs and runs a 16-bit program with a 16-bit installer
   available on the image or as a lead-owned medium (find one in the fixtures: tests/win16, sdk/win16 samples, the
   inst16 fixtures), with records for the installer finishing, the program window and a clean exit.
3. Inventory hygiene of docs/design/os-feature-inventory.md: remove the duplicate rows (W32-2 x2, W32-3 x3, W32-4 x2,
   W32-5 x2, AX-17 x2) keeping the newest evidence in one row each, fix the XF-1..XF-6 column slip, DOS-8 vs FM-22
   inconsistency, line ~629 "Win16 (after beta)" (owner decision 2026-11-05: Win16 is in the beta), regenerate the
   summary table so its counts match the rows, and record the owner decisions of 2026-11-22 (D1-D5: GPU families not
   blocking, QEMU twins accepted as second PC, purpose-built LAN tests only, the 9 exclusions + BT-15 confirmed) in the
   inventory header. scripts/test/area_selftest.py must still validate (every row exactly once).
4. Report build/codex/fx-betacases-report.md with the QEMU commands for the two cases.
