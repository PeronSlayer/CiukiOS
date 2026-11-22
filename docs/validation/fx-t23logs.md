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

Not changed (decision needed, see the lane report). A second close request on a
"Closing..." window opens "This program is not responding" at once, even when
the program answers PINGs. This is the c42f556e rule, host test "T23 close
twice". Windows 98 has no such escalation: an unresponsive program is ended from
Close Program. Windows XP's End Program dialog requires the window to be hung:
no `PeekMessage` for 5 s (Microsoft Learn, IsHungAppWindow).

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
