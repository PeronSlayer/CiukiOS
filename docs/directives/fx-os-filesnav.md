# fx-os-filesnav: complete Explorer's functional navigation surface

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-filesnav`, branch `wt/fx-os-filesnav` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 2, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 2: complete Explorer's functional navigation surface

**Inventory rows:** FM-5, FM-7, FM-10, FM-37. **Verified state:** partial / missing.

**Evidence:** `apps/files/app.c:364` lays out the toolbar, `:379` unconditionally allocates the folder-tree pane, and `:420` allocates the status bar. `:3288` builds the existing menus; `:3311` creates Places and Folders. There is no Files Favorites menu or independent Open/Explore presentation choice. `docs/design/file-operations.md:3` records the current navigation/selection work. `tests/host/desktop/files_navigation_test.c:129` onward proves Back/Forward history, address editing and column persistence, not missing bar visibility or keypad expand-all. The navigation completion described in the inventory does not close these rows. `integ-beta-report.md:85` records launcher fixture integration, not an Explorer-tree completion. The shell already has a Favorites folder (`apps/desktop/customize.h:8`); do not invent a second unrelated store.

**Implement:** distinguish Open (folder content) and Explore (folder tree); provide functional Explorer Bar, toolbar/address/status visibility switches and persistent per-user choices. Implement tree keypad +, minus and * with bounded asynchronous expansion, collapse and cancellation, retaining F6 pane traversal. Add a Files Favorites menu using the existing favorites/shortcut machinery, including add/organize/open-folder actions. Add Computer entries for existing Control Panel, Printers and Scheduled Tasks launchers. Dial-Up Networking and mapped drives stay excluded.

**Windows behavior/source:** Resource Kit Appendix G, “Shortcuts for Objects, Folders, and Windows Explorer” (`wrkappg_1.htm:213`, `:244`, `:248`, `:252`) defines pane cycling and tree expansion keys. Ch. 6 (`wrkc06_2.htm`) supplies the Explorer customization context. Preserve Ciuki's approved shell layout and portrait.

**Host tests:** extend `test_files_navigation` with Open/Explore launch parameters, visibility/reopen persistence, F6 after hiding a pane, keypad commands on deep/empty/changing trees, cancellation, Favorites profile isolation and missing-target errors, and each Computer launcher. Compare incremental and full redraw during expansion and resize.

**Size:** M. **Files/ownership:** `apps/files/app.c`, `app.h`, `files.c`, `navigation.inc`, native tree dispatch in `apps/libdeskui/controls.c`, navigation/UI fixtures. Keep all Files navigation/menu changes together; item 3 owns the operation engine.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-filesnav-report.md`.
