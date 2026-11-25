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

Round 2 (2026-11-25, section 11) delivered the shared Linux v6.1.100 layer
`src/kernel/drivers/video/linuxdrm` (DRM core, `drm_file`, ioctl dispatch,
GEM, `drm_vma_manager`, `drm_mm`, idr/xarray, locks, waits, fences, the
CiukiOS adapter `linuxdrm_ciuki_driver`), `scripts/linuxdrm_combine.py`,
the libdrm personality and `sdk/mesa/device.c` in the Gallium module, and
their host tests. TTM, DMA, AGP, IRQ/vblank, firmware and the kernel side
of buffer-object mappings are round 3.

Round 3 (2026-11-25, section 12) delivered, in the same layer: upstream TTM
(every unit of `drivers/gpu/drm/ttm/Makefile` with `CONFIG_AGP`, unchanged),
the page and DMA service (`mem.c`), the AGP seam (`agp.c` over new
`ciuki_agp_user_*` entry points of the agpgart port), interrupts with a
polled mode (`irq.c`, shaped as fx-legacydrm's `dri1_platform`), upstream
`drm_vblank.c` and `drm_vblank_work.c` with kthread workers, the firmware
loader API (`firmware.c`), the layer side of client mappings (the fault
collector driven by upstream `ttm_bo_vm.c`), and their host tests. Section
12 is the interface the lanes switch to; the kernel-side hooks still open
are listed in 12.9.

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
/* src/kernel/drivers/video/linuxdrm/linuxdrm.h (round 2, implemented) */
struct linuxdrm_module {
    const char *name;                       /* "radeon", "nouveau", "vmwgfx", "i915" */
    uint32_t family;                        /* ciuki_drm_info.driver, CG_FAMILY_* */
    const struct drm_driver_linux *driver;  /* the module's own struct drm_driver (6.1.100) */
    const char *const *firmware;            /* names the module requests, for the image manifest */
    uint32_t services;                      /* LINUXDRM_SVC_* bits it needs: TTM, AGP, IRQ, VBLANK, KMS */
    int (*probe)(struct linuxdrm_device *, const struct linuxdrm_owner *);  /* NULL: generic */
    void (*remove)(struct linuxdrm_device *);
};
int linuxdrm_init(const struct linuxdrm_platform *);
int linuxdrm_bind(const struct linuxdrm_module *, const struct linuxdrm_owner *, struct linuxdrm_device **);
int linuxdrm_unbind(struct linuxdrm_device *);
int linuxdrm_open(struct linuxdrm_device *, uint32_t pid, int render, struct linuxdrm_file **);
int linuxdrm_close(struct linuxdrm_file *);
int linuxdrm_ioctl(struct linuxdrm_file *, uint32_t cmd, void *argument, uint32_t argument_bytes,
                   uint32_t argument_address, const struct linuxdrm_user *);
uint32_t linuxdrm_ioctl_out(const struct linuxdrm_device *, uint32_t cmd, uint32_t argument_bytes);
int linuxdrm_poll(struct linuxdrm_device *);
/* src/kernel/drivers/video/linuxdrm/adapter.h: the CiukiOS side */
extern const struct drm_driver linuxdrm_ciuki_driver; /* the one V/drm/drm.h adapter */
int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *); /* service, device, layout, present hooks */
```

**Amendment (round 2).** The round-1 sketch passed the render3d service to
`linuxdrm_bind`. The layer is freestanding Linux-side code and never sees a
CiukiOS framework type, so the service moved to the adapter's owner record
(`linuxdrm_ciuki_register`: service, bound device, the owner's
`ciuki_drm_info` layout and optional present hooks); `linuxdrm_bind` returns
the device. The `struct linuxdrm_module` fields of round 1 keep their order;
`probe`/`remove` are appended (the module's own probe glue, which runs the
upstream `devm_drm_dev_alloc`/`drm_dev_register` unchanged). No lane calls
`linuxdrm_bind` yet (checked in the r300, svga, nv30 and i915 worktrees on
2026-11-25: svga and i915 mirror `linuxdrm_open/close/ioctl`, which are
unchanged). The platform record (`struct linuxdrm_platform`: allocation,
clock, delay, wait step, log, DMA page, client-mapping revoke) and the owner
record (`struct linuxdrm_owner`: PCI identity, BARs and their mappings, IRQ
line, the 3D VRAM range, RAM budget; `size` first, later rounds append)
are in `linuxdrm.h`. A bind that names a service the layer does not provide
yet (`LINUXDRM_SVC_TTM`, `AGP`, `IRQ`, `VBLANK`, `KMS`, `FIRMWARE` in round
2) fails with `-EOPNOTSUPP` and a record, never a partial bind; a DRI1
(`DRIVER_LEGACY`) driver is refused.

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

Round 2 behaviour (host-tested): `DRM_ROOT_ONLY` ioctls answer `-EACCES`
(no client is `capable(CAP_SYS_ADMIN)`); a hole in the core table and an
unknown driver index `-EINVAL`; a foreign ioctl type `-ENOTTY`; `GET_CAP`
reports 0 for `DRM_CAP_PRIME`, `DRM_CAP_SYNCOBJ` and
`DRM_CAP_SYNCOBJ_TIMELINE` (the one change to a core ioctl's answer: the
features are refused); `GEM_FLINK`/`GEM_OPEN` `-EOPNOTSUPP` with nothing
copied back. The argument the transport copied must be exactly
`_IOC_SIZE(cmd)` bytes; upstream `drm_ioctl` then zero-extends or truncates
against the command table and its `copy_to_user` of the reply lands in the
transport's copy (`linuxdrm_ioctl_out`), also after a handler error.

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

The map request itself is a private ioctl of type `'C'` (`CG_DRM_IOCTL_MAP`
/ `UNMAP`, records of `sdk/gallium/cg_drm.h`, as the fx-nv30 lane proposed
them) on the same CONTROL_REF wire. Its kernel side (offset lookup with
`drm_vma_offset_lookup_locked` and `drm_vma_node_is_allowed`, the object's
pages, the client mapping and its revoke through `linuxdrm_platform.unmap`)
needs the page service and lands in round 3, when the three records move
into `abi.h`; until then the request reaches upstream `drm_ioctl`, which
answers a foreign type with `-ENOTTY`.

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
As built in round 3: section 12.2.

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

Execution model as implemented (`include/ciuki_linuxdrm.h`, `port.c`): one
layer operation at a time, entered through a `linuxdrm_*` seam function
that establishes the unwind frame; locks are ownership checks (a
self-deadlock is `BUG()`; ww_mutex is wait-die); `schedule_timeout` ends
when `jiffies` (HZ 1000) has advanced by the timeout, so a wait of n
jiffies lasts more than n-1 and at most n of them, as
`kernel/time/timer.c`; the owner's step runs at every wait point; timers
and work items run at wait points without a held lock and when the
outermost operation leaves; `irq_work` runs as soon as the thread holds no
lock, where `kernel/irq_work.c`'s self-interrupt would be taken (at once,
or at the `spin_unlock_irqrestore` of the fence lock a callback queued it
under; `dma-fence-chain.c` depends on it); RCU callbacks run at the end of
the outermost operation or in `synchronize_rcu`.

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
- As built in round 3: sections 12.3 (DMA/pages) and 12.4 (AGP).

### 4.7 IRQ and vblank

`request_irq` registers the module's handler on the owner's PCI INTx line
through the kernel IRQ framework (shared lines chained, storm guard as for
other PCI drivers: a line that keeps asserting without the module claiming
it is masked and the service falls back to polling, with a record).
Polled mode is a full mode: `dma_fence` signalling and vblank counters are
advanced from the wait loop and the display worker poll (nouveau_vieux's
proven pattern). `drm_vblank.c` runs upstream for modules with KMS
objects; `DRM_IOCTL_WAIT_VBLANK` with a timeout is bounded. As built in
round 3: section 12.5.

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
init, which keeps the 2D owner and refuses 3D with a record. As built in
round 3: section 12.6 (the image's firmware folder is flat today, decision
N6).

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

Round 2 as built: `third_party/linux-drm-6.1.100` holds the 95 upstream
files (archive SHA-256 as kernel.org publishes it, per-file hashes,
notices, `PATCHES.md`: no byte changed); `linuxdrm/include/` 114 `linux/`
and 12 `asm/` one-line headers onto `ciuki_linuxdrm.h`, `generated/autoconf.h`
and the no-op dma_fence tracepoints; the compiled upstream units are
`drm_drv.c drm_file.c drm_ioctl.c drm_auth.c drm_gem.c drm_vma_manager.c
drm_mm.c drm_managed.c drm_print.c dma-fence.c dma-fence-array.c
dma-fence-chain.c dma-fence-unwrap.c dma-resv.c idr.c radix-tree.c
xarray.c rbtree.c` (`interval_tree.c` is not needed: `drm_mm` uses the
`interval_tree_generic.h` template). `scripts/linuxdrm_combine.py` is the
one object linker: `combine()` (the five per-port copies' behaviour),
`combine_library()` (the layer: the `linuxdrm_*` seam keeps its names,
every Linux name moves into the `linuxdrm__` namespace) and
`combine_module()` (a whole module's references renamed the same way; a
module that defines a layer name is refused). The existing ports keep
their own `combine()` until their lanes move (section 2.4).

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

Round 2 as built: the module compiles `sdk/mesa/device.c` unchanged in
behaviour for the classic families and exports its `cm_device_*`
functions (the 17 of `sdk/mesa/device.h`) beside the 11 `cm_*` ones,
because `opengl32` opens devices through them; its device registry and the
families' staging buffer stay local. The module's `cm_drivers[]`
(`sdk/gallium/drm_wire.c`) lists the four reserved hardware families with
one shared wire: CONTROL_REF, `resource` the unchanged Linux request,
a `ciuki_drm_ioctl_ref` naming the caller's argument; a lane adds only its
`cg_family`. `struct cm_driver` gains `buffer_objects` (appended; zero for
every classic family): such a family's kernel layout reports no card heap,
texture heap, AGP heap or aperture, and the device keeps no RAM images and
no upload/span path (a DRI1 device of 1024x768 would otherwise commit about
15 MiB of images that a GEM driver never uses).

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

**Amendment (round 2).** Fake descriptors cannot serve the Gallium winsys:
the radeon, nouveau and svga winsys `dup()` the descriptor, `fstat()` it
and `close()` their duplicate (`radeon_drm_winsys.c:832-848`,
`nouveau_drm_winsys.c:52-75`, `vmw_screen.c:138-153`), and key their
screen tables by `st_dev`/`st_ino`/`st_rdev` (`util/u_hash_table.c:57-90`).
The personality (`sdk/gallium/libdrm.c`, `cg_drm.h`) therefore hands out
real descriptors: `cg_drm_open(display)` opens a file whose identity names
the display (host: `memfd_create`; CiukiOS native: `/dev/dri/card0`, one
display owner per boot; PE profile: round 4), and every duplicate names
the same display. The classic module keeps `0x4300 + n`
(`sdk/mesa/dri_platform.c`). Implemented, with libdrm 2.4.110 `xf86drm.c`
semantics: `drmIoctl` (bounded EINTR/EAGAIN restart),
`drmCommand{None,Read,Write,WriteRead}`, `drmGetVersion`/`drmFreeVersion`,
`drmGetCap`, `drmSetClientCap`, `drmPrime{HandleToFD,FDToHandle}`
(forwarded; the kernel refuses), `drmCloseBufferHandle`, `drmOpen`
(finds nothing: devices are opened only through the GL front end),
`drmClose`, `drmMsg`; the set is what the four winsys and libdrm_radeon,
libdrm_nouveau and libdrm_intel 2.4.110 call (grep of those sources,
2026-11-25). `cg_drm_mmap`/`cg_drm_munmap` replace mmap/munmap in the
upstream units that map buffer objects (`sdk/gallium/drm_platform.h`, a
forced include each lane lists in its PATCHES.md): a DRM descriptor's map
is a `CG_DRM_IOCTL_MAP` request (4.3), every other mapping the C
library's. `CG_DRM_IOCTL_PRESENT` (show a linear colour BO, 4.8) is
reserved with it. Syncobj stays out (no module needs it yet).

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
| Shared Linux service layer (round 2) | **done**: upstream KUnit `drm_mm_test.c` (19/19), `lib/test_xarray.c`, dma-buf selftests unchanged (5 kthread subtests not run); seam, files, ioctl permissions and copy rules, GEM, fences, BUG and hung-wait paths; adapter behind `V/drm/drm.c`; i686 kernel object; ASan/UBSan/LSan and UBSan tiers | boot smoke: classic ports unchanged (the layer is not linked into the kernel until round 3) | — |
| libdrm personality + `device.c` in the module (round 2) | **done**: `-m32` end to end (libdrm → device.c → CONTROL_REF → drm.c → adapter → layer → upstream `drm_ioctl` → test module); module exports; classic `device.c` path (tdfx host test) | after the i686/PE profile (round 4) | — |
| TTM/AGP/DMA/IRQ/firmware (round 3) | **done** (12.10): TTM placement, moves, eviction, pinning, pool caching and shrinker, execbuf/fences/delayed destroy, vmap, faults, limits, `use_dma_alloc`; AGP backend over a GATT fixture and the agpgart port's new scenario; interrupt and polled IRQ with vblank, masking, a timer-driven asynchronous stress, threaded handlers, refused detach, BUG in the handler; firmware API; i686 kernel object | the kernel link with the first module lane: `vmware-svga` (refusal without SVGA3D), `ati-vga rv100` 2D only | AGP (GATT, cache write-back), IRQ routing and PAT need boards |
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

Lead decisions on D1–D8 (2026-11-25 01:29, directive round 2): D1 separate
PE DLL per nominated family; D2 client mapping of GTT/system BO pages; D3
per family following the chosen DDX release (KMS module as mode provider
for xf86-video-intel 2.21.15 and nouveau 1.0.1, KMS objects never committed
for ati 6.14.6 UMS and vmware 13.4.0 where UMS works); D4 softpipe joins
the existing software provider (the faster fixed-function provider stays
the default; softpipe serves GL beyond it, selectable), llvmpipe excluded;
D5 a CiukiOS command verifier built from the upstream command definitions
where upstream has none; D6 executable memory W^X (write, then execute,
never both), generic path when unavailable; D7 NV04–NV2x stay on the v3.3
port, NV30/NV40 on 6.1.100, one nouveau module per boot; D8 accepted.

Round 2 asks the lead to confirm:

- **N1** the `linuxdrm_bind`/`linuxdrm_ciuki_register` split of 4.1
  (interface amendment; no lane calls `linuxdrm_bind` yet).
- **N2** real descriptors instead of `0x4300 + n` in the Gallium module
  (7.4 amendment), adopting fx-nv30's descriptor model and its three
  private requests; nv30's `sdk/gallium/nouveau/{cg_drm.h,drm.c}` are then
  superseded by `sdk/gallium/{cg_drm.h,libdrm.c}` (same names and records).
- **N3** the MAP/UNMAP/PRESENT records move into `abi.h` with their kernel
  side in round 3 (until then `-ENOTTY`).
- **N4** the five dma-buf selftests that race kernel threads stay "not run"
  on the single-threaded layer (the alternative is cooperative kernel
  threads in the layer).
- **N5** global GEM names: this layer refuses `GEM_FLINK`/`GEM_OPEN`
  (section 3); fx-i915's interim DRM core
  (`src/kernel/drivers/video/intel2d/i915/drm.c` in its worktree) accepts a
  name that is opened only in the file that made it. One rule is needed
  before i915 moves onto the layer.

Round 3 asks the lead to decide:

- **N6 firmware location.** 4.9 proposed `C:\WINDOWS\SYSTEM\CIUKI\FIRMWARE`;
  the image already has one firmware folder, `FOLDER_ID_FIRMWARE` =
  `/System/firmware`, flat (`scripts/build_image.py firmware_payloads`:
  destinations are exactly `/System/firmware/<file>`, from
  `assets/firmware/manifest.json` with size and SHA-256), which the classic
  r128/radeon loaders read (`R100_cp.bin` flat). Linux names have a vendor
  directory (`radeon/R300_cp.bin`, `nouveau/...`). Proposal: Linux names map
  to subfolders of that folder (`/System/firmware/radeon/R300_cp.bin`), the
  manifest rule grows to allow one subfolder level, and the kernel loader
  checks size and SHA-256 against a manifest file the image build writes
  into the folder; the classic flat files stay until their lanes move.
- **N7 AGP pages stay write-back.** CiukiOS cannot change the caching of
  linear-map pages (`vmm_cache_alias_ok` refuses mixed aliases), so
  `set_pages_array_wc/uc` change nothing and the AGP seam writes the caches
  back at every bind; a module writing bound pages afterwards must call the
  upstream `flush_agp_cache()` before the device reads them (12.4). The
  alternative is PAT support for direct-map pages in the kernel.
- **N8 upstream AGP rebind behaviour** (12.4): v6.1.100 `ttm_agp_backend.c`
  does not bind an object again after `ttm_agp_unbind` (it keeps `mem`).
  The R300 lane decides whether radeon AGP keeps TT objects bound, avoids
  TT -> SYSTEM moves, or carries a listed upstream patch.
- **N9 polled request_irq on line 0** (12.5): the layer answers success
  and runs the handler at wait steps when the owner has no proven route,
  where Linux would fail `request_irq(0, ...)`. Confirm this deviation
  (the alternative is to fail and keep the module without interrupts,
  which radeon refuses at init).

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

Round 3 also carries the kernel side of `CG_DRM_IOCTL_MAP/UNMAP/PRESENT`
(with the page service and `abi.h` records), the layer's kernel link
(`scripts/build_kernel.py`, with the first module that consumes it) and the
dma-buf/TTM upstream units it needs; round 4 the personality's descriptors
in the PE profile.

Round 3 as delivered (section 12): the layer-side services, their seam and
tests; the layer side of mappings (fault collector). Still open and listed
in 12.9: the kernel's platform hooks that need decisions or other lanes
(IRQ attach after fx-legacydrm merges, firmware after N6, vmap and PAT in
the kernel VM, the MAP/UNMAP/PRESENT kernel side and its `abi.h` records),
and the KMS object core (`LINUXDRM_SVC_KMS`), which the next round brings
with the first KMS module.

## 11. Round 2 record

Files: `src/kernel/drivers/video/linuxdrm/` (`linuxdrm.h` seam, `port.c`
/`port.h` services, `device.c` seam and registration, `excluded.c`
refusals, `adapter.c`/`adapter.h`, `build.py`, `include/`),
`scripts/linuxdrm_combine.py`, `third_party/linux-drm-6.1.100/`,
`sdk/gallium/{cg_drm.h,libdrm.c,drm_wire.c,drm_platform.h}`,
`sdk/gallium/build.py` (glue list, exports), `sdk/mesa/{driver.h,device.c}`
(`buffer_objects`), `tests/host/test_linuxdrm.py` with
`linuxdrm_test.c`, `linuxdrm_adapter_test.c`, `linuxdrm/` (test driver,
runner, KUnit subset), `gallium_libdrm_{test,kernel,device}.c`,
`tests/host/test_gallium_core.py` (exports). Verification:
`build/codex/gpuplat-report.md`, round 2 section.

## 12. Round 3: TTM, DMA, AGP, IRQ/vblank, firmware (Interface)

Everything below is in `src/kernel/drivers/video/linuxdrm/` and compiled
into the same combined object as round 2 (the seam keeps `linuxdrm_*`,
every Linux name is in the `linuxdrm__` namespace). New upstream units
(Linux v6.1.100, byte-identical, `third_party/linux-drm-6.1.100`): `ttm/`
`ttm_tt.c ttm_bo.c ttm_bo_util.c ttm_bo_vm.c ttm_module.c
ttm_execbuf_util.c ttm_range_manager.c ttm_resource.c ttm_pool.c
ttm_device.c ttm_sys_manager.c ttm_agp_backend.c` (the `ttm-y` list of
`drivers/gpu/drm/ttm/Makefile` plus `ttm-$(CONFIG_AGP)`), `drm_vblank.c`,
`drm_vblank_work.c`; headers `include/drm/ttm/*.h`, `drm_vblank_work.h`,
`drm_framebuffer.h`, `drm_modeset_helper_vtables.h`, `drm_sysfs.h`,
`drm_encoder.h`, `drm_fourcc.h`, `uapi/drm/drm_fourcc.h`,
`include/linux/firmware.h`. Configuration adds `CONFIG_DRM_TTM`,
`CONFIG_AGP` and `CONFIG_FW_LOADER`. A module declares the services it uses
(`LINUXDRM_SVC_TTM | AGP | IRQ | VBLANK | FIRMWARE`, `LINUXDRM_SVC_ROUND3`);
a bind naming AGP or FIRMWARE without the platform's seam for them, or
KMS, is refused (`-EOPNOTSUPP`, record).

### 12.1 Platform record (appended to `struct linuxdrm_platform`)

Every new hook is optional; NULL is a bounded refusal with one record.

| Hook | Contract | Kernel implementation (planned with the first module lane, 12.9) |
| --- | --- | --- |
| `dma_alloc_run(ctx, pages, limit, &bus)` / `dma_free_run` | `pages` physically contiguous, pinned, zeroed pages, all below `limit` (the DMA mask), addressed linearly by the kernel; NULL when no such run exists | PMM runs as the r128/radeon pools allocate them (`pmm_alloc_contig`, `pmm_alloc_dma_run` below 16 MiB, `vmm_cache_alias_ok`, `mm_claim(MM_DMA)`, `mm_pin` with the owner's generation) |
| `vmap(ctx, virt[], bus[], count, caching)` / `vunmap` | one kernel mapping of pages from several runs | none yet: needs a page-list mapping primitive in the kernel VM (12.9) |
| `set_caching(ctx, virt, bus, pages, mode)` | x86 `set_pages_array_wc/uc/wb` | none: linear-map pages cannot change caching (N7) |
| `ram_bytes` | `si_meminfo` total RAM | `pmm_total_usable()` pages |
| `irq_attach/irq_detach(ctx, irq)`, `irq_save/irq_restore`, `wake` | 12.5 | after fx-legacydrm merges (12.5 table) |
| `firmware(ctx, name, &data, &bytes, &cookie)` / `firmware_release` | the image's checked copy of a Linux firmware name | after N6 |
| `agp` (`struct linuxdrm_agp`) | 12.4 | the agpgart port's `ciuki_agp_drm_*` and new `ciuki_agp_user_*`, `ciuki_agp_flush` |

`alloc`/`free` and the DMA hooks may be called with interrupts disabled
(from `linuxdrm_irq`); the kernel heap and PMM are IRQ-safe (`kheap.c`
`irq_save`). `alloc` must serve the layer's largest requests (TTM page
arrays, `kvmalloc_array(num_pages, sizeof(void *))`, and page-run
descriptors: up to about 32 KiB for a 4 MiB run), so the kernel's `alloc`
uses `kpages` above `KHEAP_MAX_REQUEST`.

New seam functions: `int linuxdrm_irq(struct linuxdrm_device *)` (12.5),
`unsigned long linuxdrm_shrink(unsigned long pages)` (12.2);
`struct linuxdrm_stats` gains page, interrupt and firmware counters
(appended).

### 12.2 TTM

Upstream TTM runs unchanged. What the layer supplies:

- **Pages**: `alloc_pages(gfp, order)` from the page service (12.3), one
  run per call; `ttm_pool` tries the highest order first and falls back to
  smaller ones as on Linux when a run is refused (`__GFP_NORETRY` orders).
  `struct page` has the upstream fields TTM touches (`private`, `lru`) and
  belongs to its run (consecutive struct pages: `p + i` holds). No page is
  highmem; `kmap*` return the linear address.
- **Budget**: the pages of the layer (TT objects, the pool's cached pages,
  coherent allocations, the dummy read page) are bounded by the bound
  owner's `ram_budget` (doc 4.4; 32 MiB when 0). Beyond it `alloc_pages`
  fails and TTM answers `-ENOMEM`. `si_meminfo` reports the platform's
  RAM (`ram_bytes`), or twice the budget without it, so TTM's own limit
  (half of RAM, `ttm_global_init`) is never below the budget. TTM's
  swap-out to shmem is refused (`shmem_file_setup` answers `-EOPNOTSUPP`):
  the budget, not swap, bounds TT memory; no swap-out runs below TTM's
  limit.
- **Memory types**: the module creates them as upstream drivers do;
  the rule for VRAM is that its range manager covers exactly the owner's
  3D heap (`ttm_range_man_init(bdev, TTM_PL_VRAM, false, vram_bytes >>
  PAGE_SHIFT)`) and its `io_mem_reserve` reports `bus.offset = bar[n] +
  vram_first + (start << PAGE_SHIFT)` (the test module does exactly that).
  CPU moves (`ttm_bo_move_memcpy`) reach VRAM through `ioremap` of the
  owner's BAR mapping (12.3).
- **Caching**: `ttm_pool` keeps write-combined/uncached pages in its
  global pools at free (`ttm_pool_type_give`) and gives them back through
  its shrinker; `linuxdrm_shrink(pages)` runs the registered shrinkers
  (`ttm_pool_shrinker_scan`), for the kernel's memory-pressure path.
- **Work**: TTM's delayed destroy (`bdev->wq`) and the device's delayed
  work run at the layer's deferred points (wait steps without a lock, the
  end of each operation).

Interface for the lanes: the upstream TTM API (`ttm_device_init`,
`ttm_bo_init_reserved/validate`, `ttm_bo_validate`, `ttm_bo_kmap/vmap`,
`ttm_range_man_init`, `ttm_eu_*`, `ttm_pool_*`, `ttm_agp_*`, `ttm_bo_vm_*`,
`ttm_bo_mmap_obj`), unchanged; fx-r300's `radeon_kms/ttm.c` thin adapter is
replaced by it (its listed differences disappear: `drm_mm` range manager,
pages from the pool, pipelined moves through ghost objects, eviction waits).

### 12.3 Page, DMA and io-mapping service (`mem.c`)

- `dma_set_mask`/`dma_set_coherent_mask`: masks below 24 bits are `-EIO`
  (`dma_supported`); the default is 32 bits.
- `dma_alloc_attrs`/`dma_alloc_coherent`/`dma_alloc_wc`: one run of
  `2^order` pages below the coherent mask (`GFP_DMA`: 16 MiB); `virt_to_page`
  of the result works (the pool's `use_dma_alloc` path).
- `dma_map_page`, `dma_map_sgtable`: direct mapping (bus = physical, x86
  coherent, no IOMMU); a page above the device's mask is refused
  (`DMA_MAPPING_ERROR`), never bounced (no swiotlb).
- `vmap`: a page array that is one linear run maps at its linear address;
  otherwise the platform's `vmap`, or NULL (TTM: `-ENOMEM`).
- `ioremap`/`ioremap_wc`/`memremap`/`io_mapping_*`: only inside the owner's
  BARs, at the owner's mapping (`bar_map[]`); anything else is refused
  with a record. A module never maps memory its owner did not give it.
- `set_pages_array_wc/uc/wb`, `set_pages_wb`: the platform's `set_caching`
  per physically contiguous stretch; without it the pages stay write-back
  and the first refusal is recorded (N7). Pages go back write-back when
  freed (`ttm_pool_free_page` order).
- `boot_cpu_data.x86` is 6 (the i686 baseline); `__fls(0)`/`__ffs(0)` are 0
  (x86 `bsr`/`bsf` leave a value, `ttm_pool_alloc`'s loop step computes
  `__fls(0)` after its last allocation).

### 12.4 AGP seam

`struct linuxdrm_agp` (linuxdrm.h): `acquire`, `release`, `info`, `enable`,
`alloc(pages, cached, &handle)`, `bind(handle, pg_start, bus[], pages)`,
`unbind`, `free`, `flush`. The layer implements the upstream
`include/linux/agp_backend.h` API over it with `drivers/char/agp`
semantics: `agp_find_bridge` (the bridge when one is up), `agp_backend_acquire`
(NULL while held), `agp_copy_info` (`aper_size` in MiB), `agp_enable`,
`agp_allocate_memory` (user types only: `agp_generic_alloc_user` objects
whose pages the caller fills; other types refused, the classic DRI1
users keep `ciuki_agp_drm_*`; the bridge's `max_memory_agp` checked first),
`agp_bind_memory` (`-EINVAL` for NULL or bound), `agp_unbind_memory`
(`-EINVAL` when unbound), `agp_free_memory` (unbinds first).
`ttm_agp_backend.c` runs unchanged over it. A bridge the module kept at
unbind is released with a record.

The kernel side is the agpgart port (`src/kernel/include/ciuki/agp.h`):
`acquire/release/info/enable` are the existing `ciuki_agp_drm_*` (the same
`drm_legacy_agp_acquire` ownership as the Savage user, so a classic DRI1
user and a whole module never share the bridge); `alloc/bind/unbind/free`
are the new `ciuki_agp_user_*`, which run generic.c's
`agp_allocate_memory(AGP_USER_(CACHED_)MEMORY)`, `agp_bind_memory`,
`agp_unbind_memory`, `agp_free_memory` on the port's own objects with the
caller's page addresses, pin the pages while bound (fx-gq3b) and never free
them; `flush` is `ciuki_agp_flush` (`wbinvd`).

CiukiOS rule (N7): the pages stay write-back, so the port clears
`is_flushed` and `agp_bind_memory` writes the CPU caches back at every
bind; CPU writes after the bind need the upstream `flush_agp_cache()`
(asm/agp.h, `ldrm_agp_flush` -> `flush`) before the device reads them.

Recorded upstream behaviour (N8): v6.1.100 `ttm_agp_unbind`
(`ttm_agp_backend.c:87-99`) unbinds a bound object but keeps
`agp_be->mem`, and `ttm_agp_bind` returns 0 at once while `mem` is set
(`:58-59`), so after TT -> SYSTEM -> TT the pages are not entered into the
GATT again (the host test shows the GATT empty and `ttm_agp_is_bound`
true). Not changed here. (Whether mainline changed it was not checked:
git.kernel.org refused the automated fetch, 2026-11-25.)

### 12.5 IRQ and vblank

`request_irq`/`request_threaded_irq`/`free_irq`/`disable_irq`/`enable_irq`/
`synchronize_irq` (kernel/irq/manage.c semantics: `IRQ_NOTCONNECTED`
-ENOTCONN, a shared interrupt needs a dev_id, a missing primary handler
is `irq_default_primary_handler`, freeing a free IRQ warns). One action per
device, on the owner's line only (`irq != owner.irq` is `-EINVAL`).

- **Interrupt mode**: `irq_attach(ctx, irq)` succeeds; the platform's chain
  member calls `linuxdrm_irq(dev)`, which runs the handler in an interrupt
  frame (interrupts masked, `in_interrupt()` true, no user memory, a BUG
  unwinds to the frame, quarantines the device and answers 0), then the irq
  work it queued; a thread function (`IRQ_WAKE_THREAD`) runs afterwards as
  a work item. `linuxdrm_irq` compares the device pointer with the bound
  device before using it: a chain member that outlived an unbind is safe.
- **Polled mode** (N9): owner line 0, no `irq_attach`, or `irq_attach`
  answering `-ENODEV`: `request_irq` succeeds and the handler runs, in the
  same interrupt frame, at every wait step and `linuxdrm_poll`.
- **Masking**: `spin_lock_irqsave`/`spin_lock_irq`/`local_irq_save` and the
  rwlock forms call the platform's `irq_save`/`irq_restore` (the
  uniprocessor kernel's interrupt masking), so an interrupt never runs
  inside a section that excludes it; the layer's own timer, work, irq-work,
  kthread-work and page-run lists are updated masked. The rest of the
  layer's single-thread state is LIFO-safe against an interrupt frame (it
  restores everything it touched).
- **Wakeups**: `wake_up*` from the handler set the waiting task running
  and call the platform's `wake` (ends the thread's current wait step).
- **free_irq** stops dispatch at once (Linux's `free_irq` cannot fail; the
  module may free its state); a detach the platform refuses (`-EBUSY`, a
  callback in flight) is retried at `linuxdrm_poll`, at unbind and at the
  next bind, which answers `-EBUSY` until it succeeds.

Alignment with fx-legacydrm (`wt/legacydrm` round 1, 6229ec572, read with
`git show`, not merged here): its `dri1_irq.c` is the DRIVER_LEGACY path of
the same upstream `drm_vblank.c`/`drm_irq.c` for the classic modules, which
have their own `struct drm_device`; whole modules are DRIVER_MODESET and use
upstream `drm_vblank.c` itself, so the two vblank cores do not overlap. The
kernel platform is shared: the layer's IRQ hooks have the shape of
`struct dri1_platform`, and the kernel implements them with
`dri1_kernel.c` unchanged, on the display owner's slot:

| linuxdrm hook | kernel implementation (fx-legacydrm) |
| --- | --- |
| `irq_attach(irq)` | `dri1_kernel_claim(DRI1_DISPLAY_SLOT, owner pci_func, owner)` (routed level line or `-ENODEV` -> polled), `dri1_init` of a `dri1_device` with 0 CRTCs whose `irq_handler` calls `linuxdrm_irq(bound device)`, `dri1_kernel_bind`, `dri1_irq_install(line)` |
| `irq_detach(irq)` | `dri1_irq_uninstall` (stops dispatch; `-EBUSY` while the chain refuses), `dri1_irq_detach` on retry, then `dri1_kernel_bind(slot, NULL)`, `dri1_kernel_release` |
| `irq_save`/`irq_restore` | `dri1_kernel_platform.lock/unlock` (`irq_save`/`irq_restore`) |
| `wake` / `step` | `dri1_kernel_platform.wake` of a module queue / one `kwait` slice (`DRI1_WAIT_SLICE_MS`) |

**vblank**: upstream `drm_vblank.c` and `drm_vblank_work.c`: `drm_vblank_init`,
`drm_handle_vblank`/`drm_crtc_handle_vblank`, the `WAIT_VBLANK` ioctl
(relative, absolute, `NEXTONMISS`, events into the file's event list,
`_DRM_VBLANK_SIGNAL` -EINVAL, 3 s bound), `drm_vblank_get/put` with the off
delay (`drm_vblank_offdelay`, 5000 ms, a timer at the deferred points),
`drm_crtc_vblank_on/off`, vblank works on a per-CRTC kthread worker (run in
thread context at the deferred points). The CRTCs are the module's KMS
objects; until the KMS object core is compiled (`LINUXDRM_SVC_KMS`, next
round), `excluded.c` answers the lookups `drm_vblank.c` makes with the
upstream functions' behaviour for an empty object registry
(`drm_crtc_from_index` walks the mode config's CRTC list, `drm_mode_object_find`
finds nothing, `drm_lease_held` is true without a lease, the context-free
`drm_modeset_lock`, `drm_mode_copy`). `CRTC_GET_SEQUENCE`/`QUEUE_SEQUENCE`
answer `-ENOENT` until CRTC objects are registered.

### 12.6 Firmware

`include/linux/firmware.h` (CONFIG_FW_LOADER) with
`drivers/base/firmware_loader/main.c` semantics: `request_firmware`,
`firmware_request_nowarn`, `firmware_request_platform`,
`request_firmware_direct`, `request_firmware_into_buf` (`-EFBIG` when the
file does not fit), `request_partial_firmware_into_buf`,
`request_firmware_nowait` (a work item; the callback gets NULL on
failure), `release_firmware` (NULL allowed), `firmware_request_builtin`
(none). `-EINVAL` for a NULL result pointer or an empty name, `*fw = NULL`
on every failure, `-ENOENT` for a missing file. CiukiOS rules first: the
name must be one the module declared (`struct linuxdrm_module.firmware`, the
list the image build installs), else `-ENOENT`; it must be a plain relative
name (`[A-Za-z0-9._+-]` components separated by `/`, no `.` or `..`), else
`-EINVAL`; at most 16 MiB. No user-mode helper, sysfs fallback, cache or
compressed variants (registration). The data stay in the platform's copy
until `release_firmware`. The kernel hook reads the image's file after the
size and SHA-256 check against the image manifest; its location is N6.

### 12.7 Client mappings (layer side of `CG_DRM_IOCTL_MAP`)

`ttm_bo_vm.c` compiles unchanged. Its `vmf_insert_pfn_prot` (and
`vmf_insert_pfn`, `vmf_insert_mixed`) report each page frame and its
caching (`LINUXDRM_CACHING_*`, from the pgprot bits that
`pgprot_writecombine`/`pgprot_noncached` set) to the collector a mapping
request installs (`ldrm_set_fault_sink`); outside a request they answer
`VM_FAULT_SIGBUS`. A request runs the module's own mmap path
(`drm_gem_mmap_obj` -> the object's `mmap`, `ttm_bo_mmap_obj`) and calls
the VMA's `fault` for every page, so TT objects report their own page
frames and VRAM objects the BAR frames (`is_iomem`). Under D2 the kernel
side maps only frames that are pages of the object (TT/system) into the
client and refuses BAR frames (VRAM objects get the RAM shadow of 4.3).
The kernel side (the client page tables, revoke through `unmap`, the
`abi.h` records) is 12.9.

### 12.8 Execution model additions

Interrupt frames (`ldrm_irq_frame`: `linuxdrm_irq` and polled runs) nest on
the thread's frame; their leave runs only the irq work they queued;
their unwind restores the thread's deferred-work state. `in_interrupt()`,
`in_irq()`, `irqs_disabled()` reflect them. A wait inside an interrupt
frame is a BUG ("scheduling while atomic"). kthread workers
(`kthread_create_worker`, `kthread_queue_work`, `kthread_cancel_work_sync`,
`kthread_flush_work(er)`, `kthread_destroy_worker`) run their work at the
deferred points after timers, irq work and work items.

### 12.9 Open, with the evidence each needs

| Piece | Status | Needs |
| --- | --- | --- |
| Kernel `struct linuxdrm_platform` (alloc, clock, PMM runs, AGP mapping, log) | contract in 12.1; written with the first module lane that links the layer (`scripts/build_kernel.py`) | boot smoke with that module; tester logs |
| Kernel IRQ hooks | mapping in 12.5 | fx-legacydrm merged; QEMU `vmware-svga` IRQ, then boards |
| Kernel firmware hook | API done | N6; image build writes the manifest; boards (R300 microcode) |
| Kernel `vmap` | refused today (contiguous runs work) | a page-list mapping primitive in the kernel VM |
| `set_caching` / PAT | refused, pages write-back (N7) | PAT on direct-map pages, or N7 accepted |
| MAP/UNMAP/PRESENT kernel side and `abi.h` records | layer collector done (12.7) | client page-table mapping and revoke in the kernel; N3 |
| KMS object core (`drm_mode_config.c`, `drm_crtc.c`, ...), `drm_cache.c` (clflush, `drm_need_swiotlb`) | not compiled; provisional lookups in `excluded.c` | next round, with the first KMS module (D3) |
| TTM KUnit tests | none upstream in v6.1 (they start in v6.4: `drivers/gpu/drm/ttm/tests`) | fixture tests (12.10) stand in |

### 12.10 Round 3 record

Files: `linuxdrm.h` (platform hooks, `struct linuxdrm_agp`, seam
`linuxdrm_irq`/`linuxdrm_shrink`, stats), `include/ciuki_linuxdrm.h`
(pages, DMA, io, vmap, sysinfo, shrinkers, VM faults, IRQ API and masking,
kthread workers), `include/generated/autoconf.h`, `include/drm_trace.h`,
`include/asm/agp.h` and one-line headers, `port.c`/`port.h` (interrupt
frames, masked deferred lists, kthread workers), `mem.c`, `irq.c`,
`firmware.c`, `agp.c`, `excluded.c` (KMS lookups, `drm_memcpy_from_wc`),
`device.c` (services, unbind cleanup, stats), `build.py`;
`src/kernel/drivers/agp/linux_port.c` and `src/kernel/include/ciuki/agp.h`
(`ciuki_agp_user_*`, `ciuki_agp_flush`); `third_party/linux-drm-6.1.100`
(34 new upstream files, notices, hashes, PATCHES.md items 16-27); tests
`tests/host/linuxdrm/round3_driver.c`, `round3_test.h`,
`tests/host/linuxdrm_round3_test.c`, `tests/host/test_linuxdrm.py`,
`tests/host/linuxdrm_test.c` and `linuxdrm/test_driver.c` (refusal
expectations), `tests/host/agp_test.c` (scenario `linuxdrm-user`).
Verification: `build/codex/gpuplat-report.md`, round 3 section.

## 13. fx-r300 lane note (2026-11-25)

Recorded by the R300 lane (round 2); it amends no decision of this contract.

- **7.1 composition, first lane.** The oracle re-run with
  `-Dgallium-drivers=swrast,r300` left the core entries of
  `sdk/gallium/manifest.json` identical (host profile, 14 core libraries,
  49 generators); the lane added `libr300`, `libradeonwinsys` and upstream's
  `libgalliumvl_stub` (r300 references the `vl_*` video-buffer helpers; the
  stub is what upstream's pipe-loader and xa targets link when no video
  frontend exists). `derive_manifest.py` now refuses a re-derivation that
  changes the core (`core_identity`).
- **7.3 frontend amendment.** `visual_of` chose the depth-bits-last 24-bit
  layouts (`Z24X8`, `Z24_UNORM_S8_UINT`) unconditionally; r300 supports only
  `X8Z24`/`S8_UINT_Z24_UNORM`, so no 24-bit depth visual could be created on
  it. The frontend now takes the depth-last layout when the screen supports
  it and the depth-first one otherwise, as Mesa's DRI frontend does
  (`src/gallium/frontends/dri/dri_screen.c:184-215`, `394-402`); softpipe's
  choice is unchanged.
- **7.4 personality.** Until gpuplat round 2 publishes the module's libdrm
  personality, `sdk/gallium/drm_thin.[ch]` (marked as a thin adapter) gives
  the r300 family `drmIoctl`, `drmCommand*`, `drmGetVersion`/`drmFreeVersion`
  and refused PRIME on the display's `ioctl` callback. The Mesa radeon winsys
  needs real descriptor semantics from it: it duplicates the descriptor
  (`os_dupfd_cloexec`, `radeon_drm_winsys.c:848`), keys its winsys table by
  `fstat` identity (`util/u_hash_table.c` `hash_fd`/`equal_fd`), closes its
  duplicate, and calls `ioctl(fd, DRM_IOCTL_GEM_FLINK)` directly
  (`radeon_drm_bo.c:1346`). The host profile meets this with a memfd per
  device; the CiukiOS profile's personality must provide `dup`/`fstat`/
  `close`/`ioctl` on DRM descriptors. libdrm is pinned at 2.4.110 for the
  lane (`third_party/libdrm-2.4.110-radeon`, `radeon_surface.c` compiled with
  libdrm's own meson flags).
- **4.3–4.5, 4.7 kernel side (thin adapters).** The radeon module's TTM,
  GEM, dma-fence and dma-resv calls are served in round 2 by family-local
  thin adapters with upstream semantics
  (`src/kernel/drivers/video/radeon_kms/{fence,ttm,gem,device}.c`; the list
  of functions, upstream files and deliberate differences is
  `docs/design/f7-family-radeon-r300.md` 10.3), so no symbol is left for this
  layer at link time. They are to be replaced by the shared compiled
  services; their seams follow this contract: the VRAM manager only inside
  the owner's 3D heap (4.4), GTT pages mapped for clients and VRAM objects
  moved to GTT at map time with revocation on moves and handle close (4.3,
  decision D2), every wait bounded (4.5). For 4.7 the R300 lane asks that
  the shared IRQ service deliver a claimed line's handler threaded and
  serialized with every other entry into the module (line masked until the
  handler acked the device, as Linux `IRQF_ONESHOT`), because the modules'
  locks are not interrupt-safe (f7-family-radeon-r300.md 10.7, D10).
- **7.4 personality, round 3 of the lane (2026-11-25).** The thin
  `sdk/gallium/drm_thin.[ch]` is removed: `r300.c` opens its device with
  this contract's `cg_drm_open` (`libdrm.c`). `cg_drm_open` keeps the
  `cm_display` pointer it is given while the frontend passes its caller's
  display (`cm_create`'s argument; a local of `cm_device_context`), so
  `r300.c` opens the device on its own copy of the display, kept in the
  screen's slot until the device is closed. Hardware families of other
  lanes need the same care, or `cg_drm_open` could copy the display.
- **7.4 mappings.** `libradeonwinsys` is compiled with `drm_platform.h`
  forced in (`sdk/gallium/build.py` `LIBRARY_FORCED_INCLUDE`, listed in
  `third_party/mesa-21.3.9/PATCHES.md`): `radeon_bo_do_map`'s `os_mmap`
  (`radeon_drm_bo.c:473`) becomes `CG_DRM_IOCTL_MAP`. The host test's
  scripted kernel answers `GEM_MMAP` as `radeon_mode_dumb_mmap` (offset =
  the vma node's first page in the ILP32 offset space) and `MAP` as
  `drm_gem_mmap` (exact node start, length within the node, read/write
  only), which is the behaviour the kernel side of 4.3 must have.
- **Two libdrm header pins in the module.** The glue reads
  `third_party/libdrm-headers` (2.4.134, gpuplat: `xf86drm.h`, `drm.h`)
  first and libdrm 2.4.110's `radeon_drm.h`; the lane libraries read
  2.4.110's `xf86drm.h`/`drm.h`. The declarations that cross the boundary
  (`drmIoctl`, `drmCommand*`, `drmGetVersion`/`drmVersion`, `struct
  drm_version`, `struct drm_gem_close`) are identical in both; one pin
  (decision D-G5 of the lane) is still open.
- **Seam, 64-bit host.** `drm_wire.c` names the caller's argument by a
  32-bit address and refuses one above 4 GiB, so on the 64-bit host the
  module's `cm_device_context` for `CG_FAMILY_R300` is refused at the wire
  (tested, bounded); the wire itself is tested `-m32`
  (`tests/host/gallium_r300_wire.c`), and the r300 host test drives the
  scripted device through `display.ioctl` directly.

- **4.1–4.5, kernel side, round 3 of the lane (2026-11-25).** The radeon
  module is the first whole module on the layer: its 26 upstream units
  compile against `include/ciuki_linuxdrm.h` and the vendored upstream
  headers, bind through `linuxdrm_bind` with the module's own probe
  (`drm_dev_alloc`/`drm_dev_register` run unchanged), open clients with
  `linuxdrm_open`, dispatch through `linuxdrm_ioctl` → the driver's
  `unlocked_ioctl` → upstream `drm_ioctl`, and take 87 names from the
  layer (DRM core, GEM, vma manager, dma-fence, dma-resv, services); the
  family's thin `gem.c`/`fence.c` are gone, `ttm.c` waits for 4.4, and a
  family overlay header carries what the layer does not have yet (PCI,
  register BAR, contiguous DMA, firmware, IRQ;
  `f7-family-radeon-r300.md` 11.1). `combine_module` links it with only
  the kernel libc left. Requests to this contract from that move:
  (a) `adapter.c` opens each CiukiOS client on the **primary** minor; only
  the first becomes master/authenticated (`drm_master_open`), so a second
  GL client of a module whose ioctls are `DRM_AUTH|DRM_RENDER_ALLOW` gets
  `-EACCES`; the radeon glue opens the **render** minor (r300 lane D13);
  (b) `linuxdrm_platform.step` is global, while the polled interrupt is
  per device: with more than one whole module linked, the step needs to
  be an owner/device hook (D14); (c) neutral answers radeon needed on
  admitted paths and keeps in its `excluded.c` until the layer has them:
  `drm_vblank_init` (0, no vblank record), `drm_mode_object_find` (NULL:
  reached by a client through the CS checker's vline packet, so never a
  trap), `drm_modeset_lock_all/unlock_all`, `drm_need_swiotlb` (false),
  `drm_firmware_drivers_only`. The layer's faithful `schedule_timeout`
  also exposed upstream radeon's 30 s `GEM_WAIT_IDLE` after a lockup
  (r300 lane D12).
- **Section 12 services, round 4 of the lane (2026-11-25).** The radeon
  module now uses the layer's TTM, page/DMA/io-mapping, AGP, IRQ, vblank
  and firmware services and nothing of its own in their place
  (`f7-family-radeon-r300.md` 12.1: 159 names from the layer; the thin
  `ttm.c` and the family DMA/firmware/IRQ glue deleted). Findings and
  requests to this contract:
  (a) **`drm_gem_ttm_helper.c`** (Linux's `drm_ttm_helper`,
  `drm_gem_ttm_vmap/vunmap/mmap`, used by radeon, nouveau and vmwgfx) is
  not in the layer; the lane vendors it unchanged and compiles it into
  its module — proposal: compile it once here (r300 D16);
  (b) **`agp_copy_info`** leaves `agp_kern_info.device` NULL, which
  `radeon_agp_head_info` dereferences (radeon_agp.c 210-211, the
  host-bridge quirk table); the lane interposes the call and fills the
  host bridge from `linuxdrm_agp_info.vendor/device` (r300 D17);
  (c) **AGP aperture**: radeon maps GTT objects through the aperture
  unless the bridge reports `cant_use_aperture` (radeon_agp.c 155,
  `radeon_ttm_io_mem_reserve`); 12.3 maps nothing outside the owner's
  BARs, so the kernel's 12.4 seam should report `cant_use_aperture = 1`.
  Host-tested both ways: with it the AGP GART runs (ring, IB, client
  objects through the GATT); without it radeon's own fallback re-inits on
  the PCI GART (radeon_device.c 1443-1453). N8 still argues for the PCI
  GART by default (r300 D15);
  (d) the VRAM rule of 12.2 is kept for radeon by interposing
  `ttm_range_man_init_nocheck` for `radeon_ttm.c` only and holding the VRAM
  outside the heap with pinned upstream kernel objects before any other
  VRAM object exists (no layer change needed);
  (e) client mappings (12.7) are vmas the module keeps, faulted through
  `ldrm_set_fault_sink` (a name of `port.h` the module declares for
  itself, as gpuplat's own round-3 test driver does) — a seam function
  (`linuxdrm_map`/`linuxdrm_fault`) would be cleaner for the next lanes;
  (f) `CG_DRM_IOCTL_PRESENT` is handled inside the module's
  `unlocked_ioctl` with the record restated in the glue until N3 moves it
  to `abi.h`; MAP/UNMAP stay the kernel transport's (the module answers
  `-ENOTTY` to any other non-DRM request type).
- **Round 5 of the lane (2026-11-25), interface notes.** (a) radeon2d's
  render3d backend for R300+ (`radeon2d/kms_owner.c`) is the second owner of
  4.1's adapter after fx-svga's: `linuxdrm_ciuki_register` at attach with no
  device, the module bound in the render3d reserve and given to the adapter,
  no `present_bo` (the module's own PRESENT runs the writers' wait and D7).
  (b) A whole module's bind may find the layer already initialised by
  `linuxdrm_kernel_init` (one platform per boot): `radeon_kms_bind` takes
  `linuxdrm_init`'s -EBUSY as success. (c) 4.5: a module's lockup detection
  must fire inside `LINUXDRM_UNBOUNDED_WAIT_MS` (10 s) for its lockup path
  to run on an unbounded wait; radeon's upstream default `lockup_timeout` is
  also 10 s (checked every 500 ms), so the lane sets 5000 ms and refuses
  values above 8000 (f7-family-radeon-r300.md 13.5, D19b) — raising the
  layer's bound would let upstream's default return. (d) There is no seam
  for an owner to quarantine a bound device; on loss the module disables its
  own action (`disable_irq_nosync`) and refuses requests (13.3, D20).
  (e) `LIBRARY_FORCED_INCLUDE` of the 7.4 note above is now the shared
  `LIBRARY_FORCED_INCLUDES` table (with fx-svga's `libsvgadrm`).

  Round 6 (f7-family-radeon-r300.md 14): (f) `ldrm_ioremap` maps any address
  of `[bar, bar + bar_bytes)` from `bar_map[b]`, so an owner must map its
  BAR from offset 0; the kernel's MMIO virtual window is 120 MiB for every
  device and never freed (`core/vmm.c`), so the R300 lane lends a window
  spanning BAR0 offset 0 to its heap's end with only the heap mapped and
  caps the heap at 32 MiB (r300 D21). A layer field naming the mapped
  sub-range of a BAR (`bar_map_offset`/`bar_map_bytes`, refused outside)
  would let an owner map only its heap. (g) A module's register file can be
  larger than what the 2D owner maps for itself: radeon's `r100_mm_rreg`
  reads every register below 64 KiB directly (radeon.h 2491-2511); the
  owner must lend the whole register BAR. (h) A module that stops and
  restarts its engine between sessions must use the upstream
  suspend/resume subset in full (radeon: the write-back page and the fence
  location, not only the CP), or ring bookkeeping goes stale.
