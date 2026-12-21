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

## Host results against `08f83402e`

* The simulated 192 MiB commit burst without paging previously had two
  growths, 626 ms waiting and 13 late admissions. All three counts fell to
  zero. In the 512 MiB pressure run the peak fell from five to four extents
  and page-outs rose from 17,035 to 17,834. The full-disk case verified all
  5,119 pages. The pager passed 37,670,087 checks across three RAM sizes.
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
