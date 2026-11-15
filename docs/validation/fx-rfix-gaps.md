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

Host evidence, finding-to-test mapping and remaining integration work are in
`build/codex/fx-rfix-gaps-report.md`. No image, QEMU or hardware evidence is claimed.
