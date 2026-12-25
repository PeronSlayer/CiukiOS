# fx-gpuhist round 26 (A2): the 16-bit conversion inside the copy, nouveau classic, SiS 300, 3dfx tdfx, UniChrome, S3 Savage

Decision (lead, round 26 item 2): a family's 16-bit client whose layout is not the desktop's (R5G6B5 frame on an
X1R5G5B5 desktop) is converted by the family's copy itself, so no unconverted frame reaches the screen and the CPU never
reads the scanout back; the shared API is `drm.h` `drm_frame_conversion`, `drm_convert_copy` (round 25's in-place pass
in `drm.c` is gone). Per family the present kinds are PRESENT, PRESENT_PLANE and PRESENT_WINDOW (boxes, repaint and
ASYNC included). When `drm_frame_conversion(fb, false) != DRM_CONVERT_NONE` the family waits for its engine, reads the
source plane through the CPU view it already has, calls `drm_convert_copy` with the rectangles its engine copy would use
and does not issue the engine copy. Equal layouts and 32 bpp: unchanged.

## Sources (read in the vendored trees)

- X server: EXA never lets the CPU touch a pixmap the engine may still be writing: `xorg-server` 1.7.7
  `exa/exa.c` `ExaDoPrepareAccess` calls `exaWaitSync (pScreen)` (vendored `third_party/xorg-server-headers/src/exa.c`
  line 338) before the driver's `PrepareAccess`; the drivers' `WaitMarker`/`Sync` are the engine waits.
- Linux DRM DRI1 swap (the engine copy these paths replace): v6.1.100 `drivers/gpu/drm/mga/mga_state.c`
  `mga_dma_swap`, `r128_state.c` `r128_cce_dispatch_swap`, `savage/savage_state.c` `savage_dispatch_swap` (one 2D
  rectangle copy per cliprect, no conversion), as in the round 24 notes of `docs/design/gpu-historical-ports.md`.
- nouveau: `xf86-video-nouveau` 1.0.1 `src/nouveau_exa.c` `nouveau_exa_prepare_access` (line 95-104: `nouveau_bo_map`
  of the pixmap's buffer before the CPU reads it; libdrm_nouveau's map waits with `DRM_NOUVEAU_GEM_CPU_PREP`); Linux
  3.3 `nouveau_gem.c` `nouveau_gem_ioctl_cpu_prep` (`nouveau_bo_wait`, `ttm_bo_wait` on the fence the client's push
  buffer left on the buffer) and `nouveau_bo.c` `nouveau_bo_map` (line 277: `ttm_bo_kmap` of the whole buffer).
- SiS: `xf86-video-sis` 0.12.0 `src/sis_accel.c` `SiSSync` (line 70, `sisBLTSync`, XAA's `Sync` hook) before CPU
  access; Mesa 7.11.2 `sis_screen.c sisCopyBuffer` (the engine copy replaced) and `sisFillInModes` (R5G6B5 at 16 bpp).
- 3dfx: `xf86-video-tdfx` 1.5.0 `src/tdfx_accel.c` `TDFXSync` (line 335: a 2D NOP, then wait for idle) and
  `TDFXSubsequentScreenToScreenCopy` (the engine copy replaced); Glide3x h5 `gglide.c grDRIBufferSwap` (tiled back
  buffer layout: 128 bytes x 32 rows per 4096-byte tile, `tdfx_tile_address`).
- Savage: `xf86-video-savage` 2.3.9 `src/savage_exa.c` `SavageEXASync` (its `WaitMarker`, line 197); Mesa 7.11.2
  `savageioctl.c savageSwapBuffers` (the ordering the engine copy follows).
- UniChrome: Mesa 7.11.2 `via_screen.c viaFillInModes` and `via_ioctl.c` (HC_HDBFM_RGB565, `viaBlit` VIA_GEM_16bpp);
  openchrome 0.6.0 `src/via_driver.c` (depth 15 exists only as the DDX's 2D screen: palette `case 15` at line 1589,
  `DRM_FORMAT_XRGB1555` at line 751; no 3D visual).

## Decisions per family

| Family | CPU view of the source plane | Wait for the engine | Where |
| --- | --- | --- | --- |
| nouveau classic (nv2d) | the DRI2 buffer's `ttm_bo_kmap` (`nouveau_bo_map`, whole buffer) | original `GEM_CPU_PREP` on the buffer (the server's file), then the map | `nv2d/mesa/device.c nv_mesa_present_cpu`, `nv2d/mesa_owner.c` |
| SiS 300 | new optional `sis3d_device.view` (the owner's claimed linear VRAM window that `memory.read/write` use) | the owner section's all-engine completion wait (`wait_queue(..., true)`, three idle reads of 0x8240); a failure is `unproved` + quarantine as the blit's | `sis/sis3d.c sis3d_mesa_present_cpu`, `sis/mesa_owner.c` (sink), `sis/sis3d_owner.c memory_view` |
| 3dfx tdfx | the owner's `memory()` copy accessor (the one `transfer()` reads with): linear front in spans, the tiled back buffer one tile row at a time and untiled in RAM, staged in a host allocation | the existing idle proof (`blit_rects` with no box: context + NOP drained through the FIFO); a stall quarantines as the blit's | `tdfx/mesa_owner.c convert_rects/stage_rows` |
| UniChrome | none needed: no 5:5:5 desktop reaches the family (see below) | n/a | `unichrome/unichrome3d_backend.c layout_held` |
| S3 Savage | `savage3d_mesa_transfer` (linear pixel rows through the tiled aperture) in pieces of at most 1024 pixels into a 2 KiB stack buffer | `savage3d_mesa_sync` (ring drained, shared 2D state returned; includes the previous presentation's queued copy), then the plane guards at that moment | `s3savage/savage3d.c mesa_present_cpu`, sink in `savage3d_owner.c` |

Residual cost (honest): the source plane is read by the CPU, from VRAM for VRAM planes (nouveau: BAR1 map, SiS and Savage:
uncached aperture reads, Savage one 16-bit read per pixel through `memory_read`, so a 640x480 frame is about 307 thousand
uncached reads; 3dfx: bulk copies through `memory()`). The screen is only written. None of these 2D engines converts
16-bit layouts in a blit (SiS `sisCopyBuffer` ROP copy, 3dfx `SST_2D_SCRNTOSCRNBLIT`, Savage `0x4bcc0900` ROP copy,
nouveau `NV01_IMAGE_BLIT` copy a pixel as stored), so there is no engine program that avoids the read.

## Reachability (what a 5:5:5 desktop can actually do on these families)

- nouveau classic: the 2D owner admits X1R5G5B5 (`nv2d/engine.c nv2d_format`), so this path is reachable; before this
  round the window present refused it (`-EACCES`) and the full-screen present copied raw pixels.
- SiS 300, 3dfx, Savage: the display drivers publish 16 bpp only as R5G6B5 (`sis/modes.inc`, `tdfx/driver.c`
  line 1005, `s3savage/platform.c` line 230) and each owner's qualification re-checks the engine's own screen
  (`sis_mode_supported`, `tdfx3d.c` line 52, `savage3d.c scanout_valid`). The conversion paths are the class closure for
  a caller that presents on such a screen; the existing qualification refusals are unchanged. Savage's
  engine path still refuses a 5:5:5 screen at `scanout_valid` (`-EOPNOTSUPP`); only the new CPU path accepts it.
- UniChrome: `uc3d_framebuffer_format` admits 16 bpp only as R5G6B5 and `qualified()` re-checks the engine's screen on
  every present, so no 5:5:5 frame can reach the family; round 25 decisions 3 and 7 stand and are not lifted. The 2D copy
  cannot convert, so a 5:5:5 `fb` handed to a qualified owner (only a test can do it) is refused with `-EACCES` before
  any access (`layout_held`); a test pins the refusal.

## Tests

`tests/host/test_gpuhist_window_present.py nv2d tdfx sis unichrome` (the four window-present programs gained the
X1R5G5B5 sections), `tests/host/test_render3d.py RenderTests.test_mesa_async` (Savage CPU path on the BCI model,
`savage3d_async.inc present_convert3d`) and `RenderTests.test_owner` (production sink through `drm_dispatch`,
`savage3d_owner_test.c mesa_planes76`). Per family: the screen holds exactly `drm_pixel_0565_to_1555(source)` inside the
boxes and the old pixels outside; no engine blit/copy was issued; the wait is observed (nouveau: exactly one server ioctl,
`GEM_CPU_PREP`, and no push buffer; SiS: the model's view asserts the engine queue is idle after 40 busy reads; 3dfx: the
model asserts a FIFO submission precedes every read; Savage: the sink asserts every ticket retired with a GPU fill still in
flight); refusals (box past the window, no linear scanout mapping, unmapped, no view) write nothing; a stalled engine
quarantines (SiS, 3dfx); Savage's guard overrun is found before any read.
Results, mutants and logs: `build/codex/r26/A2-result.md`.
