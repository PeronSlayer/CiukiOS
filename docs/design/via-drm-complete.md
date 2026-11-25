# VIA UniChrome complete DRM module (fx-viadrm)

Status: contract of lane 7 (`fx-via-drm-complete`) of
`build/codex/cxhwmatrix-report.md`, written before its code (2026-11-25).
It completes the Linux module half of the UniChrome pair; the Mesa 7.11.2
`unichrome` half and the PIO verifier path are described in
[`docs/validation/fx-mesaunichrome.md`](../validation/fx-mesaunichrome.md).
Evidence and the exact file list are in
[`docs/validation/fx-viadrm.md`](../validation/fx-viadrm.md).

## 1. Sources

| Input | Use |
| --- | --- |
| Linux stable **v6.1.100** `drivers/gpu/drm/via/via_dri1.c`, `via_3d_reg.h`, `include/uapi/drm/via_drm.h` ([tree](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/via/via_dri1.c?h=v6.1.100)); originals SHA-256 in `third_party/linux-dri1-drm/SHA256SUMS` | The whole module, compiled once more in its Linux branch (sections 3–8). |
| Linux v6.1.100 `include/drm/drm_pciids.h` ([plain](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/include/drm/drm_pciids.h?h=v6.1.100)), SHA-256 `cb85b74a…86e733`, byte-identical to the copy vendored for tdfx | `viadrv_PCI_IDS`: the module's own PCI table and `driver_data` chipset family (`VIA_PRO_GROUP_A` for 3118/3157, `VIA_DX9_0` for 3230, `VIA_OTHER` otherwise). |
| Linux v6.1.100 `drivers/gpu/drm/drm_irq.c` (`drm_legacy_irq_install`, `drm_legacy_irq_uninstall`, `drm_legacy_irq_control`) and `drm_vblank.c` (`drm_vblank_init`, `drm_handle_vblank`, `drm_vblank_count`, `drm_vblank_get/put`, `drm_wait_vblank_ioctl`) | DRM-core semantics the module relies on; reimplemented as the narrow legacy subset VIA needs (VIA has no KMS objects; [gpu-platform-complete.md](gpu-platform-complete.md) 4.7 keeps the full `drm_vblank.c` for KMS modules). |
| [xf86-video-openchrome 0.6.0](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2) `src/via_dri.c` (`VIADRIAgpInit`, `VIADRIFBInit`, `VIADRIKernelInit`, `VIADRIMapInit`, `VIADRIIrqInit`, `VIADRIRingBufferInit`, `viaDRIFBMemcpy`) and `src/via_xv.c` | The master (DDX) call sequence and arguments: ring at the end of the AGP allocation, `reg_pause_addr` 0x40c for VT3314/VT3259 and 0x418 otherwise, IRQ through `drmCtlInstHandler`, DMA blits of at most 2048×2048×4 bytes followed by `BLIT_SYNC`. |
| [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/) `unichrome/via_fb.c` (`useAgp` from `VIA_DMA_INITIALIZED`), `via_ioctl.c` (`fire_buffer`: `CMDBUF_SIZE` LAG then `CMDBUFFER`, else `PCICMD`; `viaWaitIdleVBlank`), `via_context.c` (`irqEnabled` selects vblank flags) | The client call sequence. |
| CiukiOS fx-agpport (`include/ciuki/agp.h`, Linux v6.1.100 agpgart incl. `via-agp.c`) | AGP acquire/enable/alloc/bind, the bus address of bound pages, and the CPU cache write-back before device reads. |
| [gpu-platform-complete.md](gpu-platform-complete.md) 3, 4.6, 4.7, 6 (fx-gpuplat) | Registration vs feature paths; polled IRQ is a full mode; no new panic path; quarantine on failed idle. |
| [openchrome-ddx-port.md](openchrome-ddx-port.md) (fx-ddxchrome) | The DDX will be the in-kernel master once admitted; until then the UniChrome owner performs the same master sequence. |
| Windows 98 Resource Kit, `wrkc26_5.htm` (Setting Graphics Compatibility Options) | Acceleration features are switched off independently "so that the computer can still be used if there is a problem with the display adapter": every new path here has its own switch and falls back one notch. |

## 2. What was missing and what this lane adds

The PIO port (fx-mesaunichrome) compiles the verifier, hazard tables, PCI
parser and VRAM manager inside a Ciuki private `drm_via_private_t`. The
remaining Linux branch — about 1,900 lines — was retained source only:

| Upstream path | Functions |
| --- | --- |
| AGP command ring | `via_dma_init`, `via_initialize`, `via_dma_cleanup`, `via_dispatch_cmdbuffer`, `via_cmdbuffer`, `via_cmdbuf_size`, `via_flush_ioctl`, `via_driver_dma_quiescent`, `via_hook_segment`, `via_wait_idle`, `via_align_cmd`, `via_cmdbuf_start/jump/rewind/flush/pause/reset`, `via_pad_cache`, `via_dummy_bitblt`, `via_cmdbuf_wait/space/lag`, `via_check_dma` |
| IRQ, vblank, events | `via_driver_irq_handler`, `via_driver_irq_preinstall/postinstall/uninstall`, `via_enable_vblank`, `via_disable_vblank`, `via_get_vblank_counter`, `via_driver_irq_wait`, `via_wait_irq`, the `via_unichrome_irqs`/`via_pro_group_a_irqs` mask tables |
| Video DMA (PCI DMA blit engines) | `via_dmablit`, `via_dma_blit`, `via_dma_blit_sync`, `via_dmablit_handler/timer/workqueue/sync/active/grab_slot/release_slot`, `via_build_sg_info`, `via_map_blit_for_device`, `via_unmap_blit_from_device`, `via_lock_all_dma_pages`, `via_alloc_desc_pages`, `via_free_sg_info`, `via_fire_dmablit`, `via_abort_dmablit`, `via_dmablit_engine_off`, `via_init_dmablit` |
| XvMC decoder futex | `via_init_futex`, `via_release_futex`, `via_cleanup_futex`, `via_decoder_futex` |
| Lifecycle | `via_driver_load/unload`, `via_driver_open/postclose`, `via_reclaim_buffers_locked`, `via_final_context`, `via_lastclose`, `via_map_init`, `via_do_init_map`, `via_do_cleanup_map`, `via_agp_init`, `via_ioctls[]`, `struct drm_driver driver` |

This lane compiles **all** of it, unchanged, as the *device module*
(`src/kernel/drivers/video/unichrome/via_drm/`), against private Linux 6.1
service headers. Only Linux registration (`module_init`, `pci_driver`,
`drm_legacy_pci_init`, file operations) is not executed; their objects are
compiled and referenced by the glue (the PCI table selects the chipset
family, the `drm_driver` hooks are called in Linux order).

## 3. Structure

- **Device module** (one per bound UniChrome owner): upstream
  `drm_via_private_t`, created by `driver.load(dev, chipset)` with the
  family from `viadrv_PCI_IDS`. The owner is the DRM master: it performs
  the DDX half (section 4) and is the only caller with `capable(CAP_SYS_ADMIN)`.
- **Client files**: `driver.open` / `preclose` (= `via_reclaim_buffers_locked`)
  / `postclose` per CiukiOS client, `context_dtor` for the last context,
  `lastclose` when the last file goes. Each client file keeps its
  existing **PIO port** (`mesa_drm.c`, private VRAM region and footprint
  binding); it stays the fallback and the PCICMD implementation.
- **Ioctl dispatch** runs the upstream `via_ioctls[]` descriptors with
  Linux `drm_ioctl` flag rules: `DRM_MASTER` entries (AGP_INIT, FB_INIT,
  MAP_INIT) are refused with `-EACCES` for clients; `DRM_AUTH` is the
  client's live lease. Records travel in the i686 UAPI layout (section 9).

Coordination. fx-gpuplat (`gpu-platform-complete.md` 2.4) plans one shared
Linux 6.1.100 service layer for new whole-module ports and lets existing
ports move onto it in their own lanes. This module's service header
(`via_drm/include/ciuki_via_linux.h`, `services.c`) is at the same API level
and covers the subset VIA needs (idr, best-fit `drm_mm`, waits, timers,
work, legacy maps, `drm_irq.c`/`drm_vblank.c` legacy paths); it moves onto
the shared layer when that lands, with these host tests as the regression.
fx-ddxchrome's OpenChrome DDX becomes the in-kernel master: its `via_dri.c`
calls map one to one onto `uc_via_ioctl`, `uc_via_add_map`/`add_sarea`,
`uc_via_set_agp` and `uc_via_irq_install` (section 4).

Routing per command (client files):

| Command | Path |
| --- | --- |
| ALLOCMEM (VIDEO), FREEMEM, PCICMD | client PIO port (unchanged behaviour) |
| ALLOCMEM (AGP) | refused (`-EINVAL`): no client AGP map exists (unchanged decision of fx-mesaunichrome) |
| DMA_INIT `VIA_DMA_INITIALIZED` | module; 0 only while the ring is up and admitted |
| DMA_INIT INIT/CLEANUP | module; `-EPERM` for clients (upstream `capable`) |
| CMDBUFFER | footprint dry run on the PIO port, then module ring (5) |
| CMDBUF_SIZE | module |
| FLUSH | module `via_driver_dma_quiescent` while the ring is up, else PIO (synchronous) |
| WAIT_IRQ | module (6) |
| DMA_BLIT, BLIT_SYNC | footprint check and staging, then module (7) |
| DEC_FUTEX | module (8) |
| AGP_INIT, FB_INIT, MAP_INIT | `-EACCES` (master only) |
| DRM core `WAIT_VBLANK` | legacy vblank wait (6) |

## 4. Master sequence (owner)

The order is OpenChrome 0.6.0 `VIADRIFinishScreenInit`, each step a
feature path with its own refusal:

1. `driver.load`: `kzalloc` private, `idr_init_base`, `pci_set_master`
   (platform: `ciuki_agp_set_master`/`ciuki_agp_pci_master`), `drm_vblank_init(dev, 1)`.
2. AGP (only with `display3d.cfg agp=1`, as Savage): `ciuki_agp_bringup`,
   acquire, enable (bridge mode), alloc `agp_bytes + AGP_CMDBUF_SIZE`
   (OpenChrome: 2 MiB ring placed last), bind at offset 0; `DRM_VIA_AGP_INIT`
   with `{0, agp_bytes}`. `dev->agp->base` is the aperture bus address.
3. `DRM_VIA_FB_INIT` with the owner's claimed 3D heap (offset, size).
4. Maps: SAREA (`_DRM_SHM | _DRM_CONTAINS_LOCK`, a kernel page run), the
   framebuffer and the MMIO aperture registered by the owner as kernel
   maps (`drm_legacy_findmap` tokens); `DRM_VIA_MAP_INIT` (`VIA_INIT_MAP`,
   `agpAddr` = aperture base or 0). This runs `via_init_futex` and
   `via_init_dmablit`.
5. IRQ (`display3d.cfg` key `irq`, default polled): `drm_legacy_irq_install`
   = `irq_preinstall`, `request_irq` (platform: shared PCI level line through
   `irq_chain_add` with the owner's registry IRQ claim), `irq_postinstall`.
   Without a qualified line the module runs **polled**: the same handler is
   called from the owner's poll and from every bounded wait; vblank and DMA
   completion still advance (fx-gpuplat 4.7).
6. Ring: `DRM_VIA_DMA_INIT` `VIA_INIT_DMA` with offset = AGP size, size =
   `AGP_CMDBUF_SIZE`, `reg_pause_addr` = 0x418 for the four admitted IDs
   (0x40c only for VT3314/VT3259, not admitted). `via_cmdbuf_start` measures
   `dma_diff`; a regulator that never pauses leaves the ring refused.
   The ring must be a power of two of at least 1 MiB: `via_cmdbuf_wait`
   keeps 512 KiB of slack ahead of the reader and `via_hook_segment` masks
   with `dma_high - 1`, so a smaller ring wedges every submission (found by
   the host model with a 64 KiB ring). The glue refuses other sizes and
   unaligned offsets at `VIA_INIT_DMA`; OpenChrome's 2 MiB satisfies it.

Teardown is the reverse: `VIA_CLEANUP_DMA` (`via_cmdbuf_reset`: STOP then
idle), IRQ uninstall, `VIA_CLEANUP_MAP`, `lastclose`, AGP unbind/free/
release, `driver.unload`. Any step failure undoes the earlier steps and
leaves the PIO path (or the 2D owner, or VESA) in place.

## 5. AGP command ring and client streams

Linux copies a verified buffer verbatim into the ring; its verifier allows
any local VRAM address. CiukiOS binds every client access to the client's
private extents, so a CMDBUFFER is admitted in three steps, all before any
ring write:

1. The record is copied once (`copy_from_user`, as upstream) into a kernel
   buffer; every later step reads that copy (no second user read).
2. **Footprint dry run** on the client's PIO port: the replay of its
   accepted register image plus the client words go through the original
   verifier (PCI rules) and parser into the staging writer, which checks
   destination, depth, texture levels and 2D footprints exactly as for
   PCICMD; nothing is submitted. Rejection restores the image.
3. **State prologue**: the ring payload is the client's accepted register
   image *before* the delta, encoded as HALCYON_HEADER2 blocks (the four
   banks the PIO replay uses) and HALCYON_HEADER1 pairs (2D bank), padded to
   a whole quadword, followed by the client words verbatim. The upstream
   `via_dispatch_cmdbuffer` then verifies the whole payload again (AGP
   rules, device `hc_state`) and copies it into the ring with
   `via_check_dma`, `via_pad_cache` and `via_cmdbuf_pause`. The prologue
   makes every client's ring work independent of what ran before it
   (owner 2D, another client, the HC baseline restore).

The payload must fit `VIA_PCI_BUF_SIZE` and be whole quadwords (the
regulator fetches quadwords; Mesa pads AGP streams to 32 bytes in
`viaFlushDma`); a stream that does not fit with its prologue, or is not
whole quadwords, is executed on the PIO path instead (same semantics, Mesa's
own fallback in `fire_buffer`). A lost device sends every stream to the PIO
path, where the owner's quarantine decides. The owner's engine entry calls the module's
quiesce (`via_driver_dma_quiescent`, bounded) before any PIO, 2D or
self-check work and restores its HC/2D baseline afterwards, as today.

Waits: upstream bounds every loop by an iteration count (`via_cmdbuf_wait`
10^6 with `msleep(1)`, `via_hook_segment`/`via_wait_idle`/`via_cmdbuf_start`
10^7 register reads). CiukiOS additionally charges each request a sleep
budget (500 ms, the shared engine budget): once spent, `msleep` returns at
once, so the remaining iterations are bounded register reads, the request
fails, and the device is marked lost → quarantine, ring refused, PIO kept.

## 6. IRQ, vblank and events

The handler is `via_driver_irq_handler`, unchanged: it reads
`VIA_REG_INTERRUPT`, counts vblanks (`vbl_received`, `nsec_per_vblank`),
calls `drm_handle_vblank`, wakes per-source queues, runs the DMA blit
handler for DMA0/DMA1 transfer-done, acknowledges and returns
`IRQ_HANDLED`/`IRQ_NONE` (shared-line semantics of `irq_chain_add`).

- `WAIT_IRQ` (`via_wait_irq` → `via_driver_irq_wait`): relative/absolute
  sequences and `VIA_IRQ_FORCE_SEQUENCE`; `VIA_IRQ_SIGNAL` refused as
  upstream; 3 s bound (`VIA_WAIT_ON(..., 3 * HZ, ...)`).
- `WAIT_VBLANK` (legacy): `_DRM_VBLANK_RELATIVE`, absolute, `NEXTONMISS`;
  `drm_vblank_get` enables the interrupt through `via_enable_vblank`; the
  wait is `(drm_vblank_count - seq) <= 1 << 23` or IRQ disabled, 3 s bound,
  `-EBUSY` on expiry, reply sequence and time as Linux.
- Waits sleep in 10 ms steps (`schedule_timeout(HZ/100)`); in polled mode
  each step first runs the handler, timers and work.

## 7. Video DMA (PCI DMA blit engines)

The upstream lifecycle runs unchanged: slot reservation (8 slots, one kept
free), `via_build_sg_info` limits (≤ 2048 lines, ≤ 16 MiB, stride and
alignment rules), descriptor chain built in reverse in whole pages,
`via_fire_dmablit`, completion by IRQ or by the 1-jiffy poll timer, abort
after one second (`VIA_DMA_CSR_TA`) and completion of an abort when DE
clears, the work item that frees and unpins completed slots, `BLIT_SYNC`
with handle wraparound and a 3 s bound.

Platform services: `pin_user_pages_fast` resolves pages of the *kernel*
buffer it is given (bus address = physical address; no IOMMU), pinned in
the page descriptor until `unpin_user_pages_dirty_lock` (the whole
`num_lines * mem_stride` extent upstream pins, trailing stride gap
included); `dma_map_page`/`dma_map_single` are address translations, as
Linux x86 dma-direct: PCI bus mastering on these chipsets snoops the CPU
caches. AGP fetches do not snoop, which is why the ring is written through
the platform's uncached `ioremap` of the aperture range, exactly as
`drm_legacy_ioremap` maps an AGP map on Linux (the kernel platform must not
hand out a write-back alias of those pages). `__get_free_page` descriptor pages come from the
DMA page pool.

- Master (DDX `viaDRIFBMemcpy`, Xv): kernel memory, as upstream.
- Clients: the client's range is copied (to_fb) into a kernel staging
  buffer owned by the call, the upstream `via_dmablit` queues it, and the
  call then waits for that handle with the upstream `via_dmablit_sync`
  (3 s bound) and copies the buffer back (from_fb) before returning. A
  client blit is therefore synchronous: Linux 6.1 `drm_ioctl` copies a
  driver ioctl's `kdata` back only when the driver's own descriptor has
  `IOC_OUT`, and `DRM_IOCTL_VIA_DMA_BLIT` is `DRM_IOW`, so a client never
  learns its sync handle; waiting inside the call is the only way to give
  it completed data. `BLIT_SYNC` runs upstream unchanged. `fb_addr`
  footprints (first to last line, negative strides included) must lie
  inside the client's private surfaces or texture region; staging covers
  the pinned extent (at most the upstream 16 MiB per blit plus 15 bytes),
  charged to the existing allocator.
  A wait that expires keeps the staging buffer with the slot (freed by the
  work item after completion or abort, never while the engine may still
  use it) and marks the device lost.

## 8. XvMC decoder futex

`via_decoder_futex` waits on the SAREA XvMC lock words (`XVMCLOCKPTR`) and
`via_release_futex` frees a dead context's locks. The SAREA is a kernel
page run; there is no client mapping, so only kernel callers (the master,
an in-kernel Xv/XvMC path) can update lock words. A user-space XvMC client
needs a copied lock-word ABI: **decision needed** (section 11).

## 9. Records

All UAPI records cross in the i686 layout (`unsigned long` and pointers are
32 bits). The wire decoders convert to the native structs before calling
the upstream handlers and copy back exactly what Linux 6.1 `drm_ioctl`
copies back, i.e. only for descriptors with `IOC_OUT`: ALLOCMEM (`_IOWR`),
DMA_INIT, CMDBUF_SIZE (`size`), WAIT_IRQ (reply) and the `_IOWR` master
records; DMA_BLIT, BLIT_SYNC, CMDBUFFER, PCICMD, FREEMEM and DEC_FUTEX
(`_IOW`) and FLUSH (`_IO`) copy nothing back. In-kernel master calls pass
native structs and see the handlers' writes directly, as in-kernel Linux
callers do. No public ABI or SDK header changes: commands use the existing
`CIUKI_DRM_CONTROL`/`CONTROL_REF` transport and the VIA command numbers.

## 10. Ownership, failure and fallback

- One display owner: the module touches MMIO only while the owner's lease
  generation is live; the MMIO mapping and the AGP binding stay valid while
  the ring is up; mode change, DOS entry and lease revoke first quiesce,
  clean up the ring and uninstall the IRQ, then the owner restores.
- No new panic path: upstream `BUG`/`WARN` are absent; failures return
  errors, set `lost` and quarantine through the owner.
- Bounded failure: every wait has an iteration cap and a time budget;
  expiry fails the request with `-EBUSY`/`-EAGAIN`, marks the device lost,
  keeps the resources (pages, AGP memory) the engine may still touch.
- Fallback notches: ring → PIO (`agp=0` or ring refused), IRQ → polled,
  DMA blit → CPU copies, 3D → software GL, owner → VESA.

## 10a. Upstream behaviour kept

Recorded in `third_party/linux-dri1-drm/via/PATCHES.md` and reproduced by
the host model: the `drm_via_irqwait_t` reply overlays the request (the
reply's sequence is the request type); UniChrome (`VIA_OTHER`) refuses every
`WAIT_IRQ` (`num_irqs` 2, `irq_map` -1); the Pro group A status wait indexes
`masks[irq]`; the futex timeout is `(ms / 10) * (HZ / 100)` jiffies; an
aborted blit counts as done. None of these is a security boundary; changing
them would change the Linux ABI the DDX and XvMC expect.

## 11. Decisions needed

1. Admission switches: ring follows `display3d.cfg agp=1`; a new key `irq=1`
   for the interrupt line (default polled). Lead/owner to confirm the key.
2. User-space XvMC lock words (section 8): copied ABI or out of scope.
3. The 2 MiB ring and the default AGP heap size for the owner (OpenChrome
   `AGP_CMDBUF_SIZE` and `agpMem` default) on 1998–2004 UMA machines.
4. Owner wiring (not done in this lane): the UniChrome owner creating the
   device with a kernel platform, running section 4 behind the switches,
   calling `uc_via_engine_claim/release` around every engine entry (3D
   `enter`, the 2D native ops, self-checks, mode change and DOS handoff) and
   routing client commands through `uc_via_wire`. Until then the kernel
   image carries the module unreferenced and behaviour is unchanged.

## 12. Evidence

| Piece | Host | QEMU | Real board / testers |
| --- | --- | --- | --- |
| Module compiles whole (host, i686 kernel flags, combine exports `uc_via_*` only, frames ≤ 4 KiB) | done | — | — |
| Ring start/pause/jump/wrap/space/lag/flush/STOP against a command-regulator model executing AGP memory; executed stream equals the submitted payloads across wraps, for both hook paths (PCI restart, in-memory pause) | done | no VIA device in QEMU | CLE266/KM400/K8M800/PM800 with agp=1 |
| IRQ preinstall/postinstall/uninstall registers, handler, WAIT_IRQ, WAIT_VBLANK (attached line and polled) | done | — | board: vblank rate, shared line, CR11 magic |
| DMA blit lifecycle (descriptor order, IRQ/timer completion, abort, dead engine, slots, wraparound, client staging) | done | — | board |
| Footprint dry run and refusal atomicity; dead regulator bounded | done | — | — |
| Real Mesa streams through the ring end to end | not yet (Mesa replay harness and the model live in different units) | — | board |
| Owner wiring and admission (section 11 item 4) | not done | — | board + tester logs |
