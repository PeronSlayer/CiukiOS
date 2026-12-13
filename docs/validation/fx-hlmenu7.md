# fx-hlmenu7: clipped painting and native publication

Research checked 2026-12-13 against directive base `b04d3d76f`.
Measurements and exact host commands are in `build/codex/hlmenu7-report.md`.

## Round 2 review decisions

Research checked 2026-12-13 before the review fixes:

- [Wine 10.0 win32u/dce.c, flush_window_surfaces](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L675-L695)
  flushes dirty surfaces even without application idle. Bound the ordinary
  first-show transaction by 200 ms from the show, independently of new
  drawing or successive paints. Keep the existing individual progress
  deadlines for lease-retained pages, including their first show. The 200 ms value is CiukiOS policy.
- [Microsoft ScrollWindowEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindowex)
  moves client contents even without SW_INVALIDATE.
  [Wine 10.0 win32u/painting.c, NtUserScrollDC](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/painting.c#L861-L955)
  separates moved destination bits from exposed update regions. Publish both
  raster damage and the moved destination to the shared snapshot before
  sending the existing DESK_SCROLL optimization hint.
- [Microsoft WM_NCCALCSIZE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-nccalcsize)
  preserves valid old client bits on ordinary resize. Preserve outstanding
  private-image damage as well as pixels; clip it to the replacement bounds
  and turn any pending old-surface scroll into raster damage.
- [Microsoft CreateCompatibleBitmap](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createcompatiblebitmap)
  requires the bitmap to follow its DC's device format. Refresh held window
  DC targets during restoration too, before WM_DISPLAYCHANGE callbacks.
  Explicit application DIBs remain independent of the display format.

The local Resource Kit `wrkc24_3.htm`, Display Driver Overview / Table 24.2,
was rechecked: DIB-engine implementation word size and display pixel depth
are separate. The Round 2 fixes retain the existing display-format backing.

`test_hlmenu7.Hlmenu7Tests.test_round2` rejects `a9e936758` for all four
findings and passes the revised implementation. It also checks ScrollDC as
a positive control, an empty first show for message-wait spinning, and a
lease-retained first show whose fresh progress must still hold past the
ordinary first-show cutoff. The
restore reproduction covers a revoked lease whose hardware restore succeeds
on retry: production `apps/desktop/client.c:v3_revoke` sends no duplicate
revoke event after the first attempt. The fixture retains the definitive
RESULT without manufacturing that duplicate event. The held DC and a bitmap
made from it must already be 32-bit inside WM_DISPLAYCHANGE.

The caret regression passes on `b04d3d76f`. Its old fixture inspected shared
pixels before completing the first page. It now drains that page before
checking published blink pixels; the blink assertions remain intact.

Primary sources and implementation decisions:

- [Microsoft CreateCompatibleBitmap](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createcompatiblebitmap)
  and [CreateCompatibleDC](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createcompatibledc):
  screen-compatible bitmaps follow the display format; a new memory DC
  retains its stock monochrome bitmap. Explicit DIB sections retain their
  requested format. [Wine 10.0 win32u/bitmap.c, NtGdiCreateCompatibleBitmap](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/bitmap.c#L51-L81)
  makes the same distinction. Preserve it; optimize fully packed RGB565
  SRCCOPY rows without changing XRGB alpha or XRGB1555 reserved bits.
- [Microsoft BitBlt](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-bitblt)
  clips at the destination and converts differing formats.
  [BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
  clips its DC to the update region.
  [Wine 10.0 server/window.c, expose_window](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1701-L1751)
  exposes old visible pixels minus the new visible region on the parent.
  Check erase-time nested BeginPaint and full-client application blits with
  disjoint update rectangles. Snapshot publication must not widen that work
  into a whole-page conversion.
- [Microsoft SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
  establishes exclusive ownership; [SetDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode)
  changes the hardware mode. A dialog shown beforehand is an ordinary
  desktop window. [Wine 10.0 ddraw/ddraw.c, ddraw_set_cooperative_level](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c#L748)
  also treats exclusivity as an explicit subsequent operation. Inferring
  that a window will become exclusive before this call would be a game
  heuristic. Apply the existing bounded paint-completion gate to the first
  desktop publication instead. A completed dialog remains visible before
  the switch, as ordinary Windows drawing requires.
- The owner's local Windows 98 Resource Kit, `wrkc24_3.htm`, Display Driver
  Overview and Table 24.2, describes the DIB engine's 32-bit implementation
  and separately describes display color depth. Implementation word size
  does not require 32-bit pixel storage in a 16-bit display mode. No private
  text or media is copied into the repository.

## Implementation and host evidence

The host reproduction finds two XRGB destinations: a window-compatible
memory bitmap made from the old XRGB fallback window DC, and the shared
desktop snapshot refreshed by `flush -> u32_display_publish ->
w32_gdi_copy_surface`. The first sends BitBlt through `blt_copy` into the
565-to-XRGB row case; the second invokes that case without an application
blit. The profiler RVA alone cannot distinguish their callers.

Private window backing and the display DC placeholder now use the display
format. A 16-bit private mapping retains its allocation stride and ledger
size, and changes format under GDI's lock when the display changes. Busy
DCs follow that move. Scroll and resize preserve native private pixels.
Ordinary hidden windows obtain the same device-format backing before first
show, independently of any later exclusive lease.
Explicit application DIB sections and stock memory-DC monochrome bitmaps
retain their original semantics.

Unstretched packed RGB565/24-bit SRCCOPY uses a row memcpy. XRGB alpha and
XRGB1555 reserved bits keep the existing masked row paths. Real differing
DIB formats keep the existing specialized row conversions.
Clipped surface views describe their exact byte span through the last pixel,
so the overlap guard does not mistake a trailing stride for adjacent storage.

Native presentation consumes native backing directly. Its shared snapshot
remains current after completed updates, because the desktop can read it even
before takeover is detected. Publication copies only damaged rectangles under
the existing gate; a child exposure cannot trigger a whole-page conversion.
The original USER snapshot-coherence and handoff assertions remain intact.
The exact old-v1 adapter fallback remains bounded to those same rectangles,
without reading a nonexistent function-table tail.

The first show enables this existing bounded publication rule before desktop
placement can pump. Pending child paints therefore hold the first desktop
DAMAGE; a completed ordinary dialog is still published before exclusivity.
This initial hold ends after the first complete frame or 200 ms from show,
whichever comes first; ongoing drawing never renews that absolute bound.
Ordinary same-format
windowed DCs then return to the shared mapping, preserving synchronous move
outlines and normal windowed repaint behavior; lease-retained pages keep their
existing rule. The first show is covered before lazy GDI binding too.
An open GDI paint on a GL drawable likewise retains private backing until
EndPaint or the existing deadline, independently of a completed GL swap.
Lease-retained pages keep the existing 200 ms individual-progress and
independent-window rules.

The authored boot-174 work replay has 40 children, 49 erases and 48 measured
owner draws, with show/hide/move operations and an ordinary window-compatible
offscreen erase canvas. It separately counts actual clipped raster work,
memory-canvas preparation, shared snapshots, composition and surface moves.
The unmodified base expires a hold in a synthetic pixel-cost clock; the fixed
native and fallback cases do not. Full measurements, limits of that model,
negative assertion output and command results are in the report.

`resident-refused error=95` is EOPNOTSUPP: `resident_call` rejects scaled or
nonmatching native layouts and active GPU opens; `fbdev_resident_info` rejects
missing copy/fill acceleration or a windowed framebuffer. Accelerator
initialization and other in-flight work return EBUSY (16) instead. These
admission checks protect native storage and remain intact. A forced initial
95 is retried successfully through the existing common path after 100 ms.
The single boot-174 errno does not identify which 95 condition applied.

No QEMU, image build, hardware run, or H1 execution is part of this evidence.

The exhaustive Round 5 replay caught an over-broad first-show cutoff during
implementation (generated-primary-0, schedule 654). The absolute bound now
applies only outside an active/retained lease; leased first pages keep the
existing individual-progress scheduler. The focused lease-progress case is
a positive control on a9e936758 and a regression guard for this boundary.
