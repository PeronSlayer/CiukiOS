# fx-endtask: program end, End Task and "not responding" like Windows 98; honest game-check figures

Directive `docs/directives/fx-endtask.md` (in git history), base `wt/beta-img53L` (14e547fde), 2026-11-21. Host evidence only; the
trial-machine checks are listed at the end.

## Trial evidence (image d44cde08, upd12l, self-test `games.worms` at 10:01)

Read in place from the netlog copy `legacy/local/physical/unknown/net/boot-000047-d44cde08-a2359c420da904aa.log`
(private, not copied):

| Line | Record | Meaning |
| --- | --- | --- |
| 1009-1011 | `autoplay probe drive=D ... run_kind=2`, `focus ... app=AutoPlay`, `autoplay prompt drive=D default=3` | the Worms CD was in the drive at shell start; the AutoPlay prompt opened at logon (default Run) |
| 1293-1316 | `window pid=27 window=3 ... title=WAGame`, `window pid=27 window=4 ... state=hidden title=-` | Worms' main window and a **hidden** window 4 (hwnd 0x5802, `OleMainThreadWndClass`, line 2716) |
| 2559 | `[areatest] phase games.worms quit` | the driver's `game_quit` sent **End Task** (`DESK_END_TASK` on window 3): `desk_task_end` posted WM_CLOSE and set `end_task_ns` = now + 5 s on **every** window of pid 27, the hidden one included |
| 2590-2686 | `event=destroy` of WAGame, the dialogs, T17; `window ... state=closed` for 7, 3, 5 | Worms quit normally and destroyed its visible windows |
| 2716 | `[win32] window pid=27 hwnd=00005802 event=destroy ... OleMainThreadWndClass`, `exit-threads ... running=0` | the process is in ExitProcess (OleUninitialize, threads terminated) |
| 2717-2719 | `end task timeout pid=27 window=4`, `end task dialog kind=not-responding pid=27` | the 5 s deadline of the hidden window expired: "This program is not responding" for an ending process |
| 2721, 2726 | `window pid=27 window=4 ... state=closed`, `[win32] exit pid=27 code=00000000 reason=normal` | the last window and the process are gone; the dialog stays (screenshot `desktop-after-worms-1003.png`) |
| 2733 | `[areatest] phase games.worms desktop` | `game_desktop_back`: `desk_frames=18446744073709551598` (2^64 - 18) |

**Who asked End Task:** the self-test itself (`apps/areatest/games.inc` `game_quit` called `end_task()`, the Task
Manager request), not a user close. **Why the dialog appeared:** the End Task deadline counted a hidden window of a
process already ending. **Why it stayed:** `desk_child_exited` is the only path that dismissed it, and wa.exe is
not the desktop's child (the shell's launch worker / Win32 server started it), so no child exit ever arrived; the
closing of window 4 did not dismiss it either. **Why `desk_frames` underflowed:** `DESK_AT_STATS` returned
`d->stats`, the 2 s sample window that `performance_sample` (`desktop.c`) zeroes through `desk_stats_sample`; the
driver's two reads 1.5 s apart straddled a sample boundary (18 frames in the old window, fewer in the new).

## Research (primary sources)

| Source | What it says | Used for |
| --- | --- | --- |
| Microsoft, [IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow) | "An application is considered to be not responding if it is not waiting for input, is not in startup processing, and has not called PeekMessage within the internal timeout period of 5 seconds." | the 5 s HungAppTimeout (`DESK_HUNG_NS`) already used; a program that is processing its own exit is not "not waiting for input" in the hung sense |
| Wine 10.0 `server/queue.c` `is_queue_hung` (local `build/external/wine-10.0`) | hung only if more than 5 s since the last get-message **and** the thread is not waiting on its queue | same rule; hung is a property of a live, message-owning thread |
| Wine 10.0 `programs/wineboot/shutdown.c` `send_messages_with_timeout_dialog` | the end-task dialog (`IDD_ENDTASK`) is created on timeout; `MsgWaitForMultipleObjects` on the **process handle**: `WAIT_OBJECT_0` (process exited) -> cleanup -> `DestroyWindow(hwnd_endtask)`; also destroyed when every window answered; End Task = `TerminateProcess` | the dialog is bound to its process and closes by itself when the process ends |
| Wine 10.0 `programs/taskmgr/applpage.c` `EnumWindowsProc` | lists a window only if it has text, `IsWindowVisible`, no parent, no owner; `ApplicationPage_OnEndTask` posts `WM_CLOSE` to the listed window | End Task's deadline and the hung dialog consider only visible windows |
| Win98 Resource Kit (`build/rskt/wrkc25_5.htm`, "Technical Notes") | "If an application stops responding, you can press CTRL+ALT+DEL to display the Close Program dialog box, and then close the unresponsive application" | Close Program = the user's escalation after a normal close |
| Kernel `src/kernel/proc/win32/diagnostics.c` `w32_report_call` | a `W32_REPORT_CRASH` thread waits on `diag_crash_closed` (process no longer live) until the desktop's `W32_REPORT_CLOSE`; native and Win16 faults do not wait | the Win32 crash dialog is bound to a held process; native/Win16 fault reports describe an ended program |
| Microsoft, [Autorun.inf Entries](https://learn.microsoft.com/en-us/windows/win32/shell/autorun-cmds) | `open`: "the application that AutoRun launches when a user inserts a disc"; "only AutoRun is available on versions of Windows earlier than Windows XP" | Windows 98 has no AutoPlay choice dialog: it runs `open=` at the media event |
| Microsoft, [How AutoPlay works](https://learn.microsoft.com/en-us/windows/win32/shell/autoplay-works), [AutoPlay registry / Enabling and Disabling AutoRun](https://learn.microsoft.com/en-us/windows/win32/shell/autoplay-reg) | insertion-triggered; Shell 4.70+ sends `QueryCancelAutoPlay` to the foreground window, which may cancel AutoRun; `NoDriveTypeAutoRun` | the foreground program may cancel AutoPlay; no statement about shell start |
| Win98 Resource Kit (`wrkc17_13.htm`, `wrkc17_15.htm`, `wrkappg_1.htm`) | "the CD-ROM Autoplay displays a banner window" (the disc's own program); "To bypass Autorun when inserting a compact disc: Press SHIFT" | same: the disc's program, no system prompt |

Not verified from a primary source: the HungAppTimeout/WaitToKillAppTimeout registry reference pages (the
Microsoft search page returned no results to the fetch), and whether Windows 98 Explorer runs AutoRun at shell
start for a disc already in the drive (no Microsoft page or Resource Kit text found either way).

## Audit: dialogs opened on behalf of a process

| Dialog | Opened by | Before | After |
| --- | --- | --- | --- |
| "This program is not responding" (End Task deadline) | `desk_close_timeouts`, `end_task_ns` | every window of the pid, hidden ones included | only visible (shown or minimized) windows; only hidden left = ending: no dialog (`end task timeout pid=N visible=0: ending, no dialog`) |
| same (closing + unresponsive, second close, Task Manager on a closing window) | `desk_close_timeouts`, `desk_user_close`, `desk_task_end` -> `desk_end_task_open` | opened for any pid | `desk_end_task_open` refuses a pid with no visible window (`end task dialog skipped ... reason=no-window`) |
| same, lifetime | `desk_child_exited` only (desktop children) | outlived a process the desktop did not start | closes when its window or the process's last visible window closes (`desk_drop_client` -> `end task dialog closed reason=window-closed/no-window`), and when the process list no longer has the process or its windows are all hidden (checked every `DESK_OWNER_CHECK_NS` = 0.5 s while open: `reason=process-exited/no-window`) |
| MS-DOS "cannot shut down this program automatically" (`DESK_HANG_DOS`) | `DESK_CLOSE_ACK DOS_ACTIVE` | could open for a gone window | needs its window; closes with it |
| Win32 crash ("has performed an illegal operation") | `desk_w32_fault_dialog`, kind 1 | stayed after the held process was ended (End Task) | flagged `DESK_FAULT_HELD`; closes when the process is gone (no Close request sent); a queued one for a gone process is skipped (`crash dialog skipped`) |
| Native / Win16 fault report | same, kind 1 | - | unchanged: it reports an ended program and stays until closed (host case 5) |
| "Restart CiukiOS" (Setup asks to restart), kind 2 | `win32_native.c`, `DESK_RESTART` | - | unchanged on purpose: Setup requests the restart and exits; the prompt must outlive it |
| "Error Starting Program", kind 3 | refused launch | - | unchanged: the process never ran |
| End-of-session "not responding" / DOS card | `desk_session_tick` | participant-bound already (review 4 finding 2, `session_agree` closes it) | unchanged |
| AutoPlay prompt | `desk_autoplay_service` | stayed behind every later window indefinitely (trial: from logon to after the game) | closed as Cancel for that insertion (nothing saved, nothing launched) when a program window opened **after** it takes the focus (`autoplay prompt dismissed drive=D reason=program pid=N`); a window older than the prompt (Files, an installer page) keeps it behind as before (fx-acc2-cd, installer media steps) |
| Worms' "Please insert the CD" | the game's own MessageBox | - | a window of the process: destroyed with it; the desktop opens no CD prompt of its own |

## Self-test honesty

| Item | Before | After |
| --- | --- | --- |
| `DESK_AT_STATS` | `d->stats`, zeroed every 2 s | `desk_stats_total`: finished sample windows (`stats_sum`, added in `desk_stats_sample`) plus the current one; never goes backwards |
| same class in the desktop | `selftest_frames.c` (SELFTEST frames: `part_end`, `frames_at`) and `accel_backend.c` (`fbatch`/`fbref` of the `[desktop] deskaccel` record) subtracted `d->stats` reads across samples | both use `desk_stats_total` |
| `game_desktop_back` | `after.frames - before.frames` (unsigned) | `at_counter_delta`; a backward step is `desk_frames=went_back`, reason `stats_went_back` (never a 20-digit figure); `stats_refused` when the desktop does not answer |
| `check_scroll` | five unsigned differences | `at_counter_delta` for each, `stats_went_back` |
| game quit | End Task first (arms the desktop's HungAppTimeout on every window of the game) | the user's way: Alt+F4 to the focused game window (Switch To first; never sent while no window of the game holds the focus, Alt+F4 on the desktop is Shut Down), Enter on new confirmation windows every 4 s, Close Program's End Task only 15 s later or when the keys cannot reach it; figure `quit_via=alt_f4 / alt_f4,end_task / end_task` |
| game verdict | a "not responding" dialog for the game did not fail it | every game check rejects `[desktop] end task dialog kind=not-responding pid=%PID% ` (manifest predicates raised from 3 to 4: `AT_PREDICATES`, `scripts/test/area_selftest.py`) |
| install path | manifest path absent: `SKIP not_installed` | the Start menu shortcut whose target has the same executable name and exists is played (`installed=start_menu`); App Paths is in the Win32 registry store, not read by the native driver |

## Decisions needed (lead/owner)

1. **AutoRun vs prompt.** Windows 98 runs a disc's `open=` program at insertion with no system dialog. CiukiOS
   shows an XP-SP2-style choice prompt (fx-autorun: Run first and selected) whose records the acceptance suite
   (`installer_cases` media steps, `test_acceptance.py`) waits for. Aligning fully means: a disc with a startable
   `open=` (and an audio CD: CD Player) launches without a prompt unless the user saved another choice; the prompt
   would remain only for music/picture content (which Windows 98 ignores). Not done here: it changes the
   acceptance scenarios and the AutoPlay preferences design.
2. **Disc present at shell start.** No primary source found for Windows 98's behaviour; CiukiOS treats it as an
   insertion (prompt at logon). Options: keep; or ignore media present when the shell starts. With item 1 adopted,
   "keep" would start the Worms CD's autorun program at every boot of the trial machine.

## Host verification

See `build/codex/fx-endtask-report.md` (commands, exit codes). New cases:
`tests/host/desktop/hang_close_test.h` `test_endtask_lifetime` (six cases: the d44cde08 replay, close with the
process, close on the process list, hidden last window / no dialog for a gone process or DOS window, held crash
dialog vs native fault report, monotonic totals), `tests/host/desktop/autoplay_test.c` `test_prompt_superseded`,
`tests/host/areatest/model_test.c` (`at_game_same_executable`, `at_counter_delta`), `tests/host/test_area_selftest.py`
(the reject on every game, its emitter, the quit order, the delta, the Start menu fallback).

## What the lead must check on the trial machine

1. `ciuki-areatest run only=games.worms` with the Worms CD in the drive: figure `quit_via=alt_f4`, `desk_frames=` a
   small positive number, no `[desktop] end task dialog` record for the game's pid in BOOT.LOG, no dialog on screen
   after the game (screenshot), and `[desktop] autoplay prompt dismissed drive=D reason=program` when the
   self-test window opened over the logon prompt.
2. Worms by hand: Alt+F4 / its QUIT; then Close Program End Task on a running Worms: no "not responding" once its
   visible windows are gone; End Task on a frozen program still shows the dialog after 5 s and it closes when the
   program is ended from Task Manager or exits.
3. A Win32 crash fixture: Close works; End Task on the crashed program from Task Manager closes the crash dialog.
4. The `[desktop] deskaccel` record's `fbatch=`/`fbref=` figures stay small (no 20-digit values).

## Lead decision (2026-11-21 10:55)

The AutoPlay "prompt superseded" change (row "AutoPlay prompt" above: closing an unanswered prompt as Cancel when a
newer program takes the focus) is **reverted**. Windows XP's AutoPlay dialog stays open until the user answers it,
and QueryCancelAutoPlay lets the foreground program cancel AutoRun at the media event, not close a prompt already
shown. The prompt keeps its taskbar button, as Windows does. AutoRun without a prompt (Windows 98) and a disc
present at shell start stay as they are, pending an owner decision.
