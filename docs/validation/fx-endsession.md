# fx-endsession: Shut Down, Restart and Log Off with running Win32 programs

Directive: `docs/directives/fx-endsession.md`. Date: 2026-11-26. Branch
`wt/endsession`. Evidence: `build/codex/evidence/inno5-shutdown.serial.log`
and `.result.json` (case `acc-installer-inno5`, image `e7c7f2c2`, step
`sd-power`). No QEMU run was made for this record; the runs that would close
it are listed at the end.

## What the evidence shows

Serial log, in order (line numbers of the capture):

| Line | Record | Meaning |
| --- | --- | --- |
| 2594 | `[win32] start pid=15 exe=C:\Program_Files\Inno_Setup_5\Compil32.exe` | started by the installer's last page ("Launch Inno Setup") |
| 2717 | `focus pid=10 window=1 ... app=welcome` | the installer's window closed; the CiukiOS Welcome program has the foreground |
| 2881–2956 | `[user32] create pid=15 tid=42 hwnd=69 class=TApplication`, `70`–`72` `TPUtilWindow`, `73` `TCompileForm` (all `parent=0`) | Compil32's top-level windows on one thread; `70`–`72` are never shown, `69` (0x45) is the VCL's zero-size application window (shown at line 2986, nothing to see) |
| 2994 | `foreground refused pid=15 window=20 why=activate foreground=10 input=10` | Compil32's main window opened behind Welcome (the acceptance wizard's key went to pid 10 after Compil32 was started) |
| 3006–3032 | `create ... hwnd=80 class=TStartupForm`, `event=show title="Welcome" class="TStartupForm"` | Compil32 shows its modal start dialog, also behind |
| 3035 | `foreground refused pid=15 window=21 why=activate` | the dialog never gets the keyboard: the script's two Esc presses go elsewhere |
| 3077 | `end-session begin action=2 programs=2` | parts: the native Welcome window, then the Win32 turn |
| 3091 | `storage-result kind=win32 operation=1 action=1 ms=100` | the broker's BEGIN |
| 3095–3096 | `storage-result ... action=4 ms=117`, `end-session win32 turn pid=15 hwnd=00000049 delivered=0` | the first STATUS poll: hwnd 0x49 (73, `TCompileForm`) in turn, not fetched yet |
| 3098–3104 | `storage-result ... action=4` four more times (32, 69, 80, 87 ms) | four more STATUS polls, 268 ms of calls |
| 3105–3106 | `end-session cancelled action=2 at=1 of=2`, `storage-result ... action=6` | the fifth poll answered VETOED; the desktop's CANCEL follows |

`delivered=0` is not a failed delivery. The desktop printed the turn record
once, when the window in turn changed, with what that first poll saw; the
later change of `delivered` was never printed. The cancel can only come from
`DESK_W32_VETOED`, which w32srv reported only after a `REPLY` with answer 0
from the thread in turn (pid, tid and hwnd are checked,
`apps/w32srv/session_impl.h`). The other two paths to a cancel are excluded
by the log: a native veto prints `end-session veto pid=` and the End Task
path prints `end task dialog` after the 5 s HungAppTimeout; the capture has
neither record, and the cancel came four polls (under half a second) after
the turn record.
So `TCompileForm`'s window procedure was called and returned FALSE.

That FALSE is the program's design. Inno Setup's compiler IDE
(`Projects/CompForm.pas`, tag `is-5_5_9` of
<https://github.com/jrsoftware/issrc>; the form posts `WM_StartNormally` to
itself and `ShowStartupForm` runs `StartupForm.ShowModal`):

```pascal
procedure TCompileForm.FormCloseQuery(Sender: TObject;
  var CanClose: Boolean);
begin
  if IsWindowEnabled(Application.Handle) then
    CanClose := ConfirmCloseFile(True)
  else
    { CloseQuery is also called by the VCL when a WM_QUERYENDSESSION message
      is received. Don't display message box if a modal dialog is already
      displayed. }
    CanClose := False;
end;
```

`ShowModal` disables the thread's other windows (the VCL's
`DisableTaskWindows`), `Application.Handle` (the zero-size `TApplication`
window, 0x45) included, so with the Welcome dialog open the main form answers
FALSE. Windows 98 cancels the shutdown in the same state ("If any
application returns zero, the session is not ended"). With the dialog
dismissed the form answers TRUE (nothing to save), and the shutdown goes on.

Limit of this proof: the 5.2.3 source is not in the public repository (its
history starts later); the excerpt is from 5.5.9. The log has no record of
the answer itself. The records added by this change (below) make the next
run of the case state it.

The other four cases (`nsis3`, `is5`, `winzipse-ut`, `setupfactory-5`) have
no capture in this worktree. `is5` and `winzipse-ut` have `installer-exit`
as `required: false`, so their Shut Down runs with the setup still open;
`tests/suites/acc-hl.json` already records that the InstallShield 5 engine
refuses WM_QUERYENDSESSION while it runs. No cause is claimed for them here.

## Windows behaviour (sources)

- WM_QUERYENDSESSION: "If any application returns zero, the session is not
  ended. The system stops sending WM_QUERYENDSESSION messages as soon as one
  application returns zero. After processing this message, the system sends
  the WM_ENDSESSION message with the wParam parameter set to the results of
  the WM_QUERYENDSESSION message." "By default, the DefWindowProc function
  returns TRUE for this message."
  <https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-queryendsession>
- WM_ENDSESSION: wParam TRUE "the session can end any time after all
  applications have returned from processing this message".
  <https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession>
- Logging Off: "the system sends the WM_QUERYENDSESSION message to each
  window"; "If any application returns FALSE when processing this message,
  the log-off operation is canceled."
  <https://learn.microsoft.com/en-us/windows/win32/shutdown/logging-off>
- Platform SDK of 1998, WM_QUERYENDSESSION (mirror of the MSDN Library):
  "Windows 95: After all applications return TRUE for this message, they
  receive the WM_ENDSESSION and they are terminated"; Windows NT ends each
  application as it answers.
  <https://techshelps.github.io/MSDN/SYSMGMT/devdoc/live/pdsms/shutdown_83se.htm>
- ExitWindowsEx: "running applications are allowed a specific amount of time
  to respond to the shutdown request. If this time expires before all
  applications have stopped, the system displays a user interface that
  allows the user to forcibly shut down the system or to cancel the shutdown
  request." EWX_FORCE: "the system does not send the WM_QUERYENDSESSION
  message". EWX_FORCEIFHUNG (Windows 2000 and later): "the system forces
  hung applications to close and does not display the dialog box."
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex>;
  the 1998 page (the dialog lets the user close the application, retry or
  cancel; EWX_FORCEIFHUNG marked "Windows NT 5.0 and later"):
  <https://techshelps.github.io/MSDN/SYSMGMT/devdoc/live/pdsms/shutdown_3ago.htm>
- `HKCU\Control Panel\Desktop` (Windows 2000 Registry Reference):
  HungAppTimeout, REG_SZ, 5000 ms
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978614(v=technet.10)>);
  WaitToKillAppTimeout, REG_SZ, 20000 ms: "When the time specified in this
  entry expires, the End Task dialog box appears, stating that the process
  did not respond. If the value of AutoEndTasks is 1, the system ends the
  process automatically"
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978624(v=technet.10)>);
  AutoEndTasks, default 0
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc736867(v=ws.10)>).
  No Windows 98 document found gives these values; they are the documented
  Windows defaults already used by `DESK_HUNG_NS` and `DESK_WAIT_TO_KILL_NS`
  (`docs/validation/t23-win32-hang-shutdown-2026-10-25.md`).
- "Not responding": SendMessageTimeout "considers that a thread is not
  responding if it has not called GetMessage or a similar function within
  five seconds"
  (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessagetimeouta>).
- Windows 98 Resource Kit (`build/rskt`): ch. 25 `wrkc25_5.htm`, "If an
  application stops responding, you can press CTRL+ALT+DEL to display the
  Close Program dialog box, and then close the unresponsive application
  without affecting other running tasks"; ch. 30 `wrkc30_4.htm`, the alarm
  option "Force standby or shutdown even if a program stops responding".
  The kit has no text on WM_QUERYENDSESSION or on shutdown timeouts.
- Wine 10.0 `programs/wineboot/shutdown.c`
  (<https://github.com/wine-mirror/wine/blob/wine-10.0/programs/wineboot/shutdown.c>):
  `EnumWindows` without a visibility test (hidden top-level windows are
  asked); a window whose `SendMessageCallbackW` fails is left out of the
  count, not taken as a refusal; "If the window was destroyed while the
  message was in its queue ... Ignore it" (`lresult = TRUE`); after
  `MESSAGE_TIMEOUT` 5000 ms the End Task dialog (`IDD_ENDTASK`): End Task
  calls `TerminateProcess` and counts as agreement, Cancel refuses; a FALSE
  still gets WM_ENDSESSION with wParam 0 and stops the loop. Its
  `ExitWindowsEx` (`dlls/user32/user_main.c`) maps EWX_FORCE to
  `wineboot --kill` and EWX_FORCEIFHUNG to `--end-session --force`.

## What was already right

Checked against the sources above, unchanged:

- Every top-level window of every live Win32 process is asked, hidden ones
  included: `W32R_WINDOW_ENUM` lists every window with no parent and
  `wr_end_call` never looks at visibility. Message-only windows (parent
  `HWND_MESSAGE`) are not top-level windows.
- All queries first, then WM_ENDSESSION to the windows asked (the Windows 95
  order).
- A FALSE cancels: later windows are not asked, the windows asked get
  WM_ENDSESSION(FALSE), nothing is closed.
- A window not fetched for 5 s is "not responding" (End Task / Cancel), also
  when its process has no window on the desktop; End Task ends the process
  and the session goes on.
- A destroyed window agrees (`sdk/win32/user32/session.c`).

## Defects found and fixed

| Defect | Fix | Test |
| --- | --- | --- |
| The log could not tell a refusal from a lost message: the turn record showed the first poll only, the refusal named no window | Desktop records `end-session win32 fetched pid= hwnd= after_ms=` and `end-session win32 refused pid= hwnd= turn_pid= turn_hwnd= fetched= after_ms=`; w32srv records `[win32] end-session refused pid= tid= hwnd= asked= of=`; USER32 records `[user32] end-session refused pid= tid= hwnd= message=0011 class= enabled= visible=` (and `window-gone`). STATUS returns the refusing window (count, type). The session-end notice names the refusing program's window | `server_endsession_test.c` case 1; `fx_endsession_test.h` cases 1, 2 |
| A refusal reached the desktop only after every WM_ENDSESSION(FALSE) was answered; a HOLD session had no bound there and reported no window, so a window that agreed and then stopped taking messages left the session pending for ever with no dialog | STATUS key 4 (`W32R_SESSION_REFUSING`): the refusal is known at once; each WM_ENDSESSION(FALSE) is passed over 5 s (HungAppTimeout) after its turn begins, recorded | `server_endsession_test.c` case 4 |
| w32srv ignored the kernel's answer to `W32_SVC_NOTIFY`: a window whose thread could not be notified was marked notified and never tried again | The answer is kept (`session_reach`): a refused notification is tried again every 250 ms and STATUS says `W32R_SESSION_UNREACHABLE`; the desktop records it once. It is never an answer: after 5 s the window is not responding (End Task dialog) | `server_endsession_test.c` case 3; `fx_endsession_test.h` case 3 |
| The system's own end of session (SIGTERM from the kernel's power stage, `src/kernel/proc/power_end.c`: remote restart, update) opened the End Task dialog and waited for a user who is not there, until the kernel killed the desktop | `struct desk_session.unattended` (set by `system_end_service` only): a program not responding is ended without a dialog at the HungAppTimeout; a program still holding its query 20 s (WaitToKillAppTimeout) after it took it is ended too, prompt or not; the DOS warning is answered Yes at 20 s | `fx_endsession_test.h` cases 4, 5 |

One existing assertion stated the behaviour that changed and was rewritten:
`tests/host/win32/shell/shell_test.c` expected STATUS key 0 with no window
right after a refusal in a HOLD session; it now expects key 4 with the
refusing window, and key 2 with that window once WM_ENDSESSION(FALSE) is
answered.

A user's Shut Down, Restart or Log Off is attended and keeps the Windows 98
rule: the End Task dialog, a program's own prompt and the DOS warning wait
for the user (`fx_endsession_test.h` case 6 and the existing cases of
`end_session_test.h` and `hang_close_test.h`).

Not changed: a window whose thread no longer exists is still treated as not
responding (the directive's rule), although Wine leaves such a window out.
Leaving it out would need the kernel to tell "no such thread" from "thread
stopped" in `W32_SVC_NOTIFY` (both are error 5 today).

## Host tests

| Test | Before (unchanged state machine) | After |
| --- | --- | --- |
| `tests/host/win32/server_endsession_test.c` (`test_server_endsession.py`): refusal named at once, hidden windows asked, unreachable/unfetched never an answer, refusal behind a hung window, plain session unchanged | abort at case 1, `s.key==W32R_SESSION_REFUSING && s.count==DELPHI && s.type==form` | 5 PASS |
| `tests/host/desktop/fx_endsession_test.h` (`launch-test --end-session`, also run by `test_desktop.py` `test_shell_launcher`): refusal, hidden window, undeliverable, unattended, unattended questions, attended | the 34 existing end-session cases pass, then abort at case 1, `!d->session.state && ...` (the refusal is not acted on) | 34 existing + 6 PASS |

## DOS windows and native programs (item 4)

Read, unchanged, consistent with the model:

- Registered native windows get `QUERY_END_SESSION`; a veto cancels, the
  programs that agreed get `END_SESSION(0)`; unregistered ones agree as
  `DefWindowProc` does (`docs/design/desktop-shell.md`, G3).
- A native program that stops answering PINGs for 5 s after its query gets
  the same End Task dialog.
- A DOS window answers `DOS_ACTIVE` only when its program runs and its
  properties say "Warn if still active" (`apps/dosbox/dosbox.c`); the warning
  waits for the user, No cancels, Yes ends the VM at the closing stage.
- One difference from Windows remains by design: the native program that
  vetoes gets no `END_SESSION(0)` (it knows its own answer); the Win32 window
  that refuses does get WM_ENDSESSION(FALSE).

## Evidence still needed (QEMU, run by the lead)

1. `acc-installers`, case `acc-installer-inno5`, on an image built from this
   branch: expected between `end-session begin` and `end-session cancelled`
   the three records `[user32] end-session refused pid=<compil32> ...
   class=TCompileForm enabled=0 visible=1`, `[win32] end-session refused
   pid=<compil32> ...` and `[desktop] end-session win32 refused pid=<compil32>
   hwnd=00000049 ...`. `enabled=0` confirms the modal dialog as the cause.
   The step `sd-power` still fails until the case dismisses or closes
   Compil32 first (decision 1 of the report).
2. The same suite, cases `acc-installer-nsis3`, `-is5`, `-winzipse-ut`,
   `-setupfactory-5`: the same three records, or `end task dialog
   kind=not-responding`, name each case's cause.
3. `acc-t23` shutdown items and `sec-users` (SU-14 and the log off cases):
   regression of the attended session.
