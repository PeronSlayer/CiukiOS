# fx-inuse: a folder stays "in use" after every program that used it ended

Record of 2026-11-28 (directive `docs/directives/fx-inuse.md`, Addendum 1).

## Trial evidence (boot 90, update upd12w)

- Files pid 24 extracted a 3,993-file archive into `Documents\RetroRobaCiuki`; a DOS window
  ran `DUKE3D.EXE` with its current directory in `...\GAMES\DUKE3D`; the DOS VM ended cleanly
  (`[dosvm] desktop-c ... action=close forced=0 error=0`, `lifecycle stage=cleanup ... result=0
  retained=0`).
- The first Cut/Paste of `DUKE3D` to `C:\` failed **while pid 24 was still running** (log line
  ~8064), so the refusal is not a leak of the later End Task. The second attempt (Files pid 61,
  after End Task of pid 24) failed identically.
- Addendum 1: an unrelated folder (18 items, profile `Games` to the empty `C:\Games`) failed the
  same way, while `MD`/`MOVE`/`REN` of a new folder inside the profile (AppData, Documents)
  worked from the SSH shell.

## Holder found

`src/kernel/proc/posixpath.c` `rename_authorize` checks `subtree_busy()` only when a move
crosses an ownership/policy boundary (profile to public root here; moves inside the profile
never reach it, which is exactly the trial's split). `subtree_busy()` treated **every open
legacy-VFS node without a native namespace identity** as inside any directory being moved:

```c
if(!n ? directory(top) || ... : px_below(n,top)) return true;
```

Kernel VFS tables (`vfs_table_init`, no subject) never create native nodes, and the kernel
boot log (`src/kernel/core/bootlog.c`, handle open for the whole session on C:) and the
pagefile are such nodes. So on the trial machine every folder of C: was "in use" for a move
from the profile to `C:\`. Holder of the report: `legacy` kernel-table file outside the folder
(the boot log), pid 0.

Examined and not the holder:

- Process teardown: `close_resources` (`src/kernel/proc/process.c`) closes every descriptor
  and releases the current directory on exit and on End Task; host test covers it.
- DOS VM: its subject table and handles go with `vfs_table_destroy` at VM cleanup (trial log
  shows a clean cleanup); host test covers current directory and open file before and after.
- Restart pins (`vfs_pin_fence`): every REMOVE/RENAME of a pinned slot either is refused or
  clears the pin, so a pin cannot carry over to a reused slot through the namespace; only a
  path that rewrites directory slots without a FAT transaction (directory compaction in
  defrag) could leave one, and no pins existed in this trial.
- Desktop links watch and Files folder watch: the watches were on folders outside DUKE3D; see
  the change-notification decision below.

## Decision and sources

- Windows refuses a folder rename only while something beneath it is open: fastfat
  `FatSetRenameInfo` ("Check that we were not given a dcb with open handles beneath it", loop
  over `FatGetNextFcbBottomUp`, `UncleanCount != 0` gives `STATUS_ACCESS_DENIED`),
  https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/filesys/fastfat/fileinfo.c
  lines 2906-2960 (read 2026-11-28).
- An open legacy node without a native identity is now located through its owning directory's
  on-disk `..` chain (`vfs_directory_contains`, the same walk the legacy `busy()` uses), so it
  holds a folder only when it lies inside it.
- Change notifications: a directory description armed only with `CIUKI_DIR_WATCH`
  (FindFirstChangeNotification) no longer holds a folder, as the directive requires for the
  Windows 98 model (Microsoft documents the result as "a handle to a find change notification
  object",
  https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa).
  On NT, fastfat would refuse it (Wine opens the watched directory with
  `FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE`,
  https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/kernelbase/file.c line 1194);
  the Windows 98 behaviour is the directive's, not verified here against a Windows 98 primary
  source. The watch is keyed by the directory's first cluster and follows the move; its re-arm
  and any listing re-authorize against the new label (`file_description_authorize_locked`).
- A plain open directory handle, an open file, a process current directory, a DOS VM current
  directory or handle, a delete-pending object and an in-flight reference still refuse the
  move (EBUSY), as before.
- Holder naming: `[files] rename busy holder=<pid>/<program>/<kind> owner=... object=...
  source=...` in the kernel log at every refusal; call 98 operation `CIUKI_FILE_INFO_HOLDER`
  (5) with `struct ciuki_file_holder` (104 bytes) for programs; Files' job log
  `[files] job=<verb> error=<errno> busy holder=<pid>/<program>/<kind> owner=... object=...
  item=<path>` and `done ... errors=<n> error=<errno>` (a refused call the user cancelled no
  longer reports `errors=0`). pid and program are reported to the same user, an administrator
  or SYSTEM only.
- `REN` (Terminal and `ciuki-shell`, apps/terminal): the second argument is a new name in the
  source's folder; a drive or path is refused with cmd.exe's "The syntax of the command is
  incorrect." and ERRORLEVEL 1. Microsoft: "You can't specify a new drive or path when renaming
  files. You also can't use this command to rename files across drives or to move files to a
  different directory." (https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/ren).

## Host evidence

- `tests/host/security/file_enforcement_test.c` `test_inuse` (H04, production namespace, VFS,
  FAT, process teardown): built against the pre-fix `posixpath.c`/`syscalls_file.c` it prints
  `unrelated folder move=-16`, `DUKE3D move=-16`, and `0` once the kernel-table file is closed;
  with the fix every case passes.
- `tests/host/desktop/files_explorer2_test.inc` `retry_busy_log_test`: the Files job log line.
- `tests/host/desktop/terminal_test.c`: REN in place, path and drive refused.
