# Changes to the Linux v6.1.100 i810 DRM sources

`SHA256SUMS` pins the original bytes of `drivers/gpu/drm/i810/{i810_dma.c,
i810_drv.c,i810_drv.h}` and `include/uapi/drm/i810_drm.h` from Linux stable
v6.1.100. The same four files are byte-identical in v6.2.16, the last
release that shipped the module: commit
`cab18866feade5ffa0cadc5e632528b2050e8e28` ("drm: Remove the obsolete
driver-i810") removed it for v6.3 (checked 2026-12-19 against
git.kernel.org: the directory answers 200 at v6.1.100 and v6.2, 404 at v6.3).

The files are compiled two ways:

- With `-DCIUKI_DRM_PORT` by the client verifier port of fx-mesai810
  (`src/kernel/drivers/video/i810/mesa_drm.c`): only the state verifier and
  the vertex/clear/swap emitters; the Linux lifecycle is excluded.
- Without it, whole, by the i810 DRM module of fx-intelops round 3 item 3
  (`src/kernel/drivers/video/i810/i810_drm`, contract
  `docs/design/i810-drm-complete.md`): every function of `i810_dma.c` and
  `i810_drv.c`, against the private Linux 6.1 service headers of
  `src/kernel/drivers/video/i810/i810_drm/include`.

Current in-tree lines and the reason for each change:

| File:line | Change | Why |
| --- | --- | --- |
| `i810_dma.c:33`, `:46` | `#ifndef CIUKI_DRM_PORT` around the Linux includes | port build (fx-mesai810); no effect on the whole module |
| `i810_dma.c:55`, `:455` | `#ifndef CIUKI_DRM_PORT` around freelist, buffer mapping, DMA init/cleanup | port build; no effect on the whole module |
| `i810_dma.c:482`, `:513` | `7 << 29` becomes `7u << 29` in the state class masks | the signed shift overflows int (UBSan); same value |
| `i810_dma.c:640` | front clear blit writes `dev_priv->front_offset + start` instead of `start` | the port's private front surface; identical for the DDX, whose `I810InitDma` passes `front_offset = 0` |
| `i810_dma.c:796`, `:1275` | `#ifndef CIUKI_DRM_PORT` around flip, quiescence, reclaim, ioctls, load/lastclose/preclose, the ioctl table | port build; no effect on the whole module |
| `i810_dma.c:828` | one more `OUT_RING(0)` in `i810_dma_dispatch_flip`'s FRONTBUFFER_INFO block | upstream emits 3 dwords there, so after a flip the LP ring tail is not on a QWord; the hardware takes the tail in QWords (`TAIL_ADDR` 0x000FFFF8; the DDX's own `ADVANCE_LP_RING` in legacy/i810/i810_ring.h reports "isn't on a QWord boundary") and stops one dword short, so every later full-ring wait (`I810_FLUSH`, quiescence, close) reports a lockup. The block reserves 12 dwords, so the pad fits. |
| `i810_drv.h:35` | `#ifndef CIUKI_DRM_PORT` around the DRM includes | port build |
| `i810_drv.h:86` | `struct i810_mesa *port` under `CIUKI_DRM_PORT` | port build back-pointer; absent from the whole module |
| `i810_drm.h:5` | `#ifndef CIUKI_DRM_PORT` around `#include "drm.h"`, with the clip rectangle declared otherwise | port build; the whole module includes the drm.h subset of its service headers |

`i810_drv.c` is unchanged.

Defects of the upstream module that the whole-module glue handles without
changing the source (each is in `docs/design/i810-drm-complete.md` section 4):
a second `I810_INIT_DMA_1_4` leaks the first initialization; the cleanup
leaves stale buffer mappings that a later failed init unmaps again;
`I810_VERTEX` dispatches any buffer index, including other files' buffers and
buffers whose content was already consumed; a `used` of 1 to 7 bytes yields a
malformed primitive header; a buffer whose kernel mapping failed is written
through a NULL pointer; the freelist of 1019 buffers ends 4 bytes past the
status page.

## fx-intelops round 4 item 3

No upstream file changed. The legacy DRM core ioctls, the owner glue and the
libdrm provider are CiukiOS sources (`src/kernel/drivers/video/i810/i810_drm/core.c`,
`i810/drm_owner.c`, `i810/drm_provider.c`); see
`docs/design/i810-drm-complete.md` section 8.

## fx-intelops Round 8: private drawable storage and publication

No pristine Linux file or generated upstream emitter changed. Native glue:

- `i810_drm/module.c`, `ci810_drm.h` and the restated legacy core allocate
  offscreen planes through the existing master's AGP allocator/zone list.
  The private `native_file` tag retains the master and refuses INIT/CLEANUP,
  AGP release, unbind/free and close while a native client owns an extent.
  Failed unbind/free keeps its token and pages for retry. The full upstream
  clear/swap/vertex emitters use a scoped exchange of the drawable's target
  words under its DRM lock; the original master targets and SAREA are restored
  and ctxOwner invalidated before unlock. No GTT or GPU command algorithm is
  duplicated. The unchanged master still implements the original FLIP path;
  the native offscreen WGL personality advertises no display-base flip.
  Allocation callbacks retain ioctl-style busy/current-device exclusion;
  target exchange preserves the master's current page as well. Plane sizes
  round to 16 scanlines as I810DRIScreenInit does, and extent starts align
  to a complete tile row at the original maximum pitch (Intel 810 PRM
  11.2.7/11.2.9 target-address alignment).
- `drm_owner.c` and `mesa_module.c` retain each client's private front/back/
  depth extent. Round 9 replaces the round-8 per-client RAM texture image:
  the clients share the original AGP texture heap, claimed for one owner at a
  time (see "Round 9" below). No texture-memory or hardware limit is changed.
- `mesa_drm.c` publishes only retired, validated rectangles of the selected
  private plane. CPU RGB565 copy/XRGB8888 conversion is platform presentation
  glue. SWAP cannot write the desktop before that clipped publication.
  QUERY reads the published metadata without opening a file or allocating,
  binding, clearing or freeing private storage; capability contexts perform
  no native GLX or engine work.
- `mesa_module.c` carries the private address-free Mesa/GLX record requests
  to the X owner and drains before native record retirement/client EXIT.
  Module close drains, disconnects GLX, unbinds/frees client storage, then
  closes its original DRM file. The mmap-based host model refreshes CPU aliases
  after AGP bind/unbind, where real hardware changes their translations.

Sources: retained Linux v6.1.100 `i810_dma.c` 595-714 (clear/swap), 938-997
(ioctls), and the unchanged legacy DRM AGP allocation and lock lifetimes.
See `docs/design/i810-drm-complete.md`, Round 8, for the native deviations.

## fx-intelops Round 9 native service corrections

Original i810_dma.c/i810_drv.c bytes/views are unchanged in this round.
Native mesa_state.h shares destination, clipping and enabled-texture admission
between mesa_drm.c and mesa_module.c. Texture addresses stay within the master's
original AGP texture heap shared by the clients. Mesa i810state.c:641-667
emits DR3 maxima of width/height, one past the last pixel (corrected in Round
10: the hardware maximum is inclusive, not exclusive); those values are
accepted, and Round 10 gives each client a guard scanline after its depth
plane. Clip boxes are also bounded and DR4's origin must be inside the plane.

module.c validates target extents against native_file zones and restores
saved target fields unconditionally through a private, non-fallible rollback.
The checked exchange cannot be used to address another file's allocation.
Owner-held failed-open records retry bounded close and retain every live file
and storage token. Before stop counts files, the owner reaps those records.

A lost device is only retired after independent lease, exclusion, INSTDONE,
LP/HP ring head/tail-or-disabled and PGTBL_ER checks. It stays submission-lost
until original lastclose; retired file close frees its native zones and CPU
records without preclose ring reclaim or dma_quiescent. No GPU reset or
synthetic completion is added. Normal native owner handback runs the original
DDX close and restores the firmware aperture before publication.

A full additional AGP heap cannot coexist with the master's full reserved
heap on 32-MiB i810 apertures, so module clients share the master's original
AGP texture heap as DRI1 clients do, and the kernel keeps no texel copy (the
round-8 per-client RAM image and round-9 lazy chunks are removed). Only the
owner's texels are in the heap; the owner writes and reads it in place under
the DRM lock (Mesa i810UploadTexImagesLocked writes the heap's map under
LOCK_HARDWARE after i810WaitAgeLocked). A texture access, or a VERTEX with an
enabled texel unit, of any other client claims the heap under the QUIESCENT
lock: the previous owner's batches have retired, the heap is emptied (no
texel of one process is sampled by another) and -ESTALE asks the process to
write its own texels again from its RAM image (sdk/mesa/device.c replay of
every uploaded 64-KiB granule, bounded retry). This is the kernel half of
the native transport, standing in for Mesa's driAgeTextures kick-out of the
shared SAREA LRU, which a copied SAREA cannot share between processes; no
original Linux or Mesa unit changes. Each owner switch costs one heap clear
and the new owner's replay (performance qualification item).

## fx-intelops Round 10 native service corrections (review r3 findings 2 and 5)

Original i810_dma.c/i810_drv.c bytes/views are unchanged in this round.

Drawing rectangle. Mesa i810EmitDrawingRectangle (i810state.c:660-667)
programs DR3 as x1 + 1 and y1 + 1 after clamping x1/y1 to width - 1 and
height - 1, so it is width/height, one past the last pixel. Every pinned
emitter of the same GFX_OP_DRAWRECT_INFO command programs an inclusive
maximum (xf86-video-intel 2.21.15 uxa/i830_render.c:604-607 and
uxa/i915_render.c:907: width - 1, height - 1). With one cliprect Mesa sends
no scissor (i810ioctl.c:401-402, nbox 0). Mesa's values stay accepted; the
depth plane is a module client's last plane, so its row `height` is kept in
the client's storage by one guard scanline after it (mesa_module.c
i810_mesa_module_open: (3 planes + pitch) rounded to 4 KiB). The copied
personality (mesa_drm.c) keeps 8-KiB gaps between its planes and is
unchanged.

Texture heap scrub. The claim that empties the shared heap for a new owner
(Round 9) is a CiukiOS isolation addition: DRI1 clients share the heap
unscrubbed and may sample each other's texels. A kernel bitmap records the
64-KiB granules written through the module since the previous claim; a claim
clears only those, the whole heap on the first claim with no module client
open. Each owner switch costs the previous owner's uploads, not the heap.

## fx-intelops Round 11 native glue corrections (review r4 findings 1 and 6)

Original i810_dma.c/i810_drv.c bytes/views are unchanged in this round.

Single-entry orphan reap. i810_drm_owner_reap (drm_owner.c, CiukiOS glue)
closes the module files of refused open rollbacks and refused closes. An
orphan's close can yield (the QUIESCENT lock, the bounded file close), and
another task's stop could reap the same list meanwhile. The reap now answers
-EBUSY while another reap runs (a `reaping` flag cleared on every return),
takes the list whole and parks again each orphan whose close fails, so no
orphan is closed or freed twice and none parked during a yield is lost.
Upstream serializes a legacy driver's opens and releases under
drm_global_mutex (Linux 6.1.100 drivers/gpu/drm/drm_file.c 52-61
drm_dev_needs_global_mutex, true for DRIVER_LEGACY; drm_open 405-445 and
drm_release 479-496 take it; i810_drv.c 60 sets DRIVER_LEGACY): the same
one-release-at-a-time rule.

Parked discards. i810_mesa_module_discard (mesa_module.c) closes a module
client that its caller refuses after the open (mesa_drm.c module_open: a
format or size the render3d request cannot use, -EOPNOTSUPP, or no memory
for its client record, -ENOMEM). When that close is refused (an i8103d
borrow, a busy engine), the client is parked on the owner's orphan list and
the next reap retries the close; the orphan keeps the owner alive, so the
owner's destroy refuses until then. Before, the result was discarded and the
client, its file and its AGP storage were referenced by nothing.
