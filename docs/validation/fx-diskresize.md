# fx-diskresize: no lockout after an unclean shutdown; Disk Management Resize/Move

Directive: `docs/directives/fx-diskresize.md`. Part A (blocker) removes the
read-only lock-out a skipped startup ScanDisk caused; Part B adds Resize/Move
of FAT partitions to Disk Management with GNU parted's FAT resizer.

## Part A: an unclean shutdown never locks the user out

### What the trial log shows

`build/codex/scandisk-lockout-boot.log` (boot after a hard freeze, build
1f76f61808ea):

- `[init] flag ... boot_flags=00100208`: bit 20 is `CBI_F_SCANDISK_SKIP`, set
  only by the loader when Esc is read at its message "CiukiOS was not shut down
  properly. ScanDisk will check your disks. Press Esc within 10 seconds to skip
  ScanDisk." (`src/boot/ciukldr/startup.inc` `autoscan_check`). The same flag
  word appears in the earlier trial log quoted by `fx-scandiskboot.md`.
- `storage_scandisk_policy` turned the flag into `scandisk_skip`;
  `storage_enable_write` then set both fixed volumes to `CIUKI_SCAN_SKIPPED`
  at once, which is the `[scandisk] progress drive=C state=2 percent=0
  elapsed_ms=0` record (no check ran: zero milliseconds), and returned without
  opening a write session. Since fx-scandiskboot, Skip deliberately kept a
  fixed volume read-only, and the census worker, the system-volume settle and
  the writer's wait all paused on `SKIPPED`: C: and D: stayed `mode=ro`
  forever.
- Consequences: no BOOT.LOG (`early disk log checkpoint failed error=-11`,
  `system volume unavailable ... recovery required`), `dosvm image stamp write
  error=-30`, and LOGON's gate: `session start blocked: C: read-only
  cause=scandisk_skipped`. LOGON mapped that cause to the generic "disk
  metadata is damaged" text with no action, and a click on an account got
  BEGIN_AUTH -EROFS, which the UI shows as "Logon is not available right now."
  The only way out was the power button, and the next start asked again.

Whether the Esc was typed deliberately or was a key still in the BIOS buffer
cannot be told from the log; both are handled below.

### Sources

- Windows 98 Resource Kit (licensed local copy, `build/rskt/` in the lead
  checkout; not copied here): chapter 10 "Troubleshooting Disks and File
  Systems" (`wrkc10_9.htm`): "ScanDisk will be run automatically when your
  system restarts. By default, a message will be displayed before ScanDisk
  starts"; chapter 5 MSDOS.SYS options (`wrkc05_4.htm`): `AutoScan=1` prompts
  and starts ScanDisk after one minute without an answer, `2` starts it
  without prompting, `0` disables it. Chapter 10 `wrkc10_1.htm`/`wrkc10_6.htm`
  (improper shutdown detection), as cited by fx-scandiskboot.
- [Microsoft KB Q118579](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/118/579.HTM)
  (MSDOS.SYS AutoScan) and [KB Q152404](https://helparchive.huntertur.net/document/106461):
  cancelling the startup check continues Windows startup; the indications
  stay, so the check is offered again. Nothing makes the boot volume
  read-only. (This is the Windows 95 OSR2/98 real-mode ScanDisk path, not NT.)
- [Microsoft FAT specification 1.03](https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf),
  section 4.2: FAT[1] `ClnShutBitMask` 0x08000000 and `HrdErrBitMask`
  0x04000000 (FAT32); they ask for a check, they do not prove corruption.

### Decisions and changes

1. **Skip omits the repair, never the consistency proof** (restores the
   fx-scandiskskip policy that fx-scandiskboot had replaced). On a skipped
   fixed volume the existing read-only integrity proof still runs (immediately
   for a small volume, in the worker's bounded turns for a deferred one, and
   synchronously for C: before logon in `storage_system_volume_settle`). A
   consistent volume is admitted writable with its dirty indication kept, so
   the next start offers ScanDisk again (Windows 98 behaviour). The progress
   record reports `SKIPPED` at 100 %. A failed proof (unproved file tails,
   cross-links, FAT copies...) reports `FAILED` with a named cause
   (`unproved_tails` is now a `readonly_reason`). `src/kernel/fs/mount.c`,
   `src/kernel/fs/fat.c`.
2. **Start repairs online from any read-only state** (`CIUKI_SCAN_START` is
   accepted from SKIPPED, CHECKING, FAILED or IDLE of a read-only fixed volume,
   resetting the progress of a new check); a Skip during a repair that is
   already under way lets the ordered repair finish. Hard causes still refuse
   write admission at the end.
3. **LOGON never shows a silent "unavailable" for a read-only C:.** The
   coordinator offers *Run ScanDisk now* (`LGN_CMD_SCANDISK`: call 99
   SCAN_PROGRESS START on C:, progress shown on the welcome screen through the
   new UI_STATE `progress` field and `LGN_MSG_RO_SCANNING`); when the online
   repair fails or cannot run (C: not mounted) it offers *Restart and repair*
   (`LGN_CMD_SCANDISK_RESTART`: the boot-status request SCANDISK|THOROUGH,
   then the existing restart through the power frame). Causes ScanDisk cannot
   change (durability, write protection, write errors, quarantine, policy)
   offer neither. A refused logon keeps the cause text instead of "Logon is
   not available right now". English and Italian. `apps/logon/*`.
4. **A scheduled check runs without the skippable message** (the loader skips
   the Esc prompt when the boot-status request already set
   `CBI_F_SCANDISK`), and **the loader discards type-ahead** before its
   message, so only an Esc typed after the message skips the check.
   `src/boot/ciukldr/startup.inc`.
5. The system volume above the deferred-mount size (a C: grown by Part B) is
   repaired by the real ScanDisk engine (`boot_scandisk`) before anything
   starts when the loader scheduled a check, as the small C: already was.
6. The skip source is logged: `[scandisk] policy skip=1 source=loader_esc` or
   `source=autoscan=0`.
7. The desktop's ScanDisk notice no longer says "stays read-only" for a skipped
   drive; it reports the running quick check, then "can be used normally".

Repair failure: when the repair itself fails (I/O error, damaged structure it
cannot fix, no memory), C: is not admitted writable; LOGON then offers
*Restart and repair*, whose thorough boot ScanDisk runs before mounting. A
consistent volume is never left read-only.

## Part B: Disk Management Resize/Move with GNU parted's FAT resizer

### Sources and versions

- GNU parted 3.6 (2023-04-10), <https://ftp.gnu.org/gnu/parted/parted-3.6.tar.xz>,
  SHA-256 `3b43dbe33cca0f9a18601ebab56b7852b128ec1a3df3a9b30ccde5e73359e612`,
  signature verified (Brian C. Lane, B4C6 B451 E4FA 8B42 32CA 191E 117E 8C16
  8EFE 3A7F). The resizer is the `libparted-fs-resize` library of
  `libparted/fs/Makefile.am`: `r/filesys.c` and `r/fat/*` (the library the
  `fatresize` tool links). Vendored in `third_party/parted-fatresize/` with
  NOTICE, COPYING (GPLv3+), UPSTREAM.sha256 and PORTING.md (changes C1-C9).
- libparted's own ordering (`resize.c` `fat_resize`): duplicate the clusters
  that cannot stay in place and every directory cluster into clusters free in
  the old file system and outside its metadata (`context.c`
  `fat_op_context_create_initial_fat`: "This will leave the original file
  system intact, until the partition table is modified"), build the new FAT,
  rebuild the directory tree in the duplicates, write both FATs, copy the
  hidden sectors, write the boot sector and its backup, write FSInfo; the
  caller then changes the partition table.
- Microsoft FAT specification 1.03 (FAT32 needs at least 65525 clusters;
  FSInfo and backup boot sector at sectors 1 and 6). ATA/ATAPI-6 FLUSH CACHE
  (as `disklease.c`): a completed flush means earlier writes are on the media.

### Power-loss safety (CiukiOS glue, `src/kernel/fs/fatresize.c`)

libparted's sequence is kept. The glue classifies every write: a sector that
the old file system does not use (not its reserved area, FATs or FAT16 root,
not a cluster whose old FAT entry is non-zero, inside the old partition or in
unallocated space) is written directly; every other changed sector is held in
memory (unchanged ones are skipped: libparted rewrites static "underlay"
fragments). Reads see the held sectors. So until the commit the disk holds the
complete old file system plus data in its free clusters.

Commit: the held sectors are written as a redo journal (record table then
data, CRC-32) into clusters free in both the old and the new file system,
flushed; then the header at disk LBA 2047 (`CRSZ`, state COMMITTED, the old
and new 16-byte table entries, journal runs, CRCs) is written and flushed.
Apply: the held sectors in place, the table entry, flush, the header cleared,
flush. Replay (identical in `fatresize_boot` and in the loader) re-applies the
records and the entry when the table holds the old or the new entry, and is
idempotent. A power cut before the header is durable leaves the old layout; at
any later point the next start completes the new layout before the volume is
read. The loader replays before `fat_mount` reads C: (`src/boot/ciukldr/resize.inc`)
and updates the relocated MBR copy at 0:07BE it checks the BPB against.

The header sector is in the MBR gap: the operation is refused when any
partition starts at or below LBA 2047 or the sector holds foreign data (a boot
manager), and when an earlier committed resize is still pending.

### Operations and policy

- Extend (same start, larger, into adjacent unallocated space), Shrink (same
  start), and moving the start right (shrink from the front). The start never
  moves left; the FAT type never changes; a logical drive stays inside its
  extended partition and is not extended across EBRs.
- The system volume is never resized while mounted: SCHEDULE stores the request
  in the header (state SCHEDULED, one request per disk) and the next start runs
  it in `storage_add_disks` before any partition is mounted
  (`storage_resize_boot`), with `[resize] progress` records; a refusal leaves
  state FAILED with its error for Disk Management.
- A data volume is resized online under the partition-editor lease: it is
  detached (refused with open files, current directories, transactions, the
  pagefile or a running census), cleanly unmounted, resized with only its drive
  reserved and the namespace lock released, and published again under the same
  letter. A busy volume is scheduled for the next start instead.
- Before anything is written: the production ScanDisk engine checks the
  partition read-only (refuse on errors), the FAT clean bits must be set, the
  file system must fit its partition, and the new size must be at least
  libparted's resize constraint (`fat_get_resize_constraint`).
- The reserved area of a FAT32 volume is kept exactly (port note C1): C:
  keeps its 160 sectors, which `blackbox_bind` requires.
- Memory: libparted holds the old and new FAT, one byte per cluster and the
  remap table; about 26 MB for a 60 GiB volume with 32 KiB clusters. An online
  allocation failure is reported; scheduling runs it at the next start.

User interface: Disk Management's *Resize/Move...* button (EN/IT) asks the
kernel for the limits (QUERY), shows *Free space before* and *New size* in MiB
with the allowed range, confirms, then applies or schedules ("The change is
scheduled. CiukiOS resizes the partition the next time it starts"). A refused
request shows the kernel's reason; a request that failed at the last start is
reported after Refresh.

Owner case: D: (LBA 1048576 to the end) moved right to LBA 2097152 online,
then C: extended to LBA 2097151 (1 GiB) and scheduled; the next start resizes
C: before mounting it.

## Tests

`scripts/test/host_fs_tests.sh --diskresize` (also in the full run as group
`diskresize`), and the updated suites listed in
`build/codex/fx-diskresize-report.md` with their results.

## Amendment 1 (fx-resizeowner, 2026-11-17): layout-bound records follow the resize

QEMU acceptance `acc-disk-resize` (image 6c767cdb) extended C: from 512 MiB to
1023 MiB successfully, but the next start logged `[owner] store unavailable ...
error=-5` and the logon screen stayed unavailable. Cause: an OWNER record's
proof (`owner_object_proof`) names a directory by its first cluster; libparted
renumbers every cluster when the FAT grows (`fat_construct_directory` maps each
first cluster through `fat_op_context_map_cluster`), so `owner_open_resume`'s
verify failed for every profile. Full analysis, the audit of every record that
names the physical layout of a FAT volume, and the sources:
`docs/validation/fx-resizeowner.md`.

Decision (the directive's second option, the way libparted itself treats the
directory entries it rewrites): records bound to the layout are rewritten by
the resizer inside the same journalled transaction, or, when a record is a
recovery record whose replay is still due, the resize is refused with the old
layout untouched. `fatresize_services` gains `check_records` (before anything
is written, ahead of ScanDisk) and `relocate_records` (after libparted built
the new file system, before the journal is placed); writes made through
`fatresize_view.write_new` are held and committed with the resize journal like
libparted's own, so a power cut leaves old records with the old layout or new
records with the new one. The production services are `fs/resize_records.c`
(OWNER stores through `fs/owner_relocate.c`, the DOS base verification stamp;
refusals for a pending defragmentation redo, a layout-migration journal and a
scheduled FAT conversion) over the read-only reader `fs/fatview.c`.

Also refused now: moving the start of the active (boot) partition
(`validate`, "the start of the boot partition cannot move") and of the system
volume (`storage_resize_locked`, "the start of the system drive cannot move").
The installation's volume identity is the system partition's first LBA << 32 |
serial (Setup's `bootstrap.state`, `machine.sid`, every OWNER and ACCOUNT
record), and the resizer carries only the reserved-sector count of C:, not the
crash recorder and boot status records it holds. Windows Disk Management
likewise extends and shrinks a volume only at its end.

Tests: `tests/host/security/test_resize_owner.py` (run by `--diskresize` and the
full run's `diskresize` group), with negative controls that reproduce the
lock-out on the code without the record services.
