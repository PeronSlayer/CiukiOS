# GPU window regions: hardware OpenGL in a window (fx-glwindow)

Directive: [fx-glwindow](../directives/fx-glwindow.md) (2026-11-20). Before it,
a windowed GL frame on the Savage was rendered in VRAM and then read back
(colour, and for Win32 also depth) into RAM for the desktop's composition:
`gfx.gl_window` ran gfxdemo in software (Automatic chose software in a
window), and `gfx.gl_win32` downloaded every frame (`[3d] runtime ...
downloads=15 download_pixels=1152000`, 3-5 frames per second on the T23).
See the fx-glperf report, decision 3.

## Primary sources

- X.Org server 1.7.7 `hw/xfree86/dri/dri.c` (local copy:
  `build/downloads/batch2/src/xorg-server-1.7.7` of the main checkout):
  `DRIClipNotify` bumps the drawable's SAREA stamp
  (`drawableTable[i].stamp = DRIDrawableValidationStamp++`) and publishes the
  window's `clipList` to the kernel (`drmUpdateDrawableInfo(...,
  DRM_DRAWABLE_CLIPRECTS, nrects, REGION_RECTS(&pWin->clipList))`) whenever the
  window's visible region changes; `DRIGetDrawableInfo` returns x, y, w, h,
  the stamp and the clip rectangles to the client.
- Mesa 7.11.2 `src/mesa/drivers/dri/common/dri_util.h`
  `DRI_VALIDATE_DRAWABLE_INFO` / `dri_util.c __driUtilUpdateDrawableInfo`: a
  client re-reads the drawable whenever `*pStamp != lastStamp`.
- Mesa 7.11.2 `src/mesa/drivers/dri/savage/savageioctl.c`
  `savageSwapBuffers` (lines 440-474) queues `SAVAGE_CMD_SWAP` and
  `savageFlushCmdBuf` (576-600) passes `dPriv->pClipRects`/`numClipRects` as
  the command buffer's boxes (`savage_xmesa.c savageXMesaSetClipRects`).
- Linux v6.1 `drivers/gpu/drm/savage/savage_state.c` `savage_dispatch_swap`
  (877-923, `third_party/linux-savage-drm`): one `BCI_CMD_RECT` ROP 0xCC copy
  per clip box from the back buffer to the front, source and destination at
  `BCI_X_Y(x1,y1)`.
- Microsoft, *SwapBuffers*: exchanges the window's front and back buffers;
  *PIXELFORMATDESCRIPTOR* (`PFD_GENERIC_FORMAT`). Windows 98 ICDs render a
  window's back buffer in video memory and copy it to the window's visible
  region through the DirectDraw clipper of the primary surface; the Windows
  98 Resource Kit (`build/rskt/wrkc12_4.htm`, "DirectX") describes DirectDraw
  as direct access to off-screen display memory and to the adapter's blitter.

## Model

The DRI1 split, adapted to CiukiOS's private (drawable-sized) buffers:

1. **Desktop = window manager (X server).** For a client window that asks
   for it (`DESK_GPU_WINDOW`, protocol.h 126/127, v2 for native clients, v3
   for Win32 USER), the desktop creates a kernel *drawable*
   (`W32_DISPLAY_DRAWABLE` = 7, `struct ciuki_present_drawable` in
   `present_abi.h`): the region's screen position and size and its visible
   boxes. Before every frame's presentation (`desk_gpu_publish_all` in
   `redraw_frame`) it recomputes the boxes: the region minus everything a
   window copy may neither carry nor cover (windows above with their
   shadows, taskbar, menus, notifications, outlines, the Start orb,
   accessibility overlays: `copy_occluders`) and minus a software pointer
   (its save-under is RAM). Nothing is visible while the window is hidden,
   minimised, collapsed or scaled, during a screen saver, text recovery, a
   lease, or while flip page 1 is shown. An unchanged region publishes
   nothing; a changed one gets a new stamp.
2. **Kernel = DRM drawable table** (`core/display_drawable.c`). At most 8
   drawables; the publishing desktop must be the live supervisor desktop
   holding the display grant and the client its connected peer
   (`present_client`, as for a lease). The record is copied and checked
   (`ciuki_present_drawable_valid`: boxes inside the drawable and the
   screen, pairwise disjoint). A swap reads the boxes under the module's
   mutex, which the desktop's update also takes: once an update returns no
   swap can still use the old boxes, so the desktop may draw a menu over a
   region it has just withdrawn. A swap copies nothing (and succeeds) while
   the display is not the desktop's (`grants_display_presentable`: grant
   suspended for a lease, a DOS full screen or a session handoff; console
   concealed) or the framebuffer generation changed; `grants_display_suspend`
   waits for a swap in flight (`display_drawable_barrier`).
3. **Client = DRI client.** Its frame stays in VRAM. The swap
   (`CIUKI_R3D_PRESENT_WINDOW` = 13 for render3d clients,
   `CIUKI_DRM_PRESENT_WINDOW` = 9 for static-Mesa clients) names the drawable
   by handle; the kernel copies the completed frame box by box at the
   drawable's position (Savage: `scanout_window`, one EXA retained-selector
   copy `0x960400e2 ... 0x4bcc0900` per box, source XY = box - origin, the
   same encoder as the lease scanout; no border fill). The reply carries the
   drawable's stamp and size: a resized window asks the client for a new
   target, a moved one needs nothing from it (its buffers are
   drawable-relative; Mesa's `__DRIdrawable` keeps x = y = 0 and one full
   clip rectangle, the kernel owns the screen position).
4. **Exposure.** A changed region is repainted on the display worker from
   the last completed frame (`display_drawable_repaint`: the render3d
   owned-copy receipt, or the Mesa client's intact front plane); DRI1 left
   that to the client's redraw after Expose.
5. **Desktop presents.** While a region swaps (`gpu_state` 2) its published
   boxes are subtracted from every RAM present (`present_box`); flips are not
   started (GPU swaps write page 0). A released region (client request,
   window closed, refusal, failed publish) is damaged and recomposed from RAM.

The first GPU swap is announced by the client (`DESK_GPU_WINDOW` action 2);
until then the drawable has no boxes, so the screen never alternates between
the RAM scene and GPU frames.

## Clients

- **gfxdemo** (`apps/gfxdemo`): in a window whose scene is shown 1:1, it asks
  for its scene viewport. Granted, Automatic renders in hardware
  (`gfx_apply_backend`: `automatic=qualified-3d target=gpu-window`) and every
  frame is `ciuki_gl_present_window` (new public API, `ciuki/gl.h`); only the
  toolkit's damage still goes through `DESK_GFX_FRAME`. A CPU frame before the
  first swap is dropped (30 at most, the provider may still be qualifying);
  after it, or a refused swap, the scene returns to RAM composition
  (`[gfxdemo] gpu_window=fallback`). A windowed benchmark measures one path,
  uncapped on the GPU (`present=gpu-window pacing=uncapped`).
- **opengl32 over render3d** (Win32 TinyGL provider): `gl_present` swaps a
  hardware context's back buffer into the window's region
  (`w32_user_gl_window`, user32 paint.c) before the old
  `gl_hw_sync` + `StretchDIBits` path; `GL_FRAME ... path=gpu-window`.
- **static Mesa (WGL)**: a window with no lease binds the Mesa context through
  the window's region (`gl_mesa_lease` returns the drawable handle as the DRM
  token); `gl_mesa_present` swaps with `CIUKI_DRM_PRESENT_WINDOW` of the front
  plane after Mesa's own `SAVAGE_CMD_SWAP`. The Savage Mesa present waits for
  that copy's ticket before returning (the async lease presentation does
  not), because the desktop may draw where the region was as soon as the
  swap returns.
- **WineD3D, windowed Direct3D 7** (fx-d3dsav round 4): an offscreen 3D
  target of the client size is bound to the window drawable's back buffer
  and DirectDraw's full-window `Blt` of it is this same swap, so the front
  plane the kernel repaints exposures from always holds the last frame.
  Only families with a kernel window present (`cm_driver.window_present`,
  Savage) are offered the binding: `gl_present_source(dc, 0)` on a window
  drawable answers it without selecting a plane, so the planes stay coupled
  and `glFlush` of the front buffer still presents it
  (`docs/design/direct3d-savage-qualification.md` section 7).

## Limits

- One copy per frame on the render3d path still goes through the owned
  linear copy (`R3D_COPY`, the receipt) before the windowed copy: fx-glperf
  decision 1 applies to windows too. Since fx-glperf2 that copy is deferred
  (`savage-async-submission.md`, "Windowed swaps"): the windowed swap
  presents the colour target box by box and leaves the front deferred, so
  `READ` or the next redraw still executes it. With `present_overlap=1` the
  box copies go on the retained ring as one batch and the swap waits for
  that batch only.
- The region must be shown 1:1 and in the desktop's colour depth (32 bpp
  desktop: XRGB8888 contexts); others keep the RAM path. WGL pixel-format
  enumeration is unchanged (fx-hlplay-gl decision 4).
- A window covered by more than 32 boxes keeps showing its last frame until
  it is simpler. A software pointer over the region shows the RAM copy under
  it.
- A static-Mesa context is bound to its drawable's size; a resize fails its
  swaps (the context is not recreated, as for a changed lease).
- Only a family whose kernel DRM driver presents windows (`present_window`:
  Savage) takes a static-Mesa window client: elsewhere the kernel refuses the
  window drawable's `CIUKI_DRM_OPEN` (`EOPNOTSUPP`, record `[display]
  drawable=refused ... reason=no-window-present`), and opengl32 keeps the
  window on its software provider and gives the region back (`[gl]
  provider=software reason=window-open`), the generic implementation of a
  Windows ICD (fx-d3dsav round 5, `direct3d-savage-qualification.md` 8.1).
  WineD3D learns the same rule from `opengl32!gl_caps_window` and reports
  windowed rendering (`D3DCAPS2_`/`DDCAPS2_CANRENDERWINDOWED`, windowed
  `CheckDeviceType`) only on such a family at 32 bpp (round 6, 9.1).
  Before, the client opened and every swap failed.
- Desktop features that read its RAM frame (the Magnifier, a window move
  copied in RAM, a screenshot taken from RAM) see the region's last RAM
  content; the next swap or the exposure repaint corrects the screen.
