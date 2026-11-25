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
as upstream does on SuperSavage. Its Linux verifier and fake-DMA buffering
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
  `IRQ_CHAIN_STUCK_PASSES`), which masks and quarantines the line instead.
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
| SW interrupt waits | `radeon_irq_emit` 287, `radeon_irq_wait` 315, `radeon_wait_irq` 241 (`DRM_WAIT_ON` on `swi_queue`) | P/S | P on the verifier, synchronous (every accepted submission completed before control returns, so the age is reached); the transport's `swi_queue` is now a core queue woken by the real SW interrupt; becomes the wait of async submission (M below) |
| Async CP | CP running between ioctls (`radeon_cp_start/stop/reset/resume`, `radeon_do_cp_idle` only on demand), ring aging | M | today CP start/idle/stop per submission (the 2D owner needs `CP_CSQ_CNTL` 0); needs a shared-ring design with the 2D owner (as Savage's retained ring), then IRQ-driven completion; host + real board |
| DMA buffers | `radeon_cp_buffers`/`get_buffers` 2035/2009, `radeon_freelist_get/reset` 1919/1959, VERTEX/INDICES/INDIRECT/VERTEX2, cmdbuf `DMA_DISCARD` | N (client) / P (internal) | no Mesa 7.11.2 r100/r200 caller (`drmDMA` absent; vertex buffers are GART objects through `RADEON_ALLOC`); the one buffer serves `radeon_cp_dispatch_texture`; INDIRECT is `DRM_MASTER` (X server) |
| Page flip | `radeon_cp_flip` 2212, `radeon_do_init_pageflip` 2183, `radeon_cp_dispatch_flip` 1451, `master_destroy` flip-back 2159 | M | needs a lease contract where the client's back buffer is the CRTC's scanout (CRTC_OFFSET in the ring) and the revoke restores the console offset before the heap returns; PRESENT (upstream swap blit into the lease) is today's path |
| Surfaces | `radeon_surface_alloc/free` 2133/2144 | N (client) | no Mesa 7.11.2 caller; the PCI-GART surface is the module's own |
| X-server ioctls | CP_INIT/START/STOP/RESET/RESUME, RESET, FULLSCREEN, INIT_HEAP, SETPARAM other than FB_LOCATION | N | owner-run (`transport.c`) or refused; `DRM_MASTER` and `DRM_ROOT_ONLY` |
| Power | `radeon_suspend/resume` (radeon_drv.c), `radeon_do_resume_cp` 1617 | M | owner decision: CiukiOS closes DRM clients before suspend; resume re-qualifies; real board |

**Rage 128** — Linux v6.1.100 `drivers/gpu/drm/r128` (`third_party/linux-dri1-drm/r128`, platform guards listed in
its `PATCHES.md`; verifier `rage128/mesa_drm.c`, CCE transport `mesa_cce.c`).

| Area | Upstream (r128_*.c) | Class | CiukiOS / evidence needed |
| --- | --- | --- | --- |
| Lifecycle, CCE | `r128_do_init_cce` 363, `r128_do_cleanup_cce` 615, `r128_cce_load_microcode` 153, start/stop/reset/idle 248/276/265/222, `r128_do_engine_reset` 287 | P | `mesa_cce.c`; host; real board |
| PCI GART | `ati_pcigart.c` init/cleanup | P | forced `is_pci` (ATI manual 2.6.6 PCI forcing); real AGP board |
| AGP | `r128_cce.c` 335-339, 517-526, 532-546, 556-560, 579-598, 628-639 | S/M | as Radeon |
| Verifier, dispatch | `r128_cce_vertex/indices/blit/clear/swap/stipple`, `r128_emit_state` 231, dispatchers 361-1206 | P | host |
| Interrupt, vblank | `r128_irq.c` all: `r128_driver_irq_preinstall/postinstall/uninstall`, `r128_driver_irq_handler`, `r128_enable_vblank`, `r128_disable_vblank` (upstream FIXME: leaves the interrupt on), `r128_get_vblank_counter` (software `vbl_received`, one CRTC) | **C (r1)** kernel | compiled into the CCE transport (include guard only), installed by `rage128/mesa_platform.c irq_install`; host (`mesa_r128_cce_test.c irq_path`, `mesa_r128_platform_test.c`); QEMU ati-vga rage128p device evidence including vblank waits (L.4); real board |
| GETPARAM IRQ_NR | `r128_getparam` (r128_state.c, guarded off) | M (r2) | the SDK answers 0 locally (`sdk/mesa/drivers/r128/r128.c` 66-71), so Mesa keeps `VBLANK_FLAG_NO_IRQ`: route GETPARAM to the kernel verifier running the original `r128_getparam` with the installed line (wire reply field) |
| DMA buffers | `r128_cce_buffers/get_buffers`, `r128_freelist_get` 836, `r128_freelist_reset` 874, `r128_wait_ring` 890 | S/M | S: one 16 KiB buffer copied per control (SDK `drmDMA`), synchronous; M: buffer aging for async submission |
| Page flip | `r128_cce_flip` 1274, `r128_do_init/cleanup_pageflip` 1234/1253, `r128_cce_dispatch_flip` 533 | M | as Radeon |
| PRESENT | — | **M** | `rage128/mesa_platform.c present` builds a BITBLT_MULTI packet by hand: replace with the original `r128_cce_dispatch_swap` (back = private front, front = leased scanout), as `radeon_mesa_present` does |
| Depth spans | `r128_cce_depth` 1462 | S | the span dispatchers run through `r128_mesa_transfer` |

**Matrox G200/G400/G450/G550** — Linux v6.1.100 `drivers/gpu/drm/mga` (verifier `matrox/mesa_drm.c`).

| Area | Upstream (mga_*.c) | Class | CiukiOS / evidence needed |
| --- | --- | --- | --- |
| Interrupt, vblank, fences | `mga_irq.c` all (36-169): `mga_driver_irq_preinstall/postinstall/uninstall`, `mga_driver_irq_handler` (VLINE + SOFTRAP), `mga_enable/disable_vblank`, `mga_get_vblank_counter`, `mga_driver_fence_wait`; `mga_set_fence` SOFTRAP emission (mga_state.c 1037-1064); `mga_wait_fence` 1066-1081 | **C (r2)** | compiled unmodified on the shared core through the owner's device instance (L.6); fences device-global as Linux; the irq-free path services soft traps by the owner's poll (polled original handler); host (`mesa_mga_irq_test.c`, `mesa_mga_owner_test.c`, `mesa_mga_test.c` SOFTRAP count); no QEMU model: real G200/G400 board |
| GETPARAM | `mga_getparam` 1004-1035 (IRQ_NR, CARD_TYPE) | **C (r2)** | compiled; the SDK routes `DRM_MGA_GETPARAM` to it over a pointer-free {param, value} wire (`sdk/mesa/drivers/mga/mga.c`); IRQ_NR is the installed line (S: Linux reports `pdev->irq` even without a handler, where its WAIT_VBLANK refuses anyway) |
| WAIT_VBLANK | `drm_wait_vblank_ioctl` via `mga_enable_vblank` | **C (r2)** | `matrox/mesa_owner.c wait_vblank` -> device instance -> core |
| PCI DMA bootstrap | `mga_do_pci_dma_bootstrap` 631-718 | S | pinned contiguous RAM (`mesa_owner.c` 74-80); no GART in MGA PCI mode |
| AGP | `mga_do_agp_dma_bootstrap` 457-608, AGP branches of bootstrap/cleanup | M | shared agpgart service exists (`include/ciuki/agp.h`); real AGP board |
| Primary DMA | `mga_do_dma_flush` 105 (P bookkeeping), wrap start/end 160-215, `mga_do_dma_reset` 77 | S/M | one 16 KiB stream per request, owner kick and poll (`matrox3d.c` 1295-1300); M: retained primary ring, async |
| WARP | `mga_warp_install_microcode` 49, `mga_warp_init` 136 | P/S | installed per client (`mga_do_init_dma` per client instance), `mga_warp_init` run per submission because the 2D owner restores its registers in between (upstream once): S, the same programming repeated |
| DMA buffers | freelist 247-387, `mga_dma_buffers` 1113 | S | client RAM slots copied per command |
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
pseudo-DMA (`mach64_do_dispatch_pseudo_dma` 1223): S (DDX `DMAMode "mmio"`). Bus-master DMA (`mach64_bm_dma_test`
821, BM branches of `mach64_ring_start/resume`, DMA_ASYNC accounting): M (kick/test registers not allow-listed).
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

### L.5 Round plan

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
