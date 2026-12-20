# Static Mesa and DRM port framework

The owner-approved [directive](../directives/fx-mesasavage.md) replaces incremental
fixed-function reimplementations with complete upstream Mesa drivers and their
DRM command verifiers. The initial driver is Savage; the framework boundaries
below are shared by subsequent graphics families.

## Shared boundaries

- `sdk/mesa/build.py` selects classic core, GLSL, TNL, VBO, swrast, swrast_setup,
  math, GL dispatch and common DRI translation units from upstream source lists.
  The native SDK and PE personality use the same core.
  `dri_platform.c` owns the one libdrm personality and fake-fd registry;
  family adapters register command callbacks and version/mapping metadata. No target configure
  executable runs. The PE CRT boundary uses CiukiOS's existing Wine CRT.
- The WGL bridge selects a registered Mesa adapter from the qualified device's
  numeric driver identity. WGL and GL forwarding do not name display chips.
  Registering another family adds its complete upstream DRI directory and a
  platform adapter to the recipe, without forking core or WGL dispatch.
- `src/kernel/drivers/video/drm/` owns copied control requests, process/token/
  generation/handle binding, an exclusive heap client and teardown. The bound
  render3d backend nominates `struct drm_driver`; generic code never probes PCI.
- `CIUKI_R3D_DRM` is the shared device-control operation of the existing copied
  `W32_RENDER3D` channel, available to native and Win32 clients. QUERY and OPEN
  carry requested width/height, color bits in `format`, depth bits in `levels`,
  and return `ciuki_drm_info`. CONTROL uses the upstream module's command number
  in `resource`; command buffers use `ciuki_drm_cmdbuf` followed by commands,
  vertices and rectangles. All lengths are fixed-width, overflow checked, and
  contain no client pointers. Event count is returned in `sequence_lo`.
- UPLOAD/READ select a texture or attachment with `format`, and a byte offset
  with `resource`. They copy bounded RAM blocks. Clients receive private heap
  offsets, never physical addresses, MMIO mappings or hardware DMA authority.
- Every mutable request runs under the render3d service reservation, one
  holder at a time, under a verified live display lease and frame exclusion.
  The display worker's poll takes it for the requests it runs (OPEN, CLOSE,
  UPLOAD/READ, PRESENT and the poll's own work); CONTROL and CONTROL_REF run
  in the calling thread, as a Linux DRM ioctl runs in the caller's process
  context (`drm_ioctl` -> `drm_ioctl_kernel`, Linux v6.1.100
  `drivers/gpu/drm/drm_ioctl.c`), with the reservation standing for
  `drm_global_mutex` (fx-q3cpu rounds 3 and 4, `docs/validation/fx-q3cpu.md`
  sections 9 and 10). A CONTROL record is copied once into a retained kernel
  buffer before the reservation is taken; CONTROL_REF (Savage) names the
  caller's ranges, which the driver copies once. Since fx-q3cpu round 5
  (section 11) the rage128, radeon, unichrome and nouveau ports take
  CONTROL_REF too, with a `ciuki_drm_ioctl_ref`: the kernel copies its
  argument (the family's record head, at most
  `CIUKI_DRM_IOCTL_ARGUMENT_MAX` bytes) once, as `drm_ioctl` copies the ioctl
  argument, and the port copies the data range once where upstream calls
  `copy_from_user`/`copy_to_user` (through the transport's `drm_user_copy`).
  After every CONTROL or CONTROL_REF the transport copies the family's reply
  bytes of the record (or argument) back to the caller, as Linux v6.1.100
  `drm_ioctl` copies `out_size` bytes of kdata back after the handler, also
  after a handler error; `out_size` is the driver's `control_out` (unichrome
  ALLOCMEM, nouveau's _IOR/_IOWR ioctls, i810's and mga's SAREA copies;
  none for the families whose results travel in the render3d arguments). A
  failing copy back is `EFAULT`. Since round 6 (section 12.4) radeon's
  private GART write (the client's GART heap mirror) is the one copy too,
  from the caller straight into the GART pages
  (`radeon_mesa_host.gart_write_user`). The read-only DRM QUERY exception
  uses the nominated owner's layout planner without reserve/open/clear/DMA
  operations and grants no rendering authority; see
  [the private capability contract](wine9-direct3d-port.md#private-capability-query). Closing or revoking the lease cannot
  recycle a heap beneath an executing request. A failed idle/guard proof
  retains the client and owner resources and closes admission.
  Retirement checks private linear guard pages after idle proof on that same
  worker; it does not require raster qualification or normal drawing admission,
  which mode teardown has already revoked. It emits no drawing commands.

The native endpoint is `/dev/dri/card0`, opened read/write and controlled with
`CIUKI_SYS_DEVCTL`, command `W32_RENDER3D`. Byte reads/writes are rejected.
It binds the same copied dispatcher as Win32. It does not provide Linux ioctl
numbers, Linux fd authentication or unrestricted mmap.

## Family modules

A module implements `open`, `close`, `control`, `transfer` and `present`. `open`
uses the already qualified display owner and its reserved VRAM heap. It creates
private front/back/depth/texture extents with guards. The initial Savage module
uses local memory and PIO only; the upstream DMA/AGP lifecycle is retained as
source but excluded from admission. Since fx-agpport the Savage module also
gives each client the AGP texture heap of the X.Org DDX (SAVAGEDRIAgpInit, 16
MiB at AGP 1x) through the Linux v6.1.100 agpgart port
(`src/kernel/drivers/agp/`, `include/ciuki/agp.h`) when the bridge comes up;
the kernel copies textures into its pages (`CIUKI_DRM_AGP_TEXTURE`) and the
verifier binds AGP texture addresses to it. Command and vertex DMA stay off,
as upstream does on SuperSavage. Since fx-savagefam the module serves every chip
the X.Org DDX runs DRI on (Savage3D/MX/IX with the S3D register set, the Savage4
family, SuperSavage), each with the descriptors, clip emitter and checks of its
register set, in upstream's `DmaMode "None"` (faked DMA) on every class
([savage-family-3d.md](savage-family-3d.md)). Its Linux verifier and fake-DMA buffering
stage output transactionally before the existing owner's bounded PIO transport.
Invalid streams emit no prefix. Additional Ciuki checks bind destination/depth
registers and complete texture footprints to those private extents.

Only an authenticated PRESENT can address the visible framebuffer. Savage's
ordinary swap is adapted to an explicit private destination bitmap. Presentation
then uses the existing qualified owner's GPU copy and shared-state restoration.
The old qualification probe, clocks, quarantine and recovery remain the gate.

## Validation boundary

Host GL tests call the real core and DRI driver, then replay the resulting
streams through the actual ported verifier into a packet-decoding mock. This
proves state coverage, protocol validation and accounting, not raster precision,
FIFO timing, mode changes or silicon performance. The lead supplies canonical
image, acceptance and T23 evidence. The implementation report records exact
commands, sanitizer results and any remaining platform work.

## Adding a family

1. Vendor the complete upstream DRI driver and its matching DRM verifier,
   preserving original hashes and notices. Add its source list and private
   headers to the common Mesa recipe; do not fork classic core or GL dispatch.
2. Implement a `cm_driver` adapter and add it to `sdk/mesa/drivers.c`. The
   adapter handles only DRI screen/context glue and its upstream control-wire
   encoding. `device.c` continues to own copied transfers, shared shadow
   storage and device lifetime. The family ID returned by kernel QUERY/OPEN
   selects the matching adapter. IDs are private registry values (Savage 1).
3. Set the already nominated backend's `drm` operations. `open` plans private
   guarded extents within the owner's reserved heap; QUERY returns metadata
   without starting a client. On failure `open` frees partial allocations.
   A failed `close` retains everything until idle/recovery can prove release.
4. Keep the process/lease/generation/exclusive-heap dispatcher and native
   device node unchanged. The module's `control` validates its own wire
   layout, stages verifier output, and submits through that family's existing
   qualified owner. It must not start another PCI/MMIO owner.
5. Replay actual Mesa GL command streams through the module and shared WGL
   bridge with independent packet assertions, bad-tail rejection, ownership
   and teardown cases, and frame-cost counters. Silicon qualification and
   timing remain separate evidence supplied by the lead.

The node's existence never implies hardware admission. WGL contexts that have
no delegated display lease at their first bind retain the existing provider
for their lifetime. Ordinary GL calls and later binds never promote such a
context, because its GL objects and state belong to the initial provider. An admitted Mesa
context is bound to its lease generation, geometry and format; a changed
lease or geometry fails binding/presentation explicitly. Context retargeting
would need preservation of GL state, shared textures and heap residency.
The initial port does not silently recreate an application's GL context.

Native static-Mesa clients can use `sdk/mesa/build.py --sdk <SDK>` and the
private `cm_device` adapter with `/dev/dri/card0` DEVCTL. The installed native
`libGL` remains its existing provider; this directive integrates the WGL
personality. No public SDK API or per-machine image is introduced.

## Radeon R100/R200 (fx-gap61 G5)

The Radeon family follows the same boundaries with two refinements recorded
in [fx-gap61-gpufam](../validation/fx-gap61-gpufam.md): the Linux v4.4 DRI1
radeon module is compiled unchanged against a private Linux service header
(as the agpgart and HID ports) and runs twice, as the client verifier on a
register file and as the owner's CP transport; and the adapter keeps one
`__DRIscreen` per device for every context, because the legacy Radeon
buffer-object manager numbers handles per screen. Both Mesa drivers (radeon
and r200) share one compilation of their byte-identical common sources.

## Mach64 Rage Pro/LT Pro/Mobility (fx-gap61 G5)

[fx-mesamach64](../validation/fx-mesamach64.md): the drm.git mach64 module
(libdrm-2.4.14 shared-core, never merged into Linux mainline) is compiled
unchanged against a private Linux DRM service header, as for Radeon, and runs
one instance per client in the mode the X.Org DDX offers as DMAMode "mmio":
`is_pci`, a private 16 KiB descriptor ring and DMA buffers that no bus master
ever reads, and the module's pseudo-DMA dispatcher feeding the queued
register writes to the existing owner's MMIO page. After every submission the
owner restores its 2D context as xf86-video-mach64's ATIMach64Sync does, so
each submission re-emits the complete 3D context. Bus-master DMA (the
module's default asynchronous mode) is not admitted.

## fx-glwindow amendment: windowed DRM clients

A DRM client's authority is the present lease **or** a window region the
desktop gave the caller ([GPU window regions](gl-window-regions.md)): its
token is the drawable handle (`W32_DISPLAY_DRAWABLE`), OPEN takes the
drawable's size, and `CIUKI_DRM_PRESENT_WINDOW` copies the named intact plane
into the drawable's visible boxes (Linux v6.1 `savage_dispatch_swap`, one
copy per clip box), waiting for that copy before it returns. The lease
presentations (`PRESENT`, `PRESENT_PLANE`) stay lease-only. The Mesa
`__DRIdrawable` is unchanged (x = y = 0, one full clip rectangle): the
buffers are drawable-sized and the kernel owns the screen position.

## fx-anim3d amendment: the desktop's own animation client

A third authority beside the present lease and the window region
([window animations, section 16](window-animations.md#16-large-closes-and-minimises-through-the-3d-engine-fx-anim3d-2026-11-22)):
the supervisor desktop holding a presentable display grant of this
framebuffer generation, with `CIUKI_DRM_DESKTOP_TOKEN`
(`core/display_drawable.c display_desktop_drm_live`), as an X server owns
the DRI1 front buffer. Its requests go through
`display_desktop_drm_control`: OPEN takes the screen's size; lease and
window presentations and READ are refused; `CIUKI_DRM_PRESENT_BOXES`
(kind 11 since round 2; kind 10 is fx-q3cpu's CONTROL_REF) copies the named intact plane into screen boxes of a
`ciuki_present_drawable` record (x = y = 0, the client's size, boxes inside
the screen and pairwise disjoint) through the family's `present_window`, under
the drawable lock, and returns once the copies completed. Family obligations
(Savage, `savage3d_owner.c mesa_open`): no AGP heap for this client, and (round
1 only) no zero-fill of its heap (no READ, and it presents only boxes it drew whole
in the same frame); round 2 zero-fills it as every client's, see the round-2
amendment below. Shared rules (`drm.c`): QUERY with the desktop token answers
EBUSY beside any client or hardware render3d context; any other process's OPEN,
and a hardware render3d context (`render3d.c`), closes the desktop's client
first (`drm_yield_desktop`, record `[3d] desktop yield`); a refused close keeps
it and the other request gets EBUSY. The native personality's RAM images of
this client are mapped lazily (`device.c cm_device_open_lazy`: no backing for
the 31 MiB span aperture until a span access, none for the card heap below its
texture heap). The desktop's static Mesa registers the Savage adapter alone
(`apps/desktop/anim3d_mesa.c`); its GL calls are `sdk/mesa/compositor.c`,
replayed through the real driver and verifier by `tests/host/mesa_anim3d_test.c`.
Besides the motions the desktop opens this client once a session for its
calibration (`cm_comp_probe`: one strip drawn at scale one over a window's box
into the private front plane, then glFinish, i.e. Mesa's `WAIT_IDLE_EMPTY`
through the verifier's BCI event emit and wait; nothing is presented), so the
3D path is chosen with the machine's measured fill rate.

## fx-anim3d round 2 amendment (2026-11-22): write-combined texture uploads, lazy texture-heap zeroing

Lead decisions of 2026-11-22 08:33 (directive `docs/directives/fx-anim3d.md`, items 1 and 4); design in
[window animations, 16.7](window-animations.md#167-round-2-lead-decisions-of-2026-11-22-0833).

- **Write-combined uploads (every Savage client).** Linux v6.1 `savage_bci.c` 586-656
  `savage_driver_firstopen` maps the frame buffer and the tiled aperture `_DRM_FRAME_BUFFER,
  _DRM_WRITE_COMBINING` (647-648, 652-654), and Mesa 7.11.2 stores texels through that map
  (`savage_xmesa.c` 234-235, `savagetex.c` 267/290). CiukiOS keeps the client away from video memory:
  `savage3d_owner.c heap_wc_map` extends the framebuffer's MTRR range over the heap when a client reserves it
  and maps a kernel-only write-combined alias (`docs/design/framebuffer-write-combining.md`, round-2
  amendment); `savage3d_mesa_transfer` copies a card-texture upload through it in 64 KiB windows with the
  engine idle and drains before the next command (`savage3d_device.write_block`). Without the alias the
  uncached word stores remain. A new record at close, `[3d] mesa texture wc_bytes= uc_bytes= lazy_zeroed_bytes= lazy=`, counts both.
- **Zeroing.** Every client's planes (front, back, depth, guards) are filled at OPEN. A game client's card
  texture heap is filled there too; the desktop's animation client's is zeroed at first use, page by page,
  as Linux TTM clears memory at allocation, not the pool at open: Linux 6.18 `include/drm/ttm/ttm_tt.h`
  61-62 ("TTM_TT_FLAG_ZERO_ALLOC: Set if the pages will be zeroed on allocation") and 266-276
  (`ttm_tt_mark_for_clear`: "the next time the page vector is populated, the pages will be cleared"),
  `include/uapi/drm/amdgpu_drm.h` 134-135 (`AMDGPU_GEM_CREATE_VRAM_CLEARED`: "the memory should be in VRAM
  and cleared"); read from the headers installed on the build host (`/usr/src/linux-cachyos-lts`, 6.18.55),
  the v6.1 sources could not be fetched. The kernel learns a page's first use when the client uploads into
  it (the rest of each stale page the upload does not cover is zeroed first), reads it (zeroed first), or a
  verified command buffer samples it: `mesa_drm.c texture_valid` computes every enabled unit's whole
  footprint and calls the new optional `mesa_drm_host.use`, and `savage3d_owner.c lazy_use` zeroes the stale
  pages there (CPU, through the write-combined alias when present) before the words reach the engine; the
  engine never touches a stale page. Paletted formats are refused by the verifier, so the palette address
  is never fetched. Records `[3d] mesa zero bytes= us= lazy_texture= texture_bytes=` (each OPEN) and
  `lazy_zeroed_bytes=` in `[3d] mesa texture` (at close).
- **The desktop's client** makes no shadow status page attempt (fx-q3cpu round 6's durable marker), as it
  makes no AGP attempt; and its `CONTROL`/`CONTROL_REF`, which run in the calling thread since fx-q3cpu
  round 4, are authorised by `display_desktop_drm_control` there as on the display worker.

## fx-anim3d round 3 amendment (2026-11-22): lazily zeroed planes for every client, the desktop's asynchronous copies

Lead decisions of 2026-11-22 11:32 (directive `docs/directives/fx-anim3d.md`, items 1, 2 and 4); design in
[window animations, 16.9](window-animations.md#169-round-3-lead-decisions-of-2026-11-22-1132).

- **One zeroing rule for every client.** Nothing is filled at OPEN any more (`savage3d_owner.c mesa_open`:
  `[3d] mesa zero bytes=0 ... lazy_texture=1 ... lazy_planes=1`): every 4 KiB page of the private heap but the
  guard pages starts stale and is zeroed before its first use, as Linux TTM clears a buffer object when its
  pages are populated (`ttm_tt.h` 61-62, 266-276; round 2). The first uses the kernel sees:
  - a verified draw: `mesa_drm.c draw_planes`, called from `ciuki_savage_draw` where upstream dispatches the
    draw, takes its vertices' bounds a pixel wider inside the clip rectangle upstream emitted for this box
    (`savage_dispatch_draw` emits one per box before its draws: Linux v6.1 `savage_state.c` 985; the port
    wraps `emit_clip_rect`), and names the colour plane DESTCTRL selects (front or back: `targets_valid`)
    and, when `zBufEn` (Mesa `savage_3d_reg.h` `savageRegZBufCtrl_s4` bit 5) is set, the depth plane;
  - SAVAGE_CMD_CLEAR and SAVAGE_CMD_SWAP: two `CIUKI_DRM_PORT` hooks in `savage_state.c`
    (`ciuki_savage_clear`, `ciuki_savage_swap`) name their boxes; a full-mask clear and a swap's front
    destination write their wholly covered tiles completely (no zeroing of those);
  - a presentation (the boxes copied, the whole plane for a lease), a plane transfer (the rows it touches),
    the frame record's centre-pixel reads, a texture footprint or upload (round 2).
  The new optional `mesa_drm_host.plane(ctx, plane, x1, y1, x2, y2, covered)` carries the boxes;
  `savage3d_owner.c mesa_plane_use` turns a box into byte runs of the tiled plane (row-major 2 KiB tiles of
  32x16 or 64x16 pixels: xf86-video-savage 2.3.9 `savage_driver.h` 253-264, `savage_driver.c` 4062-4089) and
  `lazy_range` zeroes the stale pages of each run (CPU stores through the write-combined alias; the engine
  never touches a stale page). Per-region stale counters return at once for a clean plane. At close,
  `[3d] mesa texture ... plane_zeroed_bytes=`.
- **The desktop's asynchronous copies.** `CIUKI_DRM_PRESENT_ASYNC` (abi.h) on PRESENT_BOXES: on the retained
  ring (`present_overlap=1`) `mesa_present_from` queues the copy and returns 1 (`R3D_WINDOW_ASYNC`), the claim
  parked with it; the next presentation waits for its ticket first (one frame in flight, Mesa 7.11.2
  `savageioctl.c` 457-473). A PRESENT_BOXES with no box is the finish (`R3D_WINDOW_FINISH`:
  `savage3d_mesa_sync`). A synchronous desktop copy now gives the engine back as well (`R3D_WINDOW_RELEASE`):
  parked, the claim refused the desktop's own presents (`fbdev_accel_request`: `accel_inflight`) until the
  display worker released it. A windowed swap of another process keeps its old behaviour (it waits for its
  copy and stays parked).
- **Write-combined range for every Mesa client** (lead decision 4: accepted). Quake III's card-heap uploads
  take it too; the T23 model prices its first match frame's 12,228,608-byte burst at 394 ms uncached (352 ms
  measured on the trial machine, `docs/validation/fx-gq3.md`) and 114 ms write-combined (101 ms at the
  T23's measured 6.33 ns a byte).

## fx-anim3d round 4 amendment (2026-11-22): the desktop on the retained ring, windowed swaps that give the engine back, CPU presents through a parked claim

Lead decisions of 2026-11-22 17:40 (directive `docs/directives/fx-anim3d.md`, items 3, 4 and 6); design in
[window animations, 16.11](window-animations.md#1611-round-4-lead-decisions-of-2026-11-22-1740).

- **The desktop's client is always on the retained ring.** `savage3d_owner.c mesa_open` sets
  `present_overlap` (and the engine's `drm_overlap`) for `CIUKI_DRM_DESKTOP_TOKEN` whatever
  `display3d.cfg present_overlap` says; that switch stays the games' (default 0). The desktop's frames are
  queued one in flight (`CIUKI_DRM_PRESENT_ASYNC`), as Mesa 7.11.2 `savageSwapBuffers` (`savageioctl.c`
  457-473) waits only for the previous frame's event. Owner test variant 83 checks it with the switch off.
- **The engine's solid fill for the desktop's front plane** (item 4). The desktop clears an image box of its
  front plane with `glClear` under a scissor of the box (`sdk/mesa/compositor.c cm_comp_clear`). Mesa 7.11.2
  emits it as `SAVAGE_CMD_CLEAR` (`savageioctl.c savageDDClear` 328-430: full colour mask; the scissor cuts the
  drawable's cliprect in `savageFlushCmdBufLocked` 576-600, and `savagestate.c savageDDScissor` 621-635
  flushes what was buffered with the old scissor first); the pinned verifier executes it as one
  `BCI_CMD_RECT` fill a box (Linux v6.1 `savage_state.c savage_dispatch_clear` 827-900, the rectangle fill
  xf86-video-savage's `SavageSolid` uses). `ciuki_savage_clear` names the front plane with `covered`, so
  `mesa_plane_use` marks the wholly covered tiles clean and zeroes nothing with the CPU (the desktop widens
  the box to whole 4 KiB pages of whole tiles). Nothing new in the kernel: the round-3 clear hook already did
  this for every client.
- **Every windowed DRM swap gives the engine back** (item 6). `display_drawable.c` passes `R3D_WINDOW_RELEASE`
  for a windowed client's `PRESENT_WINDOW` and for its repaint, so `mesa_present_from` ends the copy with
  `savage3d_mesa_sync` (drain and release) instead of `savage3d_mesa_wait` plus park: no claim stays parked
  for the display worker's 20 ms release (`SAVAGE3D_MESA_HOLD_US`) after another process's copy. The client
  pays one claim entry at its next request a frame (it used to pay one a request before fx-q3mesa3, about
  22 a Quake III frame).
- **The front buffer of an exclusive full-screen client is the scanout** (fx-q3scanout, owner decision
  2026-12-04; `docs/validation/fx-q3scanout.md`, contract in `drm.h` "exclusive full-screen front buffer").
  The client of the present lease at the leased mode (`render3d_service.screen_lease`, `drm.c
  drm_screen_lease`) gets upstream's meaning of the front buffer: from its first swap of the whole drawable
  `SAVAGE_CMD_SWAP` copies the back plane to the scanout (`mesa_drm_front_target`, `savage3d_owner.c
  mesa_front2d`) and `CIUKI_DRM_PRESENT` publishes without a copy (`savage3d_mesa_publish`): one full-screen
  engine copy a frame instead of two. CPU access to the front plane addresses the scanout; a 3D draw into the
  front buffer first copies the scanout into the private plane (`savage3d_mesa_capture`). Each such swap is
  the engine's visible batch (`drm_visible`) and tells the lease's software pointer
  (`fbdev_render3d_scanout_written`). Window drawables, the desktop's client and smaller modes keep the
  private front and the presentation copy.
- **CPU presents through a parked claim.** Before the claim parks, `savage3d_owner.c mesa_park` tells fbdev
  whether anything queued writes the scanout (`fbdev_render3d_park_screen`: `drm_visible <= drm_done`, the
  engine not quarantined). While a claim is parked with that proof, `fbdev_present_native_rows`/`_spans` (the
  desktop's row presents) write the visible rows without taking the drawing claim and without synchronising
  the engine (`fbdev.c present_begin_cpu`): the pixels they write are none a queued command writes, and the
  presenter lock they hold keeps the client from resuming (or from its own CPU transfers) meanwhile. Resume
  and leave forget the proof; engine requests and batches are refused as before (the engine is the
  client's). `tests/host/fbdev_test.c parked_present_tests`.

## fx-anim3d round 5 amendment (2026-11-22): the desktop's client beside the 2D cache, one colour plane

Lead decision of 2026-11-22 21:25 (directive `docs/directives/fx-anim3d.md`, item 1); design in
[window animations, 16.13](window-animations.md#1613-round-5-lead-decisions-of-2026-11-22-2125). As X.Org's
savage driver gives EXA the video memory below its DRI buffers (xf86-video-savage 2.3.9 `savage_accel.c`
`SavageInitAccel`: `EXAendfb = backOffset`), the desktop's animation client now leaves the 2D cache the rows it
needs.

- **ABI (no new record or constant).** On `CIUKI_DRM_DESKTOP_TOKEN`'s QUERY and OPEN, `resource` is the number
  of off-screen rows (scanlines of the screen's pitch, from the first row after the screen) the 2D cache keeps;
  0 keeps none. Other tokens ignore it (abi.h comment at `CIUKI_DRM_PRESENT_BOXES`).
- **The partial hand-over.** `drm.c` passes the rows to the backend's reserve through
  `render3d_service.keep_rows` (only during that OPEN). `savage3d_owner.c keep_base` computes the client's first
  heap byte (the heap's first byte plus rows x pitch, page aligned); `reserve_heap` asks the 2D owner to keep the
  rows (`savage2d.h cache_keep_rows`, consumed by `savage2d_cache_transfer`), checks that the free run is exactly
  the claimed part, claims and maps only `[heap_base, heap end)` (`claim_heap`; `linear`, the write-combined
  alias `heap_wc`, `memory_read/write`, `memory_write_block` and `lazy_zero` are relative to `heap_base`), and
  logs `[3d] runtime state=reserve ... keep_rows= claimed_first=`. A borrowed cache with another split is given
  back first (refused while it cannot be). `mesa_open` lays the desktop's client out from that byte (QUERY
  answers the same layout; ENOMEM when the planes and `SAVAGE3D_TEXTURE_MIN` no longer fit; an OPEN whose layout
  is not the claimed one is EAGAIN).
- **The 2D side.** `owner.c savage2d_cache_transfer` with `cache_keep_rows`: the whole off-screen claim is
  released and the kept rows claimed again alone (`offscreen_reclaim`), `s->rows` and the DDX's rows end at them,
  the write-combined alias maps only them (`offscreen_live_end`), their contents and write proof (`write_state`,
  `offscreen_ok`) stay. `fbdev_render3d_cache` still advances the cache epoch for the take (the desktop places its
  caches anew in the kept rows); every engine request beyond them is refused by the existing bounds
  (`offscreen_end`/`row_band`, batch snapshots of the target size). The return releases the kept claim and claims
  the whole area again without a new proof: the kept rows were never the 3D owner's, and the desktop placed no
  cache beyond them in that epoch. A keep that would leave the 3D owner nothing, or a split of a split, is EINVAL.
  `tests/host/savage2d_test.c` (the partial take, its bounds through fbdev, the return, a whole take after it).
- **One colour plane for the desktop's client.** The desktop draws into its front plane only (a single-buffered
  visual, `sdk/mesa/compositor.c`; Mesa 7.11.2 `savageCreateBuffer` creates no back renderbuffer for it) and
  presents boxes of it (PRESENT_BOXES), so `mesa_open` gives `CIUKI_DRM_DESKTOP_TOKEN` no back plane: `back =
  front`, the depth plane after the front plane's guard gap; its card texture heap is a colour plane (and 8 KiB)
  larger. `mesa_drm.c config_valid` accepts exactly that alias (every other pair of regions stays disjoint),
  `draw_planes` names the front plane first (identical for every other client), and `mesa_plane_use` treats the
  alias's BACK as the front plane, so the lazy zeroing stays exact (a SWAP reads the back plane first, which
  zeroes the stale pages, before its covered front write marks tiles clean). Linux v6.1 `savage_do_init_bci`
  takes the offsets as given. Every other client keeps three planes. Owner test variant 83 (the layout, QUERY
  and OPEN with 429 rows kept, the claim and the transfers after them, ENOMEM when nothing fits) and the
  real-Mesa replay (`tests/host/mesa_anim3d_test.c`: 24 strips drawn and presented by a single-buffered context
  from the heap after 429 kept rows, the verifier accepting every buffer, only front-plane footprints).

## fx-q3exit amendment (2026-11-23): one lifetime exclusion for open, close and teardown

Directive `docs/directives/fx-q3exit.md` (rounds 1-3), evidence `docs/validation/fx-q3exit.md` sections 2 and 7.
Linux v6.1 `drivers/gpu/drm/drm_file.c` runs a legacy driver's `drm_open` and `drm_release` (and the device's
`drm_lastclose`) under `drm_global_mutex`, and `fs/file_table.c` releases a file only after its last reference
(`fput` -> `__fput` -> `drm_release`); an ioctl holds a file reference while it runs. The framework keeps the
same three rules with two fields of `struct render3d_service` (`render3d.h`):

- **`drm_exclusive`, the lifetime exclusion.** Held by a client close (`drm_close_service`, a CLOSE request, the
  reap of a dead lease, the desktop client's yield), by an OPEN from before its reserve to its publication or
  rollback, and by the service teardown `render3d_close` (and `render3d_close_requalified`) for the whole
  teardown, also when no client is open. A try-lock: a second holder is refused `EBUSY`, which every caller
  treats as transient (the reap retries at its next poll, fbdev's accelerator stop and the lease revoke retry
  the mode set). Never a sleeping wait: the stop holds fbdev's presenter, which an OPEN's reserve takes
  (`fbdev_render3d_prepare`).
- **`drm_users`, the client's references.** A client request, the reap's lease validation and poll, and the
  readers `drm_client_owned`/`drm_client_desktop` take one before they read the client (`drm.c` `drm_use`); a
  close is refused `EBUSY` while one is held, so a client is never freed beside a user. A holder of a reference
  never closes (its own close would be refused): the reap drops its reference before it takes the exclusion,
  then closes only the same client (handle, pid, token, generation re-checked).
- **OPEN admission.** OPEN checks the admission before it takes the exclusion and again under it, before the
  reserve and before the publication; a device lost while the driver's open ran (another thread's stop) rolls
  the client back (driver close, unreserve, free). A rollback close the driver refuses keeps the client
  published for the existing close paths (a failed close retains it); the service refuses every request.
- QUERY stays outside the exclusion (metadata only: no reserve, open, clear, I/O or mapping); it is refused
  `EBUSY` while the exclusion is held. `drm_client_pid` is for a caller inside a request of the client.

## fx-gldemo2 amendment (2026-11-23): the desktop and its pointer beside a claim that is never given back

Directive `docs/directives/fx-gldemo2.md`, evidence and measurements `docs/validation/fx-gldemo2.md`. The round-4
release (`R3D_WINDOW_RELEASE`) needs a swap copy; Graphics Demo's windowed cube (T23 upd12q boot 70) rendered
with no published box and re-armed `SAVAGE3D_MESA_HOLD_US` with every frame's controls, so its claim stayed
parked for as long as it ran. The rules, after the DRI1 hardware lock (a holder is marked contended when
another waits and gives the lock back: Linux 6.1 `drm_lock.c drm_lock_take`, `_DRM_LOCK_CONT` in
`include/uapi/drm/drm.h`) and the Windows 98 display model (Resource Kit ch. 24: minidrivers use the DIB
engine for "on-screen operations that do not pass to the adapter for hardware acceleration"):

- **The pointer's registers are not the claim's.** `fbdev.c render3d_claim_parked` (any parked claim, a lease
  or not): the desktop's `CURSOR_SET/MOVE/SHOW` and the kernel tracker's move (`fbdev_cursor_track`) pass a
  parked claim, as a lease's did since fx-hlcursor (xf86-video-savage 2.3.9 `savage_cursor.c`: CRTC registers
  and the cursor's own image area). `CACHE_EPOCH` (a counter) is answered through any claim, so the desktop
  learns that the 3D heap took the off-screen rows.
- **The desktop's CPU present passes a parked claim** under the round-4 proof (`present_begin_cpu`): also
  `fbdev_present`, the path of `grants.c grant_present` (round 4 covered only the row presents). No engine
  sync: the engine is the client's.
- **A running job is waited for, bounded.** `grant_present` waits for a 3D job (`fbdev_render3d_claimed`),
  one scheduler tick at a time, up to `GRANT_PRESENT_CLAIM_WAIT_MS` (20) a present, instead of failing the
  desktop's frame (a DRI1 2D request waits on the lock the client holds while it emits its commands).
- **The desktop draws with the CPU while the engine is another claim's.** `OFFSCREEN` (asked every frame)
  answering `EBUSY` makes the frame a CPU frame (`restore_cpu_frame`: no batch, no cache copy, no scroll or move
  copy, no flip); an engine request refused `EBUSY` inside a frame keeps the frame's damage for a CPU retry
  instead of a whole-screen recovery frame (a move and a flip keep the recovery frame); busy cache uploads are
  not failures. The frame reports its engine answer (`engine_error`) before `errno`, so a refusal is `EBUSY`
  and the display watchdog (fx-picfreeze) does not act on it. Record: `[desktop] engine-busy` (at most every 2 s).
- Engine requests and batches of the desktop are still refused while the claim is held (the engine state is the
  client's); no release on contention is added (a later step if the T23 shows the 2D path is needed beside GL).

## fx-revokebusy amendment (2026-11-24): a mode change waits for the client transaction in flight

Directive `docs/directives/fx-revokebusy.md`, evidence `docs/validation/fx-revokebusy.md`. The fx-q3exit
exclusion stays a try-lock for every holder, but the lease revoke no longer meets it as a refusal: Linux v6.1
`drivers/gpu/drm/drm_file.c` takes the sleeping `drm_global_mutex` in `drm_open` and around `drm_release`'s
`drm_lastclose` (which ends with `drm_client_dev_restore`, the console's mode) for a legacy driver
(`drm_dev_needs_global_mutex`), and xf86-video-savage 2.3.9 `SavageLeaveVT` takes the DRI lock (`DRILock`,
the DRM lock ioctl sleeps until the client releases it) before `SavageWriteMode` restores the console.

- **Transactions are counted.** `drm.c` counts every client transaction while it holds the exclusion (an OPEN,
  a CLOSE request, the reap's close, the desktop yield, `drm_close_service`) over all services, and numbers
  them (`drm_transactions(&started)`). The service teardown `render3d_close` (the stop's own) is not counted.
- **The mode change waits, before its admission.** `fbdev.c change_begin`, after the 3D job wait and with
  `render3d_draining` set, waits in 1 ms sleeps for the count to reach zero, at most `FBDEV_CLOSE_BOUND_MS`
  (2000), only when an accelerator is bound, no reset is asked and no job is still in flight. No display lock
  is held: a closer's idle proof (`fbdev_render3d_resume`) and heap return (`fbdev_render3d_prepare`) take the
  presenter, so the wait cannot be inside the stop. A closer's heap return meets the draining latch and is
  deferred to the stop (`savage3d_owner.c return_heap`), as when the stop closes the client itself.
  Record: `[display] mode_close_wait waited_ms= sleeps= bound_ms= transactions= serial= result=finished|timeout|stuck`.
- **The reap leaves its client to the stop.** From the end of the job wait to the admission's return
  (`fbdev_change_pending`) the reap of a dead lease does not close: the stop does (the attempt ENDs owed). The
  reap reads the flag after its close is counted and fbdev publishes the flag before it reads the count (both
  sequentially consistent), so either the change waits for the reap's close or the reap makes none. Not during
  the job wait: a dead client's parked claim is released only by its close.
- **A transaction past the bound is a fault, as before.** The admission and the stop run, the stop is refused
  `EBUSY` (`revoke_failed ... continuation=refused`, self-test reject), no claim of a closer still inside the
  driver is released, and the change's retries do not wait again for the same transaction (`result=stuck`).
  A close the driver refuses keeps the fx-q3exit quarantine paths.

## fx-legacydrm (2026-11-25): complete DRI1 module obligations, the shared interrupt and vblank service

Directive `docs/directives/fx-legacydrm.md` (lane 4 of `build/codex/cxhwmatrix-report.md`), round 1. Owner rule
(AGENTS.md, 2026-11-25): each classic family runs its complete Linux DRM module; CiukiOS writes only platform glue.
This section is the per-family obligation table the lane closes against, and the contract of the first shared
service it adds. Implementation report: `build/codex/legacydrm-report.md`.

### L.1 Classes

Every upstream function of each module is in one class. **P**: ported and reachable on the CiukiOS path.
**S**: substituted by a documented valid equivalent: an upstream mode the X.Org DDX itself selects (forced PCI GART,
Mach64 `DMAMode "mmio"`, SuperSavage without command DMA), or a CiukiOS service with the same contract (the copied
DEVCTL dispatcher of `drm.c` replaces `drm_ioctl`, fd authentication and `mmap`). Not a defect. **C**: closed by this
lane (round given). **M**: missing; an open obligation with the evidence it needs. **N**: not applicable (R300+/R600
paths, 64-bit compat, X-server-only `DRM_MASTER|DRM_ROOT_ONLY` ioctls whose role the kernel owner takes, Linux
PCI/module registration, client paths no Mesa 7.11.2 driver calls). Line numbers are the vendored files'.

### L.2 The shared DRI1 interrupt and vblank core (closed, round 1)

Sources: Linux stable v6.1.100 `drivers/gpu/drm/drm_irq.c` (69-160: `drm_legacy_irq_install/uninstall`,
`drm_legacy_irq_control`) and `drm_vblank.c` (169-1990: `store_vblank`, `drm_update_vblank_count`,
`drm_vblank_get/put`, `drm_vblank_enable`, `drm_vblank_disable_and_save`, `vblank_disable_fn`, `drm_handle_vblank`,
`drm_wait_vblank_ioctl`, `widen_32_to_64`), fetched from git.kernel.org stable and byte-identical to the v6.1 tree in
the lead's f7-sources cache; `drm_internal.h` 89-92 `drm_vblank_passed`; Linux v4.4 `include/drm/drm_os_linux.h`
`DRM_WAIT_ON` (the macro the DRI1 modules use); X.Org install points: xf86-video-ati 6.14.6 `radeon_dri.c`
1282-1310 `RADEONDRIIrqInit` (`drmCtlInstHandler`, "falling back to irq-free operation" on failure),
xf86-video-r128 6.12.1 `r128_dri.c` 714-740 `R128DRIIrqInit` (called at 1042 after `R128DRIKernelInit`, same
irq-free fallback; read from the fx-ddx-r128 lane's vendored copy), xf86-video-mga 2.0.0 `mga_dri.c` 633,
xf86-video-mach64 6.9.6 `atidri.c` 940.

- `src/kernel/drivers/video/drm/dri1_irq.{h,c}`: the DRM core's legacy services (platform, not module code), each
  function following the Linux function named in its comment. API names mirror Linux (`dri1_irq_install`,
  `dri1_vblank_get/put/count`, `dri1_handle_vblank`, `dri1_wait_vblank`, `DRI1_WAIT_ON`, `dri1_queue_init`,
  `dri1_wake_up`) so that a later compiled `drm_vblank.c` (fx-gpuplat) can replace it mechanically. Substitutions,
  stated in the file: spinlocks are interrupt masking (UP kernel); the `drm_vblank_offdelay` timer (5000 ms) is a
  deadline acted on by the first vblank interrupt or `drm_vblank_get` after it (at most one refresh later than the
  timer); legacy drivers have no high-precision timestamp (`ktime_get`, as Linux); `_DRM_VBLANK_EVENT` needs a
  readable DRM file and is refused (`EINVAL`, no Mesa 7.11.2 caller); `drm_legacy_modeset_ctl_ioctl` is X-server-only
  and not offered (a mode change closes the client first).
- `src/kernel/drivers/video/drm/dri1_irq_kernel.{h,c}`: what replaces `request_irq(IRQF_SHARED)`/`free_irq`, wait
  queues and time. Only a firmware-proven level route (`pci_irq_routed`: PIRQ route plus ELCR) is claimed, as a
  shareable registry `RES_IRQ` claim of the owner, then one member of the shared PCI IRQ chain (`irq_chain_add`);
  queues are static `kwait`s (woken with `kwait_wake_irq` from the callback); one static slot per display owner
  (`DRI1_DISPLAY_SLOT`). Release quiesces the claim with the proof that the chain member is gone. Host tests:
  `tests/host/dri1_irq_test.c` (the core against the Linux semantics) and `tests/host/dri1_irq_kernel_test.c` (this
  glue over models of the registry, the IRQ chain and kwait), both run by `tests/host/test_dri1_irq.py`.
- Lifetime (both families wired so far): the owner installs after the module's own CP/CCE init, as the DDX calls
  `drmCtlInstHandler` after `RADEON_INIT`/`R128_INIT`; the module's own cleanup (`radeon_do_cleanup_cp`,
  `r128_do_cleanup_cce`: "if (dev->irq_enabled) drm_irq_uninstall(dev)") uninstalls it; the line's claim goes after
  the transport was freed. No route, a claim conflict or any install failure leaves the module on its no-IRQ path
  (IRQ_NR 0), as the DDX falls back to irq-free operation. No new panic path.
- Refused removal (round 1 review). Linux `free_irq` cannot fail, and the modules rely on it: `r128_do_cleanup_cce`
  frees `dev_private` right after `drm_legacy_irq_uninstall` whatever it returned, `radeon_do_cleanup_cp` clears
  it. `irq_chain_remove` can refuse (a deferred chain pass yielding between members, registry.h). So the core stops
  entering the module as soon as the module's own `irq_uninstall` has masked its sources (`sources_masked`, set
  under the lock before the removal): a refused removal leaves only a gated chain member whose `dri1_device` and
  kernel slot are static, the module's cleanup continues as in Linux, and `dri1_kernel_release` retries the removal
  (`dri1_irq_detach`) before it quiesces the claim with the proof that the member is gone. While the retry is
  refused the claim stays held (logged `[3d] <family>-mesa irq release result=-16`); the next client open finds the
  slot claimed and runs on the no-IRQ path, retrying the release. A refused removal after a failed postinstall (the
  module never uninstalled) keeps the module dispatched and the transport kept (`broken`/`error`), as before.
- Bounded failure in the hooks (platform glue, not module logic): the families' handler hooks return IRQ_NONE when
  `GEN_INT_STATUS` reads all ones, which is what the owners' register hooks return once the 2D owner is no longer
  valid (and what a device gone from the bus returns). The module's acknowledge could not be written then, and an
  IRQ_HANDLED answer would hide a stuck level line from the chain's unclaimed-pass detection (registry.c
  `chain_note`, Linux `note_interrupt`'s numbers since fx-irqchain round 2: `IRQ_CHAIN_WINDOW`,
  `IRQ_CHAIN_UNHANDLED`), which masks the line and polls its members instead.
- `CIUKI_DRM_WAIT_VBLANK` (abi.h, kind 12; record `ciuki_drm_wait_vblank`, 16 bytes): `DRM_IOCTL_WAIT_VBLANK`.
  Linux marks it `DRM_UNLOCKED`, so `render3d_transport.c direct_wait_vblank` takes the service reservation only
  while `drm.c drm_wait_vblank` reads the service and takes the client's user reference (the file reference), then
  sleeps without it; a close is refused `EBUSY` meanwhile (`render3d_close` keeps the service). The record is copied
  back after the wait whatever it returned (`drm_ioctl`'s `out_size` copy), and libdrm's `drmWaitVBlank` in
  `sdk/mesa/dri_platform.c` copies the reply into the union on every result from the device and clears
  `DRM_VBLANK_RELATIVE` (libdrm 2.4 `xf86drm.c`). The family op is `struct drm_driver.wait_vblank` (optional, last
  member). Mesa reaches it through `drmWaitVBlank` -> `cm_display.wait_vblank` -> `device.c`.
- What Mesa does once IRQ_NR is non-zero (Mesa 7.11.2, verified by host replay): radeon/r200 set `do_irqs`
  (`radeon_common_context.c` 232, default `fthrottle_mode` IRQS) and throttle with `IRQ_EMIT`/`IRQ_WAIT`
  (`radeon_common.c` 311-365, 1174); `radeonWaitIrq` retries `EBUSY` forever, so the verifier's `IRQ_WAIT` must
  complete: it does, because the synchronous verifier sets `LAST_SWI_REG` to `swi_emitted` after every control
  (`verifier.c scratch_after`), and the transport's real SW interrupt only wakes its own queue. The vblank flags
  follow `vblank_mode`, whose default is `DRI_CONF_VBLANK_DEF_INTERVAL_0` for radeon, r200 and r128
  (`radeon_screen.c` 90/118, `r128_screen.c` 58): at most immediate relative-0 queries, never a sleep per swap
  (so the QEMU rv100 model's missing frame counter, L.4, cannot stall swaps). `tests/host/mesa_radeon_test.c`
  replays RV200 and R200 with IRQ_NR 11: 12 `IRQ_EMIT`, 4 `IRQ_WAIT`, no vblank sleep; the CiukiOS `cm_*` path
  issues no vblank query at all (no DRI drawable swap interval).
- Coordination: `docs/design/gpu-platform-complete.md` (fx-gpuplat) did not exist when this was written. The core is
  the legacy (DRIVER_LEGACY) subset of the DRM vblank/IRQ services the platform lane owns: it should adopt
  `dri1_irq` for the DRI1 modules or replace it with a compiled `drm_vblank.c` behind the same names; the KMS paths
  (`drm_crtc_*`, vblank events, high-precision timestamps) are not in it. The nouveau v3.3 port keeps its own
  polled `drm_irq_install` (`nv2d/mesa/port.c` 750-775) until the NVIDIA lane moves it here.

### L.3 Per-family obligation table

Order of closure (directive): Radeon R100/R200, Rage 128, MGA, i810, SiS, UniChrome, Mach64, Savage.

**Radeon R100/R200** — Linux v4.4 `drivers/gpu/drm/radeon` DRI1 (`third_party/linux-dri1-drm/radeon`, compiled
unchanged; verifier + transport instances, `radeon2d/mesa/`).

| Area | Upstream (radeon_*.c) | Class | CiukiOS / evidence needed |
| --- | --- | --- | --- |
| Lifecycle | `radeon_driver_load` 2068, `firstopen` 2175, `master_create` 2126, `radeon_cp_init`/`radeon_do_init_cp` 1651/1172, `radeon_do_cleanup_cp` 1557, `radeon_do_release` 1755, `lastclose`, `unload` | P | `transport.c` begin/destroy, `verifier.c` create/release; host |
| Command verifier | `radeon_cp_cmdbuf` 2867, `check_and_fixup_packets/packet3` 92/275, emitters 2636-2838, CLEAR/SWAP/TEXTURE/STIPPLE 2155/2230/2425/2455 | P | plus CiukiOS policy (`verifier.c`); host |
| GART heap | `radeon_mem.c` alloc/free/init_heap/release/takedown | P | GART region only (FB region is the owner's); host |
| PCI GART | `ati_pcigart.c`, `radeon_set_pcigart` 1085, `radeon_setup_pcigart_surface` 1132 | P | forced `is_pci` = DDX `BusType "PCI"` mode (xf86-video-ati 6.14.6 `radeon_driver.c` 2078-2099, `radeon_dri.c` 1192); real AGP board |
| AGP transport | AGP blocks of `radeon_do_init_cp` 1338-1351/1397-1408/1427-1433/1458-1463, `radeon_cp_init_ring_buffer` 765-777/794-799, `radeon_write_agp_base` 229 | S/M | S: PCI-GART upstream mode on AGP boards; M: AGP ring/buffers (needs the agpgart bridge for the board's chipset, real AGP board) |
| IGP/PCIe GART | `radeon_set_igpgart` 909, `rs600_set_igpgart` 980, `radeon_set_pciegart` 1055 | M | IGP (RS100-RS300) and PCIe families refused by `chip_identity`; needs IGP board |
| Interrupt, vblank | `radeon_irq.c` all: `radeon_driver_irq_preinstall/postinstall/uninstall` 333/351/369, `radeon_driver_irq_handler` 184, `radeon_acknowledge_irqs` 133, `radeon_enable/disable_vblank` 65/100, `radeon_get_vblank_counter` 258, `radeon_irq_set_state` 39 | **C (r1)** | on the shared core (L.2), installed by `mesa_platform.c irq_install`; GETPARAM `RADEON_PARAM_IRQ_NR` answers the line (`radeon_state.c` 3053-3057); host (`mesa_radeon_cp_test.c irq_path/irq_nr`); QEMU ati-vga rv100 for the install, route, acknowledge and teardown only (see L.4); vblank waits need a real board |
| SW interrupt waits | `radeon_irq_emit` 287, `radeon_irq_wait` 315, `radeon_wait_irq` 241 (`DRM_WAIT_ON` on `swi_queue`) | **C (r5)** | asynchronous transport (L.9.3): IRQ_WAIT sleeps in the transport's original `radeon_irq_wait` on the real SW interrupt (installed line), else polled `LAST_SWI_REG` (bounded 2 s), then the verifier's original handler answers on the hardware snapshot; the synchronous verifier keeps P |
| Async CP | CP running between ioctls (`radeon_cp_start/stop/reset/resume`, `radeon_do_cp_idle` only on demand), ring aging | **C (r5)** | L.9.3: the retained claim of L.8.1 (`radeon_do_cp_start` once, original ring macros with a bounded `radeon_wait_ring`, release = `radeon_do_cp_idle` + `radeon_do_cp_stop`), the hardware's SCRATCH_REG0-3 as the verifier's ages, Mesa's legacy BO spin refreshed through `CIUKI_DRM_AGES` (R4-1 b); host (transport on a lazy ring-decoding CP model, Mesa R100/R200 replays against a late engine with DMA/GART hazard checks, the presenter lock model, WGL end to end); QEMU `rv100` polled path; real board |
| DMA buffers | `radeon_cp_buffers`/`get_buffers` 2035/2009, `radeon_freelist_get/reset` 1919/1959, VERTEX/INDICES/INDIRECT/VERTEX2, cmdbuf `DMA_DISCARD` | N (client) / **C (internal, r5)** | no Mesa 7.11.2 r100/r200 caller (`drmDMA` absent; vertex buffers are GART objects through `RADEON_ALLOC`); since round 5 4 x 64 KiB buffers serve `radeon_cp_dispatch_texture`, the original `radeon_freelist_get` deciding by the hardware's LAST_DISPATCH (L.9.3); INDIRECT is `DRM_MASTER` (X server) |
| Page flip | `radeon_cp_flip` 2212, `radeon_do_init_pageflip` 2183, `radeon_cp_dispatch_flip` 1451, `master_destroy` flip-back 2159 | **C (r5)** | L.10: the full-screen lease's OPEN only (CRTC2 off or absent), the original functions in the verifier, the flip-back and the console's scanout at close before the heap returns; host (`mesa_radeon_test.c` R100/R200 under real Mesa, `radeon_mesa_lock_test.c flip`, `radeon2d_test.c`); QEMU `ati-vga` and real boards (L.10.6) |
| Surfaces | `radeon_surface_alloc/free` 2133/2144 | N (client) | no Mesa 7.11.2 caller; the PCI-GART surface is the module's own |
| X-server ioctls | CP_INIT/START/STOP/RESET/RESUME, RESET, FULLSCREEN, INIT_HEAP, SETPARAM other than FB_LOCATION | N | owner-run (`transport.c`) or refused; `DRM_MASTER` and `DRM_ROOT_ONLY` |
| Power | `radeon_suspend/resume` (radeon_drv.c 294-321), `radeon_cp_resume`/`radeon_do_resume_cp` 1863/1617 | **C (r3)** module / **C (r5)** display | lead decision 6 (keep clients, upstream resume): `radeon_mesa_cp_suspend/resume`, `radeon_mesa_owner_power`; the display side (L.11: fbdev's power transaction, `accel_ops.power` of `radeon2d/engine.c`); host (`mesa_radeon_cp_test.c`, `radeon_mesa_lock_test.c power`, `display_test.c` kept power, `radeon2d_test.c`); QEMU S3 and real boards |

**Rage 128** — Linux v6.1.100 `drivers/gpu/drm/r128` (`third_party/linux-dri1-drm/r128`, platform guards listed in
its `PATCHES.md`; verifier `rage128/mesa_drm.c`, CCE transport `mesa_cce.c`).

| Area | Upstream (r128_*.c) | Class | CiukiOS / evidence needed |
| --- | --- | --- | --- |
| Lifecycle, CCE | `r128_do_init_cce` 363, `r128_do_cleanup_cce` 615, `r128_cce_load_microcode` 153, start/stop/reset/idle 248/276/265/222, `r128_do_engine_reset` 287 | P | `mesa_cce.c`; host; real board |
| PCI GART | `ati_pcigart.c` init/cleanup | P | forced `is_pci` (ATI manual 2.6.6 PCI forcing); real AGP board |
| AGP | `r128_cce.c` 335-339, 517-526, 532-546, 556-560, 579-598, 628-639 | S/M | as Radeon |
| Verifier, dispatch | `r128_cce_vertex/indices/blit/clear/swap/stipple`, `r128_emit_state` 231, dispatchers 361-1206 | P | host |
| Interrupt, vblank | `r128_irq.c` all: `r128_driver_irq_preinstall/postinstall/uninstall`, `r128_driver_irq_handler`, `r128_enable_vblank`, `r128_disable_vblank` (upstream FIXME: leaves the interrupt on), `r128_get_vblank_counter` (software `vbl_received`, one CRTC) | **C (r1)** kernel | compiled into the CCE transport (include guard only), installed by `rage128/mesa_platform.c irq_install`; host (`mesa_r128_cce_test.c irq_path`, `mesa_r128_platform_test.c`); QEMU ati-vga rage128p device evidence including vblank waits (L.4); real board |
| GETPARAM IRQ_NR | `r128_getparam` (r128_state.c) | **C (r3)** | compiled unchanged (guard moved below it, `PATCHES.md`); the SDK sends `DRM_R128_GETPARAM` (`argument[0]` = param) and the verifier's `r128_getparam` answers `pdev->irq` = the installed line (`r128_mesa_set_irq` at open), the value back in the frame word; host (`mesa_r128_test.c getparam_and_present`, Mesa replays at IRQ_NR 0 and 10) |
| DMA buffers, async CCE | `r128_freelist_get` 817, `r128_freelist_reset` 855, `r128_wait_ring` 871 (upstream v6.1.100 lines; compiled into the transport since round 4), dispatch ages (`r128_state.c` 617-634, 675-692, 756-772), `r128_cce_get_buffers/buffers` | **C (r4)** / N (ioctl) | L.8.2: 8 x 16 KiB buffers of the original freelist aged by `LAST_DISPATCH_REG`, the CCE running between requests under a retained claim, Mesa's 2-frame throttle on the hardware `LAST_FRAME_REG`; the `DRM_R128_BUFFERS` ioctl stays excluded (the SDK's `drmDMA` hands its own buffer; each request carries a copy). Host (`mesa_r128_platform_test.c`, `mesa_r128_test.c async_replay`, `r128_mesa_lock_test.c`); QEMU `rage128p`; real board |
| Page flip | `r128_cce_flip` 1274, `r128_do_init/cleanup_pageflip` 1234/1253, `r128_cce_dispatch_flip` 533 | **C (r5)** | L.10: the original functions in the verifier (CRTC_OFFSET/CNTL by MMIO through the owner's CRTC-only access), the cleanup and the console's scanout at close; host (`mesa_r128_test.c` under real Mesa, `mesa_r128_platform_test.c` production path, `mesa_r128_wgl_test.c` WGL end to end, `rage128_engine_test.c`); QEMU `ati-vga,model=rage128p` and real boards |
| PRESENT | `r128_cce_dispatch_swap` | **C (r3)** | `r128_mesa_present`: the original swap from the private front to the leased scanout (the owner's `scanout` op after the lease check), replacing the hand-built packet; host (`mesa_r128_test.c`, `mesa_r128_platform_test.c` ring check) |
| Power | no hook in `r128_drv.c`; the DDX's LeaveVT/EnterVT (`R128CCEStop`, GEN_INT_CNTL write-back, CCE_START) | **C (r3)** module / **C (r5)** display | `r128_cce_suspend/resume` (+ the R128_INIT hardware steps after a power loss), `r128_mesa_owner_power`; the display side is L.11 (`accel_ops.power` of `rage128/engine.c`) |
| Depth spans | `r128_cce_depth` 1462 | S | the span dispatchers run through `r128_mesa_transfer` |

**Matrox G200/G400/G450/G550** — Linux v6.1.100 `drivers/gpu/drm/mga` (verifier `matrox/mesa_drm.c`).

| Area | Upstream (mga_*.c) | Class | CiukiOS / evidence needed |
| --- | --- | --- | --- |
| Interrupt, vblank, fences | `mga_irq.c` all (36-169): `mga_driver_irq_preinstall/postinstall/uninstall`, `mga_driver_irq_handler` (VLINE + SOFTRAP), `mga_enable/disable_vblank`, `mga_get_vblank_counter`, `mga_driver_fence_wait`; `mga_set_fence` SOFTRAP emission (mga_state.c 1037-1064); `mga_wait_fence` 1066-1081 | **C (r2)** | compiled unmodified on the shared core through the owner's device instance (L.6); fences device-global as Linux; the irq-free path services soft traps by the owner's poll (polled original handler); host (`mesa_mga_irq_test.c`, `mesa_mga_owner_test.c`, `mesa_mga_test.c` SOFTRAP count); no QEMU model: real G200/G400 board |
| GETPARAM | `mga_getparam` 1004-1035 (IRQ_NR, CARD_TYPE) | **C (r2)** | compiled; the SDK routes `DRM_MGA_GETPARAM` to it over a pointer-free {param, value} wire (`sdk/mesa/drivers/mga/mga.c`); IRQ_NR is the installed line (S: Linux reports `pdev->irq` even without a handler, where its WAIT_VBLANK refuses anyway) |
| WAIT_VBLANK | `drm_wait_vblank_ioctl` via `mga_enable_vblank` | **C (r2)** | `matrox/mesa_owner.c wait_vblank` -> device instance -> core |
| PCI DMA bootstrap | `mga_do_pci_dma_bootstrap` 631-718 | S | pinned contiguous RAM (`mesa_owner.c` 74-80); no GART in MGA PCI mode |
| AGP | `mga_do_agp_dma_bootstrap` 457-608, AGP branches of bootstrap/cleanup | M | shared agpgart service exists (`include/ciuki/agp.h`); real AGP board |
| Primary DMA | `mga_do_dma_flush` 105 (P bookkeeping), wrap start/end 160-215, `mga_do_dma_reset` 77 | **C (r6)** | L.12.2: the retained primary ring (`matrox/mesa_dma.c`, the original flush/wrap over the real MMIO, `PRIMADDRESS` kept between requests), the L.8.1 claim; the synchronous 16 KiB stream remains for a verifier without the asynchronous ops; host; real board |
| WARP | `mga_warp_install_microcode` 49, `mga_warp_init` 136 | P/S | installed per client (`mga_do_init_dma` per client instance), `mga_warp_init` run per submission because the 2D owner restores its registers in between (upstream once): S, the same programming repeated |
| DMA buffers | freelist 247-387, `mga_dma_buffers` 1113 | **C (r6)** / N (ioctl) | L.12.2: 4 x 64 KiB buffers of the original `mga_freelist_get/put`, aged by the primary head (`AGE_BUFFER`/`TEST_AGE`); `DRM_MGA_DMA` (`mga_dma_buffers`) stays N: each request carries a copy |
| Page flip | none upstream (swap is a blit) | N | |

**Intel i810/i815** — Linux v6.1.100 `drivers/gpu/drm/i810` (`i810/mesa_drm.c`). No `DRIVER_HAVE_IRQ` upstream: interrupt
N. Round 2: nothing closable without decisions 1/2 or a real board (every open item below is AGP/GTT, async or flip). AGP/GTT (`i810_driver_load` 1206-1216, AGP maps 309-372): M (BIOS-backed GTT memory today; integrated i81x is not
an agpgart target, `docs/validation/fx-agpport.md` 115-117). DMA buffers, status-page ages, batch buffers
(`CMD_OP_BATCH_BUFFER` 767-772): S (vertex words inlined into the ring, logical age) / M (async). Page flip
(`i810_dma_dispatch_flip` 797, `i810_do_init/cleanup_pageflip`): M. Overlay/XvMC (1038-1160): N (no GL client).

**SiS 300** — Linux v6.1.100 `drivers/gpu/drm/sis` (allocator only upstream; `sis/mesa_drm.c`). No interrupt (N).
AGP heap (`sis_ioctl_agp_init/alloc` 202-225, AGP branch of `sis_drm_alloc`): M (compiled, unrouted; no `sis-agp`
bridge in the agpgart port; Linux SiS has no command verifier, so AGP vertex buffers also need CiukiOS checks). Idle
(`sis_idle` 242): S (stricter owner wait). `drm_mm_takedown`/`idr_destroy`: **C (r2)**: `drm_mm_takedown` is Linux v6.1.100's
`WARN(!drm_mm_clean(mm))` (counted, `sis_mesa_unclean_takedowns`), `idr_destroy` releases the idr's own storage; the GL replays
assert a clean takedown after every close (`mesa_sis_test.c`).

**VIA UniChrome** — Linux v6.1.100 `via_dri1.c` (`unichrome/mesa_drm.c`). Verifier, PCI command parser, VRAM
manager: P. Interrupt and vblank (`via_driver_irq_handler` 2276, `via_enable/disable_vblank` 2342/2361,
`via_get_vblank_counter` 2266, `via_driver_irq_wait`/`via_wait_irq` 2377/2518, pre/post/uninstall 2430-2499): owned by the
fx-viadrm lane (directive round 2: no duplicate here). Its round 1 (`wt/viadrm` `c2d5656d8`,
`docs/design/via-drm-complete.md` section 6, `unichrome/via_drm/services.c`) carries its own legacy
`drm_legacy_irq_*`/`drm_vblank_*` subset; this lane's `drm/dri1_irq.{h,c}` is the same Linux v6.1.100 subset with host
tests: one of the two must go at integration (lead decision, L.6). AGP command ring (`via_dma_init` 3090 ... `via_cmdbuf_size` 3535) and AGP heap
(`via_agp_init` 2626): M (the 2D owner keeps the virtual queue off; agpgart `via-agp` exists). Video DMA
(`via_dmablit*` 1559-2264) and the XvMC futex: M/N (DDX/XvMC consumers only, no GL client).

**ATI Mach64 Rage Pro/LT Pro/Mobility** — drm.git libdrm-2.4.14 `shared-core/mach64_*` (`mach64/mesa/`). MMIO
pseudo-DMA (`mach64_do_dispatch_pseudo_dma` 1223): S (DDX `DMAMode "mmio"`; since round 6 only the fallback when the
module's DMA test fails). Bus-master DMA (`mach64_bm_dma_test` 821, BM branches of `mach64_ring_start/resume`,
DMA_ASYNC accounting): **C (r6)**, L.12.4 (the DDX default `DMAMode "async"`, kick/test registers admitted for a
bus-master instance, the whole-run vertex check, the retained claim).
AGP (dma.c 1080-1118, 1384-1392): M. Interrupt and vblank (`mach64_irq.c` 43-159): **C (r2)**, compiled unmodified, run on
the shared core through the port's device instance (`mach64_mesa_irq_*`, L.6), whose only writable register is
`CRTC_INT_CNTL`; client instances keep the pseudo-DMA allow-list without it. `MACH64_PARAM_IRQ_NR` (`mach64_getparam`,
state.c 898) reports the installed line; WAIT_VBLANK through `mach64/mesa_owner.c`. Host (`mesa_mach64_irq_test.c`,
`mesa_mach64_test.c`); no QEMU model: real Rage Pro/LT Pro/Mobility. `DRM_IOCTL_DMA` (`mach64_dma_buffers` 1739): N (Mesa
mach64 never calls `drmDMA`). Page flip: N upstream.

**S3 Savage** — Linux v6.1.100 `drivers/gpu/drm/savage` (`s3savage/mesa_drm.c`; guards in the vendored files, see
`docs/validation/fx-mesasavage.md`). Interrupt: N (none upstream). SuperSavage faked command DMA -> owner PIO: S
(DDX turns command DMA off on SuperSavage, `savage_dri.c` 777-782). Chip coverage: **M** — Savage3D/MX/IX and the
Savage4 family (Savage4, ProSavage, Twister, ProSavageDDR) are not admitted (`mesa_drm.c` 181; owner 1332/1406;
`savage3d.c` 1597), so their S3D paths (`savage_verify_state_s3d`, `savage_emit_clip_rect_s3d`,
`savage_bci_wait_fifo_s3d`) and the command DMA the DDX prefers on the Savage4 family (`savage_dma_flush` 438, init
758-799) are open. Vertex DMA and buffers (bci.c 222-306, 995-1089; sstate.c 295/562): M. AGP texture heap: P
(fx-agpport). Page flip: N upstream. Round 2: no interrupt upstream; the open items are decision 5 (chip admission) and
decision 1 (command/vertex DMA), unchanged.

### L.4 What QEMU can show for the interrupt path

QEMU `hw/display/ati.c` (master, read 2026-11-25; lines 255-267 `ati_vga_update_irq`/`ati_vga_vblank_irq`,
601-614 `GEN_INT_CNTL`/`GEN_INT_STATUS`, 1145-1147) raises the PCI INTx line from `GEN_INT_STATUS & GEN_INT_CNTL`,
latches bit 0 (`CRTC_VBLANK_INT`, Radeon's `CRTC_VBLANK_STAT`) every 1/60 s while `GEN_INT_CNTL` bit 0 is set and
acknowledges written status bits. It does not emulate `CRTC_CRNT_FRAME` (0x214) nor the Radeon SW interrupt.
Consequences for the lead's device check (QEMU's own version to be confirmed): the rage128p twin can show the
install (`[3d] rage128-mesa irq ... result=0` on the i440FX/PIIX route), interrupts acknowledged and
`CIUKI_DRM_WAIT_VBLANK` completing at 60 Hz (Rage 128 counts in software, `vbl_received`); the rv100 twin can show
the install, acknowledges and teardown, but its vblank waits time out (`EBUSY` after 3 s) because the upstream
module trusts the hardware frame counter (`max_vblank_count` 0x1fffff, `drm_update_vblank_count`), as Linux would
on the same model. Radeon vblank waits and the SW interrupt need a real board.

Round 2 evidence list (lead). QEMU emulates neither a Matrox G200/G400 nor a Mach64 (its ati-vga models are `rage128p`
and `rv100` only), so the MGA and Mach64 interrupt paths have host evidence and need a real board or tester logs:
- QEMU (any display): the canonical boot smoke proves no new boot path; no MGA/Mach64 code runs.
- QEMU `-device ati-vga,model=rage128p` and `model=rv100`: the round 1 items above (unchanged by round 2).
- Real Matrox G200/G400 or tester log: `[3d] matrox-mesa irq pin=<p> line=<n> result=0` at the first client open;
  `result=-19` means no firmware-proven route (the irq-free path: soft traps serviced by the poll, fences still retire);
  `[3d] matrox-mesa irq release result=-16` a refused chain removal pending its retry. A game must not stall at
  `glFinish`/swap (each is a SET_FENCE + soft trap).
- Real Rage Pro/LT Pro/Mobility or tester log: `[3d] mach64-mesa irq pin=<p> line=<n> result=0` at client open and no
  `release result=` line at close; on a shared line the other device keeps working.

Round 3 evidence list (lead). QEMU-observable:
- `-device ati-vga,model=rage128p`: a GL client presents through the original `r128_cce_dispatch_swap` (the frame is the
  same as before: BITBLT_MULTI private front -> scanout at offset 0, plus the swap's `LAST_FRAME_REG` write); Mesa r128
  receives IRQ_NR = the installed line from the kernel (`[3d] rage128-mesa irq pin= line= result=0` at open; no new log
  line for GETPARAM); vblank waits as in round 1.
- Any display: the canonical boot smoke (the registry's `-ENOENT` answer changes no boot path).
- The power paths need the display side of L.7.3 before any QEMU S3 cycle can exercise them; until then they are
  host evidence only. Async submission and page flip: no code yet.

Round 4 evidence list (lead). QEMU-observable:
- `-device ati-vga,model=rage128p`, a GL client (any full-screen r128 game or demo): frames render as before while the
  CCE runs between requests: no `[3d] rage128-mesa` error line, no quarantine, the desktop's pointer moves while the game
  runs (CPU presents and the pointer pass the parked claim), and after the game exits the desktop's 2D acceleration works
  again (the poll's release after 20 ms, or the close, gave the 2D registers back). A mode change requested while the
  game runs is admitted (the pending change releases the claim at the next request or poll) instead of timing out in
  `mode_inflight_wait`. QEMU's `ati.c` executes the CCE only as far as its model goes (the lead's device check: whether
  `PM4_BUFFER_DL_WPTR` with `PM4_MICRO_CNTL` FREERUN is consumed asynchronously and `GUI_SCRATCH_REG0/1` written from
  the ring); if the model completes synchronously the run still proves the claim lifecycle, not the overlap.
- Any display: the canonical boot smoke (no boot path changes).
- Real Rage 128 board or tester log: no `[3d]` fault line during a game; the frame rate is the measurement (CPU and GPU
  overlap within a frame; PRESENT still waits for its own swap).

### L.5 Round plan

Round 6 (2026-11-25, this): directive "Round 6" (L.12). Closed: R5-6 (captures, the SSH snapshot and the lease
pointer follow the module's shown page, L.12.1); R5-2 (the Radeon GART heap at the DDX default, L.12.3); MGA retained
primary DMA with the original freelist (L.12.2); Mach64 bus-master DMA, the DDX's default (L.12.4). Written, not
implemented: the i810 GTT (two substitutions, decision R6-1), its asynchronous ring and page flip (L.12.5).

Round 5 (2026-11-25, closed): directive "Round 5" (L.9). Closed: one `wait_vblank` hook for the kernel's
`CIUKI_DRM_WAIT_VBLANK` and fx-cxwglswap's WGL interval pacing (L.9.1); the pointer-free `CIUKI_DRM_AGES` = 13 (L.9.2,
lead decision R4-1 (b)); the Radeon R100/R200 asynchronous CP with the upstream DMA buffer lifecycle (L.9.3); R4-2
measured (L.9.4); page flip for Rage 128 and Radeon R100/R200 through the full-screen lease (L.10, ABI flag
`CIUKI_DRM_INFO_PAGE_FLIP`); the display side of power (L.11). Not implemented in round 5: MGA/Mach64/i810 async, i810
page flip (its GTT prerequisite).

Round 4 (2026-11-25, closed): directive "Round 4" (L.8). Closed: Rage 128 asynchronous CCE with the upstream DMA buffer
lifecycle (L.8.2). Written: the per-family ring/DMA amendment for Radeon, MGA, Mach64 and i810 (L.8.1), the
implementation plans of page flip (L.8.3) and of the display side of power (L.8.4). Not implemented in round 4: Radeon
async (next: its prerequisite is L.8.1's age bound), MGA/Mach64/i810 async, page flip, the display side of power.

Round 3 (2026-11-25, closed): lead decisions 1-7 (L.7). Closed: registry `-ENOENT` membership answer and the DRI1 slot's
recovery (decision 7); r128 GETPARAM IRQ_NR and PRESENT through the original `r128_cce_dispatch_swap`; the power paths
of the Radeon and Rage 128 modules with the upstream resume functions (decision 6, module side). Contracts written, not
implemented: the display/fbdev power pass (L.7.3), asynchronous submission with the upstream DMA buffer lifecycle (L.7.4,
decision 1), page flip through the lease (L.7.5, decision 2).

Round 2 (2026-11-25, closed): MGA interrupt, vblank, fences and GETPARAM; Mach64 interrupt, vblank and IRQ_NR; SiS
allocator takedown check; UniChrome deferred to fx-viadrm; i810 and Savage have no closable item without decisions 1/2/5.
Not done in round 2: the r128 GETPARAM routing and the upstream PRESENT swap (still open below).

Round 1 (this): obligation table; shared core, `CIUKI_DRM_WAIT_VBLANK`, Radeon interrupt and vblank including
IRQ_NR, Rage 128 interrupt and vblank in the kernel; r128 `PATCHES.md`. Round 2: r128 GETPARAM routing and the
upstream PRESENT swap; MGA `mga_irq.c` and SOFTRAP fences; UniChrome and Mach64 interrupts on the core. Later rounds
(each a design amendment first): asynchronous CP/CCE/primary DMA with ring sharing and buffer aging (Radeon, r128,
MGA, Mach64 bus master, UniChrome AGP ring, Savage4 command DMA), AGP transports (with the agpgart bridges of the
baseline chipsets), page flip through the lease contract, Savage3D/Savage4 admission, IGP GARTs. The swap interval
API that would make Mesa ask for vblank waits by default (`WGL_EXT_swap_control`) is not part of this lane
(opengl32/WGL); Mesa 7.11.2 waits only under its `vblank_mode` option today.

### L.6 Round 2 contract: device instances, soft-trap fences, IRQ_NR (2026-11-25)

Sources: Linux v6.1.100 `drivers/gpu/drm/mga/mga_irq.c` (all), `mga_state.c` 1004-1081 (`mga_getparam`,
`mga_set_fence`, `mga_wait_fence`), `mga_drv.c` 57-72 (the `drm_driver` hooks), `mga_dma.c` 954-955 (cleanup uninstalls);
Matrox G400 specification (`build/downloads/f7-sources/matrox-specs/g400.txt`: SOFTRAP "a soft trap interrupt is
generated, and the primary DMA channel is stopped ... To restart the primary DMA channel, PRIMEND must be written",
section 4.1.9.2 step 14, STATUS softrapen/endprdmasts, ICLEAR, IEN, PRIMEND primnostart); xf86-video-mga 2.0.0
`mga_dri.c` 615-648 `MGADRIIrqInit` (called at 1169 after `MGADRIKernelInit`/`MGADRIBuffersInit`, irq-free fallback) and
1241-1244; Mesa 7.11.2 `mgaioctl.c` 53-90 (`mgaSetFence`/`mgaWaitFence` whenever the DRM minor is >= 2) and 430-498
(swap and `glFinish` fences), `mga_xmesa.c` 214-221 (IRQ_NR) and 869-871 (vblank flags); drm.git libdrm-2.4.14
`shared-core/mach64_irq.c` (all), `mach64_state.c` 898; xf86-video-mach64 6.9.6 `atidri.c` 923-955 `ATIDRIIrqInit`
(called at 1277), 1356 `drmCtlUninstHandler`; Linux v6.1.100 `drivers/gpu/drm/drm_mm.c drm_mm_takedown`.

- **Device instance.** Linux keeps one `drm_*_private_t` per device; CiukiOS keeps one verifier instance per client
  (each ran its own INIT_DMA). What Linux holds once per device lives in one more module instance per display owner,
  alive while a client is open: MGA `mga_mesa_device_create` (fences `next_fence_to_post`, `last_fence_retired`,
  `fence_queue`, `vbl_received`, the interrupt), Mach64 `mach64_mesa_irq_create` (`vbl_received`, the interrupt). Its
  register hooks reach the real MMIO and run in IRQ context too; they read all ones once the 2D owner is gone, and the
  family's handler hook then answers IRQ_NONE (as round 1). The Mach64 instance's only writable register is
  `CRTC_INT_CNTL`; client instances keep their pseudo-DMA allow-list without it.
- **Install and teardown** follow L.2 exactly (routed level claim, `dri1_init` with one CRTC and the module's hooks,
  `drm_legacy_irq_install`; uninstall, then the claim; refused removals gated and retried). MGA installs at the first
  client open and uninstalls at the last close (`matrox/mesa_owner.c device_get/put`); Mach64 installs in the
  platform's `initialize` and uninstalls through the new owner hook `release` after the client's
  `DRM_MACH64_CLEANUP_DMA` (`mach64/mesa_platform.c irq_install/irq_remove`). Logs:
  `[3d] matrox-mesa irq pin= line= result=`, `[3d] mach64-mesa irq pin= line= result=`, `... irq release result=`.
- **MGA fences.** SET_FENCE runs the original `mga_set_fence` on the client instance with the device's
  `next_fence_to_post` loaded before and stored back after an accepted submission (Linux's one sequence per device): a
  SOFTRAP block ends the primary stream. The owner's submission is synchronous (`matrox3d_mesa_submit` kicks and
  waits for `matrox_engine_dma_sync`, whose idle condition already excludes a pending soft trap), so the trap is
  acknowledged before control returns: by the installed interrupt (the original handler: ICLEAR, PRIMEND restart when
  the list continues, `last_fence_retired`, `wake_up(fence_queue)`), or on the irq-free path by the engine's new
  `dma_service` hook, which runs the same original handler from the poll (polled interrupt, as
  gpu-platform-complete.md 4.7 allows; never while an interrupt is installed, so no unclaimed passes are created).
  WAIT_FENCE runs the original `mga_wait_fence`/`mga_driver_fence_wait` on the device instance: immediate for every
  posted fence; for a never-posted one it sleeps on the core queue up to its 3 s bound (Linux holds
  `drm_global_mutex` meanwhile; CiukiOS holds the service reservation) and returns the last retired fence, never an
  error. Without the interrupt nothing can retire later, so the condition is evaluated once. Without an attached
  device (host replays) a client runs the same code on its own state.
- **GETPARAM / IRQ_NR.** MGA: the SDK now sends `DRM_MGA_GETPARAM` to the kernel as a pointer-free {param, value}
  record (8 argument bytes, the value returned in the reply, `mga_mesa_reply_bytes`), and the original
  `mga_getparam` answers from `pdev->irq` = the installed line. Mach64: the existing routed GETPARAM sets the client's
  `dev->irq` to the installed line for the call only, so the client's own `mach64_do_cleanup_dma` never uninstalls.
  Mesa then selects its vblank flags from `vblank_mode` (default interval 0 for mga and mach64: no swap sleeps).
- **WAIT_VBLANK**: `drm_driver.wait_vblank` of both families -> device instance -> `dri1_wait_vblank` (L.2).
- **Vendored files.** `mga_irq.c` and `mach64_irq.c` compile unmodified; `mga_state.c`'s guard moved below
  `mga_wait_fence` (listed in `third_party/linux-dri1-drm/mga/PATCHES.md`, new); the Mach64 files are unchanged
  (SHA256SUMS OK). SiS: `drm_mm_takedown` and `idr_destroy` follow Linux (L.3).
- **UniChrome coordination.** fx-viadrm owns the VIA ring, IRQ and DMA. Its round 1 carries its own legacy
  `drm_legacy_irq_*`/`drm_vblank_*` subset (`unichrome/via_drm/services.c`); `drm/dri1_irq.{h,c}` implements the
  same Linux v6.1.100 functions with host tests, and `dri1_irq_kernel.c` owns the one display-owner chain slot. At
  integration one of them must go; the lead decides (recommended: VIA's module hooks on `dri1_irq`, as MGA and Mach64
  now do, because both use `DRI1_DISPLAY_SLOT` semantics and the same routed claim).

### L.7 Round 3 contract (2026-11-25): lead decisions 1-7

Directive section "Round 3" (2026-11-25 03:27). Sources, in addition to L.2/L.6: Linux v4.4
`drivers/gpu/drm/radeon/radeon_drv.c` 294-321 (`radeon_suspend`, `radeon_resume`, under `CONFIG_DRM_RADEON_UMS`),
`radeon_cp.c` 1617-1649 (`radeon_do_resume_cp`), 1863-1872 (`radeon_cp_resume`), 2183-2230 (`radeon_do_init_pageflip`,
`radeon_cp_flip`), 1451 (`radeon_cp_dispatch_flip`), 2159 (`radeon_master_destroy` flip-back); Linux v6.1.100
`drivers/gpu/drm/r128/r128_cce.c` 363-605 (`r128_do_init_cce`; its hardware steps 586-605), 287-327
(`r128_do_engine_reset`),
`r128_cce.c` 836-890 (`r128_freelist_get/reset`, `r128_wait_ring`), `r128_state.c` 467-560 (`r128_cce_dispatch_swap`,
`r128_cce_dispatch_flip`), 1234-1290 (`r128_do_init/cleanup_pageflip`, `r128_cce_flip`), 1584-1610 (`r128_getparam`);
xf86-video-ati 6.14.6
`radeon_dri.c` 1831-1863 (`RADEONDRIResume`), `radeon_driver.c` 6270-6296 (EnterVT); xf86-video-r128 6.12.1 (the fx-ddx-r128
lane's vendored copy) `r128_driver.c` 2803-2865 (EnterVT/LeaveVT), `r128_accel.c` 264-304 (`R128CCEStop`), `r128_dri.c`
714-740 (`R128DRIIrqInit`: `info->gen_int_cntl`); Mesa 7.11.2 `r128_screen.c` 118-131 (GETPARAM IRQ_NR),
`r128_context.c` 346-352 (vblank flags only when `swap_interval` is unset); Linux v6.1.100 `drivers/gpu/drm/drm_lock.c`
and the DRI lock of the DDX's LeaveVT (the clients' wait while the engine is away).

#### L.7.1 Registry membership (decision 7, closed)

`irq_chain_remove` answers `-ENOENT` when the handler/owner pair is not a member: never added, already removed, or
detached by the chain itself (`chain_detach` from a quarantined line or claim); `-EINVAL` stays the answer for bad
arguments, IF=0 and a removal during a callback (retry). Every existing caller treats any non-zero answer as before
(failure), so their behaviour is unchanged; the DRI1 glue now recovers: `dri1_irq_kernel.c k_detach` treats `-ENOENT`
as removed (the callback can no longer run), so a refused removal followed by the chain's own detach ends the refused
state instead of pinning the slot for the boot; `dri1_kernel_release` then finds the claim `RS_QUARANTINED` (a stuck
line masked for the boot, which the registry never lets anyone quiesce, release or claim again) and records it once:
`-EIO` at release and at every later `dri1_kernel_claim`, no registry quiesce retried at every close; the family keeps
its no-IRQ path (`[3d] <family>-mesa irq pin= line= result=-5`). Host: `tests/host/kernel_sync_test.c` (the registry
answers), `tests/host/dri1_irq_kernel_test.c` (both recoveries), `src/kernel/probes/registry_probe.c`.

#### L.7.2 Rage 128 GETPARAM and PRESENT (round 1 items, closed)

GETPARAM: L.3 row. PRESENT: `r128_mesa_present(verifier, scanout, pitch)` runs the original `r128_cce_dispatch_swap`
with `back_pitch_offset_c` = the client's private front and `front_pitch_offset_c` = the leased scanout (card offset
and pitch from the owner's new `scanout` op, which checks the fb generation, format and size as the old `present` did;
the scanout is at card offset 0, the heap after `fb.size`), one box of the drawable, `current_page` 0; the client's
pitch/offset words and frame counter are restored afterwards (a presentation is not a client frame; the swap's own
`LAST_FRAME_REG` write is emitted). Submitted through the owner's transport like every other request.

#### L.7.3 Power: keep the clients, restore with the upstream resume paths (decision 6)

Upstream model. Linux never closes a DRI1 client for a suspend. The kernel's PM pass runs `radeon_suspend` (all
interrupts off) and `radeon_resume` (`irq_enable_reg` back); r128 has no PM hook. The X.Org DDX takes the DRI lock at
LeaveVT (every client blocks on it) and stops the engine (`DRM_RADEON_CP_STOP`/`R128CCEStop` with flush and idle); at
EnterVT it restores it: Radeon `RADEONDRIResume` -> `DRM_RADEON_CP_RESUME` -> `radeon_do_resume_cp` (PCI GART on,
microcode reloaded, ring buffer re-initialised, engine reset, SW interrupt on); Rage 128 writes back the GEN_INT_CNTL it
read after `drmCtlInstHandler` and starts the CCE. VRAM contents are kept as they are (no copy).

Module side (closed, host-tested):
- Radeon `radeon_mesa_cp_suspend/resume` (`mesa/transport.c`): suspend idles and stops a running CP, then the
  transcribed `radeon_suspend` body; resume runs the transcribed `radeon_resume` body, then the original
  `radeon_cp_resume`. Transcribed because `radeon_drv.c` is the PCI/module registration this port does not compile; the
  two bodies are two register writes, cited line by line.
- Rage 128 `r128_cce_suspend/resume` (`mesa_cce.c`): suspend = the DDX's CCE stop (original `r128_cce_stop` with flush
  and idle when running) and the GEN_INT_CNTL read; resume = the platform's aperture routing of `r128_cce_begin`, then the
  hardware steps of the original `r128_do_init_cce` in its order (LAST_FRAME/LAST_DISPATCH, `R128_PCI_GART_PAGE`,
  `r128_cce_init_ring_buffer`, `r128_cce_load_microcode`, `r128_do_engine_reset`), bus mastering on, and the DDX's
  GEN_INT_CNTL write-back. Upstream relies on the CCE state surviving (a VT switch keeps it; an S3 power loss does not),
  so these steps are the module's own R128_INIT programming replayed, class S (documented equivalent), not new logic.
- While suspended both transports answer `-EAGAIN` to submissions (the DRI lock) and 0 to idle.
- Owner entry points: `radeon_mesa_owner_power(bool resume)` and `r128_mesa_owner_power(bool resume)`: 0 without a
  client; with one, suspend remembers the 2D registers mesalock restores and suspends the transport; resume enables PCI
  bus mastering (Radeon: the command register a power loss clears, as Linux's `pci_restore_state` precedes the driver's
  resume; Rage 128 inside `r128_cce_resume`), resumes the transport, gives the 2D registers back and idles the 2D engine.
  A failure is the owner's loss (quarantine, every page pinned). Log: `[3d] <family>-mesa power suspend|resume result=`.

Display side (contract; display.c/fbdev.c are not this lane's files, owner: the display owner / lead):
- P1. The power transaction is the DRI lock: from its admission to its end fbdev refuses 3D sections
  (`fbdev_render3d_enter`/`_resume` answer `-EBUSY`: transient, no quarantine), and no client request is in flight
  (the fx-revokebusy transaction wait applies).
- P2. A new optional accelerator op `power(ctx, resume)` replaces stop/start for a power cycle: the 2D owner idles its
  engine and calls its family's `*_mesa_owner_power(false)`; after the firmware/VBE restore of the same mode it
  re-initialises its 2D engine and calls `*_mesa_owner_power(true)`.
- P3. The framebuffer claim and its generation survive the cycle (same mode: no `fbdev_change_commit`), so the render3d
  service, the lease, the client's generation binding and the owners' `valid()` stay true. Today
  `display_power_suspend` uses the mode-change path (`fbdev_change_begin`: accelerator stop, framebuffer quiesce, a new
  claim generation at the commit), so a family's stop refuses while a client is open and the reversible display stage
  refuses the suspend (APM then uses the terminal fence).
- P4. A family without the op keeps today's behaviour.
- P5. VRAM: kept as is, as Linux/X; the guard pages are verified at close as today, so a board that loses VRAM in S3
  shows it as a guard failure and a quarantined client, bounded.
- P6. Evidence: host for the module side (above); QEMU (the `ati-vga` twins with an S3 cycle, lead) and real boards for
  the display side once P1-P5 exist.

#### L.7.4 Asynchronous submission and the upstream DMA buffer lifecycle (decision 1)

Today every Radeon/r128 request is synchronous (start, replay, idle proof, stop, 2D registers back) because the 2D owner
draws with MMIO and needs the engine stopped. The model to follow is Savage's retained claim (fx-anim3d round 4): a client
claim parks between requests (`fbdev_render3d_park`: the presenter is released, the drawing claim and `accel_inflight`
stay, so 2D requests and batches are refused and the desktop draws with the CPU; the pointer and CPU presents pass under
the round-4/fx-gldemo2 proofs), resumes at the next request (`fbdev_render3d_resume`), and is released by the display
worker after a hold, at close, at a mode change or power pass, and on quarantine.

Rules for every DRI1 family that goes asynchronous:
- A1. The engine (CP, CCE, primary DMA, bus-master DMA) keeps running between a client's requests while its claim is
  parked; the mesalock 2D register set is given back only at release.
- A2. Release = the module's own idle (`radeon_do_cp_idle`, `r128_do_cce_idle`, `mga_do_wait_for_idle`), engine stop,
  2D registers back, 2D idle; a failure quarantines with every page pinned (as today).
- A3. DMA buffers as upstream: the transport owns N buffers in its private GART; a request takes the next free one
  through the module's freelist (`radeon_freelist_get`, `r128_freelist_get`: a buffer whose age the hardware has passed,
  `LAST_DISPATCH_REG`/scratch writeback), the verifier emits into that buffer's bus address (a host op returns it before
  emission), the dispatcher ages it (`buf_priv->age = ++sarea->last_dispatch` and the engine's register write).
- A4. The verifier stays transactional: a refused request emits nothing and consumes no buffer.
- A5. What Mesa reads is the hardware's: r128 `LAST_FRAME`/`LAST_DISPATCH`, Radeon scratch registers and `LAST_SWI_REG`;
  `IRQ_WAIT` sleeps on the real SW interrupt when installed, else polls the age, bounded; the synchronous emulation
  (`verifier.c scratch_after`) goes.
- A6. Ring space waits are the module's (`radeon_wait_ring`, `r128_wait_ring`) on the real read pointer, bounded by
  `usec_timeout`.
- A7. No new panic path; every wait bounded; a dead client's reap closes it as today.

Per family:

| Family | Ring / DMA | Ages and completion | Prerequisite | Evidence |
| --- | --- | --- | --- | --- |
| Rage 128 (first) | CCE ring kept running; 8 x 16 KiB vertex/indirect buffers (today 1) | `LAST_DISPATCH_REG` per buffer, `LAST_FRAME_REG` for swaps | claim park/hold in `rage128/mesa_platform.c` | host transport model with a consuming CCE; QEMU `ati-vga,model=rage128p` (lead); real board |
| Radeon R100/R200 | CP ring kept running; 8 x 64 KiB DMA buffers (texture blits) | scratch writeback page, `LAST_SWI_REG` + SW interrupt (installed) or polled age | as Rage 128 | host; QEMU `rv100` has no SW interrupt: the polled path; real board |
| Matrox G200/G400 | retained primary DMA (`mga_do_dma_flush`, wrap 160-215) | SOFTRAP fences (round 2) | park/hold in `matrox3d` owner | host; real board |
| Mach64 | bus-master descriptor ring (`mach64_bm_dma_test`, BM branches) replacing MMIO pseudo-DMA (which stays the S mode) | ring head | kick/test registers allow-listed | real board |
| i810/i815 | ring + batch buffers (`CMD_OP_BATCH_BUFFER`) | status page | GTT/AGP (M in L.3) | real board |
| Savage4 family | command DMA | — | fx-savagefam lane | — |
| UniChrome | AGP command ring | — | fx-viadrm lane | — |

Status in round 3: contract only (no family switched); Rage 128 then Radeon are the next implementation steps.
Status in round 4: Rage 128 implemented (L.8.2); the per-family amendment for the others is L.8.1.

#### L.7.5 Page flip through the lease (decision 2)

Upstream: the DDX enables page flipping and the SAREA says so (`pfAllowPageFlip`, `pfState`); Mesa's swap of a drawable
that covers the screen calls FLIP; the module's `*_do_init_pageflip` saves `CRTC_OFFSET`/`CRTC_OFFSET_CNTL` and sets the
flip control bit, `*_dispatch_flip` emits `CRTC_OFFSET` (front/back alternating) in the ring after
`WAIT_UNTIL_PAGE_FLIPPED` (no interrupt needed), and `*_do_cleanup_pageflip` (preclose, `radeon_master_destroy`)
restores the saved registers and flips back to page 0.

Contract:
- F1. Only a full-screen present lease whose mode is the client's geometry and format flips; windowed clients and the
  desktop's client keep PRESENT (the original swap blit).
- F2. The open of a flip lease lays the client's front and back planes out as scanouts (VRAM, the CRTC's offset
  alignment, the mode's pitch); the SDK SAREA advertises `pfAllowPageFlip` only then; the verifier admits FLIP only then.
- F3. While flipping, `CRTC_OFFSET` belongs to the module's ring: the display owner and fbdev do not program it
  (`scanout_home_locked`, the desktop's own flip) until the cleanup ran.
- F4. Revoke and close order: the module's cleanup (saved `CRTC_OFFSET`/`CNTL` back = the console's offset, page 0) runs
  on the transport and is proven idle before the heap returns or the framebuffer claim is quiesced; the dispatcher's
  close/revoke path calls it first; a failure quarantines and keeps the heap (never a heap reused while scanned out).
- F5. Any console takeover (panic screen, recovery) calls the same cleanup first.
- F6. Families: Radeon (`radeon_cp_flip`, init/cleanup, the `master_destroy` flip-back), Rage 128 (`r128_cce_flip`,
  init/cleanup in `r128_driver_preclose`), i810 (`i810_dma_dispatch_flip`, after its GTT prerequisite).
- F7. Evidence: host (FLIP admitted only for a flip lease, packets, cleanup before the heap returns); QEMU `ati-vga`
  (whether its scanout follows `CRTC_OFFSET` is for the lead's device check); real boards.

Status in round 3: contract only.

#### L.7.6 One legacy core, and what is not this lane's (decisions 3, 4, 5)

The DRI1 modules use `drm/dri1_irq` (fx-viadrm switches to it); KMS-era Linux 6.1.100 modules use the compiled
`drm_vblank.c` of fx-gpuplat's linuxdrm. `WGL_EXT_swap_control` (3) and the Savage3D/4/ProSavage/Twister admission (5,
fx-savagefam) are other lanes.

### L.8 Round 4 (2026-11-25): asynchronous DMA, the per-family ring amendment, flip and power plans

Directive section "Round 4" (2026-11-25 03:58). Sources, in addition to L.7 (upstream line numbers of the pinned
originals): Linux v6.1.100 `r128_cce.c` 197-266 (`r128_do_cce_flush/idle/start/stop`), 817-886 (`r128_freelist_get/reset`,
`r128_wait_ring`), `r128_drv.h` 404-405, 445-560
(ring macros, `R128_BROKEN_CCE` mirror, `VB_AGE_TEST_WITH_RETURN`), `r128_state.c` 571-775 (vertex/indirect/indices
dispatch; their ages at 618, 676, 757), 778-880 (blit), `r128_cce.c` 556-559 (`LAST_FRAME_REG`/`LAST_DISPATCH_REG` at init); Linux v4.4 `radeon_state.c` 1585 (`radeon_cp_discard_buffer`: age =
`++last_dispatch`); Mesa 7.11.2 `r128_ioctl.c` 48, 58-101 (`R128_TIMEOUT`, `r128GetBufferLocked` retrying `drmDMA`),
103-166 (`r128FlushVerticesLocked`: discard 1, or 0 for all but the last cliprect chunk), 217-244
(`R128_MAX_OUTSTANDING` 2, `r128WaitForFrameCompletion` spinning on MMIO `LAST_FRAME_REG`), `radeon_bo_legacy.c` 171-242
(`legacy_get_current_age`: r100/r200 read MMIO `GUI_SCRATCH_REG3`; `legacy_wait_pending` spins with `usleep(10)`),
640-690 (`DRM_RADEON_TEXTURE` retried on `-EAGAIN`), `radeon/server/radeon_dri.h` 54 (`RADEON_DEFAULT_CP_TIMEOUT` 10000
us); xf86-video-r128 6.12.1 `r128_dri.c` 681-700 (`drmAddBufs` of `R128_BUFFER_SIZE`), 1238-1290 (page flip enable),
`r128_driver.c` 1053 (`bufSize` = `R128_DEFAULT_BUFFER_SIZE`, 2 MB); CiukiOS `drivers/fbdev.c` 2304-2362
(`fbdev_render3d_enter/leave/park/park_screen/resume`), 1768-1800 (`change_begin`'s wait for `accel_inflight`),
`core/render3d_transport.c` 103-128 (the service reservation that serialises the display worker's poll with every
client request), `s3savage/savage3d.c` 2850-2960 (the Savage retained claim this follows).

#### L.8.1 The ring/DMA sharing amendment, per family (decision 1)

Common to every family (the Savage model, L.7.4 A1-A7):
- The owner's 3D section (`enter` op) resumes a parked claim (`fbdev_render3d_resume`) or enters a new one
  (`fbdev_render3d_enter`); leaving it parks the claim (`fbdev_render3d_park_screen(true)`, `fbdev_render3d_park`) while the
  engine runs the client's queued work, else leaves. A quarantined client (owner `ready` cleared) or a lost owner never
  parks. A pending mode change (`fbdev_change_pending`) releases at the end of the request instead of parking, so a
  continuously rendering game no longer makes `change_begin` time out after `FBDEV_INFLIGHT_BOUND_MS`.
- The display worker's `drm_driver.poll` (from `drm_reap`, under the render3d service reservation, which also
  serialises every client request: no race on the platform's claim state) releases a parked claim after 20 ms without a
  request (Savage's `SAVAGE3D_MESA_HOLD_US`) or at once for a pending mode change. Close releases inside its section.
  Release = the module's flush/idle, the engine stopped, the 2D owner's registers (saved at the first request after the
  last release) written back, the 2D engine idle; a failure is the owner's loss (quarantine, everything pinned).
- PRESENT waits for its own swap before the claim parks: nothing a parked claim queued writes the scanout, so the
  desktop's CPU presents and pointer may pass it (`present_begin_cpu`); the client's requests only write its private
  planes (the verifier's target policy).
- Every wait is bounded (2 s, then the owner's loss); waits release the presenter for a scheduler tick
  (`fbdev_render3d_sleep`), the claim kept.

| Family | Shared with the 2D owner | Queue, buffers, ages | Mesa-visible completion | Prerequisites / status | Evidence |
| --- | --- | --- | --- | --- | --- |
| Rage 128 | CCE, the 19 `shared_registers` of mesalock | CCE ring kept running; 8 x 16 KiB buffers of the original freelist, aged by the dispatch's `LAST_DISPATCH_REG` write | `LAST_FRAME_REG` (Mesa's frame throttle) | **implemented (r4), L.8.2** | host; QEMU `rage128p`; real board |
| Radeon R100/R200 | CP (`CP_CSQ_CNTL`), the mesalock register set | CP ring kept running (`radeon_do_cp_start` once, the original `BEGIN_RING`/`ADVANCE_RING`/`COMMIT_RING` with `radeon_wait_ring` bounded); `RADEON_MESA_BUFFERS` 1 -> 4 x 64 KiB (GART layout: buffers at 128 KiB, client heap from 384 KiB, 640 KiB of the 1 MiB GART), the verifier's private `radeon_freelist_get` reading the hardware's scratch snapshot (refreshed by its `udelay`, `usec_timeout` = the DDX's `RADEON_DEFAULT_CP_TIMEOUT` 10000 us: the original loop is the bounded wait; `-EAGAIN` beyond it is retried by Mesa, `radeon_bo_legacy.c` 652) | `GUI_SCRATCH_REG0-3`: `LAST_FRAME`, `LAST_DISPATCH`, `LAST_CLEAR`, `LAST_SWI`; `IRQ_WAIT` routed to the transport's original `radeon_wait_irq` (real SW interrupt on the installed core queue, else the polled `LAST_SWI_REG`, `DRM_WAIT_ON` 3 s) | **next (round 5)**. Prerequisite found in round 4: Mesa's legacy BO manager waits for a GART/VRAM buffer by spinning on the copied `GUI_SCRATCH_REG3` with `usleep(10)` (`legacy_wait_pending`), which nothing refreshes between replies (as r128's frame spin): either (a) a reply waits, bounded, until the scratch reaches the ages the verifier emitted for this client's pending objects, or (b) the SDK's `usleep` refreshes the copied page through a pointer-free AGES control (decision R4-1 of the round 4 report); `scratch_after`'s emulation goes only once one of them holds. CPU GART writes (`CM_RADEON_GART_WRITE`) are ordered by those ages (Mesa rewrites a GART object only after its age passed) | host transport model with a consuming CP; QEMU `rv100` (polled path only: no SW interrupt in `ati.c`); real board |
| Matrox G200/G400 | DWGCTL engine, the 2D owner's MMIO drawing registers | retained primary DMA (`mga_do_dma_flush`, the wrap of `mga_dma.c` 160-215, `PRIMADDRESS`/`PRIMEND` kept between requests); the original `mga_freelist_get` (`mga_dma.c`) aged by the SOFTRAP fences of round 2 (`last_fence_retired`); WARP microcode reloaded at the first request after a release (as each submission does today) | fences (round 2), `mga_wait_fence` | park/hold in the `matrox3d` owner, as `rage128/mesa_platform.c` | host; real board (no QEMU model) |
| Mach64 Rage Pro/LT Pro/Mobility | the GUI FIFO (MMIO 2D stalls behind bus-master DMA) | bus-master descriptor ring (`mach64_do_dma_flush`, `mach64_bm_dma_test`, `DMAMode "async"` of the DDX, `atidri.c`), ring head as the age; MMIO pseudo-DMA stays the S mode | ring head / `mach64_do_wait_for_idle` | kick/test registers added to the client allow-list; retained claim mandatory (2D MMIO must not run while BM runs) | real board only |
| i810/i815 | the LP ring | ring + batch buffers (`i810_dma_dispatch_vertex` with `CMD_OP_BATCH_BUFFER`), status-page ages (`I810_BUF_HARDWARE` states) | status page | GTT (the agpgart i810/i815 bridge, M in L.3) first | real board only |
| Savage4 family / UniChrome | — | fx-savagefam / fx-viadrm lanes | — | not this lane | — |

#### L.8.2 Rage 128 asynchronous CCE (implemented, round 4)

Transport (`rage128/mesa_cce.c`, `mesa_cce.h`):
- `R128_CCE_BUFFERS` 8 x `R128_CCE_BUFFER_BYTES` 16 KiB after the ring and the read-pointer page (`R128_CCE_DMA_BYTES`
  397312, within the 512 KiB resident reservation); `dev->dma` lists them as `drm_legacy_addbufs_sg` would (bus address
  = GART offset). The DDX's default is 128 such buffers (2 MiB); 8 keep the reservation.
- The original `r128_freelist_get`, `r128_freelist_reset` and `r128_wait_ring` are compiled into the transport (guard
  moved, `third_party/linux-dri1-drm/r128/PATCHES.md`; the `DRM_R128_BUFFERS` ioctl stays excluded).
- `r128_cce_buffer`: reserves the next free buffer (`r128_freelist_get`: never handed out, or pending with an age the
  hardware's `LAST_DISPATCH_REG` passed, within the module's `usec_timeout`); the same buffer until a queue consumes it
  (A4).
- `r128_cce_queue`: starts the CCE if stopped (`r128_do_cce_start`), waits for ring space with the module's
  `r128_wait_ring` on the real read pointer and refuses (`-EBUSY`, nothing written) when it times out (upstream's
  `BEGIN_RING` ignores that timeout, its FIXME). It asks for one dword more than the request: `r128_wait_ring(n)`
  accepts `space == n`, so upstream can fill the ring exactly, leaving tail == head, which the CCE reads as an empty
  ring (every unconsumed command lost; found by the stalled-engine host test); the tail never reaches the head here.
  It then copies the vertices into the reserved buffer, writes the words with the
  module's `BEGIN_RING`/`OUT_RING`/`ADVANCE_RING` (its `R128_BROKEN_CCE` mirror) and `COMMIT_RING`; the buffer is then
  pending with `buf_priv->age`. An age below the previous one (the verifier's `VB_AGE_TEST_WITH_RETURN` idled and
  restarted at 0) runs the original `r128_freelist_reset` first, as that same module instance does.
- `r128_cce_release`: `r128_do_cce_flush`, `r128_do_cce_idle`, `r128_do_cce_stop` (the end every synchronous submission
  had; no engine reset). `r128_cce_ages`: the hardware's `LAST_FRAME_REG`/`LAST_DISPATCH_REG`.

Verifier (`rage128/mesa_drm.c`) with the host's optional `buffer`/`queue`/`ages` (`mesa_drm.h`):
- VERTEX, INDICES and BLIT reserve the buffer before emission and emit with its bus address (`buffer.bus_address`, the
  map offset for indices); `discard` is 1 for every such request (each copied request lands in its own buffer; Mesa's
  `discard 0` of a multi-cliprect chunk names a buffer its next request re-sends, here as a new copy); upstream then ages
  the buffer and writes `LAST_DISPATCH_REG`.
- Upstream ages a discarded buffer with `last_dispatch` before the increment, so the first age 0 equals the register
  value `r128_do_init_cce` writes and `age <= done_age` could free it before the CCE ran it (Radeon pre-increments,
  `radeon_state.c` 1585). The verifier's count starts at 1 on this transport.
- Requests without a buffer (CLEAR, SWAP, STIPPLE, PRESENT, depth spans) are queued too; CCE_IDLE is the host's idle.
- Replies: `sequence_lo` = the SAREA `last_frame` (swaps dispatched), `sequence_hi` = the frame the hardware completed
  (`LAST_FRAME_REG`; on a synchronous transport, `last_frame`). After a SWAP the reply waits, bounded, until
  `last_frame - LAST_FRAME_REG <= R128_MAX_OUTSTANDING` (2): the test Mesa's `r128WaitForFrameCompletion` spins on before
  its next swap.
- SDK (`sdk/mesa/drivers/r128/r128.c`): the SAREA `last_frame` = `sequence_lo`, the copied `LAST_FRAME_REG` =
  `sequence_hi` when within 2 frames, else `sequence_lo` (a kernel before round 4 sent `last_dispatch` there): Mesa's
  spin, which nothing refreshes, always ends.

Platform and owner (`rage128/mesa_platform.c`, `mesa_owner.c`): the L.8.1 claim (`queue` saves the 19 shared registers
at the first request after a release; `section_enter`/`section_leave`; `poll`; `release` at close; PRESENT runs the
original swap then the transport's idle). `buffer` retries `r128_freelist_get` passes with a presenter sleep between
them, as Mesa retries `drmDMA`, up to 2 s; `ages` waits likewise; beyond that the owner is lost. A synchronous
`submit` remains for a verifier without the asynchronous ops (refused while the CCE is retained). Power with a parked
claim: suspend stops the CCE (the DDX's CCE_STOP), keeps the 2D owner's saved registers for resume and clears the
retained state; the next request restarts the CCE under the still-parked claim.

Evidence (host, ASan+UBSan): `mesa_r128_platform_test.c` (CCE model consuming the ring as time passes: first request
parks with the CCE running, the next resumes; eight stalled BLITs take buffers 0-7 and the ninth waits on
`LAST_DISPATCH_REG` then reuses buffer 0; the third stalled SWAP sleeps until two frames are pending; CCE_IDLE shows the
hardware at the dispatched frame; the poll keeps the claim before the hold and releases it after, registers back and
the CCE stopped; a pending mode change releases at once; PRESENT's swap decoded into the scanout before the park; power
with the claim parked; the buffer and frame waits give up after 2 s); `mesa_r128_test.c async_replay` (real Mesa
r128 through the SDK and the asynchronous verifier against an engine 40 requests late: 12 frames, all 8 buffers,
buffer and frame waits, the hardware at most 2 swaps behind, Mesa's spin ended); `r128_mesa_lock_test.c` (parked claims
under the presenter model: no register access outside a claim, the desktop's 2D refused while a claim is held, the
poll thread's releases).

#### L.8.3 Page flip (decision 2): implementation plan (not implemented in round 4)

F1-F7 (L.7.5) map to these code points; the module side is upstream, the lease side is the display owner's:
- Lease and ABI: the flip lease is a full-screen present lease whose mode equals the OPEN's geometry and format; OPEN
  reports it in `ciuki_drm_info` (a new flag; `abi.h` row and `abi_layout_test.c`), the SDK then sets
  `pfAllowPageFlip` in its SAREA (as `R128EnablePageFlip`, `r128_dri.c` 1238-1280) and Mesa's swap becomes FLIP.
- Open layout: front and back at the CRTC's offset alignment with the mode's pitch (`color_pitch == fb->pitch`), inside
  the heap; the verifier admits `DRM_R128_FLIP`/`DRM_RADEON_FLIP` only for such a client (today `-EOPNOTSUPP`, and
  `pfAllowPageFlip`/`pfCurrentPage` in a request are refused).
- `CRTC_OFFSET` ownership: `fbdev_render3d_enter` calls `scanout_home_locked` (fx-deskaccel round 3) at every section;
  while a flip lease is active it must not, nor the desktop's own flip; the module's `*_do_init_pageflip` saves
  `CRTC_OFFSET`/`CRTC_OFFSET_CNTL` at the first FLIP.
- Cleanup order: `r128_do_cleanup_pageflip` (r128 `r128_driver_preclose`) / Radeon's `master_destroy` flip-back runs on the
  transport and is proven idle (release) before close frees the heap or the lease revoke returns, and before any
  console takeover (panic screen, recovery) touches the scanout.
- Families: Rage 128, Radeon, then i810 after its GTT. Evidence: host (FLIP refused without a flip lease; packets;
  cleanup before the heap returns); QEMU `ati-vga` (the lead's check whether `ati.c` scans out at `CRTC_OFFSET`); real
  boards.

#### L.8.4 The display side of power (decision 6): implementation plan (not implemented in round 4)

L.7.3 P1-P6 map to these code points (display owner's files; every family keeps today's path without the new op, P4):
- `core/display.c display_power_suspend` refuses today with a full-screen lease (`fullscreen_display`,
  `present_provider`) and otherwise uses `fbdev_change_begin` (accelerator stop, new generation at the commit). New path
  when the bound accelerator has a `power` op: `grants_display_suspend`, then an fbdev power transaction (new
  `fbdev_power_begin`: sets the change-pending state so a parked claim is released by its next request or poll (L.8.1),
  waits for `accel_inflight` as `change_begin` does, then refuses `fbdev_render3d_enter/resume` with `-EBUSY` until
  `fbdev_power_end`), `acceleration->power(ctx,false)` (the 2D owner idles and calls `*_mesa_owner_power(false)`), the
  driver's `power(mode,false)` (VBE state save); resume: `driver->power(mode,true)`, `acceleration->power(ctx,true)`
  (2D engine re-initialised, `*_mesa_owner_power(true)`), `fbdev_power_end` without `fbdev_change_commit`: the
  framebuffer claim and its generation survive, so the render3d service, the lease and the client stay bound (P3).
- `include/ciuki/accel.h` (`struct accel_ops` gains `power`; `display_driver.power` already exists, `display_driver.h` 201),
  `drivers/fbdev.c` (and its `fbdev.h` declarations), and the 2D owners
  (`rage128/driver.c`/`engine.c`, `radeon2d`) wire the op. Evidence: host (a power cycle with a parked client, its next
  request served); QEMU S3 on `ati-vga` (lead); real boards.

### L.9 Round 5 (2026-11-25): one vblank hook, the AGES control, the Radeon asynchronous CP

Directive section "Round 5" (2026-11-25 04:45) and the lead's decisions on round 4 (R4-1 (b), R4-2, R4-3). Sources, in
addition to L.7/L.8: Linux v4.4 `radeon_cp.c` (pinned, sha256 `5dcf1266...` = `SHA256SUMS`) 90-110
(`radeon_write_ring_rptr`, `radeon_get_scratch`), 748-852 (`radeon_cp_init_ring_buffer`: ages and their SAREA copies
zeroed, `SCRATCH_UMSK` 0x7), 865-900 (`radeon_test_writeback`), 1547/1552 (their order in `radeon_do_init_cp`), 1617-1649
(`radeon_do_resume_cp`), 1919-1958 (`radeon_freelist_get`), 1977-2000 (`radeon_wait_ring`: `space > n`); `radeon_drv.h`
1830-1833 (LAST_FRAME/DISPATCH/CLEAR/SWI = SCRATCH_REG0-3), 2065-2081 (`RADEON_RING_ALIGN`, `BEGIN_RING`: its wait ignores
the timeout); `radeon_irq.c` 241-256, 315-329 (`radeon_wait_irq`, `radeon_irq_wait`); `radeon_state.c` 1585
(`radeon_cp_discard_buffer`); Mesa 7.11.2 `radeon_bo_legacy.c` 171-242 (`legacy_get_current_age` reads MMIO
`GUI_SCRATCH_REG3`, `legacy_wait_pending` spins with `usleep(10)`), 636-690 (`DRM_RADEON_TEXTURE` retried on `-EAGAIN`),
`radeon_cs_legacy.c` (`IRQ_EMIT` after each command buffer: the BO ages), `radeon_common.c` 279-367
(`radeonGetLastFrame`, `radeonWaitIrq` retrying `EBUSY`, `radeonWaitForFrameCompletion`), `radeon_ioctl.c` 464-474 and
`r200_ioctl.c` 75-87 (the clear throttle on `last_clear`), `common/vblank.c` 208-434 (`driGetDefaultVBlankFlags`,
`driDrawableInitVBlank`, `driWaitForVBlank`), `r128_context.c` 347-352 and `radeon_common_context.c` 840-848 (vblank flags
from the screen's IRQ_NR); libdrm 2.4 `xf86drm.c drmWaitVBlank`; Khronos `WGL_EXT_swap_control` rev. 1.5 (fx-cxwglswap).

#### L.9.1 One wait_vblank hook (fx-legacydrm + fx-cxwglswap)

- `cm_display.wait_vblank(void *, struct ciuki_drm_wait_vblank *)` is the only hook: `device.c` sends
  `CIUKI_DRM_WAIT_VBLANK` (kind 12, still free on the integration head) and the kernel answers with Linux
  `drm_wait_vblank_ioctl` semantics (type bits validated there: SIGNAL/EVENT refused, SECONDARY per the module's CRTC
  count; relative requests come back absolute; timestamps). fx-cxwglswap's `(relative, sequence, *reply)` hook is gone;
  its WGL interval pacing (`cm_dri_swap_interval`, `cm_dri_wait_swap`, Mesa's `driSwapControlExtension` and
  `driWaitForVBlank`) reaches the kernel only through libdrm `drmWaitVBlank`, which forwards the whole libdrm request.
- Swap control exists only where Mesa would wait: upstream gives a drawable `VBLANK_FLAG_NO_IRQ` when the screen's IRQ_NR
  is 0. The CiukiOS drawable starts with `swap_interval` 0, so MakeCurrent never sets those flags; the families' adapters
  pass the screen's `irq` (r128 `r128Screen->irq`, Radeon `radeonScreen->irq`: the kernel's GETPARAM answer) and
  `cm_dri_swap_interval` refuses (-ENOTSUP) without it. Setting an interval changes only the INTERVAL/THROTTLE/SYNC bits
  (NO_IRQ and SECONDARY kept). Without this rule every swap of an irq-free board (no firmware-proven route, the DDX's
  fallback) would have failed with -EOPNOTSUPP and dropped its frame (`gl_mesa_present` skips the present on a swap
  error).
- Bounded failure: a wait the kernel ends after its 3 s bound (-EBUSY: the interrupt delivers no vblank, e.g. QEMU's
  ati-vga rv100 without `CRTC_CRNT_FRAME`, L.4) marks the device's vblank broken for its lifetime: that frame is still
  swapped and presented (Mesa ignores `driWaitForVBlank`'s result; the error is not recorded for the swap), later waits
  answer -ENOTSUP locally, and swap control is withdrawn (the WGL extension string and procedures disappear), instead
  of a 3 s stall per frame. Other wait errors keep fx-cxwglswap's propagation.
- Evidence: `mesa_swap_control.inc` (bridge forwarding, local refusals, the IRQ gate, the timeout fallback) in
  `mesa_r128_test.c` (IRQ_NR 10 and 0) and `mesa_radeon_test.c` (IRQ_NR 11 and 0); `mesa_r128_wgl_test.c` and
  `mesa_radeon_wgl_test.c` end to end: WGL -> Mesa -> libdrm -> `device.c` -> the transport's copies
  (`drm_transport_model.h`, now routing WAIT_VBLANK as `direct_wait_vblank`) -> `drm_wait_vblank` -> the family owner ->
  the module's wait, with intervals 1/2/clamp/0 and the timeout fallback.

#### L.9.2 CIUKI_DRM_AGES (kind 13, lead decision R4-1 (b))

- `abi.h`: `CIUKI_DRM_AGES` = 13 (the next free kind after 12 on `main`, the integration head and every worktree),
  `CIUKI_DRM_AGES_MAX` = 7, `struct ciuki_drm_ages {count; age[7]}` (32 bytes). Pointer-free: the kernel fills a zeroed
  record and copies it out after every answer (_IOR); nothing of the caller's is read; one record on the wire
  (`render3d_wire_valid`).
- Kernel: `render3d_transport.c direct_ages` under the service reservation (the whole call: never a wait),
  `drm.c drm_ages` (the client checks of `drm_wait_vblank`, the driver's count bounded to 7), `drm_driver.ages`
  (new last member; every positional initializer gained `NULL /* fx-legacydrm round 5 ages */`).
- Radeon: `mesa_owner.c ages_op` = the transport's SCRATCH_REG0-3 (LAST_FRAME, LAST_DISPATCH, LAST_CLEAR, LAST_SWI), no
  presenter section (Mesa reads them from the register map without a lock in Linux). Other families: absent
  (-EOPNOTSUPP).
- SDK: `cm_display.ages` (`device.c`); the Radeon adapter's `platform.h` renames Mesa's `usleep` in the R100/common units
  to `cm_radeon_usleep`, which refreshes every live device's register copy (`GUI_SCRATCH_REG0-3` and the writeback page)
  through `CIUKI_DRM_AGES` and then sleeps: `legacy_wait_pending`'s spin now ends when the hardware passes the BO's age.
  No upstream line changes.

#### L.9.3 Radeon R100/R200 asynchronous CP (implemented, round 5)

Transport (`radeon2d/mesa/transport.c`, `radeon_mesa.h`):
- `RADEON_MESA_BUFFERS` 1 -> 4 x 64 KiB at GART 128 KiB; the client GART heap from 384 KiB (640 KiB of the 1 MiB GART).
- `radeon_mesa_cp_queue`: copies the DMA buffers the verifier aged, starts the CP if stopped (`radeon_do_cp_start`),
  writes with the original `BEGIN_RING`/`OUT_RING_TABLE`/`ADVANCE_RING`/`COMMIT_RING`. Before each slice it waits with the
  original `radeon_wait_ring` for BEGIN_RING's own condition (request plus `RADEON_RING_ALIGN` padding below the free
  space), bounded by the platform's `io.pause` (presenter sleeps, 2 s): BEGIN_RING then never waits, since its wait
  ignores the timeout and would write over unread commands. Refused (-EBUSY, the rest unwritten) beyond the bound.
- `radeon_mesa_cp_release`: `radeon_do_cp_idle` (flush, purge, wait-until-idle) and `radeon_do_cp_stop`.
  `radeon_mesa_cp_idle` uses `radeon_do_cp_idle` while the CP is retained. `radeon_mesa_cp_ages`: GET_SCRATCH 0-2 (the
  writeback page when it works) and `LAST_SWI_REG` by MMIO (`SCRATCH_UMSK` 0x7 never writes register 3 back; the original
  `radeon_wait_irq` reads it by MMIO too). `radeon_mesa_cp_wait_irq`: the original `radeon_irq_wait` on the installed SW
  interrupt.
- Two upstream gaps contained at begin (platform glue, no upstream line changed): `radeon_do_init_cp` runs
  `radeon_test_writeback` (1552) after `radeon_cp_init_ring_buffer` zeroed the ages (1547), leaving 0xdeadbeef in
  SCRATCH_REG1 = LAST_DISPATCH until the CP writes the first age; meanwhile `radeon_freelist_get` takes every pending
  buffer as done. And LAST_SWI_REG keeps an earlier client's value while the verifier's `swi_emitted` starts at 0. All
  four ages start at 0 (found by the transport test: the first TEXTURE reply showed LAST_DISPATCH 0xdeadbeef).
- Power: the suspend's idle records the four ages; after `radeon_do_resume_cp` (which zeroes 0-2 with its SAREA, here
  the verifier's) they are written back, so the verifier's buffer ages and the client's BO ages stay ordered across a
  power loss.

Verifier (`radeon2d/mesa/verifier.c`) with the host's optional `queue`/`ages` (both or neither):
- Its register file holds a snapshot of the hardware's SCRATCH_REG0-3, refreshed outside the port section before each
  command and for each reply (the port section cannot nest). GETPARAM LAST_FRAME/DISPATCH/CLEAR, `radeon_freelist_get`
  and `radeon_irq_wait` then read the hardware's ages through the original code.
- TEXTURE: when no buffer is free by the snapshot, the verifier waits (host `ages`, reg 1) for the oldest pending age,
  then the original one-pass `radeon_freelist_get` picks it (its `usec_timeout` loop is this wait, outside the section).
- IRQ_WAIT: the host waits for LAST_SWI (reg 3), then the original `radeon_irq_wait` answers on the snapshot.
- Submissions go to `queue`; PRESENT then waits until the hardware's LAST_FRAME reaches its own swap (L.8.1).
- Replies: the hardware's scratch as before, and the module's SAREA `last_frame/last_dispatch/last_clear` (dispatched;
  `radeon_mesa_result.sarea`).

Owner and platform (`mesa_owner.c`, `mesa_platform.c`, `mesa_owner.h`):
- The L.8.1 claim, as the Rage 128's: `queue` saves the mesalock 2D registers at the first request after a release; the
  section's leave parks the claim (`fbdev_render3d_park`), the next request resumes it, a pending mode change, a lost
  owner or a quarantined client release instead; `drm_driver.poll` (new for Radeon) releases a parked claim after
  `RADEON_MESA_HOLD_US` 20 ms or at once for a mode change; close releases inside its section; power suspends a
  retained CP (its saved 2D registers kept) and the next request starts it again. `ages` waits with presenter sleeps
  inside a section, plain delays outside, the SW interrupt for LAST_SWI when installed, bounded 2 s (the owner's loss).
- IRQ_WAIT runs without the presenter section (no engine state), as `wait_vblank`.
- `drm_driver.control_out` (new for Radeon) copies the wire header back (Linux `_IOWR`): `argument[5..7]` = the SAREA
  counters, `argument[9]` = `CM_RADEON_REPLY_SAREA` (`wire.h`); the SDK's `publish` then sets the SAREA copy from them
  and the register copy from the scratch (an older kernel without the marker: SAREA = scratch, the synchronous meaning).
  Mesa's throttles compare the two (`radeonWaitForFrameCompletion`: LAST_FRAME vs `sarea->last_frame`; the clear
  throttle: LAST_CLEAR vs `sarea->last_clear`).

#### L.9.4 R4-2: the Rage 128 buffer count, measured

8 x 16 KiB kept (lead decision R4-2). The host model's stall counts (`mesa_r128_test.c async_replay`, real Mesa r128, an
engine 40 requests late): 12 frames, 68 requests, 44 buffered in the 8 aged DMA buffers, 33 buffer waits, 29 frame
waits, the hardware at most 2 swaps behind (Mesa's `R128_MAX_OUTSTANDING`). The Radeon replay (4 x 64 KiB, an engine up
to 24 submissions late and one completion per 64 reads of its ages): 15 frames, 158-163 submissions, 27 buffer waits, 5
frame waits, 3 IRQ waits (IRQ_NR 11), 2980 register refreshes from Mesa's BO waits. These are model counts for the
lead's decision record, not timing claims.

#### L.9.5 Evidence still needed (L.4 additions)

- QEMU `-device ati-vga,model=rv100` (lead): a Radeon GL client under the asynchronous CP with no `[3d] radeon-mesa
  lost`, the pointer moving during the game, the desktop's 2D after exit, a mode change admitted mid-game; `ati.c`'s CP
  model decides whether the ring is consumed asynchronously (its `PM4_BUFFER_DL_WPTR` handling, L.4). WGL swap control
  on rv100: one 3 s stall at the first interval-1 swap, then control withdrawn (no vblank counter in `ati.c`).
- Real R100/R200 boards (tester logs): the frame rate, no `lost` line, `[3d] radeon-mesa irq ... result=0` and swap
  control with a real vblank.

### L.10 Page flip through the full-screen lease (implemented, round 5)

Directive "Round 5" item 3 and lead decision R4-3 (round 3 decision 2; contract L.7.5, plan L.8.3). Sources (pinned
upstream line numbers): Linux v6.1.100 `drivers/gpu/drm/r128/r128_state.c` 360-380 (`r128_cce_dispatch_clear`'s page
swap), 467-531 (`r128_cce_dispatch_swap`), 533-571 (`r128_cce_dispatch_flip`), 1234-1268 (`r128_do_init_pageflip`,
`r128_do_cleanup_pageflip`), 1274-1290 (`r128_cce_flip`), 1612-1618 (`r128_driver_preclose`), `r128_drv.h` 113-116,
226-228, 496-499 (`R128_WAIT_UNTIL_PAGE_FLIPPED`), `r128_cce.c` 249-256 (`r128_do_cce_stop`); Linux v4.4
`drivers/gpu/drm/radeon/radeon_state.c` 1395-1450 (the swap's page test), 1451-1496 (`radeon_cp_dispatch_flip`),
2183-2232 (`radeon_do_init_pageflip`, `radeon_cp_flip`), 3179-3190 (`radeon_driver_preclose`), `radeon_cp.c` 2154-2165
(`radeon_master_destroy`'s flip-back), `radeon_drv.h` 528-533, 1935-1939, `radeon_drm.h` 456-457; Mesa 7.11.2
`r128/r128_lock.c` 49-57, 79-90 (`r128UpdatePageFlipping` from `r128GetLock`), `r128_ioctl.c` 330-391
(`r128PageFlip`), `r128_screen.c` 356-373, `radeon/radeon_common.c` 526-570 (`radeonPageFlip`), 586-620, 878-887
(`radeonUpdatePageFlipping`), `common/drirenderbuffer.c` 144-180 (`driFlipRenderbuffers`); xf86-video-r128 6.12.1
`r128_dri.c` 1238-1290 (`R128EnablePageFlip`: SAREA `pfAllowPageFlip`), `r128_driver.c` R128AdjustFrame ("Base &= ~7");
xf86-video-ati 6.14.6 `radeon_dri.c` (RADEONEnablePageFlip: SAREA `pfState`), `radeon_reg.h` (CRTC2_GEN_CNTL 0x3f8,
CRTC2_EN bit 25), RADEONDoAdjustFrame ("Base &= ~7").

#### L.10.1 Authority and layout (F1, F2)

- ABI (`abi.h`): `struct ciuki_drm_info` gains the last member `flags` (84 bytes, frozen by a static assert);
  `CIUKI_DRM_INFO_PAGE_FLIP` = 1; `CIUKI_DRM_INFO_V1_BYTES` = 80. QUERY and OPEN accept both record sizes
  (`render3d_wire_valid`, `drm.c drm_info_bytes`): an earlier SDK's 80-byte record gets the same layout and no flag, and
  only `bytes` are copied back. No syscall, message, DEVCTL or DRM kind number is used.
- Authority (`drm.c`): `drm_dispatch_lease` is `drm_dispatch` for the present-lease path only
  (`render3d_transport.c` passes `drm_lease_dispatch` to `display_present_drm_control`, in the worker and in the calling
  thread); window drawables and the desktop's token keep `drm_dispatch`. During an OPEN, `render3d_service.flip_lease`
  is true when the OPEN came through the lease, its record has the flags member and the client is the leased mode's
  size and pixel format (`fb->width/height/bpp`, not windowed). The family's open may then lay the client out for its
  flip; drm.c clears the flag in the reply otherwise. QUERY never reports it.
- Layout: unchanged planes. Front and back stay private, page-aligned heap planes with guard pages; the flip needs
  them to be what the mode's CRTC scans: `color_pitch == fb.pitch` (CRTC_PITCH, which the 2D owners qualified equal to
  fb.pitch), size and format equal, offsets past the visible frame, 8-byte aligned (the DDXs' AdjustFrame), inside the
  CRTC's range (Rage 128 32 MiB; Radeon the adapter's 32 MiB client window). Owner op `flip_layout`
  (`rage128/mesa_platform.c`, `radeon2d/mesa_platform.c`). Radeon also requires CRTC2 off or absent
  (RADEON_SINGLE_CRTC), because `radeon_cp_dispatch_flip` writes CRTC2_OFFSET too; CRTC2's offset registers are read
  there (inside the presenter section: the first host run found the read outside it, a mesalock violation, fixed).
- Why the planes stay private (option kept from L.7.5 F2, not X's model where the front buffer is the console): the
  heap's guards, transfers and zeroing keep their invariants, and the console's page is never a client render target.
  The cost is the cleanup's extra step (L.10.3).

#### L.10.2 The module's flip (unmodified upstream code)

- Rage 128: the verifier admits `DRM_R128_FLIP` only for a flip client (`-EOPNOTSUPP` otherwise, before anything is
  staged), accepts the client's SAREA `pfAllowPageFlip` (0/1) and `pfCurrentPage` (0/1; the module writes it and never
  reads it: its own `current_page` is used, and the request's copy is overwritten with it). The original
  `r128_cce_flip` runs: its first call `r128_do_init_pageflip` reads and writes CRTC_OFFSET/CRTC_OFFSET_CNTL by MMIO
  through the client host's CRTC-only `read`/`write` (`mesa_owner.c crtc_access`: those two registers, a flip client,
  the current generation; every other access answers 0 or `-EACCES`, as before), then `r128_cce_dispatch_flip` queues
  `WAIT_UNTIL_PAGE_FLIPPED` and CRTC_OFFSET of the other plane with the frame age. A FLIP's reply waits like a SWAP's
  (Mesa's `R128_MAX_OUTSTANDING`). `r128_cce_dispatch_clear` swaps FRONT/BACK on page 1, as upstream.
- Radeon: the verifier admits `DRM_RADEON_FLIP` likewise; for a flip client the module's SAREA `pfCurrentPage` is kept
  across requests (the synchronous path forced 0). The original `radeon_cp_flip` runs: `radeon_do_init_pageflip` reads
  CRTC_OFFSET_CNTL/CRTC2_OFFSET_CNTL from the verifier's register file, which the owner's values seed
  (`radeon_mesa_config.crtc_offset_cntl/crtc2_offset_cntl`), and queues them with the flip latch;
  `radeon_cp_dispatch_flip` queues `WAIT_UNTIL_3D_IDLE`, CRTC_OFFSET and CRTC2_OFFSET (frame x/y 0, crtc2_base 0) and the
  frame age.
- Transactionality: a FLIP that fails after `r128_do_init_pageflip` wrote the CRTC (the queue refused) is the owner's
  loss (quarantine); the heap is retained, so a page the CRTC may still show is never reused.

#### L.10.3 Cleanup before the heap returns (F4, F5)

- Close (`close_device` of both owners): after the idle and before the guards, the release and the heap's return, the
  verifier's `*_mesa_flip_cleanup` runs, also after a failed idle:
  - Rage 128: the original `r128_do_cleanup_pageflip` (the saved registers by MMIO, page 0 by the ring when page 1 is
    shown), the words queued and proven idle, then the saved CRTC_OFFSET/CNTL written again: in Linux page 0 is the X
    server's front buffer, the console; here it is the client's private front plane, so the console's scanout is the
    saved one (class S, platform glue, no upstream line changed).
  - Radeon: `radeon_master_destroy`'s flip-back (`radeon_cp_dispatch_flip` when `pfCurrentPage` is 1) queued and proven
    idle, `radeon_driver_preclose`'s `page_flipping = 0`, then the owner's `scanout_home`: CRTC_OFFSET_CNTL and
    CRTC_OFFSET as `radeon_engine_prepare` qualified them (0) and CRTC2's as read at OPEN (upstream never restores the
    latch bit; class S).
  - A failure keeps the error (quarantine, heap retained) but the console's registers are written anyway (best effort:
    the console shows if the engine stopped); a later close retries what remains. The register writes are allowed
    after a quarantine (generation still current).
- PRESENT of a client that flipped is refused (`-EINVAL`) before any section, quarantine or staging: such a client
  shows its frames by flipping.
- Console takeover: `fbdev_panic_scanout_home` now calls `accel_ops.panic_home` whenever it is set (before: only with
  `flip`). The Rage 128 and Radeon 2D owners define it: the CCE/CP stopped first (`r128_do_cce_stop`'s two writes,
  `CP_CSQ_CNTL` 0), so no queued flip moves the scanout again, then CRTC_OFFSET_CNTL 0 and CRTC_OFFSET 0 (register
  writes only, as the panic path requires). A recovery or mode change closes the client first (the accelerator stop
  refuses while it is open), so the cleanup above runs.

#### L.10.4 Display owner and fbdev (F3)

- Neither 2D owner defines `accel_ops.flip`, so fbdev's own flips (`scanout_home_locked`, the lease's "engine" second
  page) never program CRTC_OFFSET on these families, and the "vbe" method needs no accelerator: CRTC_OFFSET belongs to
  the module's ring while a client flips without any fbdev change. A family that later adds `accel_ops.flip` must
  exclude a flip client first.
- `radeon2d/engine.c before_draw` re-proves the scanout before every 2D draw and quarantined itself on a non-zero
  CRTC_OFFSET/CNTL. `radeon_engine.scanout_lent` (set by the platform's `initialize` for a flip client, cleared by its
  release after the close's cleanup) leaves exactly those two registers out of the proof; every other change stays a
  fault. The Rage 128 engine proves the scanout only at activation.

#### L.10.5 SDK

- `cm_display.page_flip` from the reply's flag (`device.c`). A double-buffered context advertises the DDX's SAREA word:
  Rage 128 `pfAllowPageFlip` (Mesa's `r128UpdatePageFlipping` takes it at the first hardware lock), Radeon `pfState`
  (`radeonUpdatePageFlipping`). Mesa's swap then calls `r128PageFlip`/`radeonPageFlip` (its `driWaitForVBlank` first:
  WGL swap control paces flips through the kernel's `CIUKI_DRM_WAIT_VBLANK`), whose FLIP the adapters forward
  (`DRM_R128_FLIP`, `DRM_RADEON_FLIP` with Mesa's drawable box); after each success the SAREA `pfCurrentPage` toggles as
  the module's does, so `driFlipRenderbuffers`/`radeon_flip_renderbuffers` draw into the hidden plane.
- `cm_driver.flipped`/`cm_flipped`: once the device flipped, `gl_mesa_present` (opengl32) sends no PRESENT after a swap
  or a front-buffer flush (front-buffer drawing is on the shown page).

#### L.10.6 Limits and evidence

- Limits: i810 (`i810_dma_dispatch_flip`) waits for its GTT prerequisite. Screen captures (the desktop's CAPTURE, the
  SSH snapshot) read row 0, the console page, while a client flips (they show the frame before the game's first flip);
  a lease's software pointer (fx-gamecursor2, ARGB shapes only: two-colour shapes use the hardware cursor on both
  families) is drawn on row 0 and not seen while page 1 is shown. A power cycle is refused for a flipping client
  (L.11.4).
- Host evidence (verification table of the round-5 report): Mesa r128 and R100/R200 real-driver replays (FLIP
  admitted only with the flag, draws and clears never into the shown plane, no swap blit, PRESENT refused, cleanup from
  page 1 and page 0 including a refused first attempt), the production r128 platform with the asynchronous CCE model
  (lease-only layout, CRTC_OFFSET from the ring, cleanup before the heap returns), the Radeon lock scenario `flip`
  (lease-only, CRTC2 rule, scanout lent and returned, PRESENT untouched), WGL end to end on Rage 128, the 2D owners'
  panic_home and scanout lending.
- QEMU (lead): `-device ati-vga,model=rage128p` and `model=rv100`: whether `ati.c` scans out at CRTC_OFFSET (its
  `ati_vga_update`/`vga` base) and honours WAIT_UNTIL (else the CP may stall: bounded, the owner's loss); a GL game at
  the desktop's own mode and at a lease-set mode; Alt+Tab (the revoke's cleanup) and a panic (the console visible).
- Real boards / tester logs: tear-free frames, the console back after exit, no `[3d] ... lost` line.

### L.11 The display side of power (implemented, round 5)

Directive "Round 5" item 3 and lead decision R4-3 (round 3 decision 6; contract L.7.3 P1-P6, plan L.8.4). Sources:
Linux v4.4 `radeon_drv.c` 294-321, `radeon_cp.c` 1617-1649/1863-1872 (round 3); xf86-video-ati 6.14.6 `radeon_driver.c`
EnterVT/LeaveVT and `radeon_dri.c` 1831-1863 `RADEONDRIResume`; xf86-video-r128 6.12.1 `r128_driver.c` 2803-2865;
CiukiOS `core/display.c display_power_suspend/resume`, `drivers/fbdev.c change_begin/change_admit` (the mode-change
transaction this keeps out of the power cycle), `vm/biosvm.c biosvm_video_power_state` (the VESA DDX's LeaveVT/EnterVT
state), `include/ciuki/accel.h`.

#### L.11.1 The kept transaction (P1-P3)

- `accel_ops.power(ctx, resume)` (optional, last member): presenter held by fbdev's power transaction.
- `fbdev_power_begin` (thread context, no lock held): only with a bound accelerator that has the op (`-EOPNOTSUPP`
  otherwise); raises `change_pending` so a parked 3D claim is released by its next request or the display worker's
  poll (the families' `section_leave`/`poll`, as for a mode change), waits for the job in flight (bounded,
  `FBDEV_INFLIGHT_BOUND_MS`), then under the presenter refuses while anything else owns the display (changing,
  preparation, a batch, a drawing claim, another accelerator) and sets `changing` (presents, 2D requests and
  `fbdev_render3d_enter` refused: P1) and `powering`. No accelerator stop, no framebuffer quiesce, no commit: the claim
  and its generation survive (P3), so the render3d service, the lease, the client's binding and the owners' `valid()`
  stay true.
- `fbdev_power_accel(resume)`: the op under the presenter. Between a successful suspend and the resume call
  `fbdev_firmware_ready()` is true (the accelerator is parked: its engine idle, its 3D client suspended), so the
  firmware's state save/restore may run as after a stop (fx-q3vbe's rule kept: never under a live accelerator). A failed
  resume quarantines the accelerator (`adapter->quarantine`, `accel_block`, CPU path; the next mode change may recover
  it). `fbdev_power_end` ends the transaction (no `fbdev_change_end`: nothing to re-activate).
- `display_power_suspend`: the existing refusals stay (a full-screen display, a present provider, a check, a frame
  awaited: P4). Then `power_suspend_kept`: begin, the accelerator's suspend, the firmware's state save (the bound
  driver's `power` or `biosvm_video_power_state`). The kept path needs the firmware's own state (the restore of the
  same mode without a commit). Without it (`-EOPNOTSUPP`), when the client cannot be kept (`-EBUSY`), or when begin is
  refused for want of the op, the accelerator is resumed, the transaction ended and today's stop path runs (P4: which
  refuses while a 3D client is open, as before). `display_power_resume` (kept): the firmware's restore, then the
  accelerator's resume, then end; a firmware failure falls to `recover_mode` of the same mode.

#### L.11.2 The 2D owners (P2)

- Rage 128 (`rage128/engine.c power`): suspend = the 2D engine idle, then `r128_mesa_owner_power(false)` (weak: 0 without
  the 3D platform; the DDX's CCE stop, GEN_INT_CNTL kept). Resume = `r128_engine_init` again on the same framebuffer and
  register window (its read-only scanout proof of the restored CRTC, the 2D defaults, the cursor hidden), then
  `r128_mesa_owner_power(true)` (the module's R128_INIT steps).
- Radeon (`radeon2d/engine.c power`): suspend = idle, then `radeon_mesa_owner_power(false)` (the CP stop and
  `radeon_suspend`). Resume = `before_draw`'s scanout proof on the restored CRTC, the 2D state
  `radeon_engine_activate` programs (RB3D_CNTL, the destination cache mode, the pitch/offsets, the default scissor), the
  cursor hidden, then `radeon_mesa_owner_power(true)` (`radeon_resume`, `radeon_do_resume_cp`).
- fbdev clears `batch_cursor_shape` at resume and the display's `changed()` makes the desktop set its cursor again.

#### L.11.3 VRAM (P5)

Kept as is, as Linux and X do; the guard pages are verified at close, so a board that loses VRAM in S3 shows a guard
failure and a quarantined client, bounded.

#### L.11.4 Limits and evidence (P6)

- A page-flipping client is not kept: `r128_mesa_owner_power(false)` and `radeon_mesa_owner_power(false)` answer
  `-EBUSY` untouched (its scanout is the module's; the firmware's restore resets CRTC_OFFSET under it and the 2D
  owners' resume proofs expect 0), so the stop path decides (it refuses while the client is open, as before this round).
- A full-screen lease (the usual 3D case: a lease-set mode, `present_provider`) still refuses the suspend at the display
  level, unchanged; the kept path serves a client of the desktop's own mode.
- Host: `display_test.c` kept power (the real display.c and fbdev.c: the op inside one transaction, mode, framebuffer
  and generation kept, no 3D section meanwhile, firmware only while parked, the stop-path fallbacks, a failed resume to
  the CPU path), `rage128_engine_test.c` and `radeon2d_test.c` power cycles, the platforms' flip refusals.
- QEMU (lead): an S3 cycle on the `ati-vga` twins with a GL client at the desktop's mode (its next request served, the
  desktop's 2D and cursor back). Real boards: S3 with a client open.

### L.12 Round 6 (2026-11-25): what the user sees while a module flips, the Radeon GART heap, MGA, Mach64 and i810 DMA

Directive section "Round 6" (2026-11-25 09:57). Lead decisions on round 5: R5-1 interval 1 stays the default; R5-2 the
Radeon GART heap at the xf86-video-ati 6.14.6 DDX default; R5-3 the two contained radeon gaps accepted; R5-5 private
planes with the console restore at close; R5-6 screen capture, the SSH snapshot and the lease software pointer follow
the page being scanned out; R5-7, R5-8 and R5-9 accepted. This round: R5-6, MGA/Mach64/i810 asynchronous DMA per L.8.1
(i810 after its GTT), i810 page flip.

#### L.12.1 R5-6: captures and the lease pointer follow the module's shown page (implemented)

- Display side (`drivers/fbdev.c`, `include/ciuki/fbdev.h`): `fbdev_render3d_scanout(offset, settled)`, called by the
  family inside its 3D section (presenter held) after a request of a flipping client, records the plane the module's
  last queued flip shows (`offset` bytes from the framebuffer's start; 0 = row 0 again) and whether the engine executed
  that flip (`settled`). It is live only for this generation, this accelerator and a non-windowed framebuffer
  (`module_page_live`).
- Screen reads (`capture_page`: the desktop's CAPTURE and the SSH snapshot through `fbdev_capture_rows`) read the shown
  plane through the uncached capture window (`vram_window`, shared with the VBE flip's second page) once it is settled;
  an unsettled plane answers `-EAGAIN`/no rows (the retry sees it settled). `fbdev_capture_rows` now goes through a
  parked 3D claim whose owner proved that nothing it queued writes the screen (`present_begin_cpu`, as the CPU presents
  and the pointer do): with the asynchronous CCE/CP a running game keeps its claim parked between frames, and every
  capture was refused before. The client's engine is never synchronised from there.
- The lease's software pointer (fx-gamecursor2) gets a third save-under slot for the module's plane (`lsc.page[2]`):
  drawn once the plane is settled, owed while the flip is queued (`lsc_owe`). A flip to another page voids the
  save-under of the page the CRTC leaves (that plane is the client's back buffer again and its next frame covers it;
  writing the saved pixels back would race the engine's drawing). `fbdev_render3d_pointer_owed` tells the family that a
  software pointer waits for the queued flip; the family then waits for that flip's frame age (bounded, the owner's
  loss beyond 2 s, as its other waits) before it parks, so the pointer is drawn on the page the user sees.
- Families: Rage 128 (`r128_mesa_shown`: `r128_cce_dispatch_flip`'s `current_page` back/front offset and the frame age,
  settled once `LAST_FRAME_REG` reached it) and Radeon (`radeon_mesa_shown`: SAREA `pfCurrentPage`, `back_offset` /
  `front_offset`, settled at `SCRATCH_REG0` = LAST_FRAME). The owners' `shown` op runs after each locked request; the
  close's flip cleanup and the platform's release/teardown say 0 (row 0) before the heap returns; a release idles every
  flip (settled). `fbdev_panic_scanout_home` resets the record (panic_home showed row 0). i810 joins when its flip lands
  (L.12.5).
- Evidence: host `display_present_frames_test.c` (real fbdev.c: captures and the pointer on the client plane, only once
  settled, the plane left behind never written back, row 0 again at the cleanup, panic home), `mesa_r128_platform_test.c`
  (production r128 platform with the CCE model: unsettled without a wait while the engine is late, the park only after
  `LAST_FRAME_REG` reached the flip while the pointer is owed, settled by the poll's release, row 0 at close also when
  refused), `radeon_mesa_lock_test.c flip` (the record written inside the claim, the same rules on SCRATCH_REG0).

#### L.12.2 MGA G200/G400 retained primary DMA (implemented)

Sources: Linux v6.1.100 `mga_dma.c` 55-104 (`mga_do_wait_for_idle`), 105-159 (`mga_do_dma_flush`), 160-215 (wrap
start/end), 247-387 (freelist), 897-934 (`mga_do_init_dma`'s primary setup), `mga_drv.h` 370-390 (`TEST_AGE`,
`AGE_BUFFER`), `mga_state.c` 655-663, 702-709, 755-761 (the discard of a dispatched buffer), 1037-1081 (fences),
`mga_irq.c` 79, 128-131; xf86-video-mga 2.0.1 `mga_dri.c` 326-335 (1 MiB primary, 128 x 64 KiB buffers); Mesa 7.11.2
`mgaioctl.c` 493-495 (glFinish: SET_FENCE then WAIT_FENCE).
- `matrox/mesa_dma.c` (new) compiles `mga_dma.c`'s primary stream and freelist a second time over the owner's real MMIO
  (`CIUKI_MGA_DRM_FREELIST`; the guard listed in `third_party/linux-dri1-drm/mga/PATCHES.md`; the copies get their own
  names in `mesa_drm_port.h`). Ring: 64 KiB in the client's pinned DMA RAM after the 32 KiB WARP pages; 4 x 64 KiB
  buffers (the upstream size; Rage 128 keeps 8, Radeon 4, L.9.4). `mga_ring_start` replays `mga_do_init_dma`'s primary
  steps (idle, PRIMADDRESS | DMA_GENERAL, the primary fields, high_mark, the SAREA wrap/frame ages, a fresh freelist);
  `PRIMPTR` stays 0 (upstream's `#if 0`: no status writes).
- Verifier (`mesa_drm.c`): with the host's optional `buffer`/`queue`, VERTEX, INDICES and ILOAD reserve a buffer from
  the original `mga_freelist_get` before emitting (its bus address in SECADDRESS/SETUPADDRESS/SRCORG); a refusal emits
  nothing and keeps the reservation (A4). `queue` copies the data into the buffer, appends the checked words and kicks
  them with the original `FLUSH_DMA` (no wait); the dispatched buffer is aged (`AGE_BUFFER`) and put back
  (`mga_freelist_put`).
- Space rule (platform glue, L.12.2-S1): upstream emits while wrapped once high_mark bytes are free and ages those
  dispatches with `last_wrap`, which `wrap_end` increments when the engine reaches the end; `TEST_AGE` could then hand out
  a buffer while the engine only starts the part that reads it. Here nothing is appended while the ring is wrapped: the
  request waits for the engine to finish the end and for `mga_ring_service`'s original `wrap_end` (`-EBUSY` meanwhile).
- Owner (`mesa_owner.c`): the L.8.1 claim through `matrox3d_mesa_section/unsection` (park/resume of the 2D owner's
  memory ops), `ring_begin` (`matrox3d_mesa_submit`'s preamble once: idle, 3D baseline, `mga_warp_init`, PRIMPTR off),
  the display worker's `poll` (20 ms hold or a pending mode change), release = drain (wrap ends, soft traps), the
  primary DMA's idle proof, the 2D state restored, bus mastering off. Transfers, PRESENT (before the 2D blit), guards,
  open of another client and close release first. Waits are bounded (2 s) with presenter sleeps.
- Contained upstream gap (L.12.2-S2): `mga_driver_fence_wait` is satisfied once `last_fence_retired` reaches N
  (`mga_irq.c` 128-131), but fence N's own SOFTRAP raises it from N to N+1 (`mga_irq.c` 79), so Mesa's glFinish could
  return before its last batch. The owner waits (bounded, presenter sleeps) for fence N's own trap
  (`last_fence_retired > N`), then the original `mga_wait_fence` answers unchanged.
- Evidence: host `mesa_mga_owner_test.c` (the original FLUSH_DMA kicking without waiting, the claim parked and resumed,
  SOFTRAP fences retired by the bounded WAIT_FENCE service, the poll's release after the hold, six ILOADs through the
  original freelist against a late engine with intact texels, PRESENT releasing first, the original wrap around the
  ring, a stuck engine's release kept pinned); `mesa_mga_test.c` (real Mesa G200/G400 through the asynchronous host).
  No QEMU model: a real G200/G400 board.
- Amendment (fx-xddxinteg round 3, 2026-11-25): the 2D owner is the xf86-video-mga 2.0.1 DDX (fx-ddxmga,
  `docs/design/mga-ddx-port.md` "The DDX beside the Mesa client's retained DMA"). The release's "2D state restored"
  is `restore_state` followed by the DDX's return (`ddx_restore`: `MGAStormSync`, `MGAStormEngineInit`), in the order
  of upstream's `MGAGetQuiescence` (DMA idle, then the 2D state). No DDX return happens while the ring is retained or
  parked, and none after a failed idle proof. The DDX's hardware cursor operations, which fbdev passes through the
  parked claim, no longer synchronise the drawing engine, as upstream's cursor callbacks don't. Evidence:
  `mesa_mga_owner_test.c` (the DDX returns counted and checked at each release), `mga_ddx_platform_test.c` (the
  cursor with the primary DMA running).

#### L.12.3 R5-2: the Radeon GART heap (implemented)

`radeon2d/mesa/radeon_mesa.h`: the client GART heap is the GART texture area of the xf86-video-ati 6.14.6 default
layout for R100/R200 (`radeon_driver.c` 2438-2445 `RADEON_DEFAULT_GART_SIZE` 8 MB, `RADEON_DEFAULT_RING_SIZE` 1 MB,
`RADEON_DEFAULT_BUFFER_SIZE` 2 MB; `radeon_dri.c` 653-680 `RADEONDRIInitGARTValues`: the ring map 1 MiB + 4 KiB, the
read-pointer page, 2 MiB of buffers, the rest 8 MiB - 3 MiB - 8 KiB rounded down to the texture granularity
2^`RADEONMinBits((s - 1) / 64)` = 128 KiB: 39 x 128 KiB = 5111808 bytes). The ring and the 4 DMA buffers keep this
port's measured sizes; the private GART grows to hold the DDX's heap after them (5.25 MiB, was 1 MiB with 640 KiB).
Cost: one physically contiguous, pinned 5.25 MiB allocation per open client (below 1 GiB); a failed allocation refuses
the OPEN, bounded (the client falls back to software), as before.

#### L.12.4 Mach64 bus-master DMA (implemented)

Sources: drm.git libdrm-2.4.14 `shared-core/mach64_dma.c` 116-140 (`mach64_wait_ring`), 142-175 (`mach64_ring_idle`),
195-227 (`mach64_do_dma_flush`, `mach64_do_dma_idle`), 662-702 (`BEGIN_RING`/`ADVANCE_RING`: the previous
descriptor's EOL cleared while the bus master may run), 709-805 (`mach64_add_buf_to_ring`,
`mach64_add_hostdata_buf_to_ring`), 821-1005 (`mach64_bm_dma_test`), 1007-1220 (`mach64_do_dma_init`: the DMA test and
its MMIO fallback), 1223-1366 (`mach64_do_dispatch_pseudo_dma`: `reg += 4` per value, 1344), 1555-1700 (completion
reclaim, freelist); `mach64_drv.h` 539-686 (`mach64_ring_start/resume/tick/stop`, `mach64_update_ring_snapshot`);
`mach64_state.c` 486-546 (`copy_from_user_vertex`), 548-630 (`mach64_dma_dispatch_vertex`); xf86-video-mach64 6.9.7
`aticonfig.c` 375/441-446 (`DMAMode` default "async"), `atidri.c` 762-777 (16 KiB `DRM_CONSISTENT` descriptor ring),
878-883 (PCI DMA buffers `DRM_PCI_BUFFER_RO`), 841-842 (`is_pci`, `dma_mode`).
- Mode: the DDX's default, `MACH64_MODE_DMA_ASYNC`, on a PCI board (`is_pci`; AGP stays M). The module's own
  `mach64_bm_dma_test` decides; when it fails the module falls back to pseudo-DMA by itself (upstream) and the port
  keeps today's synchronous path for that client. The platform never forces MMIO when bus mastering is available.
- Memory (`mach64/mesa_platform.c`): the 16 KiB descriptor ring at a 16 KiB-aligned bus address (the DRM's
  `_DRM_CONSISTENT` map is size-aligned) and 8 x 16 KiB DMA buffers (`MACH64_BUFFER_SIZE`; the DDX adds
  `bufferMapSize / MACH64_BUFFER_SIZE` of them) in one physically contiguous, pinned allocation below 4 GiB, plus the DMA
  test's 4 KiB data page (`drm_pci_alloc`); descriptors carry their real bus addresses. PCI bus mastering on while a
  bus-master client is open (as `pci_set_master` at the DRM's load), off at the last release.
- Allow-list (`mesa/port.c`): a bus-master instance adds exactly the registers its bus-master path writes by MMIO:
  `DST_HEIGHT_WIDTH` (the kick of `mach64_ring_resume`) and `PAT_REG0/PAT_REG1` (the DMA test, restored at its end).
  No CRTC, PLL, LCD, clock, memory-controller or interrupt register.
- What the chip fetches (port policy, L.12.4-S1): in pseudo-DMA mode every register a buffer names passed the port's
  allow-list at write time; with bus mastering the chip executes the buffers itself, and `ADVANCE_RING` links new
  descriptors into a running chain without any MMIO write the port could check. Upstream's `copy_from_user_vertex`
  checks only the first register of each run (`mach64_state.c` 517-520), while the run writes `count` consecutive
  registers (`mach64_do_dispatch_pseudo_dma` 1344: `reg += 4`): a run starting at 0x1c0 with a count above 1 reaches
  `SETUP_CNTL` and beyond. The port's preflight therefore checks every register of every run of a VERTEX payload
  against upstream's own setup-engine set (DMA indices 0x190-0x1c0 and 0x1ca-0x1cf) before the module runs, in both
  modes; the module's own emissions (state, scissor, clear, swap, blit setup) name only its constant targets, and
  HOSTDATA descriptors feed the host-data FIFO.
- Retained claim (L.8.1): the bus master runs between requests under a parked claim (the 2D owner's MMIO must not run
  while it fetches: its GUI FIFO is shared); the first request after a release saves nothing (the 2D context is
  restored by `m64_dri_restore` at release, as `ATIMach64Sync` after `DRM_MACH64_IDLE`); the display worker's poll
  releases after 20 ms or at once for a pending mode change; release = the module's `mach64_do_dma_idle` (ring idle,
  `mach64_ring_stop`: SRC_CNTL 0 and BUS_MASTER_DIS, the used buffers released) then the 2D owner's restore.
  PRESENT, transfers, guards, close and the open of another client release first. Waits (the module's freelist and
  ring waits, Mesa's `FRAMES_QUEUED` throttle) are bounded by the module's `usec_timeout` and the port's call budget,
  with a presenter sleep per elapsed millisecond.
- Implementation: `mach64/mesa/port.c` (host `dma_alloc`/`dma_free`; `drm_pci_alloc` for the DMA test;
  `instance_writable`; `vertex_runs_valid` in preflight; `mach64_mesa_bus_master`/`_release`/`_busy`; the
  post-request idle and restore only in pseudo-DMA mode; a create that fails after the DMA test runs upstream's
  `mach64_do_engine_reset` before the memory returns, and retains it if even that cannot reach the chip),
  `mach64/mesa_owner.c` (bus mastering on before the module's INIT when the owner offers the ops, off after a
  fallback or the destroy; `retain` after each request; `drop` before transfer, PRESENT, close and open; `poll`),
  `mach64/mesa_platform.c` (`dma_alloc` with the alignment's slack trimmed, `mm_pin` to-device; the PCI command
  register's bus-master bit; the kick/test registers admitted only while it is on; `retain`/`drop`/`poll` and the
  parked section as the Rage 128 platform; the module's delays sleep the presenter once per elapsed millisecond
  inside a section). No upstream line changed (`mach64/UPSTREAM.json` admission note amended).
- Evidence: host (the register mock's bus-master descriptor engine consuming the ring two status reads per
  descriptor behind, executing the buffers' register runs and HOSTDATA, asserting every executed register is in
  the allow-list; real Mesa 7.11.2 mach64 replayed in both modes; the DMA test on the engine and its fallback; a
  stalled engine's bounded release and reset; the hostile runs 0x1c0..SETUP_CNTL refused before the module runs;
  the owner's open/retain/drop/close with the real module; the lock model's parked runs, the poll's hold and the
  mode-change release with the real platform); real Rage Pro/LT Pro/Mobility board (no QEMU model).

#### L.12.5 i810/i815: GTT, asynchronous ring and page flip (contract)

Sources: Linux v6.1.100 `drivers/char/agp/intel-gtt.c` 173-211 (`i810_setup`/`i810_cleanup`: its own 64 KiB table
written to PGETBL_CTL), 213-234 (`i810_insert_dcache_entries`), 322-337 (`i810_write_entry`), 517-547
(`intel_gtt_mappable_entries`: SMRAM_MISCC 32/64 MiB), 602-669 (`intel_gtt_init`), 897-960
(`intel_fake_agp_insert_entries`: the first insert clears the whole aperture with the scratch page when
`clear_fake_agp`); `drivers/gpu/drm/i810/i810_dma.c` 287-320 (`i810_freelist_init`: the buffers' `in_use` words in the
hardware status page), 322-426 (`i810_dma_initialize`: ring and buffers in the AGP aperture, the status page at
HWS_PGA 0x2080), 716-794 (`i810_dma_dispatch_vertex`: `CMD_OP_BATCH_BUFFER` and `CMD_STORE_DWORD_IDX` of
`I810_BUF_FREE`), 796-840 (`i810_dma_dispatch_flip`), 1165-1201 (page flip init/cleanup/ioctl); xf86-video-intel
2.21.15 `src/legacy/i810/i810_dri.c` 395-680 (the DDX's AGP allocations: dcache, back, depth, sysmem bound at 0 holding
front, ring, `I810_DMA_BUF_NR x I810_DMA_BUF_SZ` buffers and textures), 755-830 (buffer and ring maps).
- GTT (prerequisite, as upstream: the i810 DRM gets every buffer it reads from agpgart memory bound by intel-gtt's
  `i81x_gtt_driver`). The agpgart port (`drivers/agp`, fx-agpport) already compiles `intel-gtt.c`; its PCI view hides
  the integrated device (`fx-agpport.md` item 2), so `intel_gmch_probe` never takes it. Two substitutions are needed,
  both outside upstream lines: (S1) `i810_setup` allocates a fresh table and writes it to PGETBL_CTL, which would
  unmap the firmware's VBE framebuffer the desktop scans out (Linux's DDX sets its own mode in agpgart memory; CiukiOS
  has no i810 mode-setting DDX, matrix row "whole Intel DDX absent"): the seam's `alloc_gatt_pages` for an i81x
  requester returns the firmware's live table, so the original write of PGETBL_CTL rewrites the same value; (S2) the
  first insert's `intel_gtt_clear_range(0, mappable)` would also clear the firmware's entries: the range the seam lets
  agpgart own starts after the firmware framebuffer's last entry and ends before the 2D owner's private pages. Every
  insert/remove after that is the original `intel_fake_agp_insert_entries`/`remove_entries` with `i810_write_entry`.
  Whether S1/S2 are acceptable, or the lane must wait for an i810 DDX port that owns the whole aperture, is decision
  R6-1 of the round-6 report.
- Implemented in round 6 (the GTT only): the S1/S2 hunks plus a fourth one, an upstream double free contained
  (`intel_gtt_teardown_scratch_page` clears its pointer: removing the fake AGP bridge runs `intel_gtt_cleanup` from
  `agp_backend_cleanup`, then `intel_gmch_remove` frees the scratch page again), listed in
  `third_party/linux-agpgart/UPSTREAM.json`; the seam (`ciuki_agp_i81x_range`, the requester without an AGP
  capability, no aperture claim, binds outside the range refused); host evidence `agp_test.c` scenarios `i810`,
  `i810-no-range`, `i810-gtt-off` (`docs/validation/fx-agpport.md` amendment). No consumer yet: the i810 3D owner keeps
  its BIOS-backed reservation until the asynchronous ring lands (round 7).
- Asynchronous ring (after the GTT): the LP ring, the hardware status page and `I810_DMA_BUF_NR`-style buffers in
  agpgart memory bound into the owner's GTT range; VERTEX dispatched as upstream does (`CMD_OP_BATCH_BUFFER` of the
  buffer's aperture address, `CMD_STORE_DWORD_IDX` of `I810_BUF_FREE` into its status-page word), the buffer reused when
  its word is free again (`i810_freelist_get`); the L.8.1 retained claim (park, poll, release = ring drained, the 2D
  owner's registers back).
- Page flip (after the async ring): `i810_do_init_pageflip`/`i810_dma_dispatch_flip`/`i810_do_cleanup_pageflip`
  (still behind the port's `CIUKI_DRM_PORT` guard in `i810_dma.c`; moving it needs the port's `LOCK_TEST_WITH_RETURN`
  and a caller, or the unused statics fail the build), on the L.10 lease contract (private planes in the GTT
  range, `CMD_OP_FRONTBUFFER_INFO` of the plane, the console's scanout written back at close) and L.12.1's shown page.
- Evidence: host (the agp fixture with an i81x GMCH model: the firmware table kept, only the owned range cleared,
  inserts/removes with `i810_write_entry`; the ring model consuming batch buffers and writing the status words); real
  i810/i815 board (no QEMU model).

## fx-radeonops Round 2: the classic real GEM/CS branch (2026-12-03)

The lead selected KMS for R100/R200, with DRI1 retained for failed takeover.
Mesa 7.11.2 radeon/r200 Makefiles omit bundled CS_SOURCES when linked with
libdrm_radeon; `radeon_bocs_wrapper.h` selects real GEM constructors under
HAVE_LIBDRM_RADEON. The build now follows that branch with all six unchanged
libdrm 2.4.110 radeon units (`radeon/meson.build`). Legacy managers remain
compiled, and their existing rendering tests pass with the shared dispatch.
The GEM ioctl/map transport uses copied kernel requests, authentic GEM names
and real map/unmap errors; a refused unmap retains its callback and extent
for retry. No DRI1 heap offset is treated as a GEM handle.

The process screen/context adapter still constructs a DRI1 screen. Native
InitScreen2, DRI2 attachment acquisition/invalidation, renderer selection
and connected classic WGL/fullscreen/window present remain unimplemented;
the kernel host selector still keeps these chips on the legacy route.
The new GEM protocol fixture does not render or qualify those paths.

Primary inputs: [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
[libdrm 2.4.110](https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz),
[DRM primary/master](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[Linux 6.1 KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html).
Exact source branches were read from the retained hash-pinned trees.

The PE-only libdrm binding in `gem_platform.h` uses a private 64-bit off_t
spelling after Wine's CRT declarations, as the existing Gallium PE module
does. CRT _off_t/stat layouts and public SDK types remain unchanged.
libdrm's large-file static assertion is retained; the copied kernel MAP
request already carries a 64-bit offset.

### Round 2 continuation: classic KMS loader and presentation

The production loader uses the pinned drivers' InitScreen2, CreateContext,
CreateBuffer and MakeCurrent, with DRI2 buffer callbacks. Client-private
GEM colour/depth attachments keep application state and the last frame
independent of a server invalidation. Presentation imports the actual DDX
back name, uses the driver's original r100/r200 blit vtable to copy the
selected colour attachment, flushes, then sends the existing PRESENT
request. ESTALE requests BUFFERS once and retries that same frame against
the replacement back. Front-buffer flush and double-buffer swap use the
same path; window clipping remains the kernel DDX's PRESENT_WINDOW work.

Private renderer identity 23 selects this adapter inside the existing
classic Mesa/WGL library; identity 7 retains DRI1 fallback and identity 11
retains R300 Gallium. No public SDK or ioctl record changes. A refused BO
UNMAP retains its original callback and device owner; device close must
drain these records before releasing that owner. The release API remains
retryable and a refusal retains the device.

The source oracles are the retained Mesa 7.11.2 radeon_screen.c,
radeon_common_context.c and radeon_blit.c/r200_blit.c, plus libdrm
2.4.110 radeon_bo_gem.c/radeon_cs_gem.c. Online checks of the
[Mesa archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
[Mesa source browser](https://cgit.freedesktop.org/mesa/mesa/tree/src/glx/dri2_glx.c?h=mesa-7.11.2),
ATI and libdrm archives were refused; the retained pins control exact
branches. [DRM primary/master](https://docs.kernel.org/6.1/gpu/drm-uapi.html)
and [KMS objects](https://docs.kernel.org/6.1/gpu/drm-kms.html) were readable.
No renderer or register algorithm is replaced by this loader glue.

The continuation's four generated-view corrections are listed in
`third_party/mesa-7.11.2/RADEON-PATCHES.md` and `CORE-PATCHES.md`:
null-SAREA member formation, absent single-buffer/depth renderbuffers,
and standard offsetof for SWvertex. The pinned source bytes stay intact.
No sanitizer exemption is added. Attachments carry ATI's pre-R600 tiling
metadata and pitch/height/base alignments; copy-swap also updates the
private GL front before copying it into the server back.

The private close boundary retains refused UNMAP callback owners and their
kernel clients in a retry list, drained by later device open/close calls.
The scripted WGL fixture injects that refusal after context destruction
and verifies a later metadata query drains it without new GPU work. Its
native LP64 wire wrapper is explicitly supplemental. `--i386` compiles the
same loader/WGL units with the production CONTROL_REF pointer conversion;
`--compile-only` permits building/auditing it in a sandbox without running
H1. Host i386 builds use glibc's `_FILE_OFFSET_BITS=64`, as libdrm's
large-file assertion requires; installed SDK and PE type layouts do not
change. Native capability-context creation still refuses read-only layouts;
a hardware-free classic capability adapter remains required.

The connected fixture loads a hidden classic-library boundary into the
actual Linux/ATI host model. It validates real context creation, GEM tiling,
CS verification/CP execution and DDX PRESENT on six older boards. This
model does not decode their classic raster commands; no classic pixel,
kept-context reset or hardware result is inferred. Those are admission
gaps, along with the later numbered obligations in the implementation
report. The generated hardware-support descriptor records this protocol evidence;
its existing partial tiers and ID set remain unchanged.

The continuation's mapping audit also found Gallium's shared transport
cleared its saved UNMAP callback before the kernel accepted the release.
It now clears the record only on success. Its private cg_drm_retire refuses
an owner with an active screen descriptor, then drains saved mappings by
exact address/extent/callback after descriptor close. The shared BO-family
wire descriptors use the same private cm_device retirement callback as
classic Radeon. This covers Radeon r300 without creating another resource
manager; the existing shared NV30/SVGA/i915 descriptors inherit the same
lifetime rule. The native fixture checks refusal, retry, descriptor-slot
reuse and isolation between owners. Source rationale: [mmap/munmap lifetime
and return values](https://www.kernel.org/doc/man-pages/online/pages/man2/munmap.2.html)
and libdrm 2.4.110's direct munmap binding. No upstream bytes change.

An additional identity cross-check found native pre-R300 nomination omits
RV280 5965 (present in both pinned Linux and Mesa R200 tables). RN50 515e
and 5969 also lack native nomination; pinned Mesa radeon_screen.c:585–592
explicitly refuses their context screen flags. That upstream 3D refusal
must stay intact; their 2D nomination/coverage is a separate question.
No ID or support tier is added by this continuation.

## fx-radeonops Round 2 continuation: classic capability contexts

Research decision (2026-12-03): a QUERY layout already carries the PCI
identity. Mesa 7.11.2 `radeon_screen.c:1598-1854` needs only that identity
for pre-R300 InitScreen2. libdrm 2.4.110's GEM BO/CS constructors allocate
process bookkeeping; `rcommonInitCmdBuf` accepts refusal of GEM_INFO.
Consequently the capability loader can use the original screen/context
constructors, answer only the copied identity locally, and refuse every
storage or command operation. CreateBuffer supplies an empty framebuffer
for Mesa queries/flush/finish, without DRI2 attachment acquisition or a GEM
object. Its zero-sized renderbuffers are never presentation targets.
Capability and rendering screens must not alias, even with the same owner.

References: [DRM primary/client authentication](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
[libdrm 2.4.110](https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz).
The Linux documentation was read online; archive/source browser access was
refused, so the exact constructors were checked in the retained pinned
trees. This is query-only platform glue, not a successful GEM placeholder.

The next connected test uses a host-only R100/R200 functional pipeline,
`tests/host/radeon_kms_classic_model.[ch]`. Packet parsing and vertex formats
follow pinned Linux `r100_packet3_check`/`r100_get_vtx_size` and the original
Mesa register headers. It models fixed unlit colour, matrix/viewport,
triangles and the nearest textured rectangles used by the original blit
vtable. Its expected scanout samples are independently specified by the
fixture. It deliberately represents tiled surfaces in canonical linear
storage; this validates draw/blit/dataflow, not the physical macrotiling
address swizzle or hardware precision. Unsupported packet/vertex/storage
requests record an error. This test abstraction does not change or disable
any production feature, and cannot alone close classic raster admission.
The copied command-stream trace used during investigation is temporary.

The connected native bridge now keeps one original classic context for
three frames: before a forced hang, after the original module's reset at
the same display publication, and after firmware freeze/thaw with the same
server/epoch. Its supplemental display facade performs the existing
framebuffer-generation carry on resume. It retains the render reservation
through the cycle: dropping that reservation legitimately releases the
server back. No reset or suspend success is synthesized by the fixture.

The host classic module also links production WGL and GDI service units
with a test-only DC/lease facade (`radeon_kms_wgl_module.c`). Actual classic
GEM/CS and the authenticated provider serve fullscreen and window swaps.
The window PRESENT record retains the handle until PRESENT_WINDOW copies
two disjoint visible boxes; a gap and the outside retain their previous
pixels. Only the LP64 CONTROL_REF pointer conversion and display/DC service
are substituted. This is supplemental connected evidence, not the i386 H1
process-mapping gate or a physical-board result. No CPU presentation
fallback is accepted. Raw nm audits the classic archive, TinyGL and every
WGL/GDI fixture object before symbol hiding. TinyGL already owns the common
software renderer, so this composition links no second renderer.c copy.
The installed module and public SDK ABI are unchanged by this host fixture.

Exact test files are `test_mesa_radeon_gem.py`,
`test_mesa_radeon_kms_wgl.py` and `test_radeon_kms.py --skip-h1 --gallium-ddx`.
The independent model unit covers interpolated triangle pixels, packed
RGBA/BGRA order, RV100's SE viewport after software TNL, nearest rectangle
copy bytes, malformed arrays and an unsupported packet. Kernel checker
semantics are still the pinned Linux 6.1.100 code. The connected model
covers six discrete classic boards at 32 bpp; scripted loader/WGL tiers
cover additional visuals. Classic physical tiling/precision, drawable
resize with a retained context and integrated-chip admission remain open.
The current report records exact verification results and lead reruns.

## fx-radeonops continuation: raw tiled storage and retained drawable resize

Recorded 2026-12-03. This supersedes only the canonical-surface and missing
resize statements of the preceding continuation; whole-family admission is
still incomplete. The ownership decision remains KMS for R100 through R4xx.

Primary inputs are the pinned [Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
`radeon/radeon_span.c:71-119,450-529` and
`radeon/radeon_common_context.c:513-784`, [libdrm 2.4.110](https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz)
`radeon_bo_gem.c`, ATI 6.14.6's retained DRI2 buffers and
[Linux KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html). Online archive and
source-browser access was refused; the retained hash-pinned source controls
the exact algorithms. The Resource Kit display overview was consulted for
the existing initialization fallback policy, without copying private media.

The host compilation helper `tests/host/radeon_classic_surface.py` selects
four complete, unchanged Mesa span address definitions, verifies their source
hash and preserves their original notice: `radeon_ptr_4byte`,
`radeon_ptr_2byte_8x2`, `r200_depth_2byte`, `r200_depth_4byte`. Native host
records replace only the consumed GL/BO types. This is a test-only source
view, with one public wrapper; it is never linked into the installed driver.
Colour writes and texture reads in the classic CP model now honor raw
macro/micro tiling flags. Golden address fixtures cover bank XORs and
macro rows; a complete 32-bit surface proves bijection, and independent raw
texture rows prove tiled sampling. Shared triangle edges are half open,
so the rectangle's diagonal is written once. Interpolation remains floating
point: this is not complete silicon precision or depth/shader evidence.
The connected tests exercise 32-bit colour on the six discrete classic
boards, including reset, firmware handback and fullscreen/window WGL.

Production `kms.c` now owns dimensions and attachments per drawable, while
sharing the original screen/BO manager. Private `cm_resize` is an optional
GL-module operation, with EOPNOTSUPP for a module lacking that operation;
no installed SDK or kernel wire record changes. WGL invokes it before
following a resized drawable's existing lease. Staged GEM attachments and
BUFFERS query refusals preserve the preceding drawable. Successful staging
increments the DRI2 stamp and calls original `radeon_prepare_render` /
`radeon_update_renderbuffers` / `driUpdateFramebufferSize`, retaining the GL
context, viewport and shared objects. A refused upstream import retains the
replacement storage, refuses rendering and retries invalidation on the next
resize; it never reports successful replacement of a missing attachment.

Scripted loader tests cover single/double-buffer visuals, depth/no-depth,
growth/shrink, allocation/query/import refusal and retry. WGL retains its
same context across growth/shrink. The connected classic fixture resizes
one window drawable 320x240 -> 130x70 -> 402x302 -> 320x240 and checks the
actual ATI scanout after every draw/present, plus unchanged outside pixels.
The LP64 native display/DC/wire facade remains supplemental. Official H1,
i386 execution and LeakSanitizer remain outside-sandbox lead reruns.

The next device-coverage admission row is RS100/RS200/RS300 IGP ownership: Linux's
`r100_vram_init_sizes`/`r100_mc_init` obtains stolen memory size/base from
NB_TOM, unlike the discrete BAR-only fixture. The existing identity filter
still refuses IGPs. No stolen-memory/cache, host-bridge or IGP lifecycle
qualification follows from the new discrete tests. The remaining ordered
rows, exact commands and limitations are in the continuation report.

## fx-radeonops continuation: 16-bit span address audit

Recorded 2026-12-03. Before extending the classic raster fixture, the pinned
Mesa 7.11.2 `radeon_span.c:490-529` was checked for 16-bit address uniqueness.
Its macro+micro branch drops X bit 2 and its macro-only branch overlaps X
bits 3 and 4: both end with a four-byte low-X step copied from the 32-bit
function. For example, macro+micro maps x=0 and x=4 to the same byte; the
macro-only branch maps x=8 and x=16 to byte 32. Neither is an admissible
two-byte pixel layout. The micro-only and linear branches already use a
two-byte step. The 8x2 microtile contains 16 pixels in 32 bytes, so its low
three X bits occupy byte bits 1-3; the macro-only branch's low four X bits
occupy byte bits 1-4, below its existing X-bit-4 term at byte bit 5.

The full byte-uniqueness audit also found that `r200_depth_2byte` counts
128-byte-wide tiles using a 256-byte pitch divisor: x=64,y=0 aliases
x=0,y=16 at pitch 256. Its low address bits describe 64x16 two-byte pixels,
or 2048 bytes per tile. The tile-row count and bank parity must therefore
both use pitch/128, as the 32-bit depth function already does for its
32x16 four-byte tiles. The audit covers multiple pitches and full tile rows.

Listed generated-view patch `0004-16bit-span-address.patch` corrects those
two low-X terms and the two depth pitch divisors in both complete classic
span units, without replacing their remaining address, span, format or
depth algorithms. Vendored bytes
and hashes remain unchanged. The recipe preserves the R100/R200 source
directory in generated paths so the R200 unit retains its namespace and
depth implementation. Independent golden offsets, whole-surface byte
uniqueness and actual Mesa RGB565/depth readback are the required host
checks; these do not establish silicon raster precision or full state
coverage, which remains a separate admission obligation.

Primary inputs researched online: [Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
[AMD R5xx acceleration specification](https://xorg.freedesktop.org/docs/AMD/old/R5xx_Acceleration_v1.5.pdf),
and [Linux KMS framebuffer metadata](https://docs.kernel.org/6.1/gpu/drm-kms.html).
The archive/source-browser and AMD PDF endpoints were inaccessible. The exact
retained Mesa source, its stated 8x2 tile geometry and pixel byte counts
support this source correction; no new ASIC register rule is inferred from
unreadable manuals. The report records verification and remaining gaps.

## fx-radeonops continuation: classic integer fragment tests

The next host evidence step exercises the complete existing Mesa 7.11.2
radeon/r200 GEM/CS producer with depth, alpha and blending enabled, including
RGB565. The connected CP model decodes the retained register vocabulary in
`radeon/server/radeon_reg.h` and `r200/r200_reg.h`: RB3D_CNTL, ZSTENCILCNTL,
STENCILREFMASK, PP_MISC, PLANEMASK, ROPCNTL, BLENDCNTL and the separate R200
ABLENDCNTL/CBLENDCNTL. Viewport Z must be transformed along with XY before
normalized depth conversion. Raw depth uses the same complete pinned span
address functions as the prior byte-layout checks.

Primary sources researched are the [Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
the [OpenGL 1.3 specification](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf)
(per-fragment alpha, stencil, depth and blending operations),
[Linux 6.1 KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html) and
[Linux r100.c](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/radeon/r100.c).
The exact stable 6.1.100 table/checker and Mesa emission code are read from
the retained hash-pinned sources; online v6.1 is a cross-check, not a
replacement pin. Archive and AMD manual endpoints remain inaccessible.

The independent packet tests use fixed expected packed colours, all integer
depth/alpha compares, stencil fail/depth-fail/pass operations and write masks,
blend arithmetic and masked logic. Connected tests must read actual original
Mesa spans and the final programmed scanout through ATI CopyRegion. The
16-bit scanout fixture must decode the programmed CRTC pixel width rather
than assume four bytes per pixel. Those model/scanout changes are host-only;
the separately listed R100 fallback correction below changes the installed
classic driver's selection of its existing raster path.
Deterministic host blend rounding and floating interpolation do not qualify
undocumented silicon raster precision, dithering, multisampling, full texture
combiners or all fixed-function states. Those remain explicit admission gaps.

The connected S8 boundary tests exposed a retained R100 erratum rather than
a new register encoding: `radeon_screen.c:612-619` sets
RADEON_CHIPSET_BROKEN_STENCIL on original R100, and
`radeon_state.c:1259-1286` documents that DEC and INC_WRAP decrement with
wrap, while DEC_WRAP inverts. Its workaround maps GL_DECR_WRAP to DEC
correctly, but maps GL_INCR_WRAP to saturating INC; GL_DECR remains wrapping.
Thus GL_INCR_WRAP at 255 and GL_DECR at zero violate the OpenGL 1.3 integer
stencil operations. The exact source is the retained 7.11.2 release; the
same original source comment is available in the
[upstream-source mirror](https://sources.debian.org/src/mesa/7.7.1-6/src/mesa/drivers/dri/radeon/radeon_state.c/)
(7.7.1 corroboration only, not a new pin).

Listed generated-view correction `0005-r100-stencil-fallback.patch` uses
the driver's existing RADEON_FALLBACK_STENCIL transition and complete Mesa
swrast/span path when stencil is enabled on that flagged ASIC and any
front/core-back/EXT-back state requests GL_DECR or GL_INCR_WRAP. It recomputes
that condition on both
stencil-operation and enable changes, including framebuffer updates, so a
previous refusal/fallback cannot remain latched after a valid GPU state
returns. No client feature is removed and no stencil algorithm is rewritten.
All other chips retain their original selection. Raw model tests encode
the documented ASIC opcode aliases separately; connected GL tests must
still require the correct GL result, including both endpoint values and
partial write masks. This correction is required before counting the S8
boundary checks as successful client behavior.


## fx-radeonops continuation: fixed-grid and quantization boundary fixtures

Recorded 2026-12-03. Pinned Mesa 7.11.2 `radeon/server/radeon_reg.h:1695-1740`
and `r200/r200_reg.h:219-265` define the same setup precision, rounding,
pixel-center, face and shade fields. Both original state initializers
select truncation to eighth-pixel positions and the OpenGL pixel center.
The host CP reference now snaps coordinates to the selected grid and
uses signed integer edge determinants for coverage, retaining floating
barycentric interpolation only after coverage. It consumes face culling,
last-vertex flat colour and inclusive top-left/bottom-right scissor state.
The R100 disabled-scissor path ignores stale rectangle registers, as its
original `radeonEmitScissor` only clears PP_CNTL.SCISSOR_ENABLE.

Raw literal packets cover all four precision and four rounding selectors,
half-grid ties, both windings, independently enumerated full 8x8 coverage
masks across an eighth-pixel boundary, cull sides, flat colour, scissor
endpoints and the binary32 neighbours of the Z16/Z24 half-depth tie.
Nearest-even reference conversion is explicit and does not inherit the
host floating-point rounding environment. These rounding tie rules are
host reference choices where the register names do not specify silicon
behaviour; they are not a silicon-accuracy claim.

The connected seven-board/four-visual fixture additionally uses the
original Mesa GL entry points for 26 colour quantization boundary values,
33 depth samples over ordinary/fractional/reversed depth ranges, scissor
isolation with an unchanged neighbour, front/back culling and flat shading.
Tiny triangles and a one-pixel scissor bound their work without changing
any production renderer or feature. CPU span depth readback tolerates half
a depth integer step plus 2^-22 for the original binary32 viewport/readback
arithmetic; raw integer half-depth cases separately require exact words.
Existing GEM/CS, GPU state counters and actual ATI PRESENT remain gates.

Primary sources researched online:
[OpenGL 1.3](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf)
(sections 2.10.1, 2.13.7, 3.5.1 and 4.1),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
[AMD R3xx register reference](https://www.x.org/docs/AMD/old/R3xx_3D_Registers.pdf),
[AMD acceleration specification](https://www.x.org/docs/AMD/old/R5xx_Acceleration_v1.5.pdf).
OpenGL was readable; the archive/manual endpoints refused access. Exact
R100/R200 fields and emitted states were checked in the retained source;
R3xx documentation cannot establish pre-R300 silicon rounding. Full
texture/combiners/filtering/mipmap, lighting/fog, clipping, other primitive,
dither/multisample and hardware interpolation/precision coverage remains
an admission obligation. No production feature or support tier changes.


The one-pixel CPU depth readback additionally exposed the reference's
incorrect linear R100 depth addressing. Its original attachments carry
macro+micro flags (`kms.c:110-125`), and the complete original
`radeon_span.c:773-814` uses those tiled helpers for depth too; the emitted
R100 DEPTHPITCH contains only the pitch (`radeon_state_init.c:456-480`).
The host surface selector now supplies that implicit depth tiling while
retaining R200's separate always-tiled depth functions. Raw integer depth
fixtures use valid 256-byte tiled pitches. A large uniformly drawn region
had hidden this address mismatch; a scissored single-pixel GL depth read
must now observe the exact addressed sample. No production span, loader,
shader or DRM source is changed by this reference correction.


The expanded RV100 state transitions exposed an original SW TCL command
prediction undercount. `radeon_state_init.c:398-416,499-513` counts the
first ctx batch but omits its separate four-word screen-scissor batch.
`radeon_context.c:164-171` forces ZBS dirty on every EmitState; SW TCL
flush (`radeon_swtcl.c:304-328`) and VbufPrim (`radeon_ioctl.c:127-140`)
each emit it. Listed generated-view `0006-r100-state-size.patch` counts
the scissor batch, preserves the first batch's exact reservation, invokes
the existing pre-emit hook before prediction and includes the repeated
ZBS atom's actual checker size in reservation and prediction. It retains
WARN_ONCE and every original emitter. The connected gate must reject a
command-size-underprediction warning, including successful pixel draws.
Complete-source native/PE compilation and raw nm remain gates; neither
this correction nor the precision fixtures close the later admission rows.

## fx-radeonops continuation: homogeneous clipping and primitive precision

Recorded 2026-12-03 after `date -Is`. The next precision fixtures follow
[OpenGL 1.3](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf),
sections 2.6.1, 2.11 and 3.5.1: clip homogeneous triangles before division,
retain the original flat provoking colour through clipping and alternate
triangle-strip winding. Depth remains linear in window coordinates. These
are host reference/producer checks, not undocumented silicon tie rules.
The retained Mesa 7.11.2 `radeon_swtcl.c:259-296` and
`r200_swtcl.c:242-277` distinguish clip W from reciprocal W and projected
coordinates; their original complete TCL and swrast paths remain selected
by the production driver. Pinned register headers define the primitive and
coordinate-format selectors. Online release/manual endpoints were attempted
but inaccessible; their local hash-pinned bytes remain authoritative.

The host model must reject nonfinite input before conversion, clip all six
canonical planes before projecting a TCL triangle, and retain smooth
varyings at generated vertices. Independent literal packets and connected
GL calls must exercise outside/crossing/on-plane geometry, negative/zero W,
strip parity, fans, degenerate primitives and exact depth/interpolation
samples. No production feature, ABI, PCI admission or memory limit changes.
Full texture/filter/combiner, lighting/fog, dither/multisample and silicon
intermediate precision remain explicit obligations until separately tested.

The general Mesa `glVertex4f` producer uses R100 format `0x800443c9`,
including an inactive normal, secondary colour, ST0/Q0 and ST1/Q1. The
model now consumes those fields in original `radeon_maos_vbtmp.h` order;
R200 colour/component counts follow `r200_get_vtx_size_0` and its register
header. Independent complete-record packets and truncated/nonfinite input,
matrix and viewport cases must pass before connected results count.
Lighting and secondary colour/fog are still explicit model refusals.

The original R100 `radeonUpdateWindow` adds SUBPIXEL_X/Y=0.125
(`radeon_state.c:1392-1422`); R200's `r200UpdateWindow` does not. In this
model's half-pixel sample convention the clipped ramp's literal weights
are therefore 35/128 and 37/128 on the three R100-class fixtures, versus
9/32 and 9/32 on the four R200-class fixtures. The connected test checks
those emitted-state results in RGB8888 and RGB565, without widening a
tolerance or treating this as physical subpixel calibration. Real ASIC
sample locations and intermediate precision still require a distinct
oracle. Fragment-state loops scissor draws and clears to the sampled
interior pixel after one full black clear; final ATI PRESENT still draws
and verifies the complete frame. This bounds host work without changing
the installed renderer, its features or the checked states.

The full normal matrix then exposed an additional shared Mesa 7.11.2
fallback defect: `s_span.c:767` advances an uninitialized legacy colour
index derivative even for an RGBA span. The whole `clip_span` class also
advances inactive fixed colour/texture fields, shifts overlapping arrays
with memcpy, and treats SPAN_* flags as fragment-attribute bits before
the later interpolators apply leftClip again. The original producers and
consumers (`s_tritemp.h`, `s_triangle.c`, `s_span.c:166-202,374-400,454-569`)
define which fields are valid: fixed RGBA/Z under their masks, float
attributes under active-attribute records, integer texture coordinates
consumed by the triangle sampler before RGBA-span dispatch. No producer
initializes or consumes the obsolete index derivative.

Listed shared-core patch `0003-swrast-clip-defined-interpolants.patch`
must advance only valid fixed interpolants with a wide intermediate,
leave float starts for the existing leftClip-aware interpolators, apply
the same offset to reciprocal W there, and use memmove for array shifts.
It removes no rendering path or feature. Independent fixtures must cover
inactive poisoned fields, exact fixed colour/depth progression, float
varying/reciprocal-W progression once, overlapping precomputed arrays,
and clip rejection/edges. Compile the complete core unit once per library,
retain vendored hashes, list the patch in CORE-PATCHES/UPSTREAM, and keep
ASan/UBSan and symbol audits. Primary research: the
[Mesa release index](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
was readable; source browser endpoints were inaccessible. The exact
retained release supplies every inspected producer and consumer.

**Review Low 4 (recorded 2026-12-19): why patch 0003 advances the fixed
colour only when `span->array->ChanType != GL_FLOAT`.** The fixed
`red`/`green`/`blue`/`alpha` fields are the colour source only for the
integer channel types. In the retained `s_span.c`,
`interpolate_int_colors` reads them for `GL_UNSIGNED_BYTE` and
`GL_UNSIGNED_SHORT` (lines 213-296), but its `GL_FLOAT` case (lines
298-299) calls `interpolate_active_attribs(ctx, span, FRAG_BIT_COL0)`.
That reads `attrStart`/`attrStepX[FRAG_ATTRIB_COL0]` and adds
`span->leftClip` itself (lines 184-187, as patched: the reciprocal W gets the same offset at line 179). The `CHAN_BITS == 32` blocks
(`mtypes.h:63` `CHAN_TYPE GL_FLOAT`; `s_span.c` 1015-1021 and 1174-1178)
do the same. A float-colour span therefore never reads the fixed fields
after `clip_span`, and its producer need not initialise them. The patch's
`floating` fixture (`tests/host/mesa_span_clip_test.c`) models exactly
that span: only float interpolants set, and the starts must come out
unchanged. Advancing the fixed fields there would read indeterminate
values, the defect class the patch removes, for a field nobody consumes.
With `ChanType == GL_FLOAT` the colour is advanced once, by the float
interpolator. On the CiukiOS builds (`CHAN_BITS 8`, `config.h:335`) a
`GL_FLOAT` span array comes only from `s_drawpix.c` 136/166/525 and
`s_copypix.c` 187, and those carry array colours: the
`!(arrayMask & SPAN_RGBA)` test already excludes them. The guard keeps
the clip rule equal to the consumer rule for every channel type the
release supports. It removes no path.
### fx-radeonops continuation: texture sampling and combiner reference

Recorded after `date -Is` returned `2026-12-03T18:29:13+01:00`.
The next host precision gate consumes the emitted R100/R200 sampler and
combiner registers instead of treating TEX0 as an unconditional colour copy.
Primary inputs are [OpenGL 1.3](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf)
sections 3.8.7, 3.8.8 and 3.8.12, the retained complete
[Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
`radeon/server/radeon_reg.h:1216-1508`, `r200/r200_reg.h:827-1435`,
`radeon_texstate.c:263-550` and `r200_texstate.c:304-724,980-1050`.
The specification and release index are readable online; the ATI archive,
Linux stable browser and AMD R3xx/R5xx manual endpoints refused access.
The retained pinned sources control exact register layouts. No R3xx manual
is used to infer undocumented R100/R200 arithmetic.

The host reference retains each unit's STRQ through homogeneous clipping,
uses reciprocal-W interpolation and the selected projective divisor, and
checks nearest/linear single-level 2D filtering, wrap/border addressing,
format conversion and the original fixed-function combiner instructions.
Independent literal packets and connected original GL calls must agree on
explicit expected samples. Unsupported mip, anisotropic, cube/volume,
texture-generation/matrix and shader paths remain named refusals until
their reference coverage exists; no production driver feature is disabled.
Double precision in this functional oracle does not establish ASIC
intermediate precision, sample locations or tie behavior. Admission and the
later ordered obligations remain open until all their gates are met.

### fx-radeonops resume: R100 GEM texture environment constant

The connected GL_BLEND texture fixture returned only primary*(1-texture),
omitting environment*texture. Exact Mesa 7.11.2 `radeon_tex.c:257-279`
updates `TEX_PP_TFACTOR`, and the DRI1 emitter writes it, but
`radeon_state_init.c:614-667`'s GEM emitter writes just TXCBLEND/TXABLEND
and omits the adjacent TFACTOR. Its zero register explains the independently
predicted missing term. This is a production emitter defect, not permission
to change the expected GL value or synthesize the constant in the host model.

Listed generated-view `0007-r100-gem-texture-factor.patch` emits that existing
third atom word in the same contiguous packet, extending its length and exact
reservation by one. All three kernel-mm texture checkers gain the same word;
the DRI1 emitter and R200's separate TFACTOR atom remain unchanged. The recipe
applies this after the existing state-size correction to the whole original
unit. Required tests include original GL environment/GL_COMBINE constants on
all three units, transitions/reload, 16/32-bit output, command-size warnings,
raw nm and complete native/PE compilation. No new register recipe or ABI.
Primary sources: [OpenGL 1.3 texture environments](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf)
and the retained [Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/).

R200's subsequent connected run exposes a distinct reference-model error.
Original `r200_texstate.c:1226-1402` sets TEXGEN_TEXMAT_ENABLE even for
`case 0`, ordinary coordinate passthrough. `r200_state_init.c:1523-1538`
initializes CTL_2's four component selectors and CTL_3's original-coordinate
routes, alongside CTL_1's generated-input routes. An enabled block with all
four passthrough components and the original unit route is supported by the
single-level host reference; the enable bit alone is no refusal criterion.
Literal TCL packets distinguish enabled and disabled passthrough from
generated components, an active matrix and unsupported original-coordinate
routing. No production R200 source or capability is changed by this model
correction; general texgen/matrix reference coverage remains open.
