# fx-os-mdi: finish keyboard access to MDI window menus

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-mdi`, branch `wt/fx-os-mdi` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 7, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 7: finish keyboard access to MDI window menus

**Inventory rows:** WM-15. **Verified state:** substantive partial; MDI itself is implemented.

**Evidence:** `sdk/win32/user32/menu.c:1299` rotates bar selection for Left/Right but does not issue WM_NEXTMENU. `sdk/win32/user32/mdi.c:829` and `:943` already implement the frame/child responses. `docs/design/win32-mdi.md:205` describes the missing sender and full-window-only child drags. `tests/host/win32/user32/mdi_test.inc:944` calls the existing activation/keyboard/menu tests. Later `fx-mdi-report.md:130` leaves precisely this boundary-navigation gap; fx-winpos fixes WM_MOVE and does not close it.

**Implement:** emit and honor WM_NEXTMENU at the menu-bar/system-menu boundary, including transitions through an active unmaximized MDI child's system menu. Deliver notifications to the returned window, restore menu state after cancellation or destruction, and retain maximized merged-menu behavior. Make child move/size respect the already selected full-window-versus-outline policy, including keyboard move cancellation. Do not reimplement MDICLIENT or Ctrl+F4/F6.

**Windows behavior/source:** Microsoft [WM_NEXTMENU](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-nextmenu) defines the return menu/window contract. Resource Kit Appendix G (`wrkappg_1.htm`) supplies window-menu and MDI keyboard expectations.

**Host tests:** actual keyboard traversal frame bar → child system menu → frame system menu in both directions; custom application override, maximized/minimized children, child destruction in callback, Escape/F10 restoration, and outline/full-window move cancel/commit. Extend the production USER/MDI replay rather than only calling DefFrameProc directly.

**Size:** M. **Files/ownership:** `sdk/win32/user32/menu.c`, `mdi.c`, `childframe.c`, USER menu state helpers, `tests/host/win32/user32/mdi_test.inc` and USER tests.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-mdi-report.md`.
