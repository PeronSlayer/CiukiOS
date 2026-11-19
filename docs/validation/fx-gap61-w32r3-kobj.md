# fx-gap61 g61w32r3 (kobj): directory change notifications and mailslots

Rows: W32-2 (KERNEL32: FindFirstChangeNotificationA/W, FindNextChangeNotification,
FindCloseChangeNotification, CreateMailslotA/W, GetMailslotInfo, SetMailslotInfo move from
`ERROR_CALL_NOT_IMPLEMENTED` stubs to working APIs; `scripts/win32/win98_exports.py` marks them IMPL).
ReadDirectoryChangesW stays a stub (NT only, not on Windows 98).

## Sources

* Microsoft Learn, FindFirstChangeNotification:
  https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa
  (filters FILE_NAME 1, DIR_NAME 2, ATTRIBUTES 4, SIZE 8, LAST_WRITE 0x10, SECURITY 0x100; the handle is
  waited on; FindNextChangeNotification re-arms; no change is reported for the watched directory itself;
  the call does not say which change happened).
* Microsoft Learn, About Mailslots: https://learn.microsoft.com/en-us/windows/win32/ipc/about-mailslots
  (one-way pseudofile in memory; messages over 424 bytes are not carried between computers; deleted with
  its last handle; domain broadcast by name; only the creating process reads).
* Wine 10.0 (pinned): `dlls/kernelbase/file.c` FindFirstChangeNotificationA/W, FindNextChangeNotification,
  FindCloseChangeNotification (= CloseHandle); `dlls/kernel32/sync.c` CreateMailslotA/W, GetMailslotInfo,
  SetMailslotInfo; `server/mailslot.c` (message queue, reselect_mailslot STATUS_BUFFER_TOO_SMALL keeps the
  message, read timeout 0 = immediate STATUS_IO_TIMEOUT, writers' share rule, invalid direction =
  STATUS_INVALID_PARAMETER).
* Platform SDK January 1999 CreateMailslot / GetMailslotInfo / SetMailslotInfo (timeouts, MAILSLOT_NO_MESSAGE).

## Design

Change notifications (no new syscall):
* Kernel service in the VFS (`vfs_watch_*`, `src/kernel/fs/vfs.c`): bounded (64 watches, 16 per process,
  64 subtree directories per watch). The hook is `identity_change`, the one callback every FAT mutation of
  every personality passes (fat.c): two new events, FAT_ID_CREATE (file or directory created) and
  FAT_ID_ATTR (attributes or time stamps), join write, truncate, rename and unlink. Native POSIX, Win32 and
  DOS (legacy table) mutations all reach it; the test drives all three.
* Matching is by the parent directory cluster of the changed entry, no I/O in the hook. A subtree watch
  reads its directory tree once when it is added (the watch is registered first, so a directory created
  meanwhile is added by its own event) and is kept exact from create/delete/rename events. When it cannot be
  exact (over 64 directories, or a directory moved into the tree) it becomes `wide` and signals for every
  change of its volume: a spurious signal, never a lost one. A raw volume change (media swap) signals all
  watches of the volume; detaching a volume does too and detaches the watch.
* Classes: create/delete/rename = FILE_NAME or DIR_NAME (old and new directory for a move); write and
  truncate = SIZE | LAST_WRITE (Windows signals these when the cache is flushed, we signal when written);
  attribute change = ATTRIBUTES; time stamp change = LAST_WRITE / LAST_ACCESS / CREATION. SECURITY is
  accepted and never signalled (no ACLs on Windows 9x). Filter 0 or bits above 0x17f: ERROR_INVALID_PARAMETER.
* Win32: new waitable object type W32_OBJ_CHANGE (created by W32_F_WATCH of the file service, re-armed by
  W32_F_WATCH_NEXT); `wait.c` treats it like any signalled object, it is not auto-reset; closing the
  handle (or exit of the process) removes the watch. Errors: 3 missing directory, 267 not a directory
  (Wine's mapping of STATUS_NOT_A_DIRECTORY), 5 no read right on the directory, 87 filter, 8 no watch left.
* Directories of read-only, network and device providers have no FAT hook: the handle is valid and never
  signals (a CD-ROM behaves so on Windows). Gap: changes made by another machine to a share.

Mailslots (call 105, `CIUKI_SYS_MAILSLOT`, `src/kernel/proc/channel_mailslot.inc`):
* A registry like the named-pipe one; each end (server, every client) is an ordinary descriptor on its own
  channel carrying the mailslot (dup, inherit, close, poll, plain read/write work).
* Messages are page arrays (at most 64 KiB, 256 queued, 64 pages queued, 64 names). A read returns exactly
  one message; a buffer that is too small fails (ERROR_INSUFFICIENT_BUFFER) and the message stays queued; the
  timeout (0 immediate, MAILSLOT_WAIT_FOREVER never) expires with ERROR_SEM_TIMEOUT; closing the server
  handle (CloseHandle cancels blocked reads through the CANCEL action) removes the name and the queue,
  later client writes fail with ERROR_FILE_NOT_FOUND (decision: Wine would accept them silently; Windows
  deletes the mailslot with its handles).
* Decisions without a primary source: a write above the mailslot's maximum message size fails with
  ERROR_INVALID_PARAMETER (Wine does not enforce the maximum; the SDK says the maximum bounds a message);
  a full queue fails with ERROR_NOT_ENOUGH_MEMORY.
* Mailslot handles are synchronous: Windows 95/98 has no overlapped mailslot I/O, so an OVERLAPPED receives
  the finished result and its event is signalled.
* Remote mailslots (`\\computer\mailslot\x`, `\\domain\...`, `\\*\...`) need the NetBIOS datagram service,
  which CiukiOS does not offer to programs: CreateFile fails with ERROR_BAD_NETPATH (53), the Windows 98
  result without a transport. The local computer name is the same as `\\.\`. Recorded gap.
* Sharing: a client open without FILE_SHARE_READ fails with ERROR_SHARING_VIOLATION (Wine mailslot_open_file).

## Tests

* `tests/host/fs/test_fsnotify.c` (+ .py): production VFS/FAT, FAT12/16/32, ASan/UBSan: create, delete,
  rename, write, attribute and time changes, filters, subtree growth, wide fallback, per-owner bound, raw
  change, no leak.
* `tests/host/win32/kernel32_files.c` `change_notification`: the real Win32 file service on the VFS, with
  Win32, native and DOS mutations, filters, subtree, re-arm, bounds, close.
* `tests/host/proc/mailslot_test.c` (+ test_mailslot.py): production call 105 on the process fixture.
* `tests/host/win32/kernel32_mailslot_test.c` + `mailslot_gate.c` (+ test_mailslot.py): production
  kernel32 layer, -m32, real threads, over a model of call 105; also the notify.c client.
* ABI rows in `tests/host/abi_layout_test.c`, census row `CIUKI_SYS_MAILSLOT`, runtime checks
  `w32.change_notify` and `w32.mailslot` in `W32CORE.EXE`.
