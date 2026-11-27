# Disk Defragmenter and Drive Converter (G29b)

## Disk Management (fx-diskmgmt)

Research: the owner's Windows 98 Resource Kit, `wrkc10_5.htm`,
“Using Fdisk to Partition Hard Disks” and “Formatting a Hard Disk”, describes
separate partition creation and formatting, backup warnings, primary and
extended/logical drives and rebooting after FDISK. Microsoft's
[Disk Management guidance, KB 323442](https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/disk-management-snap-in-basic-dynamic-disks)
describes the XP/Server 2003 basic-disk workflow: select unallocated space,
choose primary/logical and size, then format; administrators only; system,
boot and pagefile partitions cannot be deleted. Most changes become usable
without restarting. Microsoft's
[basic disk documentation](https://learn.microsoft.com/en-us/windows/win32/fileio/basic-and-dynamic-disks)
distinguishes an MBR extended container from its logical data partitions.
The [FAT specification](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf)
defines FAT32 by cluster count, with both FAT copies, FSInfo and backup BPB.
Its FAT Data Structure section also defines FAT[1]'s clean-shutdown and I/O-error
flags. Repository comparison: `storage_publish_locked()` calls
`fat_enable_write()`, which updates these flags and can repair the filesystem;
mount publication therefore belongs inside the selected-target write boundary.
The contemporary [Seagate guide, pp. 5–6](https://www.seagate.com/files/support/disc/iguides/external/100412920.pdf)
documents the built-in Disk Management route specifically for Windows 2000
Pro and XP. The [LaCie manual, section 4.1.2](https://www.seagate.com/lacie-content/manual/biggerdisk_extreme_en.pdf)
describes that generation's partition wizard, size, drive letter and formatting
options. These vendor procedures support the Windows 2000/XP workflow;
the Microsoft guidance above supplies the administrator and protected-volume
rules. CiukiOS follows that live basic-disk workflow on the system disk as well;
see [fx-diskmgmt2 validation](../validation/fx-diskmgmt2.md).

Repository decision: reuse `pt_*` for MBR/EBR publication and the kernel's
existing `format_write` for FAT initialization. A partition-editor lease
keeps mounted filesystems attached. Only a validated deletion may detach its
idle data target, using the existing VFS clean-unmount and notification path.
Open handles, active CWDs, pagefiles, dirty cache and active/system volumes
continue to refuse deletion; there is no forced dismount. The kernel validates every editor write
as a partition-table sector, preserves boot code, the system/active entries
and every mounted volume, and rejects overlaps and the LBA28 ceiling. Raw
system-volume data remain inaccessible through the disk node. Formatting
requires the lease and an exact, currently unmounted FAT data extent.
Leases exclude every slot alias of the physical device. New NTFS mounts
check that reservation before and after waiting for a drive-letter hold;
an already preparing mount excludes lease acquisition. This exclusion lasts
through unlocked validation, format/delete I/O, error cleanup and release.
An administrator-only typed metadata query runs the existing read-only FAT
parser on an exact partition extent to display unmounted labels. It exposes
only family/label metadata, never raw sectors or file contents. Free space
is shown as unknown when a mounted-volume space query is unavailable.
An unmounted data target, including a non-FAT partition, can be destructively
formatted FAT32 when its geometry permits; libdisk then publishes its FAT32 partition type with the existing
revalidated one-sector commit, without releasing its lease between formatting
and type publication. Competing rescans and mounts remain excluded throughout.
Deleting or changing the type of an unmounted NTFS extent discards its retained
record and invalidates its cached sectors before releasing that lease, including
an attempted table write that reports an error after possibly becoming durable.
If the old table survived, rediscovery may recreate the record; an ambiguous
write must never allow a deleted extent to remount through stale identity.
FAT identities follow the same rule. After a table write reports failure, an
unmounted record survives only if its extent, FAT type and ordinal still match
the proposed table. A deleted record or shifted ordinal is invalidated before
lease release, since either the old or new table may have persisted. Mounted
records keep their filesystem but lose an ambiguous ordinal; a later FORMAT
must never resolve a retained letter to a different partition.
Full format reads the surface, as the existing Windows 98-style formatter
does; it is not a secure erase. Existing data on an explicitly formatted or
deleted target are destructive by design; unrelated partitions are preserved.

The selected-extent rescan supports the mounted system disk without
restarting. Boot and live attachment share the existing partition scanner
and mount path. Rescans assign the first unoccupied letter, including
reserved optical/floppy letters. Failed publication restores any retained
unmounted identity so its letter remains usable by Terminal FORMAT. Disk
Management and Terminal FORMAT pass the selected disk/start/count to the kernel
rescan. Only that exact extent may enter writable mount publication, which can
write FAT dirty flags or repairs. Other unmounted volumes retain their identities
and sectors untouched. The rescan returns the selected target's letter directly;
it never publishes every partition merely to find that letter. This enforces
the amendment's unrelated-data guarantee through the complete format workflow,
including the existing mount writer, rather than just through FAT initialization.
Formatting, partition-type publication and attachment share one editor
lease. A private record of the exact empty volume just initialized by the
kernel proves its integrity, so it is writable when Format completes. Release,
a new format or an attempted table-sector write inside that extent discards
the record. A later independent rescan always uses the normal integrity gate.
The existing media observer's per-letter generation also reports fixed-volume
mount epochs, with no removable bit or type. An open Files/Computer view
refreshes on arrival/removal and returns to Computer if its fixed drive was
deleted. The desktop's existing observer receives the namespace event.
Data-volume FAT32 formatting uses Microsoft's inclusive sector-count
cluster-size table (4/8/16/32 KiB through 8/16/32/above 32 GiB). Large fixed
volumes publish bounded read-only mounts with FSInfo hints intact; the storage
worker proves mirror integrity and counts unknown free space before enabling
writes. Dirty ownership checks and recovery resume in bounded worker turns,
including the final turn, with the volume kept read-only. Cold FAT windows
use contiguous cache-aware reads per copy; final activation performs bounded
flag-sector work. Multi-volume deletion reserves and checks the complete
removed set, including native/Win32 directory pins on FAT and NTFS, before
detaching any drive. Background recovery requires the live mount's explicit
write request on unchanged, unleased media and does no I/O during Setup.
Repair refreshes every frontend's cached metadata before cluster reclamation.
Chain traversal batches links from one bounded FAT window before yielding;
deferred C: completion also starts the boot log and pagefile once. See
[`fx-diskmgmt2` evidence](../validation/fx-diskmgmt2.md).
No resize, GPT, dynamic disks or new disk writer is introduced.

The lead's failure-atomicity amendment in `docs/directives/fx-diskmgmt.md`
defines publication as follows. Every unrelated partition's data is never
written. After any failed command or power cut, the reachable MBR/EBR table
is either the complete old table or the complete new table. New child EBRs
are flushed before the one changed existing parent sector is written last;
that atomic sector is the commit point. Unlinked sectors in unallocated space
are not part of the reachable table. A failed flush/readback may follow a
durable commit, so an error does not promise rollback. This assumes atomic
512-byte sectors and truthful completed flushes, as the existing storage
contract does; torn sectors and devices lying about durability are outside
that guarantee.

The confirmed target region may contain partial content after interruption.
The existing formatter invalidates and flushes its primary boot sector before
changing FAT metadata, flushes complete metadata, then publishes the primary
boot sector last. Thus an interrupted destructive format retains the untouched
old filesystem, an invalid boot sector, or the fully initialized new filesystem
if its final publication became durable before an error. It never exposes
half-initialized FAT metadata through a valid primary boot sector. Partition
type publication uses the same one-sector table commit while the lease is
still held. These are CiukiOS's amended guarantees, not a claim that the
Microsoft workflow documents specify a crash-recovery protocol. Host tests
require exact old/new reachable tables at every write/flush boundary and
preserve populated unrelated primary/logical files and the system partition.

## G29D implementation contract (2026-10-24)

Research: the read-only Resource Kit `wrkc10_3.htm`, “Disk
Defragmenter”, describes recording application startup accesses and placing
program data in access order. `wrkc10_2.htm`, “Checks Made by FAT32 Drive
Converter Wizard” and the CVT switches, requires offline conversion or an
exclusive level-zero lock, checking and backup/compatibility warnings.
Microsoft's [Windows 98 SE General.txt, Q234856](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/234/856.HTM)
also ties launch optimisation to FAT32. The FAT specification linked below
defines the logical chain: physical placement may follow observed read order
while FAT links must continue to return the original logical file bytes.

Use a bounded, checksummed, volume-serial-bound private startup log. Record
actual executable/PE library snapshot reads, their first distinct logical
clusters, and use counts; do not infer an access trace from filenames.
The optional placement pass visits recorded files by use count and recent
observation, placing observed clusters first and preserving logical FAT
order. Unrecorded files retain ordinary defragmentation. Validate each log
identity against its directory entry before using it; corrupt/stale logs
are hints to discard, never disk addresses to trust. Logging failure must
not fail application launch. A full-file free extent remains necessary.

Boot-volume conversion must be requested durably while FAT16 is still
usable and run before publishing C: on the next boot. The native MBR's
loader lives outside the partition. Its FAT reader must accept both FAT16
and converted FAT32 geometries. During a committed converter transaction,
the loader must read the checksummed redo images as a read-only overlay;
only the kernel performs durable replay. Never enable this request for an
unrecognised loader. Invalid requests/journals fail closed without a panic.
A pre-commit refusal clears the validated request and continues with intact
FAT16; a committed locator remains mandatory recovery state. Conversion
does not create a foreign DOS/Windows boot sector.

## References and required behaviour

The fx-bc Round 3 implementation extends the native boot-loader qualifier to
partition starts at LBA49 or later, within FAT16's 2 GiB source ceiling. An
`LP` MBR stores the canonical 48-sector, entry-offset-16 loader's LBA at
offset 432; zero in an older MBR retains LBA1. Protected `/System/Boot`
templates permit foreign-loader replacement only after ownership proof,
CRC/capability validation and finding 48 zero pre-partition sectors. Stage,
flush and verify the loader before publishing MBR code; preserve disk ID and
the complete partition table. An interrupted matching staged loader is
reusable. No existing nonzero boot-stage sector is overwritten.

Microsoft's [FAT specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
sections “FAT Type Determination”, “FAT Data Structure”, “FAT Directory
Structure”, “FAT Volume Initialization”, and “FAT32 FSInfo Sector”, defines
cluster numbering, packed FAT12 entries, the FAT32 upper nibble, the
65,525-cluster boundary, both FATs, and the cluster-size table (page 20).
FAT32 uses 1 sector/cluster through 532,480 sectors, then 8 through
16,777,216 sectors. The table is a policy; cluster count still determines
the filesystem type. A geometry below the FAT32 boundary must be refused.

The owner's read-only Windows 98 Resource Kit, chapter 10,
`build/rskt/wrkc10_5.htm`, sections “Converting an Existing FAT16 Drive to a
FAT32 Drive”, “Defragmenting Disks”, and “Performance with Other Programs”,
requires one explicit drive, backup/compatibility warnings, error checking,
Start/Pause/Stop, summary/details and restart after competing writes.
Its application-start optimisation uses Task Monitor's actual startup I/O
profiles and usage counts. Merely sorting EXE names is not that feature.
There is no FAT32-to-FAT16 converter. Older DOS/Windows boot environments
and dual-boot installations may lose access after conversion.

## Defragmentation publication

Round 3 directory relocation clones a complete subtree, translates its
directory links and dot entries, flushes it, and publishes the selected
parent entry before reclaiming old directory chains. The FAT root remains
pinned. For a regular file without useful larger free runs, one-cluster
low-hole compaction uses a checksummed hidden `CIUKIDF.LOG` FAT-sector redo.
Mount validates it and exposes a read-only FAT overlay without writing;
only after the ordinary ownership proof does write enable replay it and
clear the durable redo header. Reclamation then follows the existing rules.
The maintenance reservation refuses open descriptions, retained chains,
working directories and the active pagefile before moving any chain.

Native descriptors and DOS descriptions also collect the first 16 distinct
clusters actually read during their first 30 seconds. A write invalidates
the hint. Final close queues it through the existing identity-checked,
bounded startup-log worker; the ELF and PE loader profiles remain. Hints are
advisory and stale identities are discarded. Guest launch-time speed is a
measurement for the lead, separate from verified placement/read ordering.

Move an entire regular file to a free contiguous run. Do not modify its old
chain in place. Copy data and flush before allocating the replacement chain
in both FATs, flush that chain before publishing its first cluster in the
existing directory entry, flush the directory before reclaiming the old
chain. This follows the directive's copy / flush / FAT / flush / directory
order. A crash before directory publication leaves the original owned
chain; a crash afterwards leaves the complete replacement. The ordinary FAT
ownership check can reclaim the unowned chain and reconcile its partial
mirror writes. The operation never moves directories, including FAT32's
root; doing so also requires publishing dot/dot-dot and descendant identity
changes. Packed FAT12 writes preserve adjacent entries.

Analysis walks the actual directory tree and FAT, counts nonempty regular
files and files with nonconsecutive links, and reports the integer percentage
of fragmented files. The map aggregates free, allocated, fragmented,
directory and bad-cluster bits over bounded drive ranges. It is a summary,
not a false claim that one square is always one cluster.

A maintenance step reserves the selected VFS volume and refuses active file,
identity, pagefile and working-directory dependencies before moving data.
No open file can retain a stale first cluster. A mutation sequence carried
between steps detects other writers; the UI reports “Drive contents
changed... restarting” and repeats analysis. Pause/Stop occur between files;
no partially published move is cancelled by a UI action.

G29D enables the application-start setting. The bounded log records actual
image snapshot read clusters and per-image use counts; unrecorded files
retain the ordinary defragmentation path.

## Converter transaction

Conversion keeps file data sectors in place where possible and splits old
clusters according to Microsoft's FAT32 cluster-size table. Allocated old
clusters displaced by the larger FATs are copied into old free space. The
fixed root becomes a real cluster chain, every short directory entry and
`..` reference is translated, and both FAT32 copies, FSInfo and backup boot
records are generated. File slack beyond the last new cluster is released.

Before publishing any changed metadata, write a complete redo journal into
an old free contiguous extent and flush it. Each record contains a bounded
sector target, sequence and CRC; the journal excludes every target sector.
A checksummed locator in the old boot sector is then flushed, with an
invalid sector-size field to prevent ordinary/foreign FAT mounting. From that point
normal mounting is prohibited until idempotent replay finishes. Replay checks
all records before writing any, writes and flushes all metadata including the
partition type, and publishes the primary FAT32 boot sector last. The final
boot sector removes the locator. A restart before locator publication sees
the intact FAT16 filesystem; a restart afterwards replays the same journal.
Journal space becomes ordinary free space only after final publication.
Recovery must precede FAT parsing and automatic write activation. Primary
and extended/logical partition table entries are supported; all other table
bytes are checked against the live MBR/EBR before replay can change its type.

This assumes atomic 512-byte sector writes and truthful flush completion,
the same device contract as existing FAT publication. Torn-sector recovery
and devices that acknowledge flush without durability are outside that
contract. Refuse insufficient journal space, malformed/dirty ownership,
removable media and unsupported cluster geometry. The live boot volume uses
the deferred G29D path and is never converted during the requesting session.


## Verification and current limits

`nice -n 19 bash scripts/test/host_fs_tests.sh --defrag` checks real
FAT12/16/32 media images and nested files, every move write/flush under four
persistence modes, packed FAT12 entries across sector boundaries, read-only
refusal, insufficient contiguous space, sequence revalidation and independent
ownership/fsck checks. `--convert` checks every sector-write/flush boundary,
additional volatile-cache stage cuts, corrupt-journal refusal before any
write, MBR/EBR types, cluster table cutovers, file bytes/long names/empty
files/dot-dot links, FAT slack trimming, FSInfo and backup records. It also
runs `--maintenance-mount` for the production storage gates and exclusive
read-only/read-write remount. These tests use only image files under
`build/host`, never device files.

The Files controller scenario exercises worker-only calls, analysis,
Settings, Show Details/legend, Start/Pause/Resume/Stop, competing-write
restart, busy errors, conversion warnings/cancel/completion and removable/
system refusals. Fx-15 row 37 appends those states to the existing model.

fx-bc adds packing of contiguous files into lower free runs and COW moves
into up to 64 free runs when no single run holds the file, provided the new
plan strictly reduces its run count. The whole-file COW plan needs temporary
space for that file; Round 3 additionally supplies single-cluster compaction
and subtree directory relocation as specified above. An unscanned/fast-mounted volume always gets an ownership proof before
source-chain reclamation, even when the optional early check is off. The error check
uses the existing checker and refuses corruption rather than inventing a
successful repair. Settings can apply to the current invocation or persist per user. The
Start/System Tools launcher and unattended Maintenance Wizard adapter are
implemented; see [pwst validation](../validation/fx-bc-pwst.md). G29D adds bounded persistent startup image profiles and their
placement, plus deferred boot conversion under the recognised native MBR
and recovery-aware loader. The existing FAT32 system image needs no
conversion; FAT32 input is refused as already converted. It requires a free contiguous
journal extent plus destination space for the root and displaced clusters.
Failure leaves the volume detached; reboot resumes a committed locator.
Round 3's geometry, foreign-loader and compatibility-catalogue tests extend
ST-12; ST-10's directory, compaction and native/DOS data profiling are also
host-qualified. Guest and physical qualification remain with the lead.


## G29D bounds and qualification

`CIUKIST.LOG` in the volume root is a private hidden/system, serial-bound,
CRC32-checked hint file, at most 24 images and 16 distinct observed logical
clusters per image. Each successful FAT-backed native/PE image snapshot
records its actual storage reads; this includes PE library image snapshots.
Use counts saturate and the bounded eviction clock ages at overflow.
The log's open-file/identity sharing is checked before writing it under the
volume reservation. A log write failure never fails a launch. This does
not collect arbitrary post-start data reads, DOS VM startup reads or a
Windows-compatible Applog file format. Placement is ordered by image use
count/recency, not by an application/dependency graph. No launch-time
improvement percentage is claimed without hardware measurements.

Boot requests preserve FAT16 and open file handles until restart. The
request is bound to serial, partition size and start, checksummed and
flushed. On the next storage start, conversion runs before the C: VFS
attachment and before raw boot-status/log binding. The loader validates all
redo headers, payload CRCs, target bounds, partition-table preservation and
the final boot record before enabling its read-only virtual FAT32 view.
It never writes a BIOS sector during recovery. The kernel rechecks and
replays the journal with its usual flush barriers.

The supported boot layout is the native first active primary partition at
LBA 2048, the 48-sector CRC-checked loader at LBA 1, source clusters of at
most 32 KiB and at most 8192 redo records. The native MBR carries `CKD1`
at byte 436; the compatible loader carries `G29DCVT1` at byte 24536.
Older/foreign stages, larger clusters and bigger journals are refused.
This extends one universal loader; it adds no per-machine image/build.
Installing this loader on an existing foreign FAT16 system is a separate
installation operation; the converter does not silently replace foreign
boot code. Backup and older-DOS/dual-boot warnings remain mandatory.

Focused verification commands: `nice -n 19 bash scripts/test/host_fs_tests.sh
--startup`, `--startup-image`, `--boot-convert`, `--maintenance-mount`, `--defrag`, `--convert`.
`--startup-image` exercises the actual native image snapshot hook and open-log
sharing (including the FAT32 root-cluster/zero alias). The startup suite checks persisted use order, logical bytes versus physical
permutation, corrupt/stale hints and every write/flush boundary under four
persistence modes on FAT12/16/32. Boot tests execute assembled loader
instructions with raw disk reads supplied from a production converter
fixture: native FAT16, committed redo, partial replay, corrupt-record
refusal, kernel replay and FAT32 file seeking. The assembled IEEE CRC is
checked at each used input length; bulk journal scans substitute the same
host CRC polynomial to bound interpreter time. These are host evidence;
firmware/physical boot qualification remains the lead's responsibility.

The loader reserves `[0x20000,0x38000)` (96 KiB) until kernel handoff: a
32 KiB cluster buffer covers Windows FAT16 cluster sizes, and a separate
GS segment holds the bounded journal index. The boot-info loader extent
includes both. No physical-memory or cache admission limit is changed.

## Integration correction: startup logging and short holds (2026-10-24)

The standalone host filesystem suite reproduced the exec-image hold exactly:
20 device commands at 106 ms each, or 2,120 ms, tagged `metadata/vfs`.
The G29D hook used direct `fat_lookup`/`fat_startup_record` under one volume
reservation after the executable snapshot. This was independent of fx-23's
publication gate and of host scheduling load.

Research: Linux's [iomap design, IOMAP_NOWAIT](https://www.kernel.org/doc/html/latest/filesystems/iomap/design.html)
describes avoiding synchronous metadata I/O for a nonblocking best-effort path;
its [readahead documentation](https://www.kernel.org/doc/html/v6.12/core-api/mm-api.html#readahead)
allows advisory prefetch to fail without failing the demand read. These are
supporting examples, not Windows compatibility claims. The Windows 98
application-access recording requirement and the CiukiOS f1-93 short-hold
contract both still apply.

The hook now opens the private log with an ordinary exclusive read/write VFS
handle. Lookup, create, write, truncate and commit use the existing bounded
FAT transactions; log reads use the open-file reader path. Namespace and
volume reservations are released across device commands. A pure serialization
helper retains the same format, CRC, volume serial, record validation, bounded
use/recency update and observed cluster order. A failed allocation, sharing
check or log I/O remains advisory and never fails the image snapshot.
The exclusive handle also protects the complete update against a log open
while a transaction has temporarily released its volume guard.

Host verification on the integrated tree: the same f1-93 exec-image row
still issues 39 modeled commands but releases the reservation 28 times,
with `logical_hold_max_ms=0`, `vfs_hold_records=0` and `cold_fallbacks=0`.
The startup-image harness also passes persistent logging, native open-log
sharing, launch success and descriptor/identity cleanup. The standalone
filesystem run and its complete results are recorded in
`build/codex/fixd-fs-final.log`.

## Start logging leaves the launch path (2026-10-24)

QEMU runs of image 56e58374: each native program start still wrote and
committed `CIUKIST.LOG` inside exec (`fdtable.c` `image_fat`), so while C:
publication was stuck after a DOS Box close every Run launch waited there.
Research: the Resource Kit, “Disk Management” (`wrkc10_5.htm`), describes
the source of Disk Defragmenter's start order as a separate process: “To
record the disk access patterns of programs during their startup, Windows 98
uses a process called Task Monitor”, which writes its logs to
`\Windows\Applog` and counts program uses. Logging is the monitor's work,
not the launched program's.

- Exec only appends the start (identity, actual read order, the volume's
  attachment generation) to a bounded in-memory queue in the VFS
  (`VFS_STARTUP_QUEUE`, 16 starts, `identity_lock`); it performs no I/O and
  keeps its locks. A full queue drops the oldest start (`startup_dropped`).
- The `startup-log` kernel task (normal priority, created with the storage
  writer) wakes on a queued start, lets a burst settle for up to one second
  (at once when the queue is 3/4 full, `VFS_STARTUP_URGENT`, so a boot burst
  does not drop its first starts) and calls `vfs_startup_flush`: per volume
  one exclusive open of the log, the existing serialization
  (`fat_startup_prepare`) for each start, one write and one commit; no
  reservation spans device I/O. A start whose volume was detached or
  remounted, a refused hint or a log held open by a reader is dropped
  (`startup_failed`): the log stays advisory and never fails a launch.
  Without memory for the flush the whole queue is dropped once and counted,
  so nothing is retried; the task logs an error when it first appears.
- The Disk Defragmenter's analysis for “rearrange program files” flushes the
  queue first, and Shut Down flushes it after the `shutdown requested`
  marker and before the boot log. Neither waits for a flush in progress: that
  flush holds the log open and may be stalled in a C: commit, so both refuse
  with EBUSY at once (Shut Down before any change, as for the boot log; the
  desktop retries it every 250 ms for up to 5 s). The Files defragmenter
  reports an analysis EBUSY as an error and does not retry it. The
  defragmenter keeps reading the same log format.

Host evidence (`--startup-image`): a launch leaves the device write and flush
counters and the volume's mutation sequence unchanged and creates no log;
the log appears with the next flush (use clock +1); a flush while a native
reader holds the log is refused and counted; 19 starts in a burst keep the
newest 16, written by one flush; a flush without memory empties the queue
once; 12 queued starts end the settle delay at once. `--maintenance-mount`:
with a start-log flush stalled in progress, `storage_startup_log_shutdown`
(Shut Down's step), the defragmenter's analysis and a no-wait flush return
EBUSY within 1 s, and succeed once it finished. On 56e58374 the launch check
fails (the start was written inside exec); on the first version of this
change (a64d5839) the stalled-flush case blocks the analysis until the
test's alarm.

## Start log after the launch burst (fx-launch, 2026-10-25)

T23 trial of main 60d029c9: during the CDPLAYER.EXE start, whose EXE and six
DLL snapshots were queued over about ten seconds, the one-second settle let
the `startup-log` task flush four times inside the launch; the flusher and
the program waited on each other's C: holds (`[sched] inherit
from=startup-log#16 to=CDPLAYER.EXE#103 ... reason=drive` and the reverse).
The Resource Kit (`wrkc10_5.htm`) describes Task Monitor as a separate
recorder; it gives no write cadence.

The task now flushes once no start has been queued for 10 s
(`STARTUP_LOG_QUIET_MS`), at the latest 60 s after it woke
(`STARTUP_LOG_MAX_MS`); `vfs_startup_settle(quiet, max)` measures the quiet
period from the newest queued start. A queue 3/4 full is still written at
once, and Shut Down and the defragmenter's analysis still flush the queue
themselves, so the bounded queue and the advisory semantics are unchanged.
Host evidence (`--startup-image`): the quiet period runs from the newest
start (a start 150 ms old ends a 200 ms quiet period within 150 ms), the
maximum bounds a longer one (80 ms), and 12 queued starts end the wait at
once. Record: `docs/validation/fx-launch-latency-2026-10-25.md`.

## Start log written lazily, without a volume commit (fx-brightset, 2026-11-19)

T23 trial a0e05877, a log off and log on followed by Stand by: while the new
session started its programs the `startup-log` task flushed `CIUKIST.LOG`
every 0.5-2 s (the 3/4-full queue, `VFS_STARTUP_URGENT`, is reached
repeatedly by the session's EXE and DLL images), and each flush took
267-1035 ms (`[storage] barrier task=startup-log#16 ... bytes=3584`). The
flush ended with `vfs_commit`, which is `FAT_TX_COMMIT`: a durable commit of
the whole volume (every writer's dirty blocks, the ordered drain and the
device FLUSH CACHE commands) with write admission frozen. The stalls
coincide with those barriers: registry
`slow-request op=16` (RB_WIN32) of 302, 807, 974 and 1955 ms whose
`account_ms` (194-1944 ms) overlapped those barriers, a 4818 ms w32srv
Service call reading the Run keys for the session's startup snapshot, and
the Shut Down dialog opening at 28 fps with 172 ms input lag.

The log is advisory and self-validating (magic, volume serial and CRC32:
`startup_validate` reads a torn or stale log as empty), and Windows 98's
Task Monitor equivalent, the `Applog` records (Resource Kit chapter 10,
`wrkc10_5.htm`), is a background recorder whose loss costs only placement
hints. `startup_write` therefore no longer commits: the data reach the disk
with the lazy writer and at the latest with the shutdown flush
(`storage_startup_log_shutdown`, then the volume's clean dismount). A
session start costs no durable barrier for this log any more.

Host evidence: `--startup-image` now requires that a flush issues no device
FLUSH (`disk[0].flushes` unchanged) while the log is updated (use clock +1);
`--maintenance-mount` and `--shutdown-layout` (the log present after Shut
Down) pass unchanged.

Not changed here (recorded for the lead): netshare's share-file close and
its configuration saves still `fsync` (`apps/netshare/server.c`,
`config.c`), each a durable volume commit; the registry re-reads
`/System/Security/machine.sid` and makes two ACCOUNTS lookups on every
non-SYSTEM request (`apps/registry/accounts.c`), so any long C: commit
still lengthens registry calls.

## Share closes, sharing settings and registry identity without volume commits (fx-sessionr2, 2026-11-20)

The two items left open above are closed.

- **netshare.** An SMB close (`SMB_COM_CLOSE`, the print-file close,
  tree disconnect and connection teardown) no longer calls `fsync`; only an
  explicit `SMB_COM_FLUSH` does. Windows 98 serves shares through VCACHE's
  write-behind cache, which is on unless "Disable write-behind caching for
  all drives" is chosen (Resource Kit ch. 10, `wrkc10_9.htm`; the lazy
  writer, ch. 26, `wrkc26_4.htm`). Samba's defaults make the same split
  ([smb.conf(5)](https://www.samba.org/samba/docs/current/man-html/smb.conf.5.html):
  `sync always = no`, writes are not followed by `fsync()`; `strict sync =
  yes`, client flush requests are honoured). The sharing record
  (`config.c ns_save`) and the password list (`secrets.c ns_secrets`) are
  still written to a temporary file and renamed, without `fsync`: the
  storage writer publishes a new file's data before its directory entry and
  orders the rename (`vfs-storage-contract.md`, "Publication groups"; C2 in
  `win98-class-resource-management.md`), so a crash leaves the old or the
  new record, never a torn one, and a record whose password list did not
  reach the disk is refused (EACCES): a protected share is then not served,
  never served unprotected. `ns_durable` is removed. Host evidence:
  `tests/host/net/netshare_test.c` counts `fsync` calls (none for a save or
  a close, one for `SMB_COM_FLUSH`).
- **Registry.** `apps/registry/accounts.c` verifies
  `/System/Security/machine.sid` once and keeps it for the life of the
  service (it is written once by the OWNER store's first boot; a failed read
  is not kept). The profile reply (ACCOUNTS op 8) depends only on the uid and
  the account generation and is kept per (uid, generation). Op 1 (enabled,
  groups, generation) still runs on every non-SYSTEM request, so disabling an
  account or changing its groups applies at the next call. A request now
  makes one ACCOUNTS round trip instead of two (first-logon startup scan:
  102 -> 52 lookups) and no file read. Host evidence:
  `tests/host/security/registry_accounts_cache_test.c` and
  `runtime_protocol_test.c` (`machine_reads=1 profile_calls=1`).

Not changed: op 1 per request remains a synchronous round trip (a cache of
it would delay an account disable; decision recorded in the fx-sessionr2
report), and a long FAT commit still freezes write admission for all
writers.
