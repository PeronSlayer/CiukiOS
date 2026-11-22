# fx-nestdlg — nested modal dialogs in libdeskui for every native program (2026-11-22 18:20)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-nestdlg (branch wt/nestdlg, integration head).
No commits, no git commands that change the index or history, no QEMU, no image builds (the lead runs them).

## Problem

libdeskui (apps/libdeskui: dialog.c, widgets.c, internal.h `du_dialog_active`, deskui.h `enum du_dialog_kind`) keeps one
dialog per program (`u->dialog`), so a dialog cannot open another dialog. Windows 98 programs do this everywhere: a
Properties sheet opens "Confirm Attribute Changes", Display Properties > Appearance opens Advanced, Save As opens an
overwrite confirmation, a Font dialog opens Color, a progress window opens an error box. Today native programs work
around it (fx-ntfswrite had to put the folder confirmation as a checkbox in the sheet). Since fx-owned-dialogs every
dialog is a separate top-level desktop window when the desktop glue is present (du_window_open).

## Work

1. Research the Windows 98 modal model: DialogBox/MessageBox nesting, the owner is disabled while its modal child runs
   and re-enabled and re-activated when it closes, focus returns to the control that had it, Alt+Tab/taskbar show the
   topmost modal, a click on a disabled owner flashes the modal (FlashWindow / MessageBeep), Esc/Enter go to the
   innermost dialog, modal loops nest (EndDialog of the inner one returns to the outer loop). Record sources in
   docs/validation/fx-nestdlg.md.
2. Implement a dialog stack in libdeskui (bounded depth, as deep as real programs need — at least 4), each level a real
   owned modal window with the behaviour above, in both the desktop-glue path and the embedded/host-render path. Keep
   the existing single-dialog API source-compatible for every current caller.
3. Use it where native programs need it now: Files Properties "Confirm Attribute Changes" for folders (radio buttons
   "Apply changes to this folder only" / "... to this folder, subfolders and files", replacing fx-ntfswrite's checkbox:
   coordinate through the lead if that code is not on the integration line yet), overwrite confirmations in Save As,
   errors raised from a progress window, and audit the other programs for workarounds of the single-dialog limit
   (list them, convert each).
4. Host tests: nesting/close order, focus return, input routing to the innermost dialog, disabled owner, Esc/Enter,
   memory of a 4-deep stack, every converted program; golden frames reviewed by eye; desktop, deskui, Files, l10n
   suites; native-layout classification of new files. Report build/codex/fx-nestdlg-report.md.
