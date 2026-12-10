# fx-diskresize: no lockout after an unclean shutdown; Disk Management Resize/Move

Directive: `docs/directives/fx-diskresize.md` (in git history). Part A (blocker) removes the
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
  NOTICE, COPYING (GPLv3+), UPSTREAM.sha256 and PORTING.md (changes C1-C11).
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

## Amendment 2 (fx-accextend, 2026-11-21): the resize path at 10 GB -> 59/64 GB

The owner plans DISKPART `extend` on the trial machine's C: (10023 MB, 4 KiB clusters, ~930 MB in 5,576 files, 49 GB
unallocated after it): the FAT grows from 20 K to 131 K sectors per copy and libparted renumbers 16.7 M clusters. The
QEMU case is `acc-disk-extend-big` (`docs/validation/fx-accresize.md`). The path was read for limits that only show at
this size and run at full size on the host (`tests/host/fs/test_fatresize.py`: production glue + parted 3.6 under
ASan/UBSan, 64 GiB sparse disk, the case's own ~2,620-file plan on top of ~2,900 ballast files, guest memory model).

### Sources

- Microsoft FAT32 File System Specification 1.03 (fatgen103, <https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf>,
  read pp. 13-16): FAT32 is decided solely by `CountofClusters >= 65525` (3.5); the maximum valid cluster number is
  `CountofClusters + 1`; "No FAT32 volume should ever be configured containing cluster numbers available for allocation
  >= 0xFFFFFF7"; "There is no limit on the size of the FAT on volumes formatted FAT32"; Microsoft's own FORMAT table
  (`DskTableFAT32`, p. 13) picks 4 KiB clusters up to 8 GB, 8 KiB up to 16 GB, 16 KiB up to 32 GB, 32 KiB above.
- Windows 98 Resource Kit, chapter 10 (`wrkc10_1.htm`, local copy): FAT32 "supports drives of up to 2 terabytes";
  "a 2 GB drive has a 32 KB cluster size [FAT16]. The same drive under FAT32 has 4 KB clusters".
- Microsoft Learn, DISKPART `extend` (<https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/extend>,
  updated 2025-10-22): without `size` "all of the contiguous free space that is available on the disk is used", the free
  space "must also immediately follow the volume or partition with focus"; a partition "formatted with a file system
  other than NTFS" makes the command fail. CiukiOS's DISKPART deliberately goes further for FAT16/FAT32 (the libparted
  resizer); it extends by `answer.max_sectors`, the sectors up to the next partition or the disk end
  (`apps/terminal/diskpart.c` `extend`, `storage_resize.c` `free_after`).
- GNU parted 3.6 `libparted/fs/r/fat/{calc,resize,context,table,fat}.c` (vendored), read for sizes and cluster rules.
- (The Microsoft Learn page "Default cluster size for NTFS, FAT, and exFAT" answered HTTP 404 on 2026-11-21; the FORMAT
  table above is the specification's own.)

### Findings (each with file:line; D = defect fixed, L = limit that holds, N = note)

| # | Where | Finding |
| --- | --- | --- |
| D1 | `fatresize.c` `journal_place` (387) | **Journal placement was first-fit** from cluster 2 and spent one of the header's 46 runs (`fatresize.h:36`, checked by the loader `resize.inc:24`) on every free hole in front of the large free area. A volume with 950 deleted files left 484 holes below 16 MiB and the resize was refused with "not enough free space for the resize journal" although 50 GB were free. On a machine that has been used for installs and updates this is the expected state, not a corner case. Fixed: the longest runs are used, longest first; a single long-enough run ends the scan at once. Tests: `tests/host/fs/test_journal_place.c` (fails on the old function), `test_fatresize.py test_trial_machine_extend_to_the_end_of_the_disk` (fails on the old code with -28), power cuts at the commit (`...survives_power_cuts`), `test_loader_resize.py` replay over three out-of-order runs. |
| D2 | `fatresize.c` `commit_and_apply` (638) | The record table recomputed each record's journal offset by summing every earlier record: O(n^2) in the number of held extents (1.9 K here, 15 K for a volume with scattered used clusters, 10^10 steps at 120 K). A running sum now. |
| D3 | `fatresize.c` `fr_mem_alloc` (189), `storage_resize.c` `log_result` | No record of how much memory the operation holds or how long it ran. `[resize]` now carries `elapsed_ms`, `peak_kib` and `low_free_kib` (lowest free physical memory after a large allocation; `fs_free_pages` in `fs_port.h`). |
| L1 | `fs_port.h:331` `fs_contig_alloc`, `kheap_limits.h:9` | Every allocation above 2040 bytes (`KHEAP_MAX_REQUEST`) is a physically contiguous, zeroed page run from the PMM: the new FAT is one 64 MiB run, each held extent a 64 KiB run. At boot, before mounting, the PMM is unfragmented (126,816 free NORMAL pages on `qemu-t23` after the kernel started: `docs/validation/f1-70-fat-mount-budget.md`). A failure is a clean refusal (`ped_shim.c:44` "Out of memory.", state FAILED, old layout). |
| L2 | `ped_shim.c:369`, `fat/table.c:42`, `fat/fat.c:68`, `fat/context.c:94-99` | Memory at 16.74 M new / 2.56 M old clusters: new FAT 64 MiB, new cluster flags 16 MiB, old FAT 10 MiB, old flags 2.5 MiB, remap 10 MiB, ownership bitmap 0.3 MiB, 0.5 MiB buffer; plus the held sectors = the new FAT's overlap with sectors the old file system uses (~108 MiB). Measured peak **213 MiB** (host, same code), lowest free 290 MiB of 495 MiB. The old figure in this document ("about 26 MB for a 60 GiB volume with 32 KiB clusters") holds for 32 KiB clusters only; 4 KiB clusters need 8x the table. About 40 % of the free memory of a 512 MB machine is a real budget: `x_low_kib` of the QEMU case measures it in the guest. |
| L3 | `fatresize.c` `commit_and_apply` | The journal is as large as the held set (108 MiB here) and is written once and applied once: 216 MiB of device writes and two flushes. Bounded at 2^30 sectors (`fatresize.c:629`). |
| L4 | `fatresize.c:509`, `storage_resize.c:130` | The partition end is capped at LBA28 (128 GiB): a 64 GiB disk is inside; a larger disk is extended only to 128 GiB. All sector fields in the header, the runs and `struct ciuki_disk_resize` are 32-bit: fine below 2 TiB (`FatFragment` is int32: 16.7 M < 2^31; `PedSector` is 64-bit; the host run under UBSan reported nothing). |
| L5 | `fat/calc.c:80,91` | libparted keeps the cluster size ("can only reduce the cluster size", `fat_calc_resize_sizes`): C: stays at 4 KiB clusters, 16.74 M of them (< 0x0FFFFFF0, far below the specification's 0xFFFFFF7), FAT 64 MiB per copy. Microsoft's FORMAT would pick 32 KiB for this size (fatgen103 p. 13); a 4 KiB volume that large is valid (no FAT32 size limit) and what the existing 1 GiB / 9.8 GiB cases already produce. |
| N1 | `fat/calc.c:80` | `fat_min_cluster_count(FAT32)` is 0xFFF0 (65,520): a *shrink* could produce a "FAT32" volume of 65,520-65,524 clusters, which fatgen103 3.5 classifies as FAT16 (the kernel's `fatview.c` agrees with the specification). Not reachable by an extend; `storage_resize.c` already floors the mounted-volume limit at 65,525 clusters. Fixed in round 2: Amendment 3. |
| N2 | `src/boot/ciukldr/resize.inc` | The loader's replay (power cut between commit and apply) reads each journal sector with one INT 13h call, three passes (CRC, copy read, write): ~650 K BIOS calls for this journal, minutes on a laptop, with only the one message "Completing an interrupted disk resize...". Correct (host replay test over three runs) and rare. Fixed in round 2: Amendment 3. |
| N3 | `sched_watchdog.c`, `power_stage.c` | The scheduler stall watchdog only records (`[sched]` lines, a flush request); the restart watchdog applies after a reboot request. Nothing times out a long boot-time resize. The loader's `stalled=` field is the loader's own phase, over before the kernel runs. |
| N4 | `mount.c:1921` `storage_system_volume_settle` | After the resize C: is mounted behind a bounded census and settled synchronously before logon: a 64 MiB FAT is read in two copies. The record `[storage] system volume settle ... ms=` and `[storage] free_count ... elapsed_ms=` give both times (captured by the case). The F1-70 budget tests already cover 32 GiB volumes with 512-byte clusters. |

Everything else read (header encoding, `held_*` extents, replay, `validate`, `fatview.c`, `resize_records.c`,
`owner_relocate.c`, `storage_resize.c` QUERY/SCHEDULE) uses 64-bit arithmetic or fixed-size workspaces at this size.

### Results

`scripts/test/host_fs_tests.sh --diskresize` (journal placement, `test_fatresize.py` incl. the 64 GiB
extension and its power cuts, `test_loader_resize.py` 6 cases incl. a 64 GiB mount and a three-run replay,
`test_resize_owner.py`, `tests/host/test_disk_resize.py` 30 cases) passes. The extension of the trial layout: 2,560,865 ->
16,744,203 clusters in one resize, journal 221,512 sectors in one run, `fsck.fat -n` clean, all 1,670 surviving planted
files identical, 124 fragmented files still fragmented, peak 213 MiB.

## Amendment 3 (fx-accextend round 2, 2026-11-21): FAT32 shrink floor, multi-sector loader replay

Owner's lead decisions on round 1: items N1 and N2 of Amendment 2 are fixed.

### Sources

- Microsoft FAT32 File System Specification 1.03 (fatgen103, "FAT Type Determination", p. 14): the type is decided only
  by `CountofClusters`: `< 4085` FAT12, `< 65525` FAT16, otherwise FAT32. A "FAT32" volume of 65,520-65,524 clusters is
  therefore FAT16 for Windows, the kernel's `fatview.c` and `fsck.fat`.
- IBM/MS INT 13 Extensions, as listed in Ralf Brown's Interrupt List (local mirror read 2026-11-21:
  <https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-0708.htm> AH=42h and `rb-0710.htm` AH=43h):
  the disk address packet's block count is "max 007Fh for Phoenix EDD"; on error CF is set, AH holds the code and the
  count field holds the number of blocks transferred; AH=43h AL bits: write flags (`00h`, `01h` without verify; the
  loader uses AL=0, as `disk_raw` does). EDD 3.0 (T13 / Phoenix BIOS Enhanced Disk Drive Specification) adds the optional
  64-bit flat buffer address, which the loader does not use. `src/boot/mbr.asm` and `full_boot.asm` already read several
  sectors per AH=42h packet (`STAGE1_LOAD_SECTORS`); `ciukldr` itself used one sector per call everywhere.

### FAT32 shrink floor (N1)

| Where | Change |
| --- | --- |
| `third_party/parted-fatresize/.../fat/calc.c` (port note C10) | `fat_min_cluster_count(FAT32)` 0xfff0 -> 65525: `calc_sizes` returns 0, so the resizer never computes a smaller FAT32. |
| `.../fat/fat.c` (C11) | `_test_resize_size` tries the volume's own type only. Upstream also accepted a FAT16 layout for a FAT32 volume, so `fat_get_resize_constraint` reported about half of the real minimum for a volume with little data (1 GiB, 1 MB used: 65,849 sectors, 32 MiB; floor 525,394). This was a second, larger defect than the 65520 constant: the limit shown by DISKPART/Disk Management was wrong for every unmounted FAT32 volume. |
| `src/kernel/fs/fatresize.c` `fatresize_fat32_floor` | The smallest length libparted's `fat_calc_resize_sizes` accepts (same fixed-point sizing, alignment = the old cluster size, cluster size halving down to 4 KiB), found by search from the arithmetic bound. `fatresize_query` raises `min_sectors` to it, `fatresize_run` refuses below it with "a FAT32 drive cannot shrink below 65525 clusters" before any device write. |
| `src/kernel/fs/storage_resize.c` QUERY on a mounted volume | The floor was `65525 * spc + data_sector`: `data_sector` includes the old FAT (65 MB on the trial C:), so the limit shown for a mounted FAT32 volume was far above the real one. Now `fatresize_fat32_floor(spc, reserved)`. DISKPART `shrink [querymax]` and Disk Management read `answer.min_sectors` only (`apps/terminal/diskpart.c:293,325`, `apps/systools/diskmgmt_view.c:37,103,247`): no app change. |

Test: `tests/host/fs/test_fatresize.py test_fat32_shrink_never_below_65525_clusters` (4 KiB and 8 KiB clusters, mkfs.fat
volumes of 1 and 2 GiB, `fsck.fat -n` clean, files intact): `query` minimum >= floor, `floor-1` and `floor` refused (libparted adds
64 sectors of leeway above its computed minimum), the query minimum accepted with 65,533 clusters, and a shrunk volume
whose cluster size was halved (8 KiB -> 4 KiB) has its own floor. With the old `calc.c`/`fat.c`/`fatresize.c` the test fails
(`65849 not greater than or equal to 525394`).

### Loader replay (N2)

`resize_replay` reads the journal in chunks of up to `RZ_BATCH` = 62 sectors (the cluster buffer holds 62 after the header
and record sectors; Phoenix limit 7Fh; the packet stays inside the loader's 64 KiB segment) with one AH=42h packet, for the CRC
pass and for the copy, and writes the targets with one AH=43h packet. A chunk never crosses the end of a journal run
(`rz_map` returns the sectors left in the run). A refused packet resets the drive, halves the chunk and repeats it; at one
sector, and when the BIOS has no extensions (`disk_edd` = 0), the former `disk_read` path takes over, with its three tries
and `L:DISK` on a failed read; a failed write still leaves the committed header for the kernel's replay. Old-or-new: the header is
cleared after the last chunk, the chunks are applied in the record order, and a chunk interrupted by a power loss is
written whole again by the next start; the writes are the same sectors as before (and as the kernel's replay). The loader
grew by 320 bytes (679 of the 999 spare bytes are left).

Host model (`tests/host/test_loader_resize.py`, the production loader in the bounded executor; counts, not time):

| Journal data sectors | One-sector (before) | EDD packets (after) | Instructions before / after |
| --- | --- | --- | --- |
| 2,000 (journal 2,001) | 6,006 BIOS calls | 104 | 151,611 / 27,239 |
| 20,000 (journal 20,001) | 60,010 | 986 | 1,321,804 / 77,502 |

Without EDD the new code runs the same number of BIOS calls but about 2.3 times the instructions (150 vs 66 per journal
sector: the chunk bookkeeping); that is 3 M instructions for 20,000 sectors, negligible against a CHS call. Modelled time
(an assumption, not a measurement: 0.25 ms per INT 13h call plus 10 MB/s of PIO transfer): trial machine journal 119,819
sectors, 359,457 calls before and 5,902 after, about 108 s before and 20 s after; the 64 GiB journal of the QEMU case, 221,512
sectors, 664,536 calls before and 10,912 after, about 200 s before and 37 s after. The transfer time itself (184 MB and
340 MB through the loader) is what remains; the QEMU case measures it if the replay is triggered there.

Tests: `test_loader_replays_a_journal_spread_over_several_runs` (no EDD and EDD, three out-of-order runs, no packet crosses a run
end, writes identical to the kernel replay), `test_loader_replay_chunks_under_every_bios_packet_limit` (BIOS limits 127, 62,
31, 16, 5, 2, 1: refusal halves the chunk, at most five refusals, identical final disk), `..._cut_by_a_power_loss_completes_next_start`
(cut after 1, 2, 3, 10, 20, 38, 39, 40 of 41 sector writes, inside packets too: the header stays committed, the next start gives
the uncut disk), `..._int13_operations_with_and_without_extensions` (counts above, data and header), the damaged-journal case with and
without EDD (a damaged last sector of the journal is still found by the packet CRC pass).
