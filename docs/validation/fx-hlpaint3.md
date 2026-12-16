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
