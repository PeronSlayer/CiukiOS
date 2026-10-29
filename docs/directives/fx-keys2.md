# fx-keys2: context-menu key in text fields and Win32, Print Screen of exclusive Win32 screens (KB-8, KB-10, CB-7)

- **Written:** 2026-10-29 13:58 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-keys2`, branch `wt/fx-keys2` from `main`.
- **Inventory:**
  - KB-8 is missing Shift+F10 and the Application key in text fields, and Win32 `VK_APPS`;
  - KB-10 and CB-7 are missing "exclusive Win32 framebuffer capture".

## Required behaviour

Research the Windows behaviour on Microsoft Learn first: `WM_CONTEXTMENU` generation from the keyboard (lParam `-1`), `VK_APPS`, the edit control's context menu, and Print Screen with DirectDraw exclusive mode. Record it in the relevant design notes.

1. **Native text fields** (`libdeskui` edit and text area):
   - Shift+F10 and the Application key open the standard edit context menu (Undo, Cut, Copy, Paste, Delete, Select All), placed at the caret.
   - The right mouse button opens the same menu.
2. **Win32.**
   - The keyboard sends `VK_APPS` (scan code E0 5D) with `WM_KEYDOWN`/`WM_KEYUP`.
   - `DefWindowProc` turns Shift+F10 and `VK_APPS` into `WM_CONTEXTMENU` with lParam `-1`.
   - The EDIT class shows its standard context menu for it, as Windows does; check the existing Win32 EDIT implementation and the reused comctl32 paths.
3. **Print Screen during exclusive Win32 full screen** (DirectDraw exclusive or a full-screen OpenGL program):
   - Print Screen copies the presented frame (the primary surface as last flipped) to the system clipboard as a DIB, through the existing capture path.
   - Alt+Print Screen copies the same frame.
   - The capture must not stall the game: copy once, outside the present path.

## Tests

- Host tests for each item: native menus by keyboard and mouse, the `WM_CONTEXTMENU` sequence and the EDIT menu commands, and a DirectDraw exclusive-mode frame captured to the clipboard with its pixels checked.
- Update the inventory rows.
- Run the affected host tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-keys2-report.md`.
