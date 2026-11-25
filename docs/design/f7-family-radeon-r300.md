# ATI Radeon R300/R350/RV350/RV380 and R420/R423/RV410: complete hardware 3D (fx-r300)

Status: contract, round 1 (2026-11-25). Directive [fx-r300](../directives/fx-r300.md), lane 9 of the
hardware matrix (`build/codex/cxhwmatrix-report.md`, row "Radeon R300/R4xx" and the "Exact graphics
upstream inputs" table). This document is written before the code, as the directive's contract-first rule
requires; later rounds amend it with new dated sections and never rewrite a decision.

AGENTS.md rule 3 (owner decision 2026-11-14) applies: the 3D driver is the complete upstream Mesa driver for
the chip, which for R300/R4xx lives only in Gallium (Mesa 7.11.2's classic `r300` DRI driver is the obsolete
predecessor and is not used), with its complete Linux DRM module; 2D stays with the X.Org/native owner;
CiukiOS writes only platform glue and lists every change to upstream code. The R100/R200 DRI1 port
(`src/kernel/drivers/video/radeon2d/mesa*`, Linux v4.4 `radeon_cp.c`) is **not** reused: it excludes R300+
by construction (`third_party/linux-dri1-drm/radeon/UPSTREAM.json` "excluded") and its verifier does not
know the R300 register file.

## 1. Upstream inputs (pins, hashes, location)

| Input | Exact source | SHA-256 | In the tree |
| --- | --- | --- | --- |
| Linux radeon KMS module | [linux-6.1.tar.xz](https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.1.tar.xz) + [patch-6.1.100.xz](https://cdn.kernel.org/pub/linux/kernel/v6.x/patch-6.1.100.xz) = stable v6.1.100 ([tree](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon?h=v6.1.100)) | archive `2ca1f17051a430f6fed1196e4952717507171acfd97d96577212502703b25deb`, patch `6b901fd4fb2d20d305f982bc6feb5f1f92c6161752c15bb808c4ef080b173a95` (both as listed in kernel.org `sha256sums.asc`, which lists the full `linux-6.1.100.tar.xz` as `b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9`) | `third_party/linux-radeon-6.1.100/` (100 files, per-file `SHA256SUMS`, `UPSTREAM.json`) |
| CP microcode | linux-firmware `radeon/R300_cp.bin`, `radeon/R420_cp.bin` at commit `2b2c1f39d7ae274bfe56d829e62d3993249e3a82` ([tree](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/radeon)) | `c3e2184f…0d524fe5`, `76ca2621…7b54ca14` (full values in `SHA256SUMS`) | `third_party/linux-firmware/radeon/` beside R100/R200; WHENCE section MIT, AMD 2007–2009 |
| Gallium r300 + radeon winsys (MG21) | [mesa-21.3.9.tar.xz](https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz) | `91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c` | `third_party/mesa-21.3.9-r300/` (125 files: `src/gallium/drivers/r300/**` with compiler and its tests, `src/gallium/winsys/radeon/drm/**`, `src/gallium/drivers/radeon/radeon_winsys.h`, `include/pci_ids/{r300,r600,radeonsi}_pci_ids.h`, `docs/license.rst`) |
| libdrm_radeon surface allocator | [libdrm-2.4.110.tar.xz](https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz) | `eecee4c4b47ed6d6ce1a9be3d6d92102548ea35e442282216d47d05293cf9737` | `third_party/libdrm-2.4.110-radeon/` (`radeon/radeon_surface.[ch]`, `include/drm/radeon_drm.h`, `libdrm_macros.h`) |
| 2D | X.Org [xf86-video-ati 6.14.6](https://www.x.org/releases/individual/driver/xf86-video-ati-6.14.6.tar.bz2) | `aa5286b3…df86bec36` | lane fx-ddx-radeon; the native owner `radeon2d` stays authoritative until then |
| Hardware documentation | AMD [R5xx Acceleration v1.5](https://xorg.freedesktop.org/docs/AMD/old/R5xx_Acceleration_v1.5.pdf) (CP chapter 5, applicable to R3xx/R4xx per its section 1.4) and [R3xx 3D Register Reference](https://xorg.freedesktop.org/docs/AMD/old/R3xx_3D_Registers.pdf) | `39a442f8…700b89`, `f85be577…72c7cb5` | read-only references; not vendored |

The Linux tree was reconstructed from the two kernel.org archives (the stable patch filtered to the DRM and AGP
paths, applied with `patch -p1`, no reject) and three files (`r100.c`, `radeon_cs.c`, `radeon.h`) were compared
byte-exact with `git.kernel.org/.../stable/linux.git/plain/<path>?h=v6.1.100`. The import selection rule, the
excluded units and the `mkregtable` build step are recorded in `third_party/linux-radeon-6.1.100/UPSTREAM.json`.
Every change to an upstream byte is listed in that directory's `PATCHES.md` (round 1: none).

Mesa's Gallium core (state tracker, auxiliary, util, tgsi, draw, cso, pipe-loader target helpers) is **not** in
this lane: fx-gpuplat imports it once for every Gallium family (`docs/design/gpu-platform-complete.md`, when
published). This lane adds only the R300 pipe driver and its winsys on top of it.

## 2. Frozen device list

The admitted devices are exactly the entries of Linux v6.1.100 `include/drm/drm_pciids.h` `radeon_PCI_IDS`
whose family is `CHIP_R300`, `CHIP_R350`, `CHIP_RV350`, `CHIP_RV380`, `CHIP_R420`, `CHIP_R423` or `CHIP_RV410`
(93 entries). These are the families `radeon_asic_init` binds to `r300_asic`, `r300_asic_pcie` and `r420_asic`
(`radeon_asic.c` 2346–2365) and for which `r100_cp_init_microcode` loads `R300_cp.bin` (R300/R350/RV350/RV380)
or `R420_cp.bin` (R420/R423/RV410) (`r100.c` 1030–1042). The table itself is the single source of truth: the
owner reads the family and flags (`RADEON_IS_MOBILITY`, `RADEON_NEW_MEMMAP`) from the upstream header, as the
R100/R200 port does with its v4.4 copy.

| Linux family | Entries | Bus | GART used by upstream defaults | Microcode |
| --- | --- | --- | --- | --- |
| R300 (9500/9700, FireGL X1/Z1) | 8 | AGP | PCI GART (`r100_pci_gart_*`): `radeon.agpmode=-1` is the 6.1 default and `radeon_device_init` calls `radeon_agp_disable` (`radeon_device.c` 1342–1344, `radeon_asic.c` 155–177) | R300 |
| R350 (9800, FireGL X2) | 8 | AGP | PCI GART | R300 |
| RV350 (9550/9600/9600XT, Mobility 9600/9700) | 13 | AGP | PCI GART | R300 |
| RV380 (X300/X550/X600, Mobility X300/X600) | 15 | PCIe | PCIE GART (`rv370_pcie_gart_*`, table in VRAM) | R300 |
| R420 (X800 AGP) | 15 | AGP | PCI GART | R420 |
| R423 (X800/X850 PCIe) | 22 | PCIe | PCIE GART | R420 |
| RV410 (X700, Mobility X700) | 12 | PCIe | PCIE GART | R420 |

Out of scope, reported truthfully as "no hardware 3D in this lane": the IGPs RS400/RS480/RS600/RS690/RS740
(`rs400_asic`/`rs600_asic`/`rs690_asic`: their own GART and memory controller), every R500 (`CHIP_RV515` and
later, `rv515_asic`/`r520_asic`), and secondary PCI functions (they are not display controllers). The R300/R4xx
families above are the ones the directive names ("R300..R420/R423"); RV410 rides the same `r420_asic` path and
microcode. **Decision needed (D1):** the matrix asks for a date cut-off; the late-2004/early-2005 refreshes in the
Linux R420/R423 groups (X800 XL/X850, IDs `554d`–`5550`, `5d4c`–`5d52`) are included here because Linux treats
them identically, unless the lead removes them.

**Display owner gap.** The native 2D owner `radeon2d` (`src/kernel/drivers/video/radeon2d/driver.c`
`RADEON_CHIPS`, from Linux v6.12 `radeonfb_pci_table`) matches 55 of these 93 IDs, with no group mismatch. The
other 38 (`3151 3152 3155 4155 4a4f 4a54 4b48–4b4c 5462 554c–5550 564a 564b 564f 5652 5653 5657 5d48–5d4a
5d4c–5d50 5d52 5e48 5e4a–5e4d 5e4f`) have no native display owner, so no handover is possible and they stay on
VBE plus the software renderer until `radeon2d` (or the fx-ddx-radeon owner) admits them (**decision D2**).

## 3. Architecture

```
application (OpenGL 1.x/2.x through WGL/opengl32, Win32 or native)
  -> Mesa 21.3.9 Gallium core (fx-gpuplat: st/mesa, cso, util, tgsi, draw)
  -> r300 pipe driver (drivers/r300, its shader compiler)
  -> radeon DRM winsys (winsys/radeon/drm) + libdrm_radeon radeon_surface
  -> CiukiOS libdrm personality (fx-gpuplat: drmIoctl/drmCommandWriteRead/drmGetVersion on a private fd)
  == /dev/dri/card0, CIUKI_SYS_DEVCTL W32_RENDER3D, CIUKI_R3D_DRM CONTROL_REF (copied, one drm_ioctl copy-in/out)
  -> Linux v6.1.100 drm_ioctl semantics -> radeon_ioctls_kms (radeon_drv.c 548–592), unchanged handlers
  -> radeon KMS core: GEM/TTM objects, CS parser + r300_cs_parse checker, IB pool, fences, CP ring
  -> R300/R4xx command processor (microcode from R300_cp.bin / R420_cp.bin), PCI or PCIE GART, VRAM
```

The kernel module runs on the device the native owner already holds: no second PCI claim, no second register
mapping, one display owner (section 6). User space never receives a physical address, an MMIO mapping or a
register write path; everything reaching the engine passes the upstream CS checker.

### 3.1 Kernel units (compiled unchanged)

Round 1 compiles these upstream units unchanged with the kernel's CFLAGS against the family's Linux service
headers (`src/kernel/drivers/video/radeon_kms/include/`, family-local until fx-gpuplat publishes the shared
ones): `r100.c`, `r200.c`, `r300.c`, `r420.c`, `radeon_asic.c`, `radeon_device.c`, `radeon_gart.c`,
`radeon_irq_kms.c`, `radeon_ring.c`, `radeon_ib.c`, `radeon_fence.c`, `radeon_sa.c`, `radeon_semaphore.c`,
`radeon_sync.c`, `radeon_cs.c`, plus the generated `r100_reg_safe.h`, `rn50_reg_safe.h`, `r200_reg_safe.h`,
`r300_reg_safe.h`, `r420_reg_safe.h` (upstream `mkregtable.c` run on `reg_srcs/<family>` at build time, exactly
the Makefile rule). Build flags: Linux's warning set (suppressions only) and Linux's own
`-fno-delete-null-pointer-checks` (`radeon_cs.c` 551–552 forms `&fpriv->vm` from the NULL `driver_priv` of a
pre-Cayman file before it tests `RADEON_CS_USE_VM`). Later rounds add, in this order, the memory manager units
over fx-gpuplat's TTM/GEM (`radeon_object.c`, `radeon_ttm.c`, `radeon_gem.c`, `radeon_prime.c`), the KMS core
(`radeon_kms.c`, `radeon_drv.c` on fx-gpuplat's DRM dispatcher; `params.c` then goes away), the BIOS units
(`radeon_bios.c`, `radeon_combios.c`, `radeon_atombios.c`, `atom.c`, `radeon_clocks.c`) and `radeon_pm.c`/
`radeon_agp.c` as decisions D4–D6 allow, and the display units only if the lead hands mode setting to this
module (decision D4).

**Symbol classes.** Every undefined symbol of the compiled units belongs to one class, and an unclassified one
fails the build (`build.py classify`): *excluded* (481 at round 1: the R500/R600+/IGP/UVD/VCE/VM/DPM functions
`radeon_asic.c`'s tables name; bound to `ciuki_radeon_kms_excluded`), *not admitted* (46: the BIOS, display,
PM, AGP, GEM front-end and self-test units of later rounds; bound to `ciuki_radeon_kms_not_admitted`),
*shared* (33: fx-gpuplat's TTM/GEM/dma-fence/dma-resv and `radeon_object.c`/`radeon_ttm.c`'s API over them),
*libc* (5). Both traps record a fault (the owner quarantines `radeon2d`) and return `-ENODEV`.

### 3.2 What replaces Linux registration (glue) versus excluded feature paths

| Linux mechanism | CiukiOS replacement (glue only) |
| --- | --- |
| `pci_driver` probe, `drm_dev_register`, minor/fd | the render3d backend nominated by `radeon2d` (one owner), the shared DRM dispatcher's client (`src/kernel/drivers/video/drm/`), `/dev/dri/card0` |
| `ioremap(BAR2)`, `RREG32/WREG32` | `ioremap` of BAR2 returns `radeon2d`'s own mapping and every access inside it goes through `radeon2d`'s accessors (`owner.h` `read/write`, validity-checked); never a second claim. Other `readl/writel` addresses are kernel mappings Linux made itself (kmapped VRAM such as the PCIE GART table) and are accessed directly |
| `request_firmware("radeon/R300_cp.bin")` | the FIRMWARE folder (ID 62, `C:/System/firmware`): the owner reads `R300_cp.bin`/`R420_cp.bin` at prepare time and serves whichever name upstream requests; size checks stay upstream's |
| `dma_alloc_coherent`, `alloc_page` (GART table, dummy page) | pinned, contiguous, below-1-GiB pages (`mm_pin`), as the R100/R200 and r128 ports |
| `request_irq` | the handler is recorded and called from the owner's poll (`radeon_kms_poll`) and from every wait tick, as if its line fired: `radeon_irq_kms_init` (which `r300_startup` requires) succeeds without a PCI interrupt line; the real line is decision D5 |
| `wait_event_*` on `fence_queue` | the platform's wait re-evaluates the upstream condition each scheduler tick until the upstream timeout (Linux allows spurious re-evaluation); each tick runs the polled handler and due work |
| `schedule_delayed_work` (fence lockup checks, hot-plug) | 16 work slots run by the owner's poll, never concurrently with another module call |
| `drm_global_mutex`, `rdev->exclusive_lock` | the render3d service reservation and the fx-q3exit lifetime exclusion; the upstream rw-semaphore is kept inside the module |
| TTM/GEM/dma-resv/dma-fence | fx-gpuplat's shared services (`docs/design/gpu-platform-complete.md`); not forked here |

Excluded feature paths, each a refusal with a record, never a silent stub: KMS mode setting, connectors,
encoders, I²C/DDC, backlight, hot-plug, page flip, vblank counters (one display owner: `radeon2d`/VBE now, the
whole ATI DDX later); power management (`radeon_pm.c` clock changes) and hwmon; debugfs, tracepoints,
`radeon_test`/`radeon_benchmark` module options; `vga_switcheroo`, ACPI/ATPX; userptr (`GEM_USERPTR`, needs an
MMU notifier); `GEM_VA` (Cayman+ only upstream). `radeon_asic.c`'s tables for excluded families point at one
excluded-family function at link time; `radeon_asic_init` is reached only for an admitted family, so that
function is unreachable and records `[3d] radeon-kms excluded asic` if it ever runs.

### 3.3 Ioctl surface

The handlers are the upstream ones (`radeon_drv.c` 576–592). The winsys (`radeon_drm_winsys.c`, `_bo.c`,
`_cs.c`) uses: `DRM_IOCTL_VERSION` (requires major 2, minor >= 12; 6.1 reports 2.50), `RADEON_INFO`
(DEVICE_ID, NUM_GB_PIPES, NUM_Z_PIPES, ACCEL_WORKING2, WANT_HYPERZ, WANT_CMASK, MAX_SCLK, GPU_RESET_COUNTER,
TIMESTAMP, VRAM_USAGE/GTT_USAGE, ...), `GEM_INFO`, `GEM_CREATE`, `GEM_MMAP`, `GEM_SET_DOMAIN`, `GEM_WAIT_IDLE`,
`GEM_BUSY`, `GEM_SET_TILING`/`GET_TILING`, `GEM_OP`, `CS`, and the generic `GEM_CLOSE`, `GEM_FLINK`/`GEM_OPEN`
and PRIME handle calls. The legacy DRI1 numbers already answer `drm_invalid_op` upstream. Hyper-Z
(`RADEON_INFO_WANT_HYPERZ`) is one process at a time upstream (`radeon_kms.c` `rdev->hyperz_filp`); kept.

### 3.4 Memory and CPU mappings

Upstream domains are kept: VRAM (`TTM_PL_VRAM`) and GTT (`TTM_PL_TT`) through the PCI GART (AGP and PCI
boards, table in pinned system RAM, `r100_pci_gart_init`) or the PCIE GART (`rv370_pcie_gart_init`, table in
VRAM). `radeon_gart_size` keeps its upstream default (512 MiB of GPU address space; the PCI GART table is
512 KiB of contiguous RAM, pages are populated only on bind) unless the lead sets the module parameter for small
machines (decision D6).

The display owner's VRAM (scanout at offset 0, `radeon2d`'s off-screen cache rows and its cursor page) is held
out of the TTM VRAM manager by kernel buffer objects pinned at those offsets before the first client, the same
mechanism upstream uses for `stolen_vga_memory` (`radeon_ttm.c` 712–727). The manager never hands those pages
to a client.

`GEM_MMAP` returns a fake offset; Linux then maps GTT pages, or VRAM through the BAR aperture, into the caller.
CiukiOS clients never receive MMIO mappings (`docs/design/mesa-drm-port.md`), so the CPU mapping policy is
fx-gpuplat's to define once for every family. R300's requirement: the winsys maps buffers persistently
(`radeon_bo_do_map` keeps `bo->u.real.ptr`) and relies on `GEM_WAIT_IDLE`/`GEM_BUSY` for coherence. Proposed
(decision D3, for fx-gpuplat): GTT buffers are mapped from their system pages (upstream semantics); a mapped
VRAM buffer is migrated to GTT at fault time instead of mapping the aperture (the GTT placement that
`radeon_bo_fault_reserve_notify` already falls back to when CPU-visible VRAM cannot take the buffer; making it
the only answer is a CiukiOS policy, not upstream behaviour, and is listed as such).

### 3.5 Command submission and the checker

`radeon_cs_ioctl` copies the chunks once (the transport's `drm_user_copy` stands for `copy_from_user`), looks up
relocations, validates placements, and runs `r300_cs_parse` (`r300.c`): every type-0 register write is checked
against `r300_reg_safe_bm`/`r420_reg_safe_bm` (generated from `reg_srcs/r300`, `reg_srcs/r420`), every buffer
address comes from a relocation, `r100_cs_track_check` bounds colour/depth/texture/vertex footprints against the
relocated objects, and type-3 packets are limited to the upstream list. Only a fully checked IB is scheduled
(`radeon_ib_schedule`: `PACKET0(RADEON_CP_IB_BASE, 1)` with the IB's GPU address and length, then the fence).
Ciuki adds no rule of its own to the checker and removes none.

## 4. Command processor bring-up (upstream sequence)

`r300_startup`/`r420_startup` are run as upstream, inside one owner section: `r100_set_common_regs`,
`r300_mc_program`, clock startup, `r300_gpu_init` (pipes), GART enable (PCIE or PCI), `r100_enable_bm` (R300/
R350/RV350), `radeon_wb_init`, `radeon_fence_driver_start_ring`, `r100_cp_init(rdev, 1 MiB)`:
`r100_cp_init_microcode` (the file name per family above), `r100_cp_load_microcode` (`CP_ME_RAM_ADDR` = 0, then
one `CP_ME_RAM_DATAH`/`CP_ME_RAM_DATAL` pair per 40-bit word, auto-increment: AMD R5xx Acceleration 5.12),
`radeon_ring_init`, `CP_RB_CNTL`/`CP_RB_BASE`/`CP_RB_RPTR_ADDR`/`SCRATCH_ADDR`/`SCRATCH_UMSK` (5.9),
`CP_CSQ_MODE`/`CP_CSQ_CNTL` (5.8 step 7), `r300_ring_start`, `r100_ring_test` (a scratch register written through
a type-0 packet), then `radeon_ib_pool_init` and `r100_ib_test` (the same check through an indirect buffer, 5.10).
A failure leaves the CP disabled (`r100_cp_disable`) and the device back with `radeon2d`.

## 5. Bounded failure and fallback

- No new panic path: upstream `BUG_ON`/`WARN_ON` in the compiled units map to a record and a quarantine of the
  3D service (the service header's `BUG_ON` never halts the kernel).
- A firmware load failure, a ring test failure or an IB test failure leaves acceleration off as upstream does
  (`accel_working = false`; `radeon_cs_ioctl` then answers `-EBUSY`; host-tested); the owner withdraws the 3D
  service for the boot, the display stays with `radeon2d`, then VBE, and GL falls back to the software renderer.
- GPU reset: a lockup seen by the fence code (`radeon_fence_check_lockup` sets `needs_reset`) makes
  `radeon_cs_ioctl` call `radeon_gpu_reset` (`radeon_cs_handle_lockup`), which runs `r300_asic_reset` and the
  ASIC resume (`r300_resume` -> `r300_startup`). That is upstream behaviour (AGENTS.md rule 2) and round 1 does
  not intercept it; whether it is admitted on a live desktop, with a failed reset ending in quarantine, or the
  owner quarantines at the first lockup instead, is **decision D7** (it needs board evidence either way).
- Every client buffer and the ring are released only after an idle proof (fence or `r100_gui_wait_for_idle`), as
  the existing owners do; a failed proof retains the memory.

## 6. Owner handover with radeon2d

`radeon2d` stays the PCI, register, framebuffer and cursor owner. The R300/R4xx KMS owner
(`src/kernel/drivers/video/radeon_kms/owner.c`) is a guest of that owner, as the R100/R200 Mesa owner is of
`radeon3d_owner.c`:

1. **Identity.** `radeon_kms_identify` (the upstream table, filtered to the frozen families) admits only the
   devices of section 2; R100/R200 IDs return `-EOPNOTSUPP` and stay with the DRI1 port; IGP/R500 IDs too.
2. **Prepare** (`radeon_kms_owner_prepare`). The BIOS memory layout must already place VRAM at BAR0
   (`MC_FB_LOCATION` start = aperture base): `r300_mc_init` places VRAM there (`radeon_vram_location` with
   `base = mc.aper_base`) and `r300_mc_program` rewrites `MC_FB_LOCATION` inside `r100_mc_stop/resume`, so only
   then does the live VBE scanout stay where it is (decision D8; otherwise the 3D service is not offered, as the
   R100/R200 platform refuses a moved `MC_FB_LOCATION`). The FIRMWARE folder's `R300_cp.bin`/`R420_cp.bin` are
   read; a file that is empty, larger than the ME RAM or not a multiple of 8 bytes is not offered.
3. **Enter.** One presenter 3D section (`fbdev_render3d_enter`, as mesalock) with the 2D engine's idle proof;
   the 2D context registers are saved (the R300 subset of `saved_2d` plus `RB2D_DSTCACHE_MODE` and the R300
   cache bits `radeon2d` programs). The CP starts (section 4); upstream `r100_cp_init` enables bus mastering
   (`pci_set_master`), and the owner's leave disables it again (`radeon2d` is admitted with it off).
4. **Submit.** In round 1/2 every CS is synchronous for the desktop: the section ends only after the IB's fence
   signalled, then the 2D registers are restored and the 2D engine re-proved idle, exactly as the R100/R200 owner
   restores around every CP use. (A parked, asynchronous claim with CPU desktop frames, the Savage model of
   fx-anim3d/fx-gldemo2, is a later round.)
5. **Leave/stop.** `radeon2d`'s `runtime_stop` calls `radeon_kms_owner_stop()` (weak) before it releases its
   claims: refused (`-EBUSY`) while a client is open or the CP is running; otherwise the owner drops its references
   to the lent mapping. Closing the last client stops the CP (`r100_cp_disable`, upstream), waits for idle,
   disables bus mastering, restores the 2D context and returns the engine.
6. **Lost.** Any MMIO access while the lent mapping is no longer valid (generation changed, engine quarantined)
   marks the session lost; the owner quarantines `radeon2d`'s engine (`radeon_engine_quarantine`) as the R100/R200
   platform does, so the next mode change falls back to VBE.

## 7. Evidence plan

| Piece | Evidence | Who |
| --- | --- | --- |
| Source pins, hashes, mkregtable output | host (`tests/host/test_radeon_kms.py`) | implementer |
| CP microcode load, ring start, ring test, IB test, fences, `r300_cs_parse` accept/reject | host: the unchanged upstream units against a register/CP model built from AMD R5xx Acceleration chapter 5 | implementer |
| Kernel compile of the upstream units with kernel CFLAGS, symbol boundary | host compile | implementer |
| Handover protocol (identity, firmware, stop refusal, lost) | host (owner logic against a fake `radeon2d`) | implementer |
| Real CP execution, GART, fences, lockup handling | **real board only**: QEMU's `ati-vga` models R100/RV100 2D (`ati.c` disclaims 3D), it has no R300 CP | lead, boards: one AGP R300/R350/RV350, one AGP R420, one PCIe RV380/R423/RV410 |
| Full GL (Mesa r300 through WGL) | host replay through the real driver and checker (after fx-gpuplat), then boards | lead |
| OEM/mobility variants | tester logs (PCI ID, family, firmware hash, ring/IB test result, CS reject counters) | lead |

## 8. Rounds

1. This contract; source import with hashes; the upstream CP/ring/IB/fence/CS units compiled unchanged against
   the family Linux service headers; host tests of microcode load, ring/IB submission, fences and the checker
   against a CP model; the `radeon2d` handover logic and its host test. No kernel link and no admission (the TTM/
   GEM services are fx-gpuplat's).
2. Memory manager units over fx-gpuplat's TTM/GEM; the device core (`radeon_device.c`/`radeon_kms.c`) with the
   excluded paths; `CS` end to end on the host; the image installs `R300_cp.bin`/`R420_cp.bin`.
3. Gallium r300 + winsys + libdrm_radeon surface through fx-gpuplat's core and WGL; host GL replay through the
   checker.
4. Admission behind `radeon2d` (one display owner), board evidence, then the asynchronous claim.

## 9. Decisions requested from the lead

- D1 date cut-off for X800 XL/X850 refreshes in the Linux R420/R423 groups (section 2).
- D2 the 38 frozen IDs without a native display owner (section 2).
- D3 CPU mapping of buffer objects (section 3.4), shared with every fx-gpuplat consumer.
- D4 whether the radeon KMS display paths ever replace `radeon2d`/the ATI DDX for mode setting.
- D5 the PCI interrupt line for fences (polled wait in round 1).
- D6 `radeon_gart_size` on small-memory machines (upstream default 512).
- D7 GPU reset on lockup versus quarantine.
- D8 whether a BIOS layout with VRAM not at BAR0 is refused (round 1) or `r300_mc_program`'s relocation of the
  live scanout is admitted with `radeon2d` reprogramming its base afterwards.
