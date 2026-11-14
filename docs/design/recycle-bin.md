# Recycle Bin (G2)

## fx-recyclebin: private bins (2026-11-14)

The lead's fx-recyclebin decision supersedes the single shared bin below on
volumes with a ready CiukiOS OWNER store. Microsoft engineer Raymond Chen's
[FAT/NTFS layout explanation](https://devblogs.microsoft.com/oldnewthing/20060131-00/?p=32453)
explicitly separates the shared FAT `RECYCLED` from NTFS `RECYCLER/<SID>`:
the distinction is security, not the filesystem spelling alone. CiukiOS uses
its authenticated numeric uid, `RECYCLER/u%08x`, on managed volumes including
managed FAT32. Ownerless FAT keeps `RECYCLED`; no folder name supplies authority.

Microsoft [KB 136517, archived original](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/136/517.HTM)
describes INFO2, renamed objects, original-path restore, quota eviction and
the Recycle Bin desktop.ini CLSID. It does **not** establish the per-SID NT
layout; Chen is the primary source for that distinction. Microsoft's
[Desktop.ini documentation](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini)
describes shell presentation metadata, not an access-control mechanism.
The existing 280-byte INFO2 format remains CiukiOS's format; adopting the NT
security layout does not claim binary compatibility with XP's Unicode records.
The local Windows 98 Resource Kit `wrkc10_5.htm`, “Managing the Recycle Bin to
Free Disk Space”, was rechecked: drive percentages, Properties, explicit
Shift+Delete and explicit bypass remain supported. A failure to create a
private bin, acquire its lock, query capacity or move an object is an error,
never an implicit permanent delete.

Private bin labels derive from resolved components under a pinned RECYCLER
root. Only the matching uid or an administrator can access a user's subtree;
the shell enumerates its own bin even for administrators. Legacy managed
RECYCLED contents are restricted to administrators until ownership can be
established. Do not infer ownership from the uid of the old shared bin's
creator, or assume that a hexadecimal profile basename is its owner's uid:
the committed OWNER profile record is authoritative. Migration preserves
original paths and exact FILETIME values, and does not overwrite collisions.

Implementation details for review:

- The existing `stat.st_uid` reports the resolved OWNER uid for profile,
  creator and private-bin objects; unknown ownership is `CIUKI_UID_INVALID`.
  A ready managed volume root reports SYSTEM uid 0. Both shell implementations
  query that root to select the layout, failing on query errors. No ABI layout,
  public header, syscall number or new credential transport is needed.
- The new kernel labels pin RECYCLER and its uid roots. Standard users can
  stat/traverse the common parent and create their own uid directory, but cannot
  enumerate it. Native getdents and DOS/Win32 find enforce that restriction;
  guessed paths and aliases still check the resolved private uid. Directory
  creation is distinguished from file creation so the first user cannot claim
  RECYCLER as a regular file. Existing open/cwd/mapping exclusion remains in
  force for changes of policy class.
- Preferences now live in `<profile>/Settings/recycle.cfg`, matching the
  private quota and permitting standard users to save Properties. The
  profile-less bootstrap keeps the machine path. INFO2 and desktop.ini are
  separate per uid, with the existing lock/publication protocol. The NT layout
  uses KB 136517's ASCII CLSID-only desktop.ini; it contains no localized text.
- At the first **administrator** access, legacy INFO2 records whose original
  paths name a still-committed profile move to that OWNER uid's bin. Dot
  components are refused for ownership inference. A profile basename is not
  decoded as a uid. Removed/unknown profiles, shared paths, creator roots that
  might have been recreated, and orphans remain administrator-only. Standard
  users cannot inspect the old aggregate INFO2, whose other original paths are
  private data. Automatic migration on a standard user's first access, before
  any administrator access, would require a privileged migration service;
  this implementation does not introduce one. This timing requires lead review.
- Shell listings, full/empty state, Empty, Restore, properties and quota refer
  to the caller's bin. Administrators additionally see unresolved legacy
  objects, with distinct selection keys even when stored names collide with
  their private bin. They do not aggregate other users' private bins.
- Existing Windows 98 removable-media semantics remain: normal deletion on
  removable/optical media is explicit permanent deletion, without creating a
  bin. An ownerless fixed FAT volume uses RECYCLED. The same directory helper
  returns RECYCLED for ownerless removable FAT; changing the removable-delete
  policy is outside this layout/security transition.


Written 2026-10-23 21:30 CEST for directive G2
(`docs/directives/g1-g6-os-gaps-batch-1.md`). Rows closed in
`os-feature-inventory.md`: FM-13, FM-23, DT-1, DD-6, MM-2 and DT-5 (Shift+Del).
The Win32 `SHFileOperation` side is described under "Win32".

## Research (before the code)

- Windows 98 Resource Kit, ch. 10 "Disk Management", *Managing the Recycle Bin
  to Free Disk Space* (`wrkc10_5.htm`): "When you delete a file or directory,
  it is moved to the Recycle Bin, but it still takes up space on the hard
  disk"; SHIFT while deleting, or the property *Do not move files to the
  Recycle Bin*, avoids the bin; the bin's maximum size is a percentage chosen
  with a slider, "separately for each hard disk drive" with *Configure Drives
  Independently*.
- Resource Kit appendix G, *Shortcuts for Objects, Folders, and Windows
  Explorer* (`wrkappg_1.htm`): "SHIFT+DELETE: Delete file immediately without
  putting it in Recycle Bin."
- Microsoft, [SHFILEOPSTRUCT](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa):
  `FOF_ALLOWUNDO` "preserve undo information, if possible"; with
  `FO_DELETE` it sends the files to the Recycle Bin, but only when `pFrom` has
  full paths ("If `pFrom` is set to a file name without a full path, deleting
  the file with `FO_DELETE` does not move it to the Recycle Bin"). `FOF_WANTNUKEWARNING`
  asks for a warning when a file is destroyed instead of recycled.
- Removable media: files deleted from a floppy, a USB stick or a network drive
  are not recycled (period sources: the 1998 course note at
  [cs.montana.edu](https://www.cs.montana.edu/courses/spring2007/150/cs/150windows/recycle.htm),
  [Computer Hope](https://www.computerhope.com/issues/ch001009.htm),
  [O'Reilly, Windows XP Home](https://www.oreilly.com/library/view/windows-xp-home/0596002602/ch04s04.html)).
  The same sources say a bin exists per drive.
- INFO2 (Windows 95/98/ME): `C:\RECYCLED\INFO2` plus the items renamed
  `D<drive letter><record number>.<extension>` ("DC1.TXT"); a 20-byte header
  and 280-byte records: the ANSI original path (260 bytes), the record number,
  the drive number (A: = 0), the deletion time as a FILETIME and the size
  (4 bytes). Microsoft never published the format; the layout comes from the
  forensic literature and tools that parse it (the rifiuti/rifiuti2 manuals,
  the "Forensic Analysis of Microsoft Windows Recycle Bin Records" paper;
  version 4 = 280-byte records, version 5 = the 800-byte Unicode records of
  2000/XP). Only the record size and the field order are relied on.
- Confirmation strings are Windows 98's shell32 wording ("Are you sure you
  want to send '%s' to the Recycle Bin?", "... these %d items ...", "...
  remove the folder '%s' and move all its contents to the Recycle Bin?", the
  same three without the bin for a permanent delete).

## Decisions

1. **One service, in the Files model.** `apps/files/recycle.inc` is included at
   the end of `model.c` (declarations in `model.h`), so every program that links
   the Files model has the bin and no build list changes. It owns the policy,
   INFO2, the bin of one drive, the job attachments and the folder view.
2. **fx-17's engine does the work.** A delete is an ordinary `FM_DELETE`
   `fm_job` whose sources may carry a destination (`struct rb_job`, in
   `fm_job.bin`): a recycled item is one `rename()` into `RECYCLED` (a copy
   never happens: the bin is on the same volume), the others are removed as
   before. Restore is an `FM_MOVE` job with a per-source target (the original
   path), so fx-17's replace prompt, progress dialog, cancel and error texts are
   shared. Empty and Delete inside the bin are `FM_DELETE` jobs over stored items.
   fx-19's drop rule is unchanged: the bin icon and the bin window accept a
   move only (never a copy), refuse a CD and items already in a bin.
3. **Records follow what moved.** After the count pass the job reserves record
   numbers (INFO2's header carries the next number) and decides per item;
   the records are written when the job ends, for the items that completed (a
   cancelled job records the finished items only). Whatever a crash leaves
   stored without a record is adopted on the next listing as an *orphan*
   (listed under its stored name, location unknown): Delete and Empty remove it,
   Restore refuses it. A record whose stored item is gone is dropped.
4. **Per volume.** `C:\RECYCLED` (`/RECYCLED`), `D:\RECYCLED` (`/mnt/d/RECYCLED`)...
   exist only for fixed disks: the media state (`removable_mask`) of the program
   that deletes says which drives are fixed (`fm_model.fixed`, bit 0 = A:; C: is
   always fixed; before the first media read only C: counts). Everything on
   removable or optical drives deletes at once, as Windows 98 does. `RECYCLED` is
   hidden at every volume root (`fm_hidden`), like Windows' system folder.
5. **INFO2 writes** are exclusive-temporary + replacing rename (as the file
   clipboard), under `INFO2.lck` (exclusive create; contention after 1.5 s
   fails the job with EBUSY and leaves the items where they are), because Files
   and the shell may both delete. Native INFO2 and policy publication preserve
   occupied temporary names, try up to 32 exclusive candidates (the reserved
   name, then `.1` through `.31`), and remove only their own failed output.
   Occupied names are not evidence of a crash and are not blindly deleted.
   Both native and Win32 readers reserve the exact case-insensitive metadata
   names `INFO2`, `INFO2.bak`, `INFO2.lck`, `desktop.ini`, `INFO2.tmp` and
   `INFO2.tmp.1` through `.31`. Residual publication metadata is excluded from
   listing, usage/quota, full/empty detection, Empty and stored-path exports;
   unrelated names (including `.0`, `.01`, `.32` or suffix extensions) remain
   recoverable user orphans. Metadata classification does not permit cleanup.
   Lock age never proves abandonment: directory
   scans can legitimately hold it for longer than 30 s. Both APIs record the
   native PID and process start tick and recover only a dead identity, under
   the same short broker guard used by desktop Undo (see below).
6. **The bin as a location.** `Recycle Bin` (the typed address; the virtual path
   `FM_RECYCLE`, whose ':' cannot occur in a FAT name) lists every fixed drive's
   items. Entries keep the stored name internally (unique, safe for selection and
   refresh) and show the original name through their record; `fm_entry_path`
   returns the stored path so every job works on real paths. Details columns:
   Name, Original Location, Date Deleted, Type, Size, Modified; sort keys 4 and 5
   exist only there. Cut, Copy, Paste, New, Rename and dragging out are
   disabled: items leave the bin through Restore.
7. **Restore** moves to the original path and recreates missing folders
   silently (the directive's "recreating folders"); an existing name raises the
   ordinary replace prompt; the record is removed when the item moved.
8. **Policy** in `/system/settings/recycle.cfg` (text): `confirm`, `independent`,
   `nuke`, `percent`, `drive.<l>.nuke`, `drive.<l>.percent`. Percentages are 1-100
   (Windows' slider allows 0; 0 would refuse every delete). The *Display delete
   confirmation dialog* option governs every delete prompt, permanent ones too
   (Windows 98 has no separate nuke prompt; `FOF_WANTNUKEWARNING` is NT 5).
9. **Size limit.** The maximum is `percent` of the drive. When the limit is
   exceeded the oldest items are removed for good (oldest deletion time, then
   lowest record number), including earlier items in the same batch. Each item
   that exceeds the entire quota is refused and stays at its original location;
   the report offers increasing the limit or using Shift+Delete explicitly.
   Native code queries `MEDIA_GET_SPACE` for the selected drive; Win32 uses
   `GetDiskFreeSpaceExA`. Both multiply total clusters/bytes using 64-bit
   arithmetic and fail safely when capacity is unavailable. `rb_capacity_hook`
   supplies explicit fixture capacities in host tests. Live tree sizes, rather
   than INFO2's saturated 32-bit size field, account for objects above 4 GiB.
   INFO2 publication precedes victim removal under the shared bin lock; a failed
   publication restores newly moved originals before removing any victim. A
   conflicting original is never overwritten during rollback.
10. **A path longer than INFO2's 260 bytes** (a CiukiOS path can be up to 1039) is
    refused with a report, like a too-large item.
11. **Migration of the old Trash.** Items in `/Documents/Trash` (the pre-G2
    desktop Trash, which only ever received Desktop items) become bin records with
    the Desktop (`C:\Documents\Desktop\<name>`) as original location and their
    modification time as deletion time; the folder is removed when empty. It runs
    at the first write to the bin, at the first listing of the bin and once in the
    desktop's folder worker; until then the desktop icon is full. The image builder
    no longer creates `/Documents/Trash`; `RECYCLED` is created on first use.
12. **Desktop.** The icon is "Recycle Bin" (its saved position keeps the key
    `/Trash`), the open or full picture is Tango's `user-trash` or `user-trash-full`
    (polled once a second beside the Desktop folder, updated at once after the
    shell's own jobs). Menu: Open, Empty Recycle Bin (disabled when empty),
    Properties (Files opens at the Recycle Bin Properties dialog). Delete, Shift+Delete
    and the drop on the icon go through one request that asks first (a Yes/No
    question in the shell's message window: Enter, Y or the Yes button; Esc, N, the
    No button or closing the window answer No). The `empty_recycle` sound event
    (`SOUND_EMPTY_RECYCLE`) plays when an Empty finishes, from the desktop and from Files.
13. **Properties** (Files, Recycle Bin Properties): one setting for all drives or
    one per drive (the Drive button walks Global, C:, D:, ...), *Do not move
    files to the Recycle Bin*, the maximum size as a percentage (with the size it
    makes) and *Display delete confirmation dialog*. The toolkit has no slider or
    tab strip that reports to its application inside a dialog, so the size is an edit
    field and the drive choice a button; the settings are the same as Windows 98's.
    Item properties (double click or Properties on an item): name, type, original
    location, deletion time, size, modified time.

## Win32

`SHFileOperationA` with `FO_DELETE | FOF_ALLOWUNDO` (`sdk/win32/shell/fileop.c`,
`rb_recycle`) no longer fails with ERROR_CALL_NOT_IMPLEMENTED: it moves the item
into `X:\RECYCLED\D<drive><n>[.ext]` and appends the same INFO2 record the native
service writes (under the same `INFO2.lck`), so Files shows and restores it.
The policy file is honoured (`nuke`, per-drive `drive.<l>.nuke`, and the size
percentage: an item above the limit fails with ERROR_DISK_FULL, never lost).
Items go to the bin only when the drive is `DRIVE_FIXED`, the path is absolute
and not already in a bin; everything else, and every delete without
`FOF_ALLOWUNDO`, is deleted at once as before. The confirmation says "Send ... to
the Recycle Bin" when the items will be recycled. Win32 deletes trim immediately
using the same deletion-time/index order and actual per-volume quota as native
operations; `FOF_WANTNUKEWARNING` and name
mappings (`0x20` = `FOF_WANTMAPPINGHANDLE`) are not provided (error 120). The
loader's shell import table gains `GetDriveTypeA`, `GetSystemTime`,
`SystemTimeToFileTime`, `GetDiskFreeSpaceExA` and `Sleep` (`scripts/win32/shell.py`). Tested in
`tests/host/win32/installers/shell_test.c` (INFO2 bytes, FILETIME, numbering).

## Remaining gaps (explicit)

- Dragging items out of the bin (Windows allows it) and Cut/Copy in the bin are not
  offered; Restore is the way out. An orphan (no record) can only be deleted.
- No Create Shortcut/Properties of the bin's own Rename/Size options. Recycled
  delete Undo is provided by the shared G8 journal (see `file-operations.md`).
- Network drives are not a CiukiOS concept yet (NW-12); they would be removable.
- Each drive's bin settings of drives without a letter in the drive walk (the
  Drive button lists the drives that exist when the dialog opens).

The fx-os-fileops research record and primary-source links are in
[file-operations.md](file-operations.md#fx-os-fileops-policy-and-safety).
Win32 stages a durable `INFO2.tmp`, renames the previous INFO2 to `INFO2.bak`
under the shared lock, then publishes the temporary. Synchronous failures restore
the backup and original source. A later writer recovers an interrupted backup;
a crash after moving an object can still leave an orphan with no original-path
record. This is recovery, not a multi-file power-loss transaction.


## fx-os-fileops review corrections

The Resource Kit passages and Microsoft association references in
[file-operations.md](file-operations.md#fx-os-fileops-policy-and-safety) were
rechecked against the committed implementation. The percentage is a fraction
of actual volume capacity; an unavailable capacity recheck is an I/O failure,
not a zero quota. Finalization rolls back the new moves without publishing
records or removing any quota victims when that recheck fails.

Microsoft's [FILETIME definition](https://learn.microsoft.com/en-us/windows/win32/api/minwinbase/ns-minwinbase-filetime)
defines 100 ns ticks since 1601. Preserve all INFO2 ticks through native
load/save and eviction comparisons; Unix seconds remain the display value.
Both APIs order recorded items by full FILETIME, then INFO2 index. Orphans
have only filesystem modification metadata on the native side, so Win32
normalizes their comparison time to seconds as well.

Microsoft's [CreateFile documentation](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
defines CREATE_NEW as failing when a file exists. Both APIs use that exclusive
creation protocol for INFO2.lck and release only their acquired lock. Native
code must not unlink an existing lock on the strength of its modification
time: a Win32 recursive scan can still own it.

### Owner-death recovery (fx-os-fileops3)

The lead's follow-up requires crash recovery with the desktop Undo rule.
Microsoft's [Process Handles and Identifiers](https://learn.microsoft.com/en-us/windows/win32/procthread/process-handles-and-identifiers)
only guarantees a PID during a process's lifetime; a PID alone cannot prove
ownership after reuse. This is an internal CiukiOS protocol, not a claim about
Windows 98's lock-file implementation. The Resource Kit's Chapter 10 percentage
policy and Appendix G Undo behavior remain unchanged.

`INFO2.lck` contains 24 bytes: `CIUKRBL1` (8 bytes), native PID (little-endian
u32), reserved zero (u32), and process start tick (little-endian u64). Native
callers query `ciuki_proc_list`; Win32 callers query the same kernel snapshot
through `W32R_PROCESS_OWNER` in the authenticated broker. PID 0 in that request
means the authenticated caller. LIVE and STOPPING retain ownership, including
suspended processes. Absence, ZOMBIE or a different start tick proves the old
identity dead. Snapshot or I/O errors refuse recovery. CiukiOS allocates PIDs
monotonically and refuses allocation at `CIUKI_ID_MAX`, so PID/start cannot be
reused within a boot even for processes born in the same timer tick.

All inspect/recover/exclusive-create/write/sync/close transactions hold the
existing `W32R_PROFILE_ACQUIRE` lease, shared with native Undo. The broker
serializes clients and releases that lease on disconnect/death. It is released
before scanning, moving files or updating INFO2. Thus two contenders cannot
both remove an old lock and then unlink each other's replacement. An incomplete
pre-publication record can be removed under this guard: its publisher cannot
still be writing while another caller holds the lease. Normal unlock needs no
guard: its process is still live, so no contender can have replaced its record.
Mixed versions of the lock protocol in one running session are unsupported.

At logon, `rb_session_start` removes lock files on C: and present D:–Z: volumes
under the guard, after old-session writers stop and before file discovery
workers start. It preserves INFO2 and stored items for the existing recovery
paths. This prevents a previous boot's matching PID/tick pair from retaining
ownership. No elapsed-time test or age-based takeover exists.
