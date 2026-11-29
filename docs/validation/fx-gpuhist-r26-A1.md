# fx-gpuhist round 26 (helper A1): the 5:6:5 -> 5:5:5 conversion inside the copy, five classic families

Lead decision 2 (docs/directives/fx-gpuhist.md, Round 26): the conversion of a family's 5:6:5 frame on a 5:5:5 desktop is
the family's copy itself, so no unconverted frame reaches the screen and the CPU never reads the screen back. Families:
Intel i810/i815, Matrox G200/G400, ATI mach64, ATI Rage 128, classic Radeon (R100/R200). The shared API is
`drm.h` `drm_frame_conversion` / `drm_convert_copy` (lead; pixman's per-pixel rule, `docs/validation/fx-gpuhist-r25-16bit-convert.md`).

## What is implemented (every copy path of each family)

When `drm_frame_conversion(fb, false)` is not `DRM_CONVERT_NONE` (the desktop is X1R5G5B5, `fb->bpp` 16 or 15, red/green/blue
size 5, red_pos 10, green_pos 5) the family
1. waits, bounded and under its existing containment, until its engine has finished the frame;
2. calls `drm_convert_copy` from the family's CPU view of the source plane with the rectangles its engine copy would have
   used (PRESENT: the whole plane at 0,0; PRESENT_PLANE: the named plane; PRESENT_WINDOW: the translated boxes, REPAINT, RELEASE
   and ASYNC flags included; no box: the idle proof alone, as before);
3. issues no engine command for those pixels and keeps everything else (guards, error codes, quarantine, section handling).
Equal layouts (and 32 bpp) take the existing engine path unchanged. Any other layout is refused as before.

| family | where | idle wait (existing primitive and containment) | CPU view of the plane |
| --- | --- | --- | --- |
| i810 | `i810/i8103d_owner.c` `convert_rects`, used by `i8103d_mesa_present`, `_present_plane`, `_present_rects` | `wait_low()` (the owner's bounded low-ring wait, deadline/poll budget) then `video_sync` (cpu_safe proof); a timeout is `mesa_leave(d,e)` = `i8103d_fault` (3D lost), as the blit's | the aperture window `aperture + offset - reservation_first` (the mapping `read_memory` and the 32 bpp CPU present use), guard words proven first |
| Matrox | `matrox/matrox3d.c` `convert_rects`, used by `matrox3d_mesa_present_rects` (so `present`, `present_plane`, `present_window`); `mesa_owner.c` admission | `matrox_engine_sync` (bounded; quarantines the engine on timeout) | the owner's `memory.read` accessor (2 and 4 byte reads of the linear window, as `matrox3d_mesa_transfer`), staged row by row (1024 pixels) because the owner exposes no pointer |
| mach64 | `mach64/mesa_platform.c` `convert`, used by `present` and `present_window` | `idle()` = `ops.sync` (the engine's bounded idle wait); an error reaches `mesa_owner.c`'s `quarantine` as the blit's | `platform.linear + (offset - heap_first)` (the heap mapping the guards and `memory()` use), bounded by the heap extent |
| Rage 128 | `rage128/mesa_owner.c` `convert_rects` (+ `mesa_convert.h`, `mesa_platform.c` `scanout` lease admission) | the section's `idle(c)` as before, then `transport.memory` (`mesa_platform.c memory`: `wait_private` before every access, `lost()` on a timeout) | `transport.memory`, row by row (1024 pixels) |
| classic Radeon | `radeon2d/mesa_owner.c` `convert_rects` | `idle(c)` as before, then `transport.memory` (`mesa_platform.c memory`: `wait_idle`, `lost()`) through the client's quarantining `memory()` | `transport.memory`, row by row (1024 pixels) |

Refusals that touch nothing and fail the request alone: a desktop without a linear mapping or with a RAM shadow
(`-EOPNOTSUPP`, before the section), a Rage 128 owner without `transport.memory` (same).

## Upstream sources (what the conversion copy follows)

- Linux DRI1 swap (blits one format, no conversion): v6.1 `drivers/gpu/drm/i810/i810_dma.c` `i810_dma_dispatch_swap` (670),
  `mga/mga_state.c` `mga_dma_dispatch_swap` (568), `mach64/mach64_state.c` `mach64_dma_dispatch_swap` (360),
  `r128/r128_state.c` `r128_cce_dispatch_swap` (467), `radeon/radeon_state.c` `radeon_cp_dispatch_swap` (1373; the radeon port is v4.4),
  all vendored under `third_party/linux-dri1-drm/`.
- The X server waits for the engine before any CPU access to an offscreen pixmap: xorg-server 1.7.7 `exa/exa.c`
  `ExaDoPrepareAccess` -> `exaWaitSync(pScreen)` (vendored `third_party/xorg-server-headers/src/exa.c:338`), which calls the
  driver's `WaitMarker`: xf86-video-intel 2.21.15 `src/legacy/i810/i810_accel.c` `I810Sync` (150: flush the map cache, wait for an empty
  ring), xf86-video-mga 2.0.1 `src/mga_exa.c` `mgaWaitMarker` (749: CACHEFLUSH then wait for the drawing-engine-busy bit),
  xf86-video-mach64 6.9.7 `src/atimach64exa.c` `Mach64WaitMarker` (109) = `ATIMach64Sync`, xf86-video-r128 6.12.1 `src/r128_exa.c`
  (`WaitMarker = R128CCESync` / `R128Sync`, 450 and 469), xf86-video-ati 6.14.6 `src/radeon_exa_funcs.c` (`WaitMarker = RADEONSync`, 809).
- The composite across layouts is pixman's (r25 document); the families' EXA drivers never have to convert: CopyArea
  between depths 15 and 16 is a BadMatch in X, the composite is software (fb/pixman) over the pixmaps' CPU view.

## Residual cost and limits (honest)

- The source plane is read by the CPU (from video memory for the VRAM back buffers: i810's stolen-memory aperture, Matrox/mach64/
  Rage 128/Radeon VRAM). The screen is never read. A 2D engine that converts 16-bit layouts in a blit would avoid the source read; no
  engine program was implemented (the brief forbids one without the lead). Only one candidate was seen in the vendored sources:
  the mach64 GUI engine has independent `DP_SRC_PIX_WIDTH` and `DP_DST_PIX_WIDTH` fields with distinct `PIX_WIDTH_15BPP` and
  `PIX_WIDTH_16BPP` codes (xf86-video-mach64 6.9.7 `src/atimach64.c` 288-315); whether a blit with source 16 and destination 15
  converts the colours is NOT verified (no databook read, no chip). The other four families were not investigated.
- Matrox and the owner's `memory` accessors read through function calls per access; Matrox and mach64's CPU view is the
  uncached or write-combined aperture. Rows are staged, so every plane pixel is read once.
- mgaWaitMarker writes MGAREG_CACHEFLUSH before polling; `matrox_engine_sync` (the existing wait the CPU transfers use) does
  not, and i810's `I810Sync` flushes the map cache first; the existing owners' CPU transfers make the same assumption. Both need
  hardware confirmation (see the report).
- Rage 128 PRESENT on the converting path does not emit the original swap's LAST_FRAME_REG write (the client's frame age is
  unchanged by a presentation as before: the write repeated the client's last value).
- The desktop's own animation client (`CIUKI_DRM_DESKTOP_TOKEN`), which round 25 excluded from the conversion in drm.c, now converts
  like any client because the family cannot tell it apart: a decision for the lead (report).

## Tests

`tests/host/test_gpuhist_window_present.py` families i810, matrox, mach64, rage128, radeon2d (extended sources): for 5:5:5 desktops at 16 and
15 bpp, every present kind (PRESENT_WINDOW front/back/repaint/off-edge window, PRESENT, PRESENT_PLANE where the family has it) leaves
exactly `drm_pixel_0565_to_1555(source)` inside the boxes and the old pixels outside, the plane unchanged, no engine command
(blits, packets, register writes counted), the engine kept busy for N polls with the screen verified untouched at each poll, a never-idle
engine ends as the family's fault with the screen untouched, refusals before any access, the equal-layout case unchanged. Mutants
and results: see the report (`build/codex/r26/A1-result.md`).
