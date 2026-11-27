# fx-instexit: installers that start DOS or Win16 programs from Win32

Directive: `docs/directives/fx-instexit.md`. Work of 2026-11-27 in `wt/instexit` (base 3c6ac4cf6).
Host tests only: no QEMU, image build or hardware run was made for this record. The QEMU runs owed
are listed at the end. Commands and exit codes: `build/codex/instexit-report.md`.

Evidence: the four failing `acc-installers` cases on image 97a4e40b (build 785bdf3ce), runs
`a018db65` (dos-from-win32), `59d52159` (dos-pipe), `25f4a0a4` (win16-winexec-bat) and `b934bd87`
(restart): `result.json`, `serial.log` and the failure screens copied by the lead, and the runs'
retained overlays, read in place and read-only (a small qcow2 L1/L2 reader over the unchanged base
image; no QEMU tool, no export, nothing written).

## Sources

- Windows 98 Resource Kit (owner's copy, `build/rskt`):
  - chapter 25, `wrkc25_1.htm`: "Each MS-DOS-based application runs in its own VM."; `wrkc25_3.htm`,
    Programs tab: the window closes "after the batch file has finished" with Close on exit.
  - chapter 5, `wrkc05_4.htm`: "The default Windows 98 environment includes the following:
    tmp=c:\windows\temp temp=c:\windows\temp prompt=$p$g path=c:\windows;c:\windows\command
    comspec=c:\windows\command\Command.com".
- Microsoft KB Q150956, "Redirection Issues on Windows 95 MS-DOS Applications"
  (https://techshelps.github.io/MSDN/KB/Source/win32sdk/q150956.htm): an MS-DOS child inherits the
  redirected standard handles of the console it shares. KB Q83301 (WINOLDAP ends with the DOS
  program's exit code, https://jeffpar.github.io/kbarchive/kb/083/Q83301). Both as recorded in
  `docs/validation/fx-dosfromwin.md`.
- Microsoft Learn (read 2026-11-27), CreateProcessA
  (https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa),
  bInheritHandles: "If this parameter is TRUE, each inheritable handle in the calling process is
  inherited by the new process."; lpCurrentDirectory: "The full path to the current directory for
  the process." (the page names no error code for a directory that cannot be used). STARTUPINFOA
  (https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfoa),
  STARTF_USESTDHANDLES: "the handles must be inheritable and the function's bInheritHandles parameter
  must be set to TRUE". Platform SDK GetTempPath Remarks for Windows 95/98
  (https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/filesio_78fc.htm, as recorded in
  `docs/validation/fx-inst-shellreboot.md`): TMP, else TEMP, else the current directory.
- Wine 10.0 (`build/external/wine-10.0`): `dlls/kernelbase/process.c` `create_vdm_process` (line
  361) and `create_cmd_process` (392): a DOS image is started through a helper process the caller
  holds, a batch file through the command interpreter; `create_process_params` (206): with
  `STARTF_USESTDHANDLES` the child's standard handles are the caller's. `dlls/kernelbase/file.c`
  `GetTempPathW`: TMP, TEMP, USERPROFILE, the Windows directory (the Windows NT order; Windows 98 stops
  at the current directory).
- Ralf Brown's Interrupt List, INT 28h, and the pinned FreeDOS kernel 2043 and FreeCOM 0.85a sources,
  as quoted in `docs/validation/fx-pmwvesa.md` (the keyboard peek at the entry of every INT 21h call
  with BREAK ON; INT 28h only while a character input function waits).
- Linux man-pages 6.19 `unix(7)`, SCM_RIGHTS (https://man7.org/linux/man-pages/man7/unix.7.html, read
  2026-11-27): "what is being passed is a reference to an open file description"; "Semantically, this
  operation is equivalent to duplicating (dup(2)) a file descriptor into the file descriptor table"
  of another process. The model of a descriptor handed over in a message; close-on-exec is a flag of
  the receiving descriptor (here always set on receipt, `execution-abi.md`).
- Repository contracts: `docs/design/execution-abi.md` (channel messages and attachments),
  `docs/design/user-security-kernel.md` (attachment row: "Rights may only be reduced. Cross-session/
  credential descriptor transfer is refused"), `docs/design/native-layout-contract.md` ("TEMP/TMP/TMPDIR
  use private Temp"; "WINDOWS TEMP ... select the committed session user").

## 1. dos-from-win32 and win16-winexec-bat: the DOS window never typed its command

What the runs show (same picture in both; `a018db65` three times, once per DOS run):

| Record | Meaning |
| --- | --- |
| `[win32] dos agent pid=13 kind=1`, `desktop: dos run pid=13 flags=0 result=0`, `[launch-stage] name=dosbox ... stage=vm-create` | the agent, the desktop request and the DOS Box all start |
| `[dosvm] kbd ... events=183` then `key ... code=012/032/019/01c` (E, M, P, Enter) in `a018db65`; `events=47`, last keys `I N 1 6 Enter` in `25f4a0a4` | the DOS Box typed the drive line and `CD D:\CIUKIOS\USERS\CIUKIU~1\APPDATA\LOCAL\TEMP` (`CD E:\WIN16`) and nothing after it: the event counts are exactly those two lines |
| `[dosvm] perf ... idle_28=36 idle_16=3` every 2 s from then on | FreeCOM waits at its prompt |
| no `dosbox: waited command ended`, no `dosbox: startup reveal`; screens: "Starting program / Loading CiukiDOS... / Preparing..." | the launch was given up before the command line; nothing was reported |
| `[win32] dos agent` again exactly 120 s later (`a018db65`), `COMPAT.LOG`: `FAIL dos-exe-exit-code exit=-2 (timeout)`; `W16B.LOG`: `OK winexec-bat`, `FAIL bat-output` | the callers waited their whole timeout |

Cause. Before the command line of a program with an explicit working directory the DOS Box reads the
guest's current directory (`CIUKI_DOSVM_SESSION`) at the first `CIUKI_DOSVM_SHELL_READY` after the
`CD` line and cancels the launch when it is not the requested one (`apps/dosbox/dosbox.c`
`autorun_step`). On build 785bdf3ce the monitor reported SHELL_READY during any keyboard-peek sleep of
the guest (`dosvm.c` `idle_wait_since`: every INT 16h wait counted as an input wait); FreeCOM's own DOS
calls inside `CD` each peek the console (BREAK ON), the eighth peek sleeps the VM, the DOS Box read
STATUS during that sleep and then read a directory that `CD` had not changed yet. It cancelled with a
notice that is invisible under the start panel and without any record; a waited window then stayed on
"Loading..." and never told its caller.

This is the misreading fx-pmwvesa (93f12599a, merged after the evidence build) removed for the
"close on exit" decision; the typist's gate reads the same STATUS bit. The host replay proves both
halves on the real guest (`tests/host/dos/dos_fromwin.py`, the unified guest with the pinned FreeCOM
on the production VM code, focused window):

| | 785bdf3ce's predicate (HEAD's `dosvm.c` with fx-pmwvesa's three lines reverted) | HEAD |
| --- | --- | --- |
| first SHELL_READY after `CD C:\COMPAT` | `at=0070:018c op=cd16` (the CON driver's INT 16h peek), directory `C:\` | `at=05f0:1519 op=cd28` (the kernel's INT 28h at the prompt), directory `C:\COMPAT` |
| `dos_fromwin.py` | FAIL, 13 checks | PASS |

Changes (`apps/dosbox/dosbox.c`):

- The directory is read again at the next prompts for `DOSBOX_DIRECTORY_SETTLE_MS` (1 s) before the
  launch is given up, so a guest that is still inside `CD` enters it and the command is typed.
- A launch that is given up is recorded (`dosbox: working directory not entered vm=.. generation=..
  want=.. got=.. error=..`) and ends the start panel: a waited or piped DOS Box reports `-ENOTDIR`
  (the agent's exit code 255, the "did not run" value) and closes at once with "Close on exit", as it
  already does when the program is not found; a window without it, and an ordinary shortcut launch, show "Program did not start" with the
  existing text instead of the pulse bar for ever.
- `tests/host/dosvm_guest.c`: with `GUEST_SESSION=1` the runner prints, per typed line, the first
  SHELL_READY seen (`H61 TYPIST`: tick, directory, the wait's address and opcode) and the session and
  launch facts (`H61 SESSION`).

Not changed: the monitor (`src/kernel/vm`). fx-pmwvesa's rule is what makes the gate exact.

## 2. dos-pipe: the agent ended with 255 before the desktop saw the request

Run `59d52159`: `[win32] dos agent pid=13 kind=1`, the agent's `stage=ready`, then at once
`[win32] exit pid=13 code=000000ff`; no `dos run` line of the desktop; `COMPAT.LOG`:
`FAIL dos-pipe-stdout output=`, `FAIL dos-pipe-exit-code exit code is not 5`.

Cause 1 (kernel). With `STARTF_USESTDHANDLES` on anonymous pipes the agent attaches its descriptors
0-2 to `DESK_DOS_RUN` (`sdk/win32/dosagent/main.c`). `channel_send` accepted surfaces only
(`surface_attachment`: any other description is EBADF), so the send failed and the agent ended with
"desktop-request", 255. The Terminal's `DESK_DOS_PIPE` (fx-bc-dospipe, host-tested only) sends its
pipes the same way and failed the same way on the kernel.

Cause 2 (desktop), found by reading the path the request never reached: attachments arrive
close-on-exec, and `proc_fd_validate` refuses a close-on-exec descriptor as the source of an explicit
spawn mapping (EBADF). The desktop mapped the three received descriptors to the DOS Box's 0, 1 and 5
without clearing the flag, so the DOS Box could not have been spawned.

Changes:

- `src/kernel/proc/channel.c` `pipe_attachment`: an end of an anonymous pipe may be a message
  attachment when the sender may use it itself and the receiving endpoint is bound to the same
  credential as the end (EACCES, EPERM otherwise; EBADF for every other kind, as before). The open
  description travels (same end, same access) and arrives close-on-exec. `channel_endpoint_inherited`
  counts an end queued in a message as held, so its creator's close after the send does not revoke the
  side before the receiver has it. Contract text: `docs/design/execution-abi.md` (fx-instexit
  amendment) and the syscall rows 63/64 of `docs/design/user-security-kernel.md`.
- `apps/desktop/launch_fds.h` `desk_launch_pipe_inheritable`, called by `launch_prepare`
  (`apps/desktop/desktop.c`): the three handed descriptors get close-on-exec cleared before the
  spawn mapping; a failure fails the launch and leaves the descriptors with the request, which closes
  them.

The security rule is unchanged in substance: an anonymous pipe end could already reach another
process of the same credential by inheritance (`proc_inherit` requires `security_same`,
`channel_process_prepare` checks the bound credential), every transfer still checks the user's
credential against the end's (`channel_pipe_rw`, `channel_pipe_end`), and no other object kind became
attachable. Limit kept as it was: a pipe is revoked when its creator's process ends
(`channel_security_revoke`); the Win32 parent and the Terminal outlive the DOS run.

## 3. restart: `copied` failed with every copied file correct

Run `b934bd87`: all three `files` rows match (FINAL.DAT moved into place, WININIT.BAK, child.done by
both RunOnce children), the `absent` and `registry_present` rows are satisfied, and all seven
`text_absent` rows say `"exists": false` for `C:\WINDOWS\TEMP\SHELLAUD.LOG`. The overlay holds the file
at `C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp\SHELLAUD.LOG` (501 bytes), where the session's
WINDOWS\TEMP view put it.

Cause 1 (runner). `win32_inventory.probe` resolved the `text_absent` paths with the machine views
only; the `files` rows have used the spec's `profile_uid` since fx-accinst. The `absent` patterns
over `C:\WINDOWS\TEMP` had the mirror defect: no file of the user's Temp could match them, so
`OLD.TMP`/`NEW.TMP` left there would have passed.

Change: `acceptance.disk_probe` passes `profile_uid` to the probes; `text_absent` resolves the path
for that account, `absent` also matches the session-view spellings of that account's files
(`native_paths.Layout.logical_spellings(path, profile)`); an account without a committed profile is a
probe error. No pattern or expected value was changed.

Cause 2 (system answer, not changed here: decision 1 of the report). With the file found, six rows
pass on the run's own disk and one reports a real divergence:

```
text_absent {'path': 'C:\\WINDOWS\\TEMP\\SHELLAUD.LOG', 'exists': True, 'count': 2, 'present': ['temp_length=', 'temp=']}
```

The log says `temp_length=46`, `temp=C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp\`; the case expects
Windows 98 SE's `C:\WINDOWS\TEMP\` (16). `GetTempPathA` itself follows the Windows 95/98 rule
(`sdk/win32/kernel32/dirs.c`); the value comes from the session's environment: in a profile session
`sdk/win32/services/start.c` DOS-spells the kernel-generated `TEMP`/`TMP` (the profile's private
Temp), a choice pinned by `tests/host/win32/native_session_test.c` (fx-layout L5). The case and that
test contradict each other; the kernel already shows the session user's private Temp at
`C:\WINDOWS\TEMP` (`config/native-layout-folders.json`), so the Windows 98 spelling would name the
same directory.

## Host tests

| Test | What it checks | Before |
| --- | --- | --- |
| `tests/host/dos/dos_fromwin.py` (DOSFW) | on the real guest: the first SHELL_READY after the `CD` line is the prompt's INT 28h with the new directory; EXIT3.EXE (draws nothing) returns with 0003 and no launch failure; `COMMAND.COM /C <batch> <arg>` and `COMMAND.COM /c echo hi> CMD.TXT` return 0 and write their files; a missing program fails the launch | FAIL with 785bdf3ce's predicate (13 checks: `op=cd16`, directory `C:\`) |
| `tests/host/desktop/dosbox_loading_test.c` scenarios 63, 64, 65 (`test_dosbox_waited_directory`) | a waited program whose directory the guest never enters: `-ENOTDIR` reported, exit 255, window closed (Close on exit) or "Program did not start" until closed (off), the serial record, no command typed; a directory entered 300 ms after the first read: the command is typed, exit word reported | does not build (`autorun_cancelled`); behaviourally the window stays on the start panel and scenario 65 is cancelled |
| `tests/host/desktop/dosbox_properties_test.c` `launch_tests` | the typist: a mismatch is re-read only at prompts for 1 s, then cancels and tells the main loop; one that settles types the command | asserted the cancel at the first read |
| `tests/host/proc/pipe_test.c` `pipe_attachments` (`tests/host/proc/test_pipe.py`) | production channel, descriptor and spawn code: both ends (output twice) sent to a same-credential peer; creator's close in transit revokes nothing; same descriptions, same access, close-on-exec; an explicit spawn mapping is refused (EBADF) until the flag is cleared, then the child holds the ends and `channel_pipe_end` accepts them; data, EOF when every writer is gone; EBADF/EACCES/EPERM refusals keep no reference; reclamation | FAIL at the send (`pipe_test.c:95`, EBADF) |
| `tests/host/desktop/launch_fds_test.c` (`test_dos_launch_descriptors`) | the desktop's helper on real descriptors: the flag is cleared on the three handed ends only, a stale descriptor fails with EBADF, nothing is closed | no helper |
| `tests/host/test_win32_native_evidence.py` `test_restart_probes_follow_the_initiating_users_session_views` | the restart case's own spec on an authored native-layout volume with a committed allocation table: log found, Windows 98 facts pass, the run's `temp=` answer fails with its two lines, `OLD.TMP`/`NEW.TMP` in the user's Temp fail, another account's Temp is not this session's, no profile is a probe error, a spec without `profile_uid` is unchanged | `exists: false` for every row (asserted in the test against the old probe arguments) |

## Owed QEMU runs (lead)

1. `acc-installer-dos-from-win32`, `acc-installer-win16-winexec-bat`: expected
   `desktop: dos run pid=N flags=0|2 result=0`, three typed lines, `dosbox: waited command ended ...
   exit=0x80000003 ... close=1` (EXIT3.EXE), `dosbox: pipe ended status=3`, then the batch and the
   shell with status 0. If a window still stays on its start panel there is now a line
   `dosbox: working directory not entered ... want=... got=... error=...` that says why.
   Not provable on the host: the guest's D: (the host C:, the user's Temp through the DOS file
   gate, writable for BAT.TXT/CMD.TXT) and E: (the installer CD), and for the Win16 batch
   `D:\WINDOWS\TEMP\W16BAT.TXT` reaching the session user's Temp through the DOS view.
2. `acc-installer-dos-pipe`: expected `desktop: dos run pid=N flags=1 result=0`, a DOS Box with
   `--waited --pipe`, `dosbox: pipe command ended ...`, `dosbox: pipe ended status=5`, `COMPAT.LOG`
   with `OK dos-pipe-stdout` and `OK dos-pipe-exit-code`. The Terminal's DOS pipeline
   (fx-bc-dospipe section 6) depends on the same two fixes.
3. `acc-installer-restart`: with the probe fixed the case reports `temp_length=`, `temp=` until
   decision 1 is taken; every other row passes on run `b934bd87`'s own disk.
