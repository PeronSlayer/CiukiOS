# Boot 181 paint attribution

## Source decisions

* Windows 98 Resource Kit chapter 28, Graphics Subsystem
  (`wrkc28_8.htm` lines 73–85) describes the DIB engine drawing directly
  to the screen. Microsoft documents [drawing with a display DC](https://learn.microsoft.com/en-us/windows/win32/gdi/drawing-without-the-wm-paint-message)
  and [the update region](https://learn.microsoft.com/en-us/windows/win32/gdi/the-update-region).
  Wine 10.0 [flush_window_surfaces](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L748-L764)
  flushes even a busy application. Keep completed pixels visible when
  work stalls. There is no signal that a future paint will be the last.
  Preserve the existing deadline and the distinction between an open
  painter and a queued sibling.
* Wine 10.0 [show_window](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c#L4630-L4690)
  returns immediately for a visible normal window. Its placement path
  clears redundant show flags. [Server exposure](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c)
  still invalidates pixels uncovered by hiding a child. At the baseline
  USER32 return RVA 0x685db the linked code calls InvalidateRect in
  u32_child_hidden. Boot 181 lines 2104–2113 show a 640×480 DDB and
  only 8,424 device-copy bytes, exactly 162×26×2. Preserve this local
  update. Check that the normal show itself cannot disturb activation,
  the update region, or pending damage.
* Wine 10.0 [ANIMATE_TransparentBlt and ANIMATE_PaintFrame](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comctl32/animate.c#L218-L331)
  use a colour-key mask, two SRCAND operations, SRCPAINT and SRCCOPY.
  Specialize [dibdrv conversion and copy primitives](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/primitives.c)
  for aligned full device pixels. Keep the existing paths for other
  formats, edge pixels, overlap, spare bits and clipping.
* Wine 10.0 [PROFILE_Open](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernel32/profile.c#L698-L801)
  reopens the file and checks the write timestamp before reusing data.
  CiukiOS stores DOS timestamps. Keep profile writes serialized and
  preserve refresh on same-tick changes. File-read time alone cannot
  explain this interval. Lines 2139–2143 charge 367 ms blocked to the
  first logo stream.
* Keep the existing slow-page threshold, sample limit, publisher and
  post-unlock drain. Aggregate in the process with a cycle clock, using
  the unused tail of the process's read-only queue page for owner
  counters. Transfer scalar data only with a slow PUBLISH. Validate every
  field used as an index, retain bounded resident reads and keep the
  global shared time page free of process data.
* Boot 181 line 2337 maps to `p_free`. Wine 10.0
  [get_glyph_outline](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/font.c#L3853-L3898)
  looks up glyph metrics by index. CiukiOS also pins glyph coverage.
  Remember the just-pinned slot for the paired release and retain the
  existing search when the caller releases glyphs out of order.
* For the full-sized 4-bit background on line 2107, translate two
  adjacent pixels together in the high-nibble-first order of Wine
  [convert_to_16](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/primitives.c#L3449-L3476).
  The destination must use all 16 bits. Keep the earlier small and
  partial-pair paths. Wine [bitmap creation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/bitmap.c#L51-L143)
  allocates private storage. Retain the previous round's first-touch
  guarantee. Lines 2303 and 2308 bound all fault service on that page
  to 14 ms, including 467 attempts in bitmap creation.
* This supersedes the per-call trap in the round 2 validation note.
  The old entry remains for older binaries. A matched clock slot in
  the queue page supplies the owner's counters. Use the same calibrated
  TSC as the kernel, with the shared millisecond tick as a fallback.
  Preserve the 50 ms threshold, four reports per second, eight samples
  and all existing text fields. A page crossing a busy commit may lose
  detail. No diagnostic waits for the raster lock or a swapped page.
* The replay also exposes a distinct source of transient erasure.
  After the 2,201 ms stall the first row reaches scanout, then a later
  composition writes its owner's background to the same visible rows
  before restoring the popup. Wine 10.0
  [get_visible_region](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1229-L1289)
  leaves top-level sibling clipping to the native window system. In
  CiukiOS USER owns that step under a lease. Subtract the pixels already
  drawn in higher windows before each visible primary transfer. Keep
  unpainted holes available to lower windows. Check every individual
  transfer, including when offscreen allocation is refused.

## Round 4 review decisions

* Wine 10.0 [flush_window_surfaces](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L748-L764)
  also flushes a busy client. Keep CiukiOS's existing 200 ms first-show
  limit from paint readiness. Apply it to leased and retained surfaces
  as well as ordinary windows, including the presenter's second readiness
  check after the desktop copy. This supersedes the first-show exception
  in [fx-hlmenu7](fx-hlmenu7.md). Subsequent updates keep their individual
  progress deadlines. Test an open paint with writes every 100 ms for 10 s.
  Keep the queue position of a still-pending paint when its pixels become
  publishable. Clearing that position at the bound reproduced the earlier
  lease-handoff failure on schedule 654. With the queue preserved, the USER
  harness passed 68,040 handoff schedules with no partial or black observations.
* Microsoft [ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
  describes activation on normal show and restore. Wine 10.0
  [show_window](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c#L4629-L4686)
  exits before placement even on an inactive normal window when already
  visible. Follow those branches after startup command resolution. Keep
  activation through placement on a real show or restoration. The existing
  WS_VISIBLE creation path already requests activation for top-level windows.
* Use the process's existing read-only millisecond tick (published by
  kernel win32/counter.c) for the 50 ms gate. Check eligibility before
  reading owner counters or taking cycle stamps. Cache the earliest
  possible next eligibility under the GDI lock. A new page cannot qualify
  sooner than 50 ms after BEGIN. Only calls starting at or beyond the
  threshold contribute to paint-gdi and paint-call. USER page totals still
  cover the whole page. With a simulated age of 49 ms, 2,000 SetBkColor
  calls took 574.620 µs on 774c18bc2 and 551.370 µs after the change
  (median of 41 host thread CPU measurements). On the eligible 2,197-call
  batch the recorder added 1.60%. These figures describe the host fixture.

## Round 5 review decisions

* Wine 10.0 [flush_window_surfaces](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L748-L764)
  walks the surfaces even for a busy client. Its [visible region calculation](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1229-L1289)
  leaves top-level sibling clipping to the native window system. The
  Windows 98 Resource Kit, chapter 28, Graphics Subsystem
  (`wrkc28_8.htm` lines 73–85), describes direct DIB engine output.
  At 85e6a2d43 USER releases a first show at 200 ms but the lease presenter
  still requires every tree to be ready and excludes partly drawn surfaces
  from independent transfers. Apply readiness per tree through scanout.
  Transfer just the visible, drawn pieces of a ready tree, preserve the
  front under a held paint and keep its work pending. Test the screen
  separately from the desktop snapshot. The 200 ms limit is CiukiOS policy.
* Microsoft documents [GdiFlush](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-gdiflush)
  in terms of the calling thread. CiukiOS diagnostics are private and
  already attribute calls to the page owner. The process-wide scan delay
  in 85e6a2d43 lets an eligible peer defeat the 50 ms gate. Cache the
  earliest possible eligibility separately for each caller under the GDI
  lock. Check the number of scans as well as CPU time while two owners
  have overlapping pages.

The two-thread queue replay rejected 85e6a2d43 at the scanout check
on all four paths. At 200 ms the new presenter displayed both 16×16
patches and preserved the 16-column gap on RAM, resident, primary-only
and renderer-owned RAM screens. A kept drawing every 100 ms through
1 s. The separate pthread benchmark counted 82,000 slot walks before
and 41 after the change across 41 batches of 2,000 calls at age 49 ms.
Median thread CPU time per batch fell from 568.101 to 547.801 µs with
the same host scan probe. B's first eligible call at 50 ms was recorded
once and A retained all 82 of its calls.

## Round 6 review decision

At 4f7bccbc4, a ninth disjoint update sets `gdi.full` without leaving
any coordinates for `gdi_present_ready`. The first eight rectangles can
drain while a different tree keeps the full composition waiting.
Keep a conservative bound for excess damage in the queue the selective
presenter already consumes. Treat that bound as an area to inspect.
Only visible, drawn pieces of ready trees may supply pixels, and an
application frame or incomplete RAM shadow needs exact transfers.

* Wine 10.0 [add_clipped_bounds](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c#L305-L323)
  accumulates [rectangle bounds](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/ntgdi_private.h#L601-L608)
  [per surface](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c#L827-L834).
  [window_surface_flush](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L608-L641)
  clips to the surface and clears the bounds on successful flush.
  The [X11 driver](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/winex11.drv/bitblt.c#L1791-L1835)
  sends the dirty rectangle via shared memory or XPutImage. Wine uses
  a bound from the start. The eight slots are a CiukiOS optimization.
* [X11 DAMAGE](https://www.x.org/releases/current/doc/damageproto/damageproto.txt)
  permits conservative coverage and defines DamageReportBoundingBox.
  Microsoft describes [coalescing on update storage exhaustion](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/desktop-dup-api)
  for modern desktop duplication. Windows 98 Resource Kit chapter 28
  (`wrkc28_8.htm`, lines 73–85) describes direct DIB engine output.
  The modern example illustrates the coverage rule only.

Keep the eight-entry merge search. A GDI frame needs one additional
box for all excess rectangles. A renderer frame may contain pixels
missing from USER's shadow, so preserve individual overflow rectangles
up to the existing 64-piece pending-region capacity, then grow the last
bound. Submit renderer overflow through the clipped path even if the
other tree finishes before the transfer. Requeue a refused rectangle
through the same merge rules. This adds 896 bytes of static storage.

The host test batches eight disjoint window paints at the ninth window's
first-show deadline. The ninth paints two 16×16 patches over a tree on a
different GUI thread that keeps writing every 100 ms. Check the actual
screen at 0, 100, 200 and every 100 ms through 1,000 ms on RAM, resident,
primary-only and application frames at both lease depths. The 16-bpp
background paints through the gap on completion. The 32-bpp background
paints elsewhere, so the gap must still show the original frame.
All eight saturated cases rejected 4f7bccbc4 at the ninth window's
scanout assertion. With the fix all eight displayed both patches at
200 ms, preserved the gap and showed the background update on completion.

## Round 7 review decision

At c465b2594, subtracting a visible piece from 64 pending rectangles
can leave the list unchanged. A retry then starts with the same piece.
The 65th entry can also widen another window's damage across a renderer
frame. USER's retained image in that gap can predate the frame.

Use the Wine 10.0 [surface binding](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c#L827-L834)
and [clipped drawing extents](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c#L305-L323).
Accumulate [bounds](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/ntgdi_private.h#L601-L608)
per root surface, [visit every surface](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L748-L764)
and [retire damage after successful output](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L608-L641).
Walk each visible clip to exhaustion, including the existing exact
bisection on clip overflow. A held surface remains an occluder. Its
readiness controls only its own output. A complete GDI image still
permits one paced transfer. An application frame needs exact coverage
even inside a single surface's overflow bound. Microsoft's
[desktop duplication example](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/desktop-dup-api#updating-the-desktop-image-data)
explains why coalescing across holes relies on a complete current image.
The Windows 98 Resource Kit, chapter 28, Graphics Subsystem
(`wrkc28_8.htm` lines 73–85) describes direct DIB output. The shared
lease and its clipping rules are specific to CiukiOS.

The round 7 host replay rejects c465b2594 at (516, 180) for the
64-window split and at (532, 180) for the 65-window gap. Both cases
pass on the first flush and three repeats with the fix. Each xorshift32
seed (0x71c40008, 0x71c40010, 0x71c40018, 0x71c40020 in increasing
depth order) generates 1,024 six-window configurations with a second
paint at 100 ms. The tests checked 59,641 FRAME transfers and the
entire 64×48 area after each of 20,480 flushes. Every visible ready
update arrived by its first eligible flush. No transfer or final pixel
overwrote a renderer-owned gap or a newer paint. USER leases use RGB565
and XRGB8888. The 8- and 24-bit tests replay the admitted 32-bit
transfers into RGB332 and BGR24 scanout models.

## Round 8 review decision

At f1e36c00d, a successful FRAME can leave its whole input rectangle
pending if a write, a clipping change or a renderer frame arrives while
USER is unlocked. The next flush can replay a prefix indefinitely or
overwrite a newer renderer frame with already accepted GDI pixels.

Wine 10.0 [ties dibdrv bounds to the surface](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c#L827-L834)
and [holds its lock through the driver's reply](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L608-L641).
It resets the bounds on success and [visits surfaces even for a busy client](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L748-L764).
The Windows 98 Resource Kit, chapter 28, Graphics Subsystem
(`wrkc28_8.htm` lines 73–85) describes direct DIB engine output.
On the shared CiukiOS front, each clipped transfer has its own reply.
Retire its exact coverage on success, using the region difference
defined by [CombineRgn with RGN_DIFF](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-combinergn).
Keep writes made during the wait separate from the batch being drained.
Recheck visibility and front identity before using any saved clip.
The wait still releases USER and a refusal leaves its pixels owed.

The Round 7 control fails the complete visible strip check while the
client writes every 100 ms. It also loses a renderer pixel placed in
the first accepted clip. Both failures occur with the rectangle list
and with the overflow mask. The fixed-seed generator retains the four
Round 7 seeds and schedules, including the 100 ms patch. In each
configuration the first accepted FRAME also acquires USER and repaints
one of its pixels before returning. The first grid comparison permits
only that new pixel to wait for the following flush. Every transfer
and the entire grid after each flush are checked. Across 4,096 cases,
the changed presenter passed 4,096 in-FRAME writes, 24,576 flushes
and 69,575 transfers. The native and simulated depth split is unchanged.

## Host evidence

Run `nice -n 19 python3 -B -m unittest -v tests.host.win32.test_hlpaint3`.
The original display.c from 64077716f overwrites an already visible row
both with a resident window and with refused offscreen allocation. The
clipped presenter preserves it during subsequent draws and the 162×26
exposure. A visible normal show leaves activation, damage and the hold
unchanged. This identifies a reproducible path to the observed symptom.
A hardware log without pixels cannot identify the exact scanout transition.

The timing fixture models the operation counts of line 2308, with authored
pixels and DC operations where the log gives only category totals. The old
host endpoint proxy uses one Linux trap per marker. Compare recording on
and off within the revised binary for the 2% gate. Use the real target
page and worker records for absolute timings. The host checks both the
raw operation batch and its containing USER page, whose setup and
owner-draw work add calls of their own.
