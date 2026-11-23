# fx-xprocwin — USER32 queries and operations on other processes' windows, as Windows allows (2026-11-22 10:52)

fx-winerecord (merged in wt/beta-img53L 778630a60) found that production USER32 cannot query another process's windows:
GetDlgItem and GetWindowRect fail on a window owned by another process, so WinHelp (WINHLP32 driven by WinHelpA from
the calling program) and any program that inspects or arranges other programs' windows (installers waiting for a
dialog, automation, task switchers, accessibility tools, games finding a launcher) fail at that step. On Windows every
HWND is a system-wide handle: GetWindowRect/GetClientRect/GetWindowText(Length)/GetClassName/GetParent/GetWindow/
GetDlgItem/IsWindow/IsWindowVisible/GetWindowThreadProcessId/EnumWindows/EnumChildWindows/FindWindow(Ex)/
GetWindowLong(GWL_STYLE/EXSTYLE/ID, not the window procedure)/SetWindowPos/MoveWindow/ShowWindow/SetForegroundWindow
(with its rules)/PostMessage/SendMessage(Timeout) work across processes, with the documented exceptions (window
procedure and instance data, GetWindowText's no-WM_GETTEXT rule for other processes, UIPI does not apply to Windows 98).
Implement the cross-process window model the way Wine's win32u/server does (window tree and attributes held by the
window server — here w32srv/the desktop — with each process's USER asking it for windows it does not own), on the
existing protocol, with the kernel's access rules (same session; SECRET/sealed windows such as the logon and
credential UI never exposed). Host tests across two processes (H1 relay from fx-winerecord, and the production
w32srv fixtures), then make tests.host.win32.wine.test_help_deployment's whole-viewer case pass its USER32 part (the
CHM half needs the native NetSurf helper process in H1: implement that H1 feature too if it is contained, otherwise
report it). Model claude-opus-5-5, effort xhigh. Base wt/beta-img53L (778630a60). Worktree
~/Desktop/CiukiDEV/CiukiOS-wt-xprocwin. No commits, no QEMU, no image builds. Suites green (user32, dialogs, w32srv,
win32_broker, Wine help/installer suites), report build/codex/fx-xprocwin-report.md.

## Lead decisions on round 1 (2026-11-22 13:55) — round 2

Round 1 committed (06ba8e1b2). config/wine-upper.json left out of the commit (the canonical build refreshes core hashes).
1. Foreground lock: enforce Windows 98's rules (SetForegroundWindow allowed for the foreground process, the process that
   received the last input, a process started by the foreground one, and while the lock timeout has expired;
   otherwise flash the taskbar button; LockSetForegroundWindow/AllowSetForegroundWindow and
   SPI_GET/SETFOREGROUNDLOCKTIMEOUT), host tests; make sure shell launches (Start menu, Run, the self-test's shell-open,
   SSH START through the console bridge) still give the new program the foreground.
2. GWL_USERDATA and extra window bytes across processes: return them, as Windows 98 and Wine do (my directive was wrong).
3. WM_GETTEXT on another process's password edit: answered, as Windows 98 — accepted.
4. Drag publication latency 50/500 ms: accepted.
5. Also cover GetClassLong, GetLastActivePopup, GetNextDlgTabItem and WindowFromPoint for foreign windows.
6. The CHM half (native-process runtime in H1) becomes its own directive later.
7. Suites green, report.
