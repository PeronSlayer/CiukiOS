# fx-t23logs: the trial machine's session away from the lab (upd12n, boots 57-59)

Lane `wt/t23logs`, 2026-11-22, base `wt/beta-img53L` dc66d4e46. Evidence: the
trial machine's boot logs of boots 57, 58 and 59 (identity 70a5bc3c), its
ScanDisk log and the streamed boot logs of earlier boots (private, read in place
under `legacy/local/physical/`; no personal content is quoted here). The full
reconstruction, every finding and the coordination notes are in the lane report
(`build/codex/t23logs-report.md`).

## Half-Life: "This program is not responding", then End Task (boot 58)

What the records show, in order (boot 58 uptime):

1. At its menu, Half-Life's launcher showed four Ok/Cancel prompts. The `[win32] ui`
   records name them `api=CreateDialog`, and user32 records
   `create ... class=#32770 parent=0`. So they are **modeless dialogs with no
   owner**, run by the launcher's own message loop.
2. The first three were answered with their buttons (`result=1`) and destroyed.
3. The fourth (window 57) was still pending when its close was asked three times:
   - user32 logged `close phase=request hwnd=29823` twice;
   - the first request became `WM_SYSCOMMAND SC_CLOSE`, then `WM_CLOSE`, then the
     posted `IDCANCEL`, and the launcher called `EndDialog(2)` (`result=2`);
   - the launcher never destroyed the prompt, and no hide reached the desktop:
     no focus change was recorded until the not-responding dialog took the focus;
   - the third request opened "This program is not responding" at once
     (`desk_user_close`: the window was still "Closing...");
   - End Task killed the game (`end task pid=31 result=0`).
4. Half-Life was not hung. Its UI thread ran and pumped messages through the whole
   episode:
   - `[win32] activity` records for tid 131 show 100-400 ms of user time per second;
   - IPC replies arrived from the registry;
   - the desktop's PINGs were answered (no `not-responding ... cause=ping`
     record).
5. While the dialog was being closed, End Task focused the game's prompt again:
   - focus records: `focus pid=0`, then `focus pid=31 window=57`;
   - the game's full-screen lease was granted again: a 640x480 mode set, and
     `syscall-slow ... name=Display ms=1300` in the desktop;
   - only then did SIGKILL come. Its exit then asked for another lease
     (`display lease=grant pid=31 ... result=-1`).

Causes and Windows behaviour:

| Item | Windows 98 / reference | CiukiOS before | Fix (host) |
| --- | --- | --- | --- |
| EndDialog on a modeless dialog | Wine 10.0 `dlls/user32/dialog.c` EndDialog ("as done in Windows"). Every dialog: owner enabled, focus moved from a control to the dialog, `SetWindowPos(SWP_HIDEWINDOW)`, owner or another window activated, `WM_NULL` posted. Microsoft Learn: EndDialog "does not destroy the dialog box immediately. Instead, it sets a flag" | Only a `DialogBox` dialog was hidden. A modeless prompt ended by `EndDialog` stayed on screen with the keyboard and the desktop's focus, so the next Alt+F4 went to it again | `sdk/win32/user32/dialog.c` EndDialog ported from Wine 10.0 |
| DefDlgProc after EndDialog | Wine 10.0 `defdlg.c` `DEFDLG_RestoreFocus`: "Don't set the focus back to controls if EndDialog is already called" (DF_END); DM_SETDEFID ignored | `WM_SETFOCUS`/`WM_ACTIVATE` gave the focus back to the saved control | DF_END checks in `dialog_default` |
| End Task closes its dialog | Windows' Close Program: End Task terminates the program. Windows 98 Resource Kit ch. 25: Ctrl+Alt+Del "Close Program", "close the unresponsive application without affecting other running tasks" | Dropping the dialog focused the program again and granted its full-screen lease again before SIGKILL; each exit-time window close did the same | `apps/desktop/client.c` `end_task_ending`: the program being terminated is never activated again (dialog close, its own `DESK_V3_ACTIVATE`, its windows closing); a refused SIGKILL gives it back |

Host evidence:

| Test | Before (base) | After |
| --- | --- | --- |
| `tests/host/win32/user32/t23logs_test.inc` `test_t23logs_modeless_end` (production USER: unowned modeless prompt, desktop close request, the program's own `IsDialogMessage` loop, no DestroyWindow) | `exists=1 visible=1 hidden_places=0`, CHECK failed at `!IsWindowVisible(prompt)` | `exists=1 visible=0 hidden_places=1`; PASS (also owned prompt: owner enabled; DF_END focus/default) |
| `tests/host/desktop/hang_close_test.h` `test_t23logs_end_task_focus` (production desktop: the game, its prompt and another program; End Task) | `focus=3` (the game's prompt) after End Task; assertion failed | `focus=0` (the other program), the game's activation refused, its windows closing never refocus it; a refused kill restores it; PASS |

Round 1 left one rule unchanged (a second close request on a "Closing..."
window opened "This program is not responding" at once, c42f556e). Round 2
changed it on the lead's decision D1, below.

## Remaining for the trial machine

Run Half-Life to its menu, open a prompt and close it with Alt+F4. On Windows,
and now on CiukiOS, the prompt disappears at once and the launcher's menu has
the keyboard. Expected records:

- `[win32] ui ... api=CreateDialog ... result=2`;
- `[desktop] focus pid=<hl> window=<menu>`;
- no `end task dialog kind=not-responding`.

After End Task on a full-screen program:

- no `display lease=grant` for that pid after `end task pid=... result=0`;
- no 640x480 mode set between the dialog and the kill.

## Round 2: the lead's decisions D1-D4 (2026-11-22)

### D1: "Not responding" only for a hung window (Windows IsHungAppWindow)

| Item | Windows reference | CiukiOS before | Now |
| --- | --- | --- | --- |
| Alt+F4 again on a "Closing..." window | Each Alt+F4 is a `WM_SYSCOMMAND SC_CLOSE` to the active window. Windows 98 has no escalation (Resource Kit ch. 25: Close Program ends an unresponsive program); XP's End Program needs a hung window: "has not called PeekMessage within the internal timeout period of 5 seconds" (Microsoft Learn, IsHungAppWindow) | The second request opened the dialog at once, even for a program answering every PING (boot 58: three Alt+F4 within 2 s on Half-Life's prompt, then End Task killed the game) | The close is sent again (`[desktop] close again pid= window=`). The dialog opens at once only for a hung window: an unanswered PING for 5 s, or a transport that took nothing for 5 s. A program that answered LATER is not asked again. During a Shut Down session the repeat is not resent and Close Program's End Task is the escalation |
| The "Not responding" ghost | Same 5 s rule | A transmit backlog that overflowed marked the windows at once | The backlog marks them only after 5 s without progress, confirmed by a flush in the same turn; a full-screen lease restarts the 5 s |

Host evidence (production desktop): `hang_close_test.h` case 3, "fx-t23logs D1
close again" (two repeats of an answering window: 3 requests, no dialog; the
same window silent 5 s: the dialog on the second request; LATER: asked once),
cases 17, 21 and 22 (the session's escalation through Close Program's End
Task; Alt+F4 on the open dialog's program focuses the dialog); `v3_test.c`
slow client and exclusive lease (busy, not hung, before 5 s; hung at
`desk_busy_deadline`). With the base `client.c`, `desktop.c` and `desktop.h`
case 3 fails at `hang_close_test.h:270`: the repeated Alt+F4 on an answering
window opens "This program is not responding", as in boot 58. The self-test's
game quit uses Alt+F4 once and then Close Program's End Task
(`apps/areatest/games.inc` `game_quit`), so it did not rely on the old rule.

### D2: the boot log covers the whole boot

Design: `docs/design/boot-log-publication.md`, amendment fx-t23logs D2.
`BOOT.LOG` keeps the prefix and the first lap; segments `BOOT.L01`..`L12`
follow (oldest dropped first, whole records, a sequence header); the earlier
boots' segments rotate with their log; the segment budget follows the free
space. Outside evidence collection the DOS VM's periodic performance rows are
published at start and then once a minute, and their DATA rows are droppable.

Sizing (boot 58's measured rates): the 2.6 MiB lap held 13 minutes of DOS play
(about 12 MB/h, 43 % `vm_perf` DATA) and about 52 s of Half-Life's menu at
15 MB/h; the whole session averaged 7-8 MB/h. With 12 segments a boot keeps
34.25 MiB, about 4.5 hours at the session average and more once the DOS
perf rows are cut twelvefold. On a small volume the three boots' segments
stay within 1/8 of its free space.

Host evidence: `tests/host/bootlog_test.c` "fx-t23logs D2 boot-log segments"
(54,756 records over five segments with three allowed: prefix and first lap
whole, segments 1-2 dropped, 3-5 continuous and whole, sync and shutdown
publish them, a failed segment open keeps the wrap, too little space keeps
the wrap); `tests/host/sshd/boot_segments_test.c` (`ciuki-logs boot` order by
sequence across reused names); `record_runtime_test.c`,
`contention_budget_test.c` (vm_perf rows droppable outside a run, protected
in one); `dosvm_output_serial_test.c` (`[dos-output]` a second under
evidence, a minute otherwise).

### D3: no ScanDisk at start after a clean shutdown

Design: `docs/design/vfs-storage-contract.md`, "fx-t23logs D3". A clean lazy
FAT32 boot mount is trusted (`fat_trust_clean`): writable at the boot
services, free count from FSInfo, no ScanDisk state, so no "ScanDisk has
finished checking drive C:" notice. Dirty, hard-error and inconsistent
volumes keep the read-only check.

Host evidence: `tests/host/fs/test_clean_mount.c` (production storage boot
path, 4 GiB sparse disk): clean C: writable at once, 277 sectors read instead
of the census's 16,386, no `[scandisk] progress`; an unknown FSInfo count is
counted in the background while writable, exact; a dirty C: keeps the check
and the settle; an untrusted redo log fails closed. With the base `mount.c`
(no `fat_trust_clean` call) the first case fails at `!mount_pending`
(`test_clean_mount.c:69`, exit 134), as on the trial machine.

### D4: Half-Life's launcher created its Configure page 14 times

What the boot-58 records show for 41:20-41:38, one creation every 1.8 s:

- The first page came 0.2 s after the first key typed into the pending
  prompt (window 57, `key=other`: not Enter or Esc).
- Each cycle is the launcher's UI thread alone: about 1,120 FindFirst/FindNext
  and 67 opens per 4 s (`file-cost-window-ops`), registry reads, string
  resources, 13 child controls, then the next creation. No desktop record
  falls between two creations: no focus, activation, show, exposure or key
  record, and no lease change.
- The desktop's lease counters (`holder_msgs=109 ... top=114:83,3:16,64:2` per
  2 s) count messages *from* Half-Life: 114 is `DESK_ACCESS_PUBLISH` (the
  Active Accessibility events of each created control), 3 `DAMAGE`, 64
  `V3_RESIZE`. They are a consequence of the creations, not a desktop storm.

So the records show no CiukiOS message that drives the loop; what the launcher
waits for between two creations is not in them. The user32 message/API trace
that would name it (`apicount=2 apiargs=`) exists only in the H1 host twin
(`tests/host/win32/installers/h1_game.c`), which needs the owner's Half-Life
disc (`CIUKI_HL_CD`) and a matching Wine upper build (`CIUKI_IS5_UPPER`);
neither is on this host now. The replay procedure is in the lane report.

One CiukiOS cost found on the way: `NotifyWinEvent` publishes every event to
the desktop (`sdk/win32/user32/winevent.c`) even when no process subscribes;
Windows calls the hooks only when one is registered. Proposal in the lane
report (not changed here).
