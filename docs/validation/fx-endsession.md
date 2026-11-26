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

## Round 2 (2026-11-26): the cases close what they leave open, AutoEndTasks

Lead decisions (`docs/directives/fx-endsession.md`, "Round 2"): the cases
close the program the installer launched before Shut Down; the wizard sends
keys only to the installer's own windows; AutoEndTasks, HungAppTimeout and
WaitToKillAppTimeout are read from the registry; unreachable windows keep
the End Task dialog. No QEMU run was made; the runs are listed at the end.

### Which key reached the Welcome window (correction of round 1)

Round 1 wrote that the acceptance wizard pressed Enter on the CiukiOS Welcome
window. The capture does not show that. `result.json` of the run:

| Step | Time | Stimulus | Serial |
| --- | --- | --- | --- |
| `installer-exit` (wizard) | 158.2 s to 252.3 s | eight Enter, every one with `focus pid=13` (the setup process) | lines 1485, 1857, 2575 `keys pid=13 ... key=enter` |
| `installer-exit` | until 262.8 s | none: `wizard_wait` `last_focus` is `focus pid=10 ... app=welcome`, blocked 100 polls by "screen not still" | line 2717 `focus pid=10 window=1 ... app=welcome` |
| `sd-shutdown` | 267.84 s | `esc` | line 2975 `keys pid=10 window=1 internal=0 key=esc app=welcome` |
| | | | line 2985 Compil32's main window is shown; line 2994 `foreground refused pid=15 window=20 why=activate foreground=10 input=10` |

So the key that went to another process after Compil32 was started, and ended
its launch grant, was the first `esc` of the Shut Down script, sent 5 s after
the installer's exit while Compil32 was still loading (its first window came
7 s after its start record). The wizard did not press on Welcome in that run
only because the screen never stayed still for 4 s: its `press_when` matched
any application window, Welcome included. Both are fixed below: the wizard by
process identity, the race by closing what the installer started before the
Shut Down keys are sent.

### Runner (`scripts/test/acceptance.py`)

- **Process identity.** `Programs` follows the Win32 processes of the boot
  from the kernel's `[win32] start pid= exe=` and `[win32] exit pid=` records
  (`src/kernel/proc/win32/diagnostics.c`), their windows from the desktop's
  `window pid= window= owner= modal= state= title=` record and the last
  `focus pid=` record (`apps/desktop/input.c`). The serial log has no parent
  record, so the installer's processes are those started at or after the
  step that started it: the stub and everything started after it.
- **Wizard `programs`** (an earlier step's name): a key is pressed only while
  the focused window belongs to such a process, still running. A focus on
  another program is counted as `focus on another program` in `wizard_wait`;
  each logged press carries `pid` and `exe`. Files windows opened over the
  last page are still closed by `close_when`.
- **Step `close_programs`**: the same processes (`since`), while one has a
  shown or minimized window: wait for a still screen (`idle`, 3 s), bring a
  window of theirs forward when another program has the focus (Alt held, Tab
  once, then twice, and so on, at most `front_max` attempts: the desktop's
  switcher lists windows most recently active first, `apps/desktop/shell.c`
  `switcher_start`, so attempt n reaches a window not tried yet), press
  `keys` (Alt+F4) on it, again for each dialog, until the process exits (at
  most `max` presses a process). It passes when nothing of theirs is open:
  `quiet` (3 s) without a new process, or `grace` (20 s) for processes that
  never show a window, listed in `left_running` and left to the end of
  session. It fails naming the image, its windows and the focus record.

### Cases

- `scripts/test/installer_cases.py`: `wizard()` carries `programs:
  installer-start`; `shutdown_steps()` begins with `installer-leftovers`
  (`close_programs`, `since: installer-start`). `tests/suites/acc-installers.json`
  regenerated: 48 cases, 38 wizard steps.
- Edited by hand, the same step before the shutdown step, all Win32 programs
  of the boot: `acc-t23` (`acc-installshield5` `is5-leftovers`,
  `acc-uninstall-win32` `sd-leftovers`), `acc-starcraft`
  (`acc-starcraft-install` `sc-leftovers`, and its wizard carries `programs:
  setup-start`), `acc-hl` (three cases, `w-leftovers`), `acc-worms` (two
  cases, `w-leftovers`).
- The shutdown steps are unchanged in every case (`sd-power` and its twins
  keep their three records and two failure patterns, required). The new step
  is recorded and not required: a program that could not be closed is judged
  by what Shut Down then does.

### AutoEndTasks, HungAppTimeout, WaitToKillAppTimeout

Sources:

- Windows 2000 Registry Reference, `HKCU\Control Panel\Desktop`:
  AutoEndTasks, REG_SZ, 0 or 1, default 0: 0 "Processes do not end
  automatically. The system waits until the process ends, and, if the
  process takes more time than the value of the HungAppTimeout entry, the
  End Task dialog box appears"; 1 "Processes end automatically."
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978604(v=technet.10)>);
  HungAppTimeout, REG_SZ, milliseconds in decimal, default 5000
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978614(v=technet.10)>);
  WaitToKillAppTimeout, REG_SZ, milliseconds in decimal, default 20000:
  "When the time specified in this entry expires, the End Task dialog box
  appears, stating that the process did not respond. If the value of
  AutoEndTasks is 1, the system ends the process automatically."
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc978624(v=technet.10)>).
- Microsoft KB Q123058, "Closing Timed-Out Applications Without Choosing End
  Task" (Windows NT 3.5; mirror
  <https://jeffpar.github.io/kbarchive/kb/123/Q123058>): the same three
  names under `HKEY_CURRENT_USER\Control Panel\Desktop`; AutoEndTasks: "Any
  non-zero value causes End Task to automatically be selected; the dialog
  box is not displayed."
- ReactOS `win32ss/user/winsrv/init.c`
  (<https://doxygen.reactos.org/d8/daf/win32ss_2user_2winsrv_2init_8c_source.html>):
  `GetTimeouts` sets AutoEndTasks FALSE, HungAppTimeout 5000,
  WaitToKillAppTimeout 20000, then reads the three values of the current
  user's `Control Panel\Desktop`; `GetRegIntFromID` takes REG_SZ as decimal
  text and REG_DWORD as is, anything else leaves the default.
  `usersrv/shutdown.c`
  (<https://doxygen.reactos.org/db/dfa/win32ss_2user_2winsrv_2usersrv_2shutdown_8c_source.html>):
  `NotifyTopLevelWindow` gives the window's message HungAppTimeout, plus
  WaitToKillAppTimeout when AutoEndTasks is 0, and waits HungAppTimeout
  before its timeout branch; `SendClientShutdown` maps the answer
  `MCSR_DONOTSHUTDOWN` to `QUERY_RESULT_ABORT` with no test of AutoEndTasks.
  Only lines 1 to 331 of that file were read: what its timeout branch does
  with AutoEndTasks is taken from the Microsoft texts above, not from it.
- Windows 98: no Microsoft text was found. The Resource Kit book and media
  (`build/rskt`, `third_party/mswin98rskt`) do not contain any of the three
  names, and two web searches returned no Windows 95/98 Microsoft document.
  The names, types and defaults used are those of the Windows NT line above.
  Whether Windows 98's USER reads them is not established here.

Implementation (`apps/desktop/endtask_values.h`, `endtask_settings.h`,
`endtask_registry.inc`, `client.c`, `desktop.c`; rules in
`docs/design/desktop-shell.md`):

- The values are read on a worker at logon and before every end of session
  the shell begins (the request waits for one fresh read, at most 2 s); a
  session a program begins gets its own read, applied when it arrives.
- HungAppTimeout and WaitToKillAppTimeout replace the two constants in the
  end of session, End Task and a window's close.
- AutoEndTasks = 1: End Task without the dialog at HungAppTimeout for a
  program that is not responding; a program still holding its query at
  WaitToKillAppTimeout is ended, its own prompt included; Win32 programs not
  finished WaitToKillAppTimeout after WM_ENDSESSION(TRUE) are ended once
  without the "Some programs are still running" dialog. A FALSE still
  cancels; the DOS warning still waits for a user who is there; a dialog the
  user asked for stays.
- Default AutoEndTasks = 0: an unreachable or unanswering window gets the End
  Task dialog as in round 1.

Not done: w32srv's 5 s bound for a window that does not take
WM_ENDSESSION(FALSE) does not follow HungAppTimeout. A HungAppTimeout below
5 s shortens the wait only for a window that has not fetched its message or
cannot be reached; a program that fetched it is marked unresponsive by the
fixed 5 s PING rule first.

### Host tests (round 2)

| Test | Before | After |
| --- | --- | --- |
| `tests/host/test_endsession_cases.py` (16 tests: wizard identity, `close_programs` on the lines of the failing run, generated and hand-edited suites, validation) | on a `git archive HEAD` export with this file added: 16 of 16 fail (58 failures, 50 errors with subtests); the old wizard sends 25 and 40 Enter to Welcome in the two behaviour tests | 16 pass |
| `tests/host/desktop/endtask_registry_test.c` (`tests/host/test_endtask_registry.py`): reader and worker | does not compile on HEAD (`endtask_settings.h` does not exist) | 2 PASS |
| `tests/host/desktop/fx_endsession_test.h` cases 7 to 11 (`launch-test --end-session`): AutoEndTasks, its questions, HungAppTimeout with AutoEndTasks 0, a refusal with AutoEndTasks 1, the power stage | does not compile on HEAD (`no member named 'endtask' in 'struct desktop'`) | 45 PASS (34 + 6 of round 1 + 5) |

### Evidence still needed (QEMU, run by the lead)

1. `scripts/test/acceptance.sh --suite acc-installers --case
   acc-installer-inno5` on an image built from this branch. Expected:
   `installer-leftovers` passes with `closed` naming
   `C:\Program_Files\Inno_Setup_5\Compil32.exe` (two Alt+F4: the Welcome
   dialog, the main window); `[win32] exit pid=<compil32>`; then
   `[console] [desktop] end-session settings AutoEndTasks=0
   HungAppTimeout=5000 WaitToKillAppTimeout=20000 registry=0` before
   `end-session begin`; no `end-session win32 refused`; `sd-power` passes.
   If Alt+F4 does not close the VCL dialog or form, the step's reason names
   the window in front.
2. The same suite, cases `acc-installer-nsis3`, `-is5`, `-winzipse-ut`,
   `-setupfactory-5`: each `close_programs` record (`closed`,
   `left_running`, or the failure text) and the round 1 records name what
   was open.
3. The whole `acc-installers` suite: regression of the wizard's `programs`
   rule. A case whose page stays behind another program now waits instead of
   pressing there; `wizard_wait.blocked` counts `focus on another program`.
4. `acc-t23`: `acc-installshield5`, `acc-uninstall-win32`, the shutdown and
   restart items and `sec-users` (log off): every end of session now waits
   for one registry read first (the `end-session settings` record).
   `acc-starcraft`, `acc-hl`, `acc-worms` where their media are present.
5. AutoEndTasks on the image has no acceptance case: with
   `HKCU\Control Panel\Desktop` `AutoEndTasks` = `1` and a program that does
   not answer, Shut Down must record `end-session AutoEndTasks: pid= not
   responding, ended` and no `end task dialog`.
