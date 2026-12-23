# fx-hlperf4 · Commit, cached file calls and Savage submission

## Evidence and implementation choices

The Windows 98 Resource Kit, chapter 26, distinguishes dynamic swap size
and usage (`wrkc26_3.htm`, `wrkc26_9.htm`), describes VFAT's path and
name caches (`wrkc26_4.htm`) and explains VCACHE reuse (`wrkc26_10.htm`).
Microsoft [KB 223294](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/223294)
describes asynchronous swap writes when VFAT is quiet. These sources give
no per-call time guarantee or exact allocation threshold.

* Boot 200 spent 10.1 seconds extending a store with zero pages used.
  Charge against the same disk-bounded growth available to resource status.
  Keep the published-slot ledger separate. Only page-out pressure triggers
  runtime allocation. The manager samples space again, respects the disk
  reserve, and publishes only durable, mapped slots. Lost disk space can
  reduce subsequent admission. A failed write must preserve the resident data.
* [CreateFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea),
  [ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)
  and [SetFilePointer](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfilepointer)
  require sharing, byte-lock and shared-position semantics. Keep the existing
  generation-checked FAT cursor and reader admission. Reduce copies and
  allocations inside these checks.
  [FindFirstFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfilea)
  matches both name forms. Preserve the directory search, including its cursor
  and view rules, and reauthorize the parent for every search.
  [DeleteFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-deletefilea)
  retains the last-close rule. Keep the writer turn, identity and policy checks.
* [Linux v6.1.100 Savage DRM](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage?h=v6.1.100)
  is pinned in `third_party/linux-savage-drm/UPSTREAM.json`. In
  `savage_state.c`, `savage_bci_cmdbuf` copies the input and dispatches draws.
  `savage_bci.c` implements fake DMA over PIO. CiukiOS already stages each
  referenced range once. Optimize repeated work inside that walk and the
  copy of verified vertices to fake DMA. Preserve the stricter index,
  position, finite-value, clip, target and texture checks and fence ordering.
  514.12 counts all DRM kinds, including transfers and presentation.

The host file fixture uses synthetic data. The Savage replay measures CPU
with a ready FIFO. Neither reproduces the trial disk, GPU or P6 timing.

Both the Win32 file relay and the DRM stage copy resolve mapped user pages.
The resolver harvests accessed and dirty bits, then republishes translations
to all aliases. On an identical entry it used to write the same bits, charge
a zero mapping delta and invalidate the TLB. Follow the
[Intel SDM, vol. 3A §4.10.4](https://cdrdv2-public.intel.com/843836/325384-sdm-vol-3abcd-dec-24.pdf#page=159)
and the [Linux TLB interface](https://www.kernel.org/doc/html/latest/core-api/cachetlb.html).
Skip that publication only for bit-for-bit equality after harvesting A/D.
Changes to a frame, permissions or software flags still follow the full path.

For the linear card texture heap keep the write-combined upload, drain,
device liveness probe, idle barrier and stale page handling. In the uncached
fallback move one dword at a time through the owner's existing device
accessors, with a fixed-width RAM copy. See the [Linux device I/O rules](https://docs.kernel.org/driver-api/device-io.html)
and the pinned Savage first-open mapping in `savage_bci.c`.

## Round 2 pager policy

The Windows 98 Resource Kit (`wrkc26_3.htm`, `wrkc26_9.htm`) ties resizing
to demand and disk space and tracks current size separately from use.
[Microsoft KB 223294](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/223294)
describes the VFAT asynchronous page-out path.
[VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc)
distinguishes the commit charge from allocating a frame on first access.
The following thresholds and retry bounds are CiukiOS policy.

* The first implementation required free RAM after a disk reservation
  and stopped trying when both zones ran dry. Reserve seven metadata
  frames (28 KiB) in the pager, limit each reservation to maps in hand
  and publish one urgent extent before batching the remaining deficit.
  A metadata shortage retries without the disk backoff. While growth is
  ready or running, pause the committed fault's five-second reclaim
  budget, with a 30-second limit on the frame wait.
* The former 1,024-slot threshold could be below the floor for keeping
  clean swap copies. Wake that many slots **above** the floor, and protect
  the same margin during shrink. A commitment alone still cannot grow
  the store.
* An idle trim used to invalidate the whole growable allowance. Keep
  the last ceiling through the trim, then resample the volume immediately.
  An inexact free count still contributes zero until a fresh exact sample.

## Round 3 storage and retry policy

The Resource Kit, chapter 26 (`wrkc26_3.htm` and `wrkc26_9.htm`), treats
swap size and use separately. [Microsoft KB 223294](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/223294)
describes asynchronous writes during VFAT idle time. Leave the growth
margin and a full batch for mandatory writes when scheduling idle copies.

* The pager's map frames cannot fund the FAT mutation that precedes a
  map. Follow the [Linux memory pool allocation rule](https://www.kernel.org/doc/html/latest/core-api/mm-api.html#c.mempool_alloc)
  of trying the normal allocator first. Keep 13 additional pages (52 KiB)
  charged to the pager for one private FAT transaction, including lazy
  read copies. File size and space are snapshots. The physical map walk
  uses a stack sector and the existing cache. A cold read can fall back
  to demand I/O if the optional contiguous read-ahead buffer fails.
* [Linux FAT truncation](https://codebrowser.dev/linux/linux/fs/fat/file.c.html#373)
  detaches the tail before [freeing its clusters](https://codebrowser.dev/linux/linux/fs/fat/fatent.c.html#554).
  CiukiOS publishes the shorter length and releases clusters in separate
  1 MiB steps. A late error cannot restore ownership. Retire the entire
  unused map even on failure and require a fresh grow and map before reuse.
* A missing map frame needs only a worker sleep. A backend allocation
  failure can follow real I/O. Delay the next attempt by one second while
  preserving growable commit and the bounded wait for faults under slot
  pressure. A backend ENOMEM or EAGAIN (a FAT transaction can return
  -FS_EAGAIN when the volume moved under it) takes the same one-second
  delay; the missing-map case uses a private code that no backend can
  return (review r3 finding 1). Other disk failures retain the 30-second
  backoff.

## Host results against `08f83402e`

The M4 base and Round 1 page-out counts come from the review of
`e251197f8`. Round 3 reproduced the Round 2 page-outs, clean discards,
page-ins, peak extents and commit waits. All three profiles passed the
+2% page-out limit.

| RAM | Page-outs, base | Round 1 | Rounds 2 and 3 | Change vs base | Clean discards | Page-ins | Peak extents | Commit waits |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 128 MiB | 12,253 | 14,451 | 12,250 | −0.02% | 8,189 | 12,118 | 4 | 0 |
| 256 MiB | 13,886 | 17,200 | 13,873 | −0.09% | 7,774 | 13,392 | 5 | 0 |
| 512 MiB | 17,035 | 17,834 | 17,042 | +0.04% | 6,987 | 15,702 | 6 | 0 |

The base peaked at five extents on every profile. At 512 MiB preserving
clean copies took an extra 16 MiB of backing at peak. All three runs
returned to one extent after idle shrink.

* The simulated 192 MiB commit burst without paging previously had two
  growths, 626 ms waiting and 13 late admissions. All three counts fell to
  zero. The full-disk case verified all 5,119 pages. The Round 2 pager
  run passed 38,756,950 checks and Round 3 passed 38,866,568.
* With both zones empty, the pool supplied one urgent map and six more
  on the next step. An empty pool retried when one frame returned.
  Losing the last free frame during reservation preserved the disk
  allowance on ENOMEM and allowed every map to publish on retry.
* A committed fault facing a 20-extent deficit got a frame after 8,000 ms
  of modeled growth. Separate stalled runs reached the ordinary 5,000 ms
  and growth-pending 30,000 ms limits. Admission for physical headroom
  plus 4,096 pages succeeded immediately after successive trims. The
  partial-maximum and inexact free-count checks passed.
* With all host page allocations refused after open, the production FAT32
  adapter grew, reserved, mapped and trimmed successfully. In the control
  without the fallback, allocation 118 failed during a 32 to 16 MiB trim.
  The visible size reached 18 MiB and 13 MiB of clusters had been freed.
  A fresh grow restored the extent and `fsck.fat -n` passed. In the pager
  model no free slot mapped a released sector after the failed trim.
* Persistent backend ENOMEM went from 100 to one attempt in one second
  and from 3,000 to 30 attempts during a 30-second committed fault.
  The 128 MiB idle test with 3,200 dirty pages stopped at 2,552 copies
  with 1,544 slots free, zero page-outs and one extent. Round 2 grew to
  two extents after 2,560 copies.
* On FAT32 the 8,192 cached seek and 1 KiB read pairs averaged 2.57 µs
  before and 1.99 µs after. Exact first hits fell from 5.52 to 2.57 µs.
  The adaptive reader took three locks per read and still trained read-ahead.
  The native file, Win32, enforcement and cache checks passed.
* For 32 indexed draws the ready-FIFO Savage bulk replay fell from 2.515
  to 2.397 µs per control. For 3,000 draws it fell from 216.137 to
  205.916 µs. Payload hashes and verification counts matched. All five
  USER frame scenarios retained their instruction counts and one kernel call.

These are host measurements. LeakSanitizer and the i386 runtime need an
outside-sandbox run. Level-load duration, kernel CPU and the mixed 514.12
cost still require a T23 trial.

## fx-hostred (2026-12-23): the raw-image PTE bound

`win32.test_kernel_loader` `test_fully_raw_image_protection_bounds_pte_work` failed at
`kernel_loader_bridge.c:195` (`protected_ptes >= 2 * (pages - 1)`) from the fx-hlperf4 merge on.
A first-parent bisect from eaf903213 to a4446a3dd put the first bad commit at ebd0f1dba; its
predecessor b2cd9e9d5 passes. `set_pte` (`src/kernel/proc/uaddr.c:355-359`) now returns when the
PTE already holds the new bits, and the bridge counts PTE updates through the ledger hook, which
runs only on a change.

| run | RAW_PROTECT pte_updates / binds | RAW_COW pte_updates / binds |
| --- | --- | --- |
| b2cd9e9d5 | 4104 / 2049 | 16399 / 8193 |
| ebd0f1dba and later | 0 / 2049 | 1 / 8193 |

The per-page final-state checks and the binds bound pass on both trees, so the old bound counted
identical rewrites. The shared COW pages stay without `PTE_W` across the protection calls; the
private copy loses `PTE_W` once (RW to R; R to RX changes no bit without PAE). The bridge now
checks `protected_ptes == 1` for RAW_COW and `0` for RAW_PROTECT, beside the unchanged binds and
per-slice bounds.
