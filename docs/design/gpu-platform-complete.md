# Shared GPU platform for complete upstream drivers (fx-gpuplat)

Status: rounds 1-6, 2026-11-25 (lane 2 of `build/codex/cxhwmatrix-report.md`,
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

Round 4 (2026-11-25, section 13) delivered the kernel side of client
mappings (`abi.h` MAP/UNMAP/PRESENT, device areas in `uaddr.c`, PAT
write-combining and direct-map memory types in the kernel VM), the KMS
object core with the D3 mode policy (OBJECTS by default, PROVIDER with an
in-kernel client seam), the interrupt hooks on fx-legacydrm's DRI1 core,
and the ciuki-i686 and PE profiles of the MG21 core with `opengl32`'s
module selection and measurements (13.3).

Round 5 (2026-11-25, section 14) unified the layer with fx-svga round 4
(one kernel platform, one PRESENT record and hook, one build step), moved
the per-lane copies into the layer (`drm_gem_ttm_helper.c`, `mm/dmapool.c`,
the PCI function vocabulary, the libdrm display copy), and added the
verifier sync service, AGP rebind (listed patch, N8), the AGP host bridge
of `agp_kern_info`, TTM kernel objects for command memory, BAR sizes at
enumeration, PAT at boot, the 256 MB softpipe gate (removed in round 6 by
the owner, 16.4) and one profile module
per family (D1).

Round 6 (2026-11-25, section 16) added the kernel firmware hook (N6: Linux
names below the FIRMWARE folder, checked against its manifest), the
interrupt route of every whole module through fx-legacydrm's DRI1 core,
BAR and ROM sizing of every PCI function as Linux `pci_read_bases` does,
one PCI vocabulary (fx-r300 adopted it in the merge), client mappings of
VRAM objects through the BAR window (D2 amended), write-back AGP pages
with cache write-backs on CPUs without PAT (N7), softpipe without a RAM
floor (owner decision), and a seam for an owner to take its bound device out of service
(fx-r300 D20).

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
  `cm_*` boundary of `sdk/mesa/ciuki_mesa.h` (14 functions since
  fx-cxwglswap) and the 17 `cm_device_*` functions of `sdk/mesa/device.h`.
  Host form: `libciuki-gallium.so`. CiukiOS forms (round 4, 13.3): one PE
  DLL per family, `ciukigl-<family>.dll`, beside `opengl32.dll`, and for
  native programs one relocatable object `ciuki-gallium.o` whose only
  globals are those 31 names.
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

Selection rules, DLL names and refusals as built: 13.3.5.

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
#define CG_FAMILY_CHROME9  24u      /* fx-chromeh6 part 4: VIA Chrome9 HD (VX900, 1106:7122) */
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

**`cm_flipped` (fx-intelops round 5, 2026-12-20; adopted for every Gallium
family by lead decision R5-1, round 6).** The frontend exports the optional
`cm_flipped` (`sdk/gallium/frontend.c`): 1 for a hardware family's context
on a display that is not a read-only capability display, 0 for softpipe and
capability contexts. A hardware family's swap and front flush already
showed the frame through its own `present` (the device's present of a BO,
4.8; the owner's `present_bo`), so `gl_mesa_present` (opengl32 `mesa.c`)
sends no dispatcher PRESENT after it, as for a classic family that page-flips
(`docs/design/mesa-drm-port.md` L.10.5). Before, every Gallium family's
full-screen swap was followed by that PRESENT, which the Linux DRM adapter
refuses for an owner without a `present` hook
(`linuxdrm/adapter.c ld_present`: -EOPNOTSUPP; no Gallium owner has one:
i915, nouveau61, radeon KMS and vmwgfx use `present_bo`), so `SwapBuffers`
returned FALSE after a correctly shown frame and opengl32 never reported the
lease's frame to USER (`gl_lease_presented`). Found by the gen3 WGL-on-UXA
host test (`tests/host/test_intel_uxa.py` `test_gallium_wgl_on_uxa`). The
export pins: `tests/host/test_gallium_profiles.py` `BOUNDARY`,
`tests/host/test_glmodules_image.py`.

**Depth formats (fx-intelops round 5).** A family's DRM QUERY/OPEN admits
only the depth buffers its Gallium screen renders, as both upstream
frontends advertise only supported depth formats (Mesa 21.3.9
`src/gallium/frontends/dri/dri_screen.c` `dri_fill_in_modes` 196-218,
`src/gallium/frontends/wgl/stw_pixelformat.c` `add_color_format_variants`
277-296). Gallium i915 has no `Z16_UNORM` depth buffer
(`src/gallium/drivers/i915/i915_screen.c` `depth_supported`), so the i915
platform refuses a D16 QUERY or OPEN on gen3 (`intel2d/i915_platform.c`
`layout`); before, the kernel admitted D16 and `visual_of` refused the
context afterwards.

**Pixel-format ranking through the DRM QUERY (lead decision R5-2, fx-intelops
round 6).** A Windows ICD reports its own formats (DescribePixelFormat), and
upstream's WGL frontend lists single- and double-buffered formats for every
depth it supports (`stw_pixelformat.c` 277-296). gdi32's table
(`sdk/win32/gdi32/pixelformat.c formats[]`) gains the single-buffered twins
of its double-buffered formats 5-10 (indices 11-16: 32/16-bit colour with
D24, D16S8 and D24S8), so a single-buffered window can ask for 24-bit
depth. When the render3d caps (`CIUKI_R3D_QUERY_SYSTEM_GL`) rank nothing, as
for every DRM-served family (i915, nouveau61, radeon KMS, i810, the
historical DRI ports), gdi32 ranks each format through the family's
metadata-only `CIUKI_DRM_QUERY` (`render3d.c gdi_render3d_drm_rank`: colour
16/32 and depth bits; accelerated when the reply's version, colour and depth
match). The QUERY carries no stencil, so only the depth/stencil pairs every
family's GL renders are ranked: Z16 without stencil and Z24 with 8 stencil
bits. Mesa 7.11.2's classic i915 offers no Z24 without stencil
(`intel_screen.c` 710-760; `intelCreateBuffer` 424 asserts it), nor do the
SiS and Unichrome loaders; a Gallium screen offers both. An owner that does
not answer the render3d query (timeout, busy) is not ranked otherwise.
Every format is asked, and all the formats the QUERY admits are accelerated
(`test_gdi32` `test_pixel_formats_ranked_through_the_drm_query`,
`tests/host/win32/gdi32/drm_rank_test.c`). Gen3 therefore gets 24-bit single-buffered formats (D24S8) and refuses D16,
and each family keeps the formats its kernel and its GL admit. The format
count every suite pins is 16. Found by the gen2 single-buffered WGL test:
the classic i915 loader (`sdk/mesa/drivers/i915/i915.c create`) admitted a
Z24 visual without stencil and upstream aborted the process; it now refuses
it, as upstream's config list never offers it. `w32_gl_caps_format`
(WineD3D's admission) still admits D24 without stencil from the same
stencil-less QUERY (decision in the round-6 report).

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
PE profile descriptors, mappings, `ioctl` binding, `poll` and errno: 13.3.4.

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
- **ciuki-i686** and **pe** (round 4): built; configuration, platform
  units and measurements in 13.3. The round-1 plan, kept for the record:
  i686 without SSE in the native personality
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
- **host-i686** (fx-intelops round 5, lead decision 1, 2026-12-20): the
  host profile's units built for i686 (`-m32 -march=pentiumpro`, no
  SSE/SSE2/MMX, x87 maths) as one ELF32 shared object that exports only
  `cm_*` (a version script hides `cm_drivers` and `cm_device_staging`) and
  binds its own `cm_*` names (`-Bsymbolic`), so a 32-bit host test loads it
  beside the classic `cm_*` of opengl32's test link
  (`sdk/gallium/build.py build_host_i686`, `--profile host-i686`).
  Dropped defines, each a configure probe the i686 target answers
  differently: `HAVE_CET_H`, `HAVE_UINT128`, `USE_SSE41`,
  `USE_X86_64_ASM`, and `MESA_EXECMEM` (lead decision D6, W^X). Families
  omit their omitted libraries and glue as in the module profiles.
  Purpose: gen3 OpenGL through the ILP32 X server side
  (`tests/host/test_intel_uxa.py test_gallium_wgl_on_uxa`, opengl32's
  module selection `dlopen`s it for `ciukigl-i915.dll`). Measured: 866
  units, i915 family, ASan/UBSan.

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

Round 4 as delivered (section 13): MAP/UNMAP/PRESENT end to end with their
`abi.h` records, vmap and PAT in the kernel VM, the KMS object core with the
D3 policy, the IRQ hooks on the DRI1 core (linked once fx-legacydrm is
merged), the Gallium i686 and PE profiles, module selection and
measurements. Still open: 13.6.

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

(Round 3 state; round 4 closed the vmap, PAT, MAP/UNMAP/PRESENT and KMS rows
and wrote the IRQ hooks: 13.6 is current.)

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

## 13. Round 4: client mappings end to end, KMS object core, IRQ attach, Gallium profiles (Interface)

Round 4 (2026-11-25) closes the kernel-side items of 12.9 that need no
other lane's merge, brings the KMS object core with the D3 policy, wires the
interrupt hooks onto fx-legacydrm's DRI1 core, and builds the CiukiOS i686
profiles of the MG21 core. No new syscall or desk/message number: the three
private requests travel inside the existing `CIUKI_DRM_CONTROL_REF`
(`abi.h`), as round 1 specified; their request codes are Linux `_IOC`
values of type `'C'` (`0x43`), a type no Linux DRM request uses (`'d'`).

### 13.1 Client mappings and memory types (kernel side of MAP/UNMAP/PRESENT)

**ABI** (`src/kernel/include/ciuki/abi.h`, rows in `tests/host/abi_layout_test.c`,
`docs/developer-api.md` regenerated):

| Record / constant | Layout (i686) | Meaning |
| --- | --- | --- |
| `struct ciuki_drm_map` | 32 bytes: `u64 offset`, `u64 bytes`, `u32 prot`, `u32 pad`, `u64 address` | in: the GEM object's fake mmap offset (`drm_vma_node_offset_addr` from the module's own MAP_BO/MMAP ioctl), length, `PROT_READ` or `PROT_READ|PROT_WRITE`; out: the mapping |
| `struct ciuki_drm_unmap` | 16 bytes: `u64 address`, `u64 bytes` | a whole MAP mapping |
| `struct ciuki_drm_present` (round 4: `ciuki_drm_present_bo`; one record with fx-svga's since round 5, 14.1) | 24 bytes: `handle`, `offset`, `pitch`, `width`, `height`, `cpp` | a linear colour object shown on the caller's lease |
| `CIUKI_DRM_IOCTL_TYPE` | `0x43` (`'C'`) | |
| `CIUKI_DRM_IOCTL_MAP` / `UNMAP` / `PRESENT` | `0xC0204301` / `0x40104302` / `0x40184303` | `_IOWR('C',1)`, `_IOW('C',2)`, `_IOW('C',3)`, values unchanged from `sdk/gallium/cg_drm.h` (which restates them; `drm_wire.c` asserts both agree) |

**Path.** `CONTROL_REF` (`resource` = the request, the record as its
argument) -> `V/drm/drm.c` -> the adapter (`linuxdrm/adapter.c`), which
answers type `'C'` itself and never passes it to the module (any other
`'C'` number: `-ENOTTY`, as Linux answers an unknown ioctl).

- **MAP** (`ld_map`): `prot` must be `PROT_READ` or `PROT_READ|PROT_WRITE`
  (`PROT_EXEC` -> `-EACCES`, decision D6; anything else or `pad != 0` ->
  `-EINVAL`). `linuxdrm_map` (`linuxdrm/map.c`) is `mmap(2)` of the DRM file
  as Linux v6.1.100 runs it (`mm/mmap.c` `do_mmap` 1253-1420,
  `mmap_region` 2753-2763): page-aligned offset, page-rounded length (at
  most 64 MiB), `VM_SHARED|VM_MAYSHARE|VM_MAYREAD|VM_MAYWRITE` for a
  read/write file, never `VM_MAYEXEC`, then the module's own
  `file_operations.mmap` (`drm_gem_mmap`: `drm_vma_offset_lookup_locked`,
  `drm_vma_node_is_allowed`, the object's `vm_ops`, for TTM
  `ttm_bo_mmap_obj`). A mapping without a `fault` handler (a driver's own
  `remap_pfn_range` of registers) is refused (`-EOPNOTSUPP`). Every page is
  then faulted through the module's handler (`ttm_bo_vm_fault`, as
  `MAP_POPULATE` would), so moves, waits and caching are upstream's; a BAR
  (VRAM) frame refuses the whole MAP (`-EOPNOTSUPP`, D2: the RAM shadow of
  4.3 serves VRAM objects). The owner's `map_client` hook then maps the
  frames into the calling process.
- **Kernel mapping** (`linuxdrm/kernel.c`, `proc/uaddr.c`): a *device area*
  (`ua_map_shared` with the new `ua_shared.fault` hook): each page carries
  its memory type in the PTE (`vmm_cache_pte`), the maximum protection is
  the MAP's (`mprotect` can never add `PROT_EXEC`), and the area is never
  pinned (`ua_pin` -> `-EFAULT`, as `get_user_pages` refuses
  `VM_IO|VM_PFNMAP`, `mm/gup.c` `check_vma_flags`).
- **Revoke**: a TTM move calls `ttm_bo_unmap_virtual` ->
  `drm_vma_node_unmap` -> the platform's `unmap` ->
  `linuxdrm_ciuki_revoke`: the record's frames are cleared and the owner's
  `revoke_client` makes the pages absent (`ua_revoke_shared`: interrupts
  off for the walk, no wait, no allocation, as `unmap_mapping_range`). The
  next access faults: the kernel's fault path runs
  `linuxdrm_ciuki_fault` under the DRM service reservation
  (`w32_render3d_locked`, re-entrant for its holder), which runs the
  module's fault handler again and installs the object's current frame, or
  answers `-EFAULT` (the object is in VRAM now, or the client closed): the
  access then faults as SIGSEGV.
- **Lifetime**: a mapping holds its file (`linuxdrm_close` answers `-EBUSY`
  until every `linuxdrm_unmap`, as a vma holds `vm_file`). A client's close
  revokes its pages and closes the vmas before the file's release; the
  record is freed once both the client side and the owner's last user
  mapping (munmap, process exit: `linuxdrm_ciuki_map_released`, under the
  reservation) are gone. **UNMAP** removes whole mappings only (a foreign
  or partial range: `-EINVAL`).
- **PRESENT** (`ld_present_bo`): `linuxdrm_bo_vmap` (`drm_gem_object_lookup`
  and `drm_gem_vmap` under the object's reservation); `cpp` 2 or 4, non-zero
  size, `pitch >= width * cpp`, every row inside the object, else
  `-EINVAL`; unknown handle `-ENOENT`; the owner's `present_bo` copies the
  rows into its scanout (NULL hook: `-EOPNOTSUPP`). (Round 5, 14.1: the
  hook is fx-svga's `present_bo(ctx, file, record, lease)`; the vmap and
  row check moved to `linuxdrm_ciuki_present_view`; NULL hook `-ENOTTY`.)

**Memory types** (decision D6 kept: no mapping is ever writable and
executable; buffer objects are never executable).

- PAT (`core/mtrr.c` `mtrr_pat_write_combining`): PAT index 1 (PTE
  `PWT=1, PCD=0`, PAT bit 0) becomes write-combining, the layout Linux
  v6.1.100 programs for the PAT-erratum parts (`arch/x86/mm/pat/memtype.c`
  `pat_init` 351-375: `WB WC UC- UC` repeated), which serves every CPU of
  the baseline because CiukiOS never sets the PAT bit. Indices 0, 2 and 3
  keep their power-on types (Intel SDM Vol. 3A 12.12.2, Table 12-12), so
  every existing encoding is unchanged. Programmed once, lazily, in the
  sequence Linux uses (`mtrr/generic.c` 729-792; SDM 12.12.4 / 12.11.8:
  interrupts off, CD set, WBINVD, PGE off and CR3 reload, MTRRs off, WBINVD,
  the write, CR3 reload, restore); refused without CPUID PAT/MSR, with
  caches disabled, or when another layout is already programmed. Without
  PAT, write-combined requests fall back to UC- (PCD), as Linux without
  PAT. `arch/sleep.c` already saves and restores the MSR.
- `vmm_direct_caching` gives direct-map RAM pages a type: the 4 MiB direct
  map page is split in every page directory first (the kernel PDEs stay
  identical everywhere, f6-21b), then a global TLB flush and WBINVD; every
  alias of a page has one type (never a mixed alias, SDM 11.12.4).
  `vmm_vmap` maps a page list into the kernel's vmap region only with the
  pages' direct-map type (guard page, reuse, refusals counted).
- The page service of `kernel.c`: runs from `pmm_alloc_contig` (or
  `pmm_alloc_dma_run` below 16 MiB for `GFP_DMA`), claimed `MM_DMA`,
  zeroed, never reclaimed; `set_caching` is `vmm_direct_caching`; `vmap`
  is `vmm_vmap`; `ram_bytes` the PMM's usable RAM; `unmap` the adapter's
  revoke. `kernel.c` is linked with the layer by the first module lane.

### 13.2 KMS object core (`LINUXDRM_SVC_KMS`) and the D3 mode policy

**Units** (Linux v6.1.100, unchanged; `third_party/linux-drm-6.1.100`
`PATCHES.md` items 28-34): the mode-setting units of `drm-y` in
`drivers/gpu/drm/Makefile` (`drm_crtc.c drm_fourcc.c drm_modes.c
drm_edid.c drm_displayid.c drm_modeset_lock.c drm_atomic.c drm_bridge.c
drm_framebuffer.c drm_connector.c drm_blend.c drm_encoder.c
drm_mode_object.c drm_property.c drm_plane.c drm_color_mgmt.c
drm_dumb_buffers.c drm_mode_config.c drm_lease.c drm_writeback.c
drm_client.c drm_client_modeset.c drm_atomic_uapi.c`), every unit of
`drm_kms_helper-y` except `drm_fb_helper.c` (fbdev emulation stays off:
the display owner keeps the console, 4.8), and what they link:
`drivers/video/hdmi.c`, `lib/sort.c`, `lib/list_sort.c`, `lib/llist.c`,
`drivers/i2c/algos/i2c-algo-bit.c` (DDC bit-banging). The i686 object grows
from 39 to 86 units and from 172 086 to 431 323 bytes text+data+bss
(`llvm-size -B`, test tier 1). The KMS ioctls are upstream's own now;
`excluded.c` keeps PRIME and syncobj refused.

**Policy** (`struct linuxdrm_module.kms`, appended; checked before the
module's probe, so a refused declaration touches nothing):

| Declaration | Effective policy |
| --- | --- |
| driver without `DRIVER_MODESET`, `kms` 0 | none (no KMS objects) |
| `DRIVER_MODESET`, `kms` 0 (`LINUXDRM_KMS_NONE`, every record written before round 4) | **OBJECTS**, recorded once ("D3 default, never committed") |
| `DRIVER_MODESET`, `LINUXDRM_KMS_OBJECTS` | OBJECTS |
| `DRIVER_MODESET`, `LINUXDRM_KMS_PROVIDER` and `LINUXDRM_SVC_KMS` | PROVIDER |
| `LINUXDRM_KMS_PROVIDER` without `LINUXDRM_SVC_KMS`; any policy on a non-modeset driver; an unknown value | refused, `-EINVAL` |

- **OBJECTS** (D3: the family's DDX release is UMS, `xf86-video-ati`
  6.14.6, `xf86-video-vmware` 13.4.0 where UMS works): the module creates
  and probes its objects (its CS checker and fences need them; GETRESOURCES,
  GETCONNECTOR, GETPLANE*, CREATE_DUMB, ADDFB2, RMFB and `ATOMIC` with
  `TEST_ONLY` stay allowed) but nothing commits them: SETCRTC, SETPLANE,
  CURSOR, CURSOR2, SETGAMMA, PAGE_FLIP, DIRTYFB, SETPROPERTY,
  OBJ_SETPROPERTY, CREATE_LEASE and ATOMIC without `TEST_ONLY` answer
  `-EACCES` at the dispatcher, and after the probe the module's own commit
  entry points (the mode config's `atomic_commit`; each CRTC's
  `set_config`, `page_flip`, `page_flip_target`, `cursor_set`,
  `cursor_set2`, `cursor_move`, `gamma_set`; each plane's `update_plane`,
  `disable_plane`) are replaced on copies of their function tables by
  refusals (`-EACCES`, recorded), so no later in-kernel path commits
  either. Not covered, and audited per family by its lane: what the
  module's own probe programs (it runs before the wrap) and its direct
  calls of helper vtables that bypass those entry points
  (upstream radeon: `radeon_modeset_init` calls `radeon_fbdev_init`,
  `radeon/radeon_display.c:1645`, whose `drm_helper_disable_unused_functions`,
  `radeon_fb.c:361`, turns unused CRTCs off at load; fx-r300 does not build
  `radeon_fb.c`, so that call is absent there; `drm_helper_resume_force_mode`
  in `radeon_resume_kms`, which CiukiOS does not call). `linuxdrm_kms_open` and suspend/resume answer `-EACCES`.
- **PROVIDER** (D3: the DDX release requires KMS, `xf86-video-intel`
  2.21.15, `xf86-video-nouveau` 1.0.1): the module is the family's mode
  provider. A KMS DDX is the DRM master through the upstream ioctls. The
  CiukiOS owner uses the seam below, an in-kernel DRM client as Linux's
  fbdev emulation is (`drm_client_init` + `drm_client_register` with
  `drm_client_funcs`): **restore** (`drm_lastclose` ->
  `drm_client_dev_restore`: when the last file closes, e.g. a KMS DDX that
  was master exits, the owner's mode is committed again) and **unregister**
  (`drm_dev_unregister`; unbind refuses while the client is open). One
  display owner: while a file is the DRM master, the owner's commits answer
  `-EBUSY` (`drm_master_internal_acquire`, as `drm_client_modeset_commit`).

**Seam** (`linuxdrm.h`, PROVIDER modules; one layer operation each):

| Function | Upstream path | Result |
| --- | --- | --- |
| `linuxdrm_kms_open(dev, &k)` | `drm_client_init`, `drm_client_register` | `-EACCES` (not PROVIDER), `-EBUSY` (one owner), `-EOPNOTSUPP` (no dumb buffers) |
| `linuxdrm_kms_output(k, i, &out, modes, max)` | the connector's `fill_modes` (`drm_helper_probe_single_connector_modes`: detect, get_modes, validation) | id, type, status (1/2/3), mode count, size in mm, name; up to `max` modes (`clock`, timings, flags, type, vrefresh, name); `-ENOENT` past the last connector |
| `linuxdrm_kms_set(k, w, h, &pixels, &pitch)` | `drm_client_framebuffer_create` (XRGB8888 dumb buffer, vmap), `drm_client_modeset_probe`, `drm_client_modeset_commit` | the scanout's kernel view and pitch; `-EBUSY` while a master exists; `-ENOENT` when no connected output takes the size; on any failure the committed configuration stays the client's (so a restore commits it) |
| `linuxdrm_kms_off(k)` | `drm_client_modeset_dpms(OFF)` | |
| `linuxdrm_kms_suspend(dev)` / `_resume(dev)` | atomic module: `drm_mode_config_helper_suspend/resume`; legacy module: as `radeon_suspend_kms`/`radeon_resume_kms` (`radeon/radeon_device.c` 1562-1569, 1733-1741): every connector's DPMS off/on under the mode locks, `drm_helper_resume_force_mode` (the DOS session reprogrammed the hardware), output polling off/on only where the module initialised it (`drm_probe_helper.c` 825-842 warn otherwise) | the module's own power-management entry points are not called: the device stays powered |
| `linuxdrm_kms_close(k)` | unlink from the client list, `drm_client_release` | |

Hotplug: `drm_sysfs_hotplug_event` and the connector events call the
platform's new `hotplug(ctx, connector_id)` hook (appended to
`struct linuxdrm_platform`; connector 0 for a device-wide event); the
owner probes again. Statistics (appended to `struct linuxdrm_stats`):
`kms_policy`, `kms_refused`, `kms_hotplugs`, `kms_commits`, `kms_restores`.

### 13.3 Gallium profiles, module selection, measurements (Interface)

Item 3 of round 4: the CiukiOS i686 profiles of the MG21 core (7.6), the
PE semantics of the libdrm personality's descriptors (7.4), `opengl32`'s
module selection (lead decisions D1 and D4) and the size and memory of the
core and of the family drivers on the baseline. Client mappings are 13.1,
the KMS object core 13.2.

#### 13.3.1 Profiles

| | `ciuki-i686` (native programs) | `pe` (Win32 programs) |
| --- | --- | --- |
| Target | `--target=i686-unknown-elf` with the installed SDK's `ciuki-cc` ABI flags (`manifest.json`: `-march=pentiumpro`, no SSE/SSE2/MMX, `-fno-pic`, `-mstack-alignment=4`, global stack-protector guard, `-Wframe-larger-than=4096`), newlib sysroot, `-nostdinc` | `--target=i686-pc-windows-gnu -mno-ms-bitfields -march=pentiumpro`, no SSE/SSE2/MMX, `-fno-jump-tables`, `-ffreestanding -fno-builtin`, `_WIN32`/`__MINGW32__` undefined |
| C library | SDK sysroot + `sdk/gallium/compat/ciuki/` (forced `ciuki_gallium_config.h`) + `platform/posix_ext.c`, `dl.c`, `os_misc.c` | the existing `msvcrt.dll` through Wine 10.0's CRT headers (`third_party/wine/mesa-headers`, `sdk/mesa/compat-pe`, as the classic `--pe` recipe) + `sdk/gallium/compat/pe/` (forced `pe_config.h` → `posix.h`) + `platform/pe_*.c`, `dl.c`, `os_misc.c` |
| C++ | `compat/cxx/` (README: the names the 120 C++ units use) + `platform/cxx_runtime.cpp`; `-fno-exceptions -fno-rtti -fno-threadsafe-statics` | same |
| Units | 822 of the manifest's 826, unchanged: the two x86-64 assembly units (`glapi_x86-64.S`, `x86-64/xform4.S`) and `libmesa_sse41` (2 units, only under `USE_SSE41`) are not built; `src/util/os_misc.c` is replaced (it ends in `#error unexpected platform` on systems it does not name: lines 72, 272, 358) | 821: as `ciuki-i686`, and `src/gallium/auxiliary/util/u_network.c` excluded (BSD sockets; its only user is the rbug remote debugger, never wrapped around the module's screens) |
| Optimization | every unit `-O2` (meson's `-O3` groups too); `-fPIC`, `-pthread`, `-msse4.1` removed; meson's other flags kept | same, `-g0` |
| Module | `ciuki-gallium.o`: `ld.lld -r` of the glue (whole archive) and the upstream archives it reaches, then `llvm-objcopy --keep-global-symbols`: the 31 boundary names are its only globals. A native program links it with `ciuki-cc` (static, `--no-undefined`, `--gc-sections`) | `ciukigl-<family>.dll` (D1), this round `ciukigl-softpipe.dll`: `lld-link -lldmingw /dll /entry:CgDllMain@12 /base:0x6A000000 /subsystem:windows,4.0 /osversion:4.0 /opt:ref /timestamp:0`, exports the 31 names from a `.def`; imports only `msvcrt.dll` names that Wine 10.0's `msvcrt.spec` exports (`sdk/mesa/compat-pe/msvcrt-exports.json`) and the reviewed `kernel32.dll` list (`profiles.KERNEL32`, 28 names, 20 used) |
| Build | `python3 sdk/gallium/build.py --profile ciuki-i686 --out DIR` | `--profile pe` |

Why the GNU target for the PE module: Mesa takes its POSIX paths
(`DETECT_OS_UNIX`), which assume the GNU record layout:
`src/mesa/main/dlist.c:663-668` keeps `OpCode opcode:16` beside a
`uint16_t` only off Windows (`STATIC_ASSERT(sizeof(Node) == 4)`, line 711)
and `ENUM_PACKED` (`src/util/macros.h:331-335`) packs enums under
`__GNUC__`, which the Microsoft layout ignores (`u_prim.c:33` asserts a
one-byte `enum pipe_prim_type`). The boundary has no bit-fields or packed
members, and i686 MinGW aligns 64-bit members to 8 as the Microsoft ABI
does: `tests/host/test_gallium_profiles.py` compares clang's record layouts
of `cm_display`, `cm_cost`, `cm_device_status`, `ciuki_w32_render3d_args`
and `ciuki_drm_info` for both targets (size, alignment, every field offset).

Instruction set (PE module, audited by the same test over the whole
disassembly, with `scripts/win32/opengl32.py`'s i686 and x87 opcode sets):
no MMX/SSE register appears; the 583 `TZCNT` encodings are `REP BSF`,
which "on processors that do not support TZCNT ... is executed as BSF"
(Intel SDM Vol. 2B, TZCNT), emitted by LLVM only where a zero input is
undefined; `XGETBV` and `FXSAVE` occur only in `util_cpu_detect_once`,
behind CPUID OSXSAVE and SSE2 (`src/util/u_cpu_detect.c:729`, `738`,
`752`).

#### 13.3.2 Configure decisions

`sdk/gallium/profiles.py` `PROBES` answers, per define, what Mesa 21.3.9's
meson configure (`meson.build` of `mesa-21.3.9.tar.xz`: the `pre_args`
function, header and attribute probes) found on the oracle host, for each
profile. The build refuses a host define without a decision. Nothing probes
the build host.

| Host define (meson probe result) | ciuki-i686 | pe | Reason |
| --- | --- | --- | --- |
| `-DEGL_NO_X11` | kept | kept | no EGL/X11 in either profile; inert |
| `-DENABLE_ST_OMX_BELLAGIO=0` | kept | kept | no OpenMAX frontend |
| `-DENABLE_ST_OMX_TIZONIA=0` | kept | kept | no OpenMAX frontend |
| `-DHAS_SCHED_GETAFFINITY` | dropped | dropped | newlib declares sched_getaffinity but the SDK libc has no definition; msvcrt has none (one CPU on the baseline) |
| `-DHAS_SCHED_H` | kept | kept | sysroot <sched.h>; PE: sdk/mesa/compat-pe/sched.h (sched_yield) |
| `-DHAVE_CET_H` | dropped | dropped | x86-64 CET header; i686 has none |
| `-DHAVE_DIRENT_D_TYPE` | kept | dropped | CiukiOS <dirent.h> has d_type (CIUKI_DIRENT_METADATA); msvcrt has no dirent |
| `-DHAVE_DLADDR` | dropped | dropped | no dynamic loader API in either profile (static native programs; PE modules are loaded by opengl32, not by Mesa) |
| `-DHAVE_DLFCN_H` | dropped | dropped | as HAVE_DLADDR |
| `-DHAVE_DL_ITERATE_PHDR` | dropped | dropped | as HAVE_DLADDR (build-id lookup of the disk cache) |
| `-DHAVE_ENDIAN_H` | kept | kept | <endian.h> is compat/ciuki/endian.h (newlib <machine/endian.h>; PE: little endian) |
| `-DHAVE_FLOCK` | dropped | dropped | newlib declares flock, the SDK libc has none; only the disk cache uses it |
| `-DHAVE_FUNC_ATTRIBUTE_ALIAS` | kept | dropped | COFF has no ELF symbol aliases (meson answers no for windows targets) |
| `-DHAVE_FUNC_ATTRIBUTE_CONST` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_FLATTEN` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_FORMAT` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_MALLOC` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_NORETURN` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_PACKED` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_PURE` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_RETURNS_NONNULL` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_UNUSED` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_VISIBILITY` | kept | dropped | ELF visibility; COFF exports come from the .def file |
| `-DHAVE_FUNC_ATTRIBUTE_WARN_UNUSED_RESULT` | kept | kept | clang |
| `-DHAVE_FUNC_ATTRIBUTE_WEAK` | kept | dropped | ELF weak definitions; not relied on in a PE image |
| `-DHAVE_GETRANDOM` | dropped | dropped | no getrandom(2); util/rand_xor seeds from the clock |
| `-DHAVE_LIBDRM` | kept | kept | the module carries the libdrm personality (sdk/gallium/libdrm.c) |
| `-DHAVE_LINUX_FUTEX_H` | dropped | dropped | no futex: simple_mtx is the c11 mtx_t (util/simple_mtx.h) |
| `-DHAVE_MEMFD_CREATE` | dropped | dropped | no memfd_create(2) |
| `-DHAVE_MKOSTEMP` | kept | dropped | newlib provides mkostemp; msvcrt has none |
| `-DHAVE_POSIX_MEMALIGN` | kept | dropped | newlib provides posix_memalign; PE uses Mesa's own aligned allocator (util/os_memory_aligned.h) |
| `-DHAVE_PROGRAM_INVOCATION_NAME` | dropped | dropped | glibc only |
| `-DHAVE_PTHREAD` | kept | kept | c11/threads.h needs threads_posix.h (it has no other non-Windows path): native libpthread; PE: compat/pe/pthread.h over kernel32 |
| `-DHAVE_PTHREAD_SETAFFINITY` | dropped | dropped | no affinity API |
| `-DHAVE_QSORT_R` | kept | kept | newlib qsort_r (GNU signature under _GNU_SOURCE); PE: the module's own qsort_r (compat/pe_runtime.c): without it util_qsort_r needs thread_local |
| `-DHAVE_RANDOM_R` | dropped | dropped | glibc only |
| `-DHAVE_STRTOK_R` | kept | kept | newlib strtok_r; PE: compat/pe_runtime.c |
| `-DHAVE_SYS_SHM_H` | dropped | dropped | no System V shared memory |
| `-DHAVE_TIMESPEC_GET` | dropped | dropped | neither C library has C11 timespec_get |
| `-DHAVE_UINT128` | dropped | dropped | i686 has no __int128 |
| `-DHAVE___BUILTIN_BSWAP32` | kept | kept | clang |
| `-DHAVE___BUILTIN_BSWAP64` | kept | kept | clang |
| `-DHAVE___BUILTIN_CLZ` | kept | kept | clang |
| `-DHAVE___BUILTIN_CLZLL` | kept | kept | clang |
| `-DHAVE___BUILTIN_CTZ` | kept | kept | clang |
| `-DHAVE___BUILTIN_EXPECT` | kept | kept | clang |
| `-DHAVE___BUILTIN_FFS` | kept | kept | clang |
| `-DHAVE___BUILTIN_FFSLL` | kept | kept | clang |
| `-DHAVE___BUILTIN_POPCOUNT` | kept | kept | clang |
| `-DHAVE___BUILTIN_POPCOUNTLL` | kept | kept | clang |
| `-DHAVE___BUILTIN_TYPES_COMPATIBLE_P` | kept | kept | clang |
| `-DHAVE___BUILTIN_UNREACHABLE` | kept | kept | clang |
| `-DMAJOR_IN_SYSMACROS` | kept | kept | compat/ciuki/sys/sysmacros.h (glibc encoding): vmw_screen.c:40-59 keys its screen table on major/minor of st_rdev |
| `-DMESA_EXECMEM` | dropped | dropped | lead decision D6 (W^X): mapi/u_execmem.c takes its no-execmem path; rtasm_execmem.c asks mmap for PROT_READ/PROT_WRITE/PROT_EXEC, which the CiukiOS kernel (proc/uaddr.c ua_protection) and the PE module (platform/pe_files.c mmap) refuse, so translate_sse never gets code memory and translate_create returns translate_generic |
| `-DNDEBUG` | kept | kept | release build (b_ndebug=if-release) |
| `-DPACKAGE_BUGREPORT="https://gitlab.freedesktop.org/mesa/mesa/-/issues"` | kept | kept | upstream |
| `-DPACKAGE_VERSION="21.3.9"` | kept | kept | upstream |
| `-DUSE_ELF_TLS` | dropped | dropped | no compiler TLS: the SDK refuses it, and a Win98-class loader gives no static TLS to a DLL loaded at run time; glapi uses its tss path (u_current.c) |
| `-DUSE_GCC_ATOMIC_BUILTINS` | kept | kept | clang; i686 has lock cmpxchg8b |
| `-DUSE_SSE41` | dropped | dropped | no SSE4.1 on the baseline; native tasks run with SSE disabled |
| `-DUSE_X86_64_ASM` | dropped | dropped | x86-64 assembly; the profiles use the C paths (glapitemp.h dispatch) |
| `-DVK_USE_PLATFORM_DISPLAY_KHR` | kept | kept | inert (no Vulkan) |
| `-D_FILE_OFFSET_BITS=64` | kept | dropped | newlib accepts it; msvcrt has no off64 variants |
| `-D_GNU_SOURCE` | kept | kept | GNU qsort_r/strndup prototypes (newlib); inert for the Wine headers |
| `-D__STDC_CONSTANT_MACROS` | kept | kept | C++ <stdint.h> macros |
| `-D__STDC_FORMAT_MACROS` | kept | kept | C++ <inttypes.h> macros |
| `-D__STDC_LIMIT_MACROS` | kept | kept | C++ <stdint.h> macros |

Defines with no meson probe: `DETECT_OS_UNIX=1` (`src/util/detect_os.h`
knows only the systems it lists and defaults the rest to 0; a predefined
value stands), so `os_time.c`, `os_file.c` and `u_debug.c` take their POSIX
paths. One vendored file was added for the profiles:
`include/GLES/glplatform.h` (byte-identical archive member, SHA-256
`857bf0685ecb0dddf692157ea9ef98c95e9f58b5ed0c41b26fd3fe51ed1a3624`, Apache-2.0
notice in `NOTICE.txt`): `src/mapi/glapi/glapi_dispatch.c:44` compiles the C
dispatch, which includes it (line 94), when `USE_X86_64_ASM` is off.

#### 13.3.3 Threads, endianness, executable memory, C library gaps

- **Threads.** `HAVE_PTHREAD` stays in both profiles:
  `include/c11/threads_posix.h` is the only non-Windows C11 threads path,
  and `src/util/u_thread.h` uses pthread barriers whenever it is set (its
  mutex/condvar fallback is only for Apple and Haiku). `ciuki-i686`: the
  SDK's libpthread plus `posix_ext.c` (`pthread_barrier_*` with
  `u_thread.h`'s own fallback algorithm, lines 305-351;
  `pthread_mutex_timedlock` polling `trylock` against the absolute
  `CLOCK_REALTIME` deadline in 1 ms steps; `pthread_getcpuclockid` = the
  process CPU clock; `sched_yield`). `pe`: `compat/pe/pthread.h` over
  `kernel32` (`platform/pe_pthread.c`: critical sections, which are
  recursive, so a `PTHREAD_MUTEX_NORMAL` relock by its owner — undefined in
  POSIX — succeeds; condition variables; TLS slots; `CreateThread`; zero
  static initializers set up on first use under an interlocked state word;
  key destructors at thread end and `DLL_THREAD_DETACH`). Threads are
  unnamed: `u_thread.h:150`'s `#warning` for `pthread_setname_np` is
  silenced in the glue (`-Wno-#warnings`). No compiler TLS
  (`USE_ELF_TLS` dropped): the SDK refuses it and a Windows 98-class loader
  gives no static TLS to a DLL loaded at run time; glapi uses its `tss`
  path (`src/mapi/u_current.c`).
- **Endianness.** `HAVE_ENDIAN_H` stays: `compat/ciuki/endian.h` forwards to
  newlib's `<machine/endian.h>`; `compat/pe/endian.h` states little endian.
- **Executable memory (D6).** `MESA_EXECMEM` is dropped: `mapi/u_execmem.c`
  takes its no-execmem path; `rtasm_execmem.c` asks `mmap` for
  `PROT_READ|PROT_WRITE|PROT_EXEC`, which the kernel (`proc/uaddr.c`
  `ua_protection`) and the PE module's `mmap` refuse, so `translate_sse`
  never gets code memory and `translate_create` returns
  `translate_generic`.
- **Names the C libraries lack** (each file cites its users):
  `ciuki_gallium_config.h`/`posix_ext.c`: `access`, `readlink` (−1/ENOENT,
  upstream's answer when `/proc/self/exe` is missing), `sync` (no-op),
  `sysconf(_SC_NPROCESSORS_ONLN)` = 1 (`radeon_drm_winsys.c:393`; the SDK's
  `sysconf` knows only `_SC_PAGESIZE`..`_SC_THREAD_STACK_MIN`), `NSIG` 65,
  `ERESTART` = `EINTR` (as upstream on the BSDs, `vmw_screen_ioctl.c:78-81`;
  Linux's never reaches user space), `ETIME` 62 (`libsync.h:118`,
  module-internal). `compat/ciuki/sys/sysmacros.h` (both profiles):
  `major`/`minor`/`makedev` in glibc's 32-bit encoding, so
  `MAJOR_IN_SYSMACROS` is now kept (`vmw_screen.c:40-59`).
  `compat/ciuki/sys/poll.h`: the historic name of the SDK's `<poll.h>`
  (`libsync.h:37`). `compat/ciuki/sys/ioctl.h` (both profiles) also gives
  the `_IO*` encoding, as Linux's `<sys/ioctl.h>` does (`libsync.h:94-97`).
  PE only: `platform/pe_runtime.c` (DLL entry: `.ctors` once at process
  attach, the `atexit` list in reverse at process detach; POSIX names over
  msvcrt/kernel32; an import msvcrt lacks is answered by defining its
  `__imp__` pointer, the classic recipe's technique), `pe_math.c` (the C99
  functions msvcrt.dll lacks: `trunc`/`round`/`rint` families, `fmax`/`fmin`,
  `log2`, `exp2f`, `fmaf` correctly rounded, `fma` faithful, the UCRT
  classification functions Wine's `<math.h>` uses), `pe_libc.c`
  (`strtok_r`, `strndup`, `qsort_r` with the GNU signature, the i386
  64-bit division helpers), `PATH_MAX` = `_MAX_PATH`, a 64-bit `off_t`
  (13.3.4).

#### 13.3.4 PE descriptors of the libdrm personality (amendment to 7.4)

Mesa's winsys duplicate, inspect and close the DRM descriptor they are
given (`radeon_drm_winsys.c:832-848`, `nouveau_drm_winsys.c:52-75`,
`vmw_screen.c:138-153`: `os_dupfd_cloexec` = `fcntl(F_DUPFD_CLOEXEC)`,
`fstat`, `close`; `util/u_hash_table.c:57-90` keys screens by
`st_dev`/`st_ino`/`st_rdev`). `msvcrt.dll` has no `fcntl` and no device
files, so the PE module has its own descriptor layer
(`platform/pe_files.c`):

- `cg_drm_open` (`libdrm.c`) takes a new **DRM open description** from
  `ciuki_pe_drm_descriptor()`: a number ≥ `0x4300` (64 numbers, 8
  descriptions). `dup` and `fcntl(F_DUPFD[_CLOEXEC])` give further numbers
  naming the same description; `F_GETFD` answers `FD_CLOEXEC`; `close`
  releases one number and the description with its last one; `read`/`write`
  answer `EINVAL`, `lseek` `ESPIPE`, `isatty` 0.
- `fstat` of a DRM number: `S_IFCHR|0666`, `st_dev` `0x4300`, `st_ino` the
  description + 1, `st_rdev` `226 << 8` (Linux's DRM major): every
  duplicate has the identity of its description and different descriptions
  differ, which is what `libdrm.c`'s `device_of` and `u_hash_table.c`
  compare. Descriptors below `0x4300` are msvcrt's, passed through.
- Mappings: a DRM descriptor's `mmap` is the personality's (`cg_drm_mmap`,
  bound by `drm_platform.h` in the winsys units: a `CG_DRM_IOCTL_MAP`
  request, 13.1); anonymous mappings are `VirtualAlloc`'d (zeroed, whole
  regions released by `munmap`), `PROT_WRITE|PROT_EXEC` together is refused
  with `EACCES` (D6), `MAP_FIXED` `EINVAL`, any other descriptor `ENODEV`;
  `mprotect` follows W^X. `off_t` is 64-bit in the PE profile
  (`compat/pe/posix.h`): `src/gallium/auxiliary/os/os_mman.h:69-72` asserts
  it in every winsys that maps objects, and a GEM object's fake mmap offset
  lies above 4 GiB on 32-bit Linux too (`include/drm/drm_vma_manager.h:40-41`:
  256 MiB plus up to 4 GiB). No imported msvcrt function takes `off_t`
  (Wine declares them with `_off_t`/`long`), so only the module's own
  declarations change.
- **Interface change for fx-r300/fx-svga/fx-nv30:** `drm_platform.h` now
  also binds `ioctl(fd, request, arg)` to the personality's `drmIoctl` (a
  winsys calls `ioctl(2)` directly at `radeon_drm_bo.c:1346`,
  `DRM_IOCTL_GEM_FLINK`; neither profile's C library has an `ioctl`, and a
  module DRM descriptor speaks only through its display's ioctl path). The
  forced include is unchanged; each lane updates its `PATCHES.md` row.
- `poll` (`compat/pe/sys/poll.h`, `libsync.h:37` `sync_wait`): no
  descriptor of a Win32 module is pollable (no msvcrt `poll`, no Winsock
  import), so every entry with a descriptor reports `POLLNVAL` and
  `sync_wait` fails with `EINVAL` (`libsync.h:57-60`); the kernel exports
  no `sync_file` descriptors (4.5), so the path is not reached.
- **errno.** `drmIoctl` sets the kernel's (Linux) numbers. msvcrt and the
  CiukiOS set agree on 1-34; the family drivers and winsys compare only
  names in that range (`EACCES`, `EBUSY`, `EINVAL`, `ENOMEM`, `EFAULT`,
  `EINTR`: grep of `wt/r300`, `wt/svga`, `wt/nv30` at the revisions of
  13.3.6). Rule: a PE family unit that compares a name above 34 with a
  kernel answer is compiled with the kernel's numbers, as
  `profiles.PE_KERNEL_ERRNO_UNITS` does for `drm_wire.c` and `device.c`.

#### 13.3.5 Module selection in opengl32 (D1, D4; amendment to 7.2)

`sdk/win32/opengl32/module.c` (`module.h`), following the Windows OpenGL
runtime's ICD model (the runtime reads the name of the ICD the display
driver registers and loads it: Microsoft, "Loading an OpenGL Installable
Client Driver",
<https://learn.microsoft.com/en-us/windows-hardware/drivers/display/loading-an-opengl-installable-client-driver>):

- One module serves a process. The **classic** table is the static Mesa
  7.11.2 core linked into `opengl32.dll`; a **Gallium** table is filled from
  the family's DLL by `GetProcAddress`, all 26 entries or none
  (`cm_platform_*`, `cm_create`..`cm_get_cost`, the swap-control trio, the
  12 `cm_device_*` functions `opengl32` calls); the DLL's
  `cm_platform_initialize` runs once at selection, and `opengl32`'s
  shutdown reaches only the selected module.
- DLL names: family 11 `ciukigl-r300.dll`, 12 `ciukigl-nv30.dll`, 13
  `ciukigl-svga.dll`, 14 `ciukigl-i915.dll`, 24 `ciukigl-chrome9.dll`
  (fx-chromeh6 part 4: the Mesa 26.2.2 Chrome9 driver back-ported onto the
  21.3.9 core; its own winsys, `chrome9_drm.c`), softpipe (`0x8001`)
  `ciukigl-softpipe.dll`; families 0-10 select the classic module.
- `gl_module_select(family)`: 1 when that module now serves (or already
  served) the process; 0 when the DLL does not load or lacks a boundary
  function (unloaded again; recorded once per family:
  `[gl] module refused dll=<name> reason=load|export [name=<function>]`;
  the context keeps the software provider); −1 once another module serves
  the process (`mesa_dispatch.inc` caches entry points).
- The first device of the process decides. **Amended by fx-i740 round 6
  (lead decision 2026-11-28, option (a)), superseding the text that
  follows it:** as Windows 98's `opengl32` reads the ICD the display driver
  registered (the `OpenGLDrivers` registry value, e.g. Intel's i740
  `gfx.inf` line 348, `"gfxdrv"="gfxglicd"`) before its one
  `DrvCreateContext`, `mesa.c` (`preselect`) sends one read-only DRM
  `QUERY` when no module serves the process yet, selects the module of the
  family its reply names (`ciuki_drm_info.driver`) and then sends the one
  `OPEN` (or the capability context's probe `QUERY`). The first device of
  a process therefore costs one `QUERY` more for every family, classic
  ones included, and no module ever opens and closes a family it has no
  `cm_driver` for. Once a module is selected no `QUERY` is added. If that
  `QUERY` fails, the earlier rule still applies: the module in use (classic
  until a selection) makes the attempt; `mesa.c`'s `exchange` records the
  family of every successful DRM `OPEN`/`QUERY` reply; when the reply
  names a module family, the classic adapter has refused it
  (`sdk/mesa/device.c` has no `cm_driver` for it and closes the `OPEN`),
  so `opengl32` selects the family's DLL and repeats the attempt once. A
  successful attempt fixes that module for the process. Evidence:
  `tests/host/test_wgl_module_open.py` (production `opengl32` with fake
  modules: first device `QUERY`, `OPEN` for a module family and for a
  classic one, `QUERY`, probe `QUERY` for a capability context, and the
  fallback `QUERY` refused, `OPEN`, `CLOSE`, `OPEN`) and every family's WGL
  test (`tests/host/mesa_open_sequence.h`: the exact DRM wire until the
  first context is current). *Superseded text (round 4):* "with no request
  beyond today's for the classic families ... A first design asked a
  separate `QUERY` before every first open; it was dropped because a
  `QUERY` runs the family driver's `open` in planning mode
  (`drm/drm.c:222-246`), an extra kernel request that the window-refusal
  model of the MGA WGL test counts (`mesa_window_refusal.h:115`)." The
  planning-mode `QUERY` is still an extra kernel request, once per
  process (again only while no `QUERY` has succeeded: a family whose
  kernel refuses it leaves the module unselected and the D1 attempt
  decides). The window-refusal model's `OPEN` counters do not change:
  every family's DRM model answers the `QUERY` as its kernel owner does,
  planning the layout with no private device (`*_mesa_owner.c`
  `CIUKI_DRM_QUERY` branches; the MGA, SiS and Unichrome WGL mocks were
  corrected to this in fx-i740 round 6). Wire per family until the first
  current context (window drawable first where the test has one, its
  `OPEN` refused): Savage `QO`, MGA/SiS/Unichrome/i915/nouveau `QOO`,
  Radeon `QOO` then `OO` for its later chip sessions, Rage 128 `QQOO`,
  i810 and Voodoo3 `QQO` (capability context first), VSA-100 32 bpp
  `QQOO`, Mach64 `QQQQO` (capability contexts first).
- `opengl32.dll` imports only `GetModuleHandleA`/`GetProcAddress` from
  `kernel32` (`scripts/win32/opengl32.py`); `LoadLibraryA`, `FreeLibrary`
  and `GetEnvironmentVariableA` are looked up through them, as `census.c`
  does.
- **D4.** `CIUKI_GL_SOFTWARE=softpipe` (exactly; read once per process)
  makes a context without a hardware lease (not a capability context, with
  a RAM back buffer) a softpipe context of `ciukigl-softpipe.dll`, drawing
  into the software provider's XRGB8888 back buffer at the bind size; any
  other value or none keeps the fixed-function software provider (the
  default). Its frames take the software presenter's path (`present.c`,
  `gl_mesa_present` answers −2), `glFlush`/`glFinish` of the front call
  `gl_present`, swap control is the software provider's timed wait
  (`gl_mesa_software`, `swap_control.c`), a drawable resized after the bind
  refuses frames (recorded once), and softpipe contexts share only with
  softpipe contexts. Because one module serves a process, a process that
  chose softpipe gets no hardware module afterwards (−1).
- **Boundary (7.2):** the Gallium module now exports fx-cxwglswap's
  swap-control trio too: `cm_swap_control` 0, `cm_set_swap_interval` −22
  for a negative interval else −95, `cm_wait_swap` −95, the classic
  loader's answers for a driver without `swap_interval`/`wait_swap`
  (`sdk/mesa/loader.c`); 14 `cm_*` + 17 `cm_device_*` = 31 exports. A
  Gallium hardware family gains swap control when its winsys reaches the
  vblank service (12.5).

#### 13.3.6 Measurements (2026-11-25, host tools; baseline: `hardware-baseline.md`, 128 MiB reference gate, 64 MiB scope target)

Core module (`tests/host/test_gallium_profiles.py`,
`build/host/gallium-profiles/measurements.json`):

| Item | Measured | How |
| --- | --- | --- |
| `ciukigl-softpipe.dll` | file 8 628 224 B; `SizeOfImage` 9 150 464 B (`.text` 5 663 293, `.rdata` 1 367 208, `.data` 1 862 788 incl. BSS, `.reloc` 246 312) | `llvm-readobj --file-headers --sections` |
| `ciuki-gallium.o` in a native program | +7 263 010 B text, +1 348 972 B data, +524 980 B BSS over the baseline program (39 096/1 840/1 636); program `PT_LOAD` total 9 179 538 B | `ciuki-cc` static links of `gallium_native_link.c` with and without the module, `llvm-size`, `llvm-readelf -l` |
| softpipe context, PE module under Wine (64x48 drawable) | msvcrt heap +204 041 136 B at `cm_create`; +807 948 B more after one frame; 262 468 B left after `cm_destroy` (module still loaded) | `_heapwalk` in `gallium_pe_wine.c` |
| softpipe context, host twin (x86-64 `libciuki-gallium.so`, 640x480) | heap +209 620 336 B at `cm_create`; resident set +60 030 976 B (57.2 MiB) at `cm_create`, +71 380 992 B (68.1 MiB) through one frame; 18 518 016 B resident after `cm_destroy` | `mallinfo2`, `/proc/self/statm` (`gallium_module_select_test measure`) |

The context cost is upstream softpipe's: `softpipe_create_context`
allocates `tex_cache[PIPE_SHADER_TYPES][PIPE_MAX_SHADER_SAMPLER_VIEWS]` =
6 × 128 texture tile caches (`sp_context.c:266-273`, `sp_context.h:206`),
each 16 entries of 32×32×4 floats = 256 KiB (`sp_tex_tile_cache.h:68-91`),
192 MiB in all, and the constructor writes one word in each 16 KiB entry
(`sp_tex_tile_cache.c:47-64`), so 768 × 16 pages = 48 MiB become resident at creation.
That exceeds the 64 MiB target and most of a 128 MiB machine (decision R4-G1 of the round 4 report).

Family drivers (lanes' branches read with `git archive` into
`build/gpuplat/r4-<family>/`; their manifest units missing from this
lane's manifest compiled with this lane's profiles, including the lanes'
pinned libdrm 2.4.110 headers and `drm_platform.h` in the winsys
libraries; sums of `.text*`/`.rodata*`/`.rdata*`/`.data*`/`.bss*` of the
objects with `-ffunction-sections`, before `--gc-sections`/`/opt:ref`, so
upper bounds; the family glue of each lane is not included):

| Family (revision) | Units | `pe` code / rodata / data / bss (B) | `ciuki-i686` code / rodata / data / bss (B) |
| --- | --- | --- | --- |
| r300 (`wt/r300` 6a7e901a0) | 62 of 62 (libr300 57, libradeonwinsys 4, galliumvl stub 1) | 240 412 / 23 036 / 0 / 40 | 222 828 / 51 735 / 0 / 44 |
| svga (`wt/svga` eed564702) | 70 of 70 (libsvga 57, libsvgadrm 13) | 302 140 / 51 634 / 2 160 / 406 | 293 850 / 64 761 / 1 912 / 406 |
| nv30 (`wt/nv30` ddc10730a) | 85 of 113 | 436 834 / 91 793 / 4 576 / 588 | 445 126 / 104 800 / 4 576 / 592 |
| i915 (`wt/i915` a95e6362d) | — | no Gallium manifest on that branch (round 1: classic Mesa 7.11.2 i915 and the Linux i915 subset) | — |

nv30: the 28 units of libnouveau's NV50+ shader compiler
(`src/gallium/drivers/nouveau/codegen/nv50_ir*.cpp`) need `<deque>`,
`<map>` and `<set>`, which the profiles' C++ subset does not have
(decision R4-G2). Every other family unit compiles unchanged in both
profiles after this round's additions (64-bit `off_t`, `ioctl` binding,
`poll`, sysmacros, `ERESTART`/`ETIME`, `PATH_MAX`, `sysconf`).
A family DLL is therefore ≈ the core (9.15 MB image) + 0.3–0.55 MB of
family code and data.

#### 13.3.7 Evidence still needed

- On CiukiOS: `ciukigl-softpipe.dll` loaded by the real `opengl32.dll`
  under the CiukiOS loader and kernel32 (QEMU, the lead), with the
  softpipe option; the native object in a CiukiOS program; the resident
  memory of a softpipe context on a 128 MiB profile.
- Family DLLs: each lane links `ciukigl-<family>.dll` with `link_pe(name=)`
  once its glue moves to the round 3/4 services; the selection path then
  runs against the real DLL in the host model and in QEMU.

### 13.4 IRQ attach on fx-legacydrm's DRI1 core

`linuxdrm/irq_kernel.c` (`irq_kernel.h`: `linuxdrm_kernel_irq_hooks(platform,
pci_func, owner)`) fills `irq_attach`, `irq_detach`, `irq_save`,
`irq_restore` with fx-legacydrm's unchanged kernel platform
(`drm/dri1_irq.c`, `drm/dri1_irq_kernel.c`, `wt/legacydrm` round 3 =
`a5a0a3faa`; the branch head `6031aabeb` has the same four files), so a
whole module and a classic DRI1 module reach the PCI line the same way and
never at once (the display slot is one):

| linuxdrm hook | on the DRI1 core |
| --- | --- |
| `irq_attach(irq)` | `dri1_kernel_claim(DRI1_DISPLAY_SLOT, func, owner)`: a firmware-proven shareable level route; `-ENODEV` (no route or pin) and `-EIO` (a line the registry quarantined) become `-ENODEV`, the layer's polled mode; `-EBUSY` (another owner) fails the module's `request_irq`; a claimed line other than the owner record's `irq` is released and refused (`-EINVAL`); then `dri1_init` of the slot's device, `dri1_kernel_bind`, `dri1_irq_install(line)`. The chain member's callback is `dri1_irq_dispatch` -> `linuxdrm_irq(linuxdrm_bound())` (the layer compares the pointer before using it) |
| `irq_detach(irq)` | `dri1_irq_uninstall` (the member stops entering the layer at once: `sources_masked`), or `dri1_irq_detach` on a retry after a refused chain removal (`-EBUSY` until the chain lets it go); then `dri1_kernel_bind(slot, NULL)` and `dri1_kernel_release` (`-EIO` for a quarantined claim: the member is gone, the slot records it) |
| `irq_save` / `irq_restore` | `dri1_kernel_platform.lock` / `unlock` |

Correction to 12.5: `dri1_init` requires one CRTC and the vblank hooks, so
the slot's device declares one CRTC whose hooks refuse (`-EINVAL`); a whole
module's vblank stays upstream `drm_vblank.c` inside the layer. `wake` and
`step` stay in the lane's platform record (12.1). Build: `irq_kernel.c`
includes `../drm/dri1_irq*.h`, so it is linked with the layer once
`wt/legacydrm` is integrated; until then the host tier builds it (and the
core's two units, kernel flags) against the pinned commit's files read with
`git show` into `build/host/linuxdrm-dri1/`, and it uses the tree's files as
soon as they exist.

### 13.5 What the family lanes see

- Module records written before round 4 bind unchanged: a `DRIVER_MODESET`
  module without a policy is OBJECTS (radeon_kms for fx-r300, vmwgfx for
  fx-svga where the DDX is UMS). fx-i915 and fx-nv30 declare
  `.kms = LINUXDRM_KMS_PROVIDER` with `LINUXDRM_SVC_KMS`.
- fx-r300 stands in for the KMS helper headers in its own
  `radeon_kms/include/ciuki_radeon_kms_kms.h` (`wt/r300` 6a7e901a0); with
  13.2 those come from the layer's compiled units instead (one copy).
- The KMS lookups are real: a module (or test) that hand-built CRTC lists
  for the round-3 stand-ins initialises its mode config with the KMS core
  (`drmm_mode_config_init`, planes, `drm_crtc_init_with_planes`), as
  `tests/host/linuxdrm/round3_driver.c` now does.
- Appended, optional: `linuxdrm_platform.hotplug`; `linuxdrm_ciuki_owner`
  `map_client`, `revoke_client`, `unmap_client`, `present_bo`; stats fields.
- `linuxdrm_close` answers `-EBUSY` while the file has client mappings.
- The kernel lane that links the layer adds `kernel.c`
  (`linuxdrm_kernel_vm_hooks`, `linuxdrm_kernel_owner_hooks`) and, with
  fx-legacydrm merged, `irq_kernel.c`. (Superseded in round 5, 14.1: one
  kernel platform record with every hook, `linuxdrm_kernel_vm_hooks` gone,
  `irq_kernel.c` listed and empty without the DRI1 core.)

### 13.6 Open, with the evidence each needs

| Piece | Status | Needs |
| --- | --- | --- |
| Kernel platform record (alloc, clock, log, wake/step) and the layer's link into `scripts/build_kernel.py` | page service, client mappings and IRQ hooks written (13.1, 13.4); the rest is the first module lane's | that lane's boot smoke; tester logs |
| IRQ hooks in the kernel build | host model and i686 objects against `wt/legacydrm` | fx-legacydrm merged; QEMU device IRQ; boards |
| Client mappings on real page tables | `uaddr.c`/`vmm.c` production code host-tested (fake physical memory) and end to end in the `-m32` personality tier | QEMU with a TTM module (vmwgfx or radeon); boards for WC through PAT |
| PAT write-combining | host-tested MSR/CR sequence | QEMU (TCG keeps PAT as an MSR only), then a Pentium III/Pentium 4 board: measured copy rate to a WC page |
| KMS PROVIDER with a real module | atomic and legacy test modules on the unchanged core | fx-i915 / fx-nv30 modules; QEMU `-vga std` has no PROVIDER module; boards |
| OBJECTS probe audit | rule written (13.2) | each OBJECTS lane lists what its probe programs (radeon: `radeon_fbdev_init`) |
| Firmware hook location | API done (12.6) | N6 |
| `drm_cache.c`, PRIME, syncobj | not compiled / refused | a module that needs them |

### 13.7 Round 4 record

Files: `src/kernel/include/ciuki/abi.h` (MAP/UNMAP/PRESENT records),
`tests/host/abi_layout_test.c`, `docs/developer-api.md`;
`src/kernel/core/mtrr.c`, `vmm.c`, `render3d_transport.c`
(`w32_render3d_locked`), `src/kernel/proc/uaddr.c`,
`src/kernel/include/ciuki/{mm.h,mtrr.h,uaddr.h}`,
`src/kernel/drivers/video/render3d.h`; `linuxdrm/` `adapter.[ch]`,
`map.c`, `kernel.c`, `kms.c`, `irq_kernel.[ch]`, `device.c`, `excluded.c`,
`mem.c`, `port.[ch]`, `linuxdrm.h`, `build.py`, `include/ciuki_linuxdrm.h`,
`include/linux/{fb,i2c,kfifo,sync_file}.h`; `third_party/linux-drm-6.1.100`
(89 new upstream files, notices, hashes, PATCHES.md items 28-34);
`sdk/gallium/{cg_drm.h,drm_wire.c,libdrm.c}`; tests
`tests/host/test_linuxdrm.py`, `linuxdrm/round4_driver.c`,
`linuxdrm/round4_kms.[ch]`, `linuxdrm/ciukimap_drm.h`,
`linuxdrm_kms_test.c`, `linuxdrm_irq_kernel_test.c`,
`gallium_map_{test,kernel,host}.[ch]`, `linuxdrm_test.c` and
`linuxdrm_round3_test.c` (refusal expectations), `linuxdrm/round3_driver.c`
(KMS core CRTC), `kernel_pde_test.c`, `mtrr_test.c`,
`proc/ua_device_test.c`, `scripts/test/host_kernel_tests.sh`. Item 3:
`sdk/gallium/profiles.py`, `build.py` (profiles), `frontend.c`
(swap-control trio), `libdrm.c` (PE descriptors), `drm_platform.h`
(`ioctl` binding), `compat/ciuki/`, `compat/cxx/`, `compat/pe/`,
`platform/` (`posix_ext.c`, `dl.c`, `os_misc.c`, `cxx_runtime.cpp`,
`pe_runtime.c`, `pe_pthread.c`, `pe_files.c`, `pe_math.c`, `pe_libc.c`);
`sdk/win32/opengl32/module.[ch]`, `mesa.[ch]`, `present.c`,
`swap_control.c`; `third_party/mesa-21.3.9/include/GLES/glplatform.h`
with its hash, notice and PATCHES.md row; tests
`tests/host/test_gallium_profiles.py`, `gallium_module_select_test.c`,
`gallium_pe_wine.c`, `gallium_native_link.c`, `gallium_pe_libc_test.c`,
`gallium_pe_math_test.c`, `gallium_cxx_subset_test.cpp`,
`test_gallium_core.py` (boundary). Verification:
`build/codex/gpuplat-report.md`, round 4 section.

## 14. Round 5: one platform with fx-svga, amendments, lead decisions (Interface)

Inputs: `git merge --no-commit --no-ff wt/beta-img53L` (69cdbdaf2, with
fx-svga round 4 at 2c8ba808d; conflicts in 11 files, resolved here), the
amendment list `build/codex/gpuplat-r5-items.md`, the lead's decisions on
round 4. fx-r300 round 5 reached the integration (225a5f8f0, 09:47) after
this merge started; its side of 14.3-14.4 is listed in 14.13.

### 14.1 One kernel platform, one PRESENT

- **Records and numbers** (`abi.h`): `struct ciuki_drm_map` (32 B),
  `struct ciuki_drm_unmap` (16 B), `struct ciuki_drm_present` (24 B:
  `handle`, `offset`, `pitch`, `width`, `height`, `cpp`);
  `CIUKI_DRM_IOCTL_TYPE` 0x43, `_MAP` 0xC0204301, `_UNMAP` 0x40104302,
  `_PRESENT` 0x40184303. fx-svga round 4 (first in the integration) and
  this lane's round 4 had chosen the same request (`_IOW('C', 3, 24 B)`)
  and the same layout for PRESENT: one record remains, under svga's name;
  this lane's `ciuki_drm_present_bo` is gone (it never reached the
  integration). No number is reused or renumbered; no syscall or message
  number is added (the requests travel in `CIUKI_DRM_CONTROL_REF`).
  `sdk/gallium/cg_drm.h` restates the three records (`drm_wire.c` asserts
  equality; `test_vmwgfx_port.py` checks PRESENT's).
- **Adapter** (`adapter.[ch]`): every type-`'C'` request is answered by the
  adapter and never reaches the module (unknown ones: `-ENOTTY`). PRESENT:
  the record's shape is checked (cpp 2 or 4, 1..8192 pixels each way,
  `pitch` >= a row) and goes to the owner's one hook
  `present_bo(ctx, file, record, lease)` with the layout the owner planned
  at the client's OPEN; without the hook `-ENOTTY` (the client's CPU path).
  An owner that presents with the CPU calls
  `linuxdrm_ciuki_present_view(file, record, &view)` (the module's vmap of
  the object, every row checked inside it; `-ENOENT` unknown handle) and
  `linuxdrm_ciuki_present_view_end`. MAP/UNMAP are 13.1's.
- **Kernel platform** (`linuxdrm/kernel.[ch]`, one file): fx-svga's
  allocation classes, clock, wait step, log, pinned DMA runs (MM_DMA, `mm_pin`)
  and statistics, plus this lane's memory types (`set_caching` =
  `vmm_direct_caching`), `vmap`/`vunmap` with the pages' own direct-map
  type, `unmap` = `linuxdrm_ciuki_revoke`, and the client-mapping owner
  hooks `linuxdrm_kernel_owner_hooks`. A DMA run whose pages are not
  write-back again at its free is retained, never handed back with another
  type. Interrupts: `linuxdrm_kernel_irq_route(record)` installs a display
  owner's routed-line service (irq_kernel.c's `linuxdrm_kernel_irq_hooks`
  fills such a record); without one, or when it answers `-ENODEV`, the
  polled mode N9. `-EBUSY` while a line is attached through the current
  route. `linuxdrm_kernel_vm_hooks` is gone (the record has every hook).
- **Build**: fx-svga's step in `scripts/build_kernel.py` (the layer's
  recipe, `scripts/linuxdrm_combine.py`, vmwgfx as the first module); the
  layer's kernel files are `adapter.c`, `kernel.c` and `irq_kernel.c`, the
  last compiled empty until fx-legacydrm's DRI1 core is in the tree
  (`__has_include`).
- **vmwgfx on the unified layer**: the owner carries the kernel's
  client-mapping hooks (the winsys' `os_mmap` of buffer objects, D2); the
  overlay's stand-ins for names the layer compiles since round 4 are gone
  (`drm_framebuffer_lookup`, `drm_mode_object_put`,
  `drm_modeset_lock_all/unlock_all`, `drm_sysfs_hotplug_event`,
  `memdup_array_user`, `struct sync_file` and the fd refusals, `struct
  device_driver`); its choice-only `vmw_kms_init` now initialises the mode
  configuration as upstream (`drm_mode_config_init`, limits;
  `vmw_kms_close` cleans it up), so `drm_dev_register`'s
  `drm_mode_config_validate`/`drm_modeset_register_all` walk empty lists;
  the OBJECTS guard gives a configuration without `fb_create` a refusal
  (`-EOPNOTSUPP`) where Linux would call NULL.
- Defect of round 4 found by the merge: `proc/surface.c` initialised
  `struct ua_shared` positionally, which `-Wextra -Werror` refuses since
  round 4 appended `fault`; designated initializers now. Every C file of
  the kernel build's main loop (547) compiles with the kernel flags.

### 14.2 Verifier sync service (fx-nv30 amendments 6 and 10, D5)

`linuxdrm.h`, interface as fx-nv30 proposed it, unchanged:

```c
struct linuxdrm_vsync {
    void *ctx;
    struct dma_fence *(*queue_prefix)(void *ctx, uint32_t range, uint32_t word);
    int (*engines_idle)(void *ctx);          /* may be NULL */
};
int linuxdrm_vsync(const struct linuxdrm_vsync *, uint32_t range, uint32_t word, unsigned timeout_ms);
```

From the module's own code inside a layer operation (its ioctl), never
from an interrupt. `queue_prefix` returns the prefix's fence (the layer
drops the reference), NULL when nothing was queued, or an `ERR_PTR`; the
layer waits on it uninterruptibly (`dma_fence_wait_timeout`,
1..`LINUXDRM_UNBOUNDED_WAIT_MS`), then polls `engines_idle` at its wait
steps (`-EBUSY` busy, 0 idle, other `-errno` stops) within the same bound.
An expired bound is the layer's hung wait: the device is quarantined and
the operation unwinds with `-ETIMEDOUT`. `-EIO` on a quarantined device,
`-EINVAL` for a bad record, a zero or unbounded timeout, or outside an
operation. Counted: `linuxdrm_stats.syncs`, `sync_refused`, `sync_wait_ns`.
An i915 gen2/gen3 verifier uses the same seam.

### 14.3 One copy of each shared Linux service

- `drivers/gpu/drm/drm_gem_ttm_helper.c` (with its header) is compiled
  once in the layer (`TTM_HELPER_UNITS`, the same lines as `wt/nv30`
  912b43fbd, amendment 9); fx-svga's copy is gone (its import lists both
  files as shared units); fx-r300 (`radeon_kms/build.py` `HELPER_UNITS`)
  and fx-nv30 delete theirs at their merges.
- `mm/dmapool.c` (`CONFIG_DMA_POOL`) compiled unchanged; the glue gives
  `struct device` its `dma_pools` list (initialised by
  `device_initialize`, `drivers/base/core.c:3152`), device attributes
  without sysfs, devres nodes (`devres_alloc/add/free/release` on the
  layer's managed actions) and `want_init_on_alloc/free`. vmwgfx's
  command-buffer headers use it (fx-svga's copy is gone).
- The PCI function vocabulary (`struct resource`, `struct pci_dev` with
  Linux's member names, `to_pci_dev`, `pci_resource_start/end/flags/len`)
  is the layer's; vmwgfx's overlay copy is gone; radeon_kms
  (`ciuki_radeon_kms_ldrm.h`, members `resource_start[]/resource_len[]`
  become `resource[]`) and nouveau61 (`ciuki_nv61_linux.h`) switch at
  their merges.
- The libdrm personality keeps its own copy of the display it opens a
  descriptor for (fx-svga finding F-G1): `cg_drm_display(fd)` returns the
  copy; a mapping keeps the `opaque`/`ioctl` pair its UNMAP needs, so it
  outlives its device's close. svga.c's per-screen copy is gone; nouveau's
  interim `sdk/gallium/nouveau/drm.c` (amendment 2) is deleted by fx-nv30 at
  its merge in favour of `libdrm.c`.

### 14.4 AGP

- **Rebind after eviction (N8, lead decision)**: listed patch
  `linuxdrm/patches/0001-ttm-agp-rebind-after-unbind.patch` on
  `ttm_agp_backend.c` (applied to a build copy; the vendored file stays
  the archive's): the kept `agp_memory` is bound again at the object's
  new place with its current pages, and a bound object's destroy frees it.
  Mainline (master, 2026-11-25) still has the v6.1.100 behaviour. With it,
  fx-r300 can return `radeon.agpmode` to the upstream default (AGP) and
  drop its D15 refusal.
- **`agp_kern_info.device`** (fx-r300 D17): `agp_copy_info` fills it with
  the host bridge the platform's seam reports (vendor, device, class
  `PCI_CLASS_BRIDGE_HOST`, no subsystem ids), as
  `drivers/char/agp/backend.c` sets `bridge->dev`; fx-r300's
  `ciuki_radeon_kms_agp_copy_info` interposition and its `UNIT_DEFINES`
  entry go at its merge.

### 14.5 Kernel-owned command memory (fx-nv30 amendment 8)

A module allocates the memory the GPU executes after verification (and
copies of data a verifier must read) as TTM kernel objects:
`ttm_bo_init_validate(bdev, bo, ttm_bo_type_kernel, placement, ...)`.
TTM gives a vma node (mmap offset) only to device and sg objects
(`ttm_bo.c` `ttm_bo_init_reserved`), so no client MAP can name a kernel
object; the module maps it with `ttm_bo_kmap`/`ttm_bo_vmap`, in any
placement, and it moves and is evicted like any TTM object (pin it with
`ttm_bo_pin` while the GPU may read it). No new layer interface.

### 14.6 PAT at boot (lead decision)

`core/main.c` calls `mtrr_pat_write_combining()` right after paging and the
kernel heap are up, before the registry and any driver, as Linux programs
PAT on the boot CPU (`mtrr_bp_init` -> `mtrr_bp_pat_init` -> `pat_init`).
Same sequence and refusals as 13.1; later requests find it done. QEMU TCG
keeps the MSR only; the boards' `[mm] pat write-combining result=` line is
the evidence.

### 14.7 softpipe and physical RAM (lead decision R4-G1 (a))

Superseded (16.4: owner decision 2026-11-25 14:35, no RAM floor). Round 5
made `opengl32` refuse `CIUKI_GL_SOFTWARE=softpipe` (the fixed-function
provider stayed) when `GlobalMemoryStatus` reported less than
`GL_SOFTPIPE_MIN_PHYS` = 240 MiB of physical memory (256 MB less up to 16 MB
a firmware or shared-memory display reserves; recorded once as
`[gl] module refused dll=ciukigl-softpipe.dll reason=physical-ram`).
Measured (2026-11-25, `test_gallium_profiles.py`): a softpipe context's
heap is about 204 MB under Wine (i686 PE module, msvcrt heap after
`cm_create`: 204 075 091 B) and 210 MB on the host twin
(209 620 336 B), of which 60.3 MB are resident at `cm_create` and 71.6 MB
after one 640x480 frame (host twin `/proc/self/statm`); these figures
stand.

### 14.8 KMS suspend/resume around DOS sessions (lead decision)

PROVIDER modules: `drm_mode_config_helper_suspend/resume` for atomic
modules (13.2, unchanged); a legacy (non-atomic) PROVIDER module cannot use
that helper (`drm_atomic_helper_suspend` duplicates atomic state), so it
keeps the legacy drivers' own sequence (radeon_suspend_kms/nouveau's nv04
display: DPMS off, `drm_helper_resume_force_mode`). UMS/OBJECTS modules:
the legacy path of 13.2 is enough (lead decision).

### 14.9 One profile module per family (D1)

`sdk/gallium/profiles.py` `FAMILY_LIBRARIES`/`FAMILY_GLUE`/`MODULE_FAMILIES`;
`build.py --profile ciuki-i686|pe --family softpipe|svga`. The host module
keeps every family of the shared manifest (the host tests drive them all);
a profile module carries the MG21 core with softpipe and at most one
hardware family (`families.c` by `CG_MODULE_FAMILY_*`). Measured
2026-11-25: `ciukigl-softpipe.dll` unchanged (821 upstream + 14 glue units;
svga's 70 units left out); `ciukigl-svga.dll` 891 upstream + 16 glue units,
8 975 872 B (`SizeOfImage` 9 506 816; `.text` 5 981 353, `.rdata`
1 392 474, `.data` 1 870 096 incl. BSS (1 350 144 in the file), `.reloc`
250 144), imports 82 msvcrt.dll names (all in Wine 10.0 msvcrt.spec) and
the 20 reviewed kernel32.dll names, exports the 31 `cm_*` names; SHA-256
`105c8974dd1accea22277f2e082f3bf3bcafe0ecd11c763c1e6a7f6554294f51`
(rebuilt identically). `test_gallium_profiles.py` builds and audits both
modules: the same i686/x87 opcode audit as softpipe's (596 TZCNT encodings
= BSF; XGETBV/FXSAVE only in `util_cpu_detect_once`; no vector register),
and each module's map holds `softpipe_create_screen` and only its own
family's code (`svga_screen_create` in the svga module only). Not run for
it yet: a Wine frame (no SVGA device there) and a CiukiOS loader run. A
lane adds its family's entry (nv30: its libraries in `FAMILY_LIBRARIES`,
the 28 NV50+ codegen units in `FAMILY_EXCLUDED_UNITS`; the link-time
reachability check of the lead's decision R4-G2 is the PE link's refusal
of any undefined name and the native module's `ciuki-cc --no-undefined`
link test).

### 14.10 BAR sizes at enumeration (fx-nv30 amendment 7, lead decision)

`core/registry.c` `pci_size_bars`: every BAR of a type-0 function is
sized once, at `pci_scan`, as Linux v6.1.100 `drivers/pci/probe.c`
`__pci_read_base` does at enumeration and as Windows 98's PCI bus
enumerator reports each device's resource requirements to the
Configuration Manager (Windows 98 Resource Kit, chapter 28,
"Configuration Manager"): memory and I/O decode off for the function
(never for a host bridge, Linux `quirk_mmio_always_on`), all ones written,
read back, the value restored (a 64-bit BAR's upper half too), the command
register restored, interrupts off and no log line meanwhile; the status
half is written as zero (nothing acknowledged). `pci_bar_bytes(func, bar)`
publishes the size (entries and inventory copies; `struct pci_func` keeps
its size, the owners' stack copies stay inside the 4 KiB frame); 0 for no
BAR, an all-ones answer, a base above 4 GiB or 2 GiB and more. The boot log
line is `[registry] N reservations, M PCI functions, K BARs sized`.
(Round 6, 16.1: every header type, the ROM and the flags, exactly as Linux
`pci_read_bases`; 2 GiB BARs published.) This reverses the registry's "read-only inventory" wording
(`device-manager.md` notes it); the display ownership gate still never
sizes (`display-driver-model.md`). Owners fill `linuxdrm_owner.bar_bytes`
from it (fx-nv30's `nouveau61_platform.c` sizing goes); the existing
classic owners keep their known sizes.

### 14.11 fx-nv30 amendments 11, 13, 14, 15

11, 13 and 14 are adopted unchanged (the hunks of `wt/nv30` 912b43fbd):
modules whose probe registers the `drm_device`; deferred work at a wait
step under only sleeping locks; total `__ffs64`; shmem backing files of
GEM objects (PATCHES.md item 39). 15: (a) the kernel side of MAP is 13.1
(system/GTT pages, D2; round 6, 16.5: VRAM objects too, D2 amended); a
VRAM object answered `EOPNOTSUPP` in round 5, where
fx-nv30's host stand-in maps VRAM aperture frames, so Mesa nv30's CPU
access to VRAM buffers must go through GART staging (its transfers mostly
do) or a D2 amendment for aperture mappings (decision needed); (b) the
32-bit Gallium module is 13.3 / 14.9 (`--family nv30` once fx-nv30 adds its
entry). The nv30 Mesa tier can then use the adapter's MAP as
`tests/host/gallium_map_test.c` does instead of its in-process fixture.

### 14.12 Lanes adopt

`drm_platform.h`'s `ioctl` binding (lead decision R4-G3; each lane's
PATCHES.md row); the layer's PCI vocabulary, `drm_gem_ttm_helper.c`,
`mm/dmapool.c` and the libdrm personality (14.3); `linuxdrm_vsync` (14.2);
`pci_bar_bytes` (14.10).

### 14.13 Open, with the evidence each needs

| Piece | Status | Needs |
| --- | --- | --- |
| fx-r300 round 5 merge (225a5f8f0) | not in this merge (landed after it) | delete its helper copy and `agp_copy_info` interposition, switch to the layer's `struct pci_dev`, agpmode back to AGP; its host suites on the result |
| fx-nv30 merge | amendments adopted with identical hunks | delete its `drm.c`, helper copy and PCI vocabulary; `--family nv30`; `linuxdrm_vsync` in `vpush.c` |
| BAR sizing at boot | host model (`registry_bar_size_test.c`) | QEMU boot smoke (lead); every tester log's `[registry]` line; a board with a 64-bit BAR |
| PAT at boot | host-tested sequence (13.1) | boot smoke; boards' `[mm] pat` line |
| svga family module | links, imports/exports and opcode audit (14.9) | CiukiOS loader run on an SVGA II host |
| IRQ route | host model | fx-legacydrm merged, then a module owner calling `linuxdrm_kernel_irq_route` (round 6, 16.8: merged; the default route needs no owner call) |

## 15. fx-r300 lane note (2026-11-25)

(Numbered 13 on the integration branch; renumbered 15 when the round-6
merge joined it with this lane's sections 13 and 14.)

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

  Round 7 (f7-family-radeon-r300.md 15; owner decisions of 2026-11-25
  14:35). Amendments implemented in the layer for this lane's needs, all
  appended and optional (NULL keeps the previous behaviour; vmwgfx and the
  layer's own suite unchanged and passing), listed for fx-gpuplat's review:
  (i) `struct linuxdrm_owner.io_ctx/io_map/io_unmap`: `ldrm_ioremap` of a
  BAR the owner does not map whole (`bar_map[b]` NULL) asks the owner for a
  mapping of only that range and `ldrm_iounmap` gives it back (the iomap
  slot remembers it), as Linux ioremap maps only what TTM asks for
  (`ttm_bo_ioremap`, `ttm_kmap_iter_linear_io_init`); this replaces (f)
  above: the R300 owner lends the whole VRAM aperture and maps on demand in
  a 32 MiB io window (r300 D21/D22 replaced, D24). (j) `struct
  linuxdrm_module.name_open`, the rule proposed for N5: clients never make
  global names (`GEM_FLINK` stays `-EOPNOTSUPP`); `GEM_OPEN` reaches upstream
  `drm_gem_open_ioctl` (still `DRM_AUTH`) only when the module admits the
  name for that file, else its `-errno` (`linuxdrm/device.c`); radeon admits
  only its scanout object's name, for the file its whole-mode layout named it
  for (r300 D25). (k) `struct linuxdrm_ciuki_owner.poll`: `ld_poll` calls the
  owner's maintenance before the layer's polled progress (an owner that parks
  its 3D claim between requests releases it there, mesa-drm-port.md L.8.1).
  (l) 14.4 says the upstream default of `radeon.agpmode` is AGP; Linux
  v6.1.100 `radeon_drv.c` 150 has `radeon_agpmode = -1` ("AGP Mode (-1 ==
  PCI)"): the lane keeps -1 as the default and admits 0/1/2/4/8 again (D15
  replaced), the AGP GART re-binding through patch 0001 (host evidence: TT
  → SYSTEM → TT objects re-bound and read by the CP, 3 of 3 modes).
  (m) The fork of this round changed `sdk/gallium/frontend.c display_valid`
  so a buffer-object family's display without process memory is valid
  (device present, 16/32-bit colour): needed for any Gallium hardware
  family's drawing context (r300 D26).

  Round 8 (f7-family-radeon-r300.md 16; owner decision 2026-11-25 15:32,
  lead decisions D24-D26). Layer changes implemented by this lane, listed
  for fx-gpuplat's review (D28), each optional and appended: (n) a freeable
  kernel ioremap (D24): `core/vmm.c vmm_ioremap/vmm_iounmap` (Linux
  `ioremap_wc`/`ioremap_uc`/`iounmap` for device memory in the vmap region,
  never RAM, never write-back, the PTE type every existing alias of the
  frames has, freed at the unmap) and `struct linuxdrm_platform.ioremap/
  iounmap`, which `ldrm_ioremap` uses for a range of an owner BAR that the
  owner neither maps whole nor maps through `io_map` (still only inside the
  owner's BARs; a cached request refused); this replaces (f) and the 32 MiB
  window of (i): radeon2d's `io_map` is now a thin policy (aperture bounds,
  16 live mappings, the count its claim release needs) over the same kernel
  call. (o) The kernel platform's AGP seam (`linuxdrm/agp_kernel.c`, 12.4's
  design, the slot kernel.h left to the first AGP module lane):
  `ciuki_agp_drm_*` for acquire/release/info/enable, `ciuki_agp_user_*` for
  memory, `ciuki_agp_flush`; the bridge brought up once per boot at the
  first request of a whole module being bound, with its owner function as
  the requester (`ciuki_agp_bringup`, then `ciuki_agp_set_master`); a
  refused bring-up answers `-ENODEV` (radeon: PCI GART);
  `cant_use_aperture` 1 (TT pages through the WC linear map). Only modules
  declaring `LINUXDRM_SVC_AGP` reach it. (p) radeon's default agpmode is 0
  (AGP at the highest mode, a deliberate difference from Linux's -1); the
  lane's 14.4/(l) note on the upstream default stands for Linux, CiukiOS
  now differs by owner decision. (q) Open for the layer: whether the
  display3d.cfg `agp=` switch (the Savage client's, default 0) should gate
  the whole-module seam (r300 D27).

## 16. Round 6: firmware hook, interrupt route, BAR sizing as Linux, one PCI vocabulary, VRAM mappings, AGP caching, owner quarantine (Interface)

Round 6 (2026-11-25, directive "Round 6") merged `wt/beta-img53L` (fx-r300
rounds 5-6, fx-legacydrm round 5 with the shared DRI1 interrupt core, the
audio, network and Savage lanes) and applied the lead decisions on round 5:
(1) BAR sizing for every device as Linux does; (2) softpipe floor 224 MiB
(replaced by the owner at 14:35: no floor, 16.4);
(3) one PCI vocabulary, adopted by fx-r300 and fx-nv30; (4) patch 0001
accepted; (5) D2 amended for VRAM objects; (6) vmwgfx's mode configuration
confirmed; N6 and N7. No `abi.h` record, syscall or message number changed.

### 16.1 BAR sizing for every device, as Linux `pci_read_bases` (lead decision 1)

`core/registry.c` `pci_size_bars` follows Linux v6.1.100
`drivers/pci/probe.c` line by line:

- which registers: `pci_setup_device` (1821-1985) calls `pci_read_bases`
  (322-345) with six BARs and the ROM at 30h for a normal header (1898-1902;
  a normal header whose class says PCI-PCI bridge is ignored, 1899-1900),
  two BARs and the ROM at 38h for a PCI-PCI bridge (1950-1958), one BAR
  and no ROM for a CardBus bridge (1968-1972, only with the CardBus class);
  `pci_read_bases` sizes nothing for a device with non-compliant BARs
  (326-327; the x86 list is `arch/x86/pci/fixup.c` 568-579
  `pci_invalid_bar`, eight Intel server devices);
- each register, `__pci_read_base` (177-320): unless the function is
  `mmio_always_on` (a host bridge: `drivers/pci/quirks.c` 197-208, an early
  class fixup that runs before the sizing, probe.c 1874-1875) the command
  register is read and, when memory or I/O decode is on, written with both
  off by a **word** write before the sizing and restored after it
  (187-195, 250-251; `PCI_COMMAND_DECODE_ENABLE`, 165) — per register, as
  Linux toggles it, and never the status half; the register is written with
  its value ORed with the mask (all ones for a BAR, `PCI_ROM_ADDRESS_MASK`
  for the ROM, keeping its enable bit), read back and restored (194-197);
  an all-ones answer is no BAR (`PCI_POSSIBLE_ERROR`, 205-213); a 64-bit
  memory BAR's upper dword is sized the same way and the next register is
  skipped (240-248, 336); the size is `pci_size` (111-131) of the answer;
- the flags: `decode_bar` (133-163) plus `IORESOURCE_SIZEALIGN`; the ROM
  `IORESOURCE_MEM | PREFETCH | READONLY | SIZEALIGN` and `ROM_ENABLE` when
  bit 0 was set (342-344, 231-233); 0 when the register could not be sized
  (308-309);
- the 32-bit kernel: a 64-bit BAR larger than 4 GiB is `UNSET | DISABLED`
  and one above 4 GiB `UNSET` (264-281, Linux's answer on a 32-bit bus
  address); its size is published as 0.

CiukiOS keeps interrupts off across each register's sizing (Linux only
forbids printk while decode is off). `pci_bar_bytes(func, bar)` publishes
the size and the new `pci_bar_flags(func, bar)` the flags (Linux's
`include/linux/ioport.h` values, `PCI_RES_*` in `registry.h`), for BARs
0-5 and `PCI_BAR_ROM` (6); the inventory's `bar[]` values stay those of
normal headers. The boot line is `[registry] N reservations, M PCI
functions, K BARs sized, R ROMs sized`. Round 5 refused a 2 GiB BAR (0);
round 6 publishes it (0x80000000). Host test: `tests/host/registry_bar_size_test.c`
(ten functions: host bridge, display with ROM, three 64-bit BARs, decode
off, all ones, 2 GiB, PCI-PCI bridge with ROM at 38h, CardBus, a
mismatched class, a non-compliant device; per-register word writes of the
command register counted, the status half never written).

Defect of round 5 found and fixed here: `probes/registry_probe.c` compiles
`registry.c` a second time with every name renamed into a fixture
namespace; round 5's `pci_bar_bytes` (a global) and its statics were not
renamed, so the kernel link would have defined `pci_bar_bytes` twice and
`tests/host/kernel_sync_test.c` did not compile. Every name of rounds 5-6
is now in that rename list (`cpu_outw` included, a fixture word write).

### 16.2 Kernel firmware hook (N6)

Lead decision N6: a firmware file keeps its Linux name below the FIRMWARE
folder (`FOLDER_ID_FIRMWARE`, `C:/System/firmware`) with at most one
subfolder level, and a manifest in the folder serves the kernel's check.

- Image (`scripts/build_image.py` `firmware_payloads`): destinations are
  `/System/firmware/<name>` or `/System/firmware/<vendor>/<name>`, each
  component `[A-Za-z0-9._+-]+` (the layer's `plain_name` rule), never
  `manifest.txt`; the subfolders are created; with a stage folder the
  function writes `manifest.txt` there and installs it at
  `/System/firmware/manifest.txt`: a comment line, then one line per
  installed file of `assets/firmware/manifest.json`, sorted, `<sha256 lower
  hex> <bytes> <name below the folder>`. `R300_cp.bin`/`R420_cp.bin` move
  to `/System/firmware/radeon/` (the names `r100_cp_init_microcode`
  requests); the classic flat files (`R100_cp.bin`, `R200_cp.bin`,
  `r128_cce.bin`) stay where their loaders read them.
- Kernel (`linuxdrm/firmware_kernel.c`, the platform's `firmware` and
  `firmware_release`): Linux reads the name below each `fw_path[]`
  directory with no checksum (`drivers/base/firmware_loader/main.c`
  487-580 `fw_get_filesystem_firmware`); CiukiOS has one directory and
  checks the manifest first: the manifest's size bounds its read (64 KiB
  at most), the name's line gives size and SHA-256, the file's size is
  compared before it is read, its bytes are hashed with the kernel's
  `sha256`; then a page run holds the bytes until `release_firmware`.
  Missing manifest, unlisted name or missing file: `-ENOENT` (Linux's
  answer for no file); size or digest that differs, a malformed line of the
  name, two directory levels: `-EINVAL`, recorded; interrupts disabled:
  `-EBUSY`. Thread context only (the system volume through `sysvc_table`,
  the path through `sysvc_folder_path`).
- With the hook in the platform a module declaring `LINUXDRM_SVC_FIRMWARE`
  binds on the kernel platform; fx-r300's handover owner, which asks the
  hook before it loads the module, finds the microcode. `RADEON_KMS_LINK`
  in `scripts/build_kernel.py` is now the whole link step (the lead's
  switch, then the boot-memory audit).

### 16.3 AGP/TT pages and PAT (N7)

Linux makes a write-combined TT page WC in the direct map
(`ttm_pool_apply_caching` -> `set_pages_array_wc`,
`arch/x86/mm/pat/set_memory.c` `_set_pages_array`: UC- first, then WC); the
kernel platform does the same through PAT index 1 (13.1, PAT programmed at
boot, 14.6). On a CPU without PAT (Pentium Pro, Pentium II, Celeron before
Coppermine), where Linux would leave such pages UC-, lead decision N7
keeps them write-back: `set_caching` answers the new
`LINUXDRM_CACHING_KEPT_WB`, the layer records the pages as cached (client
mappings and kernel views follow them: never a mixed alias), records once
"write-combining unavailable (no PAT)", and while such pages are bound in
the AGP aperture every client request (`linuxdrm_ioctl`) first writes the
CPU caches back through the seam's `flush` (`ldrm_agp_coherence`: the
aperture is not snooped, the client's stores through its write-back
mapping must reach memory first). The port's flush at every bind stays.
Kernel-side stores into bound pages remain the module's
`flush_agp_cache()`, as upstream requires of an AGP user (12.4). UC and WB
requests change the direct map on every CPU (PCD|PWT is UC without PAT).
Stats: `caching_kept_wb`, `agp_coherence_flushes` (appended to
`struct linuxdrm_stats`), `linuxdrm_kernel_stats.caching_kept_wb`.

### 16.4 softpipe without a RAM floor (owner decision, replaces lead decision 2)

Owner decision 2026-11-25 14:35: softpipe is always available, as upstream
(Mesa has no RAM gate for it). `opengl32`'s physical-RAM refusal of rounds
5-6 (`GL_SOFTPIPE_MIN_PHYS`, 240 then 224 MiB, `GlobalMemoryStatus`, the
`physical-ram` record) and its selection scenarios are removed;
`CIUKI_GL_SOFTWARE=softpipe` selects softpipe on every machine. The
measured footprint of 14.7 (about 204 MB of heap per context in the PE DLL)
stays the reference for what a small machine pays.

### 16.5 VRAM objects through the BAR window (lead decision 5, D2 amended)

Upstream radeon and nouveau fault a VRAM object into a client through the
aperture: `ttm_bo_vm.c` 223-245 inserts `ttm_bo_io_mem_pfn` frames with
`ttm_io_prot` for an `is_iomem` resource, and `radeon_ttm.c` 288-295 /
`nouveau_bo.c` 1129-1139 place `TTM_PL_VRAM` at the aperture's bus
address plus the object's offset, `ttm_write_combined`. `linuxdrm_map_pages`
now accepts such a frame (it used to refuse every frame that is not one of
the layer's pages) when it lies inside the VRAM the owner lent for 3D
(`vram_first .. vram_first + vram_bytes` of one of its BARs: never its
scanout, cursor, 2D reservations or registers) and is write-combined or
uncached, never cached (`EOPNOTSUPP` otherwise). The kernel side needed no
change: device areas carry the frame's memory type (13.1), WC being PWT
(PAT index 1) and, without PAT, UC- (PCD), which an MTRR write-combining
range over the aperture turns into WC. fx-nv30 amendment 15(a) is settled:
Mesa nv30's CPU access to VRAM buffers maps them as upstream does. Host
test: `gallium_map_test.c` (TT -> VRAM -> TT with the contents both ways
through the BAR window, a VRAM object's client stores seen by the module,
a cached I/O mapping of VRAM refused).

### 16.6 One PCI vocabulary (lead decision 3)

The layer's `ciuki_linuxdrm.h` holds `struct resource`, the
`IORESOURCE_*` flags and `resource_size`/`resource_type`, `struct
pci_bus` (`number`, `self`, `max_bus_speed` with Linux's `enum
pci_bus_speed`), `struct pci_dev` (Linux member names: identity, `devfn`,
`class`, `revision`, `irq`, `dma_mask`, `resource[DEVICE_COUNT_RESOURCE]`,
`pcie_cap`, `is_busmaster`, `msi_enabled`, `no_64bit_msi`, the platform ROM
copy), `PCI_ROM_RESOURCE`, `to_pci_dev` and the `pci_resource_start/end/
flags/len` macros. A module's glue fills its owner's function from
`struct linuxdrm_owner` (and, where it needs the decode flags,
`pci_bar_flags` of 16.1); configuration-space access, ROM, power and MSI
stay module glue on the owner's accessors.

fx-r300 (adopted in this merge): `ciuki_radeon_kms_ldrm.h` lost its
`struct pci_dev`, `struct pci_bus`, `to_pci_dev`, `DEVICE_COUNT_RESOURCE`,
`IORESOURCE_IO/MEM`, `pci_resource_start/len/flags`, the byte-order
macros, `sprintf` and the I2C types the layer carries since its round 4;
`device.c` fills `resource[0..2]` (BAR0 prefetchable VRAM, BAR1 I/O, BAR2
registers) and initialises the mode configuration as `radeon_modeset_init`
begins (`radeon_display.c` 1582-1583, cleaned at unload as 1656-1663) in
place of round 5's list initialisation; `port.c` lost `pci_resource_flags`,
the `agp_copy_info` interposition (the layer fills `agp_kern_info.device`,
D17) and `list_sort`; `excluded.c` lost the stand-ins of
`drm_kms_helper_poll_*`, `drm_modeset_lock_all/unlock_all`,
`drm_helper_hpd_irq_event`, `drm_helper_connector_dpms` and
`drm_helper_resume_force_mode` (the layer compiles those units); its copy
of `drm_gem_ttm_helper.c/.h` left `third_party/linux-radeon-6.1.100`
(`UPSTREAM.json` `round6_merge`, `PATCHES.md`). `test_radeon_kms.py`
passes on the result (kernel tier, host tier, R300 model).

fx-nv30 (`wt/nv30` at 1a6d74e69), at its merge, in
`nouveau61/include/ciuki_nv61_linux.h`: delete `IORESOURCE_IO/MEM`,
`DEVICE_COUNT_RESOURCE` (its 12 becomes the layer's 11; the module indexes
BARs 0-5 only), `struct resource`, `enum pci_bus_speed` (its PCIe subset),
`struct pci_bus`, `struct pci_dev`, `to_pci_dev` and the inline
`pci_resource_start/end/flags/len`; replace the `is_pcie` bit with the
layer's `pcie_cap` (its `pci_is_pcie` returns `p->pcie_cap != 0`, as
Linux's `pci_is_pcie`), keep `enabled`/`master` as glue state outside the
structure (or use the layer's `is_busmaster`); `device.c` keeps filling
`resource[i]` and sets `.flags` from `pci_bar_flags` when the owner passes
the registry function; size BARs through `pci_bar_bytes` (14.10); then
`test_nouveau61` (or its suite) on the result, expecting the same kind of
duplicate-definition removals as fx-r300 above.

### 16.7 An owner takes its bound device out of service (fx-r300 D20)

`linuxdrm_quarantine_by_owner(dev, reason)` (linuxdrm.h): from then on the
module's interrupt action is never dispatched (interrupt or polled mode:
`irq.c` `dispatchable`), and clients are refused with `-EIO`:
`linuxdrm_open`, `linuxdrm_ioctl` (except `DRM_IOCTL_GEM_CLOSE`, which still
releases), `linuxdrm_map`, `linuxdrm_map_pages` (no new fault reaches lost
hardware) and `linuxdrm_bo_vmap`; close and unmap still release. Unlike the
layer's own quarantine (a BUG or a hung wait keeps module and memory for
the boot, section 6), the owner's teardown still runs module code
(`linuxdrm_call`: stop the engine, force fence completion, fx-r300 13.4)
and `linuxdrm_unbind` unloads the module. Flags only: any context, also the
owner's interrupt-time loss detection; `linuxdrm_owner_lost(dev)` reads it;
stats `owner_lost`, `owner_lost_refusals`. The owner revokes its clients'
existing mappings itself (the adapter's `linuxdrm_ciuki_revoke`). fx-r300
adopts it in `radeon_kms_lost` in place of its own `disable_irq_nosync` and
local refusal (its lane's change: its LOST tests then assert the layer's
refusals).

### 16.8 The interrupt route on the DRI1 core (`irq_kernel.c` linked)

fx-legacydrm round 5's DRI1 core is in the tree, so `irq_kernel.c` is
compiled without its `__has_include` guard and the kernel platform routes
every whole module's `request_irq` through it with no owner wiring: the
platform's `irq_attach` asks, in order, the route an owner installed
(`linuxdrm_kernel_irq_route`), else the default route
(`linuxdrm_kernel_irq_default`: the PCI registry function with the active
device's owner `bus/slot/function` and IDs, whose `irq_line` must be the
requested line; `dri1_kernel_claim` on the DRI1 display slot), else the
polled mode (N9). `irq_detach` goes through the route that attached. The
chain member enters `linuxdrm_irq` of `linuxdrm_active()` — the device
being bound, else the bound one — and `linuxdrm_irq` now serves a device
during its probe (Linux delivers an interrupt as soon as `request_irq`
returns; radeon's ring and IB tests wait for one). A slot held by a
classic DRI1 owner answers `-EBUSY` (the one display owner rule). Host
tests: `linuxdrm_irq_kernel_test.c` (default route: found, refused for a
missing function, another device at the address or another line, kept
while attached), `linuxdrm_kernel_test.c` (owner route first, default
second, detach through the attaching route), `linuxdrm_round3_test.c`
(an interrupt raised inside the probe is handled there).

### 16.9 Decisions 4 and 6

Patch 0001 (AGP rebind after unbind, also freeing a bound object's
`agp_memory` at destroy) is the layer's first listed Linux change
(`linuxdrm/patches/`, `third_party/linux-drm-6.1.100/PATCHES.md` item 41),
unchanged. vmwgfx's `vmw_kms_init` initialises and cleans the mode
configuration the upstream way (14.1), unchanged.

### 16.10 Merge notes

- `sdk/gallium`: the r300 libraries and `r300.c` are listed in
  `profiles.FAMILY_LIBRARIES`/`FAMILY_GLUE`, so the softpipe and svga
  profile modules leave them out; `libdrm_radeon` is compiled for the host
  module only; the r300 module (`MODULE_FAMILIES`, its libdrm in the
  profile link) is fx-r300's to add; `families.c` lists r300 in the host
  module and in a `CG_MODULE_FAMILY_R300` module.
- `abi.h`: `CIUKI_DRM_WAIT_VBLANK` (12) and `CIUKI_DRM_AGES` (13) of
  fx-legacydrm beside this layer's MAP/UNMAP/PRESENT requests; no number
  reused.
- Integration defects met (not this layer's): `tests/host/devices_test.c`
  carried both lanes' lines of `second_nic_catalogue` after the
  integration merge 536f21b54 (fixed here as the union of the two NIC
  lists); `devices_test` still fails to link on the integration because
  `core/devices.c` references fx-audiomore's `audioroute_native_ops`,
  which that test does not link (left to the integration).

### 16.11 Open, with the evidence each needs

| Piece | Status | Needs |
| --- | --- | --- |
| Firmware hook (N6) | host model of the folder and manifest; image payload tests | QEMU boot with a first R300 open (lead), then an R300/R420 board's `[linuxdrm] firmware radeon/R300_cp.bin loaded` line |
| `RADEON_KMS_LINK` | the hook and the route are in the platform | the lead's switch and boot-memory audit |
| BAR sizing as Linux | host model of ten functions | QEMU boot smoke (`[registry] ... ROMs sized`); tester logs, a board with a PCI-PCI bridge and a CardBus bridge |
| Default interrupt route | host models (route, chain, probe-time interrupt) | QEMU smoke with vmwgfx (SVGA II IRQ) or an R300 board: `irq_mode` interrupt in the layer's stats |
| N7 without PAT | host model | a Pentium II with an AGP whole-module board (rare in the baseline) |
| VRAM client mappings | host end-to-end model | fx-nv30's Mesa tier through the adapter; an R300/NV3x board |
| Owner quarantine (D20) | host model | fx-r300's LOST path adopting it |
| fx-nv30 PCI vocabulary | steps in 16.6 | its merge |

### 16.12 fx-r300 Round 9 amendments (2026-11-26)

Listed layer glue changes, pending integration with the newer layer:
`linuxdrm_owner.step/step_ctx` carry per-device progress (the platform step
is the compatibility fallback). The common adapter requests a render minor
for DRIVER_RENDER drivers and keeps primary for other drivers. Queued IRQ
thread work checks owner loss, quarantine and disable/free before dispatch.
The R300 LOST path now calls `linuxdrm_quarantine_by_owner` (D20).

The kernel AGP seam now reports x86's `cant_use_aperture=0`. Only an
acquired bridge's reported aperture is admitted by `ldrm_agp_aperture`;
`ldrm_ioremap` maps it through the platform's freeable ioremap (not a BAR
owner's callback), rejecting cached requests and crossing ranges. Existing
map records retain the platform provenance for iounmap. The family contract
section 17 records research and the remaining full IRQ-thread service,
USERPTR and unified DDX presentation dependencies. No upstream byte changed.
## 17. Amendment requests from fx-nv30 round 2 (2026-11-25; pending this lane and the lead)

Renumbered 16-19 at fx-nv30 round 7 (2026-11-25), when the merge of the
integration (gpuplat round 5, 008d27d22) joined them with this lane's
sections 13-15. Status: amendments 2, 6-11, 13-15 are adopted or replaced
by section 14 (14.2 sync service, 14.3 one copy of each shared service and
the PCI vocabulary, 14.5 kernel BOs, 14.10 BAR sizes, 14.11 items 11/13/14
and 15) and by the lead's D2 amendment (gpuplat round 6 decision 5: a VRAM
object may be mapped by its client through the BAR window, write-combined);
the requests below are kept as the record of what was asked.

Numbered after this lane's own sections 11 (round 2 record) and 12
(round 3 interface) at the integration merge of 2026-11-25 (fx-nv30
round 4, lead decision 7); items keep their numbers 1-9 across the
fx-nv30 lists.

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

## 18. Amendment requests from fx-nv30 round 3 (2026-11-25; pending this lane and the lead)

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

## 19. Amendment requests from fx-nv30 round 4 (2026-11-25; pending this lane and the lead)

Round 4 of fx-nv30 runs the whole Linux 6.1.100 nouveau module (nvkm,
nvif and the 18 nouveau DRM units, unmodified apart from three listed
changes) on this layer, in host tests with `-m32`
(`tests/host/test_nv30_port.py`). Lead decisions of fx-nv30 round 4 on the
earlier items: 6 (sync) accepted as a generic service, interface below as
item 10; 7 (BAR sizes) and 8 (TTM kernel objects for command memory)
accepted for round 5 of this lane; 9 applied (`drm_gem_ttm_helper.c` in
`TTM_HELPER_UNITS`, its header and the 12 headers the nouveau DRM units
include added to `third_party/linux-drm-6.1.100`; on 2026-11-25 all 147
entries of `SHA256SUMS` were compared with the members of
`linux-6.1.100.tar.xz`, SHA-256 `b9aa6ec1…a8b9` of kernel.org's signed
`sha256sums.asc`: identical). Items 11, 13 and 14 are applied in
`wt/nv30` so the module runs; `tests/host/test_linuxdrm.py` (all tiers,
ASan/UBSan) passes with them.

10. **Verifier sync service** (decision D5, lead decision 2 of fx-nv30
    round 4). A module whose kernel verifies command streams and must read
    GPU memory that verified commands earlier in the same submission wrote
    queues the verified prefix and waits until the device is idle before
    the read. Proposed seam (`linuxdrm.h`, round 5):

    ```c
    struct dma_fence;
    struct linuxdrm_vsync {
        void *ctx;
        /* Queue the verified words not yet queued, up to `word` of `range`;
         * return a fence that signals when they completed (a reference
         * the layer drops), NULL when nothing was queued, or an ERR_PTR. */
        struct dma_fence *(*queue_prefix)(void *ctx, uint32_t range, uint32_t word);
        /* After the fence: 0 when the engines the prefix used are idle
         * (polled with the layer's delay), -EBUSY otherwise; may be NULL. */
        int (*engines_idle)(void *ctx);
    };
    /* One layer operation's sync: queue_prefix, a bounded wait on the fence
     * (timeout_ms; a timeout quarantines as a hung wait does), then
     * engines_idle until it answers 0 within the same bound. Counted in
     * struct linuxdrm_stats (syncs, sync_wait_ns). 0, -ETIMEDOUT or -EIO. */
    int linuxdrm_vsync(const struct linuxdrm_vsync *, uint32_t range, uint32_t word, unsigned timeout_ms);
    ```

    The nouveau side exists (`nouveau61/vpush.c` `queue_prefix` and
    `engines_idle`: CALLs of the verified copies, a RET written over the
    burst header for a partial range and restored after the wait, an NV17
    fence, `NV04_PGRAPH_STATUS` polled to 0); until the layer offers
    `linuxdrm_vsync` the module waits with `nouveau_fence_wait` itself
    (bounded by nouveau's own 15 s and the layer's hung-wait rule). The
    same seam fits an i915 gen2/gen3 verifier.
11. **Modules whose own probe registers the drm_device** (applied,
    `linuxdrm/device.c` `linuxdrm_bind`): `struct linuxdrm_module` may name
    no generic `driver` when it has a `probe`; nouveau's `driver_pci` is
    static in `nouveau_drm.c` and its probe (`nouveau_drm_probe`) calls
    `drm_dev_alloc`/`drm_dev_register` itself.
12. **DRM entry points the layer does not carry** (module side today,
    `nouveau61/excluded_drm.c`): `drm_aperture_remove_conflicting_pci_framebuffers`
    (the owner keeps the scanout: nothing to remove, 0),
    `drm_firmware_drivers_only` (no `nomodeset`: false), and the PRIME
    helpers a driver table names (`drm_gem_prime_fd_to_handle`,
    `_handle_to_fd`, `_mmap`, `drm_prime_pages_to_sg`,
    `drm_prime_sg_to_dma_addr_array`: recorded refusals;
    `drm_prime_gem_destroy`: WARN, unreachable without an import). Proposed:
    the layer defines them once with these semantics (4.2 refuses PRIME).
13. **Deferred work at a wait step under sleeping locks** (applied,
    `linuxdrm/port.c`, `port.h`, `ciuki_linuxdrm.h`): a wait step runs
    timers, irq work and work items when the waiting thread holds only
    sleeping locks (mutex, ww_mutex, `mutex_trylock` now records its lock
    as sleeping); a held spinlock or an RCU read section still blocks them.
    Linux runs work on other threads while a thread sleeps under a mutex:
    nvkm's `nvkm_pstate_calc` waits for its clock work under
    `nvkm_udevice_init`'s `device->mutex`
    (`nvkm/subdev/clk/base.c:336-342`, `engine/device/user.c:292`), which
    hung the bind before. A deferred item that takes a lock the waiter
    holds is the deadlock Linux has when the wait has no timeout, and
    BUGs here; with a timed wait Linux would run the item after the
    timeout (recorded divergence). Also: `__ffs64(0)` is total like the
    layer's `__ffs` (nvkm `engine/device/user.c:329` evaluates and discards
    it; `__builtin_ctzll(0)` is undefined).
14. **shmem backing files of GEM objects** (applied, `linuxdrm/port.c`):
    nouveau creates its GEM objects with `drm_gem_object_init`
    (`nouveau_gem.c` `nouveau_gem_new`), which needs `shmem_file_setup`.
    The layer gives such objects a backing file that never holds a page
    (one allocation; `shmem_read_mapping_page` refuses; `fput` frees it in
    `drm_gem_object_release`). TTM keeps the memory; TTM's swap-out to
    shmem stays refused (12.2).
    Superseded: since fx-intelops round 3 the backing file is the
    resident page cache of `linuxdrm/shmem.c` (pages, truncation, last
    `fput`); since fx-h6land it is also the one service of the GEM shmem
    helper (`third_party/linux-drm-6.1.100/PATCHES.md` § fx-h6land).
15. **Client mappings and the 32-bit Gallium profile** (needed by the
    module's real client path). (a) The kernel side of `CG_DRM_IOCTL_MAP`
    (12.7, 12.9 open): the nouveau host test stands in for it
    (`tests/host/nv30_port_linux.c` runs `drm_gem_mmap_obj` and the
    object's fault handler for each page with `ldrm_set_fault_sink`, the
    host maps the frames); the stand-in maps VRAM aperture frames directly
    (the model's VRAM is host memory), not the RAM shadow of D2. (b) The
    transport names user memory by 32-bit address, so Mesa on the real
    units needs a 32-bit build of the Gallium module (7.6 profiles, this
    lane's round 4); until then the nv30 Mesa tier keeps its in-process
    nouveau DRM fixture under the same verifier.
16. **Modules whose GPU VRAM offsets are TTM offsets** (informative). 12.2
    asks a module's VRAM range manager to cover exactly the owner's 3D
    heap with `io_mem_reserve` adding `vram_first`. Pre-NV50 nouveau uses
    the TTM offset as the GPU address (`nouveau_bo.c:940-941`) over
    `[0, ram_user)` (`nouveau_ttm.c:180-200, 317`), so the module instead
    pins nouveau buffer objects over the owner's VRAM outside the heap
    before anything else is allocated (fx-nv30 design 16.2). Other lanes
    with the same property (r128, mga, savage DRI1-era layouts) can use
    the same pattern; the layer could offer it as a helper.

## 20. Amendment requests from fx-nv30 round 5 (2026-11-25; the exact diff of 9, 11, 13 and 14)

Lead decision of fx-nv30 round 5: the layer amendments 11, 13 and 14 that
fx-nv30 applied in `linuxdrm/` stay until fx-gpuplat round 5 adopts or
replaces them; this layer is gpuplat's, so they are requests, recorded here
with their exact diff. The diff is every change fx-nv30 made to
`src/kernel/drivers/video/linuxdrm/` against the integration it merged
(`git diff 912b43fbd^2 912b43fbd -- src/kernel/drivers/video/linuxdrm/`,
SHA-256 of the diff text `1c9d5d38…785c`; round 5 changed nothing there).
It also carries the `build.py` half of amendment 9 (lead decision 7 of
round 4: `drm_gem_ttm_helper.c` compiled once in the layer, vendored in
`third_party/linux-drm-6.1.100`).

- `device.c` `linuxdrm_bind`: amendment 11 (a module whose own probe
  registers its drm_device names no generic driver).
- `include/ciuki_linuxdrm.h`, `port.c`, `port.h`: amendment 13 (deferred
  work at a wait step only when no spinlock is held; `mutex_trylock` as a
  sleeping lock; the lock stack records which locks sleep), the total
  `__ffs64`, and amendment 14 (`shmem_file_setup` gives GEM objects their
  backing file; it never holds a page).

Round 5 asks for nothing new from the layer. The round-5 work of fx-nv30
(kernel-owned index copies, listed change 4 for NVIF objects, the bind's
kernel-channel idle, the DOS hand-off) is module-side.

```diff
diff --git a/src/kernel/drivers/video/linuxdrm/build.py b/src/kernel/drivers/video/linuxdrm/build.py
index f4ae90ab0..7d1b9c0e3 100644
--- a/src/kernel/drivers/video/linuxdrm/build.py
+++ b/src/kernel/drivers/video/linuxdrm/build.py
@@ -47,6 +47,12 @@ CORE_UNITS = ("drm_drv.c", "drm_file.c", "drm_ioctl.c", "drm_auth.c", "drm_gem.c
 TTM_UNITS = ("ttm_tt.c", "ttm_bo.c", "ttm_bo_util.c", "ttm_bo_vm.c", "ttm_module.c", "ttm_execbuf_util.c",
              "ttm_range_manager.c", "ttm_resource.c", "ttm_pool.c", "ttm_device.c", "ttm_sys_manager.c",
              "ttm_agp_backend.c")
+# fx-nv30 round 4 (amendment 9 of gpu-platform-complete.md, lead decision 7
+# of fx-nv30 round 4): the GEM helpers of TTM drivers (drivers/gpu/drm/
+# Makefile: drm_ttm_helper-y := drm_gem_ttm_helper.o), compiled once here
+# for every TTM module (nouveau takes their addresses, nouveau_gem.c:215-217,
+# nouveau_drm.c:1269).
+TTM_HELPER_UNITS = ("drm_gem_ttm_helper.c",)
 FENCE_UNITS = ("dma-fence.c", "dma-fence-array.c", "dma-fence-chain.c", "dma-fence-unwrap.c", "dma-resv.c")
 LIB_UNITS = ("idr.c", "radix-tree.c", "xarray.c", "rbtree.c")
 GLUE = ("port.c", "device.c", "excluded.c", "mem.c", "irq.c", "firmware.c", "agp.c")
@@ -55,6 +61,7 @@ SEAM = ("linuxdrm_*",)

 def upstream():
     return ([DRM / n for n in CORE_UNITS] + [DRM / "ttm" / n for n in TTM_UNITS] +
+            [DRM / n for n in TTM_HELPER_UNITS] +
             [DMABUF / n for n in FENCE_UNITS] + [LINUX / "lib" / n for n in LIB_UNITS])


diff --git a/src/kernel/drivers/video/linuxdrm/device.c b/src/kernel/drivers/video/linuxdrm/device.c
index 408b05309..e27a39f0d 100644
--- a/src/kernel/drivers/video/linuxdrm/device.c
+++ b/src/kernel/drivers/video/linuxdrm/device.c
@@ -117,7 +117,10 @@ static void generic_remove(struct linuxdrm_device *dev)
 int linuxdrm_bind(const struct linuxdrm_module *m, const struct linuxdrm_owner *o, struct linuxdrm_device **out)
 {
     struct ldrm_frame f;
-    if (!m || !o || !out || !m->driver || o->size < sizeof(struct linuxdrm_owner)) return -EINVAL;
+    /* fx-nv30 round 4 (amendment 11 of gpu-platform-complete.md): a module
+     * whose own probe allocates and registers its drm_device (nouveau's
+     * driver_pci is static in nouveau_drm.c) names no generic driver. */
+    if (!m || !o || !out || (!m->driver && !m->probe) || o->size < sizeof(struct linuxdrm_owner)) return -EINVAL;
     *out = NULL;
     if (!ldrm.initialised) return -ENODEV;
     if (ldrm.bound || ldrm.binding) return -EBUSY;
diff --git a/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h b/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
index f05278fed..2d8d160df 100644
--- a/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
+++ b/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
@@ -648,6 +648,8 @@ struct rw_semaphore { unsigned int readers, writer; };
 void ldrm_lock_acquire(struct spinlock *);
 void ldrm_lock_release(struct spinlock *);
 bool ldrm_lock_try(struct spinlock *);
+struct mutex;
+bool ldrm_mutex_trylock(struct mutex *);
 void ldrm_mutex_lock(struct mutex *);
 void ldrm_mutex_unlock(struct mutex *);
 void ldrm_rw_acquire(unsigned int *readers, unsigned int *writer, bool write);
@@ -715,7 +717,7 @@ bool ldrm_irqs_disabled(void);
 #define mutex_lock_interruptible_nested(m, s) mutex_lock_interruptible(m)
 #define mutex_lock_killable(m) (ldrm_mutex_lock(m), 0)
 #define mutex_unlock(m) ldrm_mutex_unlock(m)
-#define mutex_trylock(m) ldrm_lock_try((struct spinlock *)(m))
+#define mutex_trylock(m) ldrm_mutex_trylock(m)
 #define mutex_is_locked(m) ((m)->held != 0)
 #define mutex_destroy(m) do { WARN_ON((m)->held); } while (0)
 #define drmm_mutex_init_ciuki(d, m) (mutex_init(m), 0)
@@ -942,7 +944,9 @@ static inline int fls(unsigned int x) { return x ? 32 - __builtin_clz(x) : 0; }
 static inline int fls64(u64 x) { return x ? 64 - __builtin_clzll(x) : 0; }
 static inline int fls_long(unsigned long x) { return x ? BITS_PER_LONG - __builtin_clzl(x) : 0; }
 static inline unsigned long ffz(unsigned long w) { return __ffs(~w); }
-static inline unsigned int __ffs64(u64 w) { return (unsigned int)__builtin_ctzll(w); }
+/* fx-nv30 round 4 (amendment 13): total like __ffs above; nvkm's
+ * engine/device/user.c:329 evaluates __ffs64(0) and discards it. */
+static inline unsigned int __ffs64(u64 w) { return w ? (unsigned int)__builtin_ctzll(w) : 0; }
 static inline unsigned int hweight32(unsigned int w) { return (unsigned int)__builtin_popcount(w); }
 static inline unsigned int hweight64(u64 w) { return (unsigned int)__builtin_popcountll(w); }
 static inline unsigned long hweight_long(unsigned long w) { return (unsigned long)__builtin_popcountl(w); }
@@ -1447,11 +1451,12 @@ static inline void memset_io(volatile void __iomem *d, int c, size_t n) { memset
 enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };

 /* ---- mm: VMAs, pages, shmem (doc 4.3: mappings and pages are round 3) ----
- * Declarations the GEM core compiles against. The page and shmem services
- * (drm_gem_object_init's shmem backing, drm_gem_get_pages) arrive with the
- * DMA/page service of round 3; until then shmem_file_setup refuses with
- * -EOPNOTSUPP (recorded), so no shmem-backed object and no page array
- * exists, and the page helpers below are never reached with a page. */
+ * Declarations the GEM core compiles against. fx-nv30 round 4 (amendment 14
+ * of gpu-platform-complete.md): shmem_file_setup gives drm_gem_object_init's
+ * backing file to TTM modules that create their GEM objects with it
+ * (nouveau); the file never holds a page (shmem_read_mapping_page refuses,
+ * drm_gem_get_pages is no TTM module's path), so the page helpers below are
+ * never reached with a page. */
 #define VM_NONE 0x00000000UL
 #define VM_READ 0x00000001UL
 #define VM_WRITE 0x00000002UL
@@ -1536,8 +1541,8 @@ struct device_node;
 struct fwnode_handle;
 /* kthread workers (round 3, doc 4.7: drm_vblank_work.c's per-CRTC
  * worker). A worker is a queue of work run in thread context at the
- * layer's deferred points (wait steps without a held lock, the end of the
- * outermost operation), like the work queues; kthread_flush_worker and
+ * layer's deferred points (wait steps without a held spinlock: amendment
+ * 13, the end of the outermost operation), like the work queues; kthread_flush_worker and
  * kthread_cancel_work_sync run or drop queued work in the caller. */
 struct kthread_work;
 typedef void (*kthread_work_func_t)(struct kthread_work *work);
diff --git a/src/kernel/drivers/video/linuxdrm/port.c b/src/kernel/drivers/video/linuxdrm/port.c
index 90310babd..0150d71f2 100644
--- a/src/kernel/drivers/video/linuxdrm/port.c
+++ b/src/kernel/drivers/video/linuxdrm/port.c
@@ -567,9 +567,10 @@ void ldrm_bitmap_clear(unsigned long *map, unsigned int start, unsigned int len)
 }

 /* ---- locks: ownership checks on the one layer thread --------------------- */
-static void push_lock(struct spinlock *l)
+static void push_lock(struct spinlock *l, int sleeping)
 {
     if (ldrm.nlocks >= LDRM_LOCK_DEPTH) BUG();
+    ldrm.lock_sleeping[ldrm.nlocks] = (unsigned char)sleeping;
     ldrm.locks[ldrm.nlocks++] = l;
 }

@@ -577,7 +578,10 @@ static void pop_lock(struct spinlock *l)
 {
     for (unsigned i = ldrm.nlocks; i-- > 0;) {
         if (ldrm.locks[i] == l) {
-            for (unsigned j = i; j + 1 < ldrm.nlocks; j++) ldrm.locks[j] = ldrm.locks[j + 1];
+            for (unsigned j = i; j + 1 < ldrm.nlocks; j++) {
+                ldrm.locks[j] = ldrm.locks[j + 1];
+                ldrm.lock_sleeping[j] = ldrm.lock_sleeping[j + 1];
+            }
             ldrm.nlocks--;
             return;
         }
@@ -585,11 +589,30 @@ static void pop_lock(struct spinlock *l)
     BUG();    /* released a lock this thread does not hold */
 }

-void ldrm_lock_acquire(struct spinlock *l)
+static void acquire(struct spinlock *l, int sleeping)
 {
-    if (l->held) BUG();      /* self-deadlock: Linux would spin forever */
+    if (l->held) BUG();      /* self-deadlock: Linux would spin (or sleep) forever */
     l->held = 1;
-    push_lock(l);
+    push_lock(l, sleeping);
+}
+
+/* fx-nv30 round 4 (amendment 13): true when every held lock is a sleeping
+ * lock. A thread sleeping on a wait queue under a mutex lets Linux's other
+ * threads run (system_wq workers, timers in softirq), so a work item the
+ * waiter waits for runs even though the waiter holds the mutex
+ * (nvkm/subdev/clk/base.c:336-342 nvkm_pstate_calc waits for its work under
+ * nvkm_udevice_init's device->mutex, engine/device/user.c:292). A spinlock
+ * or an RCU read section makes the wait itself a bug. */
+static bool only_sleeping_locks(void)
+{
+    for (unsigned i = 0; i < ldrm.nlocks; i++)
+        if (!ldrm.lock_sleeping[i]) return false;
+    return true;
+}
+
+void ldrm_lock_acquire(struct spinlock *l)
+{
+    acquire(l, 0);
 }

 static void run_irq_works(void);
@@ -612,8 +635,17 @@ bool ldrm_lock_try(struct spinlock *l)
 void ldrm_mutex_lock(struct mutex *m)
 {
     /* A held mutex can only be the caller's own: sleeping on it would
-     * never end. */
-    ldrm_lock_acquire((struct spinlock *)m);
+     * never end. (With amendment 13 it can also be the lock of a waiter
+     * whose wait step runs this work item: the deadlock Linux would have
+     * when the waiter waits without a timeout.) */
+    acquire((struct spinlock *)m, 1);
+}
+
+bool ldrm_mutex_trylock(struct mutex *m)
+{
+    if (m->held) return false;
+    acquire((struct spinlock *)m, 1);
+    return true;
 }

 void ldrm_mutex_unlock(struct mutex *m)
@@ -644,7 +676,7 @@ int ldrm_ww_mutex_lock(struct ww_mutex *l, struct ww_acquire_ctx *ctx)
         if (ctx && l->ctx && ctx->stamp > l->ctx->stamp) return -EDEADLK;
         BUG();
     }
-    ldrm_lock_acquire((struct spinlock *)&l->base);
+    acquire((struct spinlock *)&l->base, 1);
     l->ctx = ctx;
     if (ctx) ctx->acquired++;
     return 0;
@@ -787,14 +819,17 @@ void ldrm_set_pid(uint32_t pid)
     t->thread_pid = p;
 }

+static void run_deferred(int at_wait);
+
 /* One wait step: the owner's interrupt service; deferred work only while
- * the waiting thread holds no lock (header comment of ciuki_linuxdrm.h). */
+ * the waiting thread holds no lock but sleeping ones (header comment of
+ * ciuki_linuxdrm.h; amendment 13). */
 void ldrm_wait_step(void)
 {
     if (ldrm.in_irq) BUG();      /* "scheduling while atomic": a handler never waits */
     if (ldrm.platform && ldrm.platform->step) ldrm.platform->step(ldrm.platform->ctx);
     ldrm_irq_poll();             /* round 3: polled handlers, retried detaches (irq.c) */
-    if (!ldrm.nlocks && !ldrm.rcu_nesting) ldrm_run_deferred();
+    if (!ldrm.rcu_nesting && only_sleeping_locks()) run_deferred(1);
 }

 bool ldrm_wake_up_process(struct task_struct *t, unsigned int state)
@@ -1060,7 +1095,12 @@ static struct kthread_work *take_kthread_work(void);

 void ldrm_run_deferred(void)
 {
-    if (ldrm.running_deferred || ldrm.nlocks || ldrm.in_irq) return;
+    run_deferred(0);
+}
+
+static void run_deferred(int at_wait)
+{
+    if (ldrm.running_deferred || ldrm.in_irq || (at_wait ? !only_sleeping_locks() : ldrm.nlocks != 0)) return;
     lists_ready();
     ldrm.running_deferred = 1;
     for (unsigned n = 0; n < 4096; n++) {
@@ -1261,12 +1301,39 @@ void ldrm_unmap_mapping_range(struct address_space *m, loff_t begin, loff_t len,
         ldrm.platform->unmap(ldrm.platform->ctx, m, (uint64_t)begin, (uint64_t)len);
 }

-/* ---- refusals until the page service (round 3), files ------------------- */
+/* ---- shmem backing files ---------------------------------------------------
+ * fx-nv30 round 4 (amendment 14 of gpu-platform-complete.md): TTM modules
+ * that create their GEM objects with drm_gem_object_init (nouveau_gem.c
+ * nouveau_gem_new; drm_gem.c drm_gem_object_init calls shmem_file_setup)
+ * get a backing file that never holds a page: their memory is TTM's, the
+ * file is only obj->filp until drm_gem_object_release's fput. A page of it
+ * is refused (shmem_read_mapping_page below: the shmem-helper path,
+ * drm_gem_get_pages, is no TTM module's), as is TTM's swap-out to shmem
+ * (doc 12.2). Each file is one allocation of the layer, counted by its
+ * allocation statistics. */
+#define LDRM_SHMEM_MAGIC 0x73686d65u
+struct ldrm_shmem_file {
+    struct file file;
+    struct inode inode;
+    struct address_space mapping;
+    u32 magic;
+};
+
 struct file *ldrm_shmem_file_setup(const char *name, loff_t size, unsigned long flags)
 {
-    (void)size; (void)flags;
-    ldrm_record("[linuxdrm] shmem object '%s' refused: page service is round 3", name);
-    return ERR_PTR(-EOPNOTSUPP);
+    struct ldrm_shmem_file *s;
+    (void)name; (void)flags;
+    if (size < 0) return ERR_PTR(-EINVAL);
+    s = ldrm_kmalloc(sizeof(*s), GFP_KERNEL);
+    if (!s) return ERR_PTR(-ENOMEM);
+    memset(s, 0, sizeof(*s));
+    s->magic = LDRM_SHMEM_MAGIC;
+    s->mapping.host = &s->inode;
+    s->inode.i_mapping = &s->mapping;
+    s->file.f_inode = &s->inode;
+    s->file.f_mapping = &s->mapping;
+    s->file.f_mode = FMODE_READ | FMODE_WRITE;
+    return &s->file;
 }

 struct page *ldrm_shmem_read_mapping_page(struct address_space *m, pgoff_t i)
@@ -1278,9 +1345,17 @@ struct page *ldrm_shmem_read_mapping_page(struct address_space *m, pgoff_t i)
 void ldrm_pagevec_release(struct pagevec *pv) { WARN_ON(pv->nr); pv->nr = 0; }
 void ldrm_put_page(struct page *p) { WARN_ON(p); }

-/* fput: the layer's own struct file objects (the GEM shmem file, a refused
- * path) are never created; a file reaching here is a module bug. */
-void ldrm_fput(struct file *f) { WARN_ON(f); }
+/* fput: the only struct file objects the layer creates for modules are the
+ * shmem backing files above (amendment 14); anything else is a module bug. */
+void ldrm_fput(struct file *f)
+{
+    struct ldrm_shmem_file *s;
+    if (!f) return;
+    s = container_of(f, struct ldrm_shmem_file, file);
+    if (WARN_ON(s->magic != LDRM_SHMEM_MAGIC)) return;
+    s->magic = 0;
+    ldrm_kfree(s);
+}

 struct file *ldrm_anon_inode_getfile(const char *name, const struct file_operations *fops, void *priv, int flags)
 {
diff --git a/src/kernel/drivers/video/linuxdrm/port.h b/src/kernel/drivers/video/linuxdrm/port.h
index 976c244f2..fe40cef75 100644
--- a/src/kernel/drivers/video/linuxdrm/port.h
+++ b/src/kernel/drivers/video/linuxdrm/port.h
@@ -68,6 +68,10 @@ struct ldrm_state {
     /* Held locks, innermost last (the unwind releases the frame's). */
     struct spinlock *locks[LDRM_LOCK_DEPTH];
     unsigned nlocks;
+    /* fx-nv30 round 4 (amendment 13 of gpu-platform-complete.md): which held
+     * locks are sleeping locks (mutex, ww_mutex); a wait step under only
+     * those runs deferred work, as Linux's workqueue threads would. */
+    unsigned char lock_sleeping[LDRM_LOCK_DEPTH];
     uint32_t reply_bytes;               /* extent written into the window */
     struct linuxdrm_device *binding;    /* the bind in progress (drm_dev_register) */
     unsigned rcu_nesting, srcu_nesting;
```

## 21. Amendment requests from fx-nv30 round 7 (2026-11-25; applied in `wt/nv30`, pending fx-gpuplat and the lead)

Found while merging 008d27d22 (fx-gpuplat round 5) into `wt/nv30` and
running the nouveau module, libdrm_nouveau and the unmodified Mesa nv30
driver on the merged layer (`docs/design/f7-family-nvidia-nv30.md` 19).
Numbered after round 5's 15. fx-gpuplat round 6 (76ccc4bb2, merged into the
integration at 8adc8d4e2 after this merge) already covers 16 and replaces
19 in its own form (`map.c` `vram_frame`); 17, 18 and 20 are not in it.

16. **`struct pci_bus.max_bus_speed` and Linux's `enum pci_bus_speed`**:
    nouveau's `nvkm/subdev/pci/pcie.c:137` reads it. The text is fx-gpuplat
    round 6's (8adc8d4e2), copied verbatim, so the next merge is clean.
17. **`struct i2c_driver.detect`** (include/linux/i2c.h): nouveau's
    `nvkm/subdev/therm/ic.c:76` calls it through `to_i2c_driver` (never
    reached: the layer's `i2c_new_client_device` answers -ENODEV first).
18. **`ldrm_kms_policy` with no driver record**: a module whose probe
    registers its drm_device (amendment 11, adopted in 14.11) has
    `m->driver == NULL`, which the policy dereferenced at every bind. It is
    treated as DRIVER_MODESET for the declaration check; `ldrm_kms_bind`
    already drops a non-modeset device to NONE after the probe.
19. **Client MAP of VRAM through a lent BAR window** (the D2 amendment):
    `struct linuxdrm_owner.client_bars` (appended): bit b lets clients map the
    frames the module's fault handler inserts inside the owner's lent window
    `bar[b]`..`bar[b] + bar_bytes[b]` (with `bar_map[b]`), write-combined or
    uncached only; an owner that sets nothing keeps the refusal (this
    document's own VRAM refusal test passes unchanged). Round 6's
    `vram_frame` reads `bar[]` as the whole BAR plus `vram_first`; an owner
    that lends only its heap window (nouveau's BAR1, `ldrm_ioremap` maps
    `[bar, bar + bar_bytes)` from `bar_map`) then needs a mapping from BAR
    offset 0 or a mapped-window field (fx-r300's request 15 (f)). Decision
    for the lead (f7-family-nvidia-nv30.md 19.8 item 1).
20. **`linuxdrm_bo_vmap` without the object's reservation**: in v6.1.100 the
    callers of `drm_gem_vmap` do not hold it (`drm_client.c:347`,
    `drm_client_buffer_vmap`; `drm_gem_vmap_unlocked` came in v6.2) because
    the TTM helper takes it (`drm_gem_ttm_helper.c:69` `drm_gem_ttm_vmap`:
    `dma_resv_lock(gem->resv, NULL)`). With the layer holding it, every
    PRESENT view of a nouveau or vmwgfx object (both use `drm_gem_ttm_vmap`)
    was a BUG of the wait-die check (`port.c:678`) that quarantined the
    device. The integration at 8adc8d4e2 still holds it.

The exact diff against 008d27d22:

```diff
diff --git a/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h b/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
index 19aa98bac..5b2e42b3b 100644
--- a/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
+++ b/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
@@ -1501,10 +1501,20 @@ static inline unsigned long resource_type(const struct resource *res) { return r
 #define DEVICE_COUNT_RESOURCE 11          /* PCI_NUM_RESOURCES: 6 BARs, the ROM, 4 bridge windows */
 #define PCI_ROM_RESOURCE 6
 #define PCI_CLASS_BRIDGE_HOST 0x0600      /* include/linux/pci_ids.h */
-/* include/linux/pci.h struct pci_bus: the members modules read (radeon's
- * pdev->bus->number, the AGP host bridge's bus). Round 6 (lead decision 3):
- * the layer's, not each module's. */
-struct pci_bus { unsigned char number; struct pci_dev *self; };
+/* include/linux/pci.h (v6.1.100) enum pci_bus_speed and struct pci_bus:
+ * the members modules read (radeon's pdev->bus->number, the AGP host
+ * bridge's bus, nouveau's PCIe link speed). Round 6 (lead decision 3): the
+ * layer's, not each module's. */
+enum pci_bus_speed {
+    PCI_SPEED_33MHz = 0x00, PCI_SPEED_66MHz = 0x01, PCI_SPEED_66MHz_PCIX = 0x02, PCI_SPEED_100MHz_PCIX = 0x03,
+    PCI_SPEED_133MHz_PCIX = 0x04, PCI_SPEED_66MHz_PCIX_ECC = 0x05, PCI_SPEED_100MHz_PCIX_ECC = 0x06,
+    PCI_SPEED_133MHz_PCIX_ECC = 0x07, PCI_SPEED_66MHz_PCIX_266 = 0x09, PCI_SPEED_100MHz_PCIX_266 = 0x0a,
+    PCI_SPEED_133MHz_PCIX_266 = 0x0b, AGP_UNKNOWN = 0x0c, AGP_1X = 0x0d, AGP_2X = 0x0e, AGP_4X = 0x0f, AGP_8X = 0x10,
+    PCI_SPEED_66MHz_PCIX_533 = 0x11, PCI_SPEED_100MHz_PCIX_533 = 0x12, PCI_SPEED_133MHz_PCIX_533 = 0x13,
+    PCIE_SPEED_2_5GT = 0x14, PCIE_SPEED_5_0GT = 0x15, PCIE_SPEED_8_0GT = 0x16, PCIE_SPEED_16_0GT = 0x17,
+    PCIE_SPEED_32_0GT = 0x18, PCIE_SPEED_64_0GT = 0x19, PCI_SPEED_UNKNOWN = 0xff,
+};
+struct pci_bus { unsigned char number; struct pci_dev *self; enum pci_bus_speed max_bus_speed; };
 struct pci_dev {
     struct device dev;                    /* the layer's device: the parent of the drm_device */
     struct pci_bus *bus;
@@ -2176,6 +2186,11 @@ struct i2c_driver {
     void (*shutdown)(struct i2c_client *client);
     struct device_driver driver;
     const struct i2c_device_id *id_table;
+    /* fx-nv30 amendment request 17 (doc section 21): Linux's detect
+     * callback (include/linux/i2c.h), which nouveau's
+     * nvkm/subdev/therm/ic.c:76 calls through to_i2c_driver; never reached
+     * here (i2c_new_client_device answers -ENODEV first). */
+    int (*detect)(struct i2c_client *client, struct i2c_board_info *info);
 };
 #define to_i2c_driver(d) container_of(d, struct i2c_driver, driver)
 static inline void *i2c_get_adapdata(const struct i2c_adapter *a) { return dev_get_drvdata(&a->dev); }
diff --git a/src/kernel/drivers/video/linuxdrm/kms.c b/src/kernel/drivers/video/linuxdrm/kms.c
index c616d70f9..60c4cb595 100644
--- a/src/kernel/drivers/video/linuxdrm/kms.c
+++ b/src/kernel/drivers/video/linuxdrm/kms.c
@@ -252,7 +252,14 @@ static void *guard_dup(struct kms_guard *g, const void *src, size_t bytes)
 int ldrm_kms_policy(const struct linuxdrm_module *m)
 {
     const char *name = m->name ? m->name : "module";
-    bool modeset = m->driver->driver_features & DRIVER_MODESET;
+    /* fx-nv30 amendment request 18 (doc section 21): a module whose own
+     * probe allocates and registers its drm_device (amendment 11, 14.11:
+     * nouveau's static driver_pci) names no driver here, so its features are
+     * known only after the probe; it is treated as DRIVER_MODESET for the
+     * declaration check, and ldrm_kms_bind drops the policy of a driver
+     * without DRIVER_MODESET to NONE (below). Before this, such a bind
+     * dereferenced the NULL driver record. */
+    bool modeset = m->driver ? (m->driver->driver_features & DRIVER_MODESET) : true;
     if (m->kms > LINUXDRM_KMS_PROVIDER || (!modeset && m->kms != LINUXDRM_KMS_NONE)) {
         ldrm_record("[linuxdrm] %s: mode policy %u refused (D3: LINUXDRM_KMS_OBJECTS or LINUXDRM_KMS_PROVIDER, "
                     "only for a DRIVER_MODESET driver)", name, m->kms);
diff --git a/src/kernel/drivers/video/linuxdrm/linuxdrm.h b/src/kernel/drivers/video/linuxdrm/linuxdrm.h
index 372c8a520..113a97f05 100644
--- a/src/kernel/drivers/video/linuxdrm/linuxdrm.h
+++ b/src/kernel/drivers/video/linuxdrm/linuxdrm.h
@@ -185,6 +185,13 @@ struct linuxdrm_owner {
     uint32_t irq;
     uint32_t vram_first, vram_bytes;
     uint32_t ram_budget;
+    /* fx-nv30 amendment request 19 (doc section 21; the D2 amendment of
+     * 2026-11-25, fx-gpuplat round 6 decision 5): bit b set lets a client
+     * MAP the VRAM frames the module's fault handler inserts inside the
+     * owner's lent window bar[b]/bar_bytes[b] (bar_map[b] set),
+     * write-combined or uncached only. 0 (every owner before this field):
+     * BAR frames stay refused (the RAM-shadow rule of D2). */
+    uint32_t client_bars;
 };

 /* Services a module needs (struct linuxdrm_module.services). Round 2
@@ -370,7 +377,8 @@ int linuxdrm_map_pages(struct linuxdrm_mapping *, uint32_t first, uint32_t count
 int linuxdrm_unmap(struct linuxdrm_mapping *);
 uint32_t linuxdrm_map_size(const struct linuxdrm_mapping *);   /* pages */
 /* A kernel view of the object behind a file's handle (drm_gem_object_lookup
- * and drm_gem_vmap under the object's reservation), for PRESENT; release
+ * and drm_gem_vmap, the module's callback taking the reservation as in
+ * v6.1.100: fx-nv30 amendment request 20), for PRESENT; release
  * with linuxdrm_bo_vunmap. -ENOENT for an unknown handle. */
 struct linuxdrm_bo_view {
     const void *pixels;
diff --git a/src/kernel/drivers/video/linuxdrm/map.c b/src/kernel/drivers/video/linuxdrm/map.c
index e4dcc2224..fd4015f6f 100644
--- a/src/kernel/drivers/video/linuxdrm/map.c
+++ b/src/kernel/drivers/video/linuxdrm/map.c
@@ -20,12 +20,15 @@
  * module's caching rules are upstream's. Each frame is reported with
  * whether it is one of the layer's own pages and the caching the page
  * service actually applied to it (doc 13.1: never a mixed alias); the
- * kernel side maps only the layer's pages (lead decision D2).
+ * kernel side maps the layer's pages and, since the D2 amendment
+ * (bar_frame below), VRAM frames of a BAR window the owner lent,
+ * write-combined.
  * linuxdrm_unmap is the vma's close (ttm_bo_vm_close: the object
  * reference of the mapping), as munmap runs it.
  *
  * linuxdrm_bo_vmap is a kernel view of a handle's object for PRESENT
- * (drm_gem_object_lookup + drm_gem_vmap under the object's reservation). */
+ * (drm_gem_object_lookup + drm_gem_vmap, whose v6.1.100 callbacks take the
+ * object's reservation themselves: amendment request 20). */
 #include "port.h"
 #include <linux/list.h>
 #include <drm/drm_device.h>
@@ -126,6 +129,31 @@ int linuxdrm_map(struct linuxdrm_file *file, linuxdrm_u64 offset, linuxdrm_u64 b
     return 0;
 }

+/* Lead decision of 2026-11-25 (fx-gpuplat round 6 decision 5, the D2
+ * amendment; fx-nv30 amendment 15(a), implemented as fx-nv30 amendment
+ * request 19, doc section 21): a VRAM object may be mapped by its client
+ * through the BAR window, write-combined, as upstream nouveau and radeon do
+ * (nouveau_bo.c:1128-1139 nouveau_ttm_io_mem_reserve: bus.offset = BAR1 +
+ * the object's VRAM offset, bus.is_iomem, ttm_write_combined; ttm_bo_vm.c
+ * ttm_bo_vm_fault_reserved inserts that frame with ttm_io_prot). A frame
+ * that is not one of the layer's pages is accepted only inside a BAR window
+ * the owner lent to the module and named client-mappable (struct
+ * linuxdrm_owner client_bars bit b, bar[b], bar_bytes[b] with its mapping
+ * bar_map[b]: for nouveau the 3D heap of BAR1, decision D3) and only
+ * write-combined or uncached, never as a cached alias of device memory;
+ * registers (an owner never names their BAR), a window not named and a
+ * cached BAR frame stay refused (-EOPNOTSUPP), as for every owner that sets
+ * no client_bars. */
+static int bar_frame(const struct linuxdrm_device *dev, const struct linuxdrm_map_page *p)
+{
+    if (!dev || p->caching == LINUXDRM_CACHING_CACHED) return 0;
+    for (int b = 0; b < 6; b++)
+        if ((dev->owner.client_bars & (1u << b)) && dev->owner.bar_map[b] && dev->owner.bar_bytes[b] &&
+            p->frame >= dev->owner.bar[b] && p->frame - dev->owner.bar[b] < dev->owner.bar_bytes[b])
+            return 1;
+    return 0;
+}
+
 int linuxdrm_map_pages(struct linuxdrm_mapping *m, uint32_t first, uint32_t count, struct linuxdrm_map_page *out)
 {
     struct ldrm_frame f;
@@ -159,7 +187,7 @@ int linuxdrm_map_pages(struct linuxdrm_mapping *m, uint32_t first, uint32_t coun
     }
     ldrm_set_fault_sink(NULL);
     for (uint32_t i = 0; i < count && !ret; i++)
-        if (!out[i].ram) ret = -EOPNOTSUPP;         /* a BAR (VRAM) frame: D2 */
+        if (!out[i].ram && !bar_frame(file->device, &out[i])) ret = -EOPNOTSUPP;   /* D2 as amended */
     ldrm_leave(&f);
     return ret;
 }
@@ -211,11 +239,15 @@ int linuxdrm_bo_vmap(struct linuxdrm_file *file, uint32_t handle, struct linuxdr
     if (!obj) { ldrm_leave(&f); return -ENOENT; }
     struct ldrm_view *v = (struct ldrm_view *)view->priv;
     v->obj = obj;
-    ret = dma_resv_lock(obj->resv, NULL);
-    if (!ret) {
-        ret = drm_gem_vmap(obj, &v->map);
-        dma_resv_unlock(obj->resv);
-    }
+    /* fx-nv30 amendment request 20 (doc section 21): in v6.1.100 the caller
+     * of drm_gem_vmap does not hold the object's reservation
+     * (drm_client.c:347 drm_client_buffer_vmap); the TTM helper every TTM
+     * module uses takes it itself (drm_gem_ttm_helper.c:69 drm_gem_ttm_vmap:
+     * dma_resv_lock(gem->resv, NULL)). Holding it here made that second lock
+     * a BUG of the layer's wait-die check (port.c ldrm_ww_mutex_lock) for
+     * nouveau's and vmwgfx's objects. drm_gem_vmap_unlocked arrived only in
+     * v6.2. */
+    ret = drm_gem_vmap(obj, &v->map);
     if (ret) { drm_gem_object_put(obj); memset(view, 0, sizeof(*view)); ldrm_leave(&f); return ret; }
     view->pixels = v->map.is_iomem ? (const void *)v->map.vaddr_iomem : v->map.vaddr;
     view->bytes = obj->size;
@@ -232,10 +264,7 @@ void linuxdrm_bo_vunmap(struct linuxdrm_file *file, struct linuxdrm_bo_view *vie
     if (ldrm_enter(&f, file->device)) { memset(view, 0, sizeof(*view)); return; }
     if (__builtin_setjmp(f.jmp)) { (void)ldrm_unwound(&f); memset(view, 0, sizeof(*view)); return; }
     ldrm_set_pid(file->pid);
-    if (!dma_resv_lock(v->obj->resv, NULL)) {
-        drm_gem_vunmap(v->obj, &v->map);
-        dma_resv_unlock(v->obj->resv);
-    }
+    drm_gem_vunmap(v->obj, &v->map);   /* amendment request 20: drm_client.c:369, the helper locks */
     drm_gem_object_put(v->obj);
     memset(view, 0, sizeof(*view));
     ldrm_leave(&f);
```

## 22. fx-nv30 round 8: listed layer changes after fx-gpuplat round 6 (2026-11-25; applied in `wt/nv30`, pending fx-gpuplat and the lead)

Directive "Round 8" of fx-nv30: the merge of `wt/beta-img53L` (d340fe080,
fx-gpuplat round 6) with the layer's version winning (one helper, its
name: `map.c` `vram_frame`; this lane's `bar_frame` is deleted), and this
lane's struct field, KMS-policy fix and vmap lock fix carried as listed
layer changes. Section 16 is fx-gpuplat round 6's; this lane's sections
16-20 became 17-21 (code references follow). Status of section 21's
requests and the one new change:

| # | Change | Status after the merge |
| --- | --- | --- |
| 16 | `pci_bus.max_bus_speed` | in the integration (fx-gpuplat round 6 text); no diff left |
| 17 | `i2c_driver.detect` | carried (`ciuki_linuxdrm.h`) |
| 18 | `ldrm_kms_policy` with no driver record (the KMS-policy fix) | carried (`kms.c`) |
| 19 | `linuxdrm_owner.client_bars` (the struct field) | carried, now a narrowing of the layer's `vram_frame`: nonzero names the BARs whose heap frames clients may map; 0 keeps the layer's rule for every BAR (r300, svga unchanged; the layer's own VRAM tests pass unchanged). Nouveau names BAR1 only, so a frame at `vram_first` of BAR0 (registers) or of the NV40 RAMIN BAR is never VRAM |
| 20 | `linuxdrm_bo_vmap` without the reservation (the vmap lock fix) | carried (`map.c`) |
| 22 | `linuxdrm_owner.io_ctx/io_map/io_unmap` and `ldrm_ioremap`'s on-demand path | new: needed to lend BAR1 whole with no whole CPU mapping (f7-family-nvidia-nv30.md 20.2); the text is identical to fx-r300 round 7's pending change (`wt/r300` working tree, read 2026-11-25 15:10), so both merges coincide |

Evidence: `tests/host/test_linuxdrm.py` (both tiers), `test_linuxdrm_kernel.py`,
`test_vmwgfx_port.py`, `test_radeon_kms.py` pass on the changed layer; the
nouveau module test exercises 19 (BAR1 frames mapped, BAR0-only owner
refused) and 22 (every TTM kmap and PRESENT view of a VRAM object through
`io_map`, balanced at the unbind, none refused) on seven chip models.

The exact diff against d340fe080:

```diff
diff --git a/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h b/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
index 74ae40144..dbcff9c34 100644
--- a/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
+++ b/src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h
@@ -2187,6 +2187,11 @@ struct i2c_driver {
     void (*shutdown)(struct i2c_client *client);
     struct device_driver driver;
     const struct i2c_device_id *id_table;
+    /* fx-nv30 amendment request 17 (doc section 21): Linux's detect
+     * callback (include/linux/i2c.h), which nouveau's
+     * nvkm/subdev/therm/ic.c:76 calls through to_i2c_driver; never reached
+     * here (i2c_new_client_device answers -ENODEV first). */
+    int (*detect)(struct i2c_client *client, struct i2c_board_info *info);
 };
 #define to_i2c_driver(d) container_of(d, struct i2c_driver, driver)
 static inline void *i2c_get_adapdata(const struct i2c_adapter *a) { return dev_get_drvdata(&a->dev); }
diff --git a/src/kernel/drivers/video/linuxdrm/kms.c b/src/kernel/drivers/video/linuxdrm/kms.c
index c616d70f9..88e25925f 100644
--- a/src/kernel/drivers/video/linuxdrm/kms.c
+++ b/src/kernel/drivers/video/linuxdrm/kms.c
@@ -252,7 +252,14 @@ static void *guard_dup(struct kms_guard *g, const void *src, size_t bytes)
 int ldrm_kms_policy(const struct linuxdrm_module *m)
 {
     const char *name = m->name ? m->name : "module";
-    bool modeset = m->driver->driver_features & DRIVER_MODESET;
+    /* fx-nv30 amendment request 18 (doc section 21): a module whose own
+     * probe allocates and registers its drm_device (amendment 11, 14.11:
+     * nouveau's static driver_pci) names no driver here, so its features are
+     * known only after the probe; it is treated as DRIVER_MODESET for the
+     * declaration check, and ldrm_kms_bind drops the policy of a driver
+     * without DRIVER_MODESET to NONE (below). Before this, such a bind
+     * dereferenced the NULL driver record. */
+    bool modeset = m->driver ? (m->driver->driver_features & DRIVER_MODESET) : true;
     if (m->kms > LINUXDRM_KMS_PROVIDER || (!modeset && m->kms != LINUXDRM_KMS_NONE)) {
         ldrm_record("[linuxdrm] %s: mode policy %u refused (D3: LINUXDRM_KMS_OBJECTS or LINUXDRM_KMS_PROVIDER, "
                     "only for a DRIVER_MODESET driver)", name, m->kms);
diff --git a/src/kernel/drivers/video/linuxdrm/linuxdrm.h b/src/kernel/drivers/video/linuxdrm/linuxdrm.h
index 290197a6a..70ffa3207 100644
--- a/src/kernel/drivers/video/linuxdrm/linuxdrm.h
+++ b/src/kernel/drivers/video/linuxdrm/linuxdrm.h
@@ -192,6 +192,27 @@ struct linuxdrm_owner {
     uint32_t irq;
     uint32_t vram_first, vram_bytes;
     uint32_t ram_budget;
+    /* fx-r300 round 7 (appended, optional; f7-family-radeon-r300.md 15.3):
+     * on-demand io mappings of a BAR the owner does not map whole
+     * (bar_map[b] NULL), as Linux ioremap maps only the range a caller asks
+     * for (TTM: ttm_bo_util.c ttm_bo_ioremap, ttm_kmap_iter_linear_io_init;
+     * the module's own ioremap of the PCIE GART table). io_map returns a
+     * CPU mapping of [offset, offset + bytes) of BAR `bar` with `caching`
+     * (LINUXDRM_CACHING_*; the owner may give a stronger type, never a
+     * weaker one), NULL when refused; io_unmap ends it (the address io_map
+     * returned and the same bytes). Both run inside a layer operation and
+     * never re-enter the layer. NULL: only bar_map[] mappings exist. */
+    void *io_ctx;
+    void *(*io_map)(void *ctx, uint32_t bar, uint32_t offset, uint32_t bytes, int caching);
+    void (*io_unmap)(void *ctx, void *address, uint32_t bytes);
+    /* fx-nv30 listed layer change 19 (doc section 21; the D2 amendment of
+     * 2026-11-25, fx-gpuplat round 6 decision 5): the BARs whose VRAM a
+     * client may MAP (map.c vram_frame: bar[b] + vram_first .. + vram_bytes,
+     * write-combined or uncached only). Bit b set names BAR b; 0 (every
+     * owner before this field) keeps the layer's rule for every BAR. An
+     * owner whose register BARs are larger than vram_first (nouveau: BAR0,
+     * the NV40 RAMIN BAR) names its aperture only. */
+    uint32_t client_bars;
 };

 /* Services a module needs (struct linuxdrm_module.services). Round 2
@@ -402,7 +423,8 @@ int linuxdrm_map_pages(struct linuxdrm_mapping *, uint32_t first, uint32_t count
 int linuxdrm_unmap(struct linuxdrm_mapping *);
 uint32_t linuxdrm_map_size(const struct linuxdrm_mapping *);   /* pages */
 /* A kernel view of the object behind a file's handle (drm_gem_object_lookup
- * and drm_gem_vmap under the object's reservation), for PRESENT; release
+ * and drm_gem_vmap, the module's callback taking the reservation as in
+ * v6.1.100: fx-nv30 amendment request 20), for PRESENT; release
  * with linuxdrm_bo_vunmap. -ENOENT for an unknown handle. */
 struct linuxdrm_bo_view {
     const void *pixels;
diff --git a/src/kernel/drivers/video/linuxdrm/map.c b/src/kernel/drivers/video/linuxdrm/map.c
index 4fa9e3a57..8c70d71e9 100644
--- a/src/kernel/drivers/video/linuxdrm/map.c
+++ b/src/kernel/drivers/video/linuxdrm/map.c
@@ -22,12 +22,14 @@
  * service actually applied to it (doc 13.1: never a mixed alias); the
  * kernel side maps the layer's pages (lead decision D2) and, since round 6
  * (D2 amended), a VRAM object's frames in the owner's 3D VRAM through the
- * BAR window, write-combined (vram_frame).
+ * BAR window, write-combined (vram_frame; an owner may narrow it to the
+ * BARs it names in client_bars: fx-nv30 listed layer change 19).
  * linuxdrm_unmap is the vma's close (ttm_bo_vm_close: the object
  * reference of the mapping), as munmap runs it.
  *
  * linuxdrm_bo_vmap is a kernel view of a handle's object for PRESENT
- * (drm_gem_object_lookup + drm_gem_vmap under the object's reservation). */
+ * (drm_gem_object_lookup + drm_gem_vmap, whose v6.1.100 callbacks take the
+ * object's reservation themselves: amendment request 20). */
 #include "port.h"
 #include <linux/list.h>
 #include <drm/drm_device.h>
@@ -84,13 +86,18 @@ static int collect_insert(struct ldrm_fault_sink *s, unsigned long addr, unsigne
  * The frame must lie in the VRAM the owner lent for 3D (vram_first ..
  * vram_first + vram_bytes of one of its BARs: never its scanout, cursor,
  * 2D reservations or registers) and be write-combined or uncached, never
- * cached (an I/O frame is never write-back). */
+ * cached (an I/O frame is never write-back).
+ * fx-nv30 listed layer change 19 (gpu-platform-complete.md 21): an owner
+ * that names its VRAM BARs in client_bars narrows the rule to them, so a
+ * frame at vram_first of another BAR (nouveau: the BAR0 registers, the
+ * NV40 RAMIN BAR) is never taken for VRAM; 0 keeps this rule for every BAR. */
 static bool vram_frame(const struct linuxdrm_owner *o, const struct linuxdrm_map_page *pg)
 {
     if (pg->caching == LINUXDRM_CACHING_CACHED || !o->vram_bytes) return false;
     for (unsigned b = 0; b < 6; b++) {
         linuxdrm_u64 base = o->bar[b], end = base + o->bar_bytes[b];
         linuxdrm_u64 first = base + o->vram_first, last = first + o->vram_bytes;
+        if (o->client_bars && !(o->client_bars & (1u << b))) continue;
         if (!o->bar_bytes[b] || first >= end) continue;
         if (last > end) last = end;
         if (pg->frame >= first && pg->frame + PAGE_SIZE <= last) return true;
@@ -239,11 +246,15 @@ int linuxdrm_bo_vmap(struct linuxdrm_file *file, uint32_t handle, struct linuxdr
     if (!obj) { ldrm_leave(&f); return -ENOENT; }
     struct ldrm_view *v = (struct ldrm_view *)view->priv;
     v->obj = obj;
-    ret = dma_resv_lock(obj->resv, NULL);
-    if (!ret) {
-        ret = drm_gem_vmap(obj, &v->map);
-        dma_resv_unlock(obj->resv);
-    }
+    /* fx-nv30 amendment request 20 (doc section 21): in v6.1.100 the caller
+     * of drm_gem_vmap does not hold the object's reservation
+     * (drm_client.c:347 drm_client_buffer_vmap); the TTM helper every TTM
+     * module uses takes it itself (drm_gem_ttm_helper.c:69 drm_gem_ttm_vmap:
+     * dma_resv_lock(gem->resv, NULL)). Holding it here made that second lock
+     * a BUG of the layer's wait-die check (port.c ldrm_ww_mutex_lock) for
+     * nouveau's and vmwgfx's objects. drm_gem_vmap_unlocked arrived only in
+     * v6.2. */
+    ret = drm_gem_vmap(obj, &v->map);
     if (ret) { drm_gem_object_put(obj); memset(view, 0, sizeof(*view)); ldrm_leave(&f); return ret; }
     view->pixels = v->map.is_iomem ? (const void *)v->map.vaddr_iomem : v->map.vaddr;
     view->bytes = obj->size;
@@ -260,10 +271,7 @@ void linuxdrm_bo_vunmap(struct linuxdrm_file *file, struct linuxdrm_bo_view *vie
     if (ldrm_enter(&f, file->device)) { memset(view, 0, sizeof(*view)); return; }
     if (__builtin_setjmp(f.jmp)) { (void)ldrm_unwound(&f); memset(view, 0, sizeof(*view)); return; }
     ldrm_set_pid(file->pid);
-    if (!dma_resv_lock(v->obj->resv, NULL)) {
-        drm_gem_vunmap(v->obj, &v->map);
-        dma_resv_unlock(v->obj->resv);
-    }
+    drm_gem_vunmap(v->obj, &v->map);   /* amendment request 20: drm_client.c:369, the helper locks */
     drm_gem_object_put(v->obj);
     memset(view, 0, sizeof(*view));
     ldrm_leave(&f);
diff --git a/src/kernel/drivers/video/linuxdrm/mem.c b/src/kernel/drivers/video/linuxdrm/mem.c
index 646888f8c..92d8a3af1 100644
--- a/src/kernel/drivers/video/linuxdrm/mem.c
+++ b/src/kernel/drivers/video/linuxdrm/mem.c
@@ -50,7 +50,8 @@ static struct {
     uint32_t pages_live, pages_peak, refusals, runs_live;
     int caching_recorded, vmap_recorded;
     uint32_t kept_wb;                   /* round 6 (N7): WC requests the platform left write-back */
-    struct { const volatile void *addr; size_t bytes; } iomaps[LDRM_MAX_IOMAPS];
+    /* owned: the owner's io_map made it (fx-r300 round 7), io_unmap ends it. */
+    struct { const volatile void *addr; size_t bytes; bool owned; } iomaps[LDRM_MAX_IOMAPS];
     struct { void *addr; unsigned int count; } vmaps[LDRM_MAX_VMAPS];
     struct list_head shrinkers;
     struct ldrm_fault_sink *sink;
@@ -437,18 +438,32 @@ int ldrm_dma_map_sgtable(struct device *d, struct sg_table *t, enum dma_data_dir
 /* ---- io mappings: the owner's BARs only ---------------------------------------- */
 void __iomem *ldrm_ioremap(resource_size_t addr, size_t size, int caching)
 {
-    (void)caching;   /* the owner mapped its BARs with their caching (fbdev WC, MMIO UC) */
     const struct linuxdrm_device *d = owner_device();
     if (!d || !size) return NULL;
     for (unsigned b = 0; b < 6; b++) {
         u64 base = d->owner.bar[b], end = base + d->owner.bar_bytes[b];
-        if (!d->owner.bar_map[b] || !d->owner.bar_bytes[b] || addr < base || (u64)addr + size > end) continue;
+        if (!d->owner.bar_bytes[b] || addr < base || (u64)addr + size > end) continue;
+        /* fx-r300 round 7: a BAR the owner does not map whole is mapped on
+         * demand by the owner (linuxdrm.h io_map), only the range asked for,
+         * as Linux ioremap does. */
+        if (!d->owner.bar_map[b] && (!d->owner.io_map || !d->owner.io_unmap || size > UINT32_MAX)) continue;
         unsigned slot = LDRM_MAX_IOMAPS;
         for (unsigned i = 0; i < LDRM_MAX_IOMAPS; i++) if (!mem.iomaps[i].addr) { slot = i; break; }
         if (slot == LDRM_MAX_IOMAPS) return NULL;
-        void __iomem *v = (char __iomem *)d->owner.bar_map[b] + (addr - base);
+        void __iomem *v;
+        if (d->owner.bar_map[b]) {
+            /* the owner mapped its BARs with their caching (fbdev WC, MMIO UC) */
+            v = (char __iomem *)d->owner.bar_map[b] + (addr - base);
+        } else {
+            v = d->owner.io_map(d->owner.io_ctx, b, (uint32_t)(addr - base), (uint32_t)size, caching);
+            if (!v) {
+                ldrm_record("[linuxdrm] ioremap 0x%llx+0x%zx refused by the owner", (unsigned long long)addr, size);
+                return NULL;
+            }
+        }
         mem.iomaps[slot].addr = v;
         mem.iomaps[slot].bytes = size;
+        mem.iomaps[slot].owned = !d->owner.bar_map[b];
         return v;
     }
     ldrm_record("[linuxdrm] ioremap 0x%llx+0x%zx refused: outside the owner's BARs", (unsigned long long)addr, size);
@@ -459,7 +474,16 @@ void ldrm_iounmap(const volatile void __iomem *v)
 {
     if (!v) return;
     for (unsigned i = 0; i < LDRM_MAX_IOMAPS; i++) {
-        if (mem.iomaps[i].addr == v) { mem.iomaps[i].addr = NULL; mem.iomaps[i].bytes = 0; return; }
+        if (mem.iomaps[i].addr != v) continue;
+        if (mem.iomaps[i].owned) {
+            const struct linuxdrm_device *d = owner_device();
+            if (d && d->owner.io_unmap)
+                d->owner.io_unmap(d->owner.io_ctx, (void *)(uintptr_t)v, (uint32_t)mem.iomaps[i].bytes);
+        }
+        mem.iomaps[i].addr = NULL;
+        mem.iomaps[i].bytes = 0;
+        mem.iomaps[i].owned = false;
+        return;
     }
     WARN(1, "iounmap of a mapping the layer did not make");
 }
```

### 22.1 fx-nv30 round 9 (2026-11-25): no new layer change; one request

Round 9 changes no layer file. The `io_map` text of change 22 is
byte-identical to fx-r300 round 7's committed text (`wt/r300` `45209f30f`;
f7-family-nvidia-nv30.md 21.4), so one copy is merged.

The nouveau display units linked this round (f7-family-nvidia-nv30.md 21.5,
21.10) need nothing more from the layer. Their open references are NV50+
and DisplayPort names that NV30-NV4x never reaches, plus fbcon; the module's
glue answers them (`excluded.c`, `excluded_drm.c`). The module declares
`LINUXDRM_KMS_OBJECTS`: its CRTCs, encoder and connector are probed through
GETRESOURCES/GETCONNECTOR and never committed. The module's BAR1 ioremaps
(dispnv04's text-mode font save) now go to the layer's `ldrm_ioremap`, i.e.
the owner's `io_map`, so the port keeps no second path to VRAM.

The request: the I2C encoder slaves dispnv04 binds through
`drm_encoder_slave` (`drm_i2c_encoder_init`: CH7006 TV-out, SIL164 TMDS)
need `i2c_new_client_device` to create a client for a registered driver.
The layer now answers -ENODEV, so boards with those external encoders get
no TV-out or external DVI until it does.

## 23. Amendment request from fx-nv30 round 10 (2026-11-25): I2C client devices

Status: **request** for fx-gpuplat (the layer owns its I2C core,
`linuxdrm/kms.c` and `include/ciuki_linuxdrm.h`). Nothing of it is applied
in `wt/nv30`; f7-family-nvidia-nv30.md 22.4 is the lane's side.

**Need.** dispnv04 creates its external encoders through
`drm_i2c_encoder_init` (`drm_encoder_slave.c:52-95`, the layer's tree):
the Chrontel CH7006 TV encoder (`dispnv04/tvnv04.c:37-59, 238-241`) and the
Silicon Image SiI 164 TMDS transmitter of a DVI output
(`dispnv04/dfp.c:624-653`); `sil164_encoder_init` then creates the
dual-link slave of the same driver (`drm/i2c/sil164_drv.c:374-390, 408`).
Today `i2c_new_client_device` answers -ENODEV, `i2c_register_driver`
-ENODEV and `i2c_client_has_driver` false (`ciuki_linuxdrm.h`), so those
outputs are not created: no TV-out on NV4x boards with a CH7006, no DVI on
boards whose DVI goes through an external SiI 164.

**Upstream behaviour** (Linux v6.1.100, `drivers/i2c/i2c-core-base.c`,
read from the gregkh/linux v6.1.100 mirror, and `include/linux/i2c.h`):

- `i2c_register_driver` (`:1950-1976`) sets the driver's owner and bus,
  registers it with the driver core (which probes every matching unbound
  client) and walks the existing adapters (`__process_new_driver`,
  `:1938`: class-based detection only for drivers with `detect` and an
  address list; CH7006 and SiI 164 have neither). `i2c_del_driver`
  (`:1991-1997`) unbinds its clients and unregisters it.
  `drm_i2c_encoder_register`/`_unregister` wrap them
  (`include/drm/drm_encoder_slave.h:147-161`); the drivers call them from
  `module_init`/`module_exit` (`ch7006_drv.c:515-547`,
  `sil164_drv.c:434-451`).
- `i2c_new_client_device` (`:917-995`): allocate (-ENOMEM); copy flags,
  address, type (the client's name), platform data and IRQ; check the
  address (`i2c_check_addr_validity`, `:729-745`: 7-bit 0x01-0x7f, 10-bit
  up to 0x3ff, else -EINVAL) and that no client of the adapter uses it
  (`i2c_check_addr_busy`, `:803`, -EBUSY); then `device_register`, which
  matches the registered drivers (`i2c_device_match`, `:116`: OF, ACPI,
  then `i2c_match_id` of the driver's `id_table` by name, `:101-113`) and
  probes the match (`i2c_device_probe`, `:466`: IRQ from `init_irq`,
  -ENODEV without an id table, a devres group, then `probe_new(client)` or
  `probe(client, i2c_match_id(...))`). A failed probe leaves the client
  registered without a driver; the caller sees it through
  `i2c_client_has_driver` (`i2c.h:885-888`: `!IS_ERR_OR_NULL(client) &&
  client->dev.driver`).
- `i2c_unregister_device` (`:1003`): nothing for an error or NULL pointer;
  otherwise the driver's `remove` (`i2c_device_remove`, `:600`), the devres
  group released, the client freed. `i2c_del_adapter` (`:1699`)
  unregisters the clients still on the adapter (`:1737`,
  `__unregister_client`, `:1670`).
- `drm_i2c_encoder_init` also calls `request_module` (`:62`) and
  `try_module_get(client->dev.driver->owner)` (`:71`); with the drivers
  linked into the module object, the layer's existing answers (-ENOENT, and
  true/no-op) are already right.

**Interface requested** (one I2C client model for every module of the
layer; names and semantics are upstream's):

| Entry point | Layer behaviour |
| --- | --- |
| `i2c_register_driver(owner, d)` / `i2c_add_driver` | adds `d` to the layer's driver list (per bound module; -EBUSY for a second driver of the same `driver.name`); sets `d->driver.owner`; probes each live client without a driver whose name is in `d->id_table`; 0 |
| `i2c_del_driver(d)` | for each client bound to `d`: `remove` (if any), its devres released, `dev.driver = NULL`; `d` removed from the list |
| `i2c_new_client_device(adap, info)` | upstream's checks and errors (`ERR_PTR(-ENOMEM/-EINVAL/-EBUSY)`); a registered adapter only (`-ENODEV` otherwise, recorded); the client on the adapter's client list; the first registered driver whose `id_table` names `info->type` probed in `i2c_device_probe`'s order (no OF/ACPI/IRQ sources; `irq = init_irq`); `dev.driver` set only when the probe returned 0; the client returned either way |
| `i2c_client_has_driver(c)` | upstream's body (`i2c.h:885-888`) instead of `false` |
| `i2c_unregister_device(c)` | upstream's: NULL/ERR_PTR ignored; `remove` if bound; devres released; unlinked; freed |
| `i2c_del_adapter(a)` | unregisters the clients still on `a` before unlinking it (`:1737`) |
| `struct i2c_client` | `dev.driver`, `dev.platform_data`, `dev.parent = &adapter->dev`, drvdata, the devres group (the layer's `struct device` already carries most of these) |
| `struct i2c_driver` | upstream's `address_list` and `clients` list fields may stay absent (class detection is not needed by any module of the layer) |

The client I/O the two drivers use is already the layer's
(`i2c_master_send`/`i2c_master_recv` over `i2c_transfer`,
`ch7006_drv.c:397-401`, `ch7006_mode.c:373-388`, `sil164_drv.c:111-127`).
Concurrency is the module's own (the probes run inside the module's
display creation, under its bind); no new lock. Records:
`[linuxdrm] i2c client <type> addr <a> on <adapter>: driver <name>|none`;
statistics `i2c_clients`, `i2c_probes`, `i2c_probe_failures` appended to
`struct linuxdrm_stats`.

**Host evidence requested of the layer** (its own tests): a registered
driver probed for a matching client with its id entry; a client with no
driver (`i2c_client_has_driver` false); invalid and busy addresses; remove
at `i2c_unregister_device`; `i2c_del_driver` unbinding its clients;
`i2c_del_adapter` unregistering leftovers; a probe failure leaving the
client unbound. This lane then links `DISPLAY_I2C` (the CH7006 and SiI 164
units, staged since round 9), runs their `module_init` from the module's
init (the layer's `ldrm_init_<unit>` names), and adds model slaves at 0x75
(CH7006) and 0x38/0x39 (SiI 164 and its dual-link slave) to the module
test's DDC bus with a DCB TV and TMDS entry.


## 24. fx-r300 Round 10 listed layer amendments (2026-11-26)

The merge retains both owner.step/step_ctx and client_bars. The IRQ platform
adds irq_thread_queue/irq_thread_complete; linuxdrm_irq_thread is the real
kernel worker entry under the render3d reservation. The shared IRQ chain
holds the level line per member token until all thread actions complete;
removal drops only its own hold. Deferred client wait steps can help drain
that work under the same reservation (otherwise a fence waiter would block
the worker whose interrupt completes its fence). Tests exercise real worker
queue/completion/stale wakes and two peers through the actual registry.

The process-mm service adds temporary get/put references for modules which
capture current->mm before registering their interval notifier (Radeon;
i915 inserts first). The memory service provides SG-to-page DMA address
conversion for USERPTR. put_page releases a user pin when its page is a
user-memory record; the ordinary allocated-page refusal is unchanged. No
upstream layer byte changes. See f7-family-radeon-r300.md section 18 for
sources, the family-specific GUP adapters and the listed Radeon error patch.


## 25. fx-i915 Round 12 layer integration

The reversible `linuxdrm_device_hold` retains files and VMAs and returns
`-EBUSY` before open, ioctl (including GEM_CLOSE), close, mmap, VMA close
or a mapping fault can enter the module. An outstanding kernel BO view
refuses the hold; shrinking retains the device's resources while held.
The owner's `linuxdrm_call` can suspend/resume it. Permanent quarantine
supersedes the hold and preserves the layer's containment/teardown policy.
The hold does not mask the owner's interrupts: upstream resume needs them
before modesetting. The family suppresses them during firmware ownership.

An optional pair of `linuxdrm_owner.operation_begin/operation_end` hooks
excludes CPU console drawing around an outer thread operation, its queued
work and RCU completions; interrupt frames do not call these hooks. i915
uses this for hotplug, lastclose and explicit mode changes. The registered
console provider is a retained module pointer (`display_slot`); its callers
pin the display binding. Provider work takes the existing DRM reservation;
a stop holding the presenter uses `w32_render3d_try_locked` and refuses
rather than waiting for another reservation holder.

The built-in system, unbound, long and high-priority queues have distinct
identities. Flush takes the queue's enqueue sequence at entry, so work
requeued afterwards waits for the next flush. Destroy drains chained work;
a queue that fails to drain within the existing bound is retained. A work
item marked `ldrm_work_after_locks` defers before callback entry. No mutex
acquisition restarts a callback or discards a nested flush. The adapter's
render-node selection for DRIVER_RENDER was already present in the merged
integration; the primary path remains for other drivers.

References: [Linux workqueues](https://docs.kernel.org/6.1/core-api/workqueue.html),
[render nodes](https://docs.kernel.org/6.1/gpu/drm-uapi.html#render-nodes),
[DRM kernel clients](https://www.kernel.org/doc/html/v6.1/gpu/drm-client.html).
The i915 owner contract and test evidence are in section 23 of
[f7-family-intel-gen2-gen3.md](f7-family-intel-gen2-gen3.md).

### 25.1 Round 13 hold correction

Taking the hold also synchronously revokes the device's installed client
PTEs through the existing platform `unmap` callback, while retaining VMAs
and files. The hold is visible before revocation, so neither cached-frame
accessor may repopulate a PTE: both resolve through `linuxdrm_map_pages`.
The mapping list is protected by the existing service reservation; interrupts
remain excluded during hold admission and revocation. Without `unmap`, a
device with live mappings refuses the hold with `-EOPNOTSUPP`. Release only
reopens the fault path. This follows the CPU-PTE revocation and refault
semantics in Linux 6.1.100 `i915_gem_object_release_mmap_gtt` and its
[GEM documentation](https://docs.kernel.org/6.1/gpu/drm-mm.html).


Sections 26-28 were numbered 25-27 on the fx-r300 lane; they follow the
installed line's section 25 since fx-gpumerge round 3 (merge order).

## 26. fx-r300 Round 13 continuation: native DDX files and GEM names

Listed shared-layer changes for integration review:

- `linuxdrm_module.gem_names`, default zero, permits Linux GEM_FLINK and
  GEM_OPEN only for an explicit KMS PROVIDER with KMS services and an actual
  MODESET device. Both still run through the original DRM ioctl dispatcher:
  authentication and render-node refusals are unchanged. OBJECTS/default
  modules retain the restricted `name_open` policy and FLINK refusal.
- `linuxdrm_file_is_master` queries the real file's current-master state.
  `linuxdrm_read_events` invokes its original read operation with temporary
  O_NONBLOCK and a bounded trusted kernel buffer. It restores the flags on
  normal and unwound exits; no process copy hook is granted to the caller.
- Referenced PID records persist across alternating file operations, as
  Linux's `struct pid` identity must for `drm_master_check_perm`. The list
  removes a record at its final put. Allocation failure at a new process
  open returns ENOMEM before file creation; user-memory invalidation also
  propagates that failure instead of running with stale credentials.

The family-private transport above these services admits only a bound
provider, checks the display generation, and uses monotonically allocated
private descriptor tokens. It holds referenced
BO views only for its own successful GEM_MMAP offsets; live views prevent
file close and generation end. A closed/reused GEM handle cannot retarget
a cached mapping. These are private kernel interfaces; no public SDK or
userspace wire record changes.
If two GEM views return the same kernel address, the private transport
refuses the second with EBUSY rather than allowing fd-less munmap to
release the wrong file's view. The EXA/mapping lifecycle must resolve any
required aliases before runtime admission.

Research: [Linux DRM userspace/master rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[reservations and sharing](https://docs.kernel.org/6.1/driver-api/dma-buf.html),
and the pinned `drm_auth.c:236-287`, `drm_file.c:552-630,686-743,850-869`,
`drm_gem.c` and libdrm 2.4.110. See the family contract section 21.2 and
the Round 13 continuation report for exact host commands and outstanding
native display/EXA/PRESENT work. No KMS DDX admission follows from these
transport services alone.

The native event worker additionally uses `linuxdrm_events_ready(file)`:
it enters the same serialized DRM frame, rejects lost ownership and calls
the actual file operation `poll` with no wait registration. It returns 1/0
from EPOLLIN/EPOLLRDNORM without consuming the upstream event list; errors
remain negative errno. The nonblocking reader above consumes whole records
only after readiness. This is a private K2 library service, with the normal
header-content versioning; no public ABI or host select syscall is added.

The family transport's new scoped BO-view API resolves the previously
reported same-address aliases using monotonically allocated mapping leases.
The unscoped interface still refuses ambiguity and cannot release a scoped
view. Each scoped record retains its actual GEM reference and the real file;
the reference survives handle close and blocks file/generation release.
This does not change the shared `linuxdrm_bo_vmap` placement semantics or
pin a buffer. See family contract section 21.5; persistent front/shadow and
cursor mappings still need their native lifecycle before activation.

The R300 continuation adds private `linuxdrm_iomap_query(address, bytes,
physical, applied)` inside the serialized operation. It describes a contained
interval of a retained current-device mapping, with outputs unchanged on
failure, and rejects loss/quarantine, crossing/overflow, unknown addresses and
unknown/WB caching. Platform maps retain the platform's actual `applied` result;
owner and whole-BAR maps require the appended optional `linuxdrm_owner.io_query`.
The layer validates that callback's physical result against its own interval.
No callback means truthful refusal, with existing mapping behavior unchanged.
This query creates no lifetime or access grant: the caller must hold the real
mapping/module/BO and display/registry exclusion. See family contract 21.19
and Linux [device I/O](https://docs.kernel.org/6.1/driver-api/device-io.html) /
[PAT](https://docs.kernel.org/6.1/x86/pat.html). It never infers applied caching
from TTM's request and changes no upstream source or public SDK ABI.

## 27. fx-r300 Continuation 19: the shared KMS scanout helpers (2026-11-28)

These are the display-core services that every KMS lane (radeon R300/R4xx,
i915, nouveau61) uses to make its pinned scanout object the display's
frame, following Linux `drm_fb_helper`. Contract and Linux references:
`docs/design/f7-family-radeon-r300.md` 21.30.

- **P1, `drivers/fbdev.c` (`ciuki/fbdev_native.h`).**
  - `fbdev_native_attach(lease, publication, flags, accel)`: inside the
    change that took the aperture, after `fbdev_native_publish`.
  - **Direct case.** fbdev maps the front through its own window with the
    provider's applied UC/WC type, so the console, the desktop and DOS
    windows draw straight into it. This is radeonfb's / intel_fbdev's /
    nouveau_fbcon's mapping of the pinned BO.
  - **`FBDEV_NATIVE_SHADOW`** (a BO the CPU cannot map, Linux
    `drm_fbdev_use_shadow_fb`): a RAM shadow whose damage union is copied
    every 50 ms through `fbdev_native_access`.
  - `fbdev_change_begin` detaches: the ops stop and the mapping is
    revoked; the publication and the lease stay.
  - `fbdev_native_attached()` and `fbdev_native_shadow_round()` complete
    the interface.
- **P2, `core/display.c` (`ciuki/display_driver.h`).**
  - `display_kms_register(&struct display_kms_scanout{handover, handback,
    restore})`. One provider at a time.
  - The display worker hands over in the desktop mode. Every display
    transaction that needs firmware video hands back first
    (`change_begin_firmware`), and its commit is the provider's
    `fbdev_aperture_restore` (`frame_commit`).
  - Firmware-only operations that set no mode (DPMS, panel sync, power
    state) are refused while the scanout is attached.
  - Two failed hand-overs latch the provider off.
  - `display_kms_unregister` refuses while the scanout is attached.
- **Reference worker.** `src/kernel/drivers/video/radeon2d/kms_worker.c`
  holds the sequence and its unwinding. A lane writes its own worker over
  its DDX/module, with the same three steps.

## 28. fx-r300 continuation c21: DRI2 client authentication in the adapter (listed layer change, 2026-11-29)

`struct linuxdrm_ciuki_owner` gains an appended optional hook,
`authenticate(ctx, file)` (`linuxdrm/adapter.h`).
- `ld_open` opens a client's file on the **primary** node instead of the
  render node when the owner has the hook and the OPEN's layout names a
  DRI2 back buffer (`ciuki_drm_info.back`). It then calls the hook.
- A failure closes the file and fails the OPEN. An unwound release keeps the
  file, as `ld_close` does.
- Owners without the hook, and layouts without `back`, keep the render node.

This is Linux DRI2's model: Mesa's DRI2 loader opens `/dev/dri/cardN`, gets
a magic (`drmGetMagic`), and the X server authenticates it
(`DRI2Authenticate` → `drmAuthMagic`). Upstream `drm_gem_open_ioctl`
(DRM_AUTH) then admits the server's back-buffer name. The render node
refuses GEM_OPEN by design.

The radeon provider owner (`radeon2d/kms_owner.c` provider mode, design
f7-family-radeon-r300.md 21.34) implements the hook: upstream
`drm_getmagic` through the module (`radeon_kms_file_magic`), then the
activated ATI server's `DRI2Authenticate`. The i915 and nouveau61 KMS lanes
can use the same hook with their own DDX. This is for fx-gpuplat to adopt,
as D25/D26 were.


## GPU integration: shared native services (fx-gpumerge round 6, 2026-12-02)

The integration uses one native server service for each upstream layer:

- The fx-chromeops continuation adds the complete pinned X.Org 1.7.7
  XvMC bridge/extension on the same native DIX resources and copied request
  dispatcher. Owner binding checks display generation and retirement;
  borrowed XVideo ports and original context/child references retain their
  lifetimes through failed screen/reply/cleanup operations. This is common
  service evidence. The fx-chromeops DRI1 screen/VT fixture also binds the
  actual VIA DDX to the existing master and whole module; it exercises
  original IGA2 saves and real DMA snapshots. The canonical DDX now borrows
  that master before PreInit, with the exact visible-front lease and a
  separately bound actual Mesa client across live-client VT/close. Actual
  VIA XvMC context/surface/subpicture resource callbacks also run through
  the shared copied protocol in an explicit host-only binding. The secure
  decoder frontend remains unconnected. Shared XvMC retirement now executes
  original device destructors inside the native pre-unlink guard, retaining
  DIX/client/reference state on refusal and remembering completed stages.
  Actual VIA compose failure retains the closing client across generic fault
  clear. Canonical full 640x480 Mesa draw/swap and live-client VT pass at
  16/32 bpp. A further canonical WGL fixture binds the actual frontend,
  copied DRM dispatcher, module and kernel Mesa presenter to that same
  owner at both depths, with fullscreen/window pixels, native 2D and live
  VT. Its qualification/authority inputs are modeled; real DOS broker
  handback/restore remains outside that composition.
  No extra DRM master or raw client MMIO mapping is created.

  The subsequent fx-chromeops host composition links the actual display and
  framebuffer change transaction to the BIOS broker/VESA callbacks, with
  one real registry for both firmware and OpenChrome. A live WGL client
  refuses DOS entry before firmware. The closed-client path returns VGA
  exclusively to DOS mode 13h, refuses native restart during that lease,
  then verifies firmware mode readback and publishes a fresh framebuffer
  generation for the next DDX/WGL iteration at 16/32 bpp. BIOS execution
  and hardware remain modeled. It does not preserve a live context through
  DOS, qualify a board or complete the secure decoder/rotation/recovery
  obligations. The H6 module audit now also proves that the pinned Linux
  VIA PCI table refuses the actual H6 IDs before hardware/allocation;
  emitting a corrected marker is not H6 AGP/IRQ evidence.

  The next XvMC storage prerequisite resolves an active client's typed child
  on its actual bound screen and holds the shared resource reentry guard
  during a trusted native copy callback. The VIA callback uses the original
  logical BO extent and complete pinned client MPEG/normal/Pro HQV waits
  before copying. Foreign/retiring resources, page padding, stale authority,
  absent maps, device errors, timeout and a frozen clock refuse without
  retiring backing; private quarantine survives clearing the generic fault.
  This kernel-only seam provides no raw device map or decoder submission,
  and complete frontend/rotation/recovery/H6 admission remains open.

  The subsequent private native MPEG frame call resolves target/past/future
  surfaces together and binds complete original client begin/slice/flush/sync
  functions and normal/Pro packet encoders to the same master. K8M800 PCI and
  actual-ID PM800 Pro AGP host models exercise it at both desktop depths,
  with copied submissions, original fences/waits, exact register/packet
  oracles and retained failure state. IRQ-by-BDF matches the bound master's
  identity, and retirement runs the existing completion work before checking
  DMA pins. This supplies native packet/status/lifetime evidence; the full
  application frontend, decoded pixels, H6, rotation and whole hang recovery
  remain separate obligations.

  The fx-chromefin Part 3 private binding also runs the complete original
  palette, Blend/Blend2 and status functions. Mixed typed child access uses
  this same shared guard and requires one original parent. Deferred
  associations are DIX names cleared only after successful child retirement;
  they cannot retain temporary pointers or follow a reused name. Canonical
  K8M800/PM800 fixtures check original palette registers, YV12/NV12 plane
  copies, IA44/AI44, actual SAREA status and failed-release/submission
  retention. This does not complete application/Xlib/PutSurface dispatch,
  rotation/recovery/H6 or live-context DOS handback. No public ABI changes.

  The fx-chromefin Part 4 native presentation/attribute binding uses the
  same original master and shared XVideo service. Whole original PutSurface,
  hide and context attribute functions, normal/Pro flip encoders and Pro
  shadow helpers run under typed context/child guards, checked BO/clip bounds,
  real waits and generation/client/fault postchecks. Context state retains
  scalar values only; copied query/get outputs publish after authority holds.
  Canonical K8M800/PM800 models at both depths check original plane/control
  words, SAREA, attribute persistence and retained submission failure. HQV
  completion status is modeled; overlay raster, decoded MPEG and complete
  application/Xlib/DRI/drawable dispatch remain unqualified. Rotation,
  recovery, positive H6 and live-context DOS obligations are unchanged.
  Whole original descriptor setup/release uses the registered adaptor and
  per-request owned names with OOM rollback; whole original matrix loading
  preserves all four selectors and loaded flags in each packet encoder.

  The fx-chromefin Part 5 native contexts retain those original quantizer
  tables across temporary encoders, pictures and VT. Whole original
  defaults/load functions initialize/update the owned context. Shared typed
  context/surface staging now has a distinct infallible CPU metadata commit
  after final authority/client/active-VT checks, under the resource guard.
  Actual K8M800/PM800 module fixtures cover context switches, held parents,
  name reuse and retained state after late authority or transport refusal.
  This supplies persistent native state, not the missing process/application
  frontend, MPEG decoded pixels or the rotation/recovery/H6/live-context DOS
  implementations. No shared DRM ABI or device algorithm changes.

  Part 6 applies the same final guarded CPU commit to native palette,
  blend association, attribute and last-display/region metadata. Mixed
  typed children retain their original common parent and resource exclusion
  through the final client/VT/owner/fault check and infallible copy. The
  single-child access path also rechecks active VT after owner authorization.
  Whole original frontend/packet bodies and source pins are unchanged;
  actual K8M800/PM800 host fixtures retain CPU state after completed
  module/overlay work is refused by the final authority check, then retry.
  This does not roll back hardware/SAREA effects or close application
  transport, MPEG pixels, rotation, recovery, H6 or live-context DOS gaps.

  Part 7 adds the copied application/logical-file bridge to those same
  native XvMC resources and complete original functions. A transient
  media_open hint during DRM OPEN lets VIA avoid an unneeded Mesa heap;
  normal clients keep their reservation. File-owned DIX identities/names
  persist through failed retirement, and live sessions block display stop
  before resident/VGA changes. Per-request window clips come from the actual
  shared drawable lock. Public records have ABI oracles and libciuki supplies
  the native channel. Original Xlib/DRI client connection and remaining
  low-level libraries, decoded pixels and independent rotation/recovery/H6/
  live-context DOS obligations remain open. OpenChrome PATCHES 45 records
  source pins, alignment/overlay-cache lifetime corrections and evidence.

  Part 8 of fx-chromefin additionally compiles the complete original
  normal/Pro application, DRI protocol/drawable and low-level libraries.
  Their constructors/destructors borrow the same actual master and serve
  the copied application channel; private original drawable hashes consume
  held native clips. No client device map or second owner is created.
  Original DIX references retain context/child libraries through refused
  retirement. Signed-short XVideo destinations use original DDX clipping
  for partially offscreen windows under the actual screen clip. Exact
  sources/limitations are OpenChrome PATCHES 46 and its Part 8 design.
  Rotation closes by the directive's upstream-source finding, without
  claiming runtime support; H6/recovery/live-DOS stay with parallel lanes.

- `xddx/gc_copy.c` serves every port's `GetScratchGC`/`ValidateGC`/`CopyArea`.
  The pixmap subset follows X.Org 1.7.7 `mi/micopy.c` (`miDoCopy`,
  `miCopyRegion`) and `exa/exa_accel.c` (`exaCopyNtoN`, including the two
  direction BitBLT case). `xddx/exa.c` submits the ordered boxes once, marks
  synchronization, or uses the driver's CPU access hooks and the shared FB
  copy when acceleration refuses. Ports with `sync_pixmap` also complete
  the destination before this synchronous native service returns. ATI's
  present command dump is diagnostic; wire and lifetime checks still gate.
- `xddx/drm.c` is the shared native libdrm 2.4.110 core. ATI's former
  `ciuki/radeon_drm.c` is removed; `radeon_drm_transport.c` supplies only
  `xddx_drm_ops` over the real RADEON.CKM primary file. Its libdrm_radeon
  BO/CS library retains its private namespace. The core follows upstream
  `xf86drm.c` interface version 1.3.0, auth error conventions and master
  query, and `xf86drmMode.c` event-context versions 1–4, including EAGAIN
  for an empty nonblocking read. Each BO view owns a distinct map record,
  even when two views share a kernel address. Plain munmap excludes BO
  views; exit releases each mapping by its record. Refused unmap/close retains
  the record; shutdown releases views, files, then the transport generation.
  `drmClose` of a file that a mapping still holds removes the descriptor at
  once (`lookup` no longer finds it) and releases the file at its last
  `drmUnmap`; `xddx_drm_fini` releases what is left. This is the contract of
  every port on the unified server (lead decision 4 of fx-intelops round 5,
  2026-12-20), replacing the former EBUSY refusal of such a close. Linux
  releases a file at its last reference and a mapping holds one
  ([Linux 6.1 `mm/mmap.c`](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/mm/mmap.c?h=v6.1.100)
  `remove_vma` → `fput`, `fs/file_table.c` `__fput`), and libdrm's
  `drmClose` is `close(2)` on the descriptor (libdrm 2.4.110 `xf86drm.c`).
  xf86-video-intel 2.21.15 `I830FreeScreen` closes the master descriptor
  before `intel_bufmgr_fini` unmaps its objects (`intel_driver.c`
  1095-1097), which the refusal broke. Pinned change:
  `third_party/xorg-server-headers/PATCHES.md` R4-4; the shared
  `tests/host/xddx_dri2_test.c` and `test_nouveau_ddx` check the deferred
  release.
- Every Linux DRM KMS console registers the same `display_kms_provider`
  through `display_kms_register`, retaining one exclusive owner in the
  display core. i915 supplies its native mode-inventory operations;
  Radeon supplies firmware-inventory handover, handback, restore and
  optional mode operations. These preserve the providers' upstream
  sequences, with one registration, worker-start transaction, unregister
  and module-reference scan. An adopted render console excludes this
  owner. Failed worker startup retains nothing. Active handovers, owed
  firmware restoration and full-screen use prevent unregister; a native
  inventory owner may unregister during an admitted display handback.
  The earlier separate `display_kms_scanout_*` API is removed.

Primary sources checked against the pinned repository sources:
[X.Org 1.7.7 release archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
(`mi/micopy.c`, `exa/exa_accel.c`, `exa/exa_unaccel.c`),
[DDX lifecycle design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[libdrm 2.4.110 release archive](https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz)
(`xf86drm.c`, `xf86drmMode.c`, `radeon/radeon_bo_gem.c`),
[Linux 6.1 KMS object model](https://docs.kernel.org/6.1/gpu/drm-kms.html) and
[DRM primary files and master ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication).
The release indexes were available online; the source browser endpoints
refused access, so the exact source functions were read from the retained
release archives. No upstream source bytes are changed by this round.

The ledger's SiS E19 note follows the completed `fx-sis315win` lane and
[xf86-video-sis 0.12.0](https://www.x.org/releases/individual/driver/xf86-video-sis-0.12.0.tar.bz2)
`src/sis310_accel.c:1755–1816` (`SiSPrepareCopy`/`SiSCopy`) and the queue
macros in `sis310_accel.h`: distinct source/destination bases and pitches,
`DEV_HEIGHT = 0xfff`, the copy ROP and queued rectangle commands. This is
an exact-chip verification item, not new hardware evidence. The window
lane's merge and its SiS/i740 integration checks remain the lead's work.

The native-layout snapshot keeps exact line/tag fingerprints and explicit
folder decisions. Its discovery subtracts unstaged deletions from the
cached/untracked list, matching the documented
[`git ls-files --deleted`](https://git-scm.com/docs/git-ls-files) behavior.
This lets the required read-only audit run before the lead stages the
removed private implementations. Direct missing inputs still fail; no
classification catch-all or runtime layout change is introduced.

The host desktop replay records exact screen points. Its fixture now feeds
`CIUKI_INPUT_ABSOLUTE` coordinates normalized to 0..65535 and checks that
the resulting pointer position equals the recording. Raw relative counts
pass through session pointer ballistics. The fake launcher also captures
`desk_fg_request_grants` and the launch origin as `desktop.c:launch_bind`
does, so its first window exercises the normal foreground admission path.
The protocol behavior was checked against Microsoft's
[MOUSEINPUT reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-mouseinput),
[mouse_event reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-mouse_event) and
[SetForegroundWindow rules](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow).

## NVIDIA native movable-view continuation

The v3.3 NVIDIA personality uses kernel-private `vmm_replace_frames` over
its own retained MMIO-window reservations. The owner validates every RAM
frame against its pinned DMA run or every VRAM frame against the live
registry-backed heap mapping, and supplies those mappings' cache bits.
The VMM validates the full address/table/frame/cache-alias range before
replacing PTEs and invalidates each changed virtual page. Refusal preserves
the old PTEs. This adds neither user-mapping authority nor a RAM limit.
BO movement stays in the original v3.3 TTM/nouveau; the private serialized
return boundary refreshes native DDX views, while publication/PM explicitly
revokes and restores them. See [the DDX continuation](nouveau-ddx-port.md).

## NVIDIA operational continuation: I2C client lifetime

Research checked after `date -Iseconds` on 2026-12-14. Section 23 is now
an implementation contract for the NVIDIA operational lane. The original
Linux v6.1 [I2C core](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/i2c/i2c-core-base.c)
(`i2c_match_id`, `i2c_device_probe/remove`, `i2c_new_client_device`,
`i2c_register_driver/del_driver`, `i2c_del_adapter`) and the
[managed-resource contract](https://docs.kernel.org/6.1/driver-api/driver-model/devres.html)
were read online. The pinned v6.1.100 encoder units and
`drm_encoder_slave.c` remain the exact chip-driver reference.

Implement client/driver binding in the existing serialized LinuxDRM I2C
service, retaining the registered client's device reference, ID match,
probe failure, remove and managed-action lifetimes. A failed probe leaves
an unbound client and releases its managed resources; adapter deletion
retires clients before the adapter. Driver registration before or after a
client must work. Duplicate addresses distinguish 7-bit and 10-bit clients.
Callbacks and retained driver/adapter/client pointers join the existing
module-reference scanner. Native device initialization and final put own
client storage, including references surviving unregister. No second bus,
Linux record cast, successful placeholder probe, or chip-state algorithm
is introduced. Linux OF/ACPI automatic enumeration and I2C mux topology
are not provided by this flat, explicitly instantiated GPU bus service.

The three complete original v6.1.100 CH7006/SiI164 encoder units must then
link in NVIDIA.CKM, with their original module initialization before probe.
Their original DRM encoder callbacks perform all output programming. The
v3.3 personality keeps its separate existing I2C implementation.

Allocation audit before enabling the encoder modules: the v6.1.100
`drm_encoder_slave.c:91-100` failure path frees the client but leaves
`encoder->bus_priv` dangling after a failed encoder initializer. Clear its
three slave fields on that failure, as the older personality already does.
The original CH7006 `get_modes` passes an unchecked mode duplicate to the
core, `create_resources` ignores TV-property allocation failure, and destroy
unconditionally destroys an optional scale property. Carry the corresponding
explicit allocation guards in exact derived-source patches and test each
allocation failure; retain all pristine release bytes. This changes error
unwind only, with every successful programming callback still upstream's.

### fx-radeonops continuation: process GEM mapping retirement

The shared Gallium transport now preserves an exact mapping/callback record
when UNMAP refuses. Private cg_drm_retire first refuses an active descriptor
owner, then retries retained mappings before cm_device disposes its
callback owner/authenticated client. The shared R300/NV30/SVGA/i915 wire
records select that private callback. Classic R100/R200 has the equivalent
rule in its libdrm GEM transport; no second kernel mapping manager or public
ABI is introduced. Descriptor reuse must not redirect an older mapping's
release, and retiring one owner must not release another's view. The new
native fixture in test_gallium_r300.py checks those cases. The decision
follows [mmap/munmap descriptor and release semantics](https://www.kernel.org/doc/man-pages/online/pages/man2/munmap.2.html)
and the retained libdrm 2.4.110 bindings. Support tiers do not change.

Final round (2026-12-19), integration with the shared mapping contract:
an UNMAP refused EACCES means the kernel has no client for the device any
more (revoked lease, closed or reaped client, quarantined device;
`drm/drm.c` request admission), so it can never succeed later. The saved
release is dropped at that refusal (the caller still gets -1/EACCES) and
the retirement treats it as complete; only other refusals (EBUSY) are kept
for a retry. The kernel contract is unchanged: the client file's release
closes the vma with its pages revoked, accesses are refused and the
process's mapping goes with the process. A revoked device is therefore no
longer retained for the life of the process, and its slot is reused.
`gallium_map_test.c` checks both ends: a library close with a live mapping
(UNMAP before CLOSE, no record left) and a lease that ends with a live
mapping (revoke and reap, refused accesses until process exit, then the
library's close frees its device under LSan); `gallium_mapping_retire_test.c`
checks the dropped record and the slot reuse.

## 29. Stolen memory of integrated devices, one rule for every family (fx-radeonops row 4, 2026-12-19)

Recorded after `date -Is` returned `2026-12-19T23:42:04+01:00`. Lead
decision of 2026-12-19 20:53 (fx-radeonops, row 4): an integrated GPU's
frame buffer in system RAM is used only when the CiukiOS memory manager
provably never hands it out, and the check is family-neutral so radeon
(RS100/RS200/RS300, `NB_TOM`) and fx-nvops (nForce IGPs, host bridge) share
it. Linux has no such check: radeon's `r100_vram_init_sizes`/`r100_mc_init`
([r100.c](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/gpu/drm/radeon/r100.c)
2791-2797, 2842) trust the chipset's range, and Linux leaves the range
alone only because the firmware did not report it as RAM
([e820.c](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/arch/x86/kernel/e820.c)
`e820__update_table`: overlapping entries take the higher type, so RAM never
wins over a reserved entry). CiukiOS proves that expectation before the
bind.

**Interface (appended, ABI of the shared layer only; no `ciuki/abi.h` or SDK
change).**

- Platform member `stolen_memory(ctx, base, bytes, &reason)`
  (`linuxdrm.h`, last member of `struct linuxdrm_platform`): 0 accepts,
  `*reason` names the class; a negative errno refuses, `*reason` names the
  first failed rule. A platform without the member refuses (-ENODEV,
  `no_platform_check`).
- `linuxdrm_stolen_memory(module, base, bytes)` (`mem.c`): what a module
  calls before its bind, outside the layer's frames. It records
  `[linuxdrm] stolen memory accepted module=%s base=0x%llx bytes=%llu
  class=%s` or `... refused ... reason=%s error=%d`; a positive platform
  answer becomes -EINVAL. The module refuses its bind on any nonzero answer.
- `linuxdrm/stolen_rule.h`: the E820 rule, pure (no kernel state), shared
  by the kernel platform and the host tests of every family.

**The E820 rule (`linuxdrm_stolen_rule`).** The range must be page aligned,
nonempty, at or above 1 MiB and below 4 GiB, and the map must exist. Every
page is either covered by a reserved entry, or unlisted at or above the end
of the highest RAM entry below 4 GiB (the top of memory), with every page
between that end and the range listed (`detached_from_memory` otherwise: an
unlisted range far above memory is the PCI window, not stolen RAM).
"Reserved" is AddressRangeReserved (type 2) and the types ACPI leaves
undefined (9-11, 13-0xEFFFFFFF), which "OSPM must treat ... as if the type
returned was AddressRangeReserved"
([ACPI 6.5, section 15, System Address Map Interfaces](https://uefi.org/specs/ACPI/6.5/15_System_Address_Map_Interfaces.html)).
Refusals: any other non-RAM type over the range (ACPI data 3, NVS 4,
unusable 5, disabled 6, persistent 7, 8, OEM-defined 12 and
0xF0000000-0xFFFFFFFF: `e820_firmware`), a RAM page no reserved entry
covers (`e820_ram`; the PMM, like Linux's sanitizer, lets a non-RAM entry
win over RAM), an unlisted hole below the top (`e820_hole`), and
`unaligned`, `below_1mib`, `above_4gib`, `no_e820`. Classes:
`e820_reserved`, `top_of_memory`, `reserved_to_top`.

**Kernel answer (`kernel.c` `ldk_stolen_memory`).** The rule over the boot
map in `g_boot` (count clamped to `CIUKI_E820_MAX`), -EACCES on refusal;
then `pmm_is_reserved` for every page the PMM manages (below
`PMM_MAX_PAGES` x 4 KiB; pages above it are never handed out):
`pmm_owned`; then `vmm_cache_alias_ok(base, bytes, PCD|PWT)`: a cacheable
kernel mapping of a stolen page is `cached_alias`. The CPU reaches the
frame buffer through the device's aperture BAR, as on Linux.

**Host evidence.** `tests/host/linuxdrm_kernel_test.c` (every rule and class
on IGP maps with the range listed reserved, left unlisted at the top,
partly reserved, under a RAM entry, over ACPI data/NVS, in a hole, above
768 MiB; each E820 type class; the kernel hook's PMM questions, the alias
call, `pmm_owned`, `cached_alias`, the count clamp and an empty map);
`tests/host/linuxdrm_test.c` (the layer forwards the range, records the
class or the reason, refuses a positive answer); `linuxdrm_kms_test.c` (a
platform without the member refuses with `no_platform_check`);
`radeon_kms_cp_test.c` `-tigp` (the radeon IGP loads and refusals over the
same rule).

**Review r2 (2026-12-20).**

- *Top of memory for every class* (finding 2). A genuine integrated frame
  buffer is carved from the end of RAM below 4 GiB, so the rule now
  requires it for a reserved range too: a RAM entry that starts at or above
  the range's end below 4 GiB refuses it (`below_memory_top`), and the walk
  from the top of RAM to the range (every page listed) applies to every
  class (`detached_from_memory`). An IOAPIC page, the BIOS ROM (a bogus
  `NB_TOM`) and a reserved island below more RAM are refused; reserved
  ranges that chain from the top of memory stay accepted.
- *The accepted range is reserved for the boot* (finding 1). The kernel
  answer also refuses a range that overlaps an assigned memory BAR of an
  inventoried normal-header function (`pci_bar`), then claims it in the
  resource registry (`registry_claim(RES_MMIO, base, end, "stolen-memory")`)
  and keeps the claim for the rest of the boot: the device decodes the range
  as its frame buffer whether a module is bound or not. The PC Card port's
  allocator (`pcp_space_busy`, the only system check under its iomem root)
  honours registry claims, and its window minimum `PCIBIOS_MIN_MEM` is the
  start of the largest E820 gap, which is exactly an unlisted stolen base.
  Linux protects the same range in its iomem tree
  ([e820.c v6.1](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/arch/x86/kernel/e820.c)
  `e820__setup_pci_gap`: "e820__reserve_resources_late() protects stolen RAM
  already", through the "RAM buffer" reservation; that buffer is empty when
  the top of RAM is already 64 MiB aligned, so CiukiOS claims the proved
  range itself). A reload of the same range reuses the claim; another range
  in the same boot is refused (`other_range_claimed`, -EBUSY); a live claim
  of another owner inside the range refuses it (`claimed`, -EBUSY; a CardBus
  window allocated before the load). A range ending at 4 GiB cannot be a
  registry range and is refused (`above_4gib`).
- *E820 type 8* (finding 6). ACPI 6.x Table 15.1 is read as leaving 8-11
  undefined (treated as AddressRangeReserved), and Linux v6.1
  `arch/x86/include/asm/e820/types.h` defines no type 8. The ACPI page could
  not be fetched to check the text (uefi.org answered HTTP 403). CiukiOS
  keeps refusing type 8 as its own choice on the safe side (a refusal falls
  back to the VESA frame buffer), not as ACPI's classification; 9-11 and
  13-0xEFFFFFFF stay accepted as reserved.
- Host evidence: `linuxdrm_kernel_test.c` (the three refusals, a straddling
  hole still `e820_hole`; the claim recorded once, reused by a reload,
  `other_range_claimed`, `claimed`, `pci_bar`, an unset BAR ignored), and
  the same test built for i686 with `drivers/pcmcia/kernel_platform.c`
  linked: before the claim the unlisted top-of-memory range is free for
  `pcp_space_busy`, after it the range is busy up to its end.

**fx-gpunv review r1 (2026-12-20): one kernel answer for nouveau too.** The
kernel answer moved unchanged from `kernel.c` to
`linuxdrm/stolen_kernel.c` as `display_stolen_memory(base, bytes, &reason)`
(`ciuki/display_driver.h`, `CKM_EXPORT`); `kernel.c` `ldk_stolen_memory`
is now a wrapper of it, so the 6.1 layer's platform member is unchanged.
NVIDIA.CKM's v3.3 owner (`nv2d/adapter.c` `uma_owned`: nForce, nForce2 and
the C51/C61/C67 IGPs of the 2D donor) used its own acceptance, which had no
registry claim and no PMM check; it now asks the same function, so every
family shares the E820 rule, the PMM and cache-alias checks, the `pci_bar`
refusal and the one boot claim (`other_range_claimed` across families). nv2d
keeps its size reading (host bridge or PFB) and derives only the base, the
end of the highest DRAM-backed entry below 4 GiB (`nv2d/engine.c`
`nv2d_uma_base`). Host evidence: `linuxdrm_kernel_test.c` (the PC Card
case: on a 512 MiB nForce2 map the allocator's minimum is the proved base,
the claimed range is busy for `pcp_space_busy` up to its end, a CardBus
claim inside it is refused) and `nv2d_adapter_test.c` (nouveau's bind
through the shared answer: one claim, a PC Card claim refused, every
refusal reason).

## fx-intelops native file transport continuation

`linuxdrm/native_ddx.c` is the shared platform adapter from the unified
`xddx/drm.c` personality to an existing Linux DRM provider. Its first
native file uses `linuxdrm_open_display`; additional primary files retain
upstream master/magic authentication. It transports the original ioctl,
event read and poll operations. CPU aliases returned directly by an ioctl
join the server's mapping ledger before dispatch can succeed or fail;
explicit offset mappings use `linuxdrm_map_mapped`, the same file/VMA
lifetime path. Checked unmap/close refusal retains the opaque identity
and backing. Neither file nor mapping identities alias recycled records.
No Linux source byte, public ABI or SDK record changes.

The persistent i915 owner supplies the same device and binding generation;
no second module or GTT publisher is created. Its console operation hooks
still exclude CPU access under a DRM master, and shutdown refuses retained
native files/maps. A refusal caused by another render file keeps the native
service configured for re-entry. A complete caller mapper is mandatory:
this continuation does not implement the missing kernel lazy-VM adapter.
The original Intel BO library and the unified core are composed on a host
VM model; operational UXA/DDX admission remains separate.

Primary references and exact pinned source lines, the model coverage and
remaining dependencies are in the latest continuation of
[intel-ddx-port.md](intel-ddx-port.md). Source decisions follow
[DRM master ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[GEM memory management](https://docs.kernel.org/6.1/gpu/drm-mm.html) and the
original libdrm 2.4.33 CPU-map/munmap caller. This is display-platform glue,
not another implementation of DRM authentication, GEM or Intel commands.

## fx-intelops shared DMI service continuation

`linuxdrm/dmi.c` compiles the pinned Linux 6.1.100 DMI firmware decoder and
matcher once. `linuxdrm_platform.dmi_read` copies checked system firmware
bytes; it is separate from GPU ROM/MMIO access and grants no display or
rendering authority. The kernel uses existing direct PTEs or a reserved
read-only firmware window and revokes temporary aliases before returning.
The original scanner handles BIOS SMBIOS2/3 and legacy DMI. Every system,
board, chassis, UUID and BIOS field, OEM matching and device/DIMM catalogue
is available to modules that include the shared DMI header.

Bind establishes a snapshot before module probe. Allocation failure refuses
probe; safe failure/removal releases the complete snapshot after callbacks
retire; quarantine retains it. Original quirk tables remain in their modules
and no module callback is stored by matching. Intel is the first consumer;
other family personalities are unchanged. No syscall or SDK record changes.
Pinned source/provenance, the decoder bounds corrections, the managed minor
OOM cleanup patch and host evidence are in the shared Linux PATCHES/UPSTREAM
records and [Intel DDX contract](intel-ddx-port.md). Operational Intel DRI1,
kernel BO VM, UXA/OpRegion and final DDX admission remain separate work.

## fx-intelops native kernel VM continuation

The shared native mapper now has real kernel CPU aliases in
`linuxdrm/native_vm_kernel.c`, outside the Linux library. The VMM reserves
empty supervisor ranges in its existing vmap arena, checks RAM direct-map
cache/permissions or aperture alias types at insertion, and synchronously
invalidates global translations on revocation. No physical page or GPU
object lifetime moves into this adapter. The RAM check follows the existing
vmap direct-map contract without scanning every kernel PTE for each RAM
fault; aperture views share ioremap's existing effective-type selection.

The explicit native execution scope holds the display service reservation.
Task/IRQ ownership and data-fault checks precede the module's actual VMA
fault. Success resumes that access; failure revokes the owner's CPU aliases
and redirects IRET to the existing DRM frame's quarantine/unwind. An inner
ioctl retains its own frame and bookkeeping. Unrelated kernel exceptions
and user/instruction faults have no new recovery authority. No panic path,
syscall or SDK record is introduced. The kernel trap hook runs before trap
accounting and checks IRQ nesting, including spurious PIC interrupts.

References: [GEM VMA lifetime and revocation](https://docs.kernel.org/6.1/gpu/drm-mm.html),
[kernel exception fixups](https://docs.kernel.org/6.1/x86/exception-tables.html),
the retained Linux 6.1.100 `gem/i915_gem_mman.c` and the existing VMM's
Intel-SDM-based INVLPG/cache rules. Whole-unit upstream sources and their
hashes are unchanged. The Intel continuation records host evidence and
the still-open full libdrm-intel/DRI1/UXA/OpRegion/admission composition.

## fx-intelops final round (2026-12-19): shared ACPI services and firmware memremap

The shared Linux DRM layer adds `linuxdrm/acpi.c`: `memremap`/`memunmap`
(Linux v6.1.100 `kernel/iomem.c` 71-160; write-back outside the owner's BARs
and aperture goes to the new optional platform callback `firmware_map`,
which the kernel platform limits to one E820 reserved/ACPI/NVS entry below
4 GiB, at most 1 MiB, never RAM, after `vmm_cache_alias_ok`), the ACPI
notifier chain (`drivers/acpi/event.c` 25-50 on `kernel/notifier.c` 22-94)
fed by the seam `linuxdrm_acpi_event` from the kernel's ACPI video worker
and delivered in the owner's context with no lock held (bounded queue of
16), and `drivers/acpi/video_detect.c` backlight-type autodetection over
the platform's `acpi_video` facts. Every display module may use them; the
first is i915's OpRegion (family contract `f7-family-intel-gen2-gen3.md`,
final-round section). Leftover mappings and notifiers are given back at the
unbind with a record. Host evidence: `tests/host/test_linuxdrm.py`
(`linuxdrm/acpi_test.c`), `tests/host/test_linuxdrm_kernel.py`.

## fx-intelops round 2 (2026-12-19): the shared backlight class and ACPI nodes

The layer's ACPI services now run over the kernel's ACPI device nodes
(platform `acpi_nodes`, `acpi_node`, `acpi_wmi`, `acpi_evaluate`,
`pci_function`; `src/kernel/include/ciuki/acpi_nodes.h`) and compile
`drivers/acpi/video_detect.c` whole; the platform bit for an ACPI backlight
output is gone. The layer adds the backlight class
(`linuxdrm/backlight.c`, `include/ciuki_linuxdrm_backlight.h`: Linux v6.1.100
`drivers/video/backlight/backlight.c` register, update, get and unregister,
the notifier chain), opt-in for every family: a module that includes the
header gets the layer's class under Linux's names. The bound module's oldest
device is the kernel's `CIUKI_BACKLIGHT_NATIVE` brightness method (optional
platform callbacks `backlight_publish`, `backlight_report`,
`backlight_withdraw`; seam `linuxdrm_backlight_request`, applied at the
owner's next deferred-work point). The radeon and nouveau ports link their
upstream backlight code to it after their merge. Records:
`third_party/linux-drm-6.1.100/PATCHES.md`, family contract
`f7-family-intel-gen2-gen3.md` (round 2 section).
