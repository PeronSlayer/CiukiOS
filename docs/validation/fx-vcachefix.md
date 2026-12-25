# fx-vcachefix: an ended process's EXE, DLLs and folder are deletable at once

Directive `docs/directives/fx-vcachefix.md`. Host evidence only; the QEMU
cases the lead runs are listed at the end and in
`build/codex/vcachefix-report.md`.

## Failure (B6, image 2bcc4822)

`acc-installer-cab-sfx` (run 972c03f6) and `acc-installer-iexpress`
(run 4abc22fd) passed on B4 and fail on B6. Both serial logs show the same
sequence for the authored self-extractor (`tests/win32/fixtures/installers/selfextract.c`):

```
[win32] start pid=13 exe=C:\WINDOWS\TEMP\CIF9918.TMP\child.exe ...
[win32] flush pid=13 ... wait=transport error=0          (child: FlushFileBuffers of child.done)
[win32] exit pid=13 code=00000000 reason=normal ...
[win32] file-fail pid=12 ... api=DeleteFile action=10 error=5 path="C:\WINDOWS\TEMP\CIF9918.TMP\child.exe"
[win32] file-fail pid=12 ... api=RemoveDirectory action=13 error=170 path="C:\WINDOWS\TEMP\CIF9918.TMP"
[win32] exit pid=12 code=00000001 ...
```

The installer waits for the child's process handle, checks its exit code and
the marker, closes both handles, then deletes `child.done`, `child.exe`,
`payload.txt`, `chain.inf` in that order and removes the folder. Only
`child.exe` (error 5) and the folder (error 170) fail.

## Cause

Error 5 on `DeleteFile` comes from `files.c` `W32_F_DELETE`:
`px_image_in_use_locked` is true while some process maps the file as its EXE
or a loaded DLL (`w32_image_entry_mapped`) or a paged image holds it
(`file_image_backing_mapped`). Error 170 on `RemoveDirectory` is -EBUSY from
`posixpath.c` `remove_check`: the directory node still has references (the
child's current directory: `CreateProcess` `lpCurrentDirectory` is the
temporary tree, `px_chdir`).

The defect is in the process teardown order. `close_resources`
(`proc/process.c`) called `w32_process_cleanup`, which called
`w32_process_died` first: the Win32 process object was signalled with the
exit code and `w32_changed_wake` released its waiters. Only after that did
the teardown run `w32_image_cache_process_exit`, `w32_views_cleanup` (the EXE
and DLL image views), the handle table, then the native descriptors, the
process's current directory and, in `release_threads`, `ua_destroy`. The
teardown runs on `pid1-reaper` (`P_NORMAL`) and has scheduling points in that
window (`unmap_view` calls `kpreempt_point` every 16 pages, `backing_detach`
and every descriptor close take the namespace lock, a write handle's close
takes the drive reservation and, since fx-vcache, a `VFS_IO` cache completion
query). The woken installer runs at the first of them.

Why B4 passed and B6 fails: the race was there before; fx-vcache (merge
3b742a006, commit fbc4db30b, `fat.c` `transaction_run`) removed what hid it.
Before, an ordinary `FAT_TX_REMOVE` published durably
(`transaction_publish(v, !t->buffered && op != WRITE && op != EXTEND)`), so
the installer's first `DeleteFile(child.done)` slept on a durability barrier
and the reaper finished the teardown meanwhile. With write-behind the remove
completes on cache acceptance (`transaction_publish(v, !v->write_behind &&
!t->buffered)`), so the installer goes straight on to `DeleteFile(child.exe)`
while the EXE view is still mapped and the folder is still the child's
current directory. `git diff --stat 649229d24 HEAD -- src/kernel` lists only
fx-vcache files; the other merges since B4 (b4inst, zipopen, w32resize,
Wine hashes, catalogue, Half-Life registry, log schema) do not touch process
teardown, image mapping or the namespace.

Write-behind itself does not keep a closed handle open: `vfs_close`,
`file_description_close` and `CloseHandle` retire the handle (or
description) also when the delayed-error query reports an error (tests
`delayed_close` in `test_vcache.c` and `delayed_retirement` in
`close_save_backend.c`), and the query runs while the drive is reserved, so
no other namespace mutation observes the closing handle.

## Windows behaviour (sources)

- Microsoft, `ExitProcess` remarks
  (https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess):
  "6. All of the object handles opened by the process are closed. 7. The
  termination status of the process changes from STILL_ACTIVE to the exit
  value of the process. 8. The state of the process object becomes signaled,
  satisfying any threads that had been waiting for the process to terminate."
- Microsoft, Terminating a Process
  (https://learn.microsoft.com/en-us/windows/win32/procthread/terminating-a-process):
  the results include "All kernel objects are closed", "The process code is
  removed from memory", "The process exit code is set", "The process object
  is signaled".
- ReactOS `ntoskrnl/ps/kill.c` `PspExitThread`
  (https://github.com/reactos/reactos/blob/master/ntoskrnl/ps/kill.c), last
  thread: `ObKillProcess` (handle table), dereference of the process's
  `SectionObject`, `MmCleanProcessAddressSpace` (unmaps every view, the
  image's too), then `KeSetProcess` (signal), then `KeTerminateThread`.
- Wine 10.0 `server/process.c` `process_killed`
  (https://github.com/wine-mirror/wine/blob/wine-10.0/server/process.c):
  `close_process_handles`, `free_mapped_views`, ..., then
  `wake_up(&process->obj, 0)`.
- Windows 98 Resource Kit ch. 26 "Optimizing Paging" (`wrkc26_4.htm`):
  executable files are paged through the cache, so a running program's file
  is in use (fx-hlacc3); the Resource Kit gives no termination order, the
  sources above do.

## Fix

- `proc/win32/objects.c`: `w32_process_died` (start of the teardown) logs the
  exit and keeps a reference to the process object in
  `struct process.w32_ending`; it no longer signals. New
  `w32_process_ended` sets the exit code, signals the object, wakes the
  waiters and drops that reference.
- `proc/process.c`: `proc_collect` and `proc_discard` call
  `w32_process_ended` after `close_resources` and `release_threads`, i.e.
  after every Win32 handle, native descriptor, image/data view, image-cache
  hold, current directory (Win32 per-drive and native) and the address space
  are released. `GetExitCodeProcess` answers `STILL_ACTIVE` until then
  (Microsoft step 7 before step 8). Native `waitpid` was already after the
  teardown (`PROC_ZOMBIE`).
- The thread object of the last thread is still signalled when the thread
  dies (Microsoft step 5, before the handles close), unchanged.
- Contract: `docs/design/win32-personality-contract.md` [F5] states the rule.

## Audit of the "in use" decisions

Every decision reads holders that the teardown now releases before the
signal:

| Decision | Code | Holders consulted | Released at exit by |
| --- | --- | --- | --- |
| Win32 DeleteFile (5 image, 32 share) | `files.c` W32_F_DELETE | `px_image_in_use_locked` (image views, paged backing holds), `px_share_locked` (descriptions' deny modes) | `w32_views_cleanup`, `w32_image_cache_process_exit`, handle table, `p->fds` |
| Win32 CreateFile for write/delete of a running image | `files.c` open | `px_image_in_use_locked`, `px_share_locked` | as above |
| Win32 MoveFile/MoveFileEx (replace target), Recycle Bin move | `files.c` W32_F_MOVE, `posixpath.c` `rename_authorize`/`subtree_busy` | descriptions, px node refs (handles, current directories), legacy nodes, legacy table cwds | handle table, `p->fds`, `p->cwd`, per-drive cwds |
| RemoveDirectory / rmdir | `posixpath.c` `remove_check` | dir node refs, `legacy_open`, `vfs_directory_pinned` | `p->cwd`, per-drive cwds, DOS VM tables (at `CIUKI_DOSVM_CLOSE`) |
| DOS delete/rename/sharing (41h, 56h, open) | `vfs.c` `busy`, `px_legacy_busy`, `px_legacy_image` | legacy nodes, native px refs, image views | same |
| Update/replace of system files | `vfs.c` `vfs_update_in_use`, `mount.c` BOOT.CFG | the same predicates | same |

A DOS program run from Win32 is waited through the DOS agent
(`dosagent.exe`): `apps/dosbox/dosbox.c` closes the VM (`CIUKI_DOSVM_CLOSE`,
`dosvm_file_destroy` closes the DOS handles and current directories) before
it exits; the desktop reports the DOS Box's end to the agent only after
`waitpid` (after the DOS Box's teardown); the agent's own current directory
(the caller's folder) is now released before its process object is
signalled.

## Host tests (fail before, pass after)

- `tests/host/win32/kernel_core_test.c` `test_exit_release` (production
  `objects.c`, `process.c`, `sections.c`, `imagecache.c`, Win32
  `process.c`): a child mapping a cached EXE and a DLL loaded from the cache,
  with its own current directories and a handle; the waiter's watch runs at
  every wake (`kwait_wake_*`, new `on_kwait_wake` hook in
  `tests/host/proc/proc_test.c`) and scheduling point after the signal and
  requires: neither image mapped (`w32_image_entry_mapped`), both current
  directories released, the handle closed, the process's `w32`, descriptors,
  cwd and address space gone, exit code set. The same for a DOS program
  (MZ, through the DOS agent). `kernel_paged_test.inc`: the paged 64 MiB EXE's
  backing has no hold left at the signal. Before the fix:
  `fx-vcachefix: process signalled while image file 0 is still mapped`
  (and, with the EXE/DLL case skipped, the paged case fails at the same
  check after `PASS fx-peimage signed SFX`).
- `tests/host/win32/close_save_backend.c` `exit_release_folder` (production
  `objects.c`, `process.c`, `posixpath.c`, `fdtable.c`, FAT and VCACHE with
  write-behind on): a child with the temporary folder as its current
  directory and a write handle denying delete, its last write accepted but not
  flushed; at the first wake after the signal the waiter's DeleteFile share
  check, both deletes and RemoveDirectory succeed on the real namespace.
  Before the fix: `DeleteFile of the child's file at its signal: -13`
  (ERROR_SHARING_VIOLATION).

## Remaining

- Error path, not this regression: a DOS close (`INT 21h 3Eh`, FCB close,
  unified IFS close) of a written file keeps its DOS handle when the volume
  has a sticky delayed-write error (`dos_storage_close_status`, "critical-error
  retry state" of `docs/design/fat-metadata-write-behind.md`). The error is
  device-wide, so after one failed lazy write every later DOS close of a
  written file on that volume fails and the file stays "in use" until the VM
  ends. Lead decision needed (see the report).
- A DOS VM whose destroy fails (not quiescent by the deadline) is retained
  with its files after the DOS Box process ends; collected by
  `dosvm_client_poll` later.
