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

## Round 2 (2026-11-27): TMP, TEMP and GetTempPath of a logon session

Lead decision 1 of the directive's Round 2: a Win32 program of a logon session reads Windows 98's
`C:\WINDOWS\TEMP` (the compatibility view the kernel maps to the user's own Temp); native programs keep
their native path. Decisions 2, 3 and 4 of round 1 were accepted as written (the attachment rule has
a separate design review queued); nothing of round 1 changed.

Sources read for this round:

- Resource Kit chapter 5 (`build/rskt/wrkc05_4.htm`): "Windows 98 passes the initial environment to
  Command.com with the correct Windows and Windows Command directories already in the path and with
  the environment variables PROMPT, TMP, and TEMP already set. (TEMP= and TMP= indicate locations for
  temporary directories; both are specified for compatibility reasons.)"; "The default Windows 98
  environment includes the following: tmp=c:\windows\temp temp=c:\windows\temp ...".
- Resource Kit chapter 7 (`build/rskt/wrkc07_3.htm`): "In the \Profiles subdirectory of the \Windows
  directory, a folder is created for each user who has a profile on that computer. Each of these
  folders contains the following:" User.dat, Application Data, Cookies, Desktop, Favorites, History,
  My Documents, NetHood, Recent, Start Menu, Temporary Internet Files. No temporary folder: with user
  profiles on, every user of a Windows 98 computer still has the one `C:\WINDOWS\TEMP`.
- Microsoft Learn, GetTempPathA
  (https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-gettemppatha, read
  2026-11-27): "The returned string ends with a backslash, for example, `"C:\TEMP\"`."; the return
  value is "the length, in TCHARs, of the string copied to lpBuffer, not including the terminating null
  character"; the Windows NT order (TMP, TEMP, USERPROFILE, the Windows directory). The Windows 95/98
  order (Platform SDK page above, read again 2026-11-27): "The path specified by the TMP environment
  variable." / "The path specified by the TEMP environment variable, if TMP is not defined or if TMP
  specifies a directory that does not exist." / "The current directory, if both TMP and TEMP are not
  defined or specify nonexistent directories." `sdk/win32/kernel32/dirs.c` already follows it
  (fx-inst-shellreboot) and is unchanged.
- Microsoft Learn, CreateProcessA, lpEnvironment (read 2026-11-27): "A pointer to the environment
  block for the new process. If this parameter is NULL, the new process uses the environment of the
  calling process." A block a Win32 parent hands over is therefore the child's block as it is.
- Wine 10.0 `dlls/kernelbase/file.c` `GetTempPathW` (line 2438): TMP, TEMP, USERPROFILE, the Windows
  directory, a backslash appended; the value comes from the process environment, as here.
- Repository: `src/kernel/fs/native_namespace.inc` (`/Windows/TEMP` -> `{profile}/AppData/Local/Temp`,
  session scope) and `native_namespace.c` `native_layout_map` (the view applies when the caller's
  credential is the session profile's account); `docs/design/user-security-kernel.md` ("children
  inherit it; only SYSTEM (the logon service) can create a process with a different credential"): every
  process of a logon session resolves `C:\WINDOWS\TEMP` to the same private Temp.

Where the old answer came from. The kernel launch gives a session `TEMP`/`TMP`/`TMPDIR` =
`/CiukiOS/Users/<name>/AppData/Local/Temp` (`src/kernel/proc/spawn.c` `credential_environment`).
`sdk/win32/services/start.c` builds the Win32 environment block from that native block and DOS-spelled
the three values, and derived the same long path when TMP/TEMP were absent. `GetTempPath` then
returned the 46-character `C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp\`.

Change:

- `src/shared/native_locations.h` `nl_location_private_temp(value, root)` (new, syntax only): VALUE is
  the native spelling of the private Temp of the native-layout profile ROOT, compared without case,
  with or without a final slash.
- `sdk/win32/services/start.c`: in a native-layout session (USERPROFILE is `/CiukiOS/Users/<name>` in
  either spelling) a `TMP` or `TEMP` entry whose value is that private Temp is emitted as
  `C:\WINDOWS\TEMP` (the key as inherited), and an absent `TMP`/`TEMP` gets the IO.SYS default
  `C:\WINDOWS\TEMP` that a profile-less process already got. Everything else is as before: another
  inherited value is DOS-spelled and wins (a directory of the user's choice, a folder below the private
  Temp, another account's Temp), a Win32 parent's own block passes unchanged, `TMPDIR` keeps the
  DOS-spelled private path, a layout-0 profile session keeps `<profile>\Local Settings\Temp` (that
  layout has no session view; its shared `C:\WINDOWS\TEMP` is writable by administrators only).
- `apps/desktop/win32_registry.c` `expand`: `%TEMP%`/`%TMP%` in a REG_EXPAND_SZ `UninstallString`
  follow the same rule, so the command line Add/Remove Programs starts carries the path the program
  itself reads. The REGISTRY service's and w32srv's own expansions (`apps/registry/restart_work.c`,
  `apps/w32srv/restart.c`) already used `C:\WINDOWS\TEMP`.
- Unchanged: the kernel launch block and `TMPDIR` (native programs: `apps/desktop/profile.h`
  `profile_temp`, `sdk/libciuki/posix.c`), `GetTempPath` itself, the DOS Box (its working directory is
  the caller's resolved native directory; CiukiDOS mode already sets `TEMP=C:\WINDOWS\TEMP`), where
  files land (the view names the same directory), the disk probes of the suites.

Effects worth knowing before the QEMU pass: every installer's temporary path is now 16 characters in
8.3 names, whatever the login (a login with a space no longer puts one into TEMP, the case
`sdk/win32/is5boot/main.c` `short_spelling` exists for; a Win16 `GetTempFileName` name is
`C:\WINDOWS\TEMP\~PREuuuu.TMP`), and all of it goes through the session view instead of the long
physical spelling.

Tests updated because they pinned the long spelling for Win32 programs:

| Test | Now |
| --- | --- |
| `tests/host/win32/native_session_test.c` (production `start.c`, `environment.c`, `dirs.c`) | `%TEMP%`, `%TMP%` = `C:\WINDOWS\TEMP`, `GetTempPathA/W` = `C:\WINDOWS\TEMP\` (16) for the kernel launch block and for a USERPROFILE-only block; new section 2b: key and path case, final slash, TMP and TEMP independently, TMPDIR unchanged, other values / a subfolder / another account's Temp / a look-alike name unchanged, a Win32 parent's long spelling unchanged with the default for the absent name; layout 0 unchanged also with the kernel's TMP/TEMP |
| `tests/host/security/identity_win32_test.c` | the two native-layout blocks carry `TMP=C:\WINDOWS\TEMP`, `TEMP=C:\WINDOWS\TEMP` |
| `tests/host/desktop/win32_adapter_test.c` | new rows: `%TEMP%|%tmp%|%USERPROFILE%` of an `UninstallString` without a profile, in a native session (exact, other case with a final slash, other directories, another account, a Win32-spelled value) and in a layout-0 session |
| `tests/host/win16/ui_services_test.c` | KERNEL.92/97 with the session's `C:\WINDOWS\TEMP\`; the long spelling kept as an inherited TEMP within the 144-byte buffer |
| `tests/host/win32/installers/test_is5boot.py` `native_environment`, `native_session`; `host_services.py` `Session.path` | the H1 native session hands `TEMP=TMP=C:\WINDOWS\TEMP` and resolves that name to the profile's Temp as the kernel's view does (`Services.views`); `test_host_services.SessionViewTests` checks the resolution without a PE |

Not changed: `tests/host/test_win32_native_evidence.py` uses the long spelling as the answer of run
`b934bd87` that the case must reject, and as the place where the files are; `tests/suites/*.json` and
`scripts/test/installer_cases.py` name files on the disk, not the program's answer.

## Round 3 (2026-11-27): pipe ends in a waiting send and after their creator's exit

The design review of the pipe-end transfer (`build/codex/instexit-channel-review.md`) found two P2
defects in `src/kernel/proc/channel.c`. Both are fixed; the contract text is the "fx-instexit round 3
amendment" in [user-security-kernel.md](../design/user-security-kernel.md) and the round 3 paragraph of
the attachment rule in [execution-abi.md](../design/execution-abi.md).

Sources (Microsoft Learn pages read on 2026-11-27; quotations are verbatim):

- [Anonymous Pipe Operations](https://learn.microsoft.com/en-us/windows/win32/ipc/anonymous-pipe-operations):
  "An anonymous pipe exists until all pipe handles, both read and write, have been closed." "All pipe
  handles are also closed when the process terminates." "The ReadFile call can also return if all
  write handles to the pipe have been closed or if an error occurs before the read operation has been
  completed."
- [Handle Inheritance](https://learn.microsoft.com/en-us/windows/win32/sysinfo/handle-inheritance): "A
  duplicated or inherited handle is a unique value, but it refers to the same object as the original
  handle."
- [Pipe Handle Inheritance](https://learn.microsoft.com/en-us/windows/win32/ipc/pipe-handle-inheritance):
  "When a child process inherits a pipe handle, the system enables the process to access the pipe."
  "When all write handles to the pipe are closed, the ReadFile function returns zero."
- [CloseHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle):
  "In general, CloseHandle invalidates the specified object handle, decrements the object's handle
  count, and performs object retention checks. After the last handle to an object is closed, the
  object is removed from the system."
- [DuplicateHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-duplicatehandle):
  "The duplicate handle refers to the same object as the original handle."
- [Creating a Child Process with Redirected Input and Output](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-a-child-process-with-redirected-input-and-output):
  "These pipe handles are specified in the STARTUPINFO structure, which makes them the standard handles
  inherited by the child process."
- Wine (reference implementation, `wine-mirror/wine` master, `server/handle.c`, `server/object.c`,
  `server/process.c`): `inherit_handle` and `copy_handle_table` copy the parent's entry and call
  `grab_object_for_handle( src->ptr )` (the child's entry points at the same object, one more
  reference); `process_killed` calls `close_process_handles( process )`, whose `handle_table_destroy`
  calls `release_object_from_handle( obj )` for each entry of that process only; `release_object`
  destroys an object when `!--obj->refcount`. A pipe a child inherited therefore outlives its parent.
- The Windows 98 Resource Kit (`build/rskt`) has no text on handle or anonymous-pipe lifetime; its
  pipe material is client-side named pipes for networks (chapter 29, "Client-Side Named Pipes").
- Repository: `src/kernel/proc/security.c` (`security_process_stopping` marks the subject not live and
  calls `channel_security_revoke`; `security_subject_live` is false for every member of a session
  that is not ACTIVE), `src/kernel/proc/process.c` (`proc_stop`, then `proc_collect`: thread operation
  cleanup before the descriptors are closed; `proc_discard`: after), `src/kernel/proc/spawn.c`
  `remote_descriptors` (pipe sides handed to a remote shell are rebound to it).

### P2-1: a waiting send's ends were revoked by a concurrent close

`channel_send` retains its attachments, then waits when the receiver's queue is full (64 messages).
In that wait the attached end was referenced only by the send's own operation record. The close rule
(`channel_fd_closed`) looked for the end in queued messages and in other processes, found neither when
another thread of the sender closed the sender's last descriptor, and revoked the side; the send then
completed and delivered an end that answered EACCES.

Change: sends that carry attachments are listed (`pending_sends`) from before the first end is
retained until the message is queued or the send is given up, and the one holder question of the
close rule (`channel_end_held`) counts an end in a listed send while its sender is live and not
stopping. When such a send is given up (`channel_cleanup`: signal, peer gone, a later attachment
refused, the sender stopping), each attached end its process no longer holds through a descriptor is
put through the close rule at that moment (`channel_end_closed`), so the close that found the send in
progress takes effect instead of being lost. The same question now requires a queued attachment's
receiving endpoint to be able to receive (open, not revoked, bound subject live); a message on an
endpoint that can no longer receive delivers nothing and no longer holds a side.

### P2-2: the creator's exit revoked ends another process still held

`channel_security_revoke` (the subject's exit) revoked every side bound to the ending subject. Both
sides of a pipe are bound to the process that created it, so a child that inherited redirected
standard handles, the session desktop and the DOS Box holding ends received from a DOS agent, and a
receiver with the ends still queued all lost the pipe when its creator ended (EACCES on every later
read and write).

Change: a side of an anonymous pipe that is still held (`channel_end_held`: a descriptor of another
live process with the bound credential, an end queued for an endpoint that can receive it, the
waiting send of another live process) is not revoked at its bound subject's exit. It stays bound to
the ended subject, whose credential `channel_pipe_rw`, `channel_pipe_end` and
`channel_process_prepare` still compare with every user, so only a live process with exactly that
credential (session id included) can use it; no later close revokes it; it closes at its last
release. Revocation at the exit is kept for a side nobody of that credential holds, and holders must
be live: a stopping process and every member of a closing session are none. Message endpoints,
service links, named pipes and mailslots are unchanged.

Consequences worth knowing:

- A reader whose writer's creator ended now drains the buffered bytes and then reads the end of file
  (Windows: ReadFile returns the data, then zero); before, its own side was revoked and the first
  read failed.
- A holder that closes its descriptor of a side whose creator has ended does not revoke the side
  (the holder is not the bound subject): an operation of another of its threads already inside the
  end runs to its natural end, as POSIX close does for a read in progress.
- Remote shells: their standard pipes are bound to the shell (`channel_endpoint_handoff`), so the
  shell's children of the same REMOTE credential keep them after the shell ends, until they close
  them or the REMOTE session ends (its members are then not live, and the sides are revoked as each
  holder ends).

### Host tests (round 3)

`tests/host/proc/pipe_test.c` on the production channel, descriptor, spawn, process and security code
(`tests/host/proc/test_pipe.py`, ASan/UBSan, leak detection on):

| Test | What it checks | With the committed `channel.c` (943410eea) |
| --- | --- | --- |
| `pipe_attachment_waits`, queued | 64 messages fill the queue; a send with the read end and the write end twice waits; in the wait the sender's descriptors of both ends are closed, then the receiver takes one message; the send succeeds; neither side is revoked; the receiver gets the same ends, `channel_pipe_end` accepts them, it reads the 7 bytes written before, writes 4, reads them, sees the end of file; heap and pages balance | FAIL `pipe_test.c:180` (both sides revoked at the close) |
| `pipe_attachment_waits`, interrupted | the same wait, the sender keeps a duplicate of the write end and a third reference stands for an operation inside the read end; the descriptors are closed, the send is interrupted (EINTR): the read end is revoked then (the operation gets EACCES) and closes at its release, the write end is untouched and answers EPIPE with SIGPIPE; the message with the ends was never queued | not reached (the first variant fails) |
| `pipe_attachment_waits`, sender ends | the sending process is stopped while its send waits: the send returns EACCES, both sides are revoked (its own waiting send holds nothing), collection releases everything; the receiver drains the 64 messages and reads the end of the link | not reached |
| `pipe_creator_exit` 1 | a child spawned with the ends as descriptors 0, 1 and 2 (`proc_spawn_file` with the map), the creator ends: no side revoked; the child's own child inherits them as standard handles, the child ends, the grandchild reads, writes, reads back, sees the end of file | FAIL `pipe_test.c:315` (run with `pipe_attachment_waits` left out of `main`) |
| `pipe_creator_exit` 2 | the DOS agent's path: ends sent to a peer, received, close-on-exec cleared, a child spawned with them as 0, 1 and 5, the receiver closes its copies, the sender ends: the child uses the pipe to the end of file | not reached |
| `pipe_creator_exit` 3 | the ends still queued when the sender ends: the receiver takes the message afterwards and uses the pipe | not reached |
| `pipe_creator_exit` 4a, 4b | revocation kept: a pipe nobody else holds, and a pipe whose ends are queued on an endpoint of the ending process itself, are revoked on both sides (a kernel user of the end gets EACCES) | passes before and after |
| `pipe_creator_exit` 4c | the only other holder has another credential (its uid changed in the fixture): both sides revoked at the creator's end, and they stay revoked for the old credential too | passes before and after |
| `pipe_creator_exit` 4d | the only other holder is stopping (as every member of a closing session): nothing changes at its stop (it is not the creator), both sides are revoked when the creator stops | passes before and after |

The earlier tests of the same binary (`native_pipes`, `pipe_attachments`) are unchanged and pass. The
other host suites that compile `channel.c` were run on the final source; the exact commands, exit
codes and the reason of every non-zero result are in `build/codex/instexit-report.md`, Round 3.

One harness was repaired: `tests/host/control_display_wait_test.c` (`test_kernel_latency.py`) models
its own security subject and had no `security_subject_credential`, which `pipe_attachment` has called
since round 1, so the unit no longer linked. It now has the stub (its one subject, one credential);
the unit builds and passes its records again.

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
3. `acc-installer-restart`: with the probe fixed (round 1) and decision 1 implemented (round 2) the
   log must say `temp_length=16`, `temp=C:\WINDOWS\TEMP\`, `temp_exists=1`; every other row passed on
   run `b934bd87`'s own disk.
4. Round 2 changes the temporary path of every Win32 program of a session, so after the four cases the
   whole suite: `python3 scripts/test/run.py acc-installers` (each case under the usual scope), on an
   image built from this tree. What to look at first when a case that passed on 97a4e40b fails: a
   `[win32]` file record with a path below `C:\WINDOWS\TEMP` and an error (the view: 3 or 5), and the
   engine's own temporary names (`_ISTMP*.DIR`, `~nsu.tmp`, `is-*.tmp`, `IXP000.TMP`).
5. Round 3 has no QEMU record of its own to look for: the kernel change acts where a pipe end is closed
   or its creator ends while somebody else holds it. `acc-installer-dos-pipe` (run 2) is the case that
   carries pipe ends through the agent, the desktop and the DOS Box; after it the whole
   `acc-installers` suite (run 4) and, because the exit rule applies to every program that hands a
   pipe to a child, `acc-dos-terminal` of `acc-t23`. A regression would show as a reader that never
   sees the end of file (a side that should have been revoked or closed and was kept): a waited DOS
   run or a Terminal pipeline that does not return.

## Round 4 integration reconciliation

The staging merge's `tests/host/dosvm_guest.c` conflict is resolved with both
observers retained. `gate_observe` samples `session_ready_seen` and the first
typist-ready directory before checking an armed command's return. Its close
gate uses `launch_armed`, including a batch with no EXEC. `input_hook` still
records `wait_seen` while the VM sleeps, before answering a batch's key wait.
Neither lane's assertions are weakened. Production VM/channel code is unchanged
in this round. The channel class inventory includes the three attachment
comment lines and refreshed advisory line numbers for its existing findings.

Sources checked before reconciling the observers: the owner's Windows 98
Resource Kit, `wrkc25_3.htm`, Programs/Close on exit and batch-file instructions
(read-only `/home/peronslayer/Desktop/CiukiOS/build/rskt`), says the window
closes when the batch has finished. This requires the batchpause observer even
when no program executes; a program return alone cannot establish completion.
Microsoft's [CreateProcessA documentation](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
documents the child's current-directory parameter; retaining the typist's
directory observation checks the separate working-directory launch requirement.
Its modern command-interpreter example is not treated as the Windows 98 shell.
The Round 3 lifetime rule remains supported by
[Anonymous Pipe Operations](https://learn.microsoft.com/en-us/windows/win32/ipc/anonymous-pipe-operations)
and [Handle Inheritance](https://learn.microsoft.com/en-us/windows/win32/sysinfo/handle-inheritance),
and by Wine 10.0's
[`server/handle.c`](https://github.com/wine-mirror/wine/blob/wine-10.0/server/handle.c)
(`grab_object_for_handle`, `inherit_handle`, `handle_table_destroy`): handles
retain the shared object, and termination releases only that process's handles.
These sources justify keeping the existing channel ownership tests unchanged.

Exact host commands, results, sandbox exclusions and lead reruns are recorded
in `build/codex/instexit-report.md`, Round 4. No QEMU or image evidence is
claimed here.
