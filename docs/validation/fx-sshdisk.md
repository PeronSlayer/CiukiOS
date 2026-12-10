# fx-sshdisk — disk operations from the terminal and a correct free-space count

Directive `docs/directives/fx-sshdisk.md` (in git history) (owner 2026-11-21 09:25). Host evidence, 2026-11-21. Base wt/beta-img53L
(17452ad3b). No QEMU or image build in this lane: the runtime checks for the lead are at the end.

## References

| Topic | Primary source |
| --- | --- |
| DISKPART (list, select, detail, extend, shrink, create partition, delete partition, format, assign, rescan, rem, exit, `/s`) | Microsoft Learn, Windows Commands: <https://learn.microsoft.com/windows-server/administration/windows-commands/diskpart> and its subcommand pages (`list-disk`, `select-volume`, `extend`, `shrink`, `create-partition-primary`, `delete-partition`, `format`, `assign`); Windows XP "A description of the Diskpart command-line utility" (KB 300415) for the XP syntax and messages |
| CHKDSK `[volume] [/f] [/r] [/x]`, report lines, exit codes 0/1/3 | <https://learn.microsoft.com/windows-server/administration/windows-commands/chkdsk>; Windows 98 Resource Kit ch. 10 "Troubleshooting Disks and File Systems" (`wrkc10_9.htm`): "CHKDSK will not fix errors on FAT32 drives; instead, use ScanDisk" — CiukiOS's CHKDSK *is* the ScanDisk engine |
| DEFRAG XP `volume [-a] [-f] [-v]`; Windows 98 `defrag [drive: \| /all] [/F \| /U \| /Q] [/noprompt] [/concise \| /detailed]` | <https://learn.microsoft.com/windows-server/administration/windows-commands/defrag>; Windows 98 Resource Kit ch. 10 "Command-Line Switches for Disk Utilities" (`wrkc10_6.htm`) |
| ScanDisk `scandskw [drive:] [/A] [/N] [/P]`, MS-DOS `scandisk /AUTOFIX /CHECKONLY /NOSAVE /NOSUMMARY /SURFACE`, exit codes (Table 10.7: 0, 1, 0xFC, 0xFD, ...) | Windows 98 Resource Kit ch. 10 (`wrkc10_6.htm`, Table 10.7) |
| FSUTIL VOLUME DISKFREE output (`Total # of free bytes`, `Total # of bytes`, `Total # of avail free bytes`) | <https://learn.microsoft.com/windows-server/administration/windows-commands/fsutil-volume> |
| DIR footer (`N File(s) X bytes`, `N Dir(s) Y bytes free`), VOL (`Volume Serial Number is XXXX-XXXX`), LABEL | <https://learn.microsoft.com/windows-server/administration/windows-commands/dir>, `.../vol`, `.../label` |
| FAT32 FSInfo `FSI_Free_Count` 0xFFFFFFFF = unknown, must be computed; `FSI_Nxt_Free` hint | Microsoft FAT32 File System Specification (fatgen103, 2000), "FAT32 FSInfo Sector Structure" |
| Windows 98 AutoScan / ScanDisk at start | Windows 98 Resource Kit ch. 10 (`wrkc10_9.htm`, AutoScan in Msdos.sys) |

## Part B — free space 0 after the boot-time ScanDisk repair (trial machine, image dc333585, boots 41/42)

**Cause.** The scheduled boot-time ScanDisk repair (`boot_scandisk`) ran the engine with FIX; the engine's
`fsinfo_unknown()` then wrote `FSI_Free_Count = 0xFFFFFFFF`. `remount_from_disk()` mounted C: fully (`fat_mount`): its
`scan_census()` counted every free cluster exactly into `free_clusters` but never cleared `free_unknown`, and no census
was started. `fat_free_estimate()` answered 0 for "unknown without a census", so `vfs_free_space()` reported 0 bytes
while the allocator (which reads `free_clusters`) kept allocating: the 80 MB scp upload succeeded, every update
stage/apply was refused -28. `hints_write()` kept writing 0xFFFFFFFF to FSInfo for the same reason. The directive's
reading of fat.c ~4018 (`fat_scan` then `free_unknown=false` "without counting") is not a defect: `fat_scan` →
`scan_volume(false)` → `scan_census` counts the whole FAT.

**Class audit (every path to a mounted FAT volume with an unknown count).**

| Path | Before | After |
| --- | --- | --- |
| Boot-time ScanDisk repair + full remount (boot 42) | count exact in `free_clusters`, `free_unknown` kept → 0 bytes | engine writes the exact count to FSInfo; the remount's census pass marks the count known |
| Full mount over FSInfo 0xFFFFFFFF or no FSInfo (another system, older engine) | 0 bytes | exact (census pass) |
| Esc skip / lazy (deferred) mount | background census → exact at the end; bound while counting | unchanged; an aborted census now leaves a nonzero upper bound, never 0 |
| Dirty recovery (`enable_write` → `repair_volume`) | inherited the unknown flag | exact |
| `fat_scan` (deferred scan, defrag `defrag_move`, explicit check) | exact | exact (the census pass clears the flag itself) |
| FAT12/16 deferred mount, removable media | census / `census_free` | unchanged; bound is every cluster, not 0 |
| Resize (mounted QUERY) | `clusters - free_clusters` (unknown → whole volume used, or 0 used with the new bound) | `fat_free_estimate`; while unknown the limit assumes the volume full |
| Writable fixed volume still unknown after admission | no census | `storage_enable_write` starts the census (as removable media) |
| CHKDSK /F offline repair (new) | — | remount + census start, exact |

**Fix.** `src/kernel/fs/fat.c` (`scan_census` clears `free_unknown`; unknown ⇒ `free_clusters` is the every-cluster
bound; `fat_free_estimate` returns the bound, never 0), `src/kernel/fs/scandisk.c` (`fsinfo_update`: exact count
after the final census, next-free hint 0xFFFFFFFF only when the FAT changed, Windows 98 ScanDisk behaviour),
`src/kernel/fs/mount.c` (census start for a writable fixed volume), `src/kernel/fs/storage_resize.c`,
`src/kernel/fs/update.c` (`[update] space stage|apply free= known= staged= peak= credit= need= result=` klog record,
formerly a compiled-out TRACE) and `vfs_free_space_known()` (`vfs.c`/`vfs.h`, kernel-internal).

**Tests.** `tests/host/fs/test_freespace.py` (14 cases over mkfs.fat volumes, oracle = active FAT read raw, `fsck.fat
-n` after each): boot-42 sequence on FAT32 and FAT16, FSInfo unknown, no FSInfo, FAT-layer dirty recovery, lazy census
and aborted census, deferred scan FAT12/16/32, removable FAT12/16/32 small and large. Without the `scan_census` line the
first case fails (`known=0`). `tests/host/fs/test_scandisk_skip.c` now checks the production ScanDisk + remount gives
a known exact count and FSInfo equal to the ScanDisk count (failed before: `STORAGE line 102`).
`tests/host/fs/test_update_apply.c` checks the `[update] space apply` record of a refusal.
`tests/host/fs/test_mount_budget.c` asserts the new bound semantics (was: unknown ⇒ 0).

## Part A — disk commands (Terminal window and SSH console: the same `apps/terminal` interpreter)

| Command | Windows reference | CiukiOS behaviour | Test |
| --- | --- | --- | --- |
| `DISKPART` (prompt `DISKPART>`), `DISKPART < file`, `DISKPART /S file` | DISKPART | Interactive through the console's foreground input (as FTP/TELNET), redirected input, or script mode (stops at the first error unless NOERR). Changes go through `dm_execute` / `dm_execute_resize` (Disk Management's worker, same partition-editor lease and kernel sequence) | `terminal_disk_test.c` diskpart() |
| `LIST DISK / VOLUME / PARTITION` | list | Disk: status, size, unallocated, model; volume: letter, label, FS, size, status, "System", "Resize at restart"; partition: number (FDISK numbering), type, size, offset | same |
| `SELECT DISK n / VOLUME n\|letter / PARTITION n` | select | XP messages; volume selection by number or letter | same |
| `DETAIL DISK / VOLUME / PARTITION` | detail | Identity, extent, file system, free space, and the disk's resize request (STATUS: scheduled/committing extents, refused at the last start with its error) | same |
| `EXTEND [SIZE=MB]` | extend | QUERY then RESIZE to `size` more or all the free space after it (exact sectors); C: answers "scheduled for the next restart" | same (grow C: by 512 MB after D:'s move) |
| `SHRINK [DESIRED=MB] [MINIMUM=MB]`, `SHRINK QUERYMAX` | shrink | Limits from QUERY `min_sectors` | same |
| `RESIZE [START=MB \| BEFORE=MB] [SIZE=MB]` (CiukiOS) | — (Disk Management Resize/Move) | Start moves right (absolute START offset or free space BEFORE, as the GUI field), same limit rules as the GUI; system start refused; data volume applied online, a busy one scheduled | same (move D: 512 MB right) |
| `CANCEL` (CiukiOS) | — | Withdraws the scheduled request (same extent = CIUKI_RESIZE_CANCEL, as the GUI) | same |
| `CREATE PARTITION PRIMARY\|EXTENDED\|LOGICAL [SIZE=MB]` | create partition | First free region of the right level large enough (or the largest); FAT32 type as Disk Management | same |
| `DELETE PARTITION` | delete partition | Refuses system/active ("protected") and mounted volumes | same |
| `FORMAT [FS=FAT32] [LABEL=] [QUICK]` | format | `pt_format_attach` through DM_FORMAT; letter reported | same |
| `ASSIGN [LETTER=x]` | assign | Disk Management assigns letters itself (Windows 98 order): shows the letter; another letter is refused (EOPNOTSUPP) | same |
| `RESCAN`, `REM`, `HELP`, `EXIT`, `/?` | — | | same |
| `CHKDSK [d:] [/F] [/R] [/X] [/V]` | CHKDSK | Report from the ScanDisk engine (FS type, serial, KB totals in folders/files/bad/available, allocation units); without /F read-only and "Run CHKDSK with the /F option"; `/F` on a data volume not in use: offline repair now; on C: or a volume in use: "checked the next time the system restarts"; `/R` adds the surface scan; ERRORLEVEL 0/1/3 | chkdsk() + `tests/host/fs/test_scandisk_offline.py` |
| `SCANDISK` | Win98 scandskw/scandisk | Adds `/CHECKONLY /P /NOSAVE /NOSUMMARY /N /MONO /CUSTOM /?`; `/AUTOFIX` repairs data volumes now; ERRORLEVEL per Table 10.7 (0, 1, 252, 253) | compiled (ciuki-cc); the GUI/engine path is the one tested above |
| `DEFRAG d: [-a] [-f] [-v]`, `/ALL /F /U /Q /NOPROMPT /CONCISE /DETAILED` | DEFRAG XP + Win98 | MEDIA_DEFRAG_ANALYZE/STEP with the drive generation, restart on EAGAIN as the maintenance job, progress every 10 % (every pass with -v), analysis report | defrag_and_space() |
| `FSUTIL VOLUME DISKFREE d:` | fsutil volume | The three XP lines in bytes; "still being counted" when the count is a bound | same |
| `DIR` footer | dir | `N File(s) X bytes` / `N Dir(s) Y bytes free` with the catalogued thousands separator | same |
| `VOL` | vol | Second line `Volume Serial Number is XXXX-XXXX` (MEDIA_GET_LABEL now returns BS_VolID) | same |
| `/?` help and Italian | — | Every command has help; 160 new terminal strings translated in `apps/terminal/po/it.po` (`scripts/l10n.py check`: catalogs complete); sizes in bytes/KB/MB/GB, never KiB/MiB | l10n check |

Kernel change for CHKDSK /F: `storage_scandisk()` (system call 99 SCANDISK, the same call the ScanDisk window and
Check Now use) repairs a data volume with errors now when it is not in use: `storage_scandisk_offline_locked()` —
`vfs_detach_locked` (open file → EBUSY), engine with FIX, `remount_from_disk`, write admission, census start,
`vfs_attach_locked` under the same letter. In use (open file, current folder of any process, transaction, pagefile,
format, running count) or C: → check only and the boot-time repair is scheduled, as before. Test:
`tests/host/fs/test_scandisk_offline.py` (FAT16 D: with a lost chain behind the production storage layer: EBUSY with
an open file and with a current folder, C: refused, repaired, republished writable, file readable, exact free count,
`fsck.fat -n` clean, `FOUND.000\FILE0000.CHK` present).

ABI: `struct ciuki_media_label.reserved` → `serial` (same offset 28, zero on input; GET returns BS_VolID).
`tests/host/abi_layout_test.c` row renamed; `docs/developer-api.md` regenerated. No new syscall or message numbers.

## Runtime checks for the lead (trial machine, over SSH, once fx-sshcmd routes SSH to this interpreter)

1. `FSUTIL VOLUME DISKFREE C:` after a boot that ran the scheduled ScanDisk repair: non-zero; `[update] space stage
   free=... known=1` in the boot log on the next `ciuki-update stage`.
2. acc-disk-resize from the terminal: `DISKPART`, `select volume D`, `resize before=<MB>`, `select volume C`,
   `extend size=<MB>`, `detail volume` (scheduled), `exit`, `REBOOT`; after the restart `DISKPART` → `list volume`
   shows C: grown.
3. `CHKDSK D: /F` on a data drive with no open files (offline repair, letter back, Files refreshes); `CHKDSK C: /F`
   (scheduled, repaired at the next start).
4. `DEFRAG D: -a`, `DEFRAG D:`; `DIR C:\`, `VOL C:`.
