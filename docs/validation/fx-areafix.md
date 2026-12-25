# fx-areafix: the area self-test runs whole on the trial machine (2026-12-19)

Directive: [docs/directives/fx-areafix.md](../directives/fx-areafix.md). Base f8027fe9e. The trial
machine's first full self-test run since 3 December (boot 197) stopped after 30 of 256 checks. Each
item below is the class of the defect, the decision, the fix and the host evidence. Design record:
[area-selftest.md](../design/area-selftest.md) section 17 and section 5 (report grammar);
[desktop-notice-foreground.md](../design/desktop-notice-foreground.md) (launch provenance row).

## Sources

- Microsoft, `SetThreadExecutionState`
  (<https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setthreadexecutionstate>):
  `ES_DISPLAY_REQUIRED` "Forces the display to be on by resetting the display idle timer";
  `ES_CONTINUOUS` keeps the state until it is cleared; "This function does not stop the screen
  saver from executing"; "The system automatically detects activities such as local keyboard or
  mouse input, server activity, and changing window focus." (The page lists Windows XP as the
  minimum client; it is the documented form of the behaviour the directive names.)
- Microsoft, `GetLastInputInfo` remarks
  (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getlastinputinfo>):
  synthesized input (`SendInput`) carries its own time. Inference, not stated by Microsoft: injected
  input counts as input for the idle timers, so a driver's activity restarting them matches Windows.
- Microsoft, *Shell Links*, "Shortcut icons"
  (<https://learn.microsoft.com/en-us/windows/win32/shell/links>): "When the system creates an icon
  for a shortcut, it uses the bitmap of the corresponding object and adds the system-defined link
  overlay icon". [MS-SHLLINK] `HasIconLocation` and the `ICON_LOCATION` string
  (<https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-shllink/ae350202-3ba9-4790-9e9e-98935f4ee5af>,
  <https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-shllink/17b69472-0f34-4bcf-b290-eccdb8de224b>):
  a shortcut without its own icon location shows its target's; the command-line arguments play no
  part in the icon.
- Windows 98 Resource Kit (read-only extraction `build/rskt`): `wrkc30_4.htm` (Power Management,
  "Turn off monitor" timer of the power scheme), `wrkc30_5.htm` ("Troubleshooting the OnNow
  System": timers can be kept from firing by an open application), `wrkc24_3.htm` (screen saver
  and monitor power management, Energy Star/DPMS). The Resource Kit has no text on shortcut icons.

## Items

| Item | Cause | Decision and fix | Host evidence |
| --- | --- | --- | --- |
| 1 Display power | The desktop's idle monitor-off fired during a run; the driver's next key press was taken as the wake (consumed, keys released); the panel capture then had no framebuffer (firmware DPMS change open) and answered ENODEV, printed "No such device". | A running self-test is `ES_DISPLAY_REQUIRED`: the idle monitor-off is not armed (`client.c` `saver_display_required`); every driver request is activity and wakes a sleeping monitor or a running saver before it acts (`desk_saver_display_required`), as does the run's start. The saver itself is not blocked (Windows: the flag does not stop it), but driver activity restarts its idle time. The capture answers `CIUKI_DISPLAY_CAPTURE_ASLEEP` (= ENXIO, a new constant in `abi.h`; no new call or message number) when the monitor sleeps; `ciuki-screenshot` prints "monitor asleep (power saving)", Italian in `apps/sshd/shell/po/it.po`; the driver records `shot_error=monitor_asleep`. | `areafix_desktop_test.h` "PASS fx-areafix display required"; `display_capture_system_test.c` "fx-areafix capture"; `test_area_selftest.py` `Summary.test_monitor_asleep_shot`, `Areafix.test_monitor_asleep_is_its_own_error` |
| 2 Launch origin race | Only AutoPlay launches held a Win32 transport whose PID the launcher had not yet recorded; a PE the self-test launched could connect first and keep the default `DESK_LAUNCH_SHELL`, so the gate saw a user's session and refused every request (EBUSY without a reason), including the cleanup of the test's own program. | Every origin-recording PE launch counts as in flight; a transport of an unrecorded PID accepted meanwhile owes its origin (`launch_pid_pending`) and is resolved after the record. The gate re-reads the record of a Win32 client still marked SHELL. Cleanup of what the test started (End Task/terminate of its own PID, key/button releases, its own window's query, crash-writer drain, scope end) is admitted under a user's session. Each refusal is logged with its reason, coalesced (`repeated=<n>`). | `win32_native_lifecycle_test.c` "PASS fx-areafix Win32 self-test launch"; `foreground_deferral_test.c` "PASS fx-areafix gate"; `areafix_desktop_test.h` "PASS fx-areafix cleanup under a user's session" |
| 3 Resident Files | The driver waited for the Files process to exit after its window closed; the resident host stays (prestarted since upd13u), so every Files check waited ~11 s and failed `process_lingers`. | AREATEST WINDOW flags `DESK_AT_WINDOW_RESIDENT` for the resident host's windows; the driver waits for the window only (figure `resident=1`), as a Windows 98 folder window closes while Explorer stays. | `areafix_desktop_test.h` "PASS fx-areafix resident Files" |
| 4 Report | A run stopped after a failed cleanup (`ui.inc`) looked like an incomplete one; a check's later failure overwrote the first reason. | `SUMMARY ... aborted=1 aborted_by=<id> abort_reason=<r>`; `ciuki-areatest report` and `area_selftest.py summary` print `ABORTED after=<id> reason=<r> pending=<n>` and fail. First failure reason kept; a different later one is the figure `then=<r>` (once). Slice predicates: forbidden record before missing record. | `model_test.c` `test_areafix`; `game_quit_test.c` (stop reasons); `test_area_selftest.py` `Summary.test_aborted_run`, `Areafix.test_aborted_run_reaches_the_ssh_summary` |
| 5 shell.win_e | The Win key press was consumed by the wake and the desktop's RESYNC released it; E alone reached the shell. | Item 1 removes the cause. If a wake still fails, INPUT replies `DESK_AT_INPUT_CONSUMED`; the driver presses the chord again from its first key (at most twice), sends no unmatched release, figure `woke=<n>`. | `areafix_desktop_test.h` (consumed payload when the wake fails, 0 after a successful wake) |
| 6 shell.menu icons_not_distinct | Two Mplayer.com shortcuts with the same target and no IconLocation share the target's icon; the census counted that as a duplicate. Windows 98 shows the same picture for both (Shell Links, "Shortcut icons"). | The census row carries the hash of the icon location the cache drew the entry from (`du_file_icon_location`, new libdeskui function); equal pixels from the same location are `shared` (figure `shared_icons`), equal pixels from different locations still fail. | `model_test.c` `test_areafix` (SHARED vs DUPLICATE); `file_icons_test.c` + `test_file_icons.py` (a shortcut's location equals its target's; an own index differs) |

## Limits

- The census's location comes from the file-icon cache without I/O; an entry not cached yet has
  location 0 and is judged as before (pixels only). The menu check takes several passes until the
  icons are stable, so a drawn menu has them.
- A program's explicit `SC_MONITORPOWER` during a run still turns the monitor off (Windows does
  not block it either); the driver's next request wakes it.
- No QEMU or hardware evidence in this lane (directive rules); the trial machine proves the run.
