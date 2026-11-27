# Integrated desktop gap review fixes

Directive: `docs/directives/fx-rfix-gaps.md`; reviewed findings:
`build/codex/reviews/fx-gaps-a-review-0510.md`. Research checked on
2026-11-15 after `date -Iseconds` returned `2026-11-15T05:30:20+01:00`.

Primary references checked before implementation:

- Microsoft [SetWinEventHook](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook),
  [NotifyWinEvent](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-notifywinevent),
  and [UnhookWinEvent](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-unhookwinevent):
  thread/process filtering, ordered asynchronous delivery, application callbacks,
  synchronous in-context callbacks and registration-thread ownership. Both callback
  paths must suspend and restore the full recursive USER lock, as WNDPROC does.
- Microsoft [IsWinEventHookInstalled](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-iswineventhookinstalled):
  false positives are allowed, false negatives are forbidden. Until the broker
  exposes an exact global query, conservatively report possible subscribers.
- Microsoft [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
  and [ACCESSTIMEOUT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-accesstimeout):
  persist flags and the complete DWORD millisecond duration. Keep the legacy
  seconds line valid for its existing bounded parser; the milliseconds line
  preserves the exact duration in desktop.cfg and .acw files.
- Microsoft [Windows Interface Guidelines, February 1995 preliminary edition](https://www.ics.uci.edu/~kobsa/courses/ICS104/course-notes/Microsoft_WindowsGuidelines.pdf):
  numeric Alt input is text, and common file dialogs integrate object operations.
  Committed text must not match a menu item's absent (zero) accelerator.
- Microsoft [Open and Save As dialog boxes](https://learn.microsoft.com/en-us/windows/win32/dlgbox/open-and-save-as-dialog-boxes):
  Explorer-style pickers expose Explorer-like interaction. Owner's read-only
  Resource Kit `build/rskt/wrkappg_1.htm`, object shortcuts table (F2, Delete,
  Shift+F10), supplies the period keyboard baseline.
- Owner's read-only Resource Kit `build/rskt/wrkapph_5.htm:49–59`: floating
  accessibility status, sizes and modifier/button feedback. A status update must
  preserve the foreground window, menus, held keys and display/pointer leases.

The channel message keeps its 288-byte layout. Offset 28, previously reserved,
becomes kernel-authenticated sender_tid. Senders must supply zero for both sender
identity fields. The accessibility broker rejects absent or mismatched emitter
TIDs; clients cannot choose another process's TID to bypass hook filters.

Integration on wt/beta-img52 (merge with fx-gaps-b D05, 2026-11-15). Both
branches had added Open/Save item actions independently; the merge keeps one
implementation. The M02 menu (`file_context`, `file_item_begin`,
`file_item_accept`, Properties, New Folder, views) replaces the D05
`file_action`/`file_action_accept` pair and its four-item menu. The public
fields keep the fx-gaps-b names `rename_item`, `remove_item` and
`operation_ctx` at offsets 52/56/60 (ABI oracle rows unchanged), with POSIX
defaults. Folded in from D05: the control-character and 765-byte name checks,
the source full-path overflow refusal, plain Delete (as well as Shift+Delete)
and the refresh that keeps the typed filter, the scroll position, every
selected name and the virtual My Computer view. Folder deletion keeps D05's
tree removal, which does not follow links. The prompt follows the Windows 98
Confirm Folder Delete wording, "and all its contents". It still says the
action is permanent because the picker has no Recycle Bin path, and No is
the default.

Host evidence, finding-to-test mapping and remaining integration work are in
`build/codex/fx-rfix-gaps-report.md`. No image, QEMU or hardware evidence is claimed.
