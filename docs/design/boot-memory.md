# Boot and memory contract

Contract 2 of 7 required by decision D11. Author: Claude (lead). Reviewer:
Codex. Status: approved after the Claude–Codex cross-review, 2026-10-09.

## Memory objects (M2, f0-47)

Research before implementation (2026-10-19): [Mitchell, chapter 10,
pp. 213–240](https://pdfcoffee.com/inside-the-windows95-file-system-3-pdf-free.html)
describes commitment associating pages with a pager, first-touch virgin-in,
zero-initializing pagers and separate copy-on-write mapped-file behavior.
[Microsoft DDK, Pageable VxDs](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31A5.HTM)
and [Deadlocks](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31A7.HTM)
require stable resident metadata and prohibit depending on IRQ exclusion to
prevent paging preemption. [Intel SDM, volume 3A, §§4.6–4.10](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
defines present/write/user/accessed/dirty bits, #PF error bits and invalidation.
The original King link (P21) was unavailable; a follow-up read of the indexed
[original scan, p. 121](https://vtda.org/books/Computing/OperatingSystems/Inside_Windows_95_Adrian_King_1994.pdf)
confirms that locked kernel pages are distinct from RAM contested by application,
cache and DMA allocations. No Windows 95 numerical budget is imported. P02's full Windows 98 VMM service reference remains unavailable;
the accessible inherited DDK context rules above are the evidence used here.
The Resource Kit closure in f0-42 confirms demand paging but supplies no
additional commitment/COW service contract. These mechanisms implement M2,
not an assertion of identical undocumented Windows 98 internals.

Decision: virtual areas retain object identity, page offset, generation,
permissions and commitment independently of PTEs. Anonymous commitment reserves
RAM capacity before publication; pagefile capacity remains zero. Read faults
share a read-only zero frame; stores install a cleared private frame. Private
aliases reserve their full potential write commitment before sharing PFNs;
shared aliases retain one object. Frames are initialized before any user PTE
publication. Fault preparation precedes user-copy assembly and lock-protected
I/O. Existing externally owned surfaces and Win32 section backing remain
separate adapters; native file mmap stays unsupported, with the C5 file/page
identity reserved in the object representation. M3 below adds replacement;
disk paging remains deferred to f0-49. Metadata and release walks service the scheduler in
bounded slices; no test-only production behavior is introduced.

Each PFN descriptor is 24 bytes. Since f0-48 the boot reservation covers
E820's highest RAM endpoint rounded up to a 4 MiB direct-map granule,
clamped to the existing 768 MiB ceiling, without a hotplug reserve. Holes
retain indices but never become allocatable. The array occupies the first
contiguous unreserved NORMAL run after the kernel image; it costs
768/1536/3072 KiB at 128/256/512 MiB (4608 KiB at the ceiling), charged to
`MM_PFN_DESCRIPTORS`. A three-table bootstrap window makes this NORMAL
reservation accessible before `vmm_init` installs the complete direct map.
The `[mm] PFN descriptors` boot record gives entries, bytes and location.
An unavailable reservation leaves allocation disabled rather than exposing
untracked RAM. Its entry density is 6 KiB per represented MiB. Object slots use 64-entry
small-heap blocks, indexed by 32 buckets, with resident-set index links;
large reservations never require an oversized small-heap allocation.
Object ownership serializes synchronous fault preparation across aliases;
waiters revalidate area/object generations after every sleep. No filesystem
page-in implementation is added by the file placeholder. Section COW credits
now reserve commitment without preallocating private data frames.

## Global replacement and resident activity (M3, f0-48)

Research, 2026-10-19: P21's original King URL did not fetch. The indexed
[original scan, p. 53](https://www.bitsavers.org/pdf/microsoft/windows_95/King_-_Inside_Windows_95_1994.pdf)
explicitly describes A/D bits and access-history/LRU replacement; its example
interval is not a Windows 98 policy value. [P25, Russinovich/Cogswell](https://jacobfilipp.com/DrDobbs/articles/DDJ/1996/9605/9605c/9605c.htm)
describes hit/miss, available-memory and fault feedback for cache resizing.
The locally supplied Microsoft Windows 98 Resource Kit (1998), P33/P36,
chapter 26, sections Optimizing File System Performance and Tracking
Performance with System Monitor, confirms cache shrink under paging, idle
modified-page prewrite and oldest-first cache borrowing. It supplies no
replacement cadence. The primary media excerpts read are `wrkc26_3.htm`,
`wrkc26_4.htm`, `wrkc26_9.htm` (table 26.7) and `wrkc28_4.htm`; their provenance
and public source register are in the [audit](../validation/f0-42-resource-management-audit.md).
[Intel SDM volume 3A, paging-structure invalidation](https://cdrdv2-public.intel.com/835781/325462-sdm-vol-1-2abcd-3abcd-4.pdf)
requires invalidation after clearing A/D; otherwise later references need
not set those bits again. These findings support the mechanism below,
without importing NT working-set guarantees or undocumented 98 constants.

`core/reclaim.c` is a NORMAL-priority bounded worker woken by M1's pressure
transition. It preserves the low/high hysteresis and stops strictly above
high. Each slice dispatches at most 64 preflights, including absent PDEs,
PTE holes, free PFNs and cursor advances. A task-CPU clock stops dispatch
at 500 us, reserving 500 us for the final bounded step and accounting.
An uncalibrated clock permits only one preflight per slice.
Each pressure slice is separated by a 10 ms sleep; idle workers wait on the
pressure condition with a one-second safety timeout. These are **CiukiOS
policy constants**, requiring physical CPU/latency qualification.

Order is a full unused/speculative-cache pass, then a clean unpinned cache
pass through the C4 one-frame hook, then an incremental global alias sample,
PFN activity decay and private resident-set selection. The cache hook does
no transport I/O, retains dirty/busy/pinned/error pages and the C4 floor,
reuses C4's stable descriptor cursor, and reclaims empty metadata in separate
constant-time unlink steps. Hash removal continues after at most 32 link
comparisons per preflight, including adverse collision chains; an intervening
writer forces the whole-frame eligibility check to run again. Stable pins
use the PFN pin count directly; cache preflights defer during pin-descriptor
publication/retirement, and exclude a new transition through final free.
This keeps scattered pin-vector walks out of a reclaim preflight.
It counts each data frame once irrespective of block hits. Unregister drains
an already-issued preflight before cache destruction. C4's ordinary growth
and stream cancellation remain with its existing controller; pressure shrink
is delegated to the global worker when linked.

Address spaces form an intrusive registry; teardown repairs its sampling
cursor before releasing tables. One sample clears PTE A/D and invalidates
the active UP translation with INVLPG. Inactive user spaces have no global
PTEs and reload CR3 before execution. All aliases contribute to one PFN's
activity. A touch earns two global decay passes; a private resident node
then receives two selection second chances before becoming eligible.
Software faults also mark access; dirty epochs remain sticky. Ledger hot
and cold counts partition each physical owner's resident count. Process
allocation identities limit queue admission to eight pages per owner per
slice; recently sampled hot pages are always spared. DOS pools remain with
their existing owner/pins and are not made pageable by this change.
f3-46 (2026-10-20) makes the default DOS pool pageable through its own
provider (`vm/dosvm_pool.c`, see the DOS/DPMI contract's "F3-46 pageable
pool"), and restricts sampling: A/D bits are cleared and folded only for
unpinned frames of `MM_USER_PRIVATE`, `MM_USER_SHARED` and `MM_VM_POOL`.
Device, kernel and VM-private translations (the DOS VGA window) and pinned
frames (the DOS VBE buffer) keep their bits for their owners' dirty harvest.

The 32-entry modified-page interface carries non-reused tickets, PFN and
object generation. Only a registered valid backing provider can enter it;
f0-49 supplies the production private provider (see M4 below). The provider freezes mutable aliases,
holds a frame/object reference and completes bounded alias revocation before
the queue pin/reference is released. Partial completion keeps ownership;
failed or redirtied versions preserve dirty state; stale/duplicate completion
cannot free a reused frame. File reload and backing I/O belong to f0-49.
A cleared A bit alone never permits page reuse.

Pressure episodes retain scanned/reclaimed and dirty/in-flight/pinned counts,
faults/stalls, and per-owner resident deltas. One protected summary per
second covers ongoing pressure and coalesces rapid completed episodes; exact
owner deltas and physical resident/hot/cold counters accompany the 60-second ledger. Reporting runs
in cpustat context, never in the allocator or IRQ. Host traces and slice
CPU measurements are in `build/codex/f0-48-report.md`; no physical or QEMU
qualification is claimed here.

## Backing store and idle prewrite (M4, f0-49)

Research, 2026-10-19 (sources registered in the
[audit](../validation/f0-42-resource-management-audit.md)): P33 (Windows 98
Resource Kit ch. 26/28) confirms dynamic swap growth/shrink, demand paging
and idle prewrite of modified memory, without growth increments or a shrink
timer. P05 ([KB Q223294](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/223294);
direct fetch returns 403 again, the indexed text was read for the audit)
places the asynchronous prewrite in VFAT's idle callback after pending VFAT
writes drain; `ConservativeSwapfileUsage` defaults to 0 on Windows 98 (1
disables the prewrite). P10 ([IFSMgr_Ring0_FileIO](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S312A.HTM),
re-read) marks swap I/O with a privileged swapper flag, bypasses the cache
(`R0_NO_CACHE`) and requires the file system to avoid deadlocks on that
path. The [Microsoft FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
defines the cluster chain the extent map is derived from. Decision: CiukiOS
keeps the 98 roles (dynamic file, idle prewrite after pending writes, cache
bypass, no swap ABI) with the CiukiOS numbers below; prewrite is enabled by
default as in 98 (`ConservativeSwapfileUsage=0` semantics, no option).

Repository before f0-49: M2 objects had `MM_BACKING_SWAP` and descriptor
`backing_slot` fields but refused any non-RAM page-in; M3's 32-entry
modified queue had no provider; the ledger carried zero `swap_*` fields;
f1-83's pool had no reservations; FAT growth (`fat_truncate`) copies the
whole chain, so it could not grow a live pagefile.

f0-49c research, 2026-10-21: the indexed Microsoft Resource Kit
[chapter excerpt](https://www.oocities.org/~budallen/98performance.html)
explicitly says Windows 98 retains the boot-drive swap file at boot to
reduce startup time; its size can reflect the previous session. The DDK
[IFSMgr_Ring0_FileIO](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S312A.HTM)
defines open/create action reporting and privileged uncached swap I/O;
[Q223294](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/223294)
(indexed text, direct retrieval denied) confirms idle prewrite ordering.
The [Microsoft FAT specification, sections 6 and 6.7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
defines file length and cluster ownership and requires initialization of
new directories. CiukiOS decision: keep the existing hidden/system `PAGEFILE.SWP`, capture
the VFS open/create action atomically and log the durable length and extent
count. `fat_reserve` uses the existing detached-chain → tail-link → directory
publication order without a data phase. Only the exclusive pagefile adapter
uses it; normal file extension still initializes bytes. Ownership starts
empty on every boot and no slot is readable before this boot writes it.

Inspection found no truncate/delete in the previous backend open or shutdown
path: `VFS_CREATE` already means open-or-create. The early `extents=0` stats
line precedes asynchronous store opening and does not report on-disk size.
Reboots of one host filesystem fixture test retention, and the same test
also passes with the pre-WIP `c5fa7583` FAT/VFS/pagefile implementations:
two extents, identical maps, no writes on reopening, both clean and unclean
shutdown. The new open record distinguishes a genuinely new file from
retained storage. Establishing the cause of the cited physical logs still
needs the lead's consecutive boots
of the same image; replacing the image or discarding an overlay also discards
its runtime file.

On normal boot the manager is gated through desktop ELF loading and its
first successful complete frame. Before that frame, admission is RAM-only
and returns immediately when RAM cannot back the request. A successful full
presentation releases the gate after presenter resources are released;
desktop launch failure, console stand-in or desktop death also releases it.
Diagnostic/test boots without a normal desktop release the gate at pager
initialization. After release, admission can wait for opening and growth
within one shared 10 s deadline. Failed opening is attempted once, leaving
RAM-only admission rather than a runnable manager retry loop. Existing
extents are mapped without allocation; the manager never rewrites their
contents at boot.

| Policy (CiukiOS, not 98 values) | Value |
| --- | --- |
| File | `C:/SYSTEM/PAGEFILE.SWP`, hidden+system, writable fixed FAT system volume only |
| Initial size / minimum | 16 MiB (one extent) |
| Growth / maximum | 16 MiB extents, before admission needs them (headroom < one extent; an admission leaving less wakes the manager at once); ahead of demand while headroom < max(2 extents, commit limit / 10) and the disk sample allows the next extent (fx-pagergrow); since fx-hlperf3 one growth adds the extents that the waiting commit, the low-water mark and the commit rise of the last 4 s need (at most 7 beyond a waiter's own extents, fitted to the disk reserve, reserved at most 7 at a time, several only on an exact free count; review r1); 64 extents = 1 GiB metadata bound |
| Disk-free reserve | growth only while free ≥ max(16 MiB, 5 % of volume) + 16 MiB |
| Shrink | trailing extents with no live slot, after 30 s without page I/O or growth, never below commitment + one extent of headroom, and only while the headroom left stays ≥ the grow-ahead mark + one extent |
| Bounded storage steps | growth: 1 MiB metadata-only reservations accepted by the cache (ordered write-behind), then one durability barrier per growth before its extents are mapped (fx-pagergrow: one per extent; fx-hlperf3: one per reservation of up to 7 extents of a growth; was 256 KiB durable steps); a growth that ends early in an active store trims the file back to its published extents (review r1); shrink 1 MiB; map 512 FAT hops per volume reservation, continuing from the previous extent's last cluster |
| Page-out batch | ≤ 8 contiguous slots per request, 8 pinned bounce pages (one f0-43 token) |
| Reserved f1-83 records | 4 page-in, 1 page-out; ordinary requests never consume them |
| Prewrite | no pressure, NORMAL free ≤ 1.5 × high, no dirty cache bytes and empty controller queue, ≥ 100 ms after demand I/O, one slice per 50 ms, ≤ 8 speculative queue entries, > 8 free slots kept for mandatory page-out |
| Errors | failed slot retired; 4 consecutive failed batches stop page-out (sticky); read failure = contained `-EIO` |

**Object.** `core/pager.c` owns up to 64 extent records (one metadata page
each, `MM_PAGER`): a 2-bit state per slot (free, reserved, used, failed), a
free bitmap and ≤ 32 contiguous LBA runs mapped from the FAT chain. A slot
outside a run (a page straddling discontiguous <4 KiB clusters, or runs
beyond 32) is failed capacity. Global counters give capacity (published
slots minus failed), used/reserved/free, outstanding I/O, store state
(off/active/quiesced/failed) and a sticky error. Slots are never relocated;
handles are 1-based `extent * 4096 + slot + 1`. Swap contents are never
trusted: every boot publishes existing extents empty, reads only slots
written in this boot, and newly exposed anonymous pages stay demand-zero.

**Commit.** `ledger_commit` admits pageable commitment against
RAM + published swap capacity; `commit_pagefile` reports promises beyond
RAM. A failed or quiesced store publishes only its live slots, so no new
commitment is admitted against failed capacity. A refused commitment calls
`pager_commit_wait` (sleepable, no object/pager level held), which asks the
manager for the deficit and waits ≤ 10 s; a refused growth is retried only
after 30 s. Since fx-pagergrow the wait sleeps on the manager's `grown`
queue and ends as soon as the headroom covers its own pages (its extents,
headroom another task released, or an extent grown ahead), and nobody waits
for it while it sleeps: address-space callers drop their pins first (see
below).

fx-commitwait (2026-12-09) makes this one rule for every task-context
admission: `ledger_admit` in `ciuki/commit.h` tries `ledger_commit` and,
when the caller may sleep, waits for growth and retries after each one.
Nothing outside `core/ledger.c` and that helper calls `ledger_commit`
(`tests/host/test_commit_admission.py`). Its callers are VirtualAlloc/mmap
(`proc/uaddr.c`), the Win32 sections (CreateFileMapping, image sections and
their relocated clones, the copy-on-write credits of MapViewOfFile
`FILE_MAP_COPY` views, image views and VirtualProtect), the DOS VM pool,
kernel modules and the network stack. Before this change the section sites
never waited. A relocated 840-page DLL clone was refused while the manager
was still growing the store, and the loader logged it as
`relocation-base-collision`. The image cache now names the failed step
(`commit`, `copy`, `map`, `relocate`). A demand-paged image section commits
each page-in under its section lock. It first tries the non-sleeping form
and discards its own clean pages. It then releases the lock across the
growth wait and checks the page and the medium again. Each admission that
leaves less than one extent of headroom wakes the manager at once
(`pager_anticipate`, counted in `anticipations`), rather than at its next
1 s deadline. The manager's wait predicate holds under the same condition,
which is exactly its growth condition. `pager_growable_pages` reports how far
the store can still grow: `grow_one`'s disk-reserve rule applied extent by
extent, from a disk sample taken at most 10 s earlier, and zero while growth
is blocked. Call 76's `commit_available_pages` adds it to the headroom, so the
low-memory notice does not fire while the swap file can grow. Windows 98's
swap file is dynamic and "can shrink or grow based on the operations
performed on the system and based on available disk space" (Windows 98
Resource Kit, chapter 26, "Optimizing the Swap File";
[KB Q128327](https://techshelps.github.io/MSDN/KB/Source/zMiscellaneous/Q128327.htm)).

fx-commitwait round 2 (2026-12-09, review in
`docs/validation/fx-commitwait.md`) sets where each wait runs:
- No admission waits under a lock other tasks need. `kmod_bind` admits a
  module's commitment (file, read-only and read-write pages from the static
  manifest) before it takes `kmod_lock`. Under the lock it only retries
  without sleeping. A bind that finds the module LIVE releases what it
  admitted; so does a bind that lost the race to another loader.
- A view fault that needs the swap file to grow releases its section lock
  and its view's active count, waits, and faults again from the view lookup.
  VirtualProtect, the view's unmap and process teardown no longer see the
  view busy while the store grows. Section reads and the relocation of a
  paged copy keep the earlier rule: they release the lock, wait, then check
  the page and the medium again.
- `pager_commit_wait` ends early when the current process is being stopped
  (`proc_current_stopping`).
- `ledger_admit` refuses an invalid owner before any wait and retries at
  most `LEDGER_ADMIT_ROUNDS` times.
- KUSER_SHARED_DATA is one section (`w32_shared_section`). The first process
  to finish its admission creates it, and a process that started during the
  wait maps that one.
- `map_view` reserves the address before it admits copy-on-write credits.
  A taken base is therefore a collision (`relocation-base-collision`, error
  193) without a pagefile wait.
- `pager_growable_pages` counts nothing while the volume's free count is
  still an upper bound (FAT counting its free clusters after mount,
  `vfs_free_space_known`, the backend's `space_exact`). The manager samples
  again every second until the count is final.
- A DLL load refused for commitment reaches the application as
  ERROR_NOT_ENOUGH_MEMORY (8), as on Windows. The kernel's status crosses the
  SDK loader's `image` service, and the kernel log reads
  `check=commit error=8`.

fx-pagergrow (2026-12-18, report `build/codex/pagergrow-report.md`): on the
T23 (boot 187) each 16 MiB growth blocked the VirtualAlloc/VirtualFree calls
of all four Half-Life threads for 0.62–1.51 s (`syscall-slow … wait=thread`).
Two causes. First, a committing VirtualAlloc slept in the growth wait while
holding its whole-space mutation pin, which every other thread's pin, range
check and mapping waits out (`wait_metadata`). Second, one growth took about
540 ms: 64 durable 256 KiB reservations, each a FAT transaction with its own
barriers. That is 256 cache flushes and 384 write requests per extent in the
host model of the T23 volume.

Research (who waits, increment, zeroing, growing ahead):
- Windows 9x.
  - The DDK [PageFile_Grow_File](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34A7.HTM)
    grows "by the specified number of pages" for the caller that needs them.
    No growth increment or threshold is published.
  - [KB Q128327](https://techshelps.github.io/MSDN/KB/Source/zMiscellaneous/Q128327.htm)
    says the file "remains at a size of 0K until it is needed".
  - The Resource Kit (ch. 26, "Optimizing the Swap File"; the same chapter
    states "swap file I/O operations do not go through the cache") and
    [KB223294](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/223/294.HTM)
    (asynchronous prewrite while VFAT is idle) describe use, not the growth
    algorithm.
- Windows NT.
  - Microsoft's [Introduction to the page file](https://learn.microsoft.com/en-us/troubleshoot/windows-client/performance/introduction-to-the-page-file)
    grows a system-managed page file when commit reaches 90 percent of the
    commit limit, that is, ahead of the failing request.
  - [KB4055223](https://learn.microsoft.com/troubleshoot/windows-client/performance/slow-page-file-growth-memory-allocation-errors)
    documents allocations failing because growth lags demand.
  - [Russinovich](https://learn.microsoft.com/en-us/archive/blogs/markrussinovich/pushing-the-limits-of-windows-virtual-memory)
    describes the commit limit as RAM plus current page files, extended when
    commit nears the limit.
  - Extension goes through the paging-file creation path again.
    [Geoff Chappell](https://www.geoffchappell.com/studies/windows/km/ntoskrnl/api/mm/modwrite/create.htm)
    notes that it writes one page of zeros as a test, not a zero-fill.
    [ReactOS](https://doxygen.reactos.org/dd/d06/ntoskrnl_2mm_2pagefile_8c_source.html)
    sets the end of file without writing data.
- Linux.
  - [swapon(8)](https://man7.org/linux/man-pages/man8/swapon.8.html):
    swap files are fixed and must have no holes.
  - `__vm_enough_memory` (mm/util.c) refuses with `-ENOMEM` and never waits.
- No source zeroes swap space on growth. Pages never written are not read
  back (here: per-boot slot states).

Decisions:
- **Only the admission that lacks pages waits, and for no one else.**
  - VirtualFree, MEM_RESERVE and admissions within headroom never wait.
  - `ua_w32_change`, `ua_mprotect` and `ua_alias` admit with
    `may_wait=false` under their pins. When refused, they drop every pin,
    wait (`ledger_admit_wait`) and repeat the whole operation, at most
    `LEDGER_ADMIT_ROUNDS` times.
  - `map_area` (mmap, brk, stacks, images) still waits in place. It holds no
    pin, only its own new range, still marked `preparing`.
  - The error for an admission that cannot be satisfied is unchanged.
- **Grow ahead of demand, in the manager's context** (the NT rule with a
  CiukiOS mark).
  - The manager grows while headroom is below max(two extents, a tenth of
    the commit limit).
  - It does so only while the last disk sample allows another extent above
    the reserve (`pager_growable_pages`).
  - A refused growth ahead of demand backs off only the growths ahead of
    demand (round 2): 30 s after the first refusal, then doubling up to
    5 min while the refusals repeat; any growth that succeeds resets it. It
    never sets the needed-growth block, so the growable space stays
    reported (call 76) and an admission that needs a growth still makes
    its own attempt. Only that attempt's refusal blocks growth for 30 s.
  - It shrinks only when the headroom left stays at or above the mark plus
    one extent, so it never shrinks and then grows again.
- **A growth is one durability point.**
  - The pagefile adapter reserves 1 MiB steps with the cache-accepted
    `FAT_TX_RESERVE` (flag 1). The FAT write-behind keeps its chain → link →
    directory order (`docs/design/fat-metadata-write-behind.md`).
  - The adapter then issues one `FAT_TX_COMMIT` before mapping and
    publishing. A power cut at any point leaves at most a chain without a
    directory entry (a lost chain) or a chain linked beyond the recorded
    size (owned excess). Mount repairs both (`fsck.fat` reports status 1
    before that, which the sweep accepts), and `pf_open` trims the excess
    back to whole extents (host power-cut sweep in `test_pagefile.c`).
  - Clusters are allocated, never zeroed.
  - The map continues from the previous extent's last cluster: an append
    keeps the chain prefix, so the cursor takes the new chain generation.
    Before, each extent walked the whole file again.
  - `cache_reclaim_held` looks up each FAT block once, not once per entry.
- **Measured on the host model of the T23 volume** (60 GB FAT32, 4 KiB
  clusters, 14.1 M free, `tests/host/fs/test_pagergrow.c`):
  - One extent goes from 256 flushes and 384 writes to 3 flushes and 37
    writes.
  - Kernel processor time drops to 0.59–0.72 of the old path (native -O2
    0.59–0.62, ASan 0.68–0.72).
  - Scaled to the 539 ms per extent of boot 187, the estimate is 55–57 ms
    (upper bound 155–187 ms if all of the old time were processor time).
  - The physical figure is the T23's `[pager] grow … ms=` record.


fx-pagergrow round 2 (2026-12-18, review r1 findings, report
`build/codex/pagergrow2-report.md`):
- **Waiters.** Each commit waiter is on a list while it waits. `want` (the
  largest extent count one of them asked for) and the largest admission
  among them are recomputed whenever one leaves, for any reason. A wait
  that ended because another thread released commitment therefore leaves
  no `want` behind: no growth nobody needs, and the idle shrink is not held
  off. The manager grows for waiters only while one of them still lacks its
  pages (the headroom is below its admission).
- **Refusals.** A refused growth is stamped when the growth ended, not when
  the manager's step began, and the waiters are woken. A waiter that started
  while that growth ran ends at the refusal instead of at its 10 s deadline.
  A refused growth ahead of demand backs off only the growths ahead of
  demand (see Decisions above).
- **Shutdown.** `pager_shutdown` waits for a backend growth or shrink under
  way (`pager.growing`) before the backing file is closed, bounded by the
  same 30 s as in-flight page I/O. A growth that returns after the store was
  quiesced publishes nothing; the file keeps the clusters, and a resumed
  store maps them as its next extent without a new allocation (`pf_grow`
  only maps an extent the file already holds). The record reads
  `[pager] shutdown live= inflight= growing= result=-16` on a refusal.
- **The growth barrier while a writer streams** (host model of the T23
  volume, 16 MiB cache, `test_pagergrow.c`): 13.0 ms of device time with
  nothing pending (3 flushes, 37 write requests); 22.6 ms when a game file's
  creation is pending (one more flush); +67.6 ms per MiB of pending write
  behind (14.8 MB/s, boot 187). Pending data stays below about 1 MiB at a
  growth in this model: the cache writes new data out at its 1 MiB
  boundary, and 2 or 4 MiB of overwrites were already written out during
  the writes themselves, so at most 86.3 ms here. While the
  barrier runs, write admission is frozen (`cache.c` `barrier_active`), so
  a game's writes wait that long.
- **Why the barrier still drains the whole device.** The pagefile's chain,
  link and directory blocks are FAT and directory sectors shared with other
  files. An ordered stage may make such a sector durable only after the
  other files' new data in it is durable
  (`docs/design/fat-metadata-write-behind.md`, ordered classes 2–4).
  Writing only the pagefile's changes would need per-owner sector images
  (the bounded phase images), which is a cache interface change. The final
  device flush is whole-device anyway: ATA FLUSH CACHE (E7h) carries no LBA
  range, and the drive returns status only after its whole write cache is on
  the medium ([Hitachi Deskstar 7K320 specification, FLUSH CACHE](https://www.manualowl.com/m/Hitachi/7K320/Manual/334882?page=84);
  [Fujitsu MPE3xxxAT manual, FLUSH CACHE](https://www.manualsdir.com/manuals/101663/fujitsu-mpe3xxxat.html?page=122)).
  Dropping the barrier would remove the cost entirely, as the Windows
  sources describe growth without a flush (the Win95 DDK `PageFile_Grow_File`
  above; ReactOS sets the end of file without writing data). But the
  barrier also drains dirty blocks that a failed extension of another file
  can leave on clusters returned to the free pool without a hold, and the
  pager writes its slots past the cache. Making it safe needs a check that
  no dirty or in-flight cache block overlaps the new runs, and a power-cut
  sweep of the unflushed growth. That is a lead decision, not taken in this
  round.
- **Deterministic host assertions.** `test_pagergrow.c` now asserts counts
  only: flushes, write requests and sectors, reads, the device time, and the
  boot-187 estimate with no processor saving credited (73.0 ms). The host
  processor ratio (0.68 under ASan, 54.5 ms) is reported, not asserted.

fx-hlperf3 (2026-12-20, directive `docs/directives/fx-hlperf3.md`,
validation `docs/validation/fx-hlperf3.md`): **one growth per load, not one
per extent.** The first Half-Life load of trial boot 197 grew the file eight
times by one extent (8.9 s of growth behind the game's own I/O; two commits
waited 295 and 565 ms). Windows 98 documents no growth step: its swap file is
dynamic and "can shrink or grow based on the operations performed on the
system and based on available disk space" (Resource Kit ch. 26); the
Windows 95 DDK's `PageFile_Grow_File` grows by the pages its caller asks for.
- **Step.** The manager samples the commit charge (limit − headroom) every
  250 ms in its own context. A growth targets the low-water mark plus the
  largest commit rise of the last 4 s plus the waiting commit (`want`),
  rounded up to extents. Beyond the waiters' own extents it adds at most
  `PAGER_GROW_MAX_EXTENTS` (7, 112 MiB); a waiter always gets all of its own
  extents in one growth. A backend without `reserve` keeps one extent per
  growth.
- **One barrier.** The backend's new `reserve(ctx, extents)` makes the file
  reach all the extents with 1 MiB cache-accepted reservations and then one
  durability barrier (`vfs_pagefile_commit`). The manager then maps and
  publishes each extent in turn (no flush per map) and wakes waiters after
  each one. Why 7: with 4 KiB clusters each extent changes 64 FAT sectors in
  two FATs, and each phased FAT sector holds seven spare ordered copies, so
  one extent's FAT update costs 256 KiB of the cache's ordered budget
  (twice its dirty budget, at most 1 MiB in all). Seven extents fit that
  budget at a 16 MiB cache and are drained by the growth's one barrier
  (3 device flushes, the same as one extent). With 8 the cache drains on its
  own before the barrier (6 flushes); at a 2 MiB cache 7 extents take 12
  flushes, still fewer than 7 one-extent growths (21).
- **Rules kept.** fx-pagergrow's rules are unchanged: the disk reserve bounds
  the count (`fit`), a refused reservation is a refusal for the whole
  growth, a quiesce between two maps publishes nothing more (the resumed
  store maps the reserved extents without a new allocation, as `pf_grow`
  maps an extent the file already holds), and growth ahead of demand
  backs off as before.
- **Review r1 (2026-12-20).** (1) A growth that ends early in an active
  store (a reservation that failed part-way, or a map or publication after
  it) calls the backend's `shrink` with the published extents, so the file
  holds nothing unpublished: before, the steps a failed reservation had
  made durable stayed in the file until the next boot, and on a nearly full
  disk every later growth was refused because its admission counted them as
  new clusters. A quiesced store still keeps the tail for the resumed store.
  (2) More than one extent per growth only on an exact free count; while FAT
  still counts after mount (an upper bound) one extent per growth, as
  before. (3) Every reservation takes at most `PAGER_GROW_MAX_EXTENTS`; a
  waiter's larger growth takes one barrier per chunk of 7 and checks for a
  quiesce between chunks, so a shutdown waits for one chunk at most.
  (4) The cap stays a constant: its conditions (1 MiB dirty budget, i.e. a
  cache of 8 MiB or more, 4 KiB clusters, no other ordered data) are stated
  in `pager.h`, and on a 2 MiB cache reservations of 2 (the cap its live
  budget would give) took 21 flushes against 12 for one reservation of 7.
- **fx-hllows (2026-12-21).** A trim that fails, whether the idle shrink of
  the last extent or the release after a growth that ended early, retires
  the map but may keep part of the tail in the file (`pf_shrink` releases
  1 MiB steps). The manager retries the trim at the published extents at
  most once per `GROW_RETRY_MS`, measured from the failed call's
  completion. It retries in the idle step, under the shrink's idle,
  no-I/O and no-writeback gate, even at the minimum size, and before a
  growth's space sample. The growth admission counts every extent as new
  clusters, but `pf_grow` adopts a kept tail, so without the retry a
  regrowth on a nearly full disk was refused while the file held the space.
  A growth clears the retry only when its published extents reach the most
  the file can hold after the failed call; one that adopts part of a longer
  tail leaves it armed (review r1 finding 1).
  Host evidence: `idle_trim_retry`, `release_trim_retry` and
  `demand_trim_retry` in `pager_test.c` (`docs/validation/fx-hllows.md`).
- **Host evidence.** `pager_test.c` `hl_load_growth` (a 192 MiB load,
  1 MiB every 50 ms plus VirtualAllocs of 48 and 40 MiB, 128 MiB of it
  beyond the low-water mark; T23 cost model per extent and per barrier): 2
  growths instead of 9, one commit wait of 626 ms instead of four (1882 ms
  in all, longest 1010 ms); `big_waiter` (a 200 MiB commit: one growth of
  13 extents in two reservations, its wait bounded by its own extents'
  reservation); `multi_extent_rules`; review r1: `partial_reservation`,
  `bound_sample_one_extent`, `chunked_waiter` (pager_test.c) and
  `partial_reserve_release` (test_pagefile.c). `test_pagergrow.c` `grow_many_case`: 7 extents in
  one growth on the T23-shaped volume, 3 flushes at a 16 MiB cache
  (495.2 ms from counts, 1092.8 ms behind 200 ms of game I/O per flush, against
  542.5 and 4725.7 ms for seven one-extent growths) and 12 at 2 MiB.

**Page-out.** The reclaim worker queues cold private pages through the uaddr
provider (sole owner, not busy, not pinned or VirtualLocked, and either a
valid copy or a reservable slot). The pager worker takes up to eight entries
(mandatory first), the provider revokes every alias (folding D into the
dirty epoch) and copies the page into the pinned bounce, slots are reserved
as contiguous runs, and one reserved request writes each run. Completion
revokes aliases again: unchanged pages detach (`SLOT_SWAPPED`), the frame
is freed by the queue release; a redirtied page keeps its frame and a stale
copy; a failed write retires the slot and leaves the page and its dirty
version intact. A page with a clean copy is discarded without I/O. Pager
callbacks never yield, so unmap/mprotect never see a pager transaction; a
busy object defers the page instead.

**Page-in.** A fault allocates its frame *before* marking the object busy
(waiting ≤ 5 s for reclaim while the pager is online, with back-to-back
reclaim slices for 100 ms), then holds the object busy across one reserved
demand read, which coalesces other faults on that page. The copy stays
associated while clean. Any failure returns `-EIO` to the faulting process
(signal) or syscall; the slot stays swapped; data is never fabricated.

**Prewrite.** Under the prewrite conditions above, the reclaim scanner's
separate cursor samples each candidate's own aliases (second chance) and
queues cold pages without a valid copy as speculative entries; frames stay
mapped. A demand page-in cancels a queued speculative request (f1-83
cancellation) and suppresses prewrite for 100 ms; mandatory page-out is
never cancelled and keeps f1-83 aging/promotion.

**Lock and resource order** (outermost first; a task may acquire a level
only while every level it holds is lower; recorded and refused otherwise;
trylock probes create no wait edge):

| Level | Held by | May do | Never |
| --- | --- | --- | --- |
| 1 address space | range/mutation pins | refuse admission without waiting, release the pins, then wait for 2 (commit growth) and retry the operation | wait for 2 while holding a mutation pin other tasks wait out (`wait_metadata`) |
| 2 manager | extent growth/shrink/open | VFS namespace → volume → cache → device, allocate | wait for 3–7 |
| 3 object | fault, page-in, alias transaction | 4, 6, 7 | a second object level |
| 4 allocation | reclaimable frame allocation | wait for reclaim/page-out | under 5–7 |
| 5 page-out | pager worker | probe objects (no wait), 6, 7 | allocate, reclaim, manager, fault, commit wait |
| 6 slots | slot map (cooperative atomic) | ledger update | sleep, allocate |
| 7 I/O | reserved request submit/wait | controller queue | namespace, FAT, cache |

`pager_order_*` keeps a per-task mask (`struct task::pager_order`);
`frame_new`, `reclaim_slice`, `resolve_page`, the manager and the commit wait
assert it. Host tests include the negative control (allocation, reclaim,
manager, recursive fault and commit wait inside page-out I/O: five
violations, each refused). No new panic path; violations are rate-limited
`[pager] order violation` records.

**Volume dependency.** The pager holds the file with an exclusive
(`VFS_DENY_ALL`) handle: readers, delete and detach of the volume are
refused. `storage_shutdown` first quiesces the store (no page-out, prewrite
or growth; in-flight I/O and a growth or shrink already under way on the
manager (fx-pagergrow round 2) drain ≤ 30 s or the shutdown is refused with
`EBUSY`), then closes the handle; live slots remain readable through their
runs. A failed shutdown resumes the store after re-mapping the file and
verifying identical runs. Safe removal of the pagefile volume is refused;
surprise loss fails the store (page-ins `-EIO`, capacity = live slots).
Page I/O routes through the partition view to the physical controller
queue with the volume's generation checks; it never flushes (swap is not
durable state) and never passes through the block cache.

Records: `[pager] attach/grow/shrink/shutdown/resume/stats` (stats at most
every 30 s from cpustat), `[storage] pagefile`, `[mem] ledger … swap_*`.
Since fx-pagergrow, `[pager] grow` carries `ms=` (time of the growth),
`reason=` (`commit` for a waiting admission, `floor` below one extent,
`ahead` for the low-water mark, `minimum` at open), `headroom=` and `low=`;
since fx-hlperf3 also `added=` (extents published by this growth) and
`result=`, and a refused growth names the extents it asked for (`count=`);
since review r1 both carry `release=` (the trim of what a growth that ended
early did not publish: 0 when nothing was held or the trim succeeded, an
error when the tail stays until the fx-hllows retry or the next open).
`[pager] commit-wait task=… pages= ms= extents=a->b want= result=` names each
wait of at least 20 ms (at most 8 per 2 s). A second statistics line,
`[pager] stats growth=total/ahead/failed grow_ms=max/last wait_ms=max unneeded=
extents=total/last`, follows the counters (`extents=` since fx-hlperf3: the
extents all growths added and the last growth's count).
Host evidence: `tests/host/pager_test.c` (kernel suite) and
`tests/host/fs/test_pagefile.c` (filesystem suite); report
`build/codex/f0-49-report.md`.
fx-pagergrow adds host tests in three places:
- `boot187_shape`, `grow_ahead_burst`, `wait_covered`, `grow_ahead_limits`
  and `grow_ahead_retry` in `pager_test.c`. The first three fail on the base.
  Round 2 replaces `grow_ahead_retry` and adds `wait_leaves_no_want`,
  `wait_during_failed_growth`, `shutdown_during_growth` and
  `redo_range_changed`.
- `tests/host/fs/test_pagergrow.c` (T23-shaped volume, old and new growth
  paths, the cursor carried from one extent to the next).
- The whole-extent power-cut sweep in `test_pagefile.c`. No physical qualification is claimed.

## Resource ledger (M1, f0-43)

`core/ledger.c` keeps page counters under the same `irq_save` exclusion as
the PMM bitmap. Physical owner categories form a partition: firmware/LOW
reservations, kernel image, PFN descriptors, general kernel allocations,
heap, stacks, page tables, DMA/device buffers, cache data/metadata/workspace, native private or
shared backing, and VM low/pool backing. `reserved` is a subset of physical
ownership, not another term in the physical sum. Overlapping RAM descriptors
count once; a restrictive descriptor removes the page from usable totals.
Allocation begins as general kernel ownership; the allocating object claims
its category once and returns it through `mm_free` with that category. A
mapping never claims a second copy of its backing. Unclassified permanent
kernel buffers remain in the explicit general-kernel category.

Snapshots copy only ledger counters with interrupts excluded. Reconciliation
reads the static PMM bitmap in 32-PFN sections and restarts if its accounting
sequence changes; it never walks process/cache/VM objects. Each zone must
satisfy `usable = free + sum(resident owners)`, and ledger and PMM free/total
counts must agree. Boot, the H-page Memory ledger item and the existing
`f0:allocator` probe run the check. A mismatch logs a protected `[mem] ledger
mismatch` record and increments a persistent counter, without panicking.
The allocator probe includes the result in its verdict.

Virtual reservation and RAM commitment counters are separate from resident
pages. Native committed object slots contribute a promise until final release,
including backing retained across PROT_NONE protection; shared surface backing contributes once for the
object, with each present alias counted separately. The VM admission promise
is charged before construction and rolled back through ordinary teardown.
Pagefile commitments and swap capacity/use remain zero. M1 does not change admission values, memory caps or cache growth limits;
M3 above adds pressure reclamation without page-out I/O.

NORMAL low is `max(1024, usable_NORMAL/32)` pages, with integer division;
high is twice low. Pressure enters strictly below low and clears strictly
above high. DMA free headroom remains independent. The reporting task emits
at most one protected crossing summary per second, retaining crossing and
coalescing counts, plus a protected snapshot every 60 seconds. Snapshot IDs
associate all lines of a snapshot even if another producer interleaves.
Lifecycle profiles cover boot end, five seconds after the first desktop
frame, audio start, the Files copy-start record, maximum-size VM creation and
VM teardown. Audio/refill and log hooks copy the counters and capture tick into three
fixed pending snapshots; the reporter prints them in ordinary task context.
A short copy therefore retains its copy-start snapshot even if it ends
before printing. Repeated events preserve the first unprinted snapshot.
After publication, each of the three pending-profile families admits at most
one snapshot per 60 seconds (`fx-acc-serialcap`); repeated audio starts cannot
turn short sounds into repeated full memory dumps. Explicit boot/probe/VM
observation points retain their state-change records.
These are observation points, not a claim of physical qualification.

Pin tokens copy the object generation, PFN extent, address mask, byte
alignment, segment boundary, direction and a non-reused completion ticket
into a fixed registry. ATA PRD/bounce buffers and audio descriptor/ring pages
hold tokens for their existing lifetimes; uncertain hardware stop retains
the tokens and pages. The eager DOS pool uses immutable, resident PTE vectors
(at most seven tables per VM) to describe scattered PFNs without adding a
per-PFN array. These vectors must contain distinct, exclusively owned pool
PFNs and remain unchanged until unpin; the table itself is held too. VM
worker termination is proved before the pool tokens are released and the
address space destroyed. Counters never traverse these vectors on snapshot.
The 64 registry entries accommodate the first clients (at most 28 VM-vector
tokens, four ATA tokens and nine AC'97 tokens). Pool-vector retirement is
synchronous after the existing worker-stop proof; DMA extent retirement may
outlive its owner. `mm_pin_retire` transfers the entire extent to the token,
and only completion or proven stop calls `mm_unpin` and releases its pages.
An old generation/ticket cannot complete a replacement token; repeat unpins
are refused and counted. Directly freeing a pinned PFN is an invariant error.

The existing IRQ exclusion protects accounting; explicit IRQ and refill
context depths drive `ledger_assert_pinned_context`. Reclaimable allocation
and page faults in those contexts increment `bad_context` and emit a protected
`[mem] pinned_context violation task=%s irq=%u site=%08x` record at most once
per second (including an initial violation at tick zero). `irq` is the nested
IRQ context depth; `task` is the current task name, or `boot` before a task
exists. The allocation proceeds and the existing fault dispatcher continues.
Only the explicit build option `CIUKI_LEDGER_STRICT` makes the guard fatal;
the production build does not define it. Host tests run both modes.
Refill marking belongs to its task, so preemption does not mark an unrelated
task critical. Allocation entry points pass their caller's return address;
vector 14 passes the faulting EIP. Following the compiler's
[return-address documentation](https://gcc.gnu.org/onlinedocs/gcc/Return-Address.html),
use `__builtin_return_address(0)` at the allocation entry point, rather than
walking an older stack frame in the guard. The task name, tick, IRQ depth and
rate limiter are captured under IRQ exclusion; logging follows its release.
PMM scans reserve/roll back at most 32 PFNs per interrupt-disabled section,
never sleep and never call filesystem reclaim, including when entered with
IF clear. Physical timing and all lifecycle profiles still require the lead's
canonical-image/hardware evidence; no QEMU evidence was collected for M1.

## Decision

The canonical CiukiOS disk is an MBR-partitioned disk with one FAT32 system
partition, from F0 on. A new real-mode loader in the gap after the MBR reads
the kernel from FAT32, collects firmware data into a versioned
`ciuki_boot_info` structure, sets the initial video mode and enters
protected mode with paging off. Ciuki VMM copies the boot information first,
builds its own page tables (kernel at `0xC0000000`), and becomes the only
owner of physical memory. Only E820 type-1 RAM is ever allocated; the first
MiB is never handed to the general allocator.

## Sources

M1 research (2026-10-19): the Microsoft DDK [BASE samples](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S3188.HTM)
distinguish physical page allocation and demand-page information. Microsoft
[Q180579](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/180579)
specifies constrained allocation in PFNs, not byte addresses. The DDK's
[deadlock rules](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31A7.HTM)
forbid blocking in critical/event contexts. Intel's [IDE bus-master specification](https://pdos.csail.mit.edu/6.1810/2004/readings/hardware/IDE-BusMaster.pdf),
sections 1.1–1.2 and 3, requires stable PRDs, boundary constraints and
completion/stop ownership. Creative's [Sound Blaster programming guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf),
chapter 3, describes a stationary cyclic DMA buffer and explicit termination.
These support separate ownership, mapping and pin accounting; they do not
establish Windows 98 numerical watermarks. M1 adopts the contract's CiukiOS
low/high arithmetic and preserves existing allocation/admission policies.
The full Windows 98 DDK/pager research gaps in f0-42 remain open.

- Microsoft, [FAT: General Overview of On-Disk Format (fatgen103)](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  the FAT type is decided only by the cluster count (FAT32 needs at least
  65,525 clusters); FAT32 BPB fields `BPB_FSInfo`, `BPB_BkBootSec` (6
  recommended), `BPB_RootClus`, 32 reserved sectors typical; FSInfo
  signatures; FAT[1] clean-shutdown and hard-error bits.
- ACPI 6.5, [System Address Map Interfaces](https://uefi.org/specs/ACPI/6.5/15_System_Address_Map_Interfaces.html):
  INT 15h E820 protocol, 20/24-byte descriptors, extended attributes, address
  range types; usable memory is type 1 only.
- VESA, [VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf):
  `4F00h` controller info, `4F01h` mode info (ModeAttributes bit 7 = LFB
  available, `PhysBasePtr`, `LinBytesPerScanLine`), `4F02h` with bit 14 to
  select the linear model, `4F03h` read-back; VBE does not provide
  acceleration.
- Ralf Brown's Interrupt List (reference for firmware calls without a single
  vendor specification): [INT 13h AH=41h EDD check](https://www.ctyme.com/intr/rb-0706.htm),
  [INT 15h AX=2401h A20](https://www.ctyme.com/intr/rb-1336.htm),
  [INT 15h AX=E801h](https://www.ctyme.com/intr/rb-1739.htm),
  [INT 10h AX=4F15h BL=01h read EDID](https://www.ctyme.com/intr/rb-0308.htm),
  [INT 1Ah AX=B101h PCI BIOS](https://www.ctyme.com/intr/rb-2371.htm).
- Intel, [64 and IA-32 Architectures SDM, Vol. 3A](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html):
  Vol. 3A "Processor Management and Initialization" (mode switching) and
  "Paging" (32-bit paging), CR0.WP,
  PSE/PGE.
- [ELF specification (System V ABI, i386 supplement)](https://refspecs.linuxfoundation.org/elf/elf.pdf):
  `ET_EXEC`, `EM_386`, `PT_LOAD`, `p_paddr`/`p_vaddr`.
- SeaBIOS 1.16.3 [keyboard services](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/kbd.c)
  and [BIOS clock](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/clock.c)
  (F1-37 research, 2026-10-11): INT16 AH=01 polls without consuming,
  AH=00 consumes, and the BDA timer wraps daily at 18.2 Hz; comparison with
  `menu_getc`, `deadline_start` and `deadline_expired` supports reusing the
  existing keyboard/COM1 poll and restarting both tick and stalled-clock bounds.
- Repository facts: the 0.8 disk is an unpartitioned FAT16 volume of 262,144
  sectors whose boot sector reserves 73 sectors for Stage1
  (`src/boot/full_boot.asm`, `bpb_reserved_secs = 1 + 72`); Stage1 loads
  `CIUKIDOS.SYS` to `0x0900` (`full_stage1_loader.asm`). The 0.8 release
  history recorded T23 installs that failed with CHS and succeeded with EDD
  and with direct ATA writes (dev diary 2026-05-04), and a T23 VBE mode whose
  scanline query was malformed (commit `548920a`).

## Disk layout (mandatory from F0)

| LBA range | Content |
| --- | --- |
| 0 | MBR: boot code, disk signature, partition table |
| 1 – 1023 | `CIUKLDR` loader image (at most 511.5 KiB; fixed header with size and CRC32) |
| 1024 – 2047 | reserved, zero |
| 2048 – end | partition 1: type `0Ch` (FAT32 LBA), active, the system volume |

The FAT32 system volume:

- 512-byte sectors, 4 KiB clusters, 2 FATs, **160 reserved sectors**
  (`CIUKI_FAT_RESERVED_SECTORS` in `src/boot/ciukldr/disk.inc`, `FAT_RESERVED`
  in `scripts/build_image.py`): boot sector 0, FSInfo at sector 1, backup boot
  sector at 6 (its FSInfo copy at 7), the blackbox descriptor `CBB1` at sector
  8 and the 128-sector blackbox ring at sectors 32–159; root directory at
  cluster 2. (The earlier "32 reserved sectors" text was stale; corrected by
  f9-00 on 2026-10-21.)
- At least 65,525 data clusters, so a partition of at least about 270 MiB.
  The canonical image is 512 MiB (sparse on the host; compressed in releases).
  The 0.8 128 MiB size cannot be FAT32 with 4 KiB clusters.
- The partition boot sector (VBR) carries a valid FAT32 BPB. From F1 it MAY
  also carry boot code that loads `CIUKLDR` for chain-loading boot managers;
  F0 relies on the MBR path only.
- System files use 8.3-compatible names so the loader needs no LFN support:
  `\SYSTEM\VMM.ELF` (kernel), `\SYSTEM\BOOT.CFG` (plain-text boot options).
- Images are produced with `mkfs.fat -F 32` and `mtools` from the host build;
  the build MUST verify the volume with `fsck.fat -n` and check that no loader
  byte overlaps LBA 2048 or later.
- The installer (F1) writes the same layout to a physical disk, keeping any
  existing partitions only when the owner explicitly selects it.

## Loader (`CIUKLDR`, real mode, NASM)

The MBR relocates itself, verifies the loader header and CRC, and loads it
with INT 13h `AH=42h` after the `AH=41h` EDD check. CHS is used only when
EDD is absent, and then only within the first 1024 cylinders. Every canonical
image contains the same loader, including the probe selector; with no test
request the system boots normally. The loader MUST, in this order:

1. Set its stack below `0x7C00`, record the boot drive (`DL`) and the
   partition LBA.
2. Collect platform data, without failing when a source is absent: PCI BIOS
   presence and mechanism (`B101h`), the SMBIOS entry point
   (`F0000h–FFFFFh`; type 1 identifies QEMU, T23 and E500), EDD parameters for
   the boot drive (`AH=48h`), APM installation check (`5300h`, record only),
   the ACPI RSDP address (EBDA first KiB, then `E0000h–FFFFFh`, record only).
   Then, before any direct i8042 access: when the SMBIOS type 1
   manufacturer string reads `QEMU`, verify the fw_cfg `QEMU` signature at
   ports `510h`/`511h` and read and validate the test request
   `opt/it.alcybercloud.ciukios/test` through the file directory (physical
   machines never get fw_cfg port accesses). A valid `platform=e500` request
   sets `input_policy = 1` and flag bit 7; a valid `safe=1` request sets
   flag bit 0 (safe mode) as `BOOT.CFG` or the menu would. Unless bit 7 is
   already set, run the exact E500 PCI platform match before A20; success
   sets `input_policy = 1` and bit 14 (`CBI_F_INPUT_DETECTED`). Normal defaults
   to native unless the E500 platform match or an explicit request selects
   firmware; the kernel falls back to native when firmware fails (F0-37).
   Clear the complete boot-info block at loader entry, before discovery,
   requests, A20 and the menu, on both cold and warm boots. Preserve the
   incoming boot drive across clearing.
3. Enable A20: test the wrap-around first; try `INT 15h AX=2401h`, then the
   keyboard-controller output port (skipped on firmware-first input profiles
   unless separately qualified), then port `92h` (preserving bit 0). All
   controller waits are bounded. Stop with an error if the wrap-around test
   still fails. A20 stays enabled for the life of the system (guest A20 is
   virtual, `dos-dpmi-contract.md`).
4. Read the memory map with E820 (24-byte buffer, continuation in `EBX`,
   maximum 128 entries) and **normalize it before any load**: reject
   overflowing, zero-length, malformed or truncated maps; treat a 20-byte
   record as `ext = 1`; drop entries whose `ext` bit 0 is clear; resolve
   overlaps to the more restrictive type; round type-1 ranges inward to
   4 KiB. Missing or invalid E820 stops boot with an error. `E801h` and
   `INT 15h AH=88h` are recorded for diagnosis only, never used for
   allocation.
5. Read `BOOT.CFG`, then show a boot menu for 3 seconds (keyboard through
   `INT 16h`, and COM1 at 38400 8N1 with bounded polling when the port
   answers): Normal, Safe mode, Serial log on/off, and the probe selector
   defined in `f0-acceptance.md`. A QEMU test request was already collected
   in step 2 and is not read again; physical machines never get fw_cfg port
   accesses. BOOT.CFG may also provide a selector line, automatically accepted
   after this override window; N/S cancel the configured request (positive
   safe-mode sources still persist). A validated fw_cfg request outranks cfg
   and bypasses the menu. The loader emits L:SELECT_SOURCE=cfg|menu|fw_cfg.
   The validated UART base and divisor are passed to the kernel.
   S cancels the configured request, adds the safe flag, confirms it with
   `Safe mode; P for a probe, or wait` and `L:SAFE=1`, and restarts
   the bounded three-second menu window so P can enter a selector (without
   a `safe=1` suffix), L can toggle logging, and N or expiry boots with the
   safe flag preserved and `L:SELECT_SOURCE=menu`.
6. Select and set the video mode (below).
7. Load `VMM.ELF`: require `ELFCLASS32`, `ELFDATA2LSB`, `ET_EXEC`, `EM_386`.
   For each `PT_LOAD` segment, the whole extent `[p_paddr, p_paddr + p_memsz)`
   (BSS included) MUST lie inside `[0x00100000, 0x01000000)` and inside
   normalized allocatable RAM, without overlapping the loader, the boot
   information or another segment. Copy `p_filesz` bytes, zero the rest.
   Copies above 1 MiB use unreal mode (flat data segment), never
   `INT 15h AH=87h`.
8. `e_entry` is a **virtual** address. Find the executable `PT_LOAD` segment
   that contains it and compute the physical entry
   `p_paddr + (e_entry − p_vaddr)`; reject the image if no segment contains
   it. Fill `ciuki_boot_info`, mask both PICs, load a flat GDT, set `CR0.PE`,
   jump to the 32-bit stub and enter the kernel at the physical entry with
   `EAX = 0x4B554943` (`"CIUK"`) and `EBX` = physical address of the
   structure. Paging is off, interrupts disabled, the direction flag clear.
   The kernel's bootstrap stub uses physical addresses until it enables
   paging, then jumps to the high half.

Every loader failure prints a short code on screen and on COM1 and waits for
a key; it never boots a partially loaded kernel.

### Video mode selection

- Read controller info (`4F00h`, VBE 2.0+ signature) and every mode in its
  list (`4F01h`).
- Pitch and colour masks: with VBE 3.0 use `LinBytesPerScanLine` and the
  `Lin*MaskSize/FieldPosition` fields; with VBE 2.x use `BytesPerScanLine`
  and the ordinary mask fields.
- A mode is eligible only if: graphics, supported by hardware, LFB available
  (attribute bit 7), direct colour 32 or 24 bpp (16 and 8 bpp only as later
  fall-backs), pitch ≥ width × bytes per pixel, `pitch × height ≤
  TotalMemory × 65536`, a nonzero `PhysBasePtr` with no 32-bit overflow of
  `PhysBasePtr + pitch × height`, and valid, nonoverlapping colour masks.
  Modes failing these checks are logged and skipped (the T23
  malformed-scanline case).
- Preference: the mode named in `BOOT.CFG`; else 1024×768, then 800×600,
  then 640×480, each 32 then 24 bpp. Safe mode prefers 640×480.
- Set the mode with bit 14, read it back with `4F03h`, and re-read its mode
  info; a mismatch rejects the mode and tries the next one.
- If no mode qualifies, stay in text mode 3 and set the text flag; the
  kernel then uses the VGA text console and the serial log (D9).
- Read EDID block 0 with `4F15h BL=01h` after the mode is set; failure or a
  bad checksum is normal and recorded.

## `ciuki_boot_info` version 1 (frozen)

Little-endian, packed, 16-byte aligned, placed by the loader between
`0x00000500` and `0x00090000`. Firmware addresses inside it are opaque values
that the kernel validates before any use.
The kernel MUST check `magic`, `version == 1`, `size == 0x10F0`,
`e820_count ≤ 128`, `test_request_len ≤ 64` and every extent for overflow
**before** copying the structure into kernel memory, and before it
allocates or overwrites any memory below 1 MiB. Unassigned flag bits and
reserved fields MUST be zero and are rejected otherwise. An unsupported
version is rejected; a later version is a new layout with its own size.

| Offset | Field | Type | Meaning |
| --- | --- | --- | --- |
| `0x000` | `magic` | u32 | `0x31494243` (`"CBI1"`) |
| `0x004` | `version` | u16 | `1` |
| `0x006` | `size` | u16 | `0x10F0` |
| `0x008` | `flags` | u32 | bit 0 safe mode; 1 serial log selected; 2 EDID valid; 3 VBE controller info valid; 4 text mode (no LFB); 5 SMBIOS reports QEMU; 6 test request present; 7 input policy forced by validated QEMU fw_cfg `platform=e500` (requires bits 5 and 6, `input_policy = 1` and the matching selector; zero otherwise); bits 8–10 A20 method (1 already on, 2 `INT 15h`, 3 keyboard controller, 4 port `92h`); 11 boot log on screen (menu `L`, amendment 2026-10-12); 12 high-volume device/VM diagnostics (accepted fw_cfg selector, amendment 2026-10-15); 13 hardware check page (menu `H`); 14 input policy selected by the loader's E500 platform match (`CBI_F_INPUT_DETECTED`, F0-37) |
| `0x00C` | `boot_drive` | u8 | BIOS drive number |
| `0x00D` | `memmap_source` | u8 | `1` = E820 (the only accepted value) |
| `0x00E` | `input_policy` | u8 | `0` native i8042 (default), `1` firmware-first from the E500 platform match or explicit request; effective kernel backend may fall back (F0-37) |
| `0x00F` | `uart_state` | u8 | loader UART result: 0 unknown (older loader), 1 OK, 2 BDA COM1 not 3F8h, 3 scratch failure, 4 LSR FFh, 5 divisor read-back failure, 6 disabled by THRE timeout, 7 disabled by character budget (F0-38) |
| `0x010` | `partition_lba` | u32 | FAT32 partition start |
| `0x014` | `loader_start`, `loader_end` | u32 × 2 | physical extent, reclaimable after copy |
| `0x01C` | `kernel_start`, `kernel_end` | u32 × 2 | physical extent of all loaded segments |
| `0x024` | `kernel_entry_phys` | u32 | translated entry (step 8) |
| `0x028` | `e820_count` | u32 | entries used in `e820[]` |
| `0x02C` | `e801_low_kib`, `e801_high_64k`, `int88_kib` | u32 × 3 | diagnostic only |
| `0x038` | `uart_base`, `uart_divisor` | u32 × 2 | validated COM port and divisor, `0` when absent |
| `0x040` | `pci_bios` | u32 | bit 0 present; bits 8–15 mechanism byte (`AL`); bits 16–23 last bus |
| `0x044` | `apm` | u32 | BCD version in bits 0–15, bits 16–31 zero; `0` when absent |
| `0x048` | `acpi_rsdp_phys`, `smbios_entry_phys` | u32 × 2 | opaque, `0` when absent |
| `0x050` | `fb_phys`, `fb_pitch` | u32 × 2 | active framebuffer (`0` in text mode) |
| `0x058` | `fb_width`, `fb_height` | u16 × 2 | pixels |
| `0x05C` | `fb_bpp` | u8 | bits per pixel |
| `0x05D` | `fb_red_size`, `fb_red_pos`, `fb_green_size`, `fb_green_pos`, `fb_blue_size`, `fb_blue_pos`, `fb_rsvd_size` | u8 × 7 | colour masks from step 6 |
| `0x064` | `vbe_mode` | u16 | active mode number (`0` in text mode) |
| `0x066` | `test_request_len` | u16 | `0`–`64` |
| `0x068` | `test_request` | char × 64 | ordinary selector grammar of `f0-acceptance.md` plus the cfg-only sweep/cursor grammar above, not NUL-terminated |
| `0x0A8` | `options` | char × 128 | `BOOT.CFG` options, NUL-terminated |
| `0x128` | `edid` | u8 × 128 | valid only with flag bit 2 |
| `0x1A8` | `edd` | u8 × 66 | `AH=48h` result for the boot drive |
| `0x1EA` | `reserved1` | u8 × 6 | `0` |
| `0x1F0` | `vbe_ctrl` | u8 × 512 | `4F00h` copy |
| `0x3F0` | `vbe_mode_info` | u8 × 256 | `4F01h` copy of the active mode |
| `0x4F0` | `e820` | 128 × 24 bytes | normalized map: base u64, length u64, type u32, ext u32 |

### UART diagnosis and recovery (F0-38)

F0-38 UART diagnosis and recovery: `uart_state` describes only the loader;
the kernel preserves it even after recovery. Loader timeout/budget disable
clears `uart_base`, `uart_divisor` and `CBI_F_SERIAL_LOG`. When the state is
not 1, the kernel independently probes 3F8h at divisor 3 (38400 8N1) using
reversible SCR patterns, LSR presence, both divisor bytes and a bounded THRE
check. Successful recovery publishes the effective port/divisor and enables
the serial flag; a failed kernel probe clears those runtime fields. The
original loader fields and kernel probe result are logged at boot, and the
H-page absence detail includes both result codes. Unknown state 0 keeps old
v1/v2 loaders compatible. Research and the kernel result-code table are in
[F0-38 UART validation](../validation/f0-38-loader-uart.md).

### BOOT.CFG selector and cursor (F1-28)

The file remains <=127 ASCII bytes without NUL; ordinary `safe`, `serial` and
`mode` tokens retain their existing semantics. At most one `probe=` line is
allowed. It occupies its entire line (CRLF or LF), without trailing spaces:

```text
probe=(f[012]:<probe|all|sweep>|all:sweep) run=<8hex> [step=<0..63> [state=<8hex>]]
```

`all` remains F0/F1 only. `step` and `state` are internal sweep cursor suffixes,
invalid on ordinary probes. Sweeps enter only via BOOT.CFG, including QEMU
(overlays); menu and fw_cfg retain their ordinary selector grammar. No cfg
selector accepts `platform`, selector `safe=1`, or `server` suffixes.
The request after `probe=` stays <=64 bytes. The optional state word preserves
six-bit passed/failed/not_run counters in bits 0..5/6..11/12..17 and a pending
completion bit 18. Reserved bits must be zero. Before a step, the durable
cursor advances by one and provisionally counts it as not_run. Completion
replaces that provisional count; a reset without completion retains not_run.
This extra state is necessary for truthful totals after reset/panic, which
cannot be recovered from an in-memory accumulator or a step number alone.
No boot-info ABI bits or fields are added.

### BOOT.CFG `setup=1` (f9-01, Setup CD)

`setup=1` is a lead-reserved token for the Setup CD's boot image only
(`docs/design/cd-setup-plan.md` sections 3.2 and 8):

- Loader: accepted as an ordinary 7-byte token and passed through unchanged
  in `options` (no flag, no other behaviour). Following lead decision O2,
  the token is in f0-54's exact option table after `usbscan=0` and
  `ecpoll=0|1`. It fits the existing 48-sector extent; malformed variants
  are rejected with `selection_error`.
- Kernel: `setup=1` in `options` selects Setup mode unless the boot carries
  `CBI_F_TEST_REQUEST` (`src/kernel/include/ciuki/setup_mode.h`): the
  storage layer starts read-only (no writer task, write enable, disk log,
  pagefile or black box; ATA volumes from `E:`), `C:` is the boot CD's
  El Torito image through `cdview`, `D:` its ISO 9660 tree, and the
  supervisor spawns `/Programs/setup` instead of the desktop.
- Never written to an installed disk: the installed `BOOT.CFG` never
  contains `setup=1`, and the disk image's `BOOT.CFG` must not carry it
  (`scripts/build_cd.py` refuses one that does).

## Physical memory ownership

- Usable pages: type 1 entries of the normalized map in `ciuki_boot_info`
  (loader step 4). Types 2, 3 (ACPI reclaim), 4 (NVS) and unknown types are
  never allocated in F0–F4.
- Reserved in addition: the kernel image, `ciuki_boot_info` until copied, the
  loader until copied, kernel page tables, any framebuffer or MMIO range that
  overlaps RAM, and every page below 1 MiB.
- The first MiB: page 0 (IVT and BDA), the EBDA (segment from BDA `40Eh`,
  checked against `INT 12h`) and `A0000h–FFFFFh` are preserved for the BIOS
  call path (`device-firmware-ownership.md`). Physical `10000h–1FFFFh` is the
  fixed BIOS-call scratch area. The remaining conventional pages form the
  LOW zone, used only for ISA DMA bounce buffers and BIOS-call buffers.
- Zones: LOW (< 1 MiB), DMA (< 16 MiB, contiguous allocations, no 64 KiB
  boundary crossing for ISA), NORMAL. A bitmap allocator (one bit per page)
  with per-zone free counts; contiguous requests search the DMA zone only.
- DOS VMs never use physical low memory for their conventional memory: their
  first MiB is ordinary pages mapped at linear 0 in their own address space.
- Exhaustion returns an error to the caller; the kernel never panics on a
  failed allocation outside early boot (F0 criterion).

## Virtual layout

| Range | Use |
| --- | --- |
| `00000000–BFFFFFFF` | per address space: native process or DOS VM (`execution-abi.md`, `dos-dpmi-contract.md`) |
| `C0000000–EFFFFFFF` | direct map of physical RAM from 0 (up to 768 MiB); kernel image at `C0100000` |
| `F0000000–FF7FFFFF` | kernel virtual allocations: framebuffer and MMIO mappings, kernel stacks with guard pages, vmalloc |
| `FF800000–FFBFFFFF` | reserved, unmapped |
| `FFC00000–FFFFFFFF` | recursive page-directory window |

- Kernel page-directory entries 768–1022 point to page tables allocated at
  boot and shared by every address space, so kernel mappings never need to
  be copied after boot. Entry 1023 is per address space: it points to that
  address space's own directory (recursive window), is supervisor-only, and
  is excluded from mapping-equality checks.
- Kernel PDEs 768–1022 are created with the accessed flag already set
  (f6-21b, 2026-10-22). The processor sets the accessed flag of every
  paging-structure entry it uses in the directory that CR3 names, and the
  dirty flag only in the leaf entry
  ([Intel SDM Vol. 3A 4.8, as quoted on LKML](https://lkml.iu.edu/hypermail/linux/kernel/2103.1/08629.html)).
  A directory copied before a kernel task first touched a 4 MiB region would
  otherwise differ from the kernel directory in that bit only. On QEMU
  (image 8af310c2) the isolation probe's second process zeroed its data page
  at 28 MiB, the first page of PDE 775, after both clones, and reported
  `shared_kernel_errors=1`. Linux presets the same flag in kernel table
  entries (`_KERNPG_TABLE`,
  [pgtable_types.h v6.12](https://github.com/torvalds/linux/blob/v6.12/arch/x86/include/asm/pgtable_types.h)).
  Kernel PDEs are therefore bit-identical in every directory for the whole
  boot; the working-set sampler clears accessed bits only in user PTEs.
  Host regression: `tests/host/kernel_pde_test.c`.
- 4 MiB PSE pages MAY be used, when CPUID reports PSE, only for direct-map
  ranges whose pages all share the same permissions and cache attributes.
  The kernel image (read-only text and data), guard pages and MMIO always
  use 4 KiB pages. PGE MAY mark kernel pages global.
  fx-tlb (2026-11-02, [validation](../validation/fx-tlb.md)): `vmm_init`
  maps a 4 MiB direct-map block with one PDE (A and D preset, so it stays
  bit-identical in every directory) only when CPUID reports PSE, the block
  lies at or above 4 MiB, every byte is E820 RAM with no other descriptor in
  it, no framebuffer overlaps it, the MTRRs give it one memory type, and it
  is wholly outside the read-only image range (or wholly inside it, then
  read-only). Other blocks, the image's mixed blocks, stacks and MMIO keep
  4 KiB entries. When CPUID reports PGE, every kernel leaf carries G and
  CR4.PGE is set after the CR3 load; no user entry is ever global. Kernel
  leaves change only through `kmap`/`kunmap` (INVLPG) and the MTRR sequence
  (PGE toggle); 4 MiB pages never change after boot. The boot record
  `[mm] tlb` states the result.
- Kernel pages are supervisor-only; `CR0.WP = 1`; kernel text and read-only
  data are mapped read-only.
- RAM above 768 MiB is ignored and logged in F0–F4 (the targets have at most
  1 GiB; T23 and E500 maximum RAM is an open question).
- MMIO and framebuffer mappings use cache-disable or write-combining only as
  allowed in `device-firmware-ownership.md`.

## Early kernel sequence

1. The entry stub (physical addresses) builds a temporary page directory that
   identity-maps the first 16 MiB and maps it again at `0xC0000000`. This
   covers every loaded segment (all inside the 16 MiB load window), the boot
   information, the loader stack and the stub. It then enables paging and
   jumps to the high-half address.
2. Validate the handoff address, the header and all bounds of
   `ciuki_boot_info` before copying it; then initialise early serial and the
   crash screen (text or LFB).
3. Build the physical allocator from the E820 copy and the reservations
   above; log usable and reserved totals per zone.
4. Build the final kernel page tables, remove the identity map, reclaim the
   loader pages.

## Memory budget at 128 MiB (targets to be measured in F0/F1)

| Item | Target |
| --- | --- |
| Kernel image (F0 / F4) | ≤ 512 KiB / ≤ 2 MiB |
| Kernel page tables and allocator bitmap | ≤ 1.5 MiB |
| Kernel heap at boot | ≤ 4 MiB |
| Block cache (F1, adjustable) | 8 MiB default |
| Desktop back buffer at 1024×768×32 (F2) | 3 MiB |
| One DOS VM (F3, `dos-dpmi-contract.md`) | default resident cap 48 MiB (f3-47 Amendment 2): ≤ 24 MiB XMS/EMS/DPMI pool, ≤ 16 MiB private disk cache, ≤ 8 MiB low memory, tables and device state |
| Uncommitted host headroom kept by VM admission | 32 MiB |
| Available for processes and VMs, before VM reservations and headroom | ≥ 100 MiB |

These are targets, not measurements. The F0 boot log MUST print the measured
values, and any later change to a target needs a measurement on QEMU at
128 MiB and on one physical laptop (AGENTS.md).

## Acceptance tests

- T1 static: the built image has an MBR with one active `0Ch` partition at
  LBA 2048, `fsck.fat -n` passes, FAT32 cluster count ≥ 65,525, `BkBootSec`
  6, the loader fits before LBA 1024 and its CRC matches; a host unit test
  checks the `ciuki_boot_info` offsets and size above.
- F0 probe `bootinfo` (`f0-acceptance.md`): the kernel validates the real
  structure and rejects synthetic copies with a bad version, size, count or
  overflowing extents; it prints the E820 entries, usable and reserved totals
  per zone, kernel extent and video mode. QEMU at 128 MiB and 256 MiB, T23,
  E500.
- F0 probe `allocator`: exhaustion fails cleanly and 100 mixed
  allocation/free cycles restore the free counts; no reserved page is ever
  returned.
- `boot` subcase "video fallback": QEMU with `-vga none` reaches `READY`
  with the text flag set; evidence is the serial log (no VGA text output is
  assumed).
- Loader error paths (bad CRC, missing `VMM.ELF`, segment outside the load
  window, entry outside every executable segment, invalid E820) stop with
  their codes on COM1 (QEMU only).

## Open questions

- Maximum installable RAM on the T23 and E500, and whether any E820 entry on
  either laptop is above 768 MiB. Evidence: E820 dumps from both machines
  with maximum RAM fitted.
- Whether both laptops boot from an MBR whose partition starts at LBA 2048
  (older BIOSes sometimes expect CHS-aligned partitions). Evidence: a boot of
  the F0 image on each laptop.
- Whether the T23 and E500 firmware expose COM1 for the loader menu and log.
  Covered by `f0-acceptance.md`.
- CD boot (El Torito no-emulation, ISO9660) is deferred to F4; its loader
  variant is specified then.

## Interfaces required from other contracts

- `device-firmware-ownership.md`: the BIOS-call path that uses the preserved
  first-MiB areas and the scratch area; MMIO cache attributes.
- `execution-abi.md`: the per-address-space layout below `0xC0000000` and
  kernel stack sizes.
- `dos-dpmi-contract.md`: the VM layout at linear 0 and the A20/HMA policy.
- `f0-acceptance.md`: probe names and the probe selector in the boot menu.

## Amendment 2026-10-12: quiet normal boot

- Flag bit 11 (`CBI_F_VERBOSE`) is defined: the menu `L` key sets it (and
  still toggles bit 1). `CBI_F_DEFINED_MASK` becomes `0x00000FFF`; layout,
  size and version are unchanged.
- With no test request and no safe flag at menu time, the loader clears the
  text screen and writes only `S for safe mode, L for log` on
  row 24 (`INT 10h AH=13h`); `SELECT_READY`, the menu text, provenance and
  `L:VBE_SKIP` lines go to COM1 only. `S`, `L`, `P` and every fatal error
  switch screen output back on. Test-request and safe boots print as before.
- The loader image is fixed at 24576 bytes (assembly-time check). The 1 KiB
  video ranking table moved out of the file into scratch directly after it;
  `loader_end` covers it (`0x26400`), so the reported loader extent still
  contains every byte the loader writes.
- On such a boot the kernel draws the Ciuki photograph splash instead of
  clearing the framebuffer, draws no console line until the desktop takes
  the display, and draws the history on a panic, double fault, desktop
  failure or a 120 s watchdog. See `docs/boot.md`.


### Amendment 2026-10-15: diagnostic verbosity

Bit 12 (`CBI_F_DIAG_VERBOSE`) selects UHCI schedule dumps, HID poll/pipe
traces, VM performance samples and recurring accelerator summaries. An accepted
fw_cfg test selector sets it. Ordinary hardware boots, BOOT.CFG selectors and
the screen-log `L` choice leave it clear. `CBI_F_DEFINED_MASK` is now
`0x00001FFF`; the handoff version, size and offsets remain unchanged. Existing
selector strings and suite predicates remain valid. See
[F0-22 research and validation](../validation/f0-22-hardware-log-cost-and-timer-gaps.md).

### f1-23 amendment: bootinfo version 2 display extension

The v1 prefix and offsets above remain frozen. A v2 handoff has version=2,
size=0x1344 and a tagged DISP block at 0x10F0, described in the
[f1-23 acceptance amendment](f1-acceptance.md#amendment-f1-23--display-inventory-and-runtime-vbe-modes-2026-10-12).
The validator accepts exactly v1/0x10F0 or v2/0x1344. The kernel zeroes its
private copy and copies only the declared validated size, so a v1 allocation
never requires extension bytes. Unknown versions/tags/sizes are refused.
OEM strings and the bounded mode inventory are copied values, never live
firmware pointers. This amendment supersedes the earlier version-1-only check.

### fx-isosata amendment: boot disk identity (2026-12-14)

The current loader emits version 4, size `0x1964`. Versions 1, 2 and 3
(`0x1954`) remain accepted with their original extents. The v3 prefix stays
unchanged. Four little-endian dwords are appended: `disk_id_tag` at `0x1954`
(`CBID`, `0x44494243`), `disk_signature` at `0x1958` (MBR offset 440),
`volume_id` at `0x195C` (BPB offset 67 for FAT32, 39 for FAT16), and `partition_count` at
`0x1960` (MBR first primary count). Existing `partition_lba` supplies the
start. The loader reads these through the incoming BIOS DL after resize
replay, so a BIOS boot-order change cannot turn them into an ATA slot.
The kernel resolves one unique matching disk/extent before mounting or
starting disk services. Missing or duplicate identity leaves C: unbound;
it never falls back to slot 0 for a v4 identity. Older loaders retain the
existing slot-0 policy. See `docs/validation/fx-isosata.md` for sources.

### fx-edid amendment: bootinfo version 3 (2026-11-13)

The v1 prefix remains frozen. The current loader emits version 3, size
`0x1954`. The validator also accepts the original v1/`0x10F0` and
v2/`0x1344` allocations without reading past their declared size. The v3 DISP
block at `0x10F0` is 1748 bytes: the existing 212-byte controller prefix and
128 twelve-byte mode records. It includes validated linear indexed 8-bit and
direct-colour 15/16/24/32-bit BIOS modes, within 320x200 through 2048x2048 and
the BIOS VRAM extent. The actual boot mode retains a slot in a full table.

| Offset | Field | Meaning |
| --- | --- | --- |
| `0x17C4` | `edid_blocks`, u32 | 0–4 copied checksum-valid blocks |
| `0x17C8` | `edid_port`, u32 | successful VBE/DDC controller unit, 0–3 |
| `0x17CC` | `edid_extensions`, 3 × 128 bytes | blocks 1–3, base stays at `0x128` |
| `0x194C` | `panel_width`, u16 | panel identification, zero if unknown |
| `0x194E` | `panel_height`, u16 | panel identification, zero if unknown |
| `0x1950` | `panel_source`, u32 | 0 unknown, 1 VBE/FP, 2 Savage, 3 NeoMagic |

The kernel probes active panel registers after PCI discovery and before drivers
claim VGA. It restores index latches and register locks. VBE/FP identifies an
internal panel but does not establish active output routing; only confirmed
active-panel state permits dimension-based scaling limits. The ACPICA worker
can supply a copied `_DDC` buffer after EC/power service initialization. Raw
firmware pointers never escape either source. Missing or truncated EDID is
reported explicitly; register discovery does not set the EDID-valid flag.

The module-versioned display and monitor query records are version 2 (1764 and
3796 bytes). All native SDK clients must be rebuilt together. They expose 128
hardware modes and 128 decoded monitor timing tuples. Boot selection remains
direct colour first, with indexed 8-bit as a fallback; 15-bit stays a DOS format.
The indexed desktop uses a fixed RGB332 palette installed through VBE 09h.
The DirectDraw backend record also holds 128 modes; USER and DirectDraw
enumerate each detected size at the composed presenter's 8/16/32-bit formats.

DOS VBE reserves IDs `140h–1FFh` for 48 detected resolutions at 8/15/16/32 bpp.
The boot desktop resolution is first, ensuring Quake can enumerate its indexed
version even if the physical BIOS lists only direct colour. Exact hardware
counterparts retain their BIOS ID privately; other formats use the VM buffer
and window presenter. Native register programmers retain their existing mode
admissions. One lazy buffer covers the larger of the admitted frame inventory and the
BIOS-reported VRAM, rounded to 64 KiB (at least the previous 1 MiB), with
the existing 16 MiB ceiling. DOS VBE page counts round each frame to 64 KiB.
Full-screen DOS VBE uses the exact physical BIOS tuple; offscreen access
requires a separate registry claim next to the stopped desktop framebuffer.
If that claim conflicts, only the already-owned extent is reported.
See [DOS VBE validation](../validation/fx-dosvesa.md) for CRTC, retrace and
retained-state semantics.
The existing VM memory commitment and allocation failures govern admission.
No global RAM limit or physical memory reservation is raised.

Source decisions and host evidence are recorded in
[`docs/validation/fx-edid.md`](../validation/fx-edid.md). This amendment is
implemented for lead review; hardware acceptance remains the lead's work.

## f0-26: explicit hardware check selection

Flag bit 13 (`CBI_F_HW_CHECK`) selects the H boot-menu diagnostic page.
The defined mask is `0x00003FFF`; structure version, size and offsets stay
unchanged. H cancels a configured probe selector, preserves positive safe-mode
sources, enables the text console and enters the bounded hardware checks
instead of the desktop. See [hardware-check.md](hardware-check.md).

The 512-byte ELF segment bounce buffer moves to loader BSS after the existing
selector scratch. Each read initializes `copy_count` bytes before the copy
loop consumes exactly those bytes. The loader stays 48 sectors with either
the default or release version string; its page-rounded reservation is
unchanged. The menu model and both assembled extents are host-tested.

## f0-37 review amendment: detected E500 input policy

Flag bit 14 (`CBI_F_INPUT_DETECTED`) records the loader's exact E500 platform
match, independently of bit 7's validated fw_cfg override. The defined mask
is `0x00007FFF`; structure version, size and offsets stay unchanged. Normal
defaults to native unless the E500 platform match or an explicit request
selects firmware; the kernel falls back to native when firmware fails.
Safe mode also selects firmware first. Policy 1 without forced, detected or
safe flags is logged as an unknown source and treated as native. See the
[input activation amendment](hardware-check.md#f0-37-input-activation-and-ebda-2026-10-16)
for the PCI BIOS sources and fallback order.

## F0-40 loader progress trail

The fixed 48-sector loader now exposes short menu/video/ELF/handoff tokens
on both screen and available UART. Cooperative deadlines cover loader loops
and returning BIOS calls, with a separate finite poll budget for a stopped
BDA clock. Optional video falls back to text; a timed-out partial ELF stops
visibly and never waits for a key or transfers control to the kernel.

An optional private `CLDRPRG1` trail occupies the file's last 32 bytes;
boot_info v1/v2 and the public ABI stay unchanged. The kernel validates and
replays its stage masks through protected `klog` before loader-memory reclaim.
The sector scratch buffer moves after `cfg_buffer` in reported loader BSS;
all 512 bytes are initialized by a successful BIOS read before use. Fixed
file size and the page-rounded reservation are preserved. The format,
deadlines, assembled tests and limits (including nonreturning BIOS calls
and pre-kernel disk persistence) are in the
[F0-40 audit](../validation/f0-40-reliability-audit.md#loader-trail-and-limits).

## f0-54: loader byte budget

The ELF program-header scratch (`ph_table`, at most 32 × 32 bytes) shares
the raw E820 buffer (`raw_map`, 128 × 24 bytes), which only `memory_collect`
uses before A20, the FAT mount and the menu; later RAM checks read the
normalized `boot_info.e820` array. `elf_load` fills every program-header
byte it reads. Ordering invariant (accepted by the lead, 2026-10-21):
`raw_map` is dead once `memory_collect` returns, and `elf_load` stays after
it; code that reads or writes `raw_map` after `memory_collect`, or a
program-header read before it, must first give `ph_table` its own buffer
again. An assembly-time check keeps `MAX_PH * 32` within `raw_map`.
The file stays 48 sectors; `loader_end` (`0x26841`) and the
page-rounded reservation are unchanged. `scripts/loader_budget.py` reports
the bytes per section and the free tail, and the size test requires at
least 512 free bytes. See the
[f0-54 record](../validation/f0-54-loader-budget.md).

## G14 amendment: Startup menu, boot status and loader scratch (2026-10-24)

Boot flag bits 15–22 and 24–31 are defined (`CBI_F_BOOT_FAILED`,
`CBI_F_STEP`, `CBI_F_CMD_ONLY`, `CBI_F_SAFE_STORAGE`, `CBI_F_SCANDISK`,
`CBI_F_SCANDISK_SKIP`, `CBI_F_SCANDISK_THOROUGH`, `CBI_F_MENU_SHOWN`, and
the skipped driver classes); the defined mask becomes `0xFF7FFFFF`.
Structure version, size and offsets are unchanged. The loader reads and
writes partition sector 9 (the `CBS1` boot-status record, byte 4 only)
through INT 13h; a failed write is ignored. The 4 KiB `cluster` buffer
moves to loader BSS after `sector`, so `loader_end` is `0x27841` (was
`0x26841`); the fixed file stays 48 sectors with 2,967 free bytes. The
menu stage's progress deadline is 5 minutes. Details:
[startup-recovery](startup-recovery.md).

## fx-vbefull amendment: firmware VBE mode information capture (2026-11-26)

The loader keeps the video BIOS's complete answers for the DOS VM, which
gives them to DOS programs from a window before the full screen that a VESA
mode set enters ([fx-vbefull record](../validation/fx-vbefull.md)).
A third scratch segment follows the converter index and the G30B profile
bytes: `VBE_CAPTURE_SEG` = (`LOAD_BASE` + `1E000h`) >> 4, physical
`3E000h`..`4603Fh`. `display_mode_copy` writes the 256-byte ModeInfoBlock
(VBE Function 01h) of each display-table entry at entry index × 256, in the
same step as its 12-byte record, so every entry below `mode_count` has its
block and the scratch needs no fill. `display_controller_copy` writes the
VbeInfoBlock's OemProductRev string (sanitised and truncated like the other
three strings, then terminated) at offset `8000h`, the one string
`ciuki_boot_info` has no field for. `loader_end` becomes `0x46040`
(relative extent `1E000h` + 128 × 256 + 64); an assembly-time check keeps it
below `80000h`. The fixed file stays 48 sectors (567 free bytes, 48 used by
the capture code); `ciuki_boot_info` (structure, version, size, offsets) is
unchanged.

`dosboot_enter` stages a DOS kernel at `40000h`..`61000h`, which overlaps the
capture, but it runs before `video_select` and does not return, so the
capture is written only on the kernel path. `kmain` copies it
(`core/vbe_firmware.c`) right after the loader progress trail, before
`pmm_init`, when the reported extent covers it; a shorter extent (an older
loader) leaves the DOS VM with the table entries only. The kernel accepts a
block only when it passes the loader's own admission for the table entry of
the same index (supported colour graphics, one plane, size, depth, memory
model, pitch, linear flag and buffer, green mask size); the revision string
only when it is printable ASCII with a terminator.
