# Mesa mach64 port validation (fx-gap61 G5, ATI Mach64 Rage Pro / LT Pro / Mobility)

Directive: fx-gap61 (`docs/directives/fx-gap61.md`, in git history) group G5 and AGENTS.md driver
method rule 3 (owner decision 2026-11-14): the complete Mesa driver of the chip
and its complete DRM module, ported whole on the shared Mesa core and DRM
layer ([mesa-drm-port.md](../design/mesa-drm-port.md)); CiukiOS writes only
platform glue and lists every change to upstream code. Priority: the owner's
Compaq Armada E500 (ATI Rage Mobility, PCI `1002:4C4D`).

## Primary sources and versions

- **Mesa 7.11.2** ([archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
  `MesaLib-7.11.2.tar.bz2` SHA-256
  `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`, the
  archive already pinned). It is the last release with the classic mach64
  DRI driver: the [Mesa 8.0 release notes](https://docs.mesa3d.org/relnotes/8.0.html)
  state "Removed all DRI drivers that did not support DRI2. Specifically, i810,
  mach64, mga, r128, savage, sis, tdfx, and unichrome were removed." The whole
  `src/mesa/drivers/dri/mach64` directory (28 files, including `server/mach64_dri.h`
  and the Makefile whose `DRIVER_SOURCES` select the units) is vendored from
  the archive; original hashes are in `third_party/mesa-7.11.2/MACH64-SHA256SUMS`
  and appended to `UPSTREAM.json`.
- **DRM module.** The mach64 DRM was never merged into Linux mainline (it lived
  only in the out-of-tree drm.git kernel trees, and in FreeBSD's `sys/dev/drm`).
  The port uses the drm.git sources from
  [libdrm-2.4.14](https://gitlab.freedesktop.org/mesa/libdrm/-/tree/libdrm-2.4.14/shared-core)
  (commit `ac71f0849928f4b2fbb69c01304ac6f9df8916a1`, 2009-09-21), the last tag
  that still ships the kernel trees: they were dropped by commit
  `9dd3613073aa2491cef440725fdfa0cf1e8f1a42` ("Drop shared-core, bsd-core,
  linux-core and scripts subdirs", 2009-11-17); the last change to the mach64
  files is `6f2479c67432` (2008-09-06). Files: `shared-core/mach64_dma.c`,
  `mach64_drm.h`, `mach64_drv.h`, `mach64_irq.c`, `mach64_state.c` and
  `linux-core/mach64_drv.c`, fetched through the GitLab API on 2026-11-19; each
  file's git blob SHA-1 matches the tag's tree (recorded in
  `third_party/linux-dri1-drm/mach64/UPSTREAM.json`, original bytes in
  `SHA256SUMS`). The FreeBSD 8.4.0 copy in the lead's f7-sources cache is the
  same code with BSD glue (cross-check only).
- **X.Org DDX** xf86-video-mach64 6.9.6 (f7-sources cache), whose DRI setup the
  glue reproduces: `atidri.c` `ATIDRIPciInit`, `ATIDRIMapInit`,
  `ATIDRIKernelInit` (`is_pci`, `dma_mode`, `depth_bpp = 16`,
  `sarea_priv_offset`), `ATIDRIAddBuffers`; `atimach64exa.c` and
  `atiscreen.c` (front, back, 16-bit depth, then the local texture heap,
  granularity `ATIMinBits((size-1)/64)` at least `MACH64_LOG_TEX_GRANULARITY`,
  minimum two 256x256 textures); `atimach64accel.c` `ATIMach64Sync` (the 2D
  register restore when `NeedDRISync` is set); `aticonfig.c` (`DMAMode`
  `async`/`sync`/`mmio`).

## Architecture and decisions

1. **The module is compiled unchanged.** `mach64_dma.c`, `mach64_state.c` and
   `mach64_irq.c` include `drmP.h`/`drm.h`; these resolve to
   `src/kernel/drivers/video/mach64/mesa/include/`, a private Linux DRM service
   header of the 2008 drm.git API (lists, maps, buffers, `drm_alloc`,
   `DRM_READ32/WRITE32` through the map's port, `DRM_COPY_*_USER` restricted to
   the copied wire payload, `DRM_UDELAY`, `DRM_INFO/ERROR` to the kernel log).
   `mesa/port.c` implements those services and one client instance;
   `mesa/build.py` links the four units into one relocatable object exporting
   only `mach64_mesa_*` (as radeon2d/mesa, drivers/agp). `mach64_drv.c`
   (Linux PCI/module registration) is vendored and not compiled, as for r128.
2. **Pseudo-DMA (MMIO) mode, PCI path.** Each instance runs the original
   `DRM_MACH64_INIT_DMA` with `is_pci = 1` and `dma_mode = MACH64_MODE_MMIO`,
   the configuration the DDX offers with `Option "DMAMode" "mmio"` on a PCI
   board. Client commands run through the original `mach64_ioctls[]` table
   (master/root-only entries refused, `DRM_MACH64_INIT` reserved to the
   platform). The module queues its buffers in a private 16 KiB descriptor ring
   and `mach64_do_dispatch_pseudo_dma` feeds them to the engine through MMIO
   with its original FIFO/idle waits. No bus master ever reads the ring or the
   eight 16 KiB buffers, so no physical DMA memory, pin, PCI command write,
   AGP aperture or GART exists; the ring's "bus address" is 0 (written to
   `BM_GUI_TABLE_CMD`, inert while `BUS_CNTL.BUS_MASTER_DIS` is set, which MMIO
   mode sets) and the buffers carry private tags. The module's default
   asynchronous bus-master mode is a later decision (below).
3. **No interrupt.** `MACH64_PARAM_IRQ_NR` answers 0 (the adapter, and the
   module through `dev->irq`), so Mesa never enables the vblank IRQ and
   `mach64_irq.c` is compiled but never installed: `CRTC_INT_CNTL` stays as the
   firmware left it.
4. **Register allow-list.** The port writes only the registers the module
   writes in MMIO mode (its `MACH64_WRITE` targets on that path, the
   `DMAOUTREG` targets of `mach64_state.c`, the setup-engine range
   `copy_from_user_vertex` admits, `TEX_0_OFF..TEX_10_OFF`, `HOST_DATA0..15`);
   `mesa_platform.c` applies the same list again. No CRTC, PLL, LCD/panel,
   clock, memory-controller or interrupt register can be written. With the
   firmware's mode and panel untouched and no i8042 access, the E500 rules of
   [hardware-baseline.md](../design/hardware-baseline.md) (firmware-first input
   lease, firmware scanout) are preserved.
5. **Preflight before the module** (the module itself verifies only the vertex
   register stream; mach64 never entered mainline partly because of this):
   colour target `DST_OFF_PITCH` must be the client's private front or back,
   `Z_OFF_PITCH` its depth buffer, the destination format its colour format;
   `SCALE_3D_CNTL` must select Gouraud (3) or texture mapping (2), never the 2D
   scaler; with texturing, `TEX_SIZE_PITCH`/`DP_PIX_WIDTH` give a complete
   single-level footprint inside the client's texture extent for the primary
   and (with `TEXTURE_COMPOSITE`) secondary texture, and the AGP texture source
   is refused; clip rectangles lie inside the drawable; blits (HOSTDATA texture
   uploads) are 8-byte aligned and land inside the texture extent; payload
   lengths and unused arguments are exact. A refused record writes nothing.
6. **Complete re-emission and 2D restore.** After every completed command the
   instance runs the original `mach64_do_dma_idle` (the DDX's
   `ATIDRIWaitForIdle`) and the owner restores its own 2D context exactly as
   `ATIMach64Sync` does with `NeedDRISync` (BUS_CNTL, SRC/DST/PAT/HOST_CNTL,
   offsets and pitches, data path, ALPHA_TST/Z/SCALE_3D/TEX cleared, scissor),
   using `m64_configure`'s values (`engine.c` `m64_dri_restore`). Each copied
   submission therefore sets every context dirty bit, and a vertex submission
   with no clip list carries the drawable's full clip (Linux would reuse the
   previous scissor).
7. **Failure classes.** A preflight refusal or the module's own vertex
   verification refusal (nothing queued, nothing written) is an error only.
   Any other failure (timeout, refused or dead register) is a fault: the port
   runs the module's own recovery `mach64_do_engine_reset` (what Mesa issues
   as `DRM_MACH64_RESET`) and the owner quarantines. Because the module nests
   its 1 s polling loops (`ring_idle` -> `ring_tick` -> `engine_reset` ->
   `ring_start` -> `wait_for_idle`), an all-ones status register or 3 s of
   accumulated delay ends the call: further writes are dropped and status reads
   come from a benign shadow so the loops unwind at once.
8. **Layout** (`mesa_owner.c` `mach64_mesa_layout`): the DDX's EXA DRI order in
   the owner's free VRAM between the scanout and the cursor page, 4 KiB guard
   pages around front, back, D16 depth and the texture heap; pitch rounded to 8
   pixels; local texture heap rounded to the DDX granularity, at least two
   256x256 textures, else the QUERY fails and GL stays software. QUERY/OPEN
   accept colour 16/32 and depth 16 only (Mach64 Z is 16-bit), so
   ChoosePixelFormat's accelerated set holds RGB565/ARGB8888 with D16 and a
   D24 request (Quake III) receives D16. Driver id 8.
9. **Presentation** copies the private front buffer to the scanout with the 2D
   blitter (`m64_present_offscreen`), after an idle and guard proof; it is the
   only path to visible memory.
10. **Backend selection.** `driver.c` nominates `mach64_mesa_backend()` as the
    family's render3d backend (DRM path only, no render3d hardware contexts).
    The f7-27 setup-engine candidate stays as the opt-in `3d=probe` boot
    diagnostic; the 2D stop runs both 3D owners' stops first.
11. **2D owner.** The existing owner (`engine.c`, the Haiku adaptation of the
    X.Org ATI driver) is kept; only the ATIMach64Sync restore and the
    off-screen present were added. Porting xf86-video-mach64's own 2D
    (XAA/EXA) is not part of this change (decision below).

## Changes to upstream code

Every changed hunk, relative to the archive bytes (`MACH64-SHA256SUMS`); the
drm.git files have **no** change.

| File (hunk, new line) | Reason |
| --- | --- |
| `mach64_context.c:88` (+6 lines) | Exact texture-destructor callback type for UBSan (`mach64DestroyTextureCallback`), as r128 (`fx-mesar128.md`); the upstream destructor is unchanged. |
| `mach64_context.c:172` | Pass that callback instead of the function-pointer cast. |
| `mach64_screen.c:337` | The Z16 renderbuffer is created with 2 bytes per pixel; upstream passed the colour cpp, which fails `driNewRenderbuffer`'s `cpp == 2` assertion on 32 bpp screens (r128 has the same fix). |
| `mach64_span.c:47` | `(void)` the locals the platform span templates no longer use. |
| `mach64_span.c:94, 99, 112, 117` | Colour `GET_PTR` maps to the copied linear attachment aliases (`cm_mach64_span_pointer`), as r128. |
| `mach64_span.c:129, 147` | D16 depth spans use the same aliases. |
| `mach64_span.c:158, 168` | Span render start/finish synchronize the aliases (`cm_mach64_span_access`) after the original flush/idle. |
| `mach64_tex.c:135` | `mach64ChooseTextureFormat` returns `GLuint`, the Mesa 7.11.2 `dd.h` callback type (UBSan function-type check), as r128. |
| `mach64_tex.c:526-528` | `mach64DDDeleteTexture` frees the GL texture object also when it has no driver object (upstream leaked it; r128's form). |
| `mach64_state.c:735-736, 743-744` (numbered patch `third_party/mesa-7.11.2/MACH64-0001-drawbuffer-retargets-draw-plane.patch`, fx-dxextras, owner decision 2026-12-08 21:30) | `mach64DDDrawBuffer` sets `drawOffset`/`drawPitch` to the front or back plane before it rebuilds `dst_off_pitch`, as `savageDDDrawBuffer` (`savagestate.c` 649-661) retargets `destCtrl.ni.offset`. Upstream set them only in `mach64DDInitState` (the back buffer of a double-buffered visual), so `glDrawBuffer(GL_FRONT)` drew into the back plane and Direct3D 7 page flips broke (fx-d3d89 report, `draw plane offset=bf000 expected=97000`). The driver left Mesa in 8.0 with this function unchanged, so there is no upstream fix to backport. The patch file's hash is listed in `MACH64-SHA256SUMS` beside the archive hash of `mach64_state.c`; `tests/host/test_mesa_mach64.py` `check_upstream` reverts it on a copy and gets the archive bytes back. |
| `mach64_native_vbtmp.h:347-391, 417-435, 468-486` (numbered patch `third_party/mesa-7.11.2/MACH64-0002-native-projective-texture-clip-interpolation.patch`, fx-d3dbeta, 2026-12-19) | `TAG(interp)`'s projective branches (`DO_PTEX`, the setups `mach64CheckTexSizes` picks for a 4-component TEX0) interpolate each end point's (s, t, q) and store S = w s, T = w t, W = w q as `emit()` does under `MACH64_PREMULT_TEXCOORDS` (`mach64_vb.h:40`). The new `TAG(ptex_point)` takes (s, t, q) of a vertex of the buffer from the attribute array `emit()` read, and of a vertex the clipper made (`tnl/t_vb_cliptmp.h` numbers them from `VB->Count`) from the stored values divided by the w of its clip coordinates. Upstream read each end point's w from `NdcPtr`, which has no row for a made vertex, multiplied the stored S and T by q as if they were s/q and t/q, and stored W = w / q, so every primitive with projective texture coordinates that crossed the clip volume was textured wrongly. The driver left Mesa in 8.0 with this template unchanged, so there is no upstream fix to backport. The patch file's hash is listed in `MACH64-SHA256SUMS` beside the archive hash of `mach64_native_vbtmp.h`; `check_upstream` reverts it on a copy and gets the archive bytes back. Test: `tests/host/test_mesa_mach64_ptex_interp.py` (`tests/host/mesa_mach64_ptex_interp_test.c`, ASan/UBSan): the vendored template passes, the archive template fails every case. |

All span changes are under `#ifdef CM_MACH64_PLATFORM_H`. Defects handled in
the adapter instead of upstream: the per-context texture heaps released only by
the last context of a share group (`retire_shared_heaps`, as r128); option
cache/info never freed by `mach64DestroyContext`/`mach64DestroyScreen`
(released before them); seven units including `mach64_context.h` before Mesa's
`compiler.h` and so taking its big-endian `<byteswap.h>` branch, hidden on Linux
by glibc (the force-included `platform.h` includes `main/compiler.h` first).
Host builds compile the three drm.git units with `-fno-sanitize=shift`: their
headers spell bit 31 as `(1<<31)` (`MACH64_DMA_EOL`); `port.c` keeps the check.

## Log lines on the E500

A GL program that gets a hardware context on the Rage Mobility produces, in
this order, in the serial/disk log (values vary with mode and window):

```
[3d] mach64-mesa owner=ready pci=1002:4c4d vram=<bytes> scanout=<bytes> heap_first=<n> heap_bytes=<n> bus_cntl=<hex8> driver=mesa-7.11.2-mach64 drm=libdrm-2.4.14-mach64 mode=pseudo-dma
[3d] mach64-mesa open width=<w> height=<h> color=16 depth=16 pitch=<px> front=<n> back=<n> depth_offset=<n> texture=<n> texture_bytes=<n> granularity=<l> mode=pseudo-dma
[mach64-drm] Setting FIFO size to 128 entries          (only if the firmware left 192)
[mach64-drm] descriptor ring: cpu addr <pointer>, bus addr: 0x00000000
[mach64-drm] Forcing pseudo-DMA mode
```

The `owner=ready` line appears once per mode generation; `open` and the three
`[mach64-drm]` lines once per GL device. A failure adds
`[3d] mach64-mesa quarantine reason=<control|present|close_proof|transfer|open_idle|backend|heap_release> error=<-errno>`,
preceded by the module's own `[mach64-drm:<function>] *ERROR* ...` and register
dump lines; 2D and software GL continue. The existing
`[accel] mach64 ready=1 ...` line of the 2D owner is unchanged. Absence of the
`owner=ready` line with a GL program running means the program stayed on the
software provider (no lease, no D16 format, or too little VRAM).

## Verification

Exact commands and results are in `build/codex/mesamach64-report.md`. Host
evidence: real Mesa 7.11.2 mach64 GL replayed through the copied wire into the
unmodified module and an independent register/VRAM decoder
(`tests/host/mesa_mach64_mock.h`, its own register numbers): Quake III states
(two-unit composite texturing, LEQUAL depth, blend factors), clears, swaps,
HOSTDATA texture uploads byte-exact, hostile records and module-refused vertex
streams writing nothing, MMIO-mode initialization log lines, bounded hung-engine
paths, share-group heap retirement, linear attachment transfers; the
production dispatcher/owner fixture (lease, pid, token, generation, D16-only
QUERY, guards, retention, quarantine); and the production WGL/opengl32 front end
(D24 request on D16 hardware, ten GPU frames, RGB565/D16 software span round
trips, sharing, front-buffer flush, permanent software fallback). ASan/UBSan
with leak detection and an independent UBSan tier; Mesa also builds for the PE
personality and the native SDK. Host evidence is not raster, timing or hardware
qualification.

## Amendment 2026-11-25 (fx-legacydrm round 6): bus-master DMA, the DDX's default

Decision record and sources: `docs/design/mesa-drm-port.md` L.12.4. Item 2 above
is superseded where the owner offers pinned DMA memory (the kernel platform
always does): the instance requests `MACH64_MODE_DMA_ASYNC`, the default of
xf86-video-mach64 6.9.7 (`aticonfig.c` 375), with `is_pci = 1`; the descriptor
ring (16 KiB, size-aligned bus address, as the DRM's `_DRM_CONSISTENT` map) and
the eight 16 KiB buffers are pinned, physically contiguous memory with their real
bus addresses, and PCI bus mastering is on while such a client is open. The
module's own `mach64_bm_dma_test` decides; when it fails the module falls back
to pseudo-DMA by itself and the instance runs exactly as item 2 describes.
Item 4's allow-list gains, for a bus-master instance only, `DST_HEIGHT_WIDTH`
(the kick) and `PAT_REG0/1` (the DMA test). Because the chip then executes the
buffers itself, the port's preflight checks every register of every run of a
VERTEX payload against upstream's setup-engine set (`copy_from_user_vertex`
checks only a run's first register; a run writes `count` consecutive
registers): a run that starts in the set and reaches `SETUP_CNTL` or beyond is
refused before the module runs, in both modes. Requests return while the bus
master runs; the claim is parked between requests and the display worker's poll
releases it after 20 ms (or at once for a mode change): release = the module's
`mach64_do_dma_idle`, then the 2D context restored. PRESENT, transfers, close and
another client's open end the run first. New log lines:

```text
[3d] mach64-mesa bus-master enable=<0|1> result=<errno>
[3d] mach64-mesa dma mode=<bus-master-async|pseudo-dma>
[mach64-drm] DMA test succeeded, using asynchronous DMA mode
[mach64-drm] DMA test failed (ret=<n>), using pseudo-DMA mode
```

A release failure adds `[3d] mach64-mesa quarantine reason=bus_master_release`.
Host evidence (`build/codex/legacydrm-report.md`, round 6): the real Mesa session
again against the mock's bus-master descriptor engine running two status reads
behind per descriptor (every register it executes inside the allow-list), the
DMA test and its fallback, a stalled engine's bounded release with upstream's
reset, the owner's open/retain/present/transfer/close, and the lock model's
parked runs. Real Rage Pro / LT Pro / Mobility evidence is still needed.
