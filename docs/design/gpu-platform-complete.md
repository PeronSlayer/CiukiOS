# Shared GPU platform for complete upstream drivers (fx-gpuplat)

Status: round 1, 2026-11-25 (lane 2 of `build/codex/cxhwmatrix-report.md`,
`fx-gpu-platform-complete`). This document is the contract the R300, NV30,
VMware SVGA and i915 lanes build on. Sections marked **Interface** are
published now and stay stable; a lane that needs a change asks for an
amendment here instead of forking the service.

Round 1 delivered: this contract; the audit of the existing DRM layer; the
Mesa 21.3.9 (MG21) Gallium core imported byte for byte with hashes and
notices; a host build of that core with the CiukiOS frontend, the software
winsys and softpipe behind the existing private `cm_*` boundary; host tests.
Kernel services described below are **specified, not implemented** yet
(rounds 2–3).

## 1. Sources

Primary sources read for this document (local copies are the pinned caches
the lead keeps under `build/downloads/`; nothing was taken from memory):

- Mesa 21.3.9: archive `mesa-21.3.9.tar.xz`, SHA-256
  `91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c`, the
  value published in the [21.3.9 release notes](https://docs.mesa3d.org/relnotes/21.3.9.html)
  (checked 2026-11-25). Gallium interfaces: `src/gallium/include/frontend/api.h`
  (`st_api`, `st_manager`, `st_framebuffer_iface`, `st_context_iface`),
  `src/gallium/include/frontend/sw_winsys.h`, `src/gallium/include/pipe/p_screen.h`.
  Frontends compared: `src/gallium/frontends/osmesa/osmesa.c`,
  `src/gallium/frontends/hgl/hgl.c` (Haiku, an OS-specific frontend upstream),
  `src/gallium/frontends/dri/drisw.c`; targets `src/gallium/targets/osmesa/`
  (`target.c`, `meson.build`); winsys `src/gallium/winsys/sw/{null,gdi,hgl}`.
  Hardware winsys the lanes will use: `src/gallium/winsys/radeon/drm/`,
  `src/gallium/winsys/nouveau/drm/`, `src/gallium/winsys/svga/drm/`,
  `src/gallium/winsys/i915/drm/`.
- Linux v6.1 (`build/downloads/batch2/src/linux-6.1`; the lanes pin
  [v6.1.100](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm?h=v6.1.100)):
  `drivers/gpu/drm/drm_ioctl.c`, `drm_file.c`, `drm_drv.c`, `drm_gem.c`,
  `drm_vma_manager.c`, `drm_mm.c`, `drm_prime.c`, `drm_syncobj.c`,
  `drm_vblank.c`, `drm_mode_config.c`, `drm_crtc.c`, `drm_plane.c`,
  `drm_framebuffer.c`, `ttm/` (`ttm_device.c`, `ttm_bo.c`, `ttm_bo_util.c`,
  `ttm_bo_vm.c`, `ttm_tt.c`, `ttm_pool.c`, `ttm_resource.c`,
  `ttm_range_manager.c`, `ttm_sys_manager.c`, `ttm_execbuf_util.c`,
  `ttm_agp_backend.c`), `radeon/` (`r100.c` firmware names 54–58,
  `r300.c` `r300_cs_parse` 1280, `radeon_agp.c` 220, `radeon_gart.c` 331,
  `radeon_irq_kms.c` 309), `vmwgfx/` (`vmwgfx_execbuf.c`,
  `vmwgfx_validation.c`, `vmwgfx_fence.c`, `vmwgfx_ttm_buffer.c`,
  `vmwgfx_kms.c`), `i915/gem/i915_gem_shmem.c`.
- [Linux 6.1 DRM memory management](https://docs.kernel.org/6.1/gpu/drm-mm.html):
  "The DRM core includes two memory managers, namely Translation Table
  Manager (TTM) and Graphics Execution Manager (GEM)"; TTM is "a memory
  manager for accelerator devices with dedicated memory". GEM handles and
  TTM placement are therefore both needed: radeon, nouveau and vmwgfx are
  TTM drivers exposing GEM handles; i915 gen2/gen3 is GEM over shmem pages.
- Microsoft, [Loading an OpenGL installable client driver](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/loading-an-opengl-installable-client-driver):
  the OpenGL runtime asks the adapter which ICD to load, "Loads the OpenGL
  ICD by using the name of the OpenGL ICD" and "Initializes access to the
  OpenGL ICD's functions". Section 7.2 follows this model.
- Windows 98 Resource Kit (private, read-only `build/rskt`), `wrkc24_3.htm`
  line 208: display minidrivers use the DIB engine for everything the
  adapter does not accelerate, "to add hardware acceleration features
  incrementally"; line 212: when a display driver fails to load or
  initialize, Windows 98 uses the generic VGA driver. Bounded failure with
  fallback to VESA/software (section 6) is this rule.

## 2. Audit: how the ten classic ports use the current DRM layer

Prefix `V` = `src/kernel/drivers/video/`, `TP` = `third_party/`. Every
citation was read in this worktree (HEAD `1287ab966`).

### 2.1 What is shared today

Only the dispatcher is shared: `V/drm/drm.h:40-63` (`struct drm_driver`:
`open/close/control/transfer/present/present_plane/poll/present_window/
control_ref/control_out`), `drm_dispatch` and the client lifetime in
`V/drm/drm.c`, the copied transport in `src/kernel/core/render3d_transport.c`
(one copy of the argument in, `control_out` bytes back, after a handler
error too) and the exclusive heap of `render3d_service`
(`V/render3d.h:295-302`). Nothing Linux-shaped lives in `V/drm/`.

### 2.2 Per family

| Family | Callbacks besides open/close/control/transfer/present | Command dispatch | Hardware path and recorded exclusions |
| --- | --- | --- | --- |
| Savage | present_plane, poll, present_window, control_ref (`V/s3savage/savage3d_owner.c:3229`) | switch on `DRM_SAVAGE_BCI_*` (`V/s3savage/mesa_drm.c:554-613`) | fake-DMA BCI over the owner's PIO; the only AGP user (16 MiB texture heap, `savage3d_owner.c:2530-2556`); lifecycle excluded per `TP/linux-savage-drm/UPSTREAM.json` |
| MGA | present_plane, control_out (`V/matrox/mesa_owner.c:127`) | if-chain `DRM_MGA_*` (`V/matrox/mesa_drm.c:254-295`) | primary DMA from pinned contiguous pages (`mesa_owner.c:27-45`); `mga_irq.c` not compiled |
| i810 | present_plane, control_out (`V/i810/mesa_drm.c:242`) | if-chain `DRM_I810_*` | owner's low-priority ring, batch buffers flattened inline, GTT never changed (`V/i810/i8103d_owner.c:148-160`) |
| r128 | control_ref (`V/rage128/mesa_owner.c:129`) | switch `DRM_R128_*` (`V/rage128/mesa_drm.c:233-254`) | CCE ring through a private PCI GART (`ati_pcigart`), forced even on AGP chips (`V/rage128/mesa_cce.c:139-186`) |
| Radeon R100/R200 | control_ref (`V/radeon2d/mesa_owner.c:219`) | switch + private GART write (`V/radeon2d/mesa/verifier.c:350-403`) | CP ring in a private PCI GART; R300/R600 entry points stubbed (`V/radeon2d/mesa/port.c:282-303`) |
| SiS | none (`V/sis/mesa_owner.c:76`) | upstream table `sis_ioctls[]` + private submit | register-pair stream; upstream `sis_mm.c` over a local `drm_mm`/`idr` |
| Mach64 | none (`V/mach64/mesa_owner.c:153`) | upstream table `mach64_ioctls[]` with MASTER/ROOT checks (`V/mach64/mesa/port.c:341-347`) | MMIO pseudo-DMA, ring in host RAM; no IRQ |
| nouveau_vieux | present_plane, poll, control_ref, control_out (`V/nv2d/mesa_owner.c:158`) | upstream table `nouveau_ioctls[]` with v3.3 `drm_ioctl` checks (`V/nv2d/mesa/device.c:172-193`) | real PFIFO channels, push buffers in VRAM, `nouveau_sgdma` GART, polled IRQ (`V/nv2d/mesa/port.c:509-528`); 155 excluded stubs (`V/nv2d/mesa/excluded.c`) |
| tdfx | none (`V/tdfx/mesa_owner.c:172`) | one private submit (`V/tdfx/mesa_drm.c:420`) | command FIFO in VRAM; Linux module supplies only PCI IDs |
| UniChrome | present_plane, control_ref, control_out (`V/unichrome/mesa_owner.c:73`) | if-chain `DRM_VIA_*` (`V/unichrome/mesa_drm.c:190-222`) | register-pair PIO; DMA/AGP ring/IRQ under `#ifndef CIUKI_VIA_DRM_PORT` (`TP/linux-dri1-drm/via/via_dri1.c`) |

### 2.3 Linux services re-implemented in more than one family

| Service | Copies |
| --- | --- |
| `struct drm_device` | 10: `V/s3savage/mesa_drm_port.h:25`, `V/matrox/mesa_drm_port.h:27`, `V/i810/mesa_drm_port.h:18`, `V/rage128/mesa_drm_port.h:34`, `V/radeon2d/mesa/include/ciuki_radeon_linux.h:265`, `V/sis/mesa_linux.h:97`, `V/mach64/mesa/include/ciuki_mach64_linux.h:173`, `V/nv2d/mesa/include/ciuki_nouveau_drm.h:177`, `V/unichrome/mesa_drm_port.h:46`, `src/kernel/drivers/agp/include/ciuki_linux.h:445` |
| `copy_from_user`/`DRM_COPY_*` | savage, r128, radeon, mach64, nouveau, unichrome (separate implementations over `drm_user_copy`) |
| `kmalloc`/`kfree`, locks, `list_head`, `udelay`/`jiffies`, MMIO accessors | in nearly every family header, plus the AGP port |
| `drm_mm` | two hand-written best-fit lists (sis, unichrome) and upstream v3.3 `drm_mm.c` (nouveau) |
| `idr` | sis, unichrome, nouveau |
| `ati_pcigart.c` | two different upstream copies: `TP/linux-dri1-drm/r128/` (v6.1.100, SHA-256 `b065e5ad…`) and `TP/linux-dri1-drm/radeon/` (v4.4, `b08c3be9…`) |
| DMA page allocation | r128 and radeon platform page pools are near-identical (`V/rage128/mesa_platform.c:54-82`, `V/radeon2d/mesa_platform.c:103-142`); nouveau and AGP have their own |
| firmware loading | MGA (built-in ihex), radeon and r128 (separate VFS loaders in their `mesa_platform.c`) |
| `combine()` object linker | duplicated in five `build.py` files (radeon, mach64, nouveau, tdfx, agp) |

Two porting styles coexist: patched upstream (vendored `.c` included into a
family file with `CIUKI_*` guards; savage, mga, i810, r128, sis, via) and
unmodified upstream (a Linux service header plus a build that exports only
the family prefix; radeon, mach64, nouveau, tdfx, agp). Upstream versions
differ: Linux 6.1.100 (savage, mga, i810, r128, sis, via, agp), v6.2 (tdfx),
v4.4 (radeon R100/R200), libdrm-2.4.14 drm.git (mach64), v3.3 (nouveau incl.
its TTM, GEM and `drm_mm`).

### 2.4 Consequences for the new services

1. The new layer is one copy of each Linux service, at **Linux 6.1.100**
   API level, used by every whole-module port from now on. It is a library
   the modules link; it is not a second dispatcher: modules still register
   one `struct drm_driver` with the existing `V/drm/drm.c` (section 4.1).
2. Existing ports keep working unchanged. Each moves onto the shared layer
   only in its own family lane (`fx-legacy-drm-complete`), with its tests;
   there is no flag day and no behaviour change in this lane.
3. nouveau_vieux's TTM/GEM are v3.3 field layouts and cannot back a 6.1.100
   module. Its *service implementations* (polled IRQ inside wait steps, work
   queues, ioremap cookies, heap pre-reservation of the owner's VRAM as
   pinned BOs, `V/nv2d/mesa/device.c:95-118`) are the reference behaviour
   for the 6.1.100 versions. The NV30 lane decides whether NV04–NV2x move to
   the 6.1.100 nouveau with it (section 9).
4. The AGP port is already 6.1.100 but exports only `ciuki_agp_*`
   (`src/kernel/include/ciuki/agp.h:102-114`). TTM's `ttm_agp_backend.c`
   and `radeon_agp.c` call the upstream `agp_*` API; the shared layer
   widens that seam once (section 4.6).

## 3. Registration versus missing feature paths

A whole Linux module contains two kinds of code. **Registration** is how
Linux finds, names and exposes a device; CiukiOS replaces it with its own
mechanism and the module's registration code is not compiled or is stubbed
with a record. **Feature paths** do work the hardware needs; CiukiOS must
provide them, completely, or the module's corresponding upstream feature is
reported unsupported (never emulated by invented register programming).

| Linux mechanism | Kind | CiukiOS provision |
| --- | --- | --- |
| `module_init`, `pci_driver` probe/remove, PCI ID tables | registration | The display registry (`V/registry.c`) binds the family's display owner; the owner nominates the module. The module's probe runs with the owner's `pci_dev` view; it never scans PCI. |
| `drm_dev_alloc/register`, minors, sysfs, debugfs, `drm_fb_helper`/fbdev emulation | registration | `/dev/dri/card0` with `CIUKI_SYS_DEVCTL` and the Win32 `W32_RENDER3D` channel (existing). fbdev emulation is not compiled: the display owner draws the console. |
| `drm_ioctl` (`drm_ioctl_desc`, flags, `_IOC_SIZE` handling, copy in/out) | feature | One shared implementation (4.2), replacing per-family if-chains for new modules. |
| `drm_file` open/postclose, master/authentication | feature | One `drm_file` per CiukiOS client, bound to process, lease token and generation (existing `drm.c`). The lease holder is master; `DRM_AUTH` means "this client's lease". |
| GEM objects, handles, `GEM_CLOSE`, `drm_vma_manager` mmap offsets | feature | 4.3. `GEM_FLINK`/`GEM_OPEN` (global names) refused: no cross-process sharing. |
| TTM (device, BO, placement, `ttm_tt`, pool, resource managers, eviction, moves) | feature | Upstream `drivers/gpu/drm/ttm/*.c` compiled once (4.4). |
| `dma_fence`, `dma_resv`, `drm_syncobj` | feature | Upstream `drivers/dma-buf/dma-fence.c`, `dma-resv.c` compiled once; syncobj when a module's userspace needs it (4.5). |
| AGP (`agp_backend_acquire`, `agp_allocate/bind_memory`, `ttm_agp_backend`) | feature | The existing 6.1.100 agpgart port, seam widened (4.6). |
| PCI(E) GART, `dma_alloc_coherent`, `dma_map_page`, DMA masks | feature | One DMA service over owner page pools (4.6); GART code stays in the module (`radeon_gart.c`, `rv370_pcie_gart_*`). |
| `request_irq`, shared INTx, bottom halves, `drm_vblank` | feature | 4.7; polled fallback is a supported mode, not an error. |
| KMS objects (`drm_mode_config`, CRTC, encoder, connector, plane, framebuffer, atomic helpers) | feature, scope by decision | 4.8: either the module becomes the family's mode provider or its KMS objects are created and never commit. Decision D3. |
| `request_firmware` | feature | One loader from the image (4.9). |
| Power management, runtime PM, `vga_switcheroo`, backlight, hwmon, hotplug polling | feature, later | Compiled as upstream where the module needs them for its own state; system suspend integrates with the power lane (`fx-power-board-qual`). Until then: refusal with a record, never a silent success. |
| Tracepoints, debugfs, `DRM_DEBUG` | registration | Bounded log records (existing `[drm]` style); no unbounded logging on frame paths. |
| `vgaarb`, `drm_aperture` (firmware framebuffer takeover) | feature | Replaced by the display owner/VESA handoff of `fbdev` (one display owner); the module never removes the firmware framebuffer itself. |

## 4. Kernel services (Interface; implementation rounds 2–3)

### 4.1 Module registration

A whole Linux module is linked into the kernel image as one combined object
(the existing unmodified-upstream style: upstream `.c` files compiled
unchanged against the shared Linux headers, only the family prefix
exported; the duplicated `combine()` becomes one helper,
`scripts/linuxdrm_combine.py`, in round 2). It registers:

```c
/* src/kernel/drivers/video/linuxdrm/linuxdrm.h (round 2) */
struct linuxdrm_module {
    const char *name;                       /* "radeon", "nouveau", "vmwgfx", "i915" */
    uint32_t family;                        /* ciuki_drm_info.driver, CG_FAMILY_* */
    const struct drm_driver_linux *driver;  /* the module's own struct drm_driver (6.1.100) */
    const char *const *firmware;            /* names the module requests, for the image manifest */
    uint32_t services;                      /* LINUXDRM_SVC_* bits it needs: TTM, AGP, IRQ, VBLANK, KMS */
};
int linuxdrm_bind(const struct linuxdrm_module *, struct render3d_service *, const struct linuxdrm_owner *);
extern const struct drm_driver linuxdrm_ciuki_driver; /* the one V/drm/drm.h adapter */
```

`struct drm_driver_linux` is upstream's `struct drm_driver` renamed by the
shared headers (CiukiOS already owns the name `drm_driver` in `V/drm/drm.h`).
`linuxdrm_owner` gives the module the owner's PCI identity, BAR mappings,
the VRAM range the owner reserved for 3D (its exclusive heap), IRQ line and
quarantine hook. `linuxdrm_ciuki_driver` implements the existing
`V/drm/drm.h` callbacks once for every whole module: `open` → `drm_open`
semantics, `control_ref` → 4.2, `close` → `postclose` + GEM handle release
+ fence wait, `present`/`present_window` → 4.8, `poll` → fence/IRQ
progress. The existing service rules (reservation, lease generation,
lifetime exclusion, `drm_transactions`, quarantine) apply unchanged.

### 4.2 Ioctl dispatch

`CONTROL_REF` with a `ciuki_drm_ioctl_ref` (already in `abi.h`, argument at
most `CIUKI_DRM_IOCTL_ARGUMENT_MAX` = 4096 bytes) carries the upstream ioctl
number in `resource`. The shared dispatcher reproduces Linux 6.1.100
`drm_ioctl` (`drivers/gpu/drm/drm_ioctl.c`): core table for
`DRM_COMMAND_BASE` below, module table above; `_IOC_SIZE` zero-extension
and truncation; flag checks (`DRM_AUTH`, `DRM_MASTER`, `DRM_RENDER_ALLOW`;
`DRM_ROOT_ONLY` refused for clients); the argument copied once in, the
handler run in the caller's thread under the render3d reservation, the
`_IOC_OUT` bytes copied back also after a handler error. User pointers
inside arguments (CS chunks, relocation arrays) are read only through
`drm_user_copy` at the handler's own `copy_from_user` call sites. Core
ioctls provided: `VERSION`, `GET_CAP`, `SET_CLIENT_CAP`, `GEM_CLOSE`,
`PRIME_*` (refused, `-EOPNOTSUPP`), `SYNCOBJ_*` (when 4.5 provides it),
`MODE_*` (only as decision D3 allows). The private CiukiOS commands of the
classic ports keep their numbers; new modules add none.

### 4.3 GEM objects and client mappings

Upstream `drm_gem.c` and `drm_vma_manager.c` (6.1.100) run unchanged:
handles are per client, object lifetime is the kref of the upstream object,
`postclose` releases every handle of a dead client (the existing reap).

Mapping is the security boundary and the one place CiukiOS must decide how
Linux's `mmap` of a BO is provided (decision D2). Proposed rule:

- **System/GTT BOs** (TTM `TTM_PL_SYSTEM`/`TTM_PL_TT`, i915 shmem): the
  kernel maps the BO's own pages into the client's address space, read/write
  as the BO's flags allow, never executable, unmapped on handle close, on
  lease revoke and on eviction (TTM's `ttm_bo_unmap_virtual`). These are RAM
  pages the kernel allocated for this client; no physical address, MMIO or
  DMA authority reaches the client. The GPU reads them only through GART
  entries the module writes for this client's BOs.
- **VRAM BOs**: no client mapping of the PCI aperture. A map request
  returns a RAM shadow; the unmap (or the next CS naming the BO) copies the
  dirty ranges in with the CPU or a module blit. This is today's
  `cm_device` model (`sdk/mesa/device.c`, touched granules) applied to BOs.
  Modules that require persistent coherent VRAM maps report the feature
  unsupported for that path.
- Command streams are never executed from client-mapped memory before
  verification: radeon's CS ioctl copies every chunk into kernel memory
  (`radeon/radeon_cs.c:350-355`) and `r300_cs_parse` validates them
  (`radeon/r300.c:1280`);
  vmwgfx validates every SVGA3D command (`vmwgfx_execbuf.c`,
  `vmwgfx_validation.c`). Families whose upstream kernel has no verifier
  (nouveau pre-NV50 pushbufs, i915 gen2/gen3 batches) are a per-lane
  security decision (D5), not a property this layer can supply.

### 4.4 TTM

Upstream `drivers/gpu/drm/ttm/*.c` 6.1.100, compiled once. CiukiOS supplies
the memory types: `TTM_PL_VRAM` is a range manager (`ttm_range_manager.c`)
over exactly the owner's reserved 3D heap (`render3d_service.heap_first ..
heap_end`); scanout, cursor, firmware and 2D reservations stay outside, as
today. `TTM_PL_TT` uses `ttm_pool.c` with pages from the DMA service (4.6)
and the module's GART or `ttm_agp_backend.c`. Eviction and moves are
upstream (CPU copy or the module's blit). The global page limit
(`ttm_global` / pool shrinker) is set from the measured RAM budget of the
hardware baseline, not a guess; until measured, the TT pool is capped at the
current render3d resident ledger (32 MiB, `render3d-hardware-integration.md`).

### 4.5 Fences and waits

`dma-fence.c` and `dma-resv.c` 6.1.100 compiled once, with the module's
fence ops (`radeon_fence.c`, `nouveau_fence.c`, `vmwgfx_fence.c`). Every
wait is bounded: `dma_fence_wait_timeout` maps to a CiukiOS wait with the
module's timeout; expiry runs the module's lockup path (`radeon_gpu_reset`
etc.) only if the family lane admitted it, otherwise it quarantines the
service (existing `render3d_device_lost`), retains the client's resources
and fails the request with `-EBUSY`/`-ETIMEDOUT`. No new panic path:
upstream `BUG_ON`/`WARN_ON` map to quarantine plus a record. RCU (used by
`dma_fence_get_rcu`) is provided as the single-CPU kernel's trivial grace
period, documented as such.

### 4.6 DMA, GART and AGP

- One DMA service: `dma_alloc_coherent`, `dma_map_page`/`dma_map_sg`,
  `dma_set_mask`, backed by the owner page pools now duplicated in r128 and
  radeon platforms; 32-bit bus addresses; bounded per device.
- GART programming stays in the module (`radeon_gart.c`, rv370 PCIE GART,
  `nouveau_sgdma.c`, i915 GGTT via `drivers/char/agp/intel-gtt.c`).
- AGP: the existing 6.1.100 agpgart port (`src/kernel/drivers/agp/`) gains
  the upstream `agp_*` entry points that `ttm_agp_backend.c` and
  `radeon_agp.c` call, serialized with the Savage user through the same
  bridge ownership. Today's `ciuki_agp_drm_*` API stays for the classic
  ports.

### 4.7 IRQ and vblank

`request_irq` registers the module's handler on the owner's PCI INTx line
through the kernel IRQ framework (shared lines chained, storm guard as for
other PCI drivers: a line that keeps asserting without the module claiming
it is masked and the service falls back to polling, with a record).
Polled mode is a full mode: `dma_fence` signalling and vblank counters are
advanced from the wait loop and the display worker poll (nouveau_vieux's
proven pattern). `drm_vblank.c` runs upstream for modules with KMS
objects; `DRM_IOCTL_WAIT_VBLANK` with a timeout is bounded.

### 4.8 KMS objects and the display owner

Rule: one display owner. Exactly one component programs CRTCs, PLLs and
scanout addresses of a device at a time, and DOS sessions get the VGA
state back through that owner (`fbdev` handoff). Two ways to respect it,
decision D3:

- **(a) KMS module as the family's mode provider.** The module's KMS
  (`radeon_display.c`/atombios or legacy CRTC code, `nouveau` display,
  `vmwgfx_ldu/stdu`, i915 display) becomes the family's native mode
  provider in `V/registry.c`; the family's X.Org DDX runs in its KMS path
  (`xf86-video-ati` `radeon_kms.c`, nouveau DDX (KMS-only), vmware DDX's
  vmwgfx path, intel DDX UXA). VGA/DOS restore uses the module's own
  suspend/restore of display state plus the VGA BIOS mode set, tested per
  family. This is how Linux/X.Org supports these chips after 2010.
- **(b) KMS objects created, never committed.** The module initializes
  its mode objects (needed by its CS checker and fence code) but no
  modeset, fbdev or page flip runs; the existing native/DDX owner keeps
  scanout and presents rendered frames by a GPU blit into its scanout
  surface. Lower risk for the boot/DOS path, but upstream probe does more
  than create objects: `radeon_modeset_init` creates the CRTCs, starts
  hotplug detection and the fbdev console (`radeon/radeon_display.c:1625-1647`:
  `radeon_crtc_init`, `radeon_hpd_init`, `radeon_fbdev_init`,
  `drm_kms_helper_poll_init`), so (b) needs those calls excluded and the
  remaining probe audited per family.

Presentation for whole modules uses the existing `present` callbacks: a
blit from the client's back BO into the owner's scanout region (or the
window's GPU region for `present_window`) through the module's 2D/3D
engine under the same lease checks as today.

### 4.9 Firmware

`request_firmware(name)` loads `C:\WINDOWS\SYSTEM\CIUKI\FIRMWARE\<name>`
(path proposal) from the image's read-only system directory, through the
same VFS call radeon and r128 already use, with the SHA-256 recorded in the
image manifest from `third_party/linux-firmware` (for R300/R420:
`radeon/R300_cp.bin`, `radeon/R420_cp.bin`, `radeon/RS690_cp.bin` named in
`radeon/r100.c:54-58`). A missing or mismatching blob fails the module's
init, which keeps the 2D owner and refuses 3D with a record.

## 5. Shared Linux headers and objects

`src/kernel/drivers/video/linuxdrm/include/` holds the only copy of the
Linux 6.1.100 service headers new modules compile against (`linux/*.h`,
`drm/*.h`, `asm/*.h` subsets), generated from the pinned tree where the
header is pure declarations and written as CiukiOS glue where it is
implementation (`spinlock`, `mutex`, `ww_mutex` (dma_resv), `wait_event`,
`workqueue`, `jiffies`, `ioremap`, `readl/writel`). Library code Linux
modules call is compiled from upstream once: `lib/idr.c`, `lib/xarray.c`,
`lib/rbtree.c`, `lib/interval_tree.c` (for `drm_mm`), `drm_mm.c`,
`drm_gem.c`, `drm_vma_manager.c`, `ttm/*.c`, `dma-buf/dma-fence.c`,
`dma-resv.c`. Round 2 ports Linux 6.1's KUnit tests for these
(`drivers/gpu/drm/tests/drm_mm_test.c` and friends) as host tests.

## 6. Ownership, quarantine and failure

The whole-module layer adds no new authority and no new panic path:

- A module is entered only through the bound display owner's render3d
  service, under its reservation, live lease and frame exclusion
  (`V/render3d.h:295-340`: `admission`, `quarantined`, `drm_exclusive`,
  `drm_users`, `close_refused`, `faulted`).
- Lease revoke, mode change and DOS entry: new submissions are refused,
  outstanding fences are waited (bounded), client mappings are revoked,
  VRAM BOs are evicted or retained per TTM; only then does the owner
  restore the mode. A failed idle quarantines the service, retains the
  resources and keeps the 2D owner, as `drm.c` does today.
- Init failure at any step (firmware, IRQ, GART, AGP, TTM, ring test) keeps
  the native 2D owner, or VESA/software where that owner itself failed
  (RSKT `wrkc24_3.htm:212`), and reports the reason through the existing
  hardware self-test records. Software GL remains available.
- Upstream `BUG()` is never reached as a panic: the shared headers define it
  as a quarantine of the service plus a record, and the module's request
  returns an error.

## 7. Gallium integration (Interface)

### 7.1 Composition of the MG21 core

The core is exactly the static link closure of Mesa 21.3.9's OSMesa target
(`src/gallium/targets/osmesa/meson.build`: `libosmesa_st`,
`libglapi_static`, `libmesa_gallium`, `libgallium`, `libws_null`, softpipe
and the libraries they link): `libmesa_util`, `libmesa_format`,
`libcompiler`, `libnir` (with the SPIR-V reader), `libglcpp`, `libglsl`,
`libglapi_static`, `libmesa_common`, `libmesa_sse41`, `libmesa_gallium`
(state tracker), `libgallium` (auxiliary: draw, tgsi, cso, util, translate,
nir-to-tgsi), `libws_null`, `libsoftpipe`, `libosmesa_st`: 826 translation
units, 49 generators.

`sdk/gallium/derive_manifest.py` takes this list from a meson build of the
pinned tree (`compile_commands.json`, `build.ninja` generator edges,
`ninja -t deps`) and writes `sdk/gallium/manifest.json`; the recipe
`sdk/gallium/build.py` compiles from the manifest without meson,
configure probes or target executables, as the classic recipe does. The
vendored subset (`third_party/mesa-21.3.9`, 1584 files, 31 MB) is every
file those units compile or include and every generator input.
Generators are upstream Python with Mako (`third_party/python-mako`: Mako
1.4.3, MarkupSafe 3.0.4, PyPI archives hash-checked), bison and flex; their
outputs equal the meson build's byte for byte apart from the spelling of
the source path (host test `--oracle`).

Lanes add their driver and winsys libraries the same way (re-run the
oracle with `-Dgallium-drivers=swrast,r300` etc., re-derive, re-vendor);
the shared core entries do not change.

### 7.2 Module boundary and loading

The Gallium core and the classic Mesa 7.11.2 core define the same symbols
(`_mesa_*`, `_glapi_*`, `gl*` entry points). They cannot share one
library. Interface:

- The Gallium build is a **separate module** exporting only the private
  `cm_*` boundary of `sdk/mesa/ciuki_mesa.h`, unchanged. Host form:
  `libciuki-gallium.so`, linked with a version script exporting exactly
  the 11 `cm_*` functions (checked by the host test). CiukiOS form (round
  4): a PE DLL beside `opengl32.dll` (Win32) and a native shared object or
  static archive for native GL clients.
- `opengl32` selects the module the way the Windows OpenGL runtime selects
  an ICD: the read-only DRM `QUERY` already returns the nominated family
  (`ciuki_drm_info.driver`); families 1–10 use the classic module, the
  Gallium families (`CG_FAMILY_*`, below) the Gallium module, loaded by
  name once per process and resolved through a function table. Only one
  display owner exists per boot, so a process never needs both modules for
  hardware; software GL stays the existing provider unless decision D4
  says otherwise.
- `sdk/mesa/device.c` (the copied device adapter: lease follow, transfers,
  presents) is platform code and is compiled into both modules. In the
  Gallium module its `cm_drivers[]` registry lists one `cm_driver` per
  Gallium hardware family whose `wire_control` carries the libdrm ioctl
  stream (7.4) as `CONTROL_REF`.
- `sdk/win32/opengl32/mesa_dispatch.inc` caches entry points in statics:
  correct while one module serves a process, which the rule above
  guarantees.

### 7.3 Frontend and family seam

`sdk/gallium/frontend.c` implements `cm_*` on the st_api like the upstream
OSMesa, hgl and drisw frontends: one `st_manager` per `pipe_screen`, one
screen per (family, device); one `st_framebuffer_iface` per context sized by
its `cm_display`, whose `validate()` creates the attachments st/mesa asks
for and whose `flush_front()` presents the front buffer; swap flushes with
`ST_FLUSH_FRONT`, presents the back buffer and copies it into the front
buffer (WGL `SwapBuffers` exchanges them). `cm_create` returns its context
current, as the classic loader does.

Interface (`sdk/gallium/ciuki_gallium.h`):

```c
struct cg_family {
    uint32_t id;
    const char *name;
    struct pipe_screen *(*screen_create)(const struct cm_display *);
    int (*present)(const struct cm_display *, struct pipe_screen *, struct pipe_context *,
                   struct pipe_resource *color);
};
#define CG_FAMILY_R300     11u      /* reserved */
#define CG_FAMILY_NV30     12u      /* reserved */
#define CG_FAMILY_SVGA     13u      /* reserved */
#define CG_FAMILY_I915     14u      /* reserved, Gallium gen3 */
#define CG_FAMILY_SOFTPIPE 0x8001u  /* never reported by the kernel */
```

A hardware family's `screen_create` opens the libdrm personality on the
display's device (`display->opaque` is the `cm_device`) and calls the
upstream winsys constructor unchanged (`radeon_drm_winsys_create`,
`nouveau_drm_screen_create`, `svga_drm_winsys_screen_create`,
`i915_drm_winsys_create`). Its `present` blits `color` into the display's
shared/scanout BO with `pipe->blit` and asks the kernel to present (4.8).
The software family's `present` is the drisw path:
`screen->flush_frontbuffer` → `displaytarget_display` → copy into the
display plane (`framebuffer + front`, `color_pitch`, XRGB8888 or RGB565,
bounds-checked against `framebuffer_bytes`).

### 7.4 libdrm personality

The Gallium module carries the one libdrm personality of
`sdk/mesa/dri_platform.c`, extended to the subset the MG21 winsys call:
`drmIoctl`, `drmCommandNone/Read/Write/WriteRead`, `drmGetVersion`,
`drmFreeVersion`, `drmGetCap`, `drmSetClientCap`, `drmPrimeHandleToFD`
and `drmPrimeFDToHandle` (refused), `drmSyncobj*` (when 4.5 adds syncobj),
plus the family libraries the MG21 winsys link (Mesa 21.3.9
`meson.build:1595-1598` and the winsys `meson.build` files): `libdrm_radeon`
≥ 2.4.71 for the radeon winsys and r300 (its `radeon_surface.h` surface
layout code, `winsys/radeon/drm/radeon_drm_surface.c:29`), `libdrm_nouveau`
≥ 2.4.102 for the nouveau winsys, `libdrm_intel` ≥ 2.4.75 for i915; the
cached libdrm 2.4.110 release satisfies all three and is the proposed pin.
These libraries are compiled from that release unchanged on top of the
personality's `drmIoctl`. Fake fds stay `0x4300 + n` and name only
registered CiukiOS devices. `mmap` of a BO goes through the 4.3 rule.

### 7.5 Software rendering, JIT and executable memory

- softpipe is the MG21 software driver used here: deterministic,
  host-testable, no JIT. llvmpipe needs LLVM (code size, a JIT and
  executable memory on i686) and is out of scope until decision D4.
- `translate_sse` and the x86 runtime assembler
  (`src/gallium/auxiliary/rtasm/`) generate code at run time into memory
  from `u_execmem`; the host profile builds them (`MESA_EXECMEM`). The
  CiukiOS profile must either provide executable allocations to the module
  or build without them (upstream then uses `translate_generic`); decision
  D6.

### 7.6 Build profiles

- **host** (round 1): the oracle's own configuration (Linux, glibc, x86-64,
  ELF TLS), used for host evidence. Adaptations: `PATCHES.md`.
- **ciuki-i686** (round 4): i686 without SSE in the native personality
  (`ciuki-cc` flags), the PE personality like the classic recipe's
  `--pe`. Measured blockers from compiling the glue with `ciuki-cc`
  (round 1): the sysroot has no `<endian.h>` (answered by
  `sdk/gallium/compat/ciuki/endian.h`); `src/util/u_thread.h`, included by
  `glapi/glapi.h` and therefore by every core unit, needs `SIGSYS`,
  `pthread_setname_np` (else a `#warning`, an error under `-Werror`) and
  `pthread_barrier_t`, which newlib declares only with `_POSIX_BARRIERS`.
  The sysroot also ships its own `GL/gl.h` (the native libGL's, without
  `GLclampf`): Mesa's `include/` must come before the sysroot on the
  include path. `winsys_sw.c`, `softpipe.c` and `families.c` already compile
  with `ciuki-cc -Wall -Wextra -Werror`; `frontend.c` stops only on the
  three `u_thread.h` requirements. The profile round decides between
  sysroot additions and Mesa's non-pthread fallbacks, records every define
  the meson configure would have probed, and measures the module's size and
  memory on the baseline profile.

## 8. Evidence

| Piece | Host | QEMU device | Real board / tester log |
| --- | --- | --- | --- |
| MG21 core + frontend + softpipe (round 1) | **done**: vendored hashes, generator equality with meson, exports, rendering cases, ASan/UBSan/LSan | not applicable until the CiukiOS profile exists | not applicable (software) |
| Shared Linux service layer (round 2) | Linux 6.1 KUnit tests ported (drm_mm, GEM handles, ioctl dispatch copy rules, fences) | boot smoke: classic ports unchanged | — |
| TTM/AGP/DMA/IRQ/firmware (round 3) | fixtures as above; AGP against the existing agpgart fixture | `vmware-svga` (refusal without SVGA3D), `ati-vga rv100` 2D only | AGP/IRQ need boards |
| R300/NV30/SVGA/i915 lanes | winsys + module through mocks (packet verifiers replayed, as the classic ports do) | VMware SVGA3D needs a real VMware/eligible host; QEMU has no R300/NV30/i915 3D | one board per family generation + tester logs |

## 9. Decisions needed

- **D1 Gallium module form on CiukiOS**: separate PE DLL loaded by
  `opengl32` per nominated family (proposed, 7.2) versus symbol-prefixed
  static linking of both Mesa cores into `opengl32.dll`.
- **D2 BO mappings**: client mapping of GTT/system BO pages (proposed) versus
  copied transfers for every BO.
- **D3 KMS ownership** per Gallium family: (a) module as mode provider with
  the DDX in its KMS path, or (b) KMS objects never committed.
- **D4 softpipe/llvmpipe**: whether softpipe replaces or joins the existing
  software GL provider (it is much slower than a fixed-function rasterizer
  on a Pentium III but complete to GL 3.3 compat); llvmpipe excluded
  unless LLVM on i686 is approved.
- **D5 families without an upstream verifier** (nouveau pre-NV50 pushbufs,
  i915 gen2/gen3 batches): accept the upstream trust model, or require a
  CiukiOS verifier as the classic tdfx/SiS ports have.
- **D6 executable memory** for `translate_sse`/rtasm in the CiukiOS profile.
- **D7 nouveau**: NV04–NV2x stay on the v3.3 port or move to 6.1.100
  together with NV30/NV40 (one nouveau kernel module per boot).
- **D8 firmware path** in the image (4.9 proposal).

## 10. Round plan of this lane

1. Round 1 (this): contract, audit, MG21 core import and host build, softpipe
   family, host tests.
2. Round 2: `linuxdrm` headers and core services (ioctl dispatch, `drm_file`,
   GEM, `drm_vma_manager`, `drm_mm`, idr/xarray, locks, waits, fences),
   `linuxdrm_ciuki_driver`, one `combine` helper; KUnit-derived host tests;
   libdrm personality subset in the Gallium module; `device.c` in the module.
3. Round 3: TTM, DMA service, AGP seam, IRQ/vblank, firmware loader, with
   fixtures; the first whole module (vmwgfx refusal path in QEMU, then
   radeon) consumes them in its own lane.
4. Round 4: ciuki-i686 and PE profiles of the Gallium core, `opengl32`
   module selection, size/memory measurements on the baseline.

## Amendment requests from fx-nv30 round 2 (2026-11-25; pending this lane and the lead)

Unnumbered so that they do not collide with this lane's own sections 11
(round 2 record) and 12 (round 3 interface) on `wt/gpuplat`; items keep
their numbers 1-9 across the two fx-nv30 lists.

Requested by the NV30 lane under the rule of the introduction; already
applied in `wt/nv30` where noted so its host tests run, to be adopted,
changed or replaced here.

1. **Frontend depth layout** (applied in `sdk/gallium/frontend.c`
   `visual_of`): a 24-bit depth visual takes the first supported of
   `Z24_UNORM_S8_UINT`/`S8_UINT_Z24_UNORM` (`Z24X8`/`X8Z24` without
   stencil), as `frontends/dri/dri_screen.c:184-196, 395-402` does. nv30
   (and r300) support only the S8Z24 layouts; softpipe keeps Z24S8.
2. **Personality requests** (proposed in `sdk/gallium/nouveau/cg_drm.h`,
   implemented in `sdk/gallium/nouveau/drm.c`): Linux DRM ioctls travel as
   `cm_display.ioctl(opaque, request, arg, _IOC_SIZE)` with the unchanged
   request number; three private requests of type `'C'`: MAP/UNMAP of a
   GEM `map_handle` (4.3, D2) and PRESENT of a linear colour BO (4.8). When
   the shared personality of 7.4 lands, `drm.c`'s libdrm functions are
   deleted in its favour.
3. **Device descriptor** (7.4): the nouveau winsys `dup()`s, `fstat()`s and
   `close()`s its descriptor (`nouveau_drm_winsys.c:73`,
   `util/u_hash_table.c:58-90`, `nouveau_screen.c:379`); fake descriptor
   numbers cannot serve it. Host profile: a memfd per display; CiukiOS
   native: `/dev/dri/card0`; the PE profile (round 4) needs CRT descriptors.
4. **Sanitizer exemption** for one function of the shared core
   (`st_translate_program`, an upstream over-read reached by every TGSI
   driver; `sdk/gallium/compat/sanitize-ignorelist.txt`), or the listed
   one-token fix in `third_party/mesa-21.3.9` instead.
5. **Video layer**: the module links `libgalliumvl_stub` (upstream's choice
   for targets without a video front end) because hardware drivers
   reference `vl_*`.

## Amendment requests from fx-nv30 round 3 (2026-11-25; pending this lane and the lead)

6. **Verifier sync service** (4.2/4.3, decision D5): a CiukiOS verifier that
   must read GPU memory (nouveau pre-NV50 fragment programs and index data,
   written by M2MF earlier in the same submission) needs the DRM layer to
   execute the verified prefix of a submission and wait for idle before the
   read (`src/kernel/drivers/video/nv2d/nouveau61/verify.h`
   `nv61_vfy_reader.sync`). Proposed as a generic service of the GEM_PUSHBUF
   path, also usable by an i915 gen2/gen3 verifier.
7. **PCI BAR sizes**: whole modules need `pci_resource_len`
   (nvkm maps all of BAR0 and the NV40 RAMIN BAR). The registry records BAR
   base values only (`core/registry.c` pci_scan); `nv2d/nouveau61_platform.c`
   sizes the owner's BARs itself (decode off, interrupts off). Proposed: size
   every memory BAR once at enumeration and publish the lengths.
8. **Kernel-owned command memory**: the verified copies the GPU executes
   (and, for decision 3 of fx-nv30 section 15.7, copies of fragment programs
   and index data) must live in memory no client can map; TTM kernel BOs of
   the module (`ttm_bo_init_validate` with a kernel-only placement) are the
   expected form once TTM lands.
9. **`drm_gem_ttm_helper.c`** (Linux v6.1.100 `drivers/gpu/drm`, with
   `include/drm/drm_gem_ttm_helper.h`): the nouveau GEM object functions
   and `struct drm_driver` take the addresses of `drm_gem_ttm_vmap`,
   `drm_gem_ttm_vunmap`, `drm_gem_ttm_mmap` and
   `drm_gem_ttm_dumb_map_offset` (`nouveau_gem.c:215-217`,
   `nouveau_drm.c:1269`); a compile probe of the 18 nouveau DRM units
   against this lane's committed rounds 2-3 found every other DRM/TTM/fence
   function they use (fx-nv30 design section 15.6). Proposed: vendor the
   unit once here, next to TTM, for every TTM module.
