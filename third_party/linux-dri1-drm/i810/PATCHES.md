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
