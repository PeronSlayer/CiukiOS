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
- Every mutable request runs on the existing display worker under a verified
  live display lease and frame exclusion. The read-only DRM QUERY exception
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
([window animations, section 15](window-animations.md#15-large-closes-and-minimises-through-the-3d-engine-fx-anim3d-2026-11-22)):
the supervisor desktop holding a presentable display grant of this
framebuffer generation, with `CIUKI_DRM_DESKTOP_TOKEN`
(`core/display_drawable.c display_desktop_drm_live`), as an X server owns
the DRI1 front buffer. Its requests go through
`display_desktop_drm_control`: OPEN takes the screen's size; lease and
window presentations and READ are refused; `CIUKI_DRM_PRESENT_BOXES`
(kind 10) copies the named intact plane into screen boxes of a
`ciuki_present_drawable` record (x = y = 0, the client's size, boxes inside
the screen and pairwise disjoint) through the family's `present_window`, under
the drawable lock, and returns once the copies completed. Family obligations
(Savage, `savage3d_owner.c mesa_open`): no AGP heap for this client, and no
zero-fill of its heap (no READ, and it presents only boxes it drew whole in the
same frame). Shared rules (`drm.c`): QUERY with the desktop token answers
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
