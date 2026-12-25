# FAT metadata write-behind (fx-vcache)

Design accepted by the lead for round 2, 2026-11-27. Author: Codex.
The final section of [fx-vcache](../directives/fx-vcache.md) approves all five choices.

Authority: [fx-vcache](../directives/fx-vcache.md), rounds 1 and 2. This amends
the [storage contract](vfs-storage-contract.md), including
its FAT driver/publication rules, and [resource management C1/C2/C4](win98-class-resource-management.md#target-storage-and-cache-contract).
It replaces ordinary-operation durability with cache acceptance for FAT
metadata as well as file data. Explicit durability, recovery formats and
security transaction commits retain their meaning. The final section records
the implementation of the accepted design.

## Evidence and source limits

The Resource Kit was read in the owner's read-only extraction at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`. No licensed text or media is
copied into the repository. These are the sections used:

| ID | Primary source | Established behavior and consequence |
| --- | --- | --- |
| RK10a | Windows 98 Resource Kit, chapter 10, `wrkc10_6.htm`, “VCACHE and CDFS Supplemental Cache” | VFAT and VCACHE cache disk reads and writes; cache memory grows and shrinks with available memory. CDFS has a separate cache. Use the shared cache, with pressure feedback. |
| RK10b | Chapter 10, `wrkc10_7.htm`, “File System Management”, table 10.8 and following VFAT paragraph | VFAT accepts writes into cache and writes them to disk later. Returning success from an ordinary mutation need not imply stable storage. |
| RK10c | Chapter 10, `wrkc10_9.htm`, “Troubleshooting Disks and File Systems”, table 10.10 | Disabling write-behind leaves read caching and makes successful saves reach disk; disabling synchronous commits is a separate reliability-reducing setting. |
| RK28 | Chapter 28, `wrkc28_5.htm`, “Installable File Systems” / “VFAT File System” | The cache pool adapts to application/network demand and shares memory with the memory manager; cache mapping avoids duplicate copies. A fixed allocation of all spare RAM is not the model. |
| RK26 | Chapter 26, `wrkc26_4.htm`, “Optimizing File System Performance” | Names `BufferIdleTimeout`, `BufferAgeTimeout`, `VolumeIdleTimeout`; mobile profiles flush more frequently. Also describes optional removable-disk write-behind and the normal synchronous Commit File API. No numeric timeout defaults are supplied here. |

Online primary sources checked before drafting this proposal (retired KB
articles below are Microsoft's text preserved by third-party archives):

| ID | Source | Use and limit |
| --- | --- | --- |
| MS1 | [Microsoft KB247485, File System troubleshooting settings](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM) | Applies to 98/98 SE/ME: synchronous commits are the default; global write-behind can be disabled. |
| MS2 | [Microsoft KB165503, troubleshooting options](https://jeffpar.github.io/kbarchive/kb/165/Q165503/) | Documents `DriveWriteBehind=0` and the registry path for Windows 95. The spelling corroborates the setting; this article alone does not establish 98 defaults. |
| MS3 | [Microsoft, FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers) and [flushing buffered I/O](https://learn.microsoft.com/en-us/windows/win32/fileio/flushing-system-buffered-i-o-data-to-disk) | Explicit file flush writes pending information; ordinary close is distinct. Modern API documentation corroborates the interface, not historical VFAT scheduling. |
| MS4 | [Microsoft, File Caching](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching) | Data and metadata caching, explicit flush and write-through. Its one-second/one-eighth lazy-writer description is not evidence for Windows 98 VCACHE timers. |
| MS5 | [Microsoft KB273017, ScanDisk after apparently correct shutdown](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/273017) | 98 SE/ME could lose data remaining in IDE device caches after the OS cache was drained. Keep qualified hardware flushes; a delay alone is not a durability proof. |
| MS6 | [Microsoft KB253912, large-RAM Vcache failures](https://www.betaarchive.com/wiki/index.php?title=Microsoft_KB_Archive/253912) and [KB108079, cache bounds](https://jeffpar.github.io/kbarchive/kb/108/Q108079/) | 98's maximum depends on boot RAM and consumes system-arena addresses. `MaxFileCache` can bound it; Min/MaxFileCache units are KiB (108079 addresses WfW/95). The 512 MiB workaround is not a cache-size recommendation for CiukiOS. |
| MS7 | [Microsoft FAT specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf), FAT[1], FSInfo, directory/LFN structures | Defines clean/error bits, ownership and advisory hints. Supplies no lazy-writer schedule or crash transaction protocol. |
| MS8 | [Microsoft MS-DOS 4.0 Programmer's Reference, Function 68h](https://www.pcjs.org/documents/books/mspl13/msdos/dosref40/) | Commit updates the disk image without closing the handle. The directive and existing DF5 contract also require 6C00h auto-commit. |
| MS9 | [Microsoft, FSCTL_LOCK_VOLUME](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ni-winioctl-fsctl_lock_volume) and [PBT_APMSUSPEND](https://learn.microsoft.com/en-us/windows/win32/power/pbt-apmsuspend) | Corroborate flushing before exclusive access and saving before suspend. Their modern NT implementation/timing is not transplanted into the 98 model. |

The cited Kit sections do **not** establish a universal numeric VCACHE lazy
delay, a periodic full-flush interval, a dirty percentage, exact FAT write
ordering, or the installed default of the removable option. This design
adopts the documented behavior and labels its scheduling/ordering choices
as CiukiOS policy. It does not claim to reproduce undocumented 98 constants.

## Round 1 implementation baseline and gap

* `fat.c:publication_stage`, `writesec`, `barrier` and
  `transaction_durable` connect metadata steps to stable cache barriers.
  `write_range` temporarily enables `write_behind` for ordinary physical
  initialized data; it is not a mount-wide metadata policy.
* `fat_transaction` retires operations with a durability request except
  WRITE/EXTEND and explicitly buffered log writes. Create, rename, remove,
  truncate, time/attribute and label changes consequently drain small work.
* `cache.c:ordered_accept`, `stage_ready`, `barrier` already distinguish
  acceptance from durability. DATA can be written early; CHAIN and DIRECTORY
  are held for a finite checkpoint. Only three stages exist. Mapping DELETE,
  RECLAIM and RENAME indiscriminately to DIRECTORY cannot safely generalize it.
* `cache_dirty_age()` uses 1000 ms for desktop, 500 ms for mobile and 2000 ms
  for server. Ordered FAT batches currently use a separate fixed 1000 ms
  age and 1 MiB initialized-data threshold. These are CiukiOS choices.
* `vfs_commit`/`vfs_flush_drive` request FAT_TX_COMMIT. Native close is not
  fsync. The DOS unified IFS additionally commits dirty closes; its O_SYNC
  writes explicitly commit. Audit these callers rather than treating a
  source-level call to `barrier` as proof that durability was requested by
  the application.
* `owner_store.c:owner_persist` flushes a snapshot before its commit marker;
  `owner_vfs.c` supplies real VFS commits and drive barriers. Accounts and
  resize have separate durable protocols, not incidental FAT stage fences.

[fx-instwin32](../validation/fx-instwin32.md) records 22,424 barriers taking
215 s of the Wise copy phase. That is prior integration evidence, not a new
measurement in this worktree. The existing 631-file Wise-pattern host test
passes unchanged; round 2 must add actual barrier/transport measurements.

## Completion and explicit flush contract

One mounted-volume view remains authoritative for native, Win32 and DOS
clients, including their reads, enumeration, free-space accounting, open
nodes, mapped aliases and pending rename/delete identities. Cache ownership
outlives handle close and transaction retirement. No private metadata cache
or persistent journal is introduced for ordinary files.

| Operation | Required successful completion |
| --- | --- |
| Ordinary create/mkdir, data write/append, truncate, delete/rmdir, rename/replace, attributes/times, volume label | All accepted changes and dependency state are owned by the cache; live readers see the completed operation. No per-operation stable-media checkpoint. Validation, sharing, permissions and ENOSPC still precede visible success. |
| Ordinary native/Win32 close | Publish final metadata and release the handle. Do not force a volume sync merely because a handle closes. Report known errors; retain delayed errors after the handle disappears. |
| Ordinary DOS close on a shared physical FAT volume | Publish SFT times/size and retire references without an unconditional VFS commit. Preserve DOS errors and critical-error retry state. Existing explicit provider seal/commit requirements for a private logical DOS disk are separate and remain durable. Amended by fx-dosclose: a recorded lazy-write error is reported once, to the owner of the lost change, after the handle is retired (see "Delayed write errors at close"). |
| Win32 FlushFileBuffers, native fsync/explicit sync, DOS INT 21h AH=68h and Reset Disk | Capture a finite accepted frontier, drain its data and metadata dependencies, flush qualified device caches, and return errors. A file flush may conservatively drain its device, as today. |
| DOS 6C00h BX bit 14 (0x4000) auto-commit, Win32 FILE_FLAG_WRITE_THROUGH | Each completed modifying call must include its metadata in a successful durable frontier. Preserve short-write/error and DOS retry semantics. NO_BUFFERING alone does not imply a metadata flush. |
| Pagefile growth (fx-pagergrow, `FAT_TX_RESERVE` flag 1 then `FAT_TX_COMMIT`) | Each metadata-only 1 MiB reservation is accepted by the cache in the ordered chain → link → directory stages, without zero-fill. One commit per 16 MiB extent drains the frontier and flushes the device before the pager maps and publishes the extent. The pager never trusts swap contents across a boot. The durable 256 KiB form (flag 0) remains for other callers. |
| Volume lock / raw-write lease | Quiesce filesystem writers, drain and invalidate coherent aliases before granting exclusive access. Unlock does not certify future writes. Preserve blockers and managed-system-disk policy. |
| Dismount, Safely Remove/eject | Exclude new mutations, drain every partition of the device, then perform the existing clean-flag/detach sequence. Failed flush refuses successful removal/dismount. |
| Shut Down / Restart | Keep existing application/service save ordering; stop admission, join active transactions and writer, drain all volumes and durable stores, then clean flags and power transition. No reboot on a refused drain. |
| Suspend | Finish notifications/saves, stop new mutations during capture and drain with the existing bounded power request. Keep mounts and in-use flags; resume admission on resume or refused suspend. A timeout leaves retryable debt and refuses a successful normal suspend. Critical power loss remains an unclean interruption. |

Durability includes metadata needed to find the file again (including parent
directory growth and rename), not just its data sectors. A later overwrite
need not survive an earlier flush, but cannot erase its dependency evidence
while that flush is running. Later producers cannot extend the captured
frontier indefinitely. Device/media generation and cache epoch fencing remain.

Explicit commit semantics stay synchronous. Implementing the independent
Windows troubleshooting option that disables synchronous commits is outside
this change; it must not be silently enabled to improve installer timing.

## Lazy writer scheduling and pressure

Proposed policy for review: use the **existing** role-dependent age for all
ordinary physical FAT debt: desktop 1000 ms, mobile 500 ms, server 2000 ms.
This unifies metadata and DATA scheduling and removes the fixed ordered-age
exception. A first dirty timestamp is not reset by hot rewrites, rename,
close, or a file receiving another write. RK26's three timeout names describe
idle/age roles; these numbers are not attributed to Windows.

The writer must wake at the earliest age deadline, existing dirty-budget
threshold, initialized-data 1 MiB boundary, explicit flush, or pressure
request. Metadata-only work participates even if there are no new file-data
bytes. After each bounded slice it reschedules unfinished work; there is no
additional mandatory quiet interval. A healthy frozen batch includes its
final device flush on that service pass, rather than leaving the current C2
directory tail for another second. Completion latency still includes actual
device service, scheduling and named blockers; age is a dispatch deadline,
not a guarantee that arbitrarily slow hardware becomes durable in 1 s.

Retain the current C1 thresholds, writer wakeups, bounded 64-sector/32 KiB
transport batches, 1 ms bookkeeping yields and finite admission reservations.
There is no fixed “flush every N closes” rule. No work runs in an IRQ or a
memory allocator. Readers never synchronously evict dependent dirty metadata.
Pressure requests an early checkpoint, then producers wait without retaining
namespace/volume locks needed by the worker; failure to reserve memory is a
bounded admission error before mutation, not a new panic path.

All cache data, base/phase images, dependency descriptors, held reclamation
state and writeback workspace count in the existing ledger and dirty-credit
budget. Reuse the existing 2 MiB floor, 8 MiB initial target and
`min(32 MiB, usable_NORMAL/8)` ceiling, with reserve/hysteresis precedence.
No memory limit is raised. Current `cache_init`/adaptive recalculation derive
the dirty budget from total allocated cache pages, while C1 describes data
bytes: round 2 must report both quantities and preserve the installed budget
unless a separate measured change is reviewed. Do not obtain more metadata
memory by excluding it from the limit.

RK10/RK28 and MS6 establish dynamic sizing and address-space constraints,
not a recommended percentage of RAM. MinFileCache/MaxFileCache are distinct
from the current `system_perf.min_kib/max_kib`, which bound the **pagefile**.
Do not repurpose those fields or introduce a fixed-RAM cache in this lane.

## FAT driver ordering without foreground stage commits

Retain the repairability goal under atomic complete sector writes and
truthful device flushes: uncommitted operations may disappear, leave orphan
chains/LFNs or divergent FAT copies, but must not create crosslinks or publish
new bytes before their initialization. Existing in-place overwrites can be
partial after a crash. This is a CiukiOS ordering guarantee, not a claim
about undocumented VFAT internals or transactional FAT on Windows 98.

`publication_stage` boundaries in ordinary operations become **dependency
fences in memory**. They must not call `cache_barrier_record` as an automatic
side effect. The background worker batches independent operations, retaining
stable-media ordering only at shared dependency boundaries. Explicit commits
use the same dependency engine synchronously. Simply returning success from
every existing `barrier()` call would discard required ownership ordering
and is not this design.

The worker freezes a finite device frontier using existing C2 admission
fencing. Proposed ordered classes, skipping empty classes and already-stable
predecessors, are:

1. Retire old owning entries or shorten old visible extents that must precede
   a rename ownership transfer or reclamation. Make these retirements stable.
2. Initialize new file/directory data and zero gaps. Make initialized data
   stable before any owning chain/entry can expose it.
3. Publish detached allocations and live chain extensions in every FAT copy.
   Make required chain state stable before new directory ownership/length.
4. Publish final short entries, lengths, names, attributes and timestamps,
   with valid LFN construction and directory-parent dependencies. Make changed
   ownership stable before releasing the replaced/truncated chains.
5. Reclaim detached chains; update FSInfo from the resulting authoritative
   state, then complete the final qualified flush. Only now release reusable
   cluster credits and advertise the captured frontier as durable.

A new-file copy batch normally needs DATA, FAT and DIRECTORY flushes shared
across all files, not one flush per file or metadata step. A metadata-only
batch needs only its relevant classes. Destructive dependencies can require
more classes; no one-pair bound is claimed for arbitrary delete/rename/COW.
This specifically supersedes the old C2 restriction that only WRITE/EXTEND
are buffered. The 1 MiB threshold bounds accumulated work, not file count.

Operation rules for the next implementation:

* Preserve every FAT copy, FAT12 split-entry protection and nibble/high-bit
  handling. Dirty/error flag writes are a separate synchronous control path;
  they must never be accidentally buffered by a mount-wide policy flag.
* Keep allocation claims reserved before acceptance. Freed/truncated/replaced
  clusters remain unavailable for reuse until old ownership is durably gone
  and their reclaim frontier completes. A stale on-disk pointer must never
  acquire another file's freshly reused cluster. Count pending-free capacity
  separately from available space; if necessary request an early checkpoint.
* A cross-directory rename, or same-directory rename using a new owning slot,
  retires the old owning short entry before publishing its new owner. A cut
  can orphan the chain. An in-place same-slot rename can use one sector image.
  Directory moves also retain `..` and ancestry validation dependencies.
* Retain existing explicit-truncate COW semantics: prepare the replacement,
  publish new ownership, then reclaim the old chain. Do not turn a small
  truncation into a foreground flush or change ordinary overwrite into COW.
* Coalesce compatible sector versions and intermediate names (for example a
  new temporary file renamed before any checkpoint) only when no required
  stable predecessor is lost. A FAT sector can contain both new allocations
  and pending frees; a directory sector can contain both old tombstones and
  new owners. One mutable image with the maximum stage tag is insufficient.
* Preserve a bounded pre-change/phase image where one sector spans conflicting
  ordering classes. The early retirement image must not contain a later
  owning entry from that same sector. Merge unrelated field changes through
  existing guarded transaction rebasing. Snapshot storage and dependencies
  must be reserved before visibility, coalesced by compatible phase rather
  than kept as an unbounded history of syscalls. If a safe coalesce cannot
  fit, checkpoint the preceding finite batch before admitting the operation.
* FSInfo is advisory and written behind after the FAT effects it describes.
  Dirty-volume recovery recomputes/validates hints; clean trusted mounts keep
  their existing fast path. Never replace ownership checks with an FSInfo
  count or claim an unknown hint is an allocation proof.

Keep source bytes immutable while issued I/O owns them. Preserve redirtied
versions and dependencies when an older snapshot completes. Cancel/timeout
may interrupt a drain without discarding accepted data, pending frees or
final device-flush debt. Report stable completion only after all applicable
classes and final flush succeed. Physical errors stay sticky and revoke only
the affected writable volume/device. No new panic or silent rollback promise.
(Amended by [Write faults after round 2](#write-faults-after-round-2-fx-dosclose-round-2):
a write fault the file system can record in FAT[1] is not sticky and does not
revoke the volume; every other physical error keeps this rule.)

## Dirty volumes, recovery and removable media

Before the first accepted writable mutation, preserve the existing durable
per-copy in-use transition in FAT[1]. A lazy flush leaves an active volume
dirty. Only the existing quiesced clean-unmount path can clear it, after all
debt and qualified flushes succeed. FAT12 has no equivalent FAT[1] clean bit;
do not invent one. I/O-error indications and deliberately preserved dirty
state remain distinct from a clean flag.

An unclean boot still invokes the current ScanDisk/read-only integrity gate;
dirty-only consistent media can recover by existing policy. Lost chains,
copy disagreements and other damage retain their present proof/repair or
refusal rules. ScanDisk cannot restore data never made durable. Do not mark
a dirty volume clean to shorten boot or silently choose a divergent FAT copy.
Torn sectors and lying hardware remain outside the atomic-sector guarantee.

RK26 documents removable write-behind as optional without proving its default.
Propose retaining C2's conservative **default off** for removable write-behind,
with an explicit “Enable write-behind caching on all removable disk drives”
option. This needs lead approval: newer publication-group prose and the actual
`write_range` path currently also buffer ordinary removable DATA, contrary
to older C2 write-through prose. Neither of these contradictory statements
should silently become the default. With the option off, an ordinary
removable mutation completes through the same full durable drain; with it on,
metadata and data both follow this lazy policy. Both modes require Safely
Remove, media-generation fencing and qualified transport durability. Confirmed
write-through USB devices need no unsupported device flush command; the
software cache still must drain. A global disable overrides the removable
option. Surprise removal reports lost/incomplete debt, never success.

## Global troubleshooting setting

Provide the English checkbox “Disable write-behind caching for all drives”
under System Properties > Performance > File System > Troubleshooting.
Unchecked is the proposed ordinary fixed-drive default. Checked retains
read caching and causes successful ordinary data **and metadata** mutations
to include stable completion; it does not just run the lazy timer sooner.
This matches RK10c/MS1. It does not disable the device cache or alter the
independent Commit File semantics.

Proposed integration: persist a distinct machine performance setting through
the existing authorized machine-setting path, defaulting compatibly when an
old file omits it. Report that a restart is required and apply the saved
policy at next boot; the current boot keeps its old policy until the normal
shutdown drain completes. This avoids a half-applied mode while dirty writes
are pending. A failed save or refused restart must not claim activation.
Extend parsing/serialization and UI together; do not reuse pagefile bounds.
No public ABI/SDK addition is expected. Any necessary one must have the ABI
oracle, ABI host section and generated API-reference update required by the
integration instructions.

## Durability tests and acceptance changes for round 2

| Area | Required assertion / change |
| --- | --- |
| Ordinary metadata/data | With ample credits and a parked worker, mutations and close return, other clients read the new state, and no operation-induced durability barrier occurs. Metadata-only debt wakes the writer. Run FAT12/16/32, all mutation types and directory growth. |
| Timing / pressure | Fake-clock desktop/mobile/server deadlines, continuous redirty, idle final flush, 1 MiB boundary, all-dirty pressure, bounded admission/OOM, cross-volume readers and worker progress. No new limits or unbounded phase-image history. |
| Shared sectors | Adversarial allocation/free in one FAT sector, rename/delete/new-owner in one directory sector, slot reuse, rename chains and cross-directory moves. Cut every allowed write and flush, including between FAT copies and within transport batches. |
| Power-cut oracle | Tests that inferred durability from ordinary success must use explicit commit for persistence assertions. Separately test a pre-commit cut allowing lost recent work under the repairability rules above. Do not weaken crosslink, initialized-byte, dirty-flag or committed-frontier checks. |
| Explicit APIs | FlushFileBuffers/fsync/68h/6Ch auto-commit/Reset Disk, write-through, full drive sync, lock, dismount, safe removal. Verify disk/remount bytes and parent metadata, not just cache hits; inject final-flush failure, timeout and cancellation. |
| Safe restart / suspend | Keep `test_power_end.c`, `test_storage_power_flush.c`, storage and log recovery assertions. Start with dirty data **and** metadata; success survives a simulated reboot, failed drains retain in-use state and refuse transition. |
| Resize / conversion / defrag | Keep their explicit lock/drain and existing redo commit/apply/clear barriers. No journal record, MBR/EBR publication or loader-replay boundary becomes lazy. Exercise pending ordinary metadata before lease acquisition. Existing old/new and replay assertions remain strict. |
| Accounts / OWNER | Keep allocator high-water marks, account intent/database/checkpoint commits, OWNER snapshot-before-marker barriers, namespace bindings and fail-closed recovery. Audit rename-to-final callers for an explicit subsequent commit. Extend real VFS-backed power cuts, including resize-owner reopen. Account UI success still follows its service's durable receipt. |
| Global disable / removable option | Read hits remain cached; ordinary writes and metadata are stable on success when disabled globally or on write-through removable media (except a recorded loss, data or metadata, absorbed by a non-strict ordering checkpoint: reported at the close of the changed description, or only by the volume record for a change without one, rules 5-7). Test old settings files, protected persistence, restart application, option precedence and missing/changed media. |
| Wise measurement | Extend the existing production Win32/VFS/FAT/cache fixture with create/write/time/attribute/close/rename, the live worker and explicit final drain. Count foreground barriers, worker checkpoints, hardware flush commands, bytes, dirty/phase-image peak and wall time. Run enabled vs disabled with identical files and modeled device delays. Assert identical aliases/content/fsck and zero per-file barriers below budget, not merely faster host CPU time. |

Use existing `test_cache_writeback`, `test_fat_transactions`, FAT concurrency,
publication, write-in-place, ScanDisk, power-cut, storage power-flush,
OWNER/account/resize host harnesses. Extend them only where the new behavior
needs a real observation; do not delete durability cases just to get green.
The 631-file fixture is host evidence for a Wise-like pattern; an original
installer and acc-installers/acc-t23 remain later lead evidence. The historic
215 s cannot be subtracted from a new installation without measuring it.

Keep `acc-safe-restart-shutdown` and `acc-accounts` in `acc-t23`, and
`acc-disk-resize` / `acc-disk-extend-big` in `acc-disk-resize`, as strict
post-drain/reboot acceptance. Add pending metadata before their transitions
and verify OWNER/account reopen after resize; retain the `no-owner-loss`
assertion. A timer delay, a cached read or an ordinary close cannot replace
the required durable save/transition. Unclean-cut cases use the separate
recovery oracle; these successful-transition cases must not be relaxed.

## Lead review items and next round

1. Approve the all-metadata completion table, including ordinary DOS physical
   close, while retaining private logical journal seals and explicit commits.
2. Approve shared background dependency checkpoints and bounded phase images
   instead of foreground stage barriers. This keeps the existing stronger
   repairability guarantee without asserting that Windows had this algorithm.
3. Approve unifying role deadlines at 500/1000/2000 ms and finishing the final
   tail in the same drain. Exact Windows timeout defaults remain unverified.
4. Resolve the existing removable-policy contradiction: proposed default off
   with explicit opt-in and global-disable precedence.
5. Approve restart-applied troubleshooting settings through the existing
   protected performance configuration, without changing memory bounds.

Round 1 stops here as fx-vcache requires. Round 2 implements the reviewed
contract, adds the host/crash measurements above, and records exact results.


## Round 2 implementation

The accepted completion table is implemented on ordinary VFS FAT transactions;
low-level maintenance, recovery and private logical-provider protocols retain
explicit durability. Ordinary DOS handle/FCB/IFS close publishes times and
retires references without committing shared physical FAT. Explicit commits,
auto-commit writes and non-physical providers keep their commit paths.

The shared worker refines the five conceptual ordering classes into eight
physical phases: RETIRE, DATA/prepare, detached CHAIN, live LINK, LFN NAMES,
DIRECTORY, RECLAIM and FSInfo HINT. A live link must not overtake its detached allocation
in another FAT sector. Hints follow reclamation; when no reclamation exists,
DIRECTORY and HINT share the final flush. Empty phases issue no flush.
These are CiukiOS repairability rules derived from FAT ownership, not claimed
Windows 98 internal algorithms (MS7).

Each metadata sector owns at most seven cumulative prefix images, using
exclusively pinned 512-byte slots from the existing cache data pages. Phase
masks occupy descriptor padding; the image-chain pointer shares the ordinary
group field while the block belongs to the frozen device batch. The i686
minimum descriptor density remains eight page headers per metadata page.
There is no allocation per syscall history, no new heap pool and no increase
to the configured cache or dirty limits. Images count in dirty credits and
remain owned through the final flush. Admission chunks account for this cost.

Field patches propagate into the current phase and its successors, preserving
independent FAT12 nibbles. Directory retirements/ownership use whole 32-byte
records. Directory terminator preparation becomes stable before LFN NAMES, which
in turn precedes owning short entries. Retiring a never-published entry keeps
the old 00 terminator in early prefix images, so stale foreign entries beyond
it cannot become owners before their initialization. The existing
CDGROW1 growth intent uses a retained DATA prepare image; later initialization
of that same sector is delayed to NAMES. Thus both FAT link copies become
stable before the intent can be overwritten, including ordinary cached growth.
Several extensions of one directory can share a batch. Recovery validates
every consecutive empty prepare record through a common terminal EOC before
accepting an interrupted link; a plausible successor FAT link alone is
insufficient. The resumable census retains its header/FAT/zero-data turn
budgets while walking this proof. The complete volume ownership proof still
precedes repair, which finishes each link before clearing its target record.

Reclaimed cluster entries remain held by their pre-reclaim image until the
frontier's final flush. Allocation checks exact entry bits, including FAT12
split entries; reported available space excludes held frees. Pressure drains
a finite preceding frontier before reusing that capacity. A cancelled drain
retains its phase cursor, snapshots and final-flush debt; later admission
cannot pass it. Legacy/control publications first drain conflicting lazy
images. No new panic path is introduced.

`disable_write_behind` and `removable_write_behind` are optional version-1
machine performance keys, both defaulting to zero. The existing protected
setting service saves them, and only boot settings loading changes the kernel
policy. Control Panel adds the Removable Disk and Troubleshooting pages with
the accepted English labels and the existing restart-required notification.
The pagefile bounds are unchanged. These fields are kernel/Control Panel
configuration, not a public syscall/SDK ABI.

OWNER publishes its staged namespace through `owner.c`'s explicit backend
barrier before saving records; `owner_store.c` retains snapshot-before-marker
flushes. Account database/blob rotation already places explicit flush/barrier
calls after rename (`apps/accounts/store.c`, `persist.c`). They do not inherit
ordinary rename durability. Resize/conversion/defrag keep their lease and redo
protocols. Power tests now start with closed ordinary metadata/data still dirty.
OTA explicitly drains published rollback records before changing originals,
final install names before returning, restored targets before discarding the
rollback set, PENDING removal before staged-source reclamation, and a purge
before its retained manifest disappears. Final flush errors propagate. These
are the update protocol's existing durable boundaries, no longer implicit in
ordinary FAT rename/delete completion.

The primary-source evidence above was rechecked for round 2: RK10/RK26/RK28,
MS1/MS3/MS4/MS7/MS8/MS9. Role ages remain the accepted existing CiukiOS policy;
modern NT cache-manager timing and NTVDM are not used as Windows 98 evidence.
Exact host commands, before/after Wise measurements, outcomes and sandbox-only
lead reruns are recorded in `build/codex/vcache-report.md`.

## Drained record for observers of a power cut (fx-quiesce)

Amendment of 2026-11-27, [fx-quiesce](../directives/fx-quiesce.md); record and
evidence in [fx-quiesce](../validation/fx-quiesce.md). Ordinary completion keeps
the contract above: nothing becomes synchronous. The storage writer adds one
observable fact: `[storage] writeback drained seq= state=idle|stopped errors=
accepted= tick_ms=`, published on the serial wire only, under the cache lock,
when no device holds write-behind debt (dirty data or metadata, phase images,
a checkpoint captured or owed, an ordered tail). It follows the writer seeing
the debt reach zero or any other serial line, at most once a second (the
desktop age); Shut Down adds a final `state=stopped` record once every volume
is committed and detached. The QEMU runner waits for it before the hard quit
of a case whose verdict reads the disk, as a user waits for the lazy writer
(RK10b) or shuts down before switching off; a case that powers off is
unchanged and a deliberate power cut is never quiesced.

## Delayed write errors at close (fx-dosclose)

Amendment of 2026-11-27, [fx-dosclose](../directives/fx-dosclose.md), decision
1 of the fx-vcachefix report. Record and evidence in
[fx-dosclose](../validation/fx-dosclose.md). Before it, INT 21h 3Eh, the FCB
close (10h) and the unified IFS close (2F/1106h) of a written file kept the DOS
handle whenever the volume's device held a recorded (sticky) lazy-write error,
for an INT 24h Retry that could never succeed. The error is device-wide, so
after one failed lazy write every later DOS close of a written file on the
volume failed and kept its file "in use" for DOS and Win32 delete and rename
until the VM ended; native and Win32 closes reported it on every write-access
close.

Sources checked (links and line numbers in the validation record):

| ID | Source | Established behaviour |
| --- | --- | --- |
| DOS1 | MS-DOS 4.0 source (Microsoft, MIT): `HANDLE.ASM` `$CLOSE`, `CLOSE.ASM` `DOS_CLOSE`/`Free_SFT` | `$CLOSE` releases the JFN before `DOS_Close`: "DOS_Close may return an error. If we see such an error, we report it but the JFN stays closed because DOS_Close always frees the SFT!". `DOS_Close` decrements the SFT count before any disk work; a failed directory read or buffer flush returns error 5 and still frees the SFT; a clean file is "not stamped nor disk looked at". |
| DOS2 | MS-DOS 4.0 `BUF.ASM` (`FlushBuf`, `CHECKFLUSH`, `BufWrite`), `DISK2.ASM` (`DWRITE`) | A buffer write failure raises INT 24h (Retry and Fail allowed, Ignore for data). Retry repeats the write; Fail returns the error; the buffer is freed before the write "in case write barfs" and stays "free (lost)" after a failure: the error is reported once and does not stick to later operations. |
| DOS3 | MS-DOS 4.0 `FCBIO.ASM` `$FCB_Close` | Copies the FCB date, time and size into the SFT, then `DOS_Close`; the SFT is freed on every outcome; AL=FFh on error. |
| FD1 | FreeDOS kernel (the CiukiDOS base): `dosfns.c` `DosClose`, `fcbfns.c` `FcbClose`, `entry.asm` `CriticalError` | The JFN is freed "before any critical error may occur, else e.g. ABORT will try to close the file twice". `FcbClose` stamps the SFT with the FCB's date and time at every close. A Retry the INT 24h did not allow is turned into Fail. |
| RBIL | Ralf Brown's Interrupt List: INT 21h AH=3Eh, AH=10h, INT 2Fh AX=1106h | Close performs pending writes and updates the directory entry; the redirector decrements the SFT open count at close. |
| DDK | Windows 95 DDK, IFSMgr `FS_CloseFile` | One FSD entry serves INT 21h 10h/3Eh and Win32 `CloseHandle`; the result is a DOS error code. No retention of the handle after an error is documented. |
| W32 | Microsoft Learn: `CloseHandle`, system error codes | `CloseHandle` invalidates the handle; failure is FALSE plus `GetLastError`. NT reports a lost write-behind asynchronously (`ERROR_LOST_WRITEBEHIND_DATA`, 596), not to the closing program; comparison only. |
| RK10d | Windows 98 Resource Kit ch. 10, `wrkc10_6.htm`, "How Win.com Determines Improper Shutdown" | VFAT clears the FAT[1] clean bit while it writes; Win.com runs ScanDisk at the next start when it is clear; a hard sector error leads to ScanDisk with a surface scan. |

Source limits: no primary source found describes how Windows 98 VFAT/VCACHE
delivers a lazy-write failure to the program that wrote the data (the Resource
Kit only states that VFAT writes later, RK10b; the DDK `FS_CloseFile` page is
silent). The rules below therefore take the DOS handle contract from MS-DOS
(DOS1-DOS3, FD1) — inferred to hold for Windows 98 DOS sessions, whose INT 21h
calls IFSMgr receives (RK10b) and serves through the same `FS_CloseFile` (DDK)
— and keep the volume record that Windows 98 uses for ScanDisk (RK10d).

Rules (implemented in `vfs.c`, `dos_storage_request.h`, `dos_file.c`,
`dos_file_fcb.inc`, `dos_unified_ifs.c`, `fdtable.c`, `posixpath.c`,
`win32/files.c`):

1. **Owner of the data.** Every description of a shared physical FAT file
   records, after its own change (write, extension, truncation, set times or
   attributes, create or truncate at open), the device's accepted publication
   count while that change is not yet covered by a durable frontier
   (`vfs_description.lazy_version`; unknown counts as at risk). A recorded
   lazy-write error reaches a close only when that count is newer than the
   device's last durable frontier: the change of this description may be lost.
   Descriptions whose changes were all durable (an explicit commit, 68h,
   FlushFileBuffers, a completed checkpoint) or that changed nothing are
   unrelated and close without error. Plain lazy passes that are not
   checkpoints do not advance the durable frontier, so a change written by such
   a pass stays at risk (a conservative report, never a missed one).
2. **Once.** The report clears the description's count: a duplicate handle
   (45h), the final native release or a second close does not report it again.
3. **DOS handle retired first.** 3Eh releases the JFN and the SFT reference
   (and the native handle at the last reference) before the error is
   reported; FCB close releases the FCB's SFT; the IFS 1106h close decrements
   the SFT count, releases its slot and closes the native handle (RBIL 1106h).
   The same applies to an auto-commit (6Ch BX bit 14) and to the timestamp
   publication on a shared physical volume, when it fails with a device-class
   error and the device holds a recorded error: no Retry can change that. A
   timeout, a cancellation, a busy volume, a revocation without a recorded
   device error (a write-protect tab that may move back) and every failure of
   a private logical DOS disk (its journal seal protocol) keep the existing
   INT 24h Retry state.
4. **DOS error path.** The handle close reports the lost write as INT 24h
   write fault (AH=09h: write, Fail allowed, Retry not allowed; DI=0Ah; 59h
   code 29). A Retry reply is Fail (FD1), so the call returns 83 (fail on INT
   24h) with 59h = 29; Abort ends the program with nothing left to close. An
   O_NOCRIT handle (6Ch BX bit 13) gets the code without INT 24h. FCB calls in
   the DOS bridge report through AL=FFh and 59h (29), as every FCB error there.
5. **Clean closes write nothing.** As MS-DOS `DOS_Close` does not stamp a clean
   file, the bridge's FCB close publishes the FCB date and time only for a
   written file, and the IFS close skips a FreeDOS `FcbClose` stamp of a clean
   shared-volume file whose date and time equal the entry's. A clean close
   therefore cannot fail on a failed volume.
6. **Native and Win32.** The same ownership rule replaces the device-wide
   report in native close and `CloseHandle` (ERROR_IO_DEVICE, 1117, only for
   the owner); handles are retired as before.
7. **Volume state unchanged (no silent loss).** The cache keeps the device's
   error and incomplete debt until the volume is remounted, the FAT volume
   stays revoked read-only (`FAT_RO_WRITE_ERROR`) and FAT[1] keeps its in-use
   mark, so ScanDisk runs at the next start (RK10d); the storage writer's
   drained record still counts the error. Delete and rename of a file whose
   close reported the error are no longer refused as "in use"; on the failed
   volume they meet its recorded write error like any other change.
   (Superseded for faults the volume can record by
   [Write faults after round 2](#write-faults-after-round-2-fx-dosclose-round-2):
   the volume stays writable.)

Not changed, decision for the lead: fx-vcache's rule that a physical write
error stays sticky and revokes the writable volume until it is remounted.
Windows 98 keeps a FAT volume writable after an I/O error and records it in
FAT[1] for ScanDisk (HrdErrBitMask, Microsoft FAT specification; RK10d); MS-DOS
discards the failed buffer after INT 24h (DOS2). Adopting that model changes
the cache's error state, its checkpoint ordering guarantees and the FAT
revocation, and is outside this amendment. (Decided by the lead in round 2 of
fx-dosclose: follow Windows 98; see the next section.)

## Write faults after round 2 (fx-dosclose round 2)

Amendment of 2026-11-28, [fx-dosclose](../directives/fx-dosclose.md) round 2,
lead decision 1 (owner decision 2026-11-27: VCACHE as Windows 98). Evidence in
[fx-dosclose](../validation/fx-dosclose.md#round-2-volume-survives-a-write-fault).
It replaces fx-vcache's "a physical write error stays sticky and revokes the
writable volume until it is remounted" for the faults a FAT volume can record.

Sources (the licensed Resource Kit text is paraphrased, not copied):

| ID | Source | Established behaviour |
| --- | --- | --- |
| RK10e | Windows 98 Resource Kit ch. 10, `wrkc10_1.htm`, opening section on the file system | Besides the improper-shutdown check, a disk read or write error met during normal Windows 98 operation sets a flag so that real-mode ScanDisk runs with a surface scan at the next start. Windows 98 keeps running; nothing says the volume becomes read-only. |
| RK10f | Ch. 10, `wrkc10_6.htm`, "How Win.com Determines Improper Shutdown" / "Hard Sector Error" | VFAT clears the FAT[1] clean bit while it writes and sets it again on a proper exit; the hard-error bit is toggled for a hard sector error, and at startup ScanDisk runs with a surface scan. The two indications are separate. |
| RK10g | Ch. 10, `wrkc10_5.htm`, "Using ScanDisk" | ScanDisk checks the physical surface of the drive (bad sectors); Thorough adds the surface check to the file-system check. The bad sector is ScanDisk's to handle at that start. |
| MS7 | Microsoft FAT specification 1.03, FAT[1] | ClnShutBitMask (FAT16 0x8000, FAT32 0x08000000) and HrdErrBitMask (FAT16 0x4000, FAT32 0x04000000): a cleared HrdErr bit means the file system met a disk I/O error; FAT12 has no such bits. |
| DOS2 | MS-DOS 4.0 `BUF.ASM` `CHECKFLUSH`/`BufWrite`, `DISK2.ASM` `DWRITE` (as in the round 1 table) | A failed buffer write is reported through INT 24h; after Fail the buffer is left free ("lost"): the data is dropped, the error is not kept for later operations, the volume stays usable. |
| DDK2 | Windows 95 DDK: VCache services (`S352C.HTM`: `VCache_Register` registers a buffer discard function), "About Port Drivers" (`S2F85.HTM`: the port driver does adapter-level error recovery and logging) | The FSD owns its cache blocks through VCache; error recovery is the port driver's. No page documents how a failed lazy write is reported, retried or recorded. |

Source limits: no source gives the number of retries of a failed lazy write,
whether VFAT discards the data afterwards, or how Windows 98 bounds the
delivery of a lazy-write failure to the program that wrote the data (round 2
decision 3: the conservative report window of rule 6 stays). The attempt count
and the retry delay below are CiukiOS policy, modelled on MS-DOS's report then
discard (DOS2).

Rules (`cache.c`, `cache.h`, `fat.c`, `mount.c`, `vfs.c`, `fdtable.c`,
`dos_storage_request.h`):

1. **Where it applies.** A physical FAT16/FAT32 volume made writable on the
   storage service's cache (`block_cache.write_faults`, set by
   `storage_setup`) registers its hard-error mark with the cache
   (`cache_fault_mark`: the FAT[1] HrdErrBitMask of each FAT copy, at most
   two). FAT12 (no bit), private logical DOS disks, volumes being prepared
   (format, conversion) and caches outside the storage service keep the
   sticky error and the revocation, unchanged; so do write protection,
   quarantine, media change and any error other than `-FS_EIO`.
2. **First failure: record before anything else.** A write or device flush
   that fails with `-FS_EIO` on the current device leaves no sticky error: the
   failed sectors stay dirty. Before any later write of the device the cache
   makes the mark durable: a read-modify-write of each FAT[1] sector that
   clears only the HrdErr bit, then a device flush; every cached image of
   those sectors (and their phase copies) is patched so no later write-back
   can set the bit again. When the mark itself fails with a device error, the
   failure becomes sticky and the volume is revoked as before: no record could
   carry it to ScanDisk.
3. **Retry.** After a fault the device writes one sector per command and the
   lazy writer waits one dirty age before the next attempt. Sectors are taken
   in LBA order and a pass stops at the failing sector, so nothing behind it in
   the same stage is written ahead of it.
4. **Abandon.** A sector that fails its third write (`CACHE_WRITE_ATTEMPTS`)
   once the mark is durable is given up: its pending image is dropped (the
   disk keeps the old bytes, like MS-DOS's lost buffer), the device counts it
   as lost and records the window of changes it may hold: accepted after the
   durable frontier of the first loss and not after the latest loss
   (`cache_completion` `fault`, `fault_low`, `fault_high`). A device flush that
   keeps failing is treated the same way (the captured writes are of unknown
   durability). The attempt count restarts for the next failing sector.
   The abandoned image stays in the cache as a clean block. Round 3 (below,
   rule R3-2) keeps an abandoned metadata image resident until unmount; file
   data keeps this rule (a later read sees the disk's bytes).
5. **Explicit durability** (68h, 6Ch auto-commit, FlushFileBuffers, fsync,
   FAT ordering checkpoints of a strict transaction (multi-sector rename
   journal), drive flush, shutdown) retries at once instead of
   waiting, finishes its frontier with the failed sectors abandoned and returns
   the error to its caller (`cache_completion.recorded`). The FAT driver then
   treats the frontier as complete (`publication_durable` advances, transaction
   ordering proceeds) and does not revoke the volume. The committer's
   description is settled: its close does not report the same loss again.
   A non-strict FAT ordering checkpoint inside an ordinary write, truncate or
   metadata change (`transaction_durable`, not strict durability) absorbs the
   recorded error (data or metadata) instead of returning it, so that call
   succeeds; the loss then goes to the close of the changed description under
   rule 6 (fx-dosclose4). A change without a description (rename, delete,
   mkdir, attributes or times by path) has no close: its loss is reported only
   by the volume record (rule 7).
6. **Owner report.** A close reports the loss to a description whose
   unsettled changes, accepted in `[lazy_first, lazy_version]`, meet the loss
   window; a later change of the same description (an FCB close stamp, a
   timestamp publication) never hides an earlier lost change. DOS 3Eh, FCB and
   IFS closes treat it as final (`dos_storage_close_final`: no Retry can bring
   the sector back): handle retired, one INT 24h write fault, Fail only (round
   1 rules 3 and 4). A successful commit leaves a loss recorded before it owed
   to the close.
   fx-dosclose4: a change whose own durable publication absorbed a recorded
   loss (rule 5) is charged with it: `lazy_version` = accepted, `lazy_first`
   lowered to `fault_high`. The FAT driver counts each absorbed loss on the
   volume (`fault_absorbed`); the VFS snapshots the count at the writer's
   outermost turn take, keeps the snapshot across turn suspensions, and reads
   and consumes it in `vfs_description_changed_locked` before any namespace
   drop. Over-report is accepted, under-report is not: the explicit barrier
   drains the whole device, so the lost sector may belong to another
   description, and a description can be charged although its own data was
   durable (a writer whose change ran while the owner's turn was suspended; a
   write-behind truncate or write whose reclaim checkpoint retries another
   file's pending fault; a `FAT_TX_LOG_WRITE`, which runs without the turn and
   is charged to the turn holder). The real owner is still reported.
   Deviation from Windows 98, recorded: with write-through, Windows 98 returns
   the failure on the write request itself (Resource Kit ch. 10: "When a
   program indicates that data is written to the disk, the data is on the
   disk"). CiukiOS returns success from the write and reports the loss at the
   close, since round 2 of fx-dosclose; a description-less metadata call
   (rename, delete, mkdir, attributes or times by path) also returns success,
   and its loss is reported only by the volume record. Returning a recorded
   loss to the call itself (for a write: INT 24h write fault with Retry, the
   data still in the caller's buffer) needs its own directive.
7. **Volume record (no silent loss).** The HrdErr bit is durable from the first
   failure. A clean shutdown sets the clean bit and keeps the HrdErr bit
   (`set_clean_copy_durable`), so the next start sees `FAT_RO_IO_FLAG` and runs
   ScanDisk Thorough (surface scan: unreadable clusters marked bad, readable
   sectors moved) before the volume becomes writable; that repair sets the bit
   again (RK10e-RK10g). A loss recorded during the final shutdown flush returns
   the error and leaves the volume dirty as well. The storage writer's drained
   record counts the device's losses, and the serial wire names each change:
   `[storage] write fault drive=%c disk=%u faults=%u lost=%u
   hard_error=recorded|pending scope=sector fallback=retry|lost resident=%u`
   (`resident=` since round 3: rule R3-2). The writer prints the record when
   the counts changed since its last pass, so changes between two passes
   appear once with the cumulated counts: on a write-through volume (a
   removable disk with write-behind off, the default) a write spends its
   attempts inside the call, and an intermediate `fallback=retry` record
   appears only if a writer pass runs between two attempts (fx-dosclose4).
   `disk=` is the fixed-disk index; volumes without one (USB, PCMCIA,
   floppy) print `UINT32_MAX` (4294967295).
8. **Drivers.** The rules need a per-request error. USB mass storage fails only
   the command and keeps the medium (`usb_storage.c` fx-17, Linux sd model).
   The parallel ATA driver (`ata.c` `failure`) and the native SATA driver
   (`sata_native.c`) quarantine the whole channel after a failed data command,
   so on those disks a bad sector still ends in quarantine, a failed mark and
   the sticky revocation of rule 1. Changing that classification is a driver
   decision outside this amendment (validation record, decisions).

Write ordering restated:

- **O1** Without a fault the fx-vcache stage order is unchanged: each phase
  (retire, data, init, reclaim, directory, hint) is written and flushed before
  the next starts; ordinary success still means cache acceptance.
- **O2** After a fault, no write of the device is issued until the mark is
  durable (the failing pass stops; the mark runs under the cache's batch
  ownership, then its device flush).
- **O3** A fault inside an ordered checkpoint keeps the checkpoint's phase
  cursor (`barrier_pending`, `ordered_drain`): the next stage starts only after
  the failed stage's sectors are written or abandoned and its device flush has
  succeeded or been abandoned.
- **O4** An abandoned sector can leave metadata the next start must repair; the
  HrdErr and dirty indications guarantee that the repair (ScanDisk with surface
  scan) runs before the volume is writable again. The power-cut suites with the
  storage policy and the cuts during the mark show no cross-link and a
  real-ScanDisk repair at every cut.

Check counts of the gates (validation record, round 2): unchanged or higher.

## Round 3: retry policy and lost metadata (fx-dosclose round 3)

Lead decisions of 2026-11-28 (directive fx-dosclose "Round 3"): the IDE/SATA
channel lock after a failed data command moves to its own lane (fx-ataerr);
lost metadata sectors stay resident in the cache until unmount; the shutdown
flush behaviour of rule 7 is accepted; the retry count follows Linux libata's
error handling. Written 2026-11-28.

Sources (Linux v6.12, read from the tagged tree
`https://raw.githubusercontent.com/gregkh/linux/v6.12/<path>`):

| ID | Source | What it establishes |
| --- | --- | --- |
| LX1 | `include/linux/libata.h` (enum near line 395) | `ATA_EH_DEV_TRIES = 3`, `ATA_EH_PMP_TRIES = 5`, `ATA_EH_PMP_LINK_TRIES = 3`. |
| LX2 | `drivers/ata/libata-eh.c` `ata_eh_recover` (lines ~3750-3757) and `ata_eh_handle_dev_fail` (lines ~3655-3700) | Each EH run gives a device `ATA_EH_DEV_TRIES` recovery tries (`ATA_LFLAG_NO_RETRY`: one); every failure but `-EAGAIN` uses one; on the last try (`tries == 1`) libata slows the link and drops to PIO "better to slow down than lose it"; at zero the device is disabled (`ata_dev_disable`). |
| LX3 | `drivers/ata/libata-eh.c` `ata_eh_worth_retry` (line ~1952) and `ata_eh_link_autopsy` (line ~2155) | A failed command is retried unless it is a media error (`AC_ERR_MEDIA`: "don't retry media errors"); anything else from the file-system stack (`ATA_QCFLAG_IO`) is retried. |
| LX4 | `drivers/ata/libata-eh.c` `ata_eh_analyze_tf` (lines ~1633-1663) | ERR or DF in the status register set `AC_ERR_DEV`; UNC or AMNF set `AC_ERR_MEDIA`, IDNF `AC_ERR_INVALID`, ICRC `AC_ERR_ATA_BUS`. |
| LX5 | `drivers/ata/libata-eh.c` `ata_eh_qc_complete`/`ata_eh_qc_retry` (lines ~1199-1223), `ata_eh_finish` (line ~3985) | A completed command sets `retries = allowed` (no midlayer retry); a retried one goes back to the SCSI midlayer, which retries it only while `retries < allowed` (the error mask keeps `allowed` from growing). |
| LX6 | `drivers/scsi/sd.h` `SD_MAX_RETRIES 5`; `drivers/scsi/sd.c` `cmd->allowed = sdkp->max_retries`; `drivers/scsi/scsi_error.c` `scsi_cmd_retry_allowed`, `scsi_check_sense` `MEDIUM_ERROR` | The disk driver allows 5 midlayer retries of a read/write; an unrecovered read error (ASC 11h/13h/14h) is final, any other medium error (a write error included) is retried within that allowance. |

### R3-1 Retry policy

- `CACHE_WRITE_ATTEMPTS` stays **3**, now with a source: libata gives a
  device `ATA_EH_DEV_TRIES` (3) tries before it gives up on it (LX1, LX2);
  the cache gives a failing sector the same three writes before it gives the
  sector up. The cache sits above the driver and sees only `-FS_EIO` (no
  `AC_ERR_*` class), so it cannot apply LX3's "no retry for media errors"
  itself: the driver below already applies its own command retries (libata
  LX3/LX5, sd's 5 midlayer retries LX6 for USB sticks behind a SCSI-like
  transport), and the cache's three attempts are the error-handler level
  above them, as libata's device tries are above the command retries.
- The count is per sector and restarts for the next failing sector (round 2
  fix), as libata re-arms `tries` for each EH run (LX2).
- The lazy writer waits one dirty age (1 s) between attempts; explicit
  durability retries at once (rule 5). Linux has no retry interval to align
  with: the midlayer requeues a retried command at once after EH, and EH's
  own spacing (`ATA_EH_RESET_COOL_DOWN`, 5 s) is between resets, not between
  command retries. The dirty-age spacing is kept as CiukiOS policy (it bounds
  the time a failing stick spends in error handling per lazy pass).

### R3-2 Lost metadata stays resident until unmount

1. **What is metadata.** The FAT driver says which writes are metadata
   (`fat_metadata_sector`): the reserved area, every FAT copy and the fixed
   root directory (below `data_sector`), every write of a publication stage
   other than DATA (directory entries, chains, links, FSInfo, the FAT[1]
   flags) and the zeroed clusters of a new or grown directory
   (`directory_fill`). It passes this to the cache with each write
   (`cache_write_metadata`, or the reservation's `metadata` slot mask before
   `cache_publish`). The cache also treats a phased block or an ordered stage
   above DATA as metadata. File data is never kept: its owner is told (rule 6)
   and a later read sees the disk (MS-DOS lost buffer, DOS2).
2. **Residency.** When a metadata sector is given up (rule 4), its block keeps
   its newer image as a clean block marked `lost`. A lost block is never a
   victim: the miss path's clean-slot scan, the read-run reservation, the
   read-ahead slot scan, the phase-image spare scan, layout conversion and both
   page trims (`reclaim_page`, `cache_reclaim_step`) skip it. Every later read
   of the sector in the session is served from that image, so the session
   never sees the older disk copy (a stale FAT sector could hand out a cluster
   twice before ScanDisk). Host evidence: on round-2 sources the given-up
   directory sector is re-read from disk after cache pressure and the new
   file disappears (`stat` = -2); with R3-2 the entry stays visible.
3. **End of residency.** (a) A later successful write of the sector: the disk
   then holds a newer image (phase images are cumulative, so a later phase
   carries every change of an abandoned earlier one). (b) Unmount: the file
   system withdraws its mark (`cache_fault_mark(..., 0)`) and every lost slot
   of the device is released; the next mount reads the disk, and the HrdErr
   bit sends it through ScanDisk Thorough first (rule 7). (c) Media loss or a
   forced detach (`cache_invalidate`, which unhashes the slots).
4. **Memory bound.** At most `CACHE_LOST_RESIDENT` (128) lost slots in the
   whole cache and never more than one slot in eight
   (`min(128, slots/8)`). A resident 512-byte slot also keeps its 4 KiB data
   page from the adaptive trim, so the worst case is 128 pinned pages
   (512 KiB), a quarter of the 2 MiB cache floor, and 64 KiB of images. The
   bound is shared by every device of the cache.
5. **Beyond the bound.** A metadata loss that finds the bound full cannot be
   kept and would leave the session with older metadata than it accepted. The
   cache then does not give the sector up: the fault becomes sticky
   (`cache_fault_state.overflow`, `recoverable` cleared) and the volume is
   revoked read-only, which is the pre-round-2 behaviour (rule 1's sticky
   path) and is recorded on the serial wire as before
   (`[storage] readonly reason=write_error`). Windows 98 gives no bound to
   copy (round 2 source limits); this fallback is listed as a decision for
   the lead in the round 3 report.
6. **Accounting.** `cache_fault_state.resident` (per device) and
   `block_cache.lost_resident` (whole cache); the storage writer's
   `[storage] write fault ... resident=%u` field.

Write ordering is unchanged (O1-O4): residency only changes which clean
blocks may be reused, never what is written or when.

## Dirty-budget wakeup versus pressure (fx-integfix11 round 2)

Decision D1 of `docs/directives/fx-integfix11.md` round 2 (lead, 2026-11-30),
option B, following the Windows 98 VCACHE model the owner chose on
2026-11-27. It settles a conflict between two merged contracts: fx-acc26
round 3 (one ordered checkpoint per MiB of a download) and the round 2
implementation above, which made every C1 dirty-budget crossing a full
ordered checkpoint.

Sources. RK10b (`wrkc10_7.htm`, the paragraph after table 10.8): “VFAT also
supports lazy-write throughput, so applications can write immediately to the
cache, and VFAT can write the information to disk later.” RK26
(`wrkc26_4.htm`, “Optimizing File System Performance”) names the cache's
“lazy writing” as ordinary background disk activity and describes the
optional removable-disk write-behind; RK10a (`wrkc10_6.htm`, “VCACHE and CDFS
Supplemental Cache”) the dynamic cache pool. None of them publishes a dirty
threshold or says that crossing one forces metadata to stable storage. This
document's “Lazy writer scheduling and pressure” section (the paragraphs
starting “The writer must wake at the earliest age deadline, existing
dirty-budget threshold, ...” and “Retain the current C1 thresholds, writer
wakeups, ...”) lists the budget threshold among the writer **wakeups** and
reserves the early checkpoint for **pressure** (“Pressure requests an early
checkpoint”). The thresholds stay CiukiOS policy; no Windows 98 number is
claimed.

Rule.

1. Crossing the dirty budget (`dirty_bytes+phase_bytes >= dirty_budget`) on
   a device with an open ordered batch wakes the shared writer, which writes
   the eligible DATA (stage <= DATA) and leaves the batch open: no
   `requested` flag, no ordered checkpoint, no device flush. Without an open
   ordered batch the wakeup keeps its previous meaning (write and flush the
   dirty set). `cache.c` `budget_wake`.
2. An open batch checkpoints at its 1 MiB initialized-data boundary
   (`CACHE_ORDERED_BYTES`), its age deadline, an explicit flush/commit, or
   pressure. Pressure is unchanged: a producer past twice the budget (the
   throttle boundary in `write_cached`), a reader or writer evicting a slot
   that depends on the batch, and adaptive reclaim still request the early
   checkpoint.
3. Crash consistency is unchanged: the writer's DATA writes before a
   checkpoint are not flushed and the batch's flush debt is retained
   (completion stays incomplete) until the checkpoint; phase order, prefix
   images and sticky flush failures are as in round 2.

Flush bounds, derived per checkpoint (the phase split above: DATA, detached
CHAIN, live LINK, DIRECTORY sharing the final flush with HINT = 4 flushes per
extending checkpoint; empty phases issue none):

| Case | Checkpoints | Bound | Measured |
| --- | --- | --- | --- |
| NetSurf receive, 2 MiB cache (`download_throughput_test.c`) | ceil(payload/MiB): 1 MiB boundary, the completion commit closes the tail | 4 per checkpoint + at most 4 publication flushes once (RETIRE, NAMES, RECLAIM, DIRECTORY apart from HINT) + 1 completion sync | 1 MiB+7: 9; 32 MiB: 133 = 8 + 31x4 + 1 |
| NetSurf modal Save, 2 MiB cache (`modal_save_test.c`) | same | same | 8 MiB+4093: 37 = 9x4 + 1 (NAMES) |
| USB stick copy with removable write-behind on (`tests/host/usb/f1_96_test.c`) | ceil(5458058/MiB) = 6 (the 1 MiB budget wakeup coincides with the 1 MiB boundary) | 4 per checkpoint + 1 NAMES flush for the new entry = 25 | 25 for 64 KiB and 1 MiB application writes |

fx-acc26's “one ordered pair per MiB” and “at most 4 SYNCHRONIZE CACHE per
MiB” predate the phase split and are replaced by these per-checkpoint
bounds. Before this decision the 2 MiB cache's 256 KiB budget made every
crossing a checkpoint: 133 device flushes for the 8 MiB Save (16 per MiB);
with it, 37. The USB copy is 25 either way (its budget is 1 MiB), so its
bound changes only because of the phase split.

Tests that encoded the earlier reading now state the decided semantics:
`tests/host/fs/test_ordered_write.c` `pressure_debt` (a budget wakeup writes
DATA without a flush, keeps the flush debt to the age checkpoint, and a
flush failure there stays sticky) and the new `pressure_boundary` (a
producer past twice the budget waits for the live writer, which checkpoints
before any age deadline; a flush failure fails the waiting producer and
stays sticky). `tests/host/fs/test_cache_adaptive.c` C4's occasional failure
at line 518 is not related to this decision: it fails the same way without
it (see the fx-integfix11 report).

## Rename cancellation scopes (fx-fatalias round 7)

The physical rename cancellation fixture enters a request with only a
`cancelled` callback. Its first cache status query previously called the
missing `now` callback in `fs_lock_take_request`, before acquiring the cache
lock. `cache_error`'s use of `fs_lock_retake` intentionally acquires the lock
even after cancellation, then releases it once; it is not evidence that the
caller already owned the lock.

Filesystem request helpers now accept cancellation-only scopes: absent a
clock, there is no deadline or elapsed-time evidence; absent a pause
callback, waiting uses the platform's one-millisecond sleep. Clocked scopes
retain their supplied deadlines and callbacks. The VFS and block request
paths use the same helpers, including retirement after cancellation. No
scope allocation or record layout changes are needed. Remaining-time
rounding avoids overflow when the endpoint is `UINT64_MAX`.

This is CiukiOS request bookkeeping, not a claim about a Windows internal
interface. Linux v6.12's [VFAT rename error cleanup](https://github.com/torvalds/linux/blob/v6.12/fs/fat/namei_vfat.c#L946)
retains its filesystem lock through cleanup; [directory locking](https://docs.kernel.org/filesystems/directory-locking.html)
requires readers and renames to serialize. These support retaining the
existing cleanup/lock order, not bypassing it to avoid a null callback.
The [FAT 1.03 naming rules](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf#page=30)
and [Linux Win95 short-name predicate](https://github.com/torvalds/linux/blob/v6.12/fs/fat/namei_vfat.c#L421)
remain unchanged. The original physical cancellation, logical DOS error-exit,
crash-cut and live-reader tests remain required.
## USB integration regression: partial batches and creation

The merge-validation run of `tests/host/usb/storage_run.sh` exposed an
outdated arithmetic bound in `f1_96_test.c`. The original [Microsoft FAT
specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
FAT Long Directory Entries (pages 25-28), separates name entries from the
short entry that carries the file's cluster and size. It specifies no
write-behind barrier rate. Microsoft's [File Caching documentation](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching)
describes explicit metadata flushing; its modern lazy-writer timing is not
evidence for the Windows 98 scheduler. The phase ordering here remains
CiukiOS's existing repairability contract.

Repository comparison: `fat.c:publish` publishes NAMES before DIRECTORY;
`cache.c:barrier` flushes each used phase and reports an ordered checkpoint
before clearing its phase mask. For this single new-file copy, the real
VFS/FAT/cache/BOT/UHCI fixture measured six checkpoints for 5,458,058 bytes,
including the final partial MiB batch, and one checkpoint carrying NAMES.
Both 64 KiB and 1 MiB application writes issue 199 WRITE(10)s and 25
SYNCHRONIZE CACHE commands: 21 during writes, four at explicit commit,
none at close; modeled time is identical at 6,239 ms. Default write-through
removable policy stays at 336 versus 84 flushes.

The corrected oracle retains equal time/write/flush counts across application
chunk sizes and the fourfold default-policy comparison. It separately checks
at most `ceil(bytes / MiB)` checkpoints, exactly one name-publication
checkpoint, at most `4 * ceil(bytes / MiB) + 1` flushes and no close flush.
The previous fractional-MiB rate incorrectly excluded both the partial
batch and the creation phase. Only the test and its observations changed;
no cache policy, durability boundary, phase or production limit changed.

Final-round merge of fx-ndis onto the integration head (2026-12-19): since
fx-fatalias, FAT creates an upper-case 8.3 name such as `CHUNK.BIN` without
long-name slots, as Windows 98 does (see `vfs-storage-contract.md`), so this
copy has no NAMES phase. Measured on the merged tree: 6 checkpoints, none
carrying NAMES, 24 SYNCHRONIZE CACHE (4 per checkpoint) and 198 WRITE(10)
for both chunk sizes. The oracle now requires zero name checkpoints and at
most `4 * ceil(bytes / MiB)` flushes plus one per name checkpoint.
