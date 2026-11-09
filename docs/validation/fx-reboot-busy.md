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

## Decisions

1. **End stage before every flush attempt** (`src/kernel/proc/power_end.c`,
   called from `power_sequence`). Order: programs (every non-SYSTEM process:
   session applications, remote shells and what they run, ciuki-update), then
   SYSTEM services, then the SSH service; interactive sessions without a
   lineage member are ended through `security_session_end` so PID 1 drains
   their DOS VMs and Win32 session objects. One shared bounded wait
   (`power_end_wait_ms`, 5 s) for the stopped processes to reach ZOMBIE,
   i.e. for PID 1's `close_resources` to close their descriptors and cwd.
   Holdouts are logged by pid and name.
2. **The requester and its chain are kept**: the caller and its ancestors
   (remote shell -> SSH connection -> SSH service; desktop -> LOGON -> PID 1).
   The console's LOGON/LOGON-UI stay up as the shutdown screen. From attempt
   2, a kept process that the last refusal named is ended: a chain member
   nearest first (the SSH service last), or the named console process. The
   requester is never ended; its own open file is a legitimate refusal,
   logged as `[power] end refused: the requester pid=... holds ...`.
3. **Retry**: at most three flush attempts (`POWER_FLUSH_ATTEMPTS`), each
   after an end pass; a refusal after the last one returns EBUSY before any
   storage change (desktop Force still available) and releases the gate.
4. **Spawn gate**: `proc_prepare` refuses new processes (EBUSY) from the
   first end pass until the request completes or is refused, so a respawned
   desktop, service or SSH session cannot reopen files.
5. **Holder named**: every preflight refusal records `kind, drive, pid,
   process, owner, file` (`storage_last_holder`), and the record becomes
   `[storage] shutdown busy drive=C holder=identity pid=41 process=desktop
   owner=native file=SHORT.BIN result=-16`.
6. **Update apply restart** (`src/kernel/fs/update_boot.c`): the flush before
   the post-apply restart retries up to three times (500 ms apart) instead of
   restarting on the first refusal; no program runs at that point, so a
   refusal there is a kernel holder named by its record.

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

- `tests/host/power_runtime_test.c` `test_end_stage`: E before every flush,
  at most three attempts, requester passed, gate released on the final
  refusal, no end pass once storage is durable. Existing ordering
  expectations updated for the three attempts.
- `tests/host/fs/test_power_end.c` (new, in `scripts/test/host_kernel_tests.sh`):
  production storage, namespace, fd table, credentials (security.c),
  update staging and `power_end.c`; the reported sequence (remote shell under
  its SSH chain, ciuki-update and the desktop holding C: files, a staged
  update) refuses with the holder named, the end stage ends programs and
  services but not the chain or the console UI, the volumes quiesce clean
  and the staged update survives; chain and console holders ended on the
  retry; the requester's own open directory is a named refusal. Fails on the
  pre-fix tree (no holder fields, no end stage).

## Evidence still needed (QEMU, lead)

Rerun the fx-ota end-to-end (`ciuki-update stage` + `ciuki-reboot` over SSH)
and look in the serial log for:

- `[power] reboot requested by pid <shell>` followed by `[power] end stage=programs pid=... process=desktop` (and other programs), `[power] end attempt=1 requester=<shell> ... left=0`;
- either no `[storage] shutdown busy`, or one naming `pid=... process=...` followed by `[power] storage busy attempt=1 of 3` and a later success;
- `[storage] shutdown complete`, `[power] stage=reset`, then on the next boot `[update] apply result=0 ...` and `[update] restarting after apply sync=0 attempts=1`.
- Desktop Restart and LOGON Restart/Shut down (acceptance) must still show `[power] end attempt=1 ... left=0` and complete; `ciuki-shutdown` over SSH likewise.
