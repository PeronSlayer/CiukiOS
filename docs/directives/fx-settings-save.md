# fx-settings-save: every Control Panel setting saves for a standard user session (per-user like Windows 98/XP), whole-class audit

- **Written:** 2026-11-10 10:40 by the lead. **Base:** `wt/beta-img34it` (worktree `../CiukiOS-wt-fx-settings-save`).
- **Owner report (2026-11-09 and 2026-11-10, T23, photo):** after changing the theme and pressing Apply,
  settings are not kept. Display Properties > Themes shows "The theme sound scheme could not be saved."
- **Cause found by the lead:**
  - `apps/control/app.c:258` `cp_display_store` stops at the sound scheme step, before the theme's other
    settings are written;
  - `apps/control/main.c:626` `save_sounds` → `sound_save_at(&s, REG_DIRECTORY)`
    (`apps/desktop/sound_storage.c:42`) writes `/System/Registry/sounds.cpl` and imports it into the
    machine `Desktop` hive. A logged-on user (CiukiUser) may not write `/System/Registry` under the
    kernel-enforced roles (sec-user), so it fails.
  - In Windows 98/XP the sound scheme is per user (`HKCU\AppEvents\Schemes`), like the appearance,
    wallpaper, pointers, screen saver and icon sizes a desktop theme sets.

## What to do

1. **Research and record:** which Windows 98/XP Control Panel settings are per user (HKCU) and which
   are per machine (HKLM, administrators only). Microsoft documentation and the Windows 98 Resource Kit
   (local copy in `build/rskt/`, never committed).
2. **Audit every Control Panel applet and every desktop setting writer** (`apps/control`,
   `apps/desktop`, `apps/libdeskui`, `sdk/libciuki`, registry helpers). For each:
   - list what it writes, where, and with which rights;
   - mark the Windows class (user or machine);
   - say whether a standard user session can save it today.
   Report this as a table with file:line.
3. **Fix the class:**
   - per-user settings go to the user's profile (`CIUKI_PROFILE_SETTINGS` / the per-user registry hive,
     whichever the repository already uses for HKCU), and every reader looks there first, then at the
     machine default;
   - this includes the desktop's sound player, the theme loader and the logon screen where relevant;
   - machine settings keep their administrator-only path through the existing SYSTEM setting service
     (sec-sysvc2 pattern), with the Windows-style message when a non-administrator tries;
   - a partial failure never leaves the user thinking the settings were applied: Apply writes
     everything it can, reports exactly what failed, and the theme's own settings are not lost because
     one item failed;
   - migrate any existing machine-level value to the per-user location on first read.
4. Host tests: a standard user session (no write right on `/System`) saving every applet's settings,
   then reading them back after a simulated logoff and logon; the theme Apply path end to end; the
   existing control, desktop and security suites green; l10n check and lint clean.
5. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-settings-save.md`.
