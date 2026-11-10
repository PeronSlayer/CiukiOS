# fx-owned-dialogs: native dialogs are separate owned top-level windows (Windows 98 model), whole-class audit

- **Written:** 2026-11-10 09:35 by the lead. **Base:** `wt/beta-img34it` (worktree `../CiukiOS-wt-fx-owned-dialogs`).
- **Owner report (2026-11-10, T23):** every child window, for example the Control Panel's dialogs, stays
  confined inside its parent window. The owner had already asked for the graphical window behaviour to be
  checked and to be clean and logically correct. This is a defect of the whole class, not of one applet.
- **Cause found by the lead:** `apps/libdeskui/dialog.c` says "Modal dialogs drawn inside the client
  window": message box, input box, file open/save, progress, property sheets (`du_property_sheet`), form
  dialogs, and probably every applet's sub-dialog are drawn into the opener's surface and clipped by it.
  The desktop protocol already carries an owner on CREATE and owner ordering (`apps/desktop/protocol.h`,
  `DESK_V3_ORDER_OWNER`), used by the Win32 side (`sdk/win32/user32/dialog.c`, `propsheet.c`).

## Required behaviour (research and record the Windows 98 references first)

Windows 98 / Win32 window model, as documented by Microsoft (CreateWindowEx owned windows, DialogBox,
MessageBox, PropertySheet, GetOpenFileName, "Window Features: Owned Windows", z-order, activation,
modal loops) and observed in Windows 98:

1. A dialog, message box, property sheet, file dialog, form or progress window opened by a native program
   is a **separate top-level window owned by the opener**: its own frame, title bar, caption buttons as
   Windows 98 (Close, and "?" where the original has it), movable anywhere on the screen, **never clipped
   by the owner**, initially centred on the owner (clamped to the work area).
2. An owned window is always above its owner in z-order, is hidden when the owner is minimized and
   restored with it, and is destroyed with it. It has **no taskbar button** of its own.
3. **Modal:** the owner is disabled while the dialog is open: clicks on the owner beep/flash the dialog and
   activate it; Alt+Tab and the taskbar button bring the dialog forward. Modeless dialogs (Find, Replace,
   tool windows) stay usable together with the owner.
4. Nested dialogs (a dialog opening another one: Display Properties > Advanced > ...) chain the ownership.
5. Keyboard: Tab/Shift+Tab, Enter = default button, Esc = Cancel, Alt+accelerators, focus returns to the
   control that opened the dialog when it closes.
6. The same applies to every native program: Control Panel and all applets, Files, CiukNote, WordPad,
   Paint, accessories, system tools, Setup's own dialogs where they are windows, the desktop's own
   dialogs (Run, Shut Down, properties sheets). Win32 programs already create owned windows; check that
   their behaviour matches points 1-5 too and fix the shared desktop side if not.

## What to do

1. Inventory every in-window dialog/sub-window in `apps/` (libdeskui and per-program) with file:line.
2. Implement owned top-level dialogs in libdeskui on the existing protocol (one surface per dialog
   window, its own event routing, modal disabling of the owner), keeping the existing `du_*` API so the
   programs change as little as possible; convert every inventoried site.
3. Desktop side (compositor/window manager): owner z-order, minimize/restore with the owner, no taskbar
   button for owned windows, modal activation redirect, centring and clamping.
4. Host tests: the libdeskui and desktop host suites, plus new tests for ownership, z-order, modality,
   minimize/restore, keyboard and centring; host-rendered screenshots of a Control Panel applet with a
   dialog dragged outside its owner, in `build/codex/fx-owned-dialogs/`.
5. Italian and English texts unchanged; the l10n lint stays at zero.
6. No QEMU, no image builds, no commits. Report `build/codex/fx-owned-dialogs.md` (inventory, research
   links, design, changes, tests, screenshots).
