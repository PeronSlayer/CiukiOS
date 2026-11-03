# fx-beta-uninstall: Add/Remove Programs reaches every installed program

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-uninstall`, branch `wt/fx-beta-uninstall` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 10, 11, 25, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 10: Discover DOS installs outside C:\GAME

**Blocks:** B4 every installed DOS program. **Type:** implementation.

**Evidence:** `src/kernel/vm/dos_titles.h:12` fixes the only inventory root to `GAME`; `src/kernel/vm/dos_titles.c:81` and `:94` look up that one folder. `apps/control/programs.c:466` reconstructs only `dosc:C:\GAME\<name>`. Original installers choosing a root-level or different directory are consequently invisible to this DOS inventory.

**Implement:** register actual DOS installation roots/owned files during the installation workflow, including user-selected paths, and use that metadata for discovery/removal. Preserve base/system exclusion, own-user journal isolation and atomic commit; do not recursively guess that every executable-bearing folder is disposable.

**Primary sources:** Windows 98 Resource Kit ch. 25 application configuration, original installer directory behavior; [Microsoft uninstall registration](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key) is a metadata precedent, not an MSI requirement.

**Host proof:** installs at root, nested/custom paths and shared-parent paths; list/remove only their owned files; reboot, rollback/power-cut and other-user isolation. **Size:** M. **Runtime:** QEMU original DOS installer and removal; hardware persistence check.

## Audit item 11: Track programs without an uninstall command

**Blocks:** B4 every installed Win32/native program. **Type:** implementation.

**Evidence:** `apps/control/programs.c:434` disables removal when a Win32 entry lacks a command. The fallback filesystem discovery at `:471` scans only `/Games` and `/Programs`; arbitrary user-selected installation locations without an Uninstall key are not covered. Existing Windows behavior only promised registered uninstallers; the user's beta requirement is broader.

**Implement:** an install ownership manifest/registration path for installations without an uninstaller, including custom roots; offer a safe manager removal action for those owned files and shortcuts. Continue honoring an existing native uninstaller and protecting shared/system files. No arbitrary deletion of an inferred InstallLocation.

**Primary sources:** [Microsoft uninstall registry fields](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key), Windows 98 Resource Kit application setup model; CiukiOS must explicitly extend that model for B4.

**Host proof:** no-key install, DisplayName-only registration, custom drive/path, shared runtime retention, cancellation, read-only/in-use files and power-loss recovery. **Size:** L. **Runtime:** QEMU actual installation/removal; hardware durability confirmation.

## Audit item 25: Reach every installed program without removing another first

**Blocks:** B4 complete inventory/removal. **Type:** implementation.

**Evidence:** `apps/desktop/shell_link.h:31` fixes inventory capacity at 32. `apps/control/programs.c:439`, `:461`, `:483` discard overflow candidates; `:508` only reports `inventory_more`. `apps/control/app.c:2513` tells users to remove entries and refresh to see more. A full catalogue can hide a desired program, especially when protected entries consume slots.

**Implement:** bounded pagination/cursor or streaming enumeration and stable identity selection across Win32/native/DOS inventories. Keep protected entries visible without starving removable programs; no larger unbounded allocation is needed.

**Primary sources:** Windows 98 Resource Kit Add/Remove Programs inventory model; [Microsoft uninstall registration fields](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key).

**Host proof:** more than 32 mixed/protected/HKCU/HKLM entries, deterministic traversal, refresh while entries change, every removable entry reachable and selected identity preserved. **Size:** M. **Runtime:** QEMU Control Panel navigation/removal; hardware UI confirmation sufficient after model proof.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-uninstall-report.md`.
