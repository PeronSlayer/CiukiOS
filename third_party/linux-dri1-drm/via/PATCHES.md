# Changes to the pinned Linux v6.1.100 VIA files

`../SHA256SUMS` records the original upstream bytes; `via_3d_reg.h` and
`drm_pciids.h` are byte-identical to them. Every change in `via_dri1.c` and
`via_drm.h` is listed here by hunk (`diff -U0 original vendored`, new line
numbers). The file is compiled twice:

- **PIO port** (`src/kernel/drivers/video/unichrome/mesa_drm.c`, defines
  `CIUKI_VIA_DRM_PORT` and `CIUKI_VIA_FIXES`): verifier, hazard tables, PCI
  parser and VRAM manager in a private `drm_via_private_t`; the Linux
  lifecycle is excluded (fx-mesaunichrome).
- **Whole module** (`src/kernel/drivers/video/unichrome/via_drm/module.c`,
  defines only `CIUKI_VIA_FIXES`): the original Linux branch in full — AGP
  ring, IRQ/vblank/events, PCI DMA blit engines, XvMC futex, lifecycle,
  `via_ioctls[]`, `struct drm_driver` — against the service headers of
  `via_drm/include` (fx-viadrm, `docs/design/via-drm-complete.md`).

Without either macro the file is the upstream text plus inert guards.

The fx-chromeops borrowed-master transport changes no upstream VIA device
source. Part 9's reimplemented DRM core services are recorded below.
`module.c:uc_via_native_ioctl` validates native kernel-only requests against
the actual compiled `via_ioctls[]` descriptors before calling them. Type,
record size and required input direction must match. OpenChrome uses
CommandWrite for IOWR setup and WriteRead for IOW DMA_BLIT; those original
native call conventions are preserved. `uc_via_version_get` reads metadata
from the compiled upstream drm_driver. The existing copied client decoder,
permissions, verifier and IOC_OUT policy are unchanged. This transport is
not a client raw-pointer ABI. The shared X.Org/OpenChrome services supply
the DRI1/XvMC screen above it.

## fx-chromefin Part 9: connection/context core rules (recorded in Part 10)

The upstream VIA device source receives no additional hunk for this
transport. `via_drm/ddx.c` reimplements the following Linux stable
v6.1.100 **core** rules; these are platform services, separate from the
whole device module:

- [`drm_auth.c`](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_auth.c):
  `drm_master_open`/`drm_new_set_master` authenticate the first master;
  `drm_getmagic` reserves the lowest free magic until file close;
  `drm_authmagic` permits master authentication once per magic.
- [`drm_ioctl.c`](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_ioctl.c#L531-L644):
  `drm_ioctl_permit` with the actual `drm_ioctls[]` flags, including
  `AUTH_MAGIC` master-only, `ADD_CTX` authenticated/root-only and `RM_CTX`
  authenticated/master/root-only. The module's own `via_ioctls[]` flags
  are checked by `module.c:uc_via_ioctl_permit`.
- [`drm_context.c`](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/drivers/gpu/drm/drm_context.c?h=v6.1.100):
  `drm_legacy_addctx`/`drm_legacy_rmctx` semantics for further contexts,
  tagged to the creating file, through `uc_via_context_add`/`remove`.
- [`drm_file.c`](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_file.c#L278-L281):
  `drm_file_free` flushes per-file contexts (`drm_legacy_ctxbitmap_flush`)
  before `drm_master_release`. Refused removal retains the open file.
- [`drm_vm.c`](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/drivers/gpu/drm/drm_vm.c?h=v6.1.100):
  mappings require an authenticated file (`drm_mmap_locked`).

`../UPSTREAM.json` lists source URLs/hashes in
`fx-chromefin-part9-core-rules`; `docs/design/via-drm-complete.md` Part 9
maps the rules to the actual adapter. The master-transport and real-platform
fixtures cover authentication, permission refusal, context/file lifetime,
stale generation and balanced unbind. No second device/master or raw
client MMIO/framebuffer/AGP map is introduced.

## `via_dri1.c`

fx-chromeops canonical integration additionally corrects descriptor-page
bounds in the complete DMA blit loop, under `CIUKI_VIA_FIXES`. Forward
mapping does not read a nonexistent next-page pointer when its final
descriptor exactly fills a page. Reverse unmapping starts at the last
mapped descriptor (not the next one), selects the previous page before
reading an exact-boundary pointer, and never forms a pointer before the
start of a page. Descriptor contents, chain order, DMA submission and
register programming stay upstream. ASan exposed both array overreads in
the real DDX's multi-page offscreen snapshot; regression transfers cover
255/256/257 and 511/512/513 descriptors with exact byte comparison and
balanced backing. The original source remains visible in each `#else`.

| New line | Guard | Change and reason |
| --- | --- | --- |
| 32, 48 | `#ifndef CIUKI_VIA_DRM_PORT` | Linux includes kept for the whole module; the PIO port uses its private types. |
| 97–115 | `#ifdef CIUKI_VIA_DRM_PORT` / `#else` | PIO port's private `drm_via_private_t`, `via_file_private`, `via_family`, memblock and staged `via_write` declaration; the original structures follow in `#else`. |
| 334–336, 338 | `#ifdef CIUKI_VIA_FIXES` | fx-viadrm: `VIA_IRQ_GLOBAL` as `(1U << 31)`: `1 << 31` shifts into the sign bit (undefined in ISO C; Linux relies on GNU semantics), reported by UBSan in `via_driver_irq_postinstall`. Original line kept under `#else`. |
| 456–457 | `#endif` | End of the private-structure alternative. |
| 504 | none | `seqs[forbidden_command + 1]`: the original array is shorter than the hazard enum it is indexed with (out-of-bounds read for the last hazards). |
| 677–680, 702 | `#ifdef CIUKI_VIA_DRM_PORT` | `via_drm_lookup_agp_map` returns NULL in the PIO port: no client AGP map exists. The whole module keeps the original walk; its only AGP map is registered `_DRM_RESTRICTED`, so AGP textures are refused there too. |
| 1004–1006 | `#ifdef CIUKI_VIA_FIXES` | Zero-width vertex format: return an error instead of looping without progress in `via_check_prim_list`. |
| 1157–1169 | `#ifdef CIUKI_VIA_FIXES` | `via_parse_header2`: emit the verified 32-word inline stipple bitmap by length; header-like bitmap words are data. |
| 1268–1270 | `#ifdef CIUKI_VIA_FIXES` | `via_check_header1`: refuse a header1 pair truncated after its register word. |
| 1289–1292 | `#ifdef CIUKI_VIA_FIXES` | `via_parse_header1`: same bound in the parser. |
| 1372 | none | `via_check_vheader6`: bound the count before multiplying (`data > (buf_end - buf) / 2`), no wrapped `data << 1`. |
| 1558, 2666–2667 | `#ifndef CIUKI_VIA_DRM_PORT` | DMA blit, IRQ, futex, AGP init excluded from the PIO port only. |
| 1568–1573, 1576, 1589–1593, 1595, 1655–1660, 1662 | `#ifdef CIUKI_VIA_FIXES` / `#else` | fx-chromeops: the DMA blit descriptor-page bounds described above (`via_unmap_blit_from_device`, `via_map_blit_for_device`). |
| 2686, 2723–2724 | `#ifndef CIUKI_VIA_DRM_PORT` | `via_final_context`, `via_lastclose` excluded from the PIO port only. |
| 2807–2829 | `#ifdef CIUKI_VIA_FIXES` | fx-chromefin part 16: `via_mem_free` frees only a block on the caller's own owner list (`via_mem_alloc` puts it on `file_priv->driver_priv`'s `obj_list`); another file's index answers `-EINVAL`, as an unknown index. This is a CiukiOS security-model addition (kernel-enforced isolation between clients, lead decision 2026-12-22); Linux via_mm.c has none (v2.6.39, v5.19, v6.1.100): upstream records the owner but frees any index; `idr_alloc` hands out the lowest free id again, so a stale index names the next block. Both builds: the whole module (in production only the DDX's master file reaches `via_ioctls[]`; client ALLOCMEM/FREEMEM go to the PIO port through `pio_wire`) and the PIO port, whose `uc_mesa_destroy` now passes its own file instead of NULL. |
| 2843, 3249–3250 | `#ifndef CIUKI_VIA_DRM_PORT` | Reclaim, map init, driver load, AGP ring excluded from the PIO port only. |
| 3274, 3739–3740 | `#ifndef CIUKI_VIA_DRM_PORT` | PCI ioctl wrapper, ioctl table, `drm_driver`, PCI registration excluded from the PIO port only. |

The `CIUKI_VIA_FIXES` hunks were `CIUKI_VIA_DRM_PORT` hunks in
fx-mesaunichrome; fx-viadrm only renamed their guard so the whole module
carries the same verifier and parser fixes.

## `via_drm.h`

| New line | Change and reason |
| --- | --- |
| 27, 29 | `#include "drm.h"` under `#ifndef CIUKI_VIA_DRM_PORT`: the PIO port supplies private kernel types; the whole module and user space resolve `drm.h` (the module through `via_drm/include/drm.h`). The UAPI is unchanged. |

## Upstream behaviour kept as is (not patched)

These were found by the fx-viadrm host model and are Linux 6.1.100
behaviour, reproduced faithfully and recorded in
`docs/validation/fx-viadrm.md`:

- `via_wait_irq`: the reply overlays the request in `drm_via_irqwait_t`, so
  `reply.sequence` returns the request type and the updated sequence is
  overwritten by `tval_sec`. On UniChrome (`VIA_OTHER`) `num_irqs` is 2 and
  `via_irqmap_unichrome[0..1]` is -1, so every wait is refused; on Pro group
  A the status condition indexes `masks[irq]` instead of `masks[real_irq]`.
- `via_decoder_futex`: `(ms / 10) * (HZ / 100)` jiffies (80 ms for 100 ms at
  HZ 250).
- `via_cmdbuf_wait` keeps 512 KiB of slack and `via_hook_segment` masks with
  `dma_high - 1`: rings must be powers of two of at least 1 MiB (the glue
  refuses smaller ones at `VIA_INIT_DMA`; OpenChrome uses 2 MiB).
- `via_dmablit_handler` counts an aborted blit as done; `BLIT_SYNC` returns 0.
- A second `VIA_INIT_MAP` re-runs `via_init_dmablit`, which resets the queue
  indices: slots whose work item has not run are orphaned (pages stay pinned).
  Only the master can do it; the owner runs it once per device.
- `via_free_sg_info` unpins all `num_pages` entries after a partial pin (the
  never-pinned entries are NULL and skipped by the service header).
- fx-chromefin part 16 (recorded, not changed): `via_reclaim_buffers_locked`
  frees a closing file's blocks (`list_del`, `drm_mm_remove_node`, `kfree`)
  without `idr_remove`, so `object_idr` keeps pointers to freed blocks until
  `via_lastclose` destroys the idr. Upstream, a later `FREEMEM` of such an
  index finds the freed block (`idr_find`) and writes it (`list_del`). With
  the part 16 owner check the stale pointer is only compared with the
  caller's live entries (no read of the freed block) and the request answers
  `-EINVAL`, unless the allocator gave the same memory to a new block on the
  caller's own list. Those ids are never reused (`idr_alloc` sees them in
  use). Kept as upstream (lead decision 2026-12-22): no `idr_remove` in the
  reclaim.

## fx-chromeops native IRQ and completed-DMA boundary

No additional `via_dri1.c` source hunk. The existing-master transport now
implements Linux v6.1.100 `drm_pci.c:drm_legacy_pci_irq_by_busid`'s exact
domain/BDF match against its already authorized PCI bus ID, returning that
master's existing routed/polled IRQ service token. The legacy IRQ-install
service rejects negative values as well as zero before platform dispatch.
The original DDX PM800 path exposed the absent query; malformed queries and
negative installation have explicit regressions. Source URLs/git blobs are
recorded in the parent UPSTREAM.json and OpenChrome design.

BLIT_SYNC can observe completed DMA before the original deferred cleanup
work has unpinned its descriptors/pages. The native DDX retirement preflight
runs the existing bounded module poll/work service before its statistics
snapshot. Only the module's actual completion/abort state can release pins;
uncertain work stays retained. This is scheduling/lifetime glue, not a local
DMA completion or GPU recovery implementation. Actual canonical VT/close
composition tests this deferred-cleanup boundary.
