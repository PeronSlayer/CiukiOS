# fx-gap61 w32r4 (notify): change notifications on network shares, CD-ROM and NTFS

Date: 2026-11-20. Lane w32r4, follows `fx-gap61-w32r3-kobj.md` (round 3: the VFS watch service and
FindFirstChangeNotification on FAT). Round 3 left this gap: a directory of a read-only, network or device
provider had no FAT hook, so its handle was valid and never signalled. On NTFS that was wrong for every
local mutation (NTFS is writable since fx-bc-ntfsw). On a share it missed both this machine's changes and
another machine's changes. On a CD it ignored disc changes.

## Sources

* Microsoft Learn, FindFirstChangeNotificationA:
  https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa.
  The filter classes are the same as round 3. Changes to the watched directory itself are not reported.
  Remarks: "Notifications may not be returned when calling FindFirstChangeNotification for a remote file
  system."
* Windows 95 DDK, "Find Change Notification" (https://techshelps.github.io/MSDN/WIN95DDK/HTML/S30C4.HTM).
  The IFS manager supports the Win32 change-notification APIs, and that support is "done entirely in the
  IFS manager". FSDs (VREDIR, the Windows 9x network redirector, is one) "are not aware of the presence of
  change notification". SIZE and LAST_WRITE fire when the file is closed. SECURITY is not supported.
  Consequence: Windows 98 signals a network directory only for changes that pass through its own IFS
  manager. It never asks the server, so it never sees another machine's changes.
* Microsoft KB Q188321 (https://jeffpar.github.io/kbarchive/kb/188/Q188321). On Windows NT 4.0 the
  redirector may share one remote directory handle, so not every requester is notified (NT behaviour,
  recorded for contrast).
* [MS-CIFS] 2.2.7.4 NT_TRANSACT_NOTIFY_CHANGE: request 2.2.7.4.1
  (https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/ecf3b600-4b09-45d6-84c2-d3fd8bb2e2c4).
  The request has Function 0x0004 and SetupCount 4. Setup is CompletionFilter (4 bytes), FID (2),
  WatchTree (1), Reserved (1, 0x00). There are no NT_Trans parameters or data, and MaxSetupCount and
  MaxDataCount are 0. Client behaviour is in 3.2.4.39
  (https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/e76cc07b-eff4-48df-b03b-227f8e5e3941).
  The request stays pending at the server until a change completes it, and it is single-shot.
* Linux cifs client v4.19, `fs/cifs/cifssmb.c` CIFSSMBNotify and `fs/cifs/cifspdu.h`
  `struct smb_com_transaction_change_notify_req`. The layout is wct 23, MaxSetupCount 4, SetupCount 4,
  SubCommand 4, CompletionFilter, Fid, WatchTree, Reserved2, ByteCount 0. The request is sent as an async
  operation, tracked by MID. The whole function is compiled out (`#ifdef CONFIG_CIFS_DNOTIFY_EXPERIMENTAL`,
  "BB unused temporarily"), so the Linux SMB1 client does not use it. Fetched from
  https://raw.githubusercontent.com/torvalds/linux/v4.19/fs/cifs/cifssmb.c. No code was copied.
* Microsoft Windows-driver-samples, `filesys/cdfs/dirctrl.c` CdNotifyChangeDirectory
  (https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/cdfs/dirctrl.c): "Although there
  will never be a notify signalled on a CDROM disk we still support this call". FsRtlNotifyFullChangeDirectory
  holds the IRP until cleanup.
* Wine 10.0 `dlls/kernelbase/file.c` FindFirstChangeNotificationW: it opens the directory and arms
  NtNotifyChangeDirectoryFile. This is unchanged from round 3, and the Win32 entry points are unchanged.

## Decisions

1. **NTFS (and any writable fs_ro volume).** NTFS mutations all pass through the fs_ro wrappers in
   `src/kernel/fs/fs_ro.c`: `fs_ro_create`, `_write`, `_resize`, `_remove`, `_rename`, `_set_attr` and
   `_set_times`. The VFS legacy/DOS paths (vfs.c), native POSIX (posixpath.c, fdtable.c) and Win32
   (proc/win32/files.c) reach NTFS only through these wrappers. Each wrapper now reports one
   `struct fs_ro_change` through `fs_ro_volume.changed`. The VFS sets that hook at `vfs_attach_ro` and
   clears it at expire or detach. The event uses the FAT classes:
   * create: FILE_NAME or DIR_NAME;
   * remove and rename: FILE_NAME or DIR_NAME, in both parents for a move;
   * write and resize: SIZE and LAST_WRITE;
   * attributes: ATTRIBUTES;
   * times: CREATION, LAST_ACCESS or LAST_WRITE, one per time set.

   The hook does no I/O and takes only the identity lock. The kind and id of a removed or renamed entry
   come from the cached name view of its directory. A data change names its directory from two sources:
   the cached views that list the id, and a 16-pair (id, parent) cache filled by lookups and creations.
   NTFS metadata() reports no parent.
   * When no directory is known, or more than 4 are, every watch of the volume is signalled (spurious,
     never lost).
   * A remove or rename of an entry missing from the view clears the pair cache, because a stale pair
     could name the wrong directory.
   * An unknown entry moved across directories makes the covering subtree watches `wide`.

   Hard links: a write signals the directories of the link names that are known. That is normally the
   name the file was opened by. Windows 98 programs cannot create NTFS hard links.
2. **CD-ROM and removable media.** An ISO 9660 volume never mutates, so its watch never sees an entry
   event. Media are tracked per drive letter: every watch records its letter. These events signal every
   watch of the letter:
   * `vfs_attach_ro_locked` (disc inserted),
   * `vfs_ro_expire_locked` (media generation changed or the drive is not ready: the optical poller,
     1 s),
   * `vfs_detach_locked` (eject),
   * the FAT attach and detach.

   A watch bound to the departing volume stops matching its events, because `&storage.optical[slot]` is
   reused by the next disc. The handle stays valid and keeps signalling for later media events of the
   letter. **Disagreement to report:** the directive asks for this signal "as Windows signals a media
   change", but NT CDFS never completes a notify on a CD (source above). No Windows 98 source was found.
   The signal is a CiukiOS decision. It is allowed by the model, because the contents seen through the
   handle did change.
3. **Network shares.** There are two mechanisms.
   * *This machine's changes* signal at once, as the Windows 9x IFS manager does. The router in
     `network_provider.c` reports through `np_router.changed`, which `vfs_network_register` sets to
     `vfs_watch_network_changed`. It is called after every successful mutation, with the router lock held
     and the identity lock as the only lock taken. The reported mutations are:
     * mkdir: DIR_NAME;
     * unlink: FILE_NAME;
     * rmdir: DIR_NAME;
     * rename: both name classes in both parents;
     * metadata by path or handle: the NP_SET_* fields as classes;
     * open with O_CREAT or O_TRUNC: FILE_NAME and/or SIZE|LAST_WRITE;
     * write and SetEndOfFile: SIZE|LAST_WRITE;
     * close after a write: SIZE|LAST_WRITE (the server stamps the time at close).

     Matching uses the canonical UNC of the watched directory against share root + provider-relative
     parent, with ASCII case folding as the router does. A subtree match is by path prefix, so moved
     directories need no tracking. This covers DOS, native and Win32 callers, because all use the router.
   * *Another machine's changes*: NT_TRANSACT_NOTIFY_CHANGE is not used. Every provider callback runs with
     the whole router serialized (`network_provider.h`: "Callbacks run with the router serialized"), and
     the SMB client (`apps/files/smb_client.c`) handles one request at a time per connection. A request
     that stays pending at the server would therefore block every share. Windows 9x servers do not
     implement NT transactions (no CAP_NT_SMBS). The Linux SMB1 client does not use the request either.
     **Decision:** use a bounded polling fallback for every server:
     * The kernel task `share-notify`, started with the network runtime, wakes every second.
     * Each wake lists one due network watch (round-robin) with `np_list`, using the caller's identity and
       spelling, so the listing goes through the caller's mapping.
     * A watch is due at most every `VFS_WATCH_NET_POLL_MS` (5000 ms).
     * A subtree watch lists at most `VFS_WATCH_NET_DIRS` (32) directories, breadth-first.
     * The entries are folded into seven order-independent 64-bit digests: file names, directory names,
       attributes, size, last write, last access and creation. Directory sizes and times are not counted,
       because they follow their contents. `.` and `..` are skipped.
     * A digest that differs within the filter signals the watch.
     * The first listing (`vfs_watch_prime_network`, run by FindFirstChangeNotification with no lock held,
       before the handle is published) takes the baseline.
     * A tree over the bound signals on every poll (spurious, never lost).
     * A failed listing signals once when a known state is lost. The next successful listing compares
       with the old baseline.
     * A name change also alters the data digests, so a remote create or delete may also signal a
       data-only filter (spurious).
     * A local change can be signalled twice: once by the hook and again by the next poll.

     No wire format is introduced. The poll uses the existing TRANS2_FIND_FIRST2 listing of the SMB
     provider.

   This goes beyond Windows 98, which never reports another machine's changes. It is the gap this round
   was asked to close.
4. **Unchanged.** There are no new ABI numbers. W32_F 25/26 and syscall 106 stay unused, and
   W32_F_WATCH / W32_F_WATCH_NEXT keep their records. Errors and the per-owner and global bounds are as in
   round 3. A device-provider directory with no volume and no share keeps a valid handle that never
   signals.

## Bounds

| Resource | Bound |
| --- | --- |
| Watches | 64 in all, 16 per process (unchanged); fs_ro subtree 64 ids (as FAT) |
| Network watch state | one page-rounded allocation of 2.2 KiB per network watch (UNC + caller path), freed with the watch |
| Network poll | 1 task wake per second; 1 watch per wake; a watch at most every 5 s; at most 32 listings per poll; one transient 11.4 KiB contiguous work area, allocated only when a watch is due |
| fs_ro parents | 16 (id, parent) pairs per fs_ro volume; at most 4 directories per data event |
| Locks | hooks take only the identity lock and do no I/O; poll order is watch_poll_lock -> router lock (I/O) -> identity lock; no VFS lock is held during a listing |

## Providers before and after

| Provider | Round 3 | Round 4 |
| --- | --- | --- |
| FAT (all frontends) | signals | unchanged; plus a media signal on the letter's attach and detach |
| NTFS writable (Win32, DOS/legacy, native) | handle valid, never signals | create, delete, rename/move, write, SetEndOfFile, attributes and times signal their classes; subtree kept exact; volume-wide fallback when the directory is unknown |
| NTFS read-only mount | never signals | no mutation possible; media and unmount signal |
| CD-ROM (ISO 9660) | never signals | disc insert, swap (media generation) and eject signal every watch of the drive |
| Network share, this machine's change | never signals | immediate signal through the router hook (DOS, native, Win32) |
| Network share, another machine's change | never signals | found by the bounded 5 s listing poll; subtree up to 32 directories |
| Device directories (/dev, no volume) | never signals | unchanged |

## Tests

Run from the worktree with `nice -n 19 timeout 590`. All harnesses run with ASan and UBSan;
`test_fsnotify` also runs with LeakSanitizer.

* `python3 -m unittest tests.host.fs.test_fsnotify`: `RESULT groups=5 checks=851 failures=0`.
  * The FAT12/16/32 groups are unchanged from round 3.
  * New group `PASS fs_ro fsnotify`. An in-memory fs_ro driver with the fx-bc-ntfsw write operations,
    on the production fs_ro and VFS through the legacy table. It covers: create, write, attributes and
    times by class; the subtree read at add and grown or shrunk by mkdir/rmdir; a moved-in directory
    making the watch wide; a nested in-place rename; and a data change naming its directory with no
    volume-wide signal. CD-like read-only volume: insert, media-generation swap, re-insert and eject
    signal the drive's watches.
  * New group `PASS network fsnotify`. A provider model of a server on the production router. It covers:
    a remote create, rewrite, attribute change and deep change found by the poll; quiet polls when
    nothing changed; local mkdir, open/write/close, metadata and rename signalled without a poll; the
    over-bound tree; server loss and return; the listing count per poll; and no leak.
* `python3 -m unittest tests.host.test_ntfs_write_paths` (6 tests, OK; ntfs-3g consistency unchanged).
  `kernel32_ntfs.c` now runs FindFirstChangeNotification on a real NTFS volume through the Win32 file
  service: create, write, SetEndOfFile, SetFileAttributes, the subtree, a directory made below, MoveFile
  across directories, DeleteFile and RemoveDirectory. It then checks that a watch of `E:\` signals when
  the volume is unmounted. **On the round-3 code it fails:**
  `FAIL tests/host/win32/kernel32_ntfs.c:189: watch_signalled(tree) && watch_signalled(flat) && ...`
  (the first NTFS create never signalled).
* Regression: `tests.host.win32.test_kernel32.Kernel32Files.test_drive_service_on_real_vfs` (OK, round-3
  change_notification included), `tests.host.test_optical` (20 OK), `tests.host.test_iso_joliet83`
  (4 OK), `tests.host.net.test_network_integration` (2 OK), `tests.host.net.test_smb` mpr, provider,
  unc_regression, vfs, wire, files_shared and files_media_space (OK), `tests/host/net/control_admin_run.py`
  and `tests/host/net/netbios_run.py` (exit 0, i686 objects with no duplicate symbol), and the storage
  harnesses `test_storage_namespace` and `test_storage` (failures=0).
* i686 compile with the kernel flags: vfs.c, fs_ro.c, network_provider.c, vfs_network.c, network_runtime.c,
  proc/win32/files.c, mount.c, optical.c, media_cd.c, ntfs_fs.c, iso9660.c, posixpath.c, fdtable.c,
  network_smb.c.

## Runtime record

At network runtime start, once per boot:
`[network] notify stage=poller interval_ms=5000 result=0`.

## Remaining

* A pending NT_TRANSACT_NOTIFY_CHANGE needs a multiplexed SMB client. That means MIDs in flight,
  responses received out of order, and SMB_COM_NT_CANCEL at handle close. It also needs a router that
  does not hold one lock across a request. It would give NT servers sub-second remote notification. The
  poll covers every server meanwhile.
* Remote changes deeper than 32 directories of a subtree are reported by a signal on every poll, not
  precisely.
* NTFS hard links: only the known link directories (views, recent lookups) are named, otherwise every
  watch of the volume.
