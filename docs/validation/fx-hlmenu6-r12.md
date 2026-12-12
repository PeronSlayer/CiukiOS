# fx-hlmenu6 Round 12: page painting and lease diagnostics

Research checked 2026-12-12. Host evidence and the exact lead reruns are in
`build/codex/hlmenu6-r12-report.md`. No T23 timing is inferred from host time.

## Windows rules and implementation decisions

- [Wine 10.0 server/window.c](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1703-L1747),
  `expose_window`: parent exposure is computed from the old visible region
  less the new visible region. A child obscured by another opaque sibling
  must not invalidate its parent's background on move/hide. CiukiOS used its
  entire old bounding rectangle. Clip that rectangle by the parent and, only
  with WS_CLIPSIBLINGS, higher opaque siblings before computing parent exposure. Visible uncovered
  areas still invalidate the parent and the intersecting children.
- The same file, `validate_parents` (1462-1493), removes a child's painted
  region from pending ancestor regions. `get_window_update_flags`
  (1651-1658) defers nonclient/erase work behind an unclipped ancestor's
  existing paint. Neither operation creates another parent invalidation.
  Keep these rules and the existing 200 ms per-window no-progress bound.
- [Wine 10.0 win32u/dce.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L1465-L1492),
  `send_erase`, clears the erase request independently of paint validation;
  BeginPaint (1551-1574) requests only that window's update. A background
  handler may call BeginPaint itself. Keep that behavior.
- [Wine 10.0 button.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/button.c#L301-L343)
  directs text/state painting to the button. CiukiOS `changed(h)` already
  invalidates the control, and WM_DRAWITEM is a synchronous notification,
  not a parent invalidation. Resource loading does not invalidate windows.
- [ReactOS winpos.c](https://github.com/reactos/reactos/blob/master/win32ss/user/ntuser/winpos.c#L2084-L2100)
  likewise subtracts visible regions for exposure. Its separate handling of
  child dirty regions at 2035-2042 is not evidence that every child change
  requires a whole parent erase. [ReactOS painting.c](https://github.com/reactos/reactos/blob/master/win32ss/user/ntuser/painting.c#L56-L115)
  validates ancestor regions rather than reinvalidating them.
- [Microsoft SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos)
  documents parent repaint on uncovering and SWP_NOREDRAW. A show invalidates
  the newly shown child; a move/hide can legitimately expose parent pixels.
  The directive's shorthand about child-only invalidation must retain this
  documented exception.
- [Microsoft CreateWindowEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createwindowexw#remarks)
  places new children at the bottom of the Z order. The older exposure
  fixture now explicitly raises its intended upper child before checking
  uncovering. The assertions on the resulting parent update are retained.

## Raster and wait audit

The existing native window is RAM allocated by USER, associated with a
resident VRAM allocation. It was not a direct CPU VRAM mapping. Its GDI seam
could submit FILL/COPY/WRITE and GPU synchronization on each primitive.
The ordinary authored page benchmark already reported zero READ requests
on the directive base: the boot record alone does not establish a CPU VRAM
read as the cause of each 20 ms paint.

Use a RAM-authoritative resident-window shadow. D-dependent ROPs,
masked/transparent and stretched transfers, text, nonclient and sparse
writes all use that same RAM backing. Actual store callbacks from rounds
8-9 update progress without reading destination bytes. Readiness inspects
metadata. Completed snapshots copy RAM under the existing GDI transaction.
Only after readiness does composition upload the admitted native rectangle
and perform its accelerated resident screen-to-screen COPY. No raster call
uploads an unfinished window or waits on the display driver.

This follows the [XFree86 mach64 shadowfb model, section 5.13](https://github.com/X11Libre/xf86-video-mach64/blob/master/README):
CPU drawing in system memory, then copies to video memory, avoiding expensive
PCI/AGP framebuffer read/modify/write accesses. The Windows 98 Resource Kit,
local read-only `wrkc12_1.htm`, describes accelerated off-screen DirectDraw
blitting. Keep accelerated composition and DirectDraw's shared-primary
coherence; never replace a legitimate application frame by an old shadow.

A full RGB565/24-bit SRCCOPY into a stale shared-primary shadow also needs no
old destination. Prove complete clipping and source coverage after fallible
copy preparation, then discard stale contents. Partial/masked/D-dependent
writes and formats with preserved padding retain read coherence. This uses
[Wine 10.0 dibdrv/bitblt.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/bitblt.c#L44)
ROP semantics; it is not an application-specific exception.

Remaining waits inside callbacks include USER/GDI/loader lock waits
(WaitOnAddress or USER contention), w32srv resource/directory RPCs,
cross-thread SendMessage, allocation/page-in, desktop placement/damage and
an admitted presenter flush. This change removes per-primitive resident
submissions, not those API contracts. Kernel page summaries count actual
blocked scheduler ticks, classified as word, native IPC, and other, with
the longest completed blocked call's operation/action and duration.

## Trial records

`[user32] paint-page` reports one completed page transaction, with counts and
inclusive time for root WM_ERASEBKGND and tree WM_PAINT/WM_DRAWITEM, elapsed
exposure-to-publication time, actual blocked ticks, resident READ bytes and
hold time. It replaces the first-48 `paint-work` cutoff. Four completed page
records per process per second bound output; the next record identifies
suppressed pages. At most sixteen simultaneous roots are retained. Hide
cancels a transaction. First/last invalidation caller addresses distinguish
application redraws from USER child exposures on the next trial; match them
to the image's module/symbol map. Exposure tracking alone does not count as
an invalidation. Counts are not interchangeable with exclusive CPU
time: WM_DRAWITEM is nested inside WM_PAINT.

`[prof]` augments the existing lease profile with user-only samples keyed by
TID and a 64-byte EIP bucket. IRQ0 records only identity/address/count in a
fixed table. On the process's own loader/page diagnostic boundary, a bounded
module map is copied from its loader list into kernel storage. Names are read
in one bounded transfer each. The once-per-second worker resolves module/RVA
from this completed map and emits at most eight entries. It never dereferences
an exiting process's user address space. Addresses absent from the cached map are explicit
(`mapped=0`, absolute address, `module=unmapped`); dropped bucket samples are
reported. No user-memory access or logging occurs in IRQ0.

## Host evidence

The R12 H0 gate passes four tests, with 918 generated DC-origin/transport
schedules and 129 selected prior cases. The five behavioral replays and
the per-thread profile reject the immutable `39518bc87` base. An authored
page repaint takes 8.724–9.814 ms on this host, with one erase per real root
invalidation and no raster-time native operation or VRAM READ.

For one complete 640x480 RGB565 replacement after a foreign frame, the
deliberately slow 4,000 ns/byte destination-read model takes 2,460.896 ms
and reads 614,400 bytes on the base, versus 2.932 ms and zero bytes after
the change. The artificial 0.25 MB/s read cost is not T23 bandwidth evidence.
The ordinary base replay already read zero bytes; it does not prove that
VRAM reads caused boot 171's 20 ms callbacks. The next hardware run must
use the new page summaries/profile to distinguish repeated invalidations,
paint CPU work and waits.

The ABI oracle passes 5,574 target/native checks (plus command/opcode
checks). LeakSanitizer and the i386 H1 adapter remain outside-sandbox lead
reruns; the detailed report lists exact commands and all selected suites.
