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
