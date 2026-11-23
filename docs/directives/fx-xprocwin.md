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

## Lead decisions on round 2 (2026-11-23 01:20) — round 3

Round 2 committed; NOT in tonight's package (the foreground lock changes behaviour the trial machine has not seen; the
lead runs acc-t23 and the installer acceptance cases in QEMU on it first, after the package).
1. Keep LockSetForegroundWindow / AllowSetForegroundWindow (Windows 2000 exports; harmless, programs import them).
2. Confirmed: a program the user just launched may activate over an open Start menu; Task Scheduler launches get no
   foreground right.
3. Mirror the two SPI foreground values to HKCU\Control Panel\Desktop (ForegroundLockTimeout, ForegroundFlashCount) as
   Windows keeps them.
4. A refused SetActiveWindow: implement Windows' behaviour (activation within the program's own thread / its own
   windows without taking the foreground) instead of returning NULL.
5. Keep the 500 ms bound for cross-process instance data.
6. Close the remaining gaps: a background program's shell-open or Win32 launch request gets no foreground right;
   programs' own Win32 menus count as "menus active"; WindowFromPoint with the display scale;
   ChildWindowFromPoint(Ex), RealChildWindowFromPoint and GetNextDlgGroupItem across processes.
7. Rebase note: the integration line now has fx-renameedit, fx-nestdlg (owned error boxes), fx-syscolor (USER32
   metrics/colours, GetMenuBarInfo), fx-rtfm (LoadImage from files); the lead merges your branch after the package —
   if conflicts appear you will get an item 0 then.
8. Rerun the desktop v3, window model, USER32, H1 two-process fixture, installer groups and census, Wine suites; report.

## Lead decisions on round 3 (2026-11-23 03:45) — round 4

Round 3 committed (merged after the package, with QEMU acc-t23 + installer cases first). Decisions 3 (menu rule) and 4
(registry overrides desktop.cfg at logon) confirmed.
1. Decision 1: yes — USER32's own window frame scales with the display DPI as the desktop's frames do (non-client
   metrics from the scheme at the DPI), so Win32 coordinates and desktop pixels agree at every DPI; tests at 96/120/144.
2. Decision 2: a refused SetActiveWindow is silent (no taskbar flash); only SetForegroundWindow refusals flash.
3. The integration line is already merged into this worktree (clean, by the lead). Check that the merged tree builds and
   start of this round if it conflicts — resolve keeping both sides: fx-syscolor changed USER32 metrics/colours and
   GetMenuBarInfo; fx-nestdlg owned dialogs; fx-mail adds DESK_URL_OPEN 133 later).
4. Rerun desktop v3, window model, USER32, H1 fixture, installer groups/census, Wine suites; report.

## Lead decisions on round 4 (2026-11-23 06:35) — round 5

Round 4 committed (merged after the package with QEMU first).
1. Decision 2 (USER32 writing its Win32 view of the scheme back to desktop.cfg as the desktop's record): this is a real
   defect class — reproduce it in a host test (SystemParametersInfo with SPIF_UPDATEINIFILE for drag, font smoothing,
   animations, non-client metrics), then fix it so programs' SPI writes go to the Win32 registry view and never replace
   the desktop's own skin record; the desktop applies only the user-visible settings Windows would (the ones Display
   Properties exposes), mapped back to its own units.
2. Decision 3: on a live DPI change keep each window's client area and grow/shrink the frame around it (programs do not
   expect their client area to change under them).
3. Decision 1 (non-skin schemes drawn as border + caption + 1): yes, but as its own directive after the package —
   record it in the report; do not do it here.
4. Rerun desktop v3, window model, USER32, dialogs, H1 fixture; report.

## Lead decisions on round 5 (2026-11-23 08:15) — round 6

Round 5 committed (merged after the package with QEMU acc-t23 + installer cases first).
1. Decision 1: option (b) — on every frame change (Appearance size, scheme, High Contrast, DPI) resizable native
   windows (libdeskui, DOS) are configured to the new content well, as Win32's are, and non-resizable ones keep their
   content (the frame grows/shrinks around it); the surface-swap size check must not drop a window whose resize
   handshake was in flight. Host tests for both kinds.
2. Decision 2: (a) accepted for now (session-only writes reach the desktop's frames and Win32 programs; native programs
   keep desktop.cfg). Record it in the validation document.
3. Decision 3: write `HKCU\Control Panel\Desktop\WindowMetrics\MinAnimate` (REG_SZ "0"/"1", the Windows 2000/XP
   registry reference documents it; Windows 98 reads SPI_GETANIMATION from the same value) and the menu-animation bit of
   UserPreferencesMask; keep the other mask bits at the Windows 98 defaults the registry reference gives (record the
   source; if neither source is reachable, leave MinAnimate unwritten and say so).
4. The follow-up recorded in round 5 (non-skin schemes drawn as border + caption + 1, so a program setting the caption
   to 24 or the menu to 19 reads them back): do it in this round, with frames reviewed by eye for the affected schemes.
5. Rerun desktop v3, window model, USER32, dialogs, H1 fixture, and the Wine help, installer and census groups; report.
