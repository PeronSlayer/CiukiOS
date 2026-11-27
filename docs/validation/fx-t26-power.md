# fx-t26 power shutdown

Research checked on 2026-11-06; implementation and host evidence are recorded
in `build/codex/fx-t26-power-report.md`.

The img26 restart capture, BOOT1.LOG 1409–1427, agrees end-session before
cleanup reports `-11`; the forced reboot still reports `storage=pending`.
BOOT.LOG 847–866 agrees shutdown before the background image hash finishes
54,607,872 bytes in 24,227 ms. No orderly power request precedes that result.

The desktop has a 16-thread process limit. The UI and twelve startup workers,
media, Win32 restart polling and the Win32 storage broker occupy all 16 slots.
Its persistent launcher can service
shutdown control work without allocating another thread. Route cleanup, registry
flush and the orderly power call through that existing worker, leaving input and
rendering on the UI thread. Keep the existing resource limits and terminal
storage/device/provider ordering.

Cancel optional image verification when the desktop commits end-session, before
waiting for programs or launching cleanup. This is a nonblocking cancellation
request; the existing storage preflight still waits for the reader to release its
handles before marking volumes clean. A cancelled desktop shutdown restores
pending verification independently of game-removal and storage-preflight holds.

Primary sources:

- Microsoft Windows 98 Resource Kit, local read-only `build/rskt/wrkc10_1.htm`,
  “Overview of Disks and File Systems”: an improper shutdown runs real-mode
  ScanDisk at the next start. `wrkc27_2.htm`, System File Checker: verification
  is an on-demand maintenance operation. No private source text is copied here.
- [Microsoft WM_ENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession):
  a committed session may end once applications finish processing the message.
- [Microsoft ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex):
  orderly shutdown flushes file buffers before the terminal power action.
  This current API documentation supports the session/buffer contract only;
  its NT privilege and service architecture are not adopted as Windows 98 behavior.
- [OpenBSD pthread_create](https://man.openbsd.org/pthread_create.3):
  resource or per-process thread exhaustion returns `EAGAIN`. Ciuki's own
  `proc_thread_prepare` and `cp_job_start` establish the actual `-11` path;
  the external reference is a check of the library error convention.

Call 73 adds `CIUKI_POWER_END_SESSION` (11) and
`CIUKI_POWER_CANCEL_END_SESSION` (12), without changing any record layout.
They use the existing orderly power authority (live desktop, Setup, or the
fixed LOGON roles). They request or undo the optional-maintenance hold only;
neither performs disk I/O or enters firmware. Both return `EBUSY` while a
power operation is running or irreversible progress is latched. The storage
preflight's own stop/resume cannot undo the desktop hold; only Cancel does.

Physical reset and soft-off still require the lead's integrated image trial.
