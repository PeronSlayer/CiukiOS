# fx-reboot-busy: a remote restart refused by a running program's file

Date: 2026-11-09. Branch `wt/fx-reboot-busy` (base `wt/beta-img34`).

## Record

QEMU end-to-end test of fx-ota (image `acaf5993`, serial capture kept by the
lead): `ciuki-update stage` over SSH staged the package (`[sysvc] update
action=1 ... staged`), then `ciuki-reboot` from the sessionless remote shell
(pid 39, `[security] remote session: uid=1000 ... pid=39 by pid=38`) gave:

```
[power] reboot requested by pid 39 attempt=1 progress=0 storage=pending
[dosvm] image verify result=cancelled ...
[storage] shutdown busy drive=C holder=identity result=-16
[storage] shutdown refused stage=volumes result=-16
[power] shutdown refused stage=flush component=storage instance=0 error=-16
```

and the machine stayed up; nothing retried, the staged update was never
applied.

## Root cause

`shutdown_volumes()` (`src/kernel/fs/mount.c`) refuses while any FAT file
identity on a volume has references (`vfs_identity_busy`, `src/kernel/fs/vfs.c`).
After the `open` check (kernel VFS handles) found nothing, those references
are the ones native and Win32 file descriptions retain from open to final
close (`file_open`, `src/kernel/proc/fdtable.c`; `CreateFile`,
`src/kernel/proc/win32/files.c`): a regular file held open by a running
process. The DOS image check (stopped first, its handle is `open`), the
update writer (finished, `result=0`, its kernel table destroyed; its
`publication_retry` is a retry inside one FAT transaction, not a leaked pin)
and cwd pins (never counted by the preflight) are excluded.

The power path (`power_syscall` -> `power_sequence`, `src/kernel/core/power.c`)
ended no process before `flush_storage()`. On the local paths that never
showed: the desktop closes its own files before call 73
(`power_prepare_files`, `apps/desktop/desktop.c`) and LOGON ends the session
before it asks. The remote shell asks with the interactive session (desktop
and its programs), the services and other SSH sessions all running, so any of
their open C: files refuses the restart. The refusal record named no process,
which is why the holder could not be read from the log; the next QEMU run's
record names it (see "Evidence still needed").

## Windows 98 model and sources

- `ExitWindowsEx` (EWX_REBOOT/EWX_SHUTDOWN) sends WM_QUERYENDSESSION to every
  application, then WM_ENDSESSION; running applications get a bounded time,
  then the system forces them (EWX_FORCE / EWX_FORCEIFHUNG). EWX_SHUTDOWN
  leaves the system "at a point at which it is safe to turn off the power.
  All file buffers have been flushed to disk, and all running processes have
  stopped." https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex
- Shutdown notifications for windowed, console and service applications:
  https://learn.microsoft.com/en-us/windows/win32/shutdown/shutting-down
- Shutdown order: applications first, system components last (levels
  0x400-0x4FF first, 0x000-0x0FF last):
  https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setprocessshutdownparameters
- Windows 98 Resource Kit, chapter 30 (`wrkc30_4`, Power Management): "Force
  standby or shutdown even if a program stops responding" (the 9x policy for
  a program that does not end). Windows 98 has no NT-style session-0 services;
  a service registered with RegisterServiceProcess survives log-off, not
  shutdown. This is the Windows 9x shell/VMM model, not NT NTVDM.

## Decisions (revised after the independent review of 0ea5281ba)

Additional sources for the review items:

- WaitToKillServiceTimeout, default 20000 ms, read by the Service Control Manager at shutdown:
  https://learn.microsoft.com/en-US/troubleshoot/windows-server/networking/dfsr-event-2212-restart-server
- WaitToKillAppTimeout (20000 ms) and HungAppTimeout (5000 ms) under `HKCU\Control Panel\Desktop`
  are the Windows 2000/XP Resource Kit registry defaults. The lead's directive names them; the
  Microsoft Learn search found no current official page for them, so the URL is not
  recorded. ExitWindowsEx documents the behaviour these values time: "running applications are
  allowed a specific amount of time to respond to the shutdown request ... EWX_FORCEIFHUNG ...
  forces hung applications to close" (link above).
- WM_QUERYENDSESSION / WM_ENDSESSION: https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-queryendsession,
  https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession
- Shutdown right: SeShutdownPrivilege ("Shut down the system": client default Administrators, Backup Operators, Users; not Guests) and SeRemoteShutdownPrivilege ("Force shutdown from a remote system"); the XP rule that a non-administrator may not shut down while other users are logged on is the lead's decision 2026-11-09:
  https://learn.microsoft.com/en-us/windows/security/threat-protection/security-policy-settings/shut-down-the-system,
  https://learn.microsoft.com/en-us/windows/security/threat-protection/security-policy-settings/force-shutdown-from-a-remote-system

1. **Graceful ending first** (`src/kernel/proc/power_end.c`). SIGTERM is the
   CiukiOS WM_ENDSESSION. Per class (programs, then SYSTEM services, then the
   SSH service): SIGTERM, wait the grace (WaitToKillAppTimeout /
   WaitToKillServiceTimeout); a session's desktop is asked first and its own
   programs only after it has gone (the desktop ends them with its own rules);
   programs asked late get HungAppTimeout; whatever is still running is
   SIGKILLed and logged `[power] end stage=... pid=... process=... not
   responding: ended`. The registry service (`apps/registry/main.c`, commit on
   SIGTERM) and w32srv (`logon_session.c`, registry flush on SIGTERM) therefore
   save before they exit.
2. **The desktop's end-session rules** (`apps/desktop/desktop.c`
   `system_end_service`): SIGTERM makes the desktop run the same G3 Log Off
   sequence as a local log-off (every program asked; Win32 programs ended
   only after the broker's WM_ENDSESSION, review P1-2), save its settings and
   exit; at the logon gate it exits at once.
3. **Budget (one choice): the local path keeps its current flow and the
   stage stays under the desktop's 15 s call timeout** (`DESK_POWER_CALL_NS`).
   A console requester (desktop, LOGON, Setup) uses `power_end_console`:
   programs 3 s, late 1 s, services 2 s, kill 0.5 s, DOS drain 1.5 s, the whole
   stage 9 s across attempts; a retry runs only if another 5 s preflight
   still fits (`power_end_may_retry`). The desktop has already closed its own
   programs politely. A remote requester (the SSH lineage, no 15 s timeout)
   uses `power_end_remote`, the XP defaults: 20 s / 5 s / 20 s, kill 2 s,
   drain 5 s, at most 60 s.
4. **The requester and its chain are kept**; LOGON/LOGON-UI stay as the
   shutdown screen; from attempt 2 a kept process named as the holder is
   ended (SIGTERM, then SIGKILL), the SSH service last; the requester never.
5. **DOS VM drain**: other interactive sessions are ended through
   `security_session_end` once their programs are gone, and the stage waits
   (bounded, `drain_ms`) until PID 1 has drained their DOS VMs and Win32 session
   objects (`secure_session_retained`) on every attempt, so a console DOS game
   cannot burn the three attempts in milliseconds.
6. **Refusal does not leave a half-dead system**: every refusal or failure of
   REBOOT/OFF after the stage ran (flush, quiesce, soft-off; not the designed
   "safe to turn off" ENOTSUP) calls `power_end_release`: process creation
   reopens, one record `[power] restart refused holder=<kind> drive=C
   pid=<pid> process=<name> file=<file> error=<e>; services and the console
   session restart` (or `holder=<component>`), and PID 1 restarts the
   services (the role loop resumes) and the bootstrap desktop that the stage
   ended (`supervisor.c`: deferred while ending, restarted whatever its exit
   status). LOGON images keep their logon screen. While the stage runs, the
   supervisor neither restarts roles nor the desktop.
7. **Rights** (`power_shutdown_right`, before REBOOT/OFF and the forced
   actions): SYSTEM (logon screen, Setup) and administrators always; Guest
   never; a remote non-administrator never; a standard user at the console
   only while no other user's session or remote shell exists, otherwise
   EPERM with `[power] restart refused: other users are logged on (...)`.
8. **Holder named** (unchanged): every preflight refusal records `kind,
   drive, pid, process, owner, file`.
9. **Update apply restart** (unchanged): three flush attempts, 500 ms apart.

## Class audit: every holder that can make the preflight refuse

| Holder (record) | Who | Disposition |
| --- | --- | --- |
| `namespace` | a task holding the VFS namespace past 5 s | transient; refusal, retried twice |
| `writer` / `reservation` | storage writer batch, a drive reservation | transient; refusal, retried; `[storage] vfs_wait` names the task |
| `startup-log`, `bootlog` | G29d start log, BOOT.LOG drain | transient; refusal, retried |
| `dos-image-check` | DOS base image verifier | stopped by `storage_shutdown`, resumed on refusal (sec-wire) |
| `pagefile` | pager detach | pager shutdown, resumed on refusal |
| `open` | kernel VFS tables: DOS VMs, Win32 find tables, kernel services | DOS VMs: drained by PID 1 when their session ends (end stage); requester's own session: its orderly path; kernel services: transient. Record names owner kind and file |
| `identity` | native/Win32 file descriptions of a process; file mappings (unused); transient executable snapshot / FAT transaction | process: ended by the end stage; transient: retried; owner=kernel when no description is left |
| `posix` | native/Win32 descriptions incl. directories | process: ended; requester's own: named refusal |
| `posix_ro` | same on CD/NTFS (fs_ro) volumes | same |
| cwd pins | every process's working directory | never a holder (expired-cwd semantics) |

## Tests

- `tests/host/fs/test_power_end.c`: the reported sequence with signal models
  (SIGTERM default exit, the registry committing its hive through its own
  descriptor, the desktop leaving its program to the second wave, a hung
  program): TERM before KILL, the hive committed and durable, the desktop
  before its program, only the hung program SIGKILLed as not responding; the
  chain and console holders on the retry; a refusal reopens the gate, logs
  one `restart refused holder=` record and asks PID 1 for the console; the
  DOS drain wait (drained, and bounded when never drained); the rights
  (Guest, standard user with another session or a remote shell, administrator,
  logon screen, remote non-administrator). Fails on 0ea5281ba (SIGKILL first:
  no hive; no release record or console request; no drain wait; no rights).
- `tests/host/power_runtime_test.c` `test_end_stage`: E before every flush,
  budget-limited retries, release with the refusing component on flush,
  quiesce and soft-off failures, none on ENOTSUP.

## Evidence still needed (QEMU, lead)

Rerun the fx-ota end-to-end (`ciuki-update stage` + `ciuki-reboot` over SSH)
and look in the serial log for:

- `[power] reboot requested by pid <shell>`, `[power] end stage=programs pid=... process=desktop signal=TERM`, `[desktop] end of session requested by the system: logging off`, `[power] end stage=services pid=... process=registry signal=TERM`, no `not responding` for the registry or w32srv, `[power] end attempt=1 requester=<shell> ... left=0 retained=0`;
- either no `[storage] shutdown busy`, or one naming `pid=... process=...` followed by `[power] storage busy attempt=1 of 3` and a later success;
- `[storage] shutdown complete`, `[power] stage=reset`, then on the next boot `[update] apply result=0 ...` and `[update] restarting after apply sync=0 attempts=1`.
- Desktop Restart and LOGON Restart/Shut down (acceptance) must still complete within the desktop's 15 s call (no busy dialog); `ciuki-shutdown` over SSH likewise.
- A refused restart (keep a file open from the remote shell): `[power] restart refused holder=...`, then `[supervisor] restart refused: the console desktop starts again` (bootstrap image) or the logon screen (LOGON image), and the roles running again.
- A Guest desktop Restart: EPERM; a standard user's Restart while an SSH shell is connected: EPERM "other users are logged on".
