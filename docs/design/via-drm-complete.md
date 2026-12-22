# VIA UniChrome complete DRM module (fx-viadrm)

Status: contract of lane 7 (`fx-via-drm-complete`) of
`build/codex/cxhwmatrix-report.md`, written before its code (2026-11-25).
It completes the Linux module half of the UniChrome pair; the Mesa 7.11.2
`unichrome` half and the PIO verifier path are described in
[`docs/validation/fx-mesaunichrome.md`](../validation/fx-mesaunichrome.md).
Evidence and the exact file list are in
[`docs/validation/fx-viadrm.md`](../validation/fx-viadrm.md).

**Current contract:** the [Round 2 integration contract](#round-2-integration-contract)
and implementation below supersede the Round 1 switch proposals, unmapped
SAREA restriction and open decisions in sections 4, 8 and 11. AGP is attempted
by default, IRQ installation follows the routed board line, and the actual
OpenChrome master now runs in UNICHROM.CKM. Earlier sections retain the
upstream module analysis and the original proposal for comparison.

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

## 11. Round 1 questions (answered by Round 2 below)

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


## Round 2 integration contract

The lead's Round 2 decisions supersede section 11 and the switch proposals
above. AGP is attempted by default, with the original OpenChrome master
sequence and its 2 MiB command ring, 32 MiB allocation (the ring occupies
the last 2 MiB), and PCI fallback. A routed PCI interrupt is installed
without a configuration key. Missing lines use polling; actual device
failures are bounded and recorded. No additional admission gate is added.

UNICHROM.CKM contains both the PIO owner and the complete VIA module.
OpenChrome 0.6.0 via_dri.c supplies the in-kernel master initialization
and ring calls, adapted only at the libdrm/platform boundary. The shared
DRM client's lifetime and authenticated control transport continue to
protect all user entry points. The SAREA, including the lock words, is
mapped using ua_map_shared device backing; only that allocation is exposed,
never MMIO, the command ring or another client's buffers. Close revokes
and releases mappings before the module and pages can be destroyed.

Engine handover quiesces the ring before native 2D/PIO, transfers,
self-check, mode changes and DOS entry. Failed stop retains the command
memory, interrupt binding and owner mappings. Mesa's existing shared
DRM_WAIT_VBLANK transport reaches uc_via_wait_vblank and irqEnabled
reflects the module's usable interrupt/polling service. A host replay must
send commands produced by the actual Mesa driver through the module and
compare the executed ring stream to the submitted stream.

Research: the Linux 6.1.100 sources pinned in section 1, OpenChrome's
VIADRIAgpInit / VIADRIKernelInit / VIADRIIrqInit / VIADRIRingBufferInit,
and the integrated shared mapping/vblank services were compared. The
[upstream OpenChrome source](https://sources.debian.org/src/xserver-xorg-video-openchrome/1%3A0.6.0-4/src/via_dri.c)
places the ring last in a 32 MiB allocation and excludes it from the public
AGP map. The [Linux IRQ helper documentation](https://www.kernel.org/doc/html/v4.19/gpu/drm-internals.html)
requires preinstall, request_irq and postinstall in that order. Resource
Kit wrkc26_5.htm defaults acceleration to Full and permits independent
fallback; wrkc24_3.htm describes software drawing and generic-display
fallback. These sources support attempting available upstream paths and
retaining software/PIO on a contained refusal.


### Round 2 implementation and lifecycle

`UNICHROM.CKM` now links `via_drm.o`, `via_ddx.o` and the existing owner.
The former contains the complete Linux VIA module; the latter compiles the
unchanged OpenChrome 0.6.0 `via_dri.c`. Its `VIADRIKernelInit`,
`VIADRIIrqInit` and `VIADRIRingBufferInit/Cleanup` execute through libdrm
callbacks onto `uc_via_*` and the shared agpgart service. Native DRM
registration replaces the X protocol/GLX screen registration. The separate
OpenChrome 2D/XVideo provider's admission remains with its own lane.

OpenChrome's `agpMem = AGP_SIZE / 1024` is a **32 MiB total allocation**.
`VIADRIAgpInit` subtracts its 2 MiB command buffer before creating the
public heap: 30 MiB public, ring at offset 30 MiB. The platform maps those
ranges separately and never exposes either to an untrusted client. It
attempts AGP for the existing `agp=auto` / `agp=1` settings; the existing
explicit `agp=0` uses PCI. No new configuration key is introduced.

`via_platform.c` supplies the same owner's checked register access, zeroed
page runs, page-descriptor pins for their entire lifetime, DMA translations,
uncached AGP mappings, clock/sleep and log. Pin generations are the display
owner's generation. The shared DRI1 kernel platform owns the routed IRQ
claim and callback lifetime; VIA's unchanged handler owns its interrupt
sources and cooked vblank count. Missing routes poll; installation faults
are logged before polling. A refused physical detach retains the platform
and blocks owner stop/unload until the chain releases it.

Native drawing synchronizes the command ring before engine access. The
Mesa owner routes ring submissions, FLUSH and DMA blits through the same
presenter transaction as PIO: save native registers, submit, quiesce,
restore HC/2D state, check guards, release the presenter. PIO fallback
within a ring transaction shares that transaction. Mode change and DOS
handoff stop the master before revoking MMIO or returning the heap. A lost
ring or an expired STOP retains the aperture, AGP binding and pinned runs;
it cannot become CPU-safe from a busy-bit check alone.

The shared `drm/shared_map.c` maps only the authenticated client's 8 KiB
SAREA through `ua_map_shared`, with the existing MAP/UNMAP records and
legacy offset zero. It checks every supervisor RAM PTE, rejects executable
or partial mappings, and never accepts a BAR or ring offset. VM callbacks
live in the kernel. Client close removes its original area; inherited or
split aliases keep the client and backing alive until their references end.
The mapper never follows an exited process's stale address-space pointer.
Mesa contexts on one device share this mapping and unmap it once at the
last context's destruction. Legacy PIO providers can still refuse mapping;
a real mapping/allocation failure ends context creation.

Since fx-chromefin Part 14 (accepted by the lead in Part 15, 2026-12-22), a
client the kernel retires while its process lives (a recovery or mode stop,
`drm_close_excluded`) no longer loses its original area: close revokes the
intact view to zeroed pages allocated at MAP (one per SAREA page, 8 KiB per
map), so the live process does not fault on the lock word or the driver
area. The record and its pages live until the view's last reference (the
process's UNMAP through a later record of the same service, or its exit), as
Linux v6.1.100 `ttm_bo_vm_dummy_page` (`ttm_bo_vm.c:289-338`) and
`drm_vm_shm_close` (`drm_vm.c:230-283`) do. Aliases still keep close busy.
Since Part 16 the UNMAP of a context destroyed while its device was lost is
queued by the loader and sent through the process's next live client (the
next context's device, a reopen, or a device's final close while its client
lives); a process that opens no other client keeps those views (8 KiB each,
one per such destroy) until it exits. Since Part 17 a kept UNMAP is never
sent for an address a live view of the process maps again: the kernel can
run an UNMAP and still answer EACCES (`display_present_drm_control` checks
the lease again after the dispatch), and `uaddr.c` `first_fit` gives the
released address to the next view. A FREEMEM the device sets aside during a
pause or a composed period is sent again after the resume on the same
client, and dropped with its client on a reopen and with the device.
`via_mem_free` (both builds) frees only a block on the caller's own owner
list: a CiukiOS security-model addition (kernel-enforced isolation between clients, lead decision 2026-12-22); Linux via_mm.c has none (v2.6.39, v5.19, v6.1.100). Details: `openchrome-ddx-port.md`, Parts 14 to 17.

The mapped DRI hardware-lock word spans several Mesa ioctls. The copied
ioctl entry saves and restores that word while enforcing its own file and
device exclusion; clearing it after a call breaks Mesa's next batch. Decoder
futex words remain in the shared SAREA. The current XVideo profile has no
libchromeXvMC caller; that conditional userspace port belongs with the DDX
video frontend when it is connected, and no XvMC capability is advertised.

Mesa's existing `dri_platform.c` wait now reaches this owner's
`uc_via_wait_vblank`; `irqEnabled` reflects a successful installed-service
query, including the polled service. Swap interval uses the existing shared
helper. WAIT_VBLANK is `DRM_UNLOCKED`: it holds a file reference while it
sleeps, not the device/engine lock, and keeps its deadline locally. Other
threads can draw during the wait; a close with an active waiter is busy.
The upstream three-second timeout and five-second off delay remain.

The complete Mesa replay checks every executed command word after removing
only upstream NOP and regulator-jump padding. Each AGP run submits 12,002
buffers across six wraps, with both a physical-line model and polling;
the PCI run verifies fallback. The production owner fixture uses the actual
master/module for ring control, PIO/native handover, shared vblank dispatch
and reverse teardown. Kernel-platform and shared-VM models cover pins,
lease checks, AGP ranges, IRQ detach refusal and mapping lifetimes.
Background close removes only the intact original SAREA extent: partial or
inherited aliases retain the client until their VM references end, and a
reused virtual address is never unmapped as though it still held the SAREA.
The final release callback publishes completion before close may free its
kernel mapping record. This applies the Linux 6.1
[reference-lifetime rule](https://www.kernel.org/doc/html/v6.1/core-api/kref.html):
an object stays alive through its last release operation, including work
performed after the count reaches zero.

## fx-chromeops Round 2 offscreen continuation

The master wrapper now includes the complete generated OpenChrome 0.6.0
`via_dri.c` view, using the same generated VIARec as the operational DDX.
This supersedes the earlier statement that it includes the pristine unit
directly; archive/extraction bytes stay unchanged. PATCHES item 33 documents
the aligned offscreen restore, fallible snapshot/map lifetime, bounded
DMA_BLIT/BLIT_SYNC retries and retention of ring-active state after a failed
STOP. No new master/file or public ABI is introduced.

`openchrome_dri_offscreen_test.c` reaches the actual existing master,
Linux 6.1.100 VIA module and independent DMA model from the whole release
save/restore functions. It does not replace DRIScreenInit/XvMC refusal with
a successful fixture callback and does not establish a complete DRI1 screen
or HAVE_DRI VT transaction. The production master/Mesa replay remains a
separate regression. Linux's aborted-blit-as-complete behavior, documented
in section 10a, also remains a qualification constraint: BLIT_SYNC success
by itself is not evidence that an aborted transfer copied the bytes.

Research: the [Linux v6.1.100 VIA source](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c)
was checked online through the connector, including `via_wait_idle` and
`via_cmdbuf_reset`. The latter still emits STOP and waits idle, without a
complete hung-device/display/client restore algorithm. The
[DRM ownership documentation](https://docs.kernel.org/6.1/gpu/drm-internals.html#managing-ownership-of-the-framebuffer-aperture)
and the read-only Resource Kit sections cited above do not supply that
missing device sequence. No recovery or expanded hardware tier is claimed.

## fx-chromeops pinned DDX snapshot backing

The private kernel VIA platform now lends its existing pinned runs to the
DDX's DMA snapshots, with exact size/provenance and the captured display
generation. The DDX never converts an arbitrary kpages pointer to a DMA
address. Outstanding module pins/staging, loss, quarantine, stale ownership
and refused unpin retain the allocation; master stop refuses while any DDX
run remains. The ordinary master allocator cannot free a DDX run. Complete
OpenChrome save/restore functions consume paired shared-server DMA hooks;
CPU-only snapshots keep their original allocator. This closes the backing
provenance gap, not the absent DRI1 screen provider or full XvMC frontend.

The existing master and module remain the sole DRM owner. Complete actual
HAVE_DRI entry-point tests use the shared server's genuine missing-provider
refusal, preserving all engine/front/VT resources before any I/O. Original
Linux aborted-blit completion semantics and full same-owner WGL/DOS
qualification remain open; no hang-reset or board evidence is inferred.

## fx-chromeops shared XvMC resource continuation

The single xddx server now compiles the complete pinned xorg-server 1.7.7
`Xext/xvmc.c` and `hw/xfree86/common/xf86xvmc.c`. Native glue binds an
explicit display-generation authority to the existing XVideo ports and
the shared DIX resources/copied dispatcher. Original context/child reference
counts and all protocol handlers are retained, with checked native resource
reservation, reply rollback and screen teardown. Shared-server sources,
hashes and adaptations are recorded in its UPSTREAM/PATCHES MC1–MC3 and
the OpenChrome design. Positive common-service fixtures model only the DDX
decoder callbacks; they do not supply a successful DRI1 provider.

No VIA master/file/map policy is changed. The actual complete VIA DRI1
screen/VT transaction, checked XvMC device callbacks and secure decoder
frontend still need to bind this service to the existing master and owned
SAREA. The client frontend's raw framebuffer/MMIO mapping contract remains
incompatible with the native authenticated mapper and is not enabled.

## fx-chromeops continuation: borrowed native libdrm transport

The shared libdrm core needs a provider for the existing VIA master before
the complete DRI1 screen can be connected. Bind a generation-authorized,
kernel-only descriptor to that master; never open another module/master.
Keep the master alive until every borrowed descriptor and SAREA view is
returned. A stale generation refuses operations and retirement, retaining
the descriptor and its backing for the owner. Native commands use the actual
upstream ioctl descriptors, argument sizes and module handlers; malformed
directions/sizes must fail before any hardware access. Core commands with no
implementation return errors. Do not claim a DRI1 screen from this transport.

The source contracts are the retained Linux v6.1.100 VIA module and
[DRM primary-file ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
OpenChrome 0.6.0 `via_dri.c`, and the retained libdrm 2.4.110 wrappers.
Compare the actual native descriptor sizes, including pointer-sized fields,
with the upstream table rather than forwarding arbitrary command numbers.
Only the existing SAREA allocation may be mapped by this provider. MMIO,
framebuffer and AGP/ring tokens remain refused; this does not implement the
secure XvMC decoder frontend. The Resource Kit display overview and graphics
compatibility sections supply no substitute VIA reset/rotation algorithms.

## fx-chromeops continuation: positive borrowed DRI screen and VT

The shared server now uses whole pinned X.Org 1.7.7 DRI screen/entity and
context functions, with explicit native owner authority. Its libdrm core
borrows the original master's existing context (one borrower), keeps tags
per descriptor, enumerates DRM_KERNEL_CONTEXT, and uses checked native
lock/unlock operations over the same SAREA word. Native map names describe
only the existing owner maps; naming a framebuffer/register map does not
make it mappable by a client. A sole-module-file check prevents new DDX
attachment while clients already use that allocation. No master, map or
underlying module context is created by the attachment.

The DDX borrows the actual original master results through its generated
VIARec, including the already-running ring and IRQ. Its complete original
DRI1 ScreenInit/FinishScreenInit and EnterVT/LeaveVT/CloseScreen now execute
on this binding in a host fixture. The fixture invokes the original IGA2
save/restore callbacks and restores a guarded offscreen extent through the
whole DMA module. It runs three generations with clean reverse teardown.
FinishScreenInit preserves the borrowed installed IRQ. A fourth generation
refuses IRQ uninstall: the actual CloseScreen returns failure and retains
the DRI info, file and SAREA across clearing the generic transport fault.
Fixture disposal requires an independent module IRQ/engine stop; it is not
a production recovery path.
The shared fixture also covers initialization allocation cuts, absent/stale
authority, nested locks, wrapper restoration and blocked arena destruction.
These are screen/lifetime results; the canonical kernel still nominates the
qualified UMS 2D recipe, and a complete secure Mesa/XvMC-client/WGL/DOS
composition has not been established by this fixture.

The source contracts remain OpenChrome 0.6.0 and Linux v6.1.100. Native lock
semantics were compared online with
[drm_lock.c](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_lock.c)
and the [primary-file contract](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication).
The [pinned DRI source](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c)
controls actual screen ordering. Preserve the existing master's AGP
allocation through DDX close; the original master owns its final release.
The original Linux STOP/idle/reset functions still do not supply a complete
hung-device/client/display restore algorithm. The secure XvMC decoder
frontend, upstream rotation qualification and combined WGL/DOS evidence
remain implementation work, independent of sandbox-only LSan/H1 reruns.

## Canonical DRI binding continuation

The kernel platform lends its original master to the canonical DDX before
PreInit. The master defers IRQ/ring setup to the DDX's complete original
FinishScreenInit, preserving its firmware-snapshot ordering. A live DDX
binding retains the master after a Mesa client closes. Display teardown
closes the DDX and returns the borrowed transport before stopping the
module; live client files, DMA pins or staging refuse retirement first.
Only the exact visible framebuffer allocation is borrowed for scanout.
Other DDX BOs obtain registry claims before publication, and the existing
Mesa heap planner excludes those claims. The copied Mesa ABI is unchanged.

The combined fixture reached actual Mesa drawing and live-client VT save
on this binding. ASan then found both forward and reverse descriptor-page
array overreads in the retained Linux v6.1.100 `via_map_blit_for_device`
and `via_unmap_blit_from_device` loops when the descriptor count exactly
fills a page. Reverse cleanup also began at the next descriptor for a
nonmultiple count. Guarded bounds/index corrections retain the whole
upstream functions and chain/register order; PATCHES records both original
and corrected paths. Adjacent/exact one- and two-page descriptor counts
have explicit regression fixtures. These corrections are memory-safety
fixes, not a VIA reset algorithm.

Sources: [Linux v6.1.100 VIA module](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c),
[primary-file ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
OpenChrome 0.6.0 and the pinned X.Org 1.7.7 screen lifetime. The online
individual-source endpoint failed; authenticated retained source controls
the exact loops. The full XvMC client/copied decoder boundary, upstream
rotation and whole-device hang recovery are not supplied by these fixes.

The canonical DDX/master composition now also has a host-only explicit XvMC
resource binding. It exercises the real complete VIA context/surface/
subpicture callbacks through the shared copied protocol, including their
allocator/map failures, foreign-client rejection and live-resource retention.
MPEG accesses use the existing checked MMIO service; compose waits preserve
the upstream predicate with bounded failure and retained BO/private state.
The actual client still cannot map MMIO or the framebuffer. This does not
port `viaXvMC.c`/`viaLowLevel.c`/`viaLowLevelPro.c`, supply transactional
failed-destructor cleanup, or establish a usable secure decoder client.
See the actual-resource continuation in openchrome-ddx-port.md and PATCHES
item 36 for the complete evidence boundary. The canonical Mesa fixture's
reverse BLT register-model arithmetic was corrected: unsigned loop indices
must be widened before multiplying by a negative step. The driver stream is
unchanged; its actual live-client VT/ring/SAREA composition now passes.

## Continuation: retained XvMC clients and full-size Mesa layouts

The shared pinned X.Org 1.7.7 MC4 guard now runs the original device
destructors before DIX unlinks their names. Actual VIA compose-timeout
failure retains the child/context records, references and closing client
identity across transport-fault clearing. Its existing private quarantine
and owner stop proof still control retirement. After an independent module
stop, fixture disposal uses ordinary FreeClientResources and the original
callbacks; no manual private-record free is substituted. Completion of a
child is remembered if final context destruction subsequently refuses.
This changes native lifetime glue, not the module's decoder ABI or registers.

The same canonical K8M800 master/DDX fixture now runs actual full Mesa
640x480 drawing and swaps at RGB565/Z16 and XRGB8888/Z24. Its texture extent
follows the production remaining-heap plan after exact DDX claims, rather
than assuming a fixed 1 MiB. Three generations at each depth preserve a
live client across the original VT callbacks and balance reverse teardown.
This closes the earlier small-layout-only evidence limit. Complete secure
XvMC decode, H6 AGP/IRQ, combined WGL/DOS, upstream rotation and whole-device
hang recovery remain independent work; no module/master/map policy changes.

The additional canonical WGL fixture now routes the production WGL frontend
and complete Mesa library through the real copied DRM dispatcher, kernel
unichrome_mesa_drm_driver and native presenter on the same DDX/master. It
executes the original native HC baseline encoder/restore and one-pixel check,
full/window presentation with every copied/clipped pixel checked, native
2D coexistence, live-client VT and busy close over three generations at
16/32 bpp. Prequalified-device and authority inputs are modeled, and no
triangle raster or board qualification is inferred. The real DOS broker
is still absent from the composition; source/client/decoder/recovery and
H6 AGP/IRQ obligations remain as recorded above.

## Continuation: composed DOS handback and H6 module boundary

The canonical existing-master/WGL fixture now composes the actual display,
framebuffer and BIOS broker services with the existing VESA DDX and one
production resource registry. Live client files refuse the display change
before firmware. After client closure the original DDX stops, the broker
claims VGA exclusively for mode 13h, and native restart is refused while
the claims remain. Actual mode readback and framebuffer publication return
a new generation; the next canonical DDX/WGL iteration uses it. Three
generations at both 16/32 bpp preserve the system's original reservations.
The BIOS/CPU and physical hardware are host models. This does not retain a
live WGL context across DOS or qualify a board.

The Linux v6.1.100 [VIA PCI table](https://github.com/gregkh/linux/blob/v6.1.100/include/drm/drm_pciids.h#L771)
does not contain OpenChrome's H6 VX800/855/900 IDs 1122/5122/7122. The real
module-create fixture now proves refusal before allocations or PCI master
access for all three. Its 3230 VIA_DX9_0 path also explicitly refuses AGP
DMA. Therefore the retained H6 marker correction/register fixture cannot
establish H6 AGP regulator/IRQ qualification; a source-qualified upstream
module for the actual H6 device is missing. No PCI identity or command
grammar is relabeled to conceal that gap. This is negative qualification
evidence, not a feature implementation or new hardware tier.

## Continuation: XvMC owned-storage prerequisite

The canonical existing-master resource fixture now also exercises private
typed, client-owned surface/subpicture copies. The shared server resolves
the original XvMC/DIX child, excludes resource reentry and checks the captured
owner before the VIA callback uses the original BO layouts. Complete 0.6.0
client MPEG and normal/Pro HQV wait functions run with checked transport and
bounded monotonic polling before CPU access. Bounds exclude allocator padding;
failed owner/map/wait/error/deadline checks retain resources and private VT
quarantine. Both desktop depths and repeated generations pass the fixture.
The production mapper still exposes no raw MMIO/framebuffer/AGP map, and no
decoder packet is submitted by this new storage path. It is not the complete
`chromeXvMC`/`chromeXvMCPro` client binding. The source pins, exact functions,
additional DRM-source audit and remaining H6/rotation/recovery boundaries
are recorded in openchrome-ddx-port.md and the continuation report.

## Continuation: native MPEG frame and PM800 lifecycle

The private frame binding now ports complete original OpenChrome 0.6.0
begin/slice/flush/sync functions and both MPEG packet encoders, on the same
actual master/module. Shared XvMC resolves all owned target/past/future IDs
under one parent and native resource exclusion. Exact original `useAGP`
selection, original EXA fences, MPEG/HQV waits, copied ioctls and retained
quarantine control the transaction. K8M800 normal PCI and actual-ID PM800
Pro AGP host compositions run at 16/32 bpp over three generations, including
real Mesa drawing/VT and reverse teardown. The regulator model executes
counted header-5/6 register payloads; MPEG pixels remain unmodeled. The full
application/Xlib frontend and complete low-level libraries remain open.

The borrowed transport now supplies the original DDX's IRQ-by-BDF request
against its existing owner's exact PCI identity and routed/polled service.
Negative IRQs refuse before platform dispatch. Completed asynchronous DMA
cleanup is polled through the module's existing bounded work service before
retirement statistics are examined; hardware completion alone cannot free
still-pinned pages. The Linux v6.1.100 primary references and exact additional
H6-source findings are in the OpenChrome design and UPSTREAM/PATCHES records.
No PCI table, command grammar, public ABI or missing recovery result changes.

## Part 2: copied subpicture clear and composition

The native resource boundary now also binds complete pinned 0.6.0 client
`XvMCClearSubpicture`/`XvMCCompositeSubpicture`, its clipping helper and both
whole `viaBlit` definitions. Clear submits original eight-bit packets through
the same actual master/module, then completes the existing marker and real
decoder/HQV waits. Composite borrows only the resolved BO, copies a checked
staged IA44/AI44 image and completes the WC barrier. Shared backing validation
preserves the original allocation pitch for smaller subpictures. The design
and import's PATCHES item 40 record source URLs/hashes and bounds/UB changes.

Canonical normal PCI K8M800 and Pro AGP PM800 models check every clipped
clear/composite pixel at 16/32 desktop bpp, with independent packet/rectangle
oracles, source exact-end/padding, short extremes, ownership/type/map/OOM and
wait/submission retention. The physical model dispatches real PCI writes and
executed AGP packets through the same H2 effects, including eight-bit mode.
This is subpicture pixel evidence, not MPEG decoded pixels or full frontend
admission. Rotation, whole hang recovery, positive H6 and live-context DOS
handback remain open; no missing provider returns fabricated success.

## Part 3: original subpicture palette and blend transport

The private native resource binding now also executes complete pinned 0.6.0
palette, Blend/Blend2 and status functions. Both complete original
viaVideoSubPictureLocked encoders reach the same borrowed master/module,
normal PCI header-1 and Pro AGP header-6 with the original secondary-HQV
offsets. Original wait flags, EXA fences and complete MPEG/HQV waits control
completion. An empty normal PCI flush cannot consume a pending MPEG wait.
Pro's original syncDMA edge requires a real checked native idle callback.

Canonical actual-ID K8M800/PM800 fixtures at both desktop depths compare
palette/control/address words and every original YV12/NV12 plane-copy byte.
Typed mixed children require one original parent and owner. Native deferred
associations use DIX names; successful retirement clears them before reuse,
while failed BO release retains them. Successful BeginSurface clears its
original target association after the synchronous frame completes. Allocation,
ownership and submission refusal retain backing/quarantine. Status publishes
actual SAREA state only after the outer owner check. This adds neither a raw
client map nor a second master/public ABI. Exact functions, hashes, primary
source links and bounds/UB adaptations are in the OpenChrome design and
UPSTREAM/PATCHES 41. Complete application frontend/PutSurface, decoded pixels,
rotation, hang recovery, positive H6 and live-context DOS remain open.

## Part 4: original native XvMC presentation

The private native boundary now runs complete original OpenChrome 0.6.0
PutSurface/hide and context query/set/get attribute functions, complete
normal/Pro flip encoders and whole Pro HQV shadow helpers on the same
master/module. Actual typed surface/subpicture/context access, BO claims,
original waits and shared XVideo provide the storage/ownership boundary.
No raw client map, new master or public ABI is introduced. Exact source
URLs/hashes/functions and integer/lifetime adaptations are in the OpenChrome
design and UPSTREAM/PATCHES 42. Original DDX attribute callback errors are
propagated; failed submissions retain DIX/BO/client/quarantine state.

Canonical actual-ID K8M800/PM800 at both desktop depths exercise overlay/hide,
attributes, SAREA and original plane words, with repeated generations,
OOM/identity/stale/bounds refusal and failure retention. The model supplies
HQV status, not decoded pixels or overlay rasterization. Separate literal
normal/Pro packet tests preserve all field/progressive, triple-buffer and
deblock behavior. The full application/Xlib/DRI/drawable bridge, remaining
low-level services, MPEG data path, rotation, whole hang recovery, positive
H6 and live-context DOS remain incomplete. No hardware tier is promoted.

The continuation also retains whole original descriptor setup/release and
matrix-loading helpers. Descriptor records come from the actual adaptor,
with per-request owned names and complete allocation-failure cleanup;
normal/Pro matrix loading uses the same encoder's private context and
original loaded flags. These change no master, file, map or module policy.
See OpenChrome PATCHES 42 for the exact functions and literal/OOM oracles.

## Part 5: retained native decoder matrices

Actual native XvMC contexts now retain the original four quantizer tables
between synchronous frames. Whole pinned 0.6.0 defaults/load functions and
the unchanged normal/Pro BeginPicture encoders supply their contents and
packet behavior. An explicit typed-context load changes CPU state only;
the next frame rehydrates its temporary encoder and invalidates the original
luma loaded flags after decoder ownership was relinquished. Inline updates
and target metadata publish after the shared final client/VT/owner check.
Late authority refusal retains old context state even when the real module
has already completed the new batch. Failed waits/submissions retain the
existing quarantine and backing. No module/master/file/map policy changes.

Source contracts and hashes are OpenChrome PATCHES 43 / UPSTREAM and
openchrome-ddx-port.md Part 5. Canonical K8M800/PM800 16/32-bpp fixtures
check selective loads, actual module words, context alternation, child-held
parent state, name reuse, VT persistence and allocation/authority/transport
refusal. The full application/Xlib/DRI/drawable bridge and decoded pixels
are still incomplete. Rotation, complete hung-device recovery, positive H6
and live-context DOS handback remain independent implementation gaps.

## Part 6: frontend CPU publication after owner checks

The actual native palette, blend association, attributes and presentation
adapters now stage inline CPU metadata until the shared final client/VT/
owner/fault check passes. Mixed typed children borrow one original context
under the same resource exclusion through commit. The whole original 0.6.0
frontend functions, normal/Pro packet encoders, actual master and module
remain unchanged. Host fixtures inject final authority refusal after real
module/overlay completion and check retained metadata, backing and retry;
they do not roll back completed hardware/SAREA effects or supply recovery.
Source URL/hash and the platform adaptation are OpenChrome PATCHES 44 and
openchrome-ddx-port.md Part 6. No module/master/file/map or public ABI change.
The full application frontend and rotation/hang/H6/live-context DOS paths
remain incomplete.

## Part 7: media application ownership

The same master serves a copied native application channel under the
existing authenticated logical DRM file. Each file owns its DIX identity
and local names. Original XvMC discovery/lifecycle handlers, decoder
functions and video callbacks supply the work. Only staged records/payloads
cross the boundary; private creation replies and device maps stay private.
Failed retirement retains client/resources and blocks display teardown
before resident/VGA changes. Window presentation consumes the actual shared
drawable's locked clip snapshot; fullscreen lease authority is captured at
OPEN. A media-only OPEN claims no Mesa planes/heap; requests still hold the
ordinary fbdev presenter. Normal clients retain their original reservation.

Fragmentation exposed the DRI1 allocator's missing leading alignment gap.
The complete generated allocator now reserves it before publishing the
logical interval. Last-session close returns the original video cache
through complete StopVideo/destruction, retaining failed BOs and remembering
successful frees. This is allocation/lifetime glue, with no new registers,
master, module ioctl policy, hardware identity or device algorithm.

OpenChrome PATCHES 45 and its Part 7 design record sources, hashes, ABI/API
changes and evidence. The pinned constructor/server and allocator sources
were rechecked through GitHub against
[DRM primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
and the [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The complete original Xlib/DRI client-library lifecycle, remaining whole
low-level services, MPEG decoded pixels, rotation, hang recovery, positive
H6 and live-context DOS remain incomplete; admission tiers are unchanged.

## Part 8: original client lifetime on the existing master

The whole original OpenChrome 0.6.0 normal/Pro client compositions now include
viaXvMC.c, xf86dri.c, driDrawable.c and both complete low-level libraries.
Their actual constructors/destructors serve copied application contexts and
children. Private Xlib/DRI request bytes borrow this same authenticated
master/context and exact live kernel aliases; they create no second device,
master or application hardware mapping. Original low-level timestamp/Pro
scale storage uses the complete DDX BO allocator with real registry claims.
Original parent references retain library state after name deletion, and
the existing pre-unlink guard retains failed retirement stages and backing.
Native operation/CPU-publication guards remain unchanged.

Exact sources, hashes, platform adaptations, rotation source evidence and
host qualification boundaries are in openchrome-ddx-port.md Part 8 and
OpenChrome UPSTREAM/PATCHES 46. The full client/lifetime source work is
distinct from physical MPEG/overlay qualification. Rotation is closed for
this lane by the directive's source-finding rule, without a local device
implementation or a runtime-support claim. Parallel lanes own H6, hang
recovery and live-context DOS; no module/master ioctl policy changes here.

## Part 9: XF86DRI connection files on the master transport (2026-12-21)

Review r1 finding 4 (`build/codex/evidence/chromefin-review-r1.md`) routes
the original client's XF86DRI requests through the compiled X.Org 1.7.7
`dri.c` functions (openchrome-ddx-port.md Part 9). The master transport
(`via_drm/ddx.c`) therefore serves several files with the Linux v6.1.100
core rules (pinned `third_party/linux-drm-6.1.100`; `drm_context.c` and
`drm_vm.c` from the stable tree, hashes in OpenChrome UPSTREAM
`chromefin_part9_review`):

| Linux v6.1.100 | Transport |
| --- | --- |
| `drm_file_alloc` + `drm_master_open` (`drm_file.c` 162-163, `drm_auth.c` 165-185, 333-352) | The first file opened while no master exists is the master and is authenticated; every other file starts unauthenticated. |
| `drm_getmagic` (`drm_auth.c` 94-112) | The lowest free magic names the file once; the name stays reserved until the file closes. |
| `drm_authmagic` (`drm_auth.c` 114-131), `AUTH_MAGIC` `DRM_MASTER` | Only the master authenticates; a magic authenticates once (`-EINVAL` after). |
| `drm_ioctl_permit` (`drm_ioctl.c` 531-552) with `drm_ioctls[]` (571-644) | `transport_flags`/`transport_permit` for the core ioctls served: `ADD_CTX` `DRM_AUTH\|DRM_ROOT_ONLY`, `RM_CTX`/`MOD_CTX`/`ADD_MAP`/`CONTROL` `DRM_AUTH\|DRM_MASTER\|DRM_ROOT_ONLY`, `IRQ_BUSID` `DRM_MASTER\|DRM_ROOT_ONLY`, `LOCK`/`UNLOCK`/`GET_CTX`/`RES_CTX`/`RM_MAP` `DRM_AUTH`. `CAP_SYS_ADMIN` is the display owner's master file alone. |
| `via_ioctls[]` flags | `uc_via_ioctl_permit` (`module.c`) applies the module's own table to transport files. |
| `drm_legacy_addctx`/`drm_legacy_rmctx` (`drm_context.c` 366-519) | The first context is the owner's; every further context (`DRICreateContext` for an XF86DRI client) comes from `uc_via_context_add`, tagged to its file, and is removed by `RM_CTX` or `uc_via_context_remove`. |
| `drm_file_free` (`drm_file.c` 278-281): `drm_legacy_ctxbitmap_flush`, `drm_master_release` | Closing a file removes its further contexts first, then its magic; a closing master drops the master. A context the module cannot remove keeps the file open. The owner context's file stays open until its context is removed (`-EBUSY`). |
| `drm_mmap_locked` (`drm_vm.c` 534) | A mapping needs an authenticated file. |

`stats.contexts` counts further contexts; every unbind requires it at zero.
`tests/host/openchrome_master_transport_test.c` (authentication and
contexts) and `tests/host/openchrome_platform_test.c` (the real
`via_platform.c` with the real module, master and transport: bind, both
files, magic, refused client `AUTH_MAGIC`/`ADD_CTX`, owner and further
context, DMA allocation and free with wrong generation and size, close
order, stale and real unbind, two cycles) cover these rules.
