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
| Gallium r300 + radeon winsys (MG21) | [mesa-21.3.9.tar.xz](https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz) | `91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c` | round 1: `third_party/mesa-21.3.9-r300/` (125 files); **since round 2 (2026-11-25, section 10.2) the shared `third_party/mesa-21.3.9`** (fx-gpuplat's tree, `UPSTREAM.json`), the second copy removed |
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

## 10. Round 2 (2026-11-25)

Directive amendment "Round 2" of [fx-r300](../directives/fx-r300.md) (lead, 02:34). This section records
what round 2 decided and built; sections 1–9 stay the round-1 record (section 1's Mesa row and section 3.4's
display reservation are superseded where 10.2 and 10.6 say so).

### 10.1 Decisions applied

| Decision (lead, round 2) | How round 2 applies it |
| --- | --- |
| D1 include the late-2004/2005 X800 XL/X850 refreshes | the frozen list stays the 93 Linux entries (section 2); the Gallium lane admits the same 93 IDs (10.2) |
| D2 the 38 IDs without a `radeon2d` owner stay VBE-only until the ATI 6.14.6 DDX owns 2D | `radeon2d` untouched; nothing in this lane extends it |
| D3 GTT pages mapped, a mapped VRAM buffer migrates to GTT at fault time, no aperture mapping for clients | `radeon_kms_map` (10.5) |
| D4 the ATI DDX keeps modes; admit the BIOS-table units `r300_init` needs, not the KMS display path | `radeon_bios.c`, `radeon_combios.c`, `radeon_atombios.c`, `atom.c`, `radeon_clocks.c` compiled unchanged and reached through upstream `radeon_device_init`; `radeon_modeset_init` is never called; connector/encoder/I2C/backlight functions those units name are bound to the not-admitted trap (10.4) |
| D5 the real PCI interrupt line through the shared IRQ service, polled delivery as fallback | `request_irq` uses the platform's `irq_claim` (10.7) |
| D6 GART 64 MiB by default, configurable | `radeon_kms_params.gartsize_mib` = 64 sets `radeon.gartsize` before upstream `radeon_check_arguments` (10.8) |
| D7 GPU reset on lockup as upstream under the quarantine policy | upstream `radeon_gpu_reset` runs; `radeon_kms_ioctl` counts resets and quarantines on failure or past a limit (10.9) |
| D8 (round 1) VRAM not at BAR0 | unchanged: refused by the owner's prepare (section 6 step 2) |

### 10.2 Gallium r300 and radeon winsys from the shared tree

The r300 pipe driver, its shader compiler, the radeon DRM winsys and upstream's `libgalliumvl_stub` are built
from fx-gpuplat's `third_party/mesa-21.3.9` by the shared recipe `sdk/gallium/build.py` (libraries `libr300`,
`libradeonwinsys`, `libgalliumvl_stub`: 62 units), with libdrm 2.4.110's `radeon_surface.c` unchanged. They
were derived from Mesa's own meson build with `-Dgallium-drivers=swrast,r300`; re-deriving the 14 core
libraries from that build gives the committed core entries unchanged (host profile, units, 49 generators,
vendor list), and `derive_manifest.py` now refuses a manifest whose core differs. The 122 files round 1 pinned
that a build or test reads are in the shared tree with the same SHA-256 (checked by
`tests/host/test_radeon_kms.py` against round 1's `SHA256SUMS` at HEAD); `third_party/mesa-21.3.9-r300/` is
removed. Glue: `sdk/gallium/r300.c` (`cg_r300_family`, CG_FAMILY_R300 = 11; screen from the unchanged
`radeon_drm_winsys_create(fd, config, r300_screen_create)`), `sdk/gallium/drm_thin.[ch]` (thin libdrm
personality until fx-gpuplat's, gpu-platform-complete.md 7.4). Details, Mesa defects found and decisions:
`build/codex/r300-gallium-notes.md`, gpu-platform-complete.md section 12 (section 11 until the round-3 merge with gpuplat round 2).

### 10.3 Kernel units and the thin service adapters

Compiled unchanged in addition to round 1's 15: `radeon_object.c`, `radeon_ttm.c`, `radeon_gem.c`,
`radeon_prime.c`, `radeon_kms.c`, `radeon_bios.c`, `radeon_combios.c`, `radeon_atombios.c`, `atom.c`,
`radeon_clocks.c`, `radeon_agp.c` (CONFIG_AGP not set: empty upstream bodies), and `radeon_drv.c` included by
`device.c` for its static `radeon_ioctls_kms[]` and `kms_driver` (its `module_param` variables replace round
1's `params.c`). Every undefined symbol is classified: 486 excluded-family, 45 not admitted, 8 libc, 0 shared.

fx-gpuplat has not published TTM/GEM/dma-fence services yet, so round 2 implements thin adapters with the
upstream semantics of each function, family-local, to be replaced by the shared compiled upstream services:

| Adapter | Upstream it stands for | Deliberate differences |
| --- | --- | --- |
| `radeon_kms/fence.c` | `drivers/dma-buf/dma-fence.c`, `dma-resv.c` | no RCU (one kernel thread in the module at a time); `dma_resv_get_singleton` answers only for at most one unsignalled fence |
| `radeon_kms/ttm.c` | `drivers/gpu/drm/ttm/` (`ttm_bo.c`, `ttm_bo_util.c`, `ttm_tt.c`, `ttm_resource.c`, `ttm_range_manager.c`, `ttm_sys_manager.c`, `ttm_device.c`, `ttm_pool.c`, `ttm_execbuf_util.c`) | sorted node list instead of `drm_mm` (first fit; last fit for TOPDOWN); the VRAM manager allocates only inside the owner's 3D heap (10.6); a `ttm_tt` is one pinned contiguous DMA block within a page budget (kmap without vmap, no swap); ghost-object pipelining replaced by a bounded wait; eviction skips busy reserved objects (upstream `-EBUSY` answer); the Linux VM fault entry points (`ttm_bo_vm_*`, `drm_gem_ttm_mmap`) refuse (D3 replaces them) |
| `radeon_kms/gem.c` | `drm_gem.c`, `drm_vma_manager.c`, `drm_prime.c` | handle array per client (lowest free id from 1, at most 65536), offset list instead of `drm_mm`, no global names, PRIME refused, the D3 mapping table |
| `radeon_kms/device.c` | `drm_ioctl.c` `drm_ioctl`/`drm_ioctl_permit`/`drm_version`/`drm_getcap`/`drm_gem_close_ioctl`, `drm_file.c` close order, `radeon_driver_load_kms` | core ioctl subset (10.4); clients are authenticated primary clients, the lease holder master, nobody root |

Header changes in `include/`: TTM, GEM, dma-resv, drm_file/drm_device/drm_driver, ioctl and fs declarations
widened to the 6.1 members these units use; `wake_up*` now run the queue entries (`__wake_up_common`; round 1
only counted, which would leave fences enabled for signalling on the queue); `schedule_timeout` waits one tick
and returns the jiffies left (round 1 slept the whole timeout, which `radeon_fence_default_wait` cannot use).

### 10.4 Device load, clients and dispatch

`radeon_kms_load(identity, params)` repeats `radeon_driver_load_kms` without the display path: identity from
the frozen table, bus flag from the capability list (upstream lines), module parameters, then upstream
`radeon_device_init` (which reaches `r300_init`/`r420_init`: `radeon_get_bios` through `pci_map_rom` = the
platform's ROM image, `radeon_combios_init` or `radeon_atombios_init` with `atom_parse`, `radeon_get_clock_info`,
`radeon_bo_init`/TTM, GART, CP, IB tests). PM (`radeon_pm_init`) is not admitted: the neutral answer leaves the
clocks as the BIOS posted them. A failed init runs `radeon_device_fini` as `radeon_driver_unload_kms` does
and releases everything; an init without acceleration loads with `accel_working` 0 (CS answers `-EBUSY`) and
the owner withdraws 3D. `radeon_kms_unload` is refused while a client is open.

Clients: `radeon_kms_open` gives one `drm_file` (upstream `radeon_driver_open_kms`), `radeon_kms_close` drops
mappings, releases handles (`drm_gem_release`) then runs `radeon_driver_postclose_kms`.
`radeon_kms_ioctl(file, cmd, arg)` calls upstream `radeon_drm_ioctl` → `drm_ioctl` with Linux 6.1 size
handling. Core subset: VERSION, GEM_CLOSE, GET_CAP (TIMESTAMP_MONOTONIC 1, PRIME 0, DUMB_BUFFER 0),
SET_CLIENT_CAP/GEM_FLINK/GEM_OPEN/PRIME_* `-EOPNOTSUPP`; other core numbers `-EINVAL`. Refused before
upstream: `RADEON_GEM_USERPTR` (`-EOPNOTSUPP`: no MMU notifier; upstream would create an object whose
populate path needs one). Mesa's winsys probes USERPTR once and treats any answer but `-EACCES` as "no
userptr", which r300 never uses.

### 10.5 BIOS scratch registers (finding)

The admitted BIOS-table init writes the BIOS scratch registers: `radeon_combios_initialize_bios_scratch_regs`
sets "driver loaded" (`RADEON_DRV_LOADED`, BIOS_7) and tells the VGA BIOS not to handle display switching and
that the accelerator owns mode changes (`RADEON_DISPLAY_SWITCHING_DIS | RADEON_ACC_MODE_CHANGE`, BIOS_6);
`radeon_atom_initialize_bios_scratch_regs` does the equivalent on ATOM boards. With decision D4 the VGA BIOS
(VBE, DOS) keeps setting modes, so these bits change what later INT 10h mode sets do. Round 2's glue saves
`RADEON_BIOS_0..7_SCRATCH` before `radeon_device_init` and restores them at unload (host-tested). Whether the
owner must also restore them around every VBE/DOS session while the module stays loaded needs board
evidence (decision D9, section 10.11). Note also that upstream `r300_resume` (GPU reset, 10.9) re-posts the
card with `radeon_combios_asic_init` (`r420_resume`: `atom_asic_init` on ATOM boards).

### 10.6 Display VRAM

Superseding section 3.4's pinned reservation objects: the TTM VRAM manager allocates only inside the owner's
3D heap `[vram_heap_first, vram_heap_end)` (gpu-platform-complete.md 4.4), so the scanout, the 2D cache rows and
the cursor page are never handed out. Upstream's own kernel VRAM objects (`stolen_vga_memory`, 256 KiB, and
the PCIE GART table) are allocated inside the heap too (host-tested); `stolen_vga_memory` then protects
nothing and only costs 256 KiB of the heap.

### 10.7 Interrupt line (D5)

`request_irq` asks the platform's `irq_claim(line, handler, arg)`; the handler returns 1 when the device raised
the interrupt. Contract for the shared IRQ service (gpu-platform-complete.md 4.7): delivery is threaded and
serialized with every other entry into the module (the service masks the level-triggered INTx line until the
handler acked the device, like Linux `IRQF_ONESHOT` threaded handlers), because the module's locks are not
interrupt-safe. Without a claim service, or when the claim fails, the handler runs from the owner's poll and
every wait tick, as in round 1. MSI is not used (`pci_enable_msi` refuses; upstream falls back to INTx).

### 10.8 GART size (D6)

`radeon.gartsize` is 64 MiB unless the owner passes another value; upstream `radeon_check_arguments` validates
it (a value below 32 or not a power of two falls back to `radeon_gart_size_auto`, 512 MiB on R300/R4xx — the
upstream rule, host-tested). The PCI GART table is then 64 KiB of pinned RAM, `radeon_gart_init`'s bookkeeping
16384 entries.

### 10.9 Reset policy (D7)

Lockup detection, `radeon_gpu_reset`, `r300_asic_reset`/`r300_resume` (or `r420_resume`) and the ring and IB
tests run as upstream. `radeon_kms_ioctl` observes `gpu_reset_counter`: a reset whose ioctl does not end in
0 or `-EAGAIN`, or leaves `needs_reset`/`!accel_working`, quarantines at once ("gpu reset failed"); more than
`reset_limit` (3) successful resets per load quarantine too ("gpu reset limit reached"). Quarantine reports a
fault to the owner (which quarantines `radeon2d`'s engine, VBE at the next mode change), refuses every later
ioctl with `-ENODEV` except `GEM_CLOSE`, and refuses new clients.

### 10.10 Evidence (round 2)

| Piece | Evidence | State |
| --- | --- | --- |
| Gallium r300 + winsys from the shared tree, screens for every family, refusals, Mesa r300 compiler tests | host (`tests/host/test_gallium_r300.py`) | done |
| Upstream `radeon_device_init` with COMBIOS (PLL table) and ATOM ROMs, 7 boards | host (`radeon_kms_cp_test.c`) | done |
| GEM create/mmap/info/busy/wait/set_domain/close, CS relocation, refusals, per-client handles | host, through the real dispatch | done |
| D3 VRAM→GTT on map, revoke when a CS moves it back, data kept across GPU blits | host | done |
| VRAM pressure: eviction through upstream `radeon_evict_flags` and `r100_copy_blit`, heap confinement | host (BITBLT_MULTI modelled from R5xx Acceleration 6.2.2.9) | done |
| D5 claimed line and polled fallback, D6 sizes, D7 resets and quarantine | host | done |
| Mesa r300 `glClear` command stream through the real `radeon_cs_ioctl`/`r300_cs_parse` (accepted, relocated, executed; refused with half-size buffers) | host replay of `tests/host/radeon_kms_r300_glclear.cs`, which the Gallium test re-records and compares | done |
| Real CP execution, BIOS tables of real boards, scratch-register effects on VBE/DOS, interrupt delivery, reset on a live desktop, rendering | real boards (one AGP R300/R350/RV350, one AGP R420, one PCIe RV380/R423/RV410) and tester logs | needed |

### 10.11 Decisions requested (round 2)

- D9 BIOS scratch registers (10.5): restore at unload only (implemented), or also around every VBE/DOS session.
- D10 the IRQ service contract (10.7: threaded, serialized delivery) for fx-gpuplat 4.7.
- D11 `stolen_vga_memory` (10.6): accept the 256 KiB of heap it costs (upstream behaviour) or place the heap so
  that its first 256 KiB is otherwise unused.
- Gallium half: D-G1–D-G5 of `build/codex/r300-gallium-notes.md` (frontend depth-format amendment, two Mesa
  defects, ACCEL_WORKING2 refusal, libdrm pin; D-G4 is answered by 10.4).

## 11. Round 3 (2026-11-25)

Directive amendment "Round 3" of [fx-r300](../directives/fx-r300.md) (lead, 03:29): merge the integration
(`wt/beta-img53L`: fx-gpuplat round 2's shared Linux 6.1.100 DRM layer `src/kernel/drivers/video/linuxdrm`),
move the radeon services onto it where it provides them, then the CS ioctl with the upstream checker, CP
ring and IB submission with the R300 microcode, and the r300 Gallium family through `sdk/gallium`'s seam with
the radeon winsys, to a first rendered triangle in the host model. Sections 1–10 stay the earlier record;
where 11 differs it supersedes them (10.3's `fence.c`/`gem.c`/`device.c` rows and 10.2's `drm_thin.[ch]`).

### 11.1 The module on the shared layer

The 26 upstream radeon units (and `radeon_drv.c` through `device.c`) now compile against the layer's
headers: `<ciuki_linuxdrm.h>` and the upstream DRM/dma-fence headers vendored in
`third_party/linux-drm-6.1.100/include`, with the layer's flags (`-std=gnu11 -D__KERNEL__
-fno-strict-overflow -fno-delete-null-pointer-checks`, build.py `base_flags`). Taken from the layer's
compiled upstream units (87 names, the kernel tier lists them in `build/host/radeon-kms-sanitize/
shared-services.txt`): the DRM core (`drm_dev_alloc`, `drm_dev_register`, `drm_open`/`drm_release`,
`drm_ioctl` with its core table and `drm_ioctl_permit`), GEM (`drm_gem_*`, per-file idr handles),
`drm_vma_manager` (fake offsets, `drm_vma_node_is_allowed`), `dma-fence`, `dma-resv`, and the layer's
services (allocation, locks, waits, `schedule_timeout`, timers, work items, RCU, user copies). Removed:
round 2's thin adapters `radeon_kms/gem.c` and `radeon_kms/fence.c`, the `drm_ioctl` copy in `device.c`,
the family-local `ciuki_radeon_kms_linux.h`/`ciuki_radeon_kms_drm.h` and 47 forwarding headers that
shadowed shared ones.

What the layer does not provide yet stays family glue, in one overlay header
(`radeon_kms/include/ciuki_radeon_kms_ldrm.h`, plus `_kms.h` for the KMS declarations the vendored DRM headers
lack and `_ttm.h` for the thin TTM declarations), implemented in `port.c`, `ttm.c`, `excluded.c`:

| Service | Family glue now | Replaced by |
| --- | --- | --- |
| PCI function, config space, ROM, MSI refusal | `port.c` (owner's identity, no discovery) | — (the owner's) |
| register BAR access (`ioremap` + `readl/writel` through the owner's validity-checked accessors, section 3.2) | `port.c`, macros in the overlay | — (owner policy) |
| contiguous coherent DMA (`dma_alloc_coherent`, `alloc_page`) | `port.c` | layer DMA service (gpuplat 4.6, round 3) |
| `request_firmware` | `port.c` (FIRMWARE folder) | layer firmware loader (4.9, round 3) |
| `request_irq`, polled delivery (D5) | `port.c`; a claimed line runs the handler as one layer operation (`linuxdrm_call`); unclaimed: at every layer wait step and the owner's poll | layer IRQ service (4.7, round 3; D10) |
| TTM | thin `ttm.c` (round 2 semantics, now over the shared `drm_gem_object`/`dma_resv`/`drm_vma_manager`) | layer TTM (4.4, round 3) |
| KMS/vblank/modeset helpers reached by admitted paths | neutral answers in `excluded.c` (`drm_vblank_init` 0 without a vblank record, `drm_mode_object_find` NULL, `drm_modeset_lock_all` no-op, `drm_need_swiotlb` false, VGA/switcheroo clients, KMS poll) | layer KMS/vblank units if D3/D4 ever admit them |

The kernel link is gpuplat's `combine_module`: the radeon object's references to the 459 names of the
layer's object are renamed into the `linuxdrm__` namespace, 532 excluded/not-admitted symbols are bound to
the two traps with `--defsym`, and module + layer link with nothing undefined but the kernel's libc
(`test_radeon_kms.py` kernel tier). Not yet in `scripts/build_kernel.py`: the layer's own kernel link is
added "by the first family lane whose module consumes it" (gpuplat build.py); that is this lane, but the
canonical build is the lead's, so the link lines are listed as a remaining step (11.7).

### 11.2 Registration, clients and dispatch

`radeon_kms_load` binds the module (`linuxdrm_bind`) with `struct linuxdrm_module radeon` (family 11 =
CG_FAMILY_R300, services GEM|FENCE, firmware `radeon/R300_cp.bin`, `radeon/R420_cp.bin`). Its probe does
what `radeon_pci_probe` does (radeon_drv.c 286–345): the owner's function as `struct pci_dev`
(`device_initialize`d), `drm_dev_alloc(&driver, &pdev->dev)`, `pci_enable_device`, `drm_dev_register(ddev,
family|flags)`; its remove is `drm_put_dev`. The driver record is a copy of `kms_driver` with:

- `.load`/`.unload`: `radeon_driver_load_kms`/`_unload_kms` without `radeon_modeset_init`, ACPI and PX
  (decision D4), saving/restoring the BIOS scratch registers (10.5) and initialising the mode-config object
  lists empty as `drm_mode_config_init` leaves them (radeon_gpu_reset's `r100_hpd_fini` walks them);
- `.open` wrapped to learn the client's `drm_file`; `.lastclose` dropped (`drm_fb_helper_lastclose`: no fbdev);
- `.fops` a copy of `radeon_driver_kms_fops` whose `unlocked_ioctl` wraps `radeon_drm_ioctl` with the
  `GEM_USERPTR` refusal, the decision-D7 reset policy, and the D3 revoke on `GEM_CLOSE` (gpuplat 4.3: a
  client's CPU mappings of an object end with its handle; upstream `drm_gem_handle_delete` would keep an
  mmap alive); `.mmap` NULL (no Linux vma, D3).

Clients open the **render minor** (`linuxdrm_open(…, render = 1)`): every ioctl the Mesa winsys uses is
`DRM_RENDER_ALLOW`; on the primary minor only the first client becomes master and authenticated
(`drm_master_open`), so a second GL client would get `-EACCES` for every `DRM_AUTH` ioctl. Consequences seen
through the real `drm_ioctl_permit`: a DRI1 number without `DRM_RENDER_ALLOW` (`RADEON_CP_IDLE`) answers
`-EACCES` before `drm_invalid_op`. `radeon_kms_ioctl` copies the argument once and hands it to
`linuxdrm_ioctl` with the caller's memory as a `linuxdrm_user` (32-bit addresses, as the CiukiOS transport);
the reply bytes are `linuxdrm_ioctl_out`'s. An argument above 4096 bytes (`CIUKI_DRM_IOCTL_ARGUMENT_MAX`) is
refused with `-EINVAL`.

### 11.3 Findings of the move (upstream behaviour that round 2's headers hid)

- **A lockup does not wake a `GEM_WAIT_IDLE` waiter.** `radeon_fence_check_lockup` (radeon_fence.c 267–307)
  sets `needs_reset` and wakes `fence_queue`; `dma_resv_wait_timeout` → `radeon_fence_default_wait`
  (1058–1098) sleeps on the fence callback, so the wait runs its whole 30 s (`30 * HZ`, radeon_gem.c) and
  returns `-EBUSY`; the next wait sees `needs_reset` before sleeping (`-EDEADLK`) and
  `radeon_gem_handle_lockup` resets (`-EAGAIN`). Round 2's `schedule_timeout` returned after one tick, which
  is not Linux and hid the 30 s wait. The D7 test now follows the upstream sequence. Consequence for the
  desktop (decision D12): a client blocked in `GEM_WAIT_IDLE` on a hung GPU waits 30 s before the reset can
  run.
- The layer's per-CPU radix-tree preload pool (11 nodes on ILP32, filled by `idr_preload` in
  `drm_minor_alloc`), `radix_tree_init`'s cache and the task's pid record live until power-off, as in Linux;
  everything a bind or a client allocates is released again (host-tested against a warm-up baseline).

### 11.4 The CS ioctl, the checker and the CP

Unchanged upstream path, now behind the layer's `drm_ioctl`: `radeon_cs_ioctl` copies the chunks through the
module's own `copy_from_user`, `radeon_cs_parser_relocs` looks up every handle in the client's GEM idr,
`r300_cs_parse` checks every type-0 write against `r300_reg_safe_bm`/`r420_reg_safe_bm`, relocates the
colour/depth/texture/vertex addresses and runs `r100_cs_track_check` on the footprints; only then
`radeon_ib_schedule` puts `CP_IB_BASE`/`CP_IB_BUFSZ` on the ring the CP runs with the R300/R420 microcode
(`r100_cp_load_microcode`, ME RAM equal to the firmware file, host-tested per family). The vline wait packet
of the checker (`r100_cs_packet_parse_vline` → `drm_crtc_find`) answers `-ENOENT` (no CRTC object), never a
trap a client could trigger.

### 11.5 Gallium seam and the first rendered triangle (host model)

Gallium side (the round-3 fork, `build/codex/r300-gallium-notes.md` round 3): `sdk/gallium/r300.c` opens its
device with gpuplat's libdrm personality (`cg_drm.h`, `libdrm.c`; `drm_thin.[ch]` removed) and keeps its own
copy of the display for the screen's lifetime (gpuplat's `cg_drm_open` stores the caller's pointer, and the
frontend passes a stack copy — decision D-G6); `drm_platform.h` is forced into the radeon winsys units so
`os_mmap` of a BO becomes `CG_DRM_IOCTL_MAP`; the family is resolved through `families.c` and the
CONTROL_REF wire of `drm_wire.c` (`cm_drivers[]`, buffer objects), tested with `-m32` for the wire.

Host model (`tests/host/radeon_kms_r300_model.[ch]`): a functional model of the R300/R4xx 3D pipeline (VAP
with the PVS interpreter, GA/SU/SC rasterisation with the edge rules, RS, the R300 US ALU, ZB, RB3D) written
from AMD's "R5xx Acceleration" v1.5 (VAP/PVS chapter 7, packets 6.2.3, surface layout 4.1–4.4) and "R3xx 3D
Register Reference" (US, RS, GA/SU/SC, RB3D, ZB), with the points where only Mesa documents a detail marked
MESA-ONLY (notes `build/codex/r300-model-notes.md`). The CP model hands it every register write and type-3
packet it executes.

Result (`test_radeon_kms.py`, host tier, `-m32`, ASan+UBSan+LSan and UBSan): Mesa 21.3.9 r300's
`glClear` + red `GL_TRIANGLES` streams on a 64×32 drawable (`tests/host/radeon_kms_r300_triangle.cs`: inline
`3D_DRAW_IMMD_2`; `..._triangle_vbuf.cs`: `3D_LOAD_VBPNTR` + `3D_DRAW_VBUF_2` from a GTT vertex buffer whose
contents are written through the D3 mapping) go through GEM_CREATE/SET_TILING/GEM_MMAP, `radeon_cs_ioctl`
with `r300_cs_parse`, the IB on the CP ring loaded with `R300_cp.bin`, and render **256 red pixels** (the
analytic area of the clip-space triangle on that viewport, top-left fill rule) inside x 16..46, y 8..23,
1792 black, nothing else. The standalone model test renders the same two triangles and the `glClear` point
sprite (2048 colour and 2048 depth writes on macro+micro-tiled buffers) without the kernel.

### 11.6 Evidence (round 3)

| Piece | Evidence | State |
| --- | --- | --- |
| Radeon units on the shared layer, kernel CFLAGS, combine_module + layer link with only libc left | host (`test_radeon_kms.py` kernel tier) | done |
| Bring-up ×7 boards, GEM, D3, eviction, D5, D6, D7 (upstream sequence), glClear replay, failures on the layer | host `-m32` ASan/UBSan and UBSan | done |
| Mesa r300 triangle → checker → IB → CP → pixels (both draw paths) | host model | done |
| Gallium r300 on gpuplat's personality, seam registration, wire | host (`test_gallium_r300.py`) | done |
| Real CP/3D execution, tiling layout, BIOS tables of real boards, interrupts, reset on a live desktop | real boards + tester logs | needed |

### 11.7 Remaining and decisions (round 3)

- Kernel link: add the layer object and `radeon_kms` (combine_module, the trap `--defsym` list) to
  `scripts/build_kernel.py`, and `R300_cp.bin`/`R420_cp.bin` to `build_image.py`'s FIRMWARE folder — lead's
  canonical build.
- Owner lifecycle (round 4): the port bound from load to unload, `linuxdrm_ciuki_register` for the CiukiOS
  wire (`radeon_kms_layer_device`), enter/leave saving only the 2D context.
- D12 the 30 s `GEM_WAIT_IDLE` on a hung GPU (11.3): keep upstream, or let the owner's lockup check wake the
  waiters (a CiukiOS change of upstream behaviour).
- D13 (for gpuplat) the adapter opens CiukiOS clients on the primary minor (adapter.h); a second client is
  then unauthenticated for `DRM_AUTH` ioctls. Proposal: render minor for `DRIVER_RENDER` modules.
- D14 (for gpuplat) `linuxdrm_platform.step` is global; with several whole modules the polled IRQ of each
  needs a per-device step (owner record).
- Neutral answers of 11.1 (`drm_vblank_init`, `drm_mode_object_find`, `drm_modeset_lock_all`,
  `drm_need_swiotlb`) belong in the layer's `excluded.c` once a second module needs them.

## 12. Round 4 (2026-11-25)

Directive "Round 4": move `radeon_kms` onto the layer's round-3 services (gpu-platform-complete.md section
12: TTM, page/DMA/io-mapping, AGP, IRQ/vblank, firmware) and delete the duplicates; load the CP microcode
through the layer's firmware service; fences and interrupts on the real line (D5); GPU reset (D7); the
PRESENT path; the staged kernel object in the kernel build script; the radeon2d → r300 owner handover.
The integration had moved (gpuplat round 3, tdfx lanes): `git merge --no-commit --no-ff wt/beta-img53L`
gave one conflict, `docs/design/gpu-platform-complete.md`, resolved by keeping gpuplat's section 12 and
renumbering this lane's note to 13.

Sources read for this round (primary): Linux v6.1.100 `drivers/gpu/drm/radeon/` — `radeon_ttm.c` 70-80
(`radeon_ttm_init_vram`), 268-320 (`radeon_ttm_io_mem_reserve`, AGP `is_iomem`), 690-760
(`radeon_ttm_init`/`_fini`), `radeon_kms.c` 62-190 (load/unload with the AGP head), `radeon_agp.c` 130-160
(`radeon_agp_head_init`, `cant_use_aperture` at 155), 196-215 (`radeon_agp_head_info`, `device` at 210-211),
220-350 (`radeon_agp_init`, quirks 275-284), `radeon_device.c` 1342 (agpmode -1) and 1443-1453 (the AGP →
PCI GART retry), `r300.c` 1334-1340 (MC AGP programming), 1412-1416 (`radeon_irq_kms_init` in
`r300_startup`), 1543-1548 (`radeon_agp_init` in `r300_init`), `r100.c` 1012-1040
(`r100_cp_init_microcode` names), `radeon_irq_kms.c` 199-218 (`radeon_irq_install`), 320-357,
`radeon_fence.c` 480-500 (`radeon_irq_kms_sw_irq_get` only for unsignalled fences), `radeon_gem.c` 48-82
(`radeon_gem_fault`, vm_ops), 268-291 (object funcs), 539-575 (`radeon_gem_wait_idle_ioctl`);
`drivers/gpu/drm/drm_gem_ttm_helper.c` (whole file); the layer's vendored `ttm/ttm_range_manager.c` 60-95
(`DRM_MM_INSERT_BEST`), `drm_mm.c` 305 (`best_hole`) and 514, `ttm/ttm_bo_vm.c` 186-300
(`ttm_bo_vm_fault_reserved`), 358, 449 (`ttm_bo_mmap_obj`), `ttm/ttm_agp_backend.c` 50-99, `drm_gem.c` 1019
(`drm_gem_mmap_obj`); gpuplat's `linuxdrm.h`, `ciuki_linuxdrm.h`, `mem.c`, `irq.c`, `firmware.c`, `agp.c`
and gpu-platform-complete.md 12.1-12.10; AMD "R5xx Acceleration" v1.5 section 5.4 (the CP fetches the ring
asynchronously: the model's `cp_async`).

### 12.1 The module on the layer's services (duplicates deleted)

| Service | Round 3 (family) | Round 4 |
| --- | --- | --- |
| TTM | thin `ttm.c`, `ciuki_radeon_kms_ttm.h`, 8 `drm/ttm/*` forwarders | the layer's compiled `drivers/gpu/drm/ttm` (12 units); `radeon_ttm.c`, `radeon_object.c` compile against the vendored `include/drm/ttm`; all three files and the forwarders deleted |
| `drm_gem_ttm_helper.c` (`drm_gem_ttm_vmap/vunmap/mmap`) | in `ttm.c` | vendored unchanged into `third_party/linux-radeon-6.1.100` and compiled into the module (the layer does not compile Linux's `drm_ttm_helper`; D16) |
| pages, coherent DMA, DMA masks, `dma_map_page` | `port.c` (`ciuki_radeon_kms_dma_alloc`, `alloc_page`, `dma_set_mask`) | the layer's `mem.c` (page runs from `dma_alloc_run`, the PCI GART table from `dma_alloc_coherent`, the dummy page through `dma_map_page`); deleted |
| `ioremap` | `port.c` (register BAR, aperture) | the layer's (only inside the owner's BARs): `radeon_kms_load` passes `owner.bar_map[0]` = the aperture window and `bar_map[2]` = the lent register window; the overlay still redirects every `readl`/`writel` inside the register window to the owner's checked accessors (section 3.2) |
| `request_irq`/`free_irq` | `port.c` (claim through `linuxdrm_call`, polled at each step) | the layer's `irq.c` (12.5: interrupt mode through `irq_attach`, polled on `-ENODEV`); deleted |
| `request_firmware` | `port.c` (FIRMWARE folder hook of the radeon platform) | the layer's `firmware.c` (the module's list `radeon/R300_cp.bin`, `radeon/R420_cp.bin`; the kernel hook `firmware`); deleted |
| AGP | `CONFIG_AGP` unset: empty `radeon_agp.c` bodies | the layer's `CONFIG_AGP` and agp_* API; `radeon_agp.c` with its upstream body; the load creates the AGP head as upstream (`radeon_agp_head_init`) |
| vblank, mode objects | neutral `drm_vblank_init`, `drm_mode_object_find` in `excluded.c` | the layer's `drm_vblank.c` and its empty object registry; deleted from `excluded.c` |

The module record is built at load: services `GEM | FENCE | TTM | IRQ | VBLANK | FIRMWARE`, plus `AGP` when
the platform has a bridge seam. The radeon platform (`ciuki_radeon_kms.h`) keeps only the owner's own
pieces — the register window and its accessors, configuration space, ROM, aperture, 3D heap, user copies,
the fault report and the new `present` hook — and points at the kernel's `struct linuxdrm_platform`
(`services`), which `radeon_kms_bind` installs once per boot (`linuxdrm_init`; a later bind must name the
same record). The kernel tier proves it: 159 names come from the layer (among them `ttm_device_init`,
`ttm_bo_init_validate`, `ttm_pool_alloc`, `ttm_bo_vm_fault_reserved`, `ttm_agp_tt_create`,
`ldrm_alloc_pages`, `ldrm_dma_alloc_attrs`, `ldrm_ioremap`, `ldrm_request_threaded_irq`,
`request_firmware`, `agp_copy_info`, `drm_vblank_init`), the module defines none of them, and no
`ciuki_radeon_kms_*` copy of a DMA/firmware/IRQ/ioremap service is exported.

### 12.2 The VRAM heap on the real TTM

gpu-platform-complete.md 12.2: a module's VRAM manager covers exactly the owner's 3D heap. Upstream
`radeon_ttm_init_vram` creates the range manager over the whole VRAM and `radeon_ttm_init` immediately
allocates `stolen_vga_memory`, then `r300_startup` the PCIE GART table (both pinned VRAM, the table written
by the CPU) — with the whole VRAM managed, the table would land in the live scanout. The call of
`ttm_range_man_init_nocheck` from `radeon_ttm.c` is interposed at compile time (`build.py UNIT_DEFINES`):
`ciuki_radeon_kms_range_man_init` runs the upstream function, then creates, with the upstream
`radeon_bo_create` (kernel objects, VRAM domain: moved from SYSTEM with `ttm_bo_move_null`, no byte of VRAM
written) and `ttm_bo_pin`, one object over `[0, heap_first)` and, after a placeholder over the heap, one
over `[heap_end, vram)`; the range manager's `DRM_MM_INSERT_BEST` puts each at the start of the one hole
that fits, and the result is checked (`-ENOSPC` otherwise). `ciuki_radeon_kms_range_man_fini` unpins and
frees them before the upstream fini. Host evidence: the eviction test (8 MiB heap at 4 MiB of 64 MiB: every
VRAM object, `stolen_vga_memory` and the PCIE GART table inside it; the first object evicted by the
upstream blit, content kept) and the owner test (heap 4..12 MiB).

### 12.3 Fences and interrupts on the real line (D5)

`radeon_irq_install`'s `request_irq` reaches the layer, which attaches the owner's line (`irq_attach`) or,
without a proven route (`-ENODEV`), registers a polled handler (N9). Host model of the line: level-triggered
INTx asserted while `GEN_INT_STATUS & GEN_INT_CNTL` has the SW interrupt bit; the harness honours the
layer's `irq_save`/`irq_restore` (the CPU's interrupt masking around `spin_lock_irqsave`) and delivers a
line asserted while masked at the unmasking `irq_restore`. Because `radeon_fence_wait_seq_timeout` enables
the SW interrupt only for an unsignalled fence (radeon_fence.c 480-500), the CP model runs the ring
asynchronously in the D5 test (`cp_async`: when time passes, R5xx Acceleration 5.4), so the fence signals
after the waiter enabled the interrupt. Result: 8 CS + wait rounds signalled by 9 interrupts through
`linuxdrm_irq` (one taken at an unmask), none polled; `free_irq` at unload detaches the line even when the
platform first refuses the detach (`-EBUSY`, retried by the layer); without a route the handler runs at the
wait steps (`interrupts_polled`); an attach that fails otherwise makes `r300_startup` fail
(`radeon_irq_kms_init`, r300.c 1412-1416): the device stays loaded without acceleration (bounded).

### 12.4 GPU reset (D7)

Unchanged policy on the real TTM: the upstream sequence (a lockup during `GEM_WAIT_IDLE` returns `-EBUSY`
after the 30 s wait, the next wait resets through `radeon_gpu_reset` → `r300_asic_reset`/`r300_resume`,
`-EAGAIN`), three resets admitted per load, the fourth (or a failed reset) quarantines the family. Round 4
adds the chain to the display owner: the quarantine reports a fault, the owner goes LOST and quarantines
radeon2d, whose recovery keeps the display on the VESA fallback (owner test: reset limit 0, one lockup).
The `PRESENT` wait takes the same path (`-EDEADLK` → `radeon_gpu_reset` → `-EAGAIN`).

### 12.5 CPU mappings (D3) through the layer's collector

A mapping is a Linux vma kept by the glue: `radeon_kms_map` looks the offset up as `drm_gem_mmap` does,
moves a VRAM object to GTT (D3; pinned VRAM refused), runs `drm_gem_mmap_obj` (→ `radeon_gem_object_mmap`
→ `drm_gem_ttm_mmap` → `ttm_bo_mmap_obj`, which holds the object) and calls the vma's fault handler
(`radeon_gem_fault` → `ttm_bo_vm_fault_reserved`) for every page not prefaulted, with the layer's collector
(`ldrm_set_fault_sink`, 12.7) installed: the result is the page-frame list the kernel maps into the client
(a BAR frame is refused). TTM's moves revoke the range through the layer (`ttm_bo_unmap_virtual` →
`drm_vma_node_unmap` → the platform's `unmap`); `radeon_kms_fault` gives a page's frame again (a VRAM
object migrates to GTT at fault time); `GEM_CLOSE` and the client's close revoke and close its vmas;
`radeon_kms_unmap` closes one. The mapping record (`struct radeon_kms_mapping`) is now pages, caching and
writability plus the frame array (TTM pool pages need not be one run).

### 12.6 PRESENT (gpu-platform-complete.md 4.8)

The Gallium personality's private `CG_DRM_IOCTL_PRESENT` (`_IOW('C', 3)`, `{handle, offset, pitch, width,
height, cpp}`; record restated in `device.c` until gpuplat's N3 moves it into `abi.h`) is handled in the
module's `unlocked_ioctl` wrapper: the object must be linear (no macro/micro tiling), cpp 4 (XRGB8888) or 2
(RGB565), 1..4096 pixels, `pitch >= width * cpp`, inside the object; its pending GPU writes are waited for
(`dma_resv_wait_timeout(DMA_RESV_USAGE_WRITE)`, 3 s, a lockup takes the D7 path), the object is reserved
(it cannot move) and the radeon platform's `present` hook (the display owner) copies its rows into the
scanout through an image whose `read_row` reads the object's own pages (TT/system, page by page) or its
aperture window (CPU-visible VRAM). Every other request of a non-DRM type answers `-ENOTTY` (`drm_ioctl`
would index its table by the number alone). The Gallium side (fork, `build/codex/r300-gallium-notes.md`
round 4): `sdk/gallium/r300.c` blits the colour buffer into a per-screen linear GTT staging object with
`pipe->blit` (util_blitter: a textured point), flushes and waits for the fence, then sends PRESENT
(decisions D-G7..D-G9). Host evidence: PRESENT of CPU-written GTT and VRAM objects (rows equal), an RGB565
window, eight refusals, no hook → `-EOPNOTSUPP`, and the recorded Gallium present stream
(`tests/host/radeon_kms_r300_present.cs`: triangle, blit, `present` line) accepted by `r300_cs_parse` and
shown; the blit's pixels are not checked (the 3D model has no texture sampling).

### 12.7 AGP

`radeon.agpmode` is a load parameter (default -1, upstream). Host evidence with a bridge seam (an i845 host
bridge, 64 MiB aperture, GATT): agpmode -1 reads the head from the bridge (`radeon_agp_head_init`, the
interposed `agp_copy_info` filling the host bridge) and keeps the PCI GART (radeon_device.c 1342); agpmode
4 with a bridge that reports the aperture usable by the CPU enables the bridge (4x) but the CPU access to
GTT objects needs an aperture mapping the layer refuses (`radeon_ttm_io_mem_reserve` sets `is_iomem =
!cant_use_aperture`, radeon_agp.c 155), so `radeon_wb_init` fails and upstream retries on the PCI GART
(radeon_device.c 1443-1453) — accelerated, bridge released; agpmode 4 with `cant_use_aperture` set (the
CPU reaches AGP pages through the kernel's linear map) runs the AGP GART: `MC_AGP_LOCATION`/`AGP_BASE`
programmed, the ring, IB pool and a client's GTT object bound into the GATT by `ttm_agp_backend`, the CP
model fetching through the GATT. Decision D15 below.

### 12.8 The radeon2d handover (owner.c)

Lifecycle (owner.h): IDLE → prepare (identity, BIOS layout at BAR0, 3D heap inside VRAM, the family's
microcode through the kernel's firmware hook; nothing touched) → PREPARED → load (2D engine idle and
saved, port bound to radeon2d's accessors with the aperture, heap, ROM and present hook, upstream
`radeon_device_init`, 2D context restored and re-proved idle; acceleration off → unloaded again) → LOADED
(the module and its interrupt handler, timers and TTM objects live until unload) → enter/leave per 3D
session (2D idle and saved / CP fences drained by `radeon_kms_idle`, 2D restored and idle) → unload or
stop (refused while ACTIVE or a client is open; `radeon_device_fini`, port unbound, 2D restored, bus
mastering off) → PREPARED/IDLE; any fault (lost mapping, upstream BUG, a GPU reset over the limit) → LOST
with radeon2d quarantined (VESA fallback), stop unloads once no client is open. The owner test runs this
on the model with the real module (it replaces round 1's fake `radeon_kms_owner_test.c`). The CiukiOS DRM
wire reaches the loaded module through gpuplat's adapter: radeon2d registers `radeon_kms_layer_device()`
with `linuxdrm_ciuki_register` while LOADED — kernel code that needs the render3d backend of 12.10.

### 12.9 Staged kernel object

`scripts/build_kernel.py stage_radeon_kms(obj_dir)` compiles the layer (its recipe), the radeon units and
`owner.c` with the kernel CFLAGS, combines them (`combine_library`, `combine_module` with the 531 trap
bindings), links `radeon_kms_staged.o` (layer + module + owner), checks that only the kernel libc is
undefined and that it has no x87/MMX/SSE instruction; `main()` calls it into `build/f0/obj/radeon_kms/`.
It is staged, not linked into `VMM.ELF`: nothing in the kernel can call it before the kernel's `struct
linuxdrm_platform` (gpu-platform 12.1/12.9) and radeon2d's render3d backend exist, and linking unreachable
code (430 KB text, 28 KB data, 20 KB bss: `llvm-size` of the staged object) would only cost boot memory.
`test_radeon_kms.py`'s kernel tier runs this same function.

### 12.10 Evidence (round 4) and what remains

| Piece | Evidence | State |
| --- | --- | --- |
| Module on the layer's TTM/DMA/io/AGP/IRQ/vblank/firmware, staged object (only libc undefined, no FPU/SIMD) | host kernel tier (`build_kernel.py stage_radeon_kms`) | done |
| Bring-up ×7, GEM, D3 on frame lists, eviction in the heap, D5 interrupt/polled, D6, D7 (incl. owner quarantine), triangle ×2, PRESENT, AGP modes, owner lifecycle, failures | host `-m32` ASan/UBSan/LSan and UBSan | done |
| Gallium present path | host (`test_gallium_r300.py`, fork) | done |
| Kernel `struct linuxdrm_platform` (PMM runs, IRQ through the DRI1 slot, firmware hook with the manifest, AGP seam with `cant_use_aperture`, revoke of client pages), radeon2d's render3d backend for R300+ registering with `linuxdrm_ciuki_register`, then the staged object in the `VMM.ELF` link | — | lead / gpuplat (12.9 of gpu-platform) |
| `R300_cp.bin`/`R420_cp.bin` in the image's firmware folder (`build_image.py`, the firmware manifest, N6 name mapping) | — | lead |
| Real CP/3D execution, interrupts and their routing, AGP bridges, reset and present on a live desktop | real boards (section 7) + tester logs | needed |

Decisions requested (round 4):

- **D15** AGP GART: keep `radeon.agpmode=-1` (PCI GART on AGP boards, upstream default) for the beta, or
  let the kernel's bridge seam report `cant_use_aperture` (the layer maps no aperture) and offer agpmode 4.
  Against enabling now: gpuplat's N8 (v6.1.100 `ttm_agp_unbind` keeps the memory, so an object that goes
  TT → SYSTEM → TT is not re-entered in the GATT), no board evidence. Proposal: -1 for the beta.
- **D16** (gpuplat) compile `drm_gem_ttm_helper.c` (Linux's `drm_ttm_helper`) once in the layer; this lane
  vendors it until then (radeon, nouveau and vmwgfx all use it).
- **D17** (gpuplat) `agp_copy_info` should fill `agp_kern_info.device` (backend.c sets the host bridge);
  the layer cannot while `struct pci_dev` is opaque to it — the interposition stays until then.
- **D18** PRESENT copies by CPU from GTT (the Gallium side blits into a GTT staging object, D-G8); a GPU
  blit into the scanout would be new register programming. Keep the CPU copy for the beta.
- Still open: D8-D14, D-G1-D-G9 (Gallium notes), gpuplat N3 (PRESENT/MAP/UNMAP records in `abi.h`).

## 13. Round 5 (2026-11-25)

Directive `docs/directives/fx-r300.md`, "Round 5": close the six findings of the Codex
design-conformance review `build/codex/review-r300-1.md` (4 P1, 2 P2) with host tests that fail before
the fix; merge the integration again and register radeon2d's render3d backend through
`linuxdrm_ciuki_register` against gpuplat's published interface; ship `R300_cp.bin`/`R420_cp.bin` in the
image with a static content check. Lead decisions applied: D15 (agpmode -1 until fx-gpuplat N8), D16/D17
(the vendored `drm_gem_ttm_helper.c` and the `agp_copy_info` interposition stay, fx-gpuplat round 5),
D18 (PRESENT by CPU copy).

### 13.1 Merge

`git merge --no-commit --no-ff wt/beta-img53L` (fx-svga rounds 2-4, audio/network lanes): conflicts only
in the shared Gallium recipe and records (`sdk/gallium/build.py`, `ciuki_gallium.h`, `families.c`,
`manifest.json`, `third_party/mesa-21.3.9/{NOTICE.txt,PATCHES.md,UPSTREAM.json}`), resolved as the union of
both lanes: one `LIBRARY_FORCED_INCLUDES` table (`libsvgadrm` and `libradeonwinsys`), both families
registered, `derive_manifest.py` `LANE_LIBRARIES` with r300 then svga, the manifest's `libraries`,
`units` and `vendor` lists and `UPSTREAM.json`'s `files` the union (1849 files, every hash re-checked
against the vendored bytes), `NOTICE.txt` regenerated by `derive_manifest.notice()`. fx-svga's listed
patch `0001-st-glsl-to-tgsi-bound-the-input-mapping-copy.patch` bounds the `st_translate_program` copy
this lane exempted from ASan in rounds 1-4: the exemption and `sdk/gallium/compat/asan-ignorelist.txt`
are gone, the r300 TGSI path now runs fully checked. The merged layer carries 64-bit user addresses
(fx-svga N-S1): the module's user copies take `linuxdrm_u64`.

### 13.2 The CP between 3D sessions (finding 1, P1)

Upstream `r100_cp_init` leaves the CP enabled (`CP_CSQ_CNTL = RADEON_CSQ_PRIBM_INDBM`, `r100.c` 1214);
radeon2d's idle proof refuses any nonzero `CP_CSQ_CNTL` and quarantines the engine (`radeon2d/engine.c`
`idle_proof`), because its MMIO 2D path and a running CP cannot share the engine. radeon2d's own
R100/R200 transport therefore runs the CP only for a submission (`radeon2d/mesa/transport.c`:
`radeon_do_cp_start`/`radeon_do_cp_stop`). Round 4 handed the engine back with the CP running: a correct
load ended in LOST at its final idle proof (the review's scenario; the round-4 owner test's synthetic idle
did not look at the register).

Round 5 stops and restarts the CP with upstream's own suspend/resume pair (`r300.c`: `r300_suspend` calls
`r100_cp_disable`, 1472; `r300_resume` -> `r300_startup` calls `r100_cp_init(rdev, 1024 * 1024)`, 1422):

- `radeon_kms_cp_park` (`device.c`): every emitted fence signalled (`radeon_kms_idle`, D7 on a lockup,
  13.5), then `r100_cp_disable` (`r100.c` 1251-1262: ring not ready, `CP_CSQ_MODE`, `CP_CSQ_CNTL` and
  `SCRATCH_UMSK` 0, GUI idle wait);
- `radeon_kms_cp_unpark`: `r100_cp_init` again (microcode from `rdev->me_fw`, ring registers, write-back
  address, `CP_CSQ_CNTL`, ring test; `rptr_save_reg` kept as on resume);
- while parked the module stays loaded: upstream buffer moves fall back to the CPU copy
  (`radeon_bo_move` with the ring not ready) and a CS would be refused by `radeon_ib_schedule`.

The owner (`owner.c`) parks after the load's `radeon_device_init` and at every session's end, and unparks
at every session's start. A session is one radeon2d presenter section (`host->enter/leave`, the kernel:
`fbdev_render3d_enter/leave`), as each R100/R200 DRM operation is (`radeon2d/mesa_owner.c` `section`);
sessions nest. Every `DRM_IOCTL_RADEON_CS` is one session by itself: the module's ioctl wrapper calls the
platform's new `engine` hook around it (`radeon_kms_platform.engine`), the only ioctl that submits to the
ring. Consequence: each CS returns with its work completed (as the R100/R200 path, which idles after
every submission); pipelining across CS calls is not available while radeon2d keeps 2D on the same engine
(decision D19 below). Load, unload and the LOST teardown also run in the presenter section.

### 13.3 LOST and the interrupt line (finding 2, P1)

After LOST the owner's accessor returned `0xffffffff` and dropped writes, and the layer kept dispatching
the module's action: upstream `r100_irq_process` loops while `RADEON_GEN_INT_STATUS` shows a handled bit
(`r100.c` 780-824, the acknowledgement re-read at the end of each pass), so a handler running when the
mapping was revoked never ended. Round 5: LOST calls `radeon_kms_lost` (the module's action is disabled
with the layer's `disable_irq_nosync`, so `linuxdrm_irq` and the polled path never dispatch it again,
`linuxdrm/irq.c` `dispatchable`; every later request is refused, GEM_CLOSE still releases), and the
accessor answers 0 for `GEN_INT_STATUS` once the device is unreachable, so a handler already running
leaves its loop at the next acknowledgement.

### 13.4 The LOST teardown (finding 3, P1)

Round 4 unloaded a LOST module with its MMIO writes suppressed and skipped the bus-master clear: the ring,
GART table and write-back pages could be freed while the CP still fetched. Upstream `r100_cp_fini`
continues after an idle timeout and writes the CP off (`r100.c` 1239-1249). Round 5 (`owner.c`
`lost_teardown`) proves the CP stopped before anything is freed:

1. radeon2d still vouches for its mapping: the teardown's writes go through it, `radeon_kms_cp_halt`
   runs the upstream `r100_cp_disable`, and `CP_CSQ_CNTL` is read back as 0;
2. otherwise bus mastering is turned off in the configuration space and the command register read back
   with the bit clear (the CP's ring, IB, GART and write-back cycles end at the bus); then the outstanding
   fences are completed with the upstream `radeon_fence_driver_force_completion` + `radeon_fence_process`
   (what `radeon_gpu_reset` and `radeon_fence_driver_fini` do when a ring cannot finish), while the
   write-back page still holds the fence values (`r300_fini` frees it before `radeon_fence_driver_fini`),
   so the objects clients released with a pending fence are freed by the unload;
3. neither proved: nothing is freed (the device may still address it), stop answers -5
   (`cp_stop_unproved`).

The module is then unloaded (`radeon_device_fini`), and bus mastering cleared if step 1 was the proof.
If the layer itself quarantined its device (a BUG or a hung wait) it keeps the module and everything for
the boot (gpu-platform section 6): stop answers -5 (`module_retained`), never the transient -16 radeon2d
would retry. Remaining limit: on AGP boards upstream keeps the fences in scratch registers
(`radeon_wb_init` disables write-back on AGP, `radeon_device.c` 502); with the mapping lost the force
completion cannot reach them and the objects with a pending fence stay allocated (safe: bus mastering is
off; recorded by the layer).

A LOST device is never reset: once the mapping is gone the registers read `0xffffffff`, and upstream
`radeon_ring_backup` indexes the ring with the read-back `rptr_save_reg` before masking it
(`radeon_ring.c` 304-330; ASan found the out-of-bounds read when the session drain's lockup reached
`radeon_gpu_reset` on a lost device). The ioctls' lockup paths (`radeon_cs.c` 603 and 679,
`radeon_gem.c` 261) reach `radeon_gpu_reset` through `ciuki_radeon_kms_gpu_reset` (call-site
interposition, `build.py` `UNIT_DEFINES`, `PATCHES.md` round 5), which refuses after LOST; the module's own
calls use it too.

### 13.5 Heap, PRESENT expiry, agpmode, lockup timeout (findings 4-6)

- Finding 4 (P1): an absent 3D heap gave the TTM VRAM manager the whole VRAM, the live scanout included.
  The owner's prepare refuses it (`heap_absent`, -19) and `radeon_kms_load` and the VRAM range manager
  refuse `{0,0}` in every build but the host tests' module tier, which defines
  `CIUKI_RADEON_KMS_TEST_WHOLE_VRAM` (the kernel tier checks the define never reaches it).
- Finding 5 (P2): PRESENT's writer wait expired after 3 s, before radeon's 10 s lockup detection, and
  returned -ETIMEDOUT with acceleration admitted. gpu-platform 4.5: an expiry runs the module's lockup
  path when the lane admitted it (D7). The wait now lasts `radeon.lockup_timeout` + 1 s and its expiry
  (or -EDEADLK) runs `radeon_gpu_reset`, counted by the D7 policy (a failed reset or one past the limit
  quarantines: VESA fallback). Upstream's own wait (`radeon_fence_default_wait`, `radeon_fence.c` 1058)
  checks `needs_reset` only when its sleep ends, so on Linux the reset waits for the client's next
  GEM_WAIT_IDLE; PRESENT does not leave it to the client. Gallium side (`sdk/gallium/r300.c`): the
  present's blit wait had a private 2 s deadline, which Mesa's winsys emulates by polling GEM_BUSY
  (`radeon_drm_bo.c` 132-160); it is now `PIPE_TIMEOUT_INFINITE`, i.e. GEM_WAIT_IDLE repeated while the
  kernel answers -EBUSY, whose lockup path is the kernel's D7 policy.
- Finding 6 (P2, D15): `radeon.agpmode` other than -1 (0, the bridge's mode, included: it also runs the
  AGP GART) is refused at load and by the owner's prepare (`agpmode_refused`) until fx-gpuplat fixes N8
  (`ttm_agp_backend.c` 58 and 91-94: an unbound object keeps its `agp_memory` and is not re-bound).
- Lockup timeout (found while testing finding 3): the layer ends an unbounded wait after
  `LINUXDRM_UNBOUNDED_WAIT_MS` = 10 s with a hung-wait quarantine; radeon's default `lockup_timeout` is
  also 10 s, and `radeon_fence_check_lockup` runs every 500 ms (`radeon_fence.c` 267-305), so a hang met in
  an unbounded radeon wait (the session drain's `radeon_fence_wait_empty`, `radeon_fence_driver_fini`)
  ended in the layer's quarantine (module retained for the boot) before D7 could reset. The CiukiOS
  default is now 5000 ms, and values outside 1..`LINUXDRM_UNBOUNDED_WAIT_MS` - 2000 are refused at load
  (decision D19b below).

### 13.6 radeon2d's render3d backend (directive item 2)

`src/kernel/drivers/video/radeon2d/kms_owner.[ch]`, modelled on fx-svga's `vmwaresvga/vmwgfx_owner.c`
(the first owner of the interface gpuplat published in `linuxdrm/adapter.h`, with the kernel platform of
`linuxdrm/kernel.h`): a render3d backend whose DRM driver is `linuxdrm_ciuki_driver`, registered with
`linuxdrm_ciuki_register` at attach with no device (QUERY plans layouts: a buffer-object family,
`CG_FAMILY_R300` = 11, chipset = PCI ID, the client's size and bits within the mode); the first OPEN's
reserve runs `linuxdrm_kernel_init` and the handover owner's prepare + load and gives the adapter the
bound device; the last CLOSE's unreserve unloads; `radeon_kms_backend_stop` closes the service before
radeon2d's `runtime_stop`. The owner's host is built from radeon2d's engine (its register accessors, the
idle proof, the quarantine, the presenter section, the scanout). No `present_bo` hook:
`CIUKI_DRM_IOCTL_PRESENT` reaches the module's own PRESENT (the writers' fences and D7 live there), whose
owner hook copies the rows into the scanout at (0,0), clipped to the mode, inside the presenter section
with the engine idle (D18). A refused section is transient (the next OPEN retries); a lost device
quarantines radeon2d's engine (VESA fallback) and the service, and keeps 3D off for the boot.
`radeon_kms_bind` accepts a layer already initialised by the kernel platform (`linuxdrm_init` -EBUSY:
one platform per boot, shared by every whole module).

### 13.7 Staged object on the shared layer library

fx-svga round 4 gave the layer its kernel build step (one renamed library object, `linuxdrm.o`, linked
once; modules by `combine_module`). `scripts/build_kernel.py` `stage_radeon_kms` now takes main()'s library
(no second copy of the layer) and the kernel's other objects, stages module + owner + radeon2d backend,
and checks every import of the staged object against those objects (a dry run of the link); without a
library (the lane test's kernel tier) it builds the layer itself as before, and the test also runs the
library path. The object is still not linked into `VMM.ELF`: the kernel platform's firmware hook is
`NULL` (fx-svga's `kernel.c`, gpuplat N6), so prepare would refuse every board (`firmware_missing`), and
radeon2d's `driver.c` does not yet call `radeon_kms_backend_configure` (it needs a CPU mapping of the whole
VRAM aperture and the 3D heap for R300+, which radeon2d's R100/R200-only `radeon3d_owner.c` does not
qualify). Linking it is the lead's canonical-build step once those exist (boot-memory audit: the staged
text was 430 KB in round 4).

### 13.8 The microcode in the image (directive item 3)

`assets/firmware/manifest.json` (the image's firmware component list, `build_image.py`
`firmware_payloads`) lists `/System/firmware/R300_cp.bin` and `R420_cp.bin` (byte-identical copies of the
pinned `third_party/linux-firmware/radeon` files: `c3e2184f…24fe5`, `76ca2621…4ca14`, 2048 bytes each), the
radeon section of the linux-firmware WHENCE as `radeon-r300-WHENCE.txt` and the MIT licence as
`radeon-r300-LICENSE.txt`, with a provenance record. T1 (`check_payloads`) reads every payload back from the
built image by size and SHA-256, and `SFC.LST` carries all four; the host checks are
`tests/host/test_image_payloads.py` `test_r300_r420_firmware_delivery` and the lane suite's pins. The flat
names are those the kernel firmware hook will serve for `radeon/R300_cp.bin` and `radeon/R420_cp.bin`
(gpu-platform N6), as radeon2d's R100/R200 path reads `R100_cp.bin` from the FIRMWARE folder.

### 13.9 Evidence (round 5)

Host only (no QEMU has an R300). Every finding has a test that fails with its fix reverted (the revert
runs are recorded in `docs/validation/fx-r300.md`, round 5): the owner's idle stub now refuses a running
CP as radeon2d's proof does; the mapping revoked inside the interrupt handler (bounded in a child); LOST
teardown with work queued (mapping lost: bus mastering first; BUG with the mapping valid: the CP stopped
through it; neither: nothing freed), counting DMA pages freed while the CP ran with bus mastering on; no
heap; a PRESENT whose writer hangs reaching the reset; agpmode 0/4/8. The backend test drives
`kms_owner.c` (host-built kernel file with stubbed framework names) against the real owner, module and
model, including a PRESENT that lands in radeon2d's scanout. Hardware evidence needed as in 12.10.

### 13.10 Decisions requested (round 5)

- **D19** Session granularity. Round 5 runs the CP only inside a session and makes every CS a session (CS
  returns with its work done), so radeon2d keeps 2D acceleration between CS calls without a lend mode.
  Alternative: one session per client lifetime (pipelined CS), which needs radeon2d to stop using the
  engine (CPU drawing) while a 3D client is open. Proposal: per-CS sessions for the beta.
- **D19b** The CiukiOS default `radeon.lockup_timeout` 5000 ms (upstream 10000) and the 1..8000 range,
  so D7 runs before the layer's 10 s hung-wait bound; or fx-gpuplat raises `LINUXDRM_UNBOUNDED_WAIT_MS`
  above a module's lockup timeout plus two check periods and the upstream default returns.
- **D20** (gpuplat) a layer seam to quarantine a bound device from its owner (the module disables its
  action itself now) and a kernel firmware hook (N6) — then radeon2d's `driver.c` wiring and the link.
- Still open: D8-D14, D16, D17, D-G1-D-G9, gpuplat N3/N8.

## 14. Round 6 (2026-11-25)

Directive `docs/directives/fx-r300.md`, "Round 6": (1) radeon2d's `driver.c` configures the r300
backend with the VRAM aperture mapping and the 3D heap for R300+, sized as the ati 6.14.6 DDX and the
radeon module size them, never taking memory from a running 2D owner; (2) everything else that keeps
the staged object out of `VMM.ELF` except the kernel firmware hook (fx-gpuplat N6), listed and
implemented so that the link is one step; (3) R4xx (R420/R423/R430/R480: the X300-X850 AGP/PCIe parts
of the baseline period): the IDs upstream lists, the r300 Gallium family's R400 paths and the module's
r420 units, with host-model tests; (4, lead 09:56) `tests/host/test_display_driver_model.py` on the
integration. Lead decisions applied: D19 (per-CS completion), D19b (5000 ms, refusal above the layer's
bound); D20 is fx-gpuplat's.

Primary sources read for this round (line numbers in the vendored trees): ati 6.14.6 (archive
`aa5286b3…df86bec36`, read from the fx-ddxradeon lane's copy) `radeon_exa.c` 78-91 (`RADEONLog2`),
714-845 (`RADEONSetupMemEXA`), `radeon_driver.c` 1414-1500 (`RADEONInitMemoryMap`), 1790-1828
(`FbMapSize`, `FbSecureSize`), 2185-2232 (EXA chosen with DRI), 3590-3640 (FBTexPercent default 50),
`radeon_accel.c` 1180-1300 (`RADEONSetupMemXAA_DRI`), `radeon_dri.c` 2290-2333 (PCIE GART table),
`radeon_drm.h` 316-317; Linux v6.1.100 `radeon.h` 2491-2511 (`RADEON_MIN_MMIO_SIZE`), `r100.c`
1072-1083 (`r100_gfx_get_rptr`), 1150-1262 (`r100_cp_init`/`_fini`/`_disable`), 2741-2816
(`r100_get_accessible_vram`, `r100_vram_init_sizes`), 3648-3690 (`r100_ring_test`), `r300.c` 474-498
(`r300_mc_init`), 1334-1352 (`r300_mc_program`), 1395-1425 (`r300_startup`), 1470-1480 (`r300_suspend`),
`r420.c` 100-161 (`r420_pipes_init`), 206-345 (CP errata, startup, resume, suspend), `radeon_device.c`
293-305 (`radeon_scratch_get`), 422-425 and 459-515 (`radeon_wb_disable`/`_init`), 567-586
(`radeon_vram_location`), `radeon_fence.c` 816-853 (`radeon_fence_driver_start_ring`), `radeon_ttm.c`
700-727 (`radeon_ttm_init`, `stolen_vga_memory`), `radeon_object.c` 390-414 (`radeon_bo_init`: WC
aperture), `radeon_bios.c` (`radeon_read_bios`), `include/drm/drm_pciids.h`; Mesa 21.3.9
`r300_chipset.c` 170-174, `r300_fs.c` 300-400, `r300_state.c` 905-915, `r300_reg.h` 2153-2172,
`include/pci_ids/r300_pci_ids.h`; Linux `reg_srcs/r300`, `reg_srcs/r420`; CiukiOS `core/vmm.c`
(`MMIO_REGION`..`MMIO_END`, `vmm_reserve_mmio`, `vmm_alias_write_combined`, `vmm_cache_alias_ok`),
`core/mtrr.c` (`mtrr_framebuffer_extend`), `core/registry.c`, `drivers/fbdev.c` (lease flip, capture
and change windows), `render3d_scanout.h`, `radeon2d/{driver.c, engine.c, radeon3d_owner.c,
mesa_platform.c}`, `vmwaresvga/driver.c` (the vmwgfx VRAM hold), `drm/drm.c` (OPEN transaction).

### 14.1 radeon2d's VRAM for the module (item 1)

New radeon2d files: `kms_vram.[ch]` (pure: the plan and the hold over injected kernel ops) and
`kms_host.[ch]` (the kernel side: the ops over the registry, `vmm_*` and the framebuffer MTRR, the ROM
and configuration-space hooks, the backend's host record). `driver.c` calls `radeon_kms_host_start`
after a successful start on an R300/R4xx board (weak; nothing happens until the staged backend is
linked) with its engine, the function, its register window and the VRAM it vouches for
(min(CONFIG_MEMSIZE, the VBE total, the MC window), the value its cursor placement already uses).

**Sizes.** The 2D owner's part is never lent: the scanout of every listed linear mode
(`render3d_scanout_bytes`, the DDX's front buffer, radeon_exa.c 731-741), the page after the current
mode that fbdev flips a lease to (`[page, 2*page)`, fbdev.c `lease_flip`; the DDX's second screen-sized
buffer, 787-802), radeon2d's cursor page (driver.c; the DDX's cursor, 746-764) and every live resource
claim inside VRAM (the registry inventory at hold time). From what remains, the module gets what the
two upstream owners give 3D: its pinned objects (`stolen_vga_memory` 256 KiB, radeon_ttm.c 714-727; the
PCIE GART table, 4 bytes per GPU page of radeon.gartsize, r300.c 144 — the DDX's `FbSecureSize`,
radeon_driver.c 1818-1825 — counted on every board because the bus type is the module's to find), the
DDX's back buffer (screen size) and depth buffer (align(height,16) * align(width,32) * depthCpp,
radeon_exa.c 803-817), and the DDX's texture heap: FBTexPercent 50 % of the rest (radeon_driver.c
3602-3606), rounded down to the 64 texture regions with `RADEONLog2` at least 2^16, at least 512 KiB
else none (radeon_exa.c 819-835). The other half is the DDX's X off-screen memory, i.e. 2D's, and
stays unclaimed. The heap is the free run (between live claims) that gives the largest such heap, the
lowest on a tie. Examples (host test): 64 MiB RV350 at 1024x768x32 with listed modes up to 1280x1024
→ 2D part 6 MiB, heap 6..38 MiB (32 MiB, the D21 cap); 128 MiB R300 → heap from 7.3 MiB, 32 MiB;
64 MiB RV380 at 640x480 → 31.6 MiB (under the cap); a run too small for statics + back + depth →
refused (`no_room`), 3D stays off for that start, 2D untouched.

**The window and decision D21.** The module's `ioremap` of BAR0 returns `bar_map[0]` + offset
(linuxdrm/mem.c `ldrm_ioremap`) for any address inside `[bar, bar + bar_bytes)`, so the lent window
must address BAR0 from offset 0. The kernel's MMIO virtual window is 120 MiB for every device
(`core/vmm.c` `MMIO_REGION` 0xF8000000 .. `MMIO_END` 0xFF800000) and `vmm_reserve_mmio` never frees,
while fbdev, DOS VBE (16 MiB) and every driver reserve from it lazily: mapping a whole 128/256 MiB
aperture is impossible. The hold therefore reserves one virtual range per boot spanning BAR0 offset 0
to the heap's end, maps only the heap in it (write-combined as `radeon_bo_init` maps the aperture,
radeon_object.c 390-400, through `mtrr_framebuffer_extend` + `vmm_alias_write_combined`; otherwise
uncached; refused when `vmm_cache_alias_ok` finds another alias with a different memory type) and
leaves the 2D part below unmapped: a stray access faults instead of reaching another window. The
module's BAR0 length is the window's (its visible VRAM, r100.c 2779-2789; every VRAM object and the
PCIE GART table live in the heap). The heap is capped at `RADEON_KMS_HEAP_MAX` = 32 MiB so the window
(2D part + heap, at most about 40-45 MiB) leaves the DOS window, fbdev's change/capture/flip windows and
device registers room (**decision D21**; alternatives: a layer seam mapping a BAR sub-range,
`bar_map_offset`, so only the heap costs virtual space, or a VA accounting service in `vmm.c`).
A later hold reuses the window and fits its heap inside it.

**Lifetime.** `kms_owner.c` takes the hold at the first OPEN's reserve (`vram_hold`: plan against the
live claims, claim `radeon-kms-3d` in the registry and activate it, map) before the owner's prepare,
and gives it back after the unload (`vram_release`: unmap, then quiesce with the proof that nothing
maps it, release; a failed release quarantines the claim). A refused hold holds nothing (the next OPEN
retries); a module retained after LOST keeps its VRAM for the boot. So the 2D owner's memory is never
taken: the plan avoids its reservations and every live claim, and the registry claim makes the heap
exclusive only while the module exists.

**Register window.** radeon2d mapped radeonfb's 16 KiB of BAR2 (`RADEON_REGSIZE`); upstream reads and
writes every register below `RADEON_MIN_MMIO_SIZE` (64 KiB) directly (radeon.h 2491-2511), so the
module's 3D registers (`R300_GB_TILE_CONFIG` 0x4018, `R400_GB_PIPE_SELECT` 0x402c, ...) would have
fallen outside the lent window into unmapped kernel memory (port.c treats an address outside the window
as another kernel mapping). On R300/R4xx radeon2d now probes, claims and maps the whole 64 KiB BAR2
(`engine.h radeon_register_bytes`); R100/R200 keep 16 KiB.

**MC_FB_LOCATION top.** `r300_mc_program` writes the top too: vram_start + mc_vram_size - 1 with
mc_vram_size = max(max(BAR0 length, CONFIG_APER_SIZE), CONFIG_MEMSIZE or 8 MiB) (r100.c 2790-2816,
the 4 GiB clamp radeon_device.c 572-576); the DDX programs the same (radeon_driver.c 1441-1448).
radeon2d's idle proof refuses any other MC_FB_LOCATION than its admission's. The owner's prepare now
predicts the top and refuses a BIOS top the module would move (`mc_top_moves`, -19, nothing touched).
With the BAR0 length = the window (≤ VRAM) the prediction equals the DDX's value. The host test's
radeon2d idle stub now checks MC_FB_LOCATION as the real proof does.

### 14.2 What kept the staged object out of VMM.ELF (item 2)

| Item | State |
| --- | --- |
| Kernel firmware hook (N6; `linuxdrm/kernel.c` firmware NULL → prepare `firmware_missing`) | fx-gpuplat round 5/6 (excluded by the directive) |
| radeon2d configures the backend (`driver.c` → `kms_host.c`) | done |
| VRAM heap and aperture window for the module (14.1) | done |
| radeon2d's register window covering the module's register file (64 KiB) | done (found this round) |
| Video BIOS for `radeon_get_bios` (the boot VGA shadow at C0000h, `pci_map_rom` of the boot device on Linux; signature and PCI data structure checked: vendor 1002h, display class) | done (`kms_host.c rom`) |
| PCI configuration space: reads of the header, the command register's bus-master bit only for writes (`pci_set_master`) | done (`kms_host.c config`) |
| `write8` (PLL index), the kernel platform (`linuxdrm_kernel_platform`) | done |
| radeon2d's render3d family backend: the KMS backend when selected, else `radeon3d_backend` | done (`family_backend`) |
| radeon2d's stop: backend stop (service, module, VRAM) before its own release, forget after | done |
| MC_FB_LOCATION top unchanged by the module's load | done (14.1) |
| CP restarts per session: upstream's full suspend/resume subset (14.3) | done (found this round) |
| drm.c OPEN: the reserve runs without fbdev's presenter held (round-5 open question) | verified: drm.c 30-35, "the stop holds fbdev's presenter, which an OPEN's reserve takes" |
| Link step | `scripts/build_kernel.py RADEON_KMS_LINK` (False until N6): `main()` appends the staged object; `stage_radeon_kms` dry-runs the link: imports defined by the kernel objects, **no name defined twice** (new), no data/bss object ≥ 16 KiB but upstream's `pciidlist` (19.6 KB, non-const in radeon_drv.c; listed), no FPU/SIMD; the lane test's kernel tier compiles radeon2d and the layer's kernel files and checks both conditions plus that every weak reference of radeon2d into the module is defined by it |
| Boot-memory audit of the linked image (`check_boot_memory`) | lead's canonical build with the switch on: the staged object is 270 KB text, 28 KB data, 16.5 KB bss on the shared layer library |
| Durable attempt marker around the first module load per boot (DM8, as radeon3d_owner.c's `bg_marker`) | not done: proposal D23 below (the load runs on the OPEN path, not in a worker) |

### 14.3 The CP park/unpark pair, completed (found by the R4xx tests)

Round 5 stopped and restarted the CP with `r100_cp_disable`/`r100_cp_init` only. Upstream's
suspend/resume pair also carries the write-back page: suspend runs `radeon_wb_disable` (r300.c 1473,
r420.c 344); resume runs `radeon_wb_init`, which clears the page (radeon_device.c 494), and
`radeon_fence_driver_start_ring`, which rewrites the last fence value and takes its scratch register
again (radeon_fence.c 816-853), before `r100_cp_init` (r300.c 1402-1410, r420.c 267-275). Without the
clear, the CP's write-back copy of the ring read pointer keeps the previous session's value after
`r100_cp_init` forces the hardware pointer to 0 (r100.c 1188-1192; the CP refreshes the copy per fetched
block, 1151-1153), `radeon_ring_free_size` reads that copy (`r100_gfx_get_rptr`, 1072-1083), and the
ring lock fails: in the host model the third restart of an RV350 failed and the owner went LOST
(`cp_restart_failed`). Park is now `[r420_cp_errata_fini] r100_cp_disable radeon_wb_disable`, unpark
`radeon_wb_init radeon_fence_driver_start_ring r100_cp_init [r420_cp_errata_init]`; nine restarts per
family pass. GART and the interrupt handler stay up between sessions (upstream's suspend disables them
for a sleeping device). On R420/R423/RV410 (`r420_asic`) the bracketed errata pair is upstream's
(r420.c 206-240, 287-292, 339-343: a RESYNC queued at every CP start, caught and its scratch register
freed at every stop); the two functions are static, reached through a forced first line of the
unchanged `r420.c` (`include/ciuki_radeon_kms_r420.h`, PATCHES.md round 6).

### 14.4 R4xx (item 3)

- IDs: Linux v6.1.100 `drm_pciids.h` lists 15 CHIP_R420, 22 CHIP_R423 and 12 CHIP_RV410 IDs (the
  X800/X850/X700 parts, X800 XL/X850 included by D1); Mesa 21.3.9 names every one of them R420, R423,
  R430, R480, R481 or RV410, all `is_r400` (r300_chipset.c 170), and lists no R400 ID Linux lacks; the
  44 R3xx IDs (X300-X600 are Linux CHIP_RV380) are R300-class for Mesa; radeon2d's 16 native R4XX IDs
  are inside the Linux list. Checked by `test_radeon_kms.py r4xx_ids`.
- Module r420 units on the model: bring-up of R420 AGP (COMBIOS), R423 and RV410 PCIe (ATOM) with
  `R420_cp.bin` and `r420_pipes_init` (4 pipes from R400_GB_PIPE_SELECT), GEM, and now the CP between
  sessions with the r420 errata pair on 0x4A49, 0x5549, 0x5E4B, 0x554D (X800 XL) and 0x5D4D (X850 XT
  PE): one RESYNC per restart and one DSTCACHE finish per stop, always the same scratch register; none
  on R300/RV350/RV380.
- The r300 Gallium family's R400 paths: the same scene recorded on R420 0x4A49 (four GB pipes as the
  kernel answers) takes the R400 fragment shader path (`R400_US_CODE_EXT` once per shader,
  `R400_US_CODE_BANK` per bank and reset: r300_fs.c 331-336, 347-349, 388-391): fixture
  `tests/host/radeon_kms_r420_triangle.cs` (560 dwords against RV350's 544), recorded byte-equal by
  `test_gallium_r300.py`. Replayed on the R420 board it passes `r300_cs_parse` with the r420 register
  table and renders the 256-pixel triangle; on an R350 board the same stream is refused (-EINVAL:
  0x46B8/0x46BC are in `reg_srcs/r420` only) before anything reaches the CP. The 3D model accepts the
  R400 registers at bank 0 without R390 mode and reports R390 mode as unsupported.

### 14.5 The display model test (item 4)

`test_integrated_nomination_tables` requires every `drivers/video` source in the build graph:
`stage_radeon_kms` now names the owner and radeon2d's backend as source lists (`owner_sources`,
`backend_sources`) and `build_kernel.py`'s radeon2d list has `kms_vram.c` and `kms_host.c`.
`test_attempt_files_cover_every_driver` preprocesses every source with the include path the build uses:
a `radeon_kms` branch (as fx-svga's `linuxdrm` one) gives the recipe's units its flags and include path
(with generated register tables) and `owner.c` the owner's (`build.py owner_includes`, which the stage
step uses too).

### 14.6 Evidence (round 6) and decisions requested

Host only. Fails-before (each fix reverted alone, the host tier run, sources restored): the r420 errata
pair (43 failing checks: one RESYNC at load only), the write-back pair (30: RV350 restarts fail from
the third), the MC top check (1: prepare admits a moving top). Hardware evidence still needed: the
boards of section 7 (CP restart per session, interrupts, reset, PRESENT on a live desktop), the WC
window on real MTRRs, the shadow ROM of each OEM board, tester logs of the `[3d] radeon-kms vram` line.

- **D21** the 32 MiB heap cap and the window spanning BAR0 offset 0 to the heap's end, or a layer seam
  for a BAR sub-range mapping (fx-gpuplat) so only the heap costs virtual space.
- **D22** the DDX's 50 % texture share: keep (the other half stays 2D's, unclaimed: future off-screen
  2D, fbdev flips) or give the module everything but the 2D part, up to the cap.
- **D23** a durable attempt marker (DM8) around the first module load per boot, as the R100/R200
  qualification writes one; needs a worker-context point before the OPEN path's load.
- Still open: D8-D14, D16, D17, D20 (fx-gpuplat), D-G1-D-G9, gpuplat N3/N8; the link switch after N6.

## 15. Round 7 (2026-11-25)

Directive `docs/directives/fx-r300.md`, "Round 7" (owner decisions of 14:35): AGP returns to the upstream
default once fx-gpuplat's re-bind fix (N8, `linuxdrm/patches/0001-ttm-agp-rebind-after-unbind.patch`) is on
the integration, and the other three round-4/5/6 limits follow upstream: the whole VRAM aperture as the ati
6.14.6 DDX and the radeon module map it (D21 and D22 replaced), PRESENT by the GPU blit as Mesa r300 does it
(D18 replaced), command streams pipelined as Linux radeon runs them (D19 replaced); plus the D23 marker.

Primary sources read for this round (line numbers in the vendored or pinned trees): Linux v6.1.100
`radeon_drv.c` 150 and 193-194 (`radeon_agpmode = -1`, "AGP Mode (-1 == PCI)"), `radeon_device.c`
1136-1152 (`radeon_check_arguments`: -1, 0, 1, 2, 4, 8, else 0), 1342-1344 (agpmode -1 →
`radeon_agp_disable`), `radeon_agp.c` 245-330 (`radeon_agp_init`: the chip's `AGP_STATUS` for families up to
RV350, the default mode, "Illegal AGP Mode"), `ttm/ttm_agp_backend.c` 50-130 with patch 0001, `radeon_ttm.c`
268-320 (`radeon_ttm_io_mem_reserve`: VRAM `is_iomem`, `ttm_write_combined`, the visible-VRAM check) and 700-727,
`radeon_object.c` 80-125 and 390-414 (`radeon_bo_init`: `arch_phys_wc_add` over the whole aperture),
`r100.c` 2741-2816 (`r100_get_accessible_vram`, `r100_vram_init_sizes`), `ttm/ttm_bo_util.c`
(`ttm_bo_ioremap`, `ttm_kmap_iter_linear_io_init`: ioremap of only the object's range), `radeon_gem.c` 94-141
(`radeon_gem_object_create`: object functions, pid), 279-291, `radeon_cs.c` (relocation write domains →
`DMA_RESV_USAGE_WRITE` fences), `drm_gem.c` (`drm_gem_flink_ioctl`, `drm_gem_open_ioctl`,
`drm_gem_object_handle_free` dropping the name with the last handle), `drm_auth.c` (`drm_master_open`: the
first primary client is the authenticated master); ati 6.14.6 `radeon_driver.c` 475-500 (`RADEONMapFB`),
1414-1470 (`RADEONInitMemoryMap`), 1740-1795 (`FbMapSize`: the VRAM cropped to the accessible VRAM and the
BAR); Mesa 21.3.9 `winsys/radeon/drm/radeon_drm_bo.c` 1204-1273 (`radeon_winsys_bo_from_handle`: only
`WINSYS_HANDLE_TYPE_SHARED` = `GEM_OPEN` and `_FD` = PRIME), `frontends/dri/dri2.c` 529-578, 691-719,
882-883, 939-960 and `dri_drawable.c` 344-380 (the DRI2 front buffer imported by name, the back→front GPU
blit), `r300_blit.c`/`r300_texture.c` (the fork's notes); CiukiOS `mesa-drm-port.md` L.8.1 and L.9.3 (the DRI1
owners' claim, park, resume, poll and release), `radeon2d/mesa_platform.c` (`section_enter`/`section_leave`/
`poll`), `drivers/fbdev.c` 2391-2419 (`fbdev_render3d_park`, `_park_screen`, `_resume`), `core/vmm.c` 12-17
and 286-400 (the 120 MiB MMIO window), `attempt.c` 632-672 (`display_attempt_session`); Microsoft Windows 98
Resource Kit, chapter 27, "Using Automatic Skip Driver Agent" (`build/rskt/wrkc27_2.htm` 871-886: "After two
failed attempts to load, ASD disables the device driver").

### 15.1 Merge

`git merge --no-commit --no-ff wt/beta-img53L` (fx-gpuplat round 5, fx-integfix2, audio/network lanes) merged
without a conflict. fx-gpuplat had already moved this lane's files at its merge (gpu-platform-complete.md 14.3
and 14.13): `drm_gem_ttm_helper.c` compiled once by the layer (this lane's `HELPER_UNITS` empty), the
`agp_copy_info` interposition gone (D17), the layer's `struct pci_dev`, `drm_mode_config_init` at load. One
test expectation followed: the module no longer imports `ttm_bo_mmap_obj` itself (the layer's
`drm_gem_ttm_mmap` does). The merge stays unstaged in the index (no `git add`).

### 15.2 AGP: radeon.agpmode as Linux (D15 replaced)

The v6.1.100 default is **-1** (`radeon_drv.c` 150, "AGP Mode (-1 == PCI)"): an AGP board runs the PCI GART
unless agpmode is set (`radeon_device.c` 1342). gpu-platform-complete.md 14.4 calls the upstream default
"AGP"; the pinned source says otherwise, so the default stays -1 and every value Linux takes is admitted again:
the round-5 refusals of 0/4/8 at load and in the owner's prepare are gone; `radeon_check_arguments` turns an
invalid value into 0 with its warning, `radeon_agp_init` picks the bridge's mode for 0 and refuses a rate the
bridge lacks ("Illegal AGP Mode", the default mode). Host evidence (the i845 AGP 2.0 bridge seam; the model's
`AGP_STATUS` now reports the chip's 4x/2x/1x status): agpmode 4, 8 and 0 run the AGP GART (4x enabled), the
ring, IB pool and a client's object reach their pages through the GATT, and an object moved TT → SYSTEM → TT
(`radeon_bo_move` → `radeon_ttm_tt_unbind` → `ttm_agp_unbind` keeps its `agp_memory`; the next CS's validation
→ `ttm_agp_bind`) is bound again with its pages and seen by the CP (3 of 3 modes). With patch 0001 reverted the
re-bind check fails (the GATT entries stay 0).

### 15.3 The whole VRAM aperture (D21, D22 replaced)

- **Heap.** radeon2d's part is unchanged (every listed mode's scanout, the lease flip page, the cursor page,
  live claims); the 3D heap is now **everything else**: the largest free run (the lower one on a tie), no
  32 MiB cap, no 50 % FBTexPercent share. It must still hold the module's pinned VRAM plus one back and one
  depth buffer of the mode (else 3D stays off, `no_room`). Examples (host): 64 MiB RV350 at 1024x768x32 → heap
  6 MiB .. 64 MiB - 4 KiB; X800 256 MiB at 1280x1024 → 246 MiB.
- **Aperture.** The module's BAR0 length is the whole VRAM radeon2d vouches for, the DDX's `FbMapSize`
  (CONFIG_MEMSIZE cropped to the accessible VRAM and the PCI BAR, radeon_driver.c 1752-1795): upstream
  `r100_vram_init_sizes` makes it the visible VRAM, so every VRAM object is CPU-reachable for the module, and
  the MC top it programs is max(VRAM, CONFIG_APER_SIZE, CONFIG_MEMSIZE), the DDX's `RADEONInitMemoryMap`
  value (prepare's `mc_top_moves` check unchanged). Passing the PCI BAR length instead (128 or 256 MiB on
  boards with two apertures) would move MC_FB_LOCATION's top on such boards and lose radeon2d's engine.
- **CPU mappings on demand.** The kernel cannot map a 128-256 MiB aperture whole: every device shares one
  120 MiB MMIO virtual window (`core/vmm.c` 16-17), and Linux on i386 has the same bound (its vmalloc space),
  which is why radeon never maps the aperture whole either: TTM ioremaps exactly the object it needs
  (`ttm_bo_ioremap`, `ttm_kmap_iter_linear_io_init`), `radeon_bo_init` only adds the WC MTRR over the
  aperture. CiukiOS does the same: the layer's `ioremap` of a BAR the owner does not map whole calls the
  owner's new `io_map`/`io_unmap` (appended to `struct linuxdrm_owner`, linuxdrm.h; amendment listed for
  fx-gpuplat), and radeon2d maps the range in its **io window**: one kernel virtual range per boot
  (`RADEON_KMS_IO_WINDOW` = 32 MiB, at most the VRAM; decision D24 below), page runs first fit, each followed
  by an unmapped guard page, write-combined where the framebuffer MTRR covers the range (extended as
  `radeon_bo_init`'s `arch_phys_wc_add`), else uncached, never weaker than asked (an uncached request stays
  uncached), 16 live mappings (the layer's `LDRM_MAX_IOMAPS`), freed at `iounmap`; the heap's claim is
  released only with no live mapping. The VRAM PRESENT source uses the object's own `radeon_bo_kmap`.
- Host evidence: `radeon_kms_vram_test.c` (sizes, runs, refusals, io allocation, guard pages, WC/UC, window
  full, slot limit) and the backend test on an RV380 PCIe board whose model VRAM is a shared memory object:
  the io window maps real aliases of it, the PCIE GART table is written through an on-demand WC mapping, a
  VRAM object moved to GTT while the CP is stopped is copied (`ttm_bo_move_memcpy`) through a mapping of only
  that object, every mapping ends with the module. With the hook removed the PCIe load fails.

### 15.4 Command streams pipelined (D19 replaced)

Linux radeon returns from `DRM_IOCTL_RADEON_CS` once the IB is scheduled; completion is the fences'. Round 5
made every CS one session that drained and stopped the CP before radeon2d got its engine back. Round 7 runs
the DRI1 owners' claim rules (`mesa-drm-port.md` L.8.1, `radeon2d/mesa_platform.c`):
- the first request after a release enters radeon2d's presenter section, proves the 2D engine idle, saves its
  registers and starts the CP (`r100_cp_init` with the write-back and fence pair of 14.3): the CP is
  **retained**;
- the request's end **parks** the claim with the CP still running the queued work
  (`fbdev_render3d_park_screen(true)` + `fbdev_render3d_park`: the presenter is free, radeon2d's 2D stays
  refused by the claim); the next request **resumes** it (`fbdev_render3d_resume`) without a CP restart; a
  claim fbdev no longer holds parked is entered afresh;
- the **release** (fences drained with the D7 policy, `r100_cp_disable` + `radeon_wb_disable`, 2D registers
  back, idle proved) runs from the display worker's poll after `RADEON_KMS_HOLD_US` = 20 ms without a request
  (radeon2d's `RADEON_MESA_HOLD_US`) or at once for a pending mode change (`fbdev_change_pending`), at the end
  of a request when a mode change already waits, before the CPU PRESENT fallback, and before the unload. The
  poll reaches the owner through a new optional `poll` hook of `struct linuxdrm_ciuki_owner` (adapter.h,
  called by `ld_poll` before the layer's own polled progress; amendment listed for fx-gpuplat);
- radeon2d's own requests and the 3D client therefore share the engine through the claim exactly as the
  R100/R200 DRI1 transport does; the owner's per-CS path stays for hosts without park hooks.
Host evidence (backend test): the CS returns with the CP running and the claim parked, three CS with one CP
start, the poll releases only after the hold, a pending mode change releases at the request's end or at the
next poll, a refused resume re-enters, the CPU PRESENT releases first (radeon2d's real idle proof refuses a
running CP). With the hooks nulled the checks fail.

### 15.5 PRESENT by the GPU blit (D18 replaced)

Mesa r300 never copies a frame with the CPU on Linux: under DRI2 the X server names the front buffer and the
client's swap or front flush is a GPU blit into it (`dri2.c` 529-578, 939-960; `dri_drawable.c` 344-380:
`pipe->blit` back → front), imported by name (`radeon_winsys_bo_from_handle`, `WINSYS_HANDLE_TYPE_SHARED` →
`DRM_IOCTL_GEM_OPEN`; the winsys takes no other handle type but PRIME). CiukiOS gives the same pieces:
- **The scanout object.** At load the VRAM below the heap is split: radeon2d's current scanout at offset 0
  (pitch × height, page rounded) becomes one pinned *device-type* object (`radeon_bo_create` with
  `kernel=false`, made a GEM object with `radeon_gem_object_funcs` and the pid as
  `radeon_gem_object_create` does; not listed in `rdev->gem.objects`, whose `radeon_gem_fini` would free it
  first), the rest stays a pinned kernel object. Its creation reference is the module's, dropped at the range
  manager's fini (with any name left).
- **The name.** A whole-mode OPEN's layout (QUERY and smaller clients get none) names the object as
  `drm_gem_flink_ioctl` does (`idr_alloc` in `object_name_idr`) and reports `ciuki_drm_info.front` = the name,
  `color_pitch` = its pitch; `sdk/mesa/device.c` passes both to the Gallium display. The name goes with the
  last client handle (`drm_gem_object_handle_free`) and is made again by the next whole-mode layout.
- **The layer's name rule (gpuplat N5).** The layer refused `GEM_FLINK`/`GEM_OPEN` for every module. Proposed
  rule, implemented as an appended optional `struct linuxdrm_module.name_open`: clients never create names
  (`GEM_FLINK` stays `-EOPNOTSUPP`); a `GEM_OPEN` reaches upstream `drm_gem_open_ioctl` (still `DRM_AUTH`: the
  primary minor's master) only when the module admits that name for that file. radeon admits only the scanout
  object's name and only from the file opened right after the layout that named it (the driver's `.open`
  wrapper records the grant, `.postclose` drops it); everything else `-EACCES`.
- **The client** (fork; `build/codex/r300-gallium-notes.md` round 7): `sdk/gallium/r300.c` imports the name
  once per screen, then each present is `pipe->blit` into it, a flush and the fence wait, with no
  `CIUKI_DRM_IOCTL_PRESENT`. Mesa's own CPU path stays the fallback (no name, a size or pitch the import
  refuses, an unsupported format): blit into a linear GTT object + `CIUKI_DRM_IOCTL_PRESENT`, which the
  adapter (fx-gpuplat round 5: it answers every type-`'C'` request itself) gives the owner's new `present_bo`:
  release a retained CP, then the module's `radeon_kms_present` (the writers' wait with D7, rows through the
  object's pages or its own kmap) and radeon2d's copy. The module's round-4 PRESENT ioctl is gone (unreachable
  since the adapter answers `'C'`).
- **Ordering with the shell.** A CS that leaves write fences on the scanout object is waited for before it
  returns (bounded beyond the lockup timeout, D7 on expiry): a parked claim never has scanout writes queued,
  so `fbdev_render3d_park_screen(true)` is true and the shell's CPU presents and pointer may pass the claim
  (L.8.1's "PRESENT waits for its own swap").
Host evidence: the recorded Mesa stream (`tests/host/radeon_kms_r300_present_gpu.cs`, sha256 `634a2ac8…`:
the triangle, then util_blitter's copy into handle 6 opened by name) replayed by a primary-minor client after
a whole-mode layout: `GEM_OPEN` admitted, `r300_cs_parse` accepts both CS, the scanout relocated at VRAM
offset 0 (`RB3D_COLOROFFSET0`), the CP model running asynchronously, the CS returns only after the scanout
write completed (one GPU present, one wait, claim parked afterwards); the scanout object cannot be mapped (D3,
pinned VRAM) nor be a CPU PRESENT source; a second client is refused `GEM_OPEN`; QUERY/smaller layouts get no
name. The blitted pixels are not checked: the 3D model has no texture sampling (12.6). Without the wait or
the name rule the replay checks fail.

### 15.6 D23: the attempt marker of the module's first lifetime

`kms_owner.c` begins a durable attempt (`display_attempt_session`, key `3d-r300kms`, file
`accel-3d-r300kms-1002-<device>.cfg`, fx-glacc's ASD record and two-failure rule, as fx-savagefam's D3) before
the module's first load per boot, under a bounded background VFS request on the store radeon2d's
`attempt_begin` binds; it ends it after the clean unload or a bounded load refusal (no hang). A hang during
the load or the module's first lifetime (CP bring-up, BIOS tables, ring tests, first rendering) leaves the
marker: the next boot runs 3D in software once; a second unfinished attempt holds 3D off until the user's
retry (Windows 98 Resource Kit ch. 27). An earlier boot's attempt or a storage failure keeps 3D off for the
boot before anything is touched (fail closed); a lost module keeps its marker. radeon2d declares the file as
a 3D-only attempt (`attempt_3d_mask` bits 1 and 2) and reports `attempt_retained` while 2D runs.

### 15.7 Evidence (round 7) and decisions requested

Host only (no QEMU device emulates an R300). Each fix reverted alone fails the lane suite
(`docs/validation/fx-r300.md` round 7): the N8 re-bind (3 failing checks), the io map hook (13), the park
hooks (10), the scanout wait (4), the name rule (7), the marker (55). Hardware evidence still needed: AGP 4x/8x
GART and re-binds on real bridges, the io window's WC mappings on real MTRRs and its peak use, the pipelined
CS under a game with the pointer moving and a mode change mid-game, the GPU present on a live scanout, the
D23 marker after a real hang (tester logs: `[3d] radeon-kms attempt`, `[3d] radeon-kms vram`).

- **D24** the io window size: 32 MiB of kernel virtual space per boot (the largest single object the module
  maps at once is a VRAM object moved by CPU while the CP is stopped, or a VRAM PRESENT source); larger
  objects then fail their CPU move boundedly (`-ENOMEM`). Alternative: a freeable kernel `ioremap` service in
  `core/vmm.c` sharing the 64 MiB vmap region.
- **D25** (fx-gpuplat N5) the name rule above (`linuxdrm_module.name_open`), and the two appended optional
  hooks `linuxdrm_owner.io_map/io_unmap` and `linuxdrm_ciuki_owner.poll`.
- **D26** (fx-gpuplat) `sdk/gallium/frontend.c display_valid`: the fork admitted a buffer-object family's
  display without process memory (device present, 16/32-bit colour); without it no Gallium hardware family
  could get a drawing context on CiukiOS.
- Still open: D8-D14, D16/D17 closed by gpuplat round 5, D20 (fx-gpuplat), D-G1-D-G9, the link switch after N6.

## 16. Round 8 (2026-11-25)

Directive `docs/directives/fx-r300.md`, "Round 8" (owner decision of 15:32): AGP on by default, CiukiOS
`radeon.agpmode=0` (the highest AGP mode detected), a deliberate difference from Linux 6.1's -1, falling back
to the PCI GART through upstream's own paths when AGP fails; lead decisions D24 (a general freeable
ioremap/iounmap as Linux has instead of the fixed 32 MiB io window, in the layer when fx-gpuplat's layer does
not provide one) and D25/D26 (this lane's layer additions stay as listed layer changes).

Primary sources read for this round (lines in the vendored trees): Linux v6.1.100 `radeon_drv.c` 150
(`radeon_agpmode = -1`) and 193 ("AGP Mode (-1 == PCI)"); `radeon_agp.c` 36-128 (`radeon_agpmode_quirk_list`), 130-217
(`radeon_agp_head_init/acquire/release/enable/info`), 220-352 (`radeon_agp_init`: aperture below 32 MiB refused,
the chip's `AGP_STATUS` ORed with the v3 bit and ANDed with the bridge's status up to RV350, the bridge's
status alone after it, 8x/4x on AGP 3.0, 4x/2x/1x on AGP 2.0, the quirk list, "Illegal AGP Mode", fast writes
off, `GTT` = the aperture); `radeon_asic.c` 155-178 (`radeon_agp_disable`: PCI for R300/R350/RV350/R420,
PCIE for RV380/RV410/R423); `radeon_device.c` 1136-1152 (`radeon_check_arguments`), 1342-1344 (-1 →
PCI GART before init) and 1443-1453 (acceleration failed on AGP: `radeon_asic_reset`, `radeon_fini`,
`radeon_agp_disable`, `radeon_init` again); `r300.c` 1502-1592 and `r420.c` 377-470 (`r300_init`/
`r420_init`: a failed `radeon_agp_init` → `radeon_agp_disable`; a failed `r300_startup` frees the GART and
`radeon_agp_fini`s the bridge); `radeon_reg.h` 114-122 (`RADEON_AGP_STATUS` bits); `radeon_ttm.c` 268-320
(`is_iomem = !cant_use_aperture` for AGP TT). Linux v6.1.100 `arch/x86/mm/ioremap.c` (`__ioremap_caller`:
RAM refused, `memtype_reserve`, `get_vm_area_caller`, `ioremap_page_range`; `iounmap`: `free_vm_area`),
`arch/x86/mm/pat/memtype.c` (`memtype_reserve`, `is_new_memtype_allowed`: a write-combining request may get
UC-/UC, never write-back), `arch/x86/kernel/cpu/mtrr/mtrr.c` (`arch_phys_wc_add`: no MTRR when PAT is
enabled), `mm/vmalloc.c` (one vmalloc space for vmap and ioremap); Intel SDM Vol. 3A 4.10.4 (INVLPG after a
present entry is removed), Table 12-7 (MTRR WC with PAT WB gives WC; PAT WC gives WC under MTRR UC); Linux
v6.1.100 `drivers/char/agp/backend.c` (`agp_backend_acquire`, `agp_copy_info`) and `generic.c`
(`agp_allocate_memory` user types); CiukiOS `drivers/agp/linux_port.c` 616-660 (`ciuki_agp_bringup`: one
attempt per boot, the requester's AGP capability, the Intel/NVIDIA/VIA chipset drivers), 700-760
(`ciuki_agp_drm_*`), 835-905 (`ciuki_agp_user_*`, `ciuki_agp_flush`), 946-960 (`ciuki_agp_set_master`),
`s3savage/savage3d_owner.c` 2440-2500 (the Savage client's bring-up order), `linuxdrm/irq_kernel.c` 159-177
(the active device's owner function in the PCI registry), `core/vmm.c` 286-400 and 495-612 (the MMIO window,
the vmap region and its bitmap, `vmm_cache_alias_ok`).

### 16.1 Merge

`git merge --no-commit --no-ff wt/beta-img53L` (fx-gpuplat round 6: firmware hook N6, IRQ seam, BAR sizing,
PAT for AGP/TT pages N7, owner quarantine D20, VRAM client mappings; fx-savagefam round 3; fx-peimage)
conflicted in three files, resolved with the layer's version where it owns the code and this lane's additions
kept: `linuxdrm/mem.c` (the layer's `kept_wb` counter beside this lane's per-mapping ownership flag),
`gpu-platform-complete.md` (this lane's round-7 note (i)-(m) at the end of section 15, the layer's new
section 16 after it), `tests/host/test_radeon_kms.py` (one comment of the shared-name list). Not staged; the
lead commits. Every lane suite passed on the merged tree before any round-8 change.

### 16.2 D24: a freeable kernel ioremap (no fixed io window)

fx-gpuplat's layer round 6 has no general ioremap (its `ldrm_ioremap` maps only inside an owner's whole-BAR
mapping), so D24 is implemented as listed layer changes:

- **Kernel** (`core/vmm.c`, `include/ciuki/mm.h`): `vmm_ioremap(phys, bytes, mode, *applied)` and
  `vmm_iounmap(addr, bytes)`, Linux's `ioremap_wc`/`ioremap_uc`/`iounmap` for device memory in the 64 MiB
  vmap region that `vmm_vmap` already uses (one virtual space for both, as Linux's vmalloc space), each
  mapping followed by an unmapped guard page, the range given back at `vmm_iounmap` (INVLPG per page). RAM of
  the direct map and write-back requests are refused (`__ioremap_caller` refuses RAM). The PTE type follows
  Linux's memtype rule for an existing alias: the first candidate every existing kernel alias of the frames
  already has (`vmm_cache_alias_ok`, never a mixed alias). For write-combining: PAT index 0 when the
  framebuffer's WC MTRR covers the whole range (the type of fbdev's own framebuffer alias), then
  `vmm_cache_pte(VMM_CACHE_WC)` (PAT WC; UC- without PAT), then UC (allowed for a WC request,
  `is_new_memtype_allowed`); for uncached: UC only. `*applied` reports the effective type. Stats
  `ioremap_pages`, `ioremap_refused` appended to `struct vmm_cache_stats`.
- **Layer** (`linuxdrm/linuxdrm.h`, `mem.c`, `kernel.c`, `kernel.h`): `struct linuxdrm_platform` gains the
  optional `ioremap(ctx, bus, bytes, caching, *applied)`/`iounmap(ctx, addr, bytes)` (appended); the kernel
  platform implements them with `vmm_ioremap`/`vmm_iounmap` (WC or UC, a cached request refused);
  `ldrm_ioremap` of a range inside one of the owner's BARs uses, in order, the owner's whole-BAR mapping, the
  owner's `io_map` (round 7, D25), then the platform's ioremap; each iomap slot remembers which, and
  `ldrm_iounmap` gives the mapping back the same way. Still only inside the owner's BARs.
- **radeon2d** (`kms_vram.c/.h`, `kms_host.c/.h`): the boot-long 32 MiB io window, its page bitmap and
  `RADEON_KMS_IO_WINDOW` are gone; `radeon_kms_io_map` keeps the hold's checks (inside the aperture, 16 live
  mappings, never a weaker type than asked) and the owner's count of live mappings (the heap claim is
  released only with none), and each mapping is the kernel's `vmm_ioremap`. Without PAT, the framebuffer MTRR
  still grows over the range first (Linux's `arch_phys_wc_add` adds an MTRR only when PAT is off); with PAT,
  PAT WC. The boot record `[3d] radeon-kms vram` reports `io_maps` and `io_peak_pages` instead of the window.
- Effect: an object larger than 32 MiB can now be CPU-copied while the CP is stopped, bounded only by the
  vmap region's free space (shared with TTM's vmaps); refusals stay bounded (`NULL` → `-ENOMEM`).
- Host evidence: `kernel_pde_test.c` (WC by PAT, PAT 0 under the framebuffer MTRR, UC- without PAT, UC, a WC
  request on a UC alias gets UC, a UC request on a WC alias refused, RAM/WB/0/past-4-GiB/too-large refused,
  guard page, freed and reused, shared with vmap); `linuxdrm_kernel_test.c` (the platform hooks);
  `linuxdrm_round3_test.c` (an owner BAR without `bar_map` or `io_map` mapped through the platform, WC and UC,
  cached refused); `radeon_kms_vram_test.c` (a 40 MiB object mapped and given back, refusals);
  `radeon_kms_cp_test.c` backend VRAM tier (RV380 PCIe: the PCIE GART table and a VRAM object copy through
  on-demand aliases of the model VRAM, a second OPEN maps again).

### 16.3 The kernel platform's AGP seam (`linuxdrm/agp_kernel.c`)

The kernel platform's `agp` was NULL ("the first AGP module lane wires the agpgart seam", kernel.h), so on
hardware every AGP board would have taken the PCI GART whatever agpmode said. This lane wires it (listed layer
change, `agp_kernel.c/.h`, `kernel.c`, `scripts/build_kernel.py` unit list) as gpu-platform-complete.md 12.4
specifies: `acquire/release/info/enable` = `ciuki_agp_drm_*` (the ownership a classic DRI1 user shares: the
second acquirer gets `-EBUSY` and radeon takes the PCI GART), `alloc/bind/unbind/free` = `ciuki_agp_user_*`,
`flush` = `ciuki_agp_flush`. The bridge is brought up at the first request of a whole module (radeon's
`radeon_agp_head_init` → `agp_find_bridge` → `info`), with the active device's owner function from the PCI
registry as the requester (as irq_kernel.c's default route finds it), then `ciuki_agp_set_master` (Linux's
driver load: `pci_enable_device`, upstream bridges first, `pci_set_master`), as savage3d_owner.c does for its
client. A failed bring-up (no chipset driver for the host bridge, a requester without the AGP capability, no
port linked) is never retried and answers `-ENODEV`, so radeon takes the PCI GART; the record is
`[linuxdrm] agp seam: ...`. `cant_use_aperture` is 1: CiukiOS reaches TT pages through the kernel's linear
map (WC through PAT, N7), never the aperture (the layer's ioremap stays inside the owner's BARs; with 0,
radeon would map the aperture, be refused and fall back, 16.4 case 6). Only modules that declare
`LINUXDRM_SVC_AGP` reach it (radeon; vmwgfx does not). Host evidence: `linuxdrm_agp_kernel_test.c` (no request
before a module is bound, the bring-up for the owner function once, `pci_set_master`, the info translation,
`-EBUSY` when held, every user-memory call passed through; a second process: a refused bring-up answers
`-ENODEV` for every request with no retry).

The display3d.cfg `agp=` switch (default 0, the Savage client's, `system_agp_switch`) does not gate this seam:
the owner's decision makes AGP the default for the R300/R4xx module, and that switch's default would turn it
off. Whether a user switch should also cover the whole-module seam is decision D27 below.

### 16.4 AGP on by default (owner decision 2026-11-25 15:32)

- `radeon_kms_default_params` gives `agpmode = RADEON_KMS_AGPMODE_DEFAULT` (0). No upstream file changes: the
  value reaches upstream's `radeon_agpmode` the way `radeon.agpmode=0` on the Linux command line would.
- The quirk list needs the function's subsystem IDs: `struct radeon_kms_identity` gains
  `subsystem_vendor/device` (appended), filled by radeon2d (`pci_func.sub_vendor/sub_device` → backend host →
  owner host → identity → `linuxdrm_owner` → `pdev->subsystem_*`); before this round they were 0 and no quirk
  could match.
- `struct radeon_kms_status` gains `gart` (`RADEON_KMS_GART_AGP/PCI/PCIE`), `agp_rate` and
  `agp_command` (appended); the load records `[3d] radeon-kms gart=<agp|pci|pcie> agpmode=<n> rate=<n>x
  bridge_mode=0x<mode> accel=<0|1>` after upstream's own lines ("AGP mode requested", "Forcing AGP to PCI
  mode", "Illegal AGP Mode").
- Mode selection, host evidence (`radeon_kms_cp_test.c` `test_agp_default`, 11 cases, each loaded to an
  AGP GART with acceleration on, the ring in the aperture): R350 on an i845 AGP 2.0 4x bridge → 4x
  (`0x1f000204`); on an AGP 3.0 8x bridge → 8x (`0x1f00020a`); on an AGP 3.0 4x-only bridge → 4x
  (`0x1f000209`); RV350 whose `AGP_STATUS` offers 2x on a 4x bridge → 2x; a 1x-only bridge → 1x; R420 (after
  RV350: the bridge's status only, the chip register not read) → 8x; RV350 AR 0x4152 subsystem 1458:4038 on an
  Intel E7505 (quirk "Needs AGPMode 4", deb #515326) → 4x, the same board with another subsystem → 8x;
  explicit 2 → 2x, explicit 4 on AGP 3.0 → 4x, explicit 8 on AGP 2.0 → "Illegal", 4x.
- Fallbacks to the PCI (or PCIE) GART, all upstream paths, host evidence (`test_agp_default`): (1) no bridge
  (the seam answers `-ENODEV`): no head, `radeon_agp_init` `-ENODEV`, `r300_init` → `radeon_agp_disable`;
  (2) the bridge held by another user (a classic DRI1 owner): `agp_backend_acquire` NULL, `-ENODEV`, PCI GART,
  the other user's bridge untouched; (3) a 16 MiB aperture: "AGP aperture too small", `-EINVAL`, PCI GART,
  bridge released; (4) AGP enabled but dead underneath (the GATT never translates: the CP cannot fetch its
  ring): the ring test fails, `r300_startup` turns acceleration off and releases the bridge, and
  `radeon_device_init` resets, finishes and re-initialises with `radeon_agp_disable`: PCI GART, acceleration
  on, no AGP memory left; (5) RV410 behind an AGP bridge chip with no host bridge: PCIE GART
  (`radeon_agp_disable` 161-169); (6) round 7's case kept: `cant_use_aperture` 0 → the aperture CPU mapping
  refused by the layer → `radeon_wb_init` fails → the same retry → PCI GART. agpmode -1 still gives Linux's
  default (PCI GART without touching the bridge).
- Every pre-existing AGP-board test of the lane (bring-up, GEM, owner, backend) now runs with agpmode 0 on a
  fixture without a bridge: they end on the PCI GART through fallback (1), unchanged expectations.

### 16.5 D25/D26

Kept unchanged as listed layer changes for fx-gpuplat to adopt: `linuxdrm_owner.io_ctx/io_map/io_unmap`
(still used: radeon2d's io_map is now a thin owner policy over the kernel's freeable ioremap, keeping the
count its claim release needs), `linuxdrm_module.name_open`, `linuxdrm_ciuki_owner.poll`, and
`sdk/gallium/frontend.c display_valid`. New listed layer changes of this round: the platform's
`ioremap/iounmap` (16.2), `core/vmm.c vmm_ioremap/vmm_iounmap` (16.2), `linuxdrm/agp_kernel.c` and the kernel
platform's `agp` (16.3). `tests/host/test_vmwaresvga.py` expects the kernel's linuxdrm unit tuple literally:
updated with `agp_kernel.c`.

### 16.6 Evidence (round 8) and decisions requested

Host only (no QEMU device emulates an R300 or an AGP bridge for the module). Each fix reverted alone fails its
suite (`docs/validation/fx-r300.md` round 8): the agpmode default (10 failing checks), the subsystem IDs (1),
`vmm_ioremap`'s UC fallback (2), `vmm_iounmap`'s free (2), the layer's platform path (2), the kernel platform's
AGP seam (1), the seam's requester lookup (13). Hardware evidence still needed: AGP 4x/8x on Intel, VIA and
NVIDIA bridges with the kernel seam (`[linuxdrm] agp seam: bridge ... up`, `[agp] enable ... rate=`,
`[3d] radeon-kms gart=agp ... rate=`), the fallback lines on an unsupported chipset (AMD/SiS/ALi host bridges
have no chipset driver in the port: PCI GART), the freeable ioremap's peak on a real game (`io_peak_pages`).

- **D27** (lead/owner) the display3d.cfg `agp=` switch (default 0, Savage's): today it does not gate the
  whole-module seam, so the only way to turn AGP off for the R300 module is `radeon.agpmode=-1` (a module
  parameter, not user-visible) or D23's two-failure marker (which turns all 3D off). Options: a per-module
  durable AGP attempt (as fx-savageagp's `accel-agp-*` marker: an unfinished AGP attempt drops to agpmode -1
  on the next boot, 3D kept), and/or a tri-state `agp=auto|0|1` whose `auto` follows each driver's default.
- **D28** (fx-gpuplat) adopt the round-8 layer changes (16.2, 16.3) or replace them with its own; with the
  platform's ioremap in place, `linuxdrm_owner.io_map` is needed only by owners that keep a policy of their own
  (radeon2d: the count behind its claim release).
- Still open: D8-D14, D20 adoption in `radeon_kms_lost` (gpu-platform-complete.md 16.7 asks this lane to use
  `linuxdrm_quarantine_by_owner`; not part of round 8), D-G1-D-G9, `RADEON_KMS_LINK` (the firmware hook is
  in since gpuplat round 6) with the boot-memory audit.

## 17. Round 9 contract (2026-11-26)

This section implements the lead's Round 9 amendments; it supersedes the
earlier open decisions, without changing the K2 module/link ownership.
No upstream bytes are changed. The latest task prohibits merges, so the
integration branch is inspected read-only; missing integration services
must be identified explicitly rather than replaced with weaker semantics.

Research checked before implementation:

- [Linux 6.1 DRM user interface](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
  render nodes: DRIVER_RENDER clients use the render minor; primary nodes
  remain the mode owner's interface. The adapter must select the minor from
  the bound driver's capabilities, including for a second client.
- [Linux generic IRQ handling](https://docs.kernel.org/6.1/core-api/genericirq.html),
  request_threaded_irq: the thread half is serialized, runs outside hard IRQ
  context, and a disabled/freed action must not run queued work. Device
  progress belongs to the owner record, with the old platform step as fallback.
- [Linux buffer synchronization](https://www.kernel.org/doc/html/v6.1/driver-api/dma-buf.html):
  implicit ordering follows the BO reservation fences. GPU presentation must
  submit a copy without a CPU fence wait; CPU access still waits for writers.
- Pinned Linux v6.1.100 `r300.c:r300_mc_program`, `r100.c:r100_mc_resume`,
  `radeon_device.c:radeon_{save,restore}_bios_scratch_regs` call sites,
  `radeon_ttm.c` (stolen VGA object and aperture), and
  `radeon_gem.c:radeon_gem_{userptr,wait_idle}_ioctl` are the exact source
  oracle ([stable tree](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon?h=v6.1.100)).
  D8 permits MC relocation, updating the native owner's base before its idle
  proof; D9 restores saved firmware scratch on every firmware hand-back;
  D11 keeps upstream's stolen object; D12 keeps the 30 s reservation wait
  and radeon's lockup/reset policy. USERPTR must use real pinned user memory
  and invalidation, not a successful dummy probe.
- [ATI DDX source release](https://xorg.freedesktop.org/archive/individual/driver/),
  xf86-video-ati 6.14.6 `radeon_cursor.c` programs the cursor independently
  of CP idle; `radeon_dri2.c` copies the VRAM back buffer with the DDX copy
  path. The integration's unified server is required for that path.
- Windows 98 Resource Kit chapter 27, `wrkc27_2.htm:871-886` (local read-only
  extraction), describes ASD operation attempts. D27 uses a separate durable
  AGP attempt: an unfinished bring-up chooses PCI GART on the next boot,
  retaining 3D. `agp=auto|0|1` chooses the family default/off/on; R300 auto
  means agpmode 0. A missing durable store must choose PCI GART.

D20 routes LOST to `linuxdrm_quarantine_by_owner`, preserving close/unmap
and safe teardown. Linux x86 `cant_use_aperture=0` requires ioremap to admit
the acquired AGP aperture as well as the owner's BARs, retaining map lifetime
and caching rules. D-G1/G2/G9 retain the frontend fix, upstream leak
suppression and global present serialization. D-G3 drops the extra Mesa
ACCEL_WORKING2 gate. D-G5/G6 use the integration's single libdrm pin and a
descriptor-owned display copy. Host regression tests cover every implemented
item; missing integration dependencies and hardware evidence are reported
individually. No new panic path or image build is authorized.

### 17.1 Integration dependencies and upstream discrepancy

The current worktree predates the integration's `linuxdrm_platform.user_*`
hooks, interval notifier implementation, single `libdrm-2.4.110` tree and
unified ATI DDX. The task's explicit no-merge rule leaves those dependencies
to the lead's integration. The R300 USERPTR blanket refusal is removed,
but valid registered objects still get upstream's `-ENODEV` without MMU
notifiers; full support needs the unchanged `radeon_mn.c` and real
get_user_pages/find_vma/scatter-gather services, not just a probe answer.
The cached Linux 6.1 `radeon_mn.c` was read for that dependency audit; it was
not vendored or represented as implemented.

The exact ATI 6.14.6 archive (SHA-256
`aa5286b3e4f0187d7df14785c06dd800255d9405205dbf061da5d77df86bec36`)
was also inspected: `radeon_cursor.c:385-403` uploads without CP idle;
`radeon_dri2.c:438-499` presents with the GC CopyArea/DDX path. That pinned
DDX explicitly waits for the **previous** front-buffer BO on a full-region
swap (`radeon_bo_wait`, lines 472-487). This differs from both the existing
round-7 wait for the current copy and the requested absence of a CPU wait
per frame. The lead must reconcile that upstream throttle with D-G7/G8
when integrating the reservation-aware copy path; the current scanout waits
are retained until that path proves CPU/2D/3D exclusion. No invented copy
encoder or successful asynchronous stub is substituted.

D13's render-node selection also makes the old GEM_OPEN scanout shortcut
fail Linux's render-node permission check (drm_ioctl.c:drm_ioctl_permit).
The existing frontend then uses its CPU presentation fallback. This is a
material integration dependency: D13 must be integrated together with the
DDX back-buffer copy replacement before admitting this module as complete
hardware presentation. GEM_OPEN is not granted extra render-node rights.

D14's per-device step and the queued-thread loss guard are implemented.
D10's complete serialized threaded delivery on the real shared IRQ line
still requires a kernel worker/line-mask service; the existing upstream
Radeon request_irq handler remains a hard-IRQ handler. Removing its service
or forcing a deferred handler without masking an asserted level line would
restrict IRQ support or introduce a storm, so neither is done here.

D9 evidence covers successful stops with a valid lent mapping. The LOST
teardown can instead prove DMA stopped by clearing PCI bus mastering while
the mapping is invalid; its module MMIO writes are then deliberately
blocked, including scratch restoration. Full firmware hand-back in that
case needs a fresh, validated native-owner register lease. Bypassing the
lost-mapping guard is not admitted; this edge remains open for integration.


## 18. Round 10 contract (2026-11-26)

Research: Linux 6.1 generic IRQ documentation
(https://docs.kernel.org/6.1/core-api/genericirq.html), DRM node permissions
(https://docs.kernel.org/6.1/gpu/drm-uapi.html), the pinned Linux
radeon_mn.c / radeon_ttm.c and ATI 6.14.6 radeon_dri2.c are the authorities.
Round 10 withdraws the earlier no-CPU-wait instruction: keep the DDX's
previous-front radeon_bo_wait throttle, including its full-region condition.

D9: LOST never re-enables the module's revoked MMIO access. Keep a separate
copy of the eight firmware scratch words in the handover owner. After CP
stop or verified bus-master disable, restore them only through the native
owner's explicit firmware callback, which validates the current PCI owner,
BAR, registry claim/generation and a fresh register mapping. Failed lease
validation blocks firmware hand-back; no write through a stale mapping.

D10: Radeon uses a threaded IRQ action; the hard half only schedules it.
The kernel worker acquires the existing render3d reservation, so its
thread function cannot overlap a client operation or another delivery.
The shared level line remains masked until all threaded members complete;
free, LOST, queued repeats and peers must retain generation/lifetime safety.
Polled delivery remains available when there is no proven route.

D-G4: compile the exact stable radeon_mn.c, using the shared i915 interval
notifier and user-memory hooks. GUP/SG adapters must represent the pinned
process pages, preserve anonymous-memory checks, release every pin on
invalidation/destruction and reject invalid ranges. Module operations and
memory invalidation use the same reservation. Record any upstream defect
requiring a listed change instead of silently weakening its checks.

D-G5: all Gallium units, including its glue, read the integration's one
libdrm 2.4.110 tree. D-G7/G8 require the complete ATI DDX copy provider;
render clients retain Linux render-node permissions. Flink imports must
use the authenticated primary on the server side, or real PRIME handles;
GEM_OPEN is never granted to a render client as a shortcut. The current
merge has no ATI DDX source/provider; record that dependency rather than
inventing a GPU copy encoder or claiming its CPU fallback is the DDX path.


### 18.1 USERPTR error paths and shared service additions

The original stable radeon_mn.c is byte-identical to the pinned Linux 6.1
base archive and is untouched by the verified 6.1.100 patch. Its SHA-256 is
`edfa78d1539050858fc249089b7e351e00200352b86cf7aca2ca7c437b8430be`.
`CONFIG_MMU_NOTIFIER` is enabled for the family. The shared process-mm
record gains a temporary reference before Radeon stores usermm; its actual
BO notifier then keeps the identity alive. GUP uses the i915 platform's
resident process frames and unpins them on put_page/release_pages. A VMA
query checks the entire registered interval through user_plain (ordinary
private RAM); it picks the largest valid containing interval, so overlapping
BO notifiers do not spuriously truncate the anonymous range. SG conversion
is the page-DMA-address walk of Linux drm_prime.c, independent of PRIME FD
sharing, now one shared service rather than the former family refusal.
The existing shared reservation excludes memory invalidation from module
operations, including GUP (the concurrency gap mentioned by radeon_mn.c's
upstream FIXME cannot occur across two CiukiOS layer operations).

Host negative cases exposed two pinned upstream defects in radeon_ttm.c:
backend_bind ignored pin_userptr's error, and release_sg freed the table
object while leaving its entries allocated (the table object belongs to
populate/unpopulate). Listed build patch
`radeon_kms/patches/0001-userptr-pin-error.patch` propagates that error and
frees the SG entries instead. It is applied with --fuzz=0 to a generated
copy under build/external; vendored bytes remain pinned. No extra hardware
programming or permission relaxation is introduced. AGP USERPTR continues
to follow upstream's rejection (the AGP backend is not radeon_ttm_tt).

Threaded delivery uses the kernel device-work thread under the existing
DRM reservation. Each IRQ-chain member has a separate completion token;
the last completed token rearms a healthy shared line, after EOI and any
chain continuation. A removed member's token cannot complete a new lifetime.
A client waiting for a GPU fence drains queued IRQ work inside its wait
step under the same reservation, so a worker waiting for that reservation
cannot deadlock fence progress. Queue overflow retains the line hold until
safe teardown; it never launches a second concurrent handler.

### 18.2 DDX dependency in this merge

The pinned original ATI 6.14.6 archive was inspected locally
(`radeon_dri2.c:438-499`, SHA-256 of archive
`aa5286b3e4f0187d7df14785c06dd800255d9405205dbf061da5d77df86bec36`).
Its full-region FrontLeft copy waits on the previous front BO before GC
CopyArea. That throttle is binding. This merge contains no
third_party/xf86-video-ati-6.14.6 or ATI xddx copy provider; therefore this
lane cannot invoke its CopyArea/EXA path or authenticate a server primary
on its behalf. The existing render minor correctly refuses GEM_OPEN.
D-G7/G8 remain an explicit integration dependency on fx-ddxradeon, including
the VRAM back buffer, server primary/flink import, reservation-fenced GPU
copy and CPU/2D exclusion. Existing synchronous/CPU presentation remains
unchanged pending that provider; it is not evidence for the requested path.

The USERPTR patch also rejects page zero, an address above 32 bits or a
range crossing 4 GiB before the 64-bit ioctl address reaches unsigned-long
GUP/notifier arguments. These cannot be CiukiOS process pages; the check
prevents truncation into an unrelated valid range on the i686 target.

### fx-integfix9: preserve the USERPTR address before validation

Linux's non-tagging `untagged_addr(addr)` is an identity macro
([upstream include/linux/mm.h](https://code.googlesource.com/linux/torvalds/linux/+/dfc53baae3c6a165a35735b789e3e083786271d6/include/linux/mm.h)).
The pinned v6.1.100 `radeon_gem_userptr_ioctl` applies it to the 64-bit
`args->addr` before calling `radeon_ttm_tt_set_userptr`. The family overlay
instead used an unsigned-long function: on i686, `0x140000000` became
`0x40000000` before the listed patch could reject it. A successful unexpected
handle then kept a pin/notifier alive during subsequent negative tests.

Decision: use the upstream identity macro, preserving the operand's width.
Keep the existing address/range rejection, anonymous-range check and pin-error
propagation. A kernel-tier compile regression checks the 64-bit ioctl address
on i686 without executing an i386 host adapter. No new ABI or panic path.

The shared generated `radeon_ttm.c` was compared byte for byte with a fresh
application of patch 0001 using `--fuzz=0`; its input stamp also matches.
Thus this failure is in the overlay, not the generated source or the shared
view/pin services. A different generated-copy location is not required for
this fix. The exact v6.1.100 oracle remains the pinned source linked in 18's
research; the upstream [GUP documentation](https://www.kernel.org/doc/html/v6.1/core-api/mm-api.html)
also distinguishes successful pin counts from negative errors.

## 19. Round 11 contract (2026-11-27)

The merged ATI release has UMS/DRI1/EXA source compositions, but its recipe
still does not compile the four KMS units. Its operational primary/BO/CS,
GC CopyArea and EXA migration providers remain absent (radeon-ddx-port.md,
R300/KMS coordination). An inventory export is not a callable DDX copy
provider. D4 also retains UMS modes while that document requests KMS mode
objects; that ownership contract needs reconciliation by the lead. No new
KMS mode owner, fabricated authenticated server or replacement copy encoder
is authorized by this round.

The binding presentation endpoint remains ATI 6.14.6
[`radeon_dri2.c:438-499`](https://xorg.freedesktop.org/archive/individual/driver/xf86-video-ati-6.14.6.tar.bz2):
the previous full-region FrontLeft BO is throttled before GC CopyArea.
Keep that throttle when the real provider lands. The required chain is a
VRAM back BO, authenticated primary/flink or PRIME import, DDX GPU copy and
the kernel's BO reservations. Render-node GEM_OPEN permissions stay intact.

Independent prerequisites are safe now:

- The CPU fallback needs submission before PRESENT, but no client-side
  fence_finish. The existing kernel PRESENT waits for the source's writers,
  applies the bounded reset policy, then holds its reservation for CPU
  access. Keep its linear GTT staging allocation until an actual DDX
  provider can consume a VRAM back BO. Do not advertise that fallback as
  GPU presentation.
- Remove the kernel's per-CS scanout_wait. At each claim park, test the
  scanout reservation nonblockingly with DMA_RESV_USAGE_READ (all pending
  readers and writers). CPU writes, including a software pointer, are
  allowed only after that snapshot is clear. The presenter and DRM service
  serialization exclude new submissions during CPU borrowing; native 2D
  remains excluded for the whole retained CP claim. A busy snapshot stays
  conservative until the next park or full CP release. A lost device or
  failed query never grants CPU access. Poll/mode-change/close still drain
  all fences and stop the CP before restoring the 2D owner.
- Private GPU statistics count observed pending scanout batches when they
  subsequently become clear; the retired per-CS wait count remains zero.
  These are not displayed-frame or DDX-copy counters.

Research: [Linux 6.1 reservations](https://docs.kernel.org/6.1/driver-api/dma-buf.html)
distinguishes READ usage (wait before writes) from WRITE usage (wait before
reads). The pinned dma_resv_test_signaled is a nonblocking RCU traversal.
[DRM render-node rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html)
exclude GEM_OPEN from render clients. Pinned Mesa 21.3.9 r300_texture.c
1068-1072 selects GTT for staging; PIPE_USAGE_DEFAULT permits both VRAM
and GTT and alone does not prove VRAM placement. No upstream bytes or pins
change for these prerequisites. D-G7/G8 remain incomplete until the DDX
provider and its real reservation-fenced copy are implemented and tested.

The Windows 98 Resource Kit's Display Driver Overview (read-only
wrkc24_3.htm:202-212) distinguishes accelerated operations from the shared
software drawing engine and retains generic display fallback on driver
initialization failure. These changes preserve that fallback boundary;
they add neither a Windows NT display model nor a new admission hold.

## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

`RADEON_KMS_LINK` is restored to the integration baseline (False in this
worktree). fx-kmod K2 moves the staged object into `RADEON.CKM` and owns that
switch; fx-gpugates does not decide the module packaging/link step. KMS attempts and AGP attempts are diagnostic: a previous record or store failure neither disables 3D nor persists an AGP-off setting. Explicit AGP-off and real module bring-up failures retain their meaning. Shutdown cancellation still wins. Missing DDX GPU presentation remains incomplete; Round 10's USERPTR integration is implemented. CPU presentation remains available, with Round 11's kernel reservation synchronization. The ledger now records the implemented Gallium/KMS path and its real exclusions.


## 20. Round 12 contract (2026-11-27)

The lead's Round 12 decision supersedes D4 and the ownership question in
sections 18–19: a bound Radeon KMS module owns CRTCs and memory. ATI 6.14.6
must select its `XF86DRM_MODE`/drmmode path for that device. UMS is allowed
only without a bound KMS module. EnterVT/LeaveVT and DRM master transitions
serialize publication, revoke drawing before handover and preserve the
single display owner. K2 still owns CKM packaging and the link switch.

The copy endpoint must call the pinned `radeon_dri2_copy_region`, including
its full-region FrontLeft previous-BO wait, through the unified server's
GC/EXA dispatch, with real GEM BOs and libdrm_radeon CS submission. It must
not substitute a register encoder, CPU copy presented as acceleration,
render-node GEM_OPEN exception, or successful missing-service stub.
The existing CPU fallback remains explicit until this entire chain works.

Implementation first makes the conditional whole KMS/EXA DDX composition
buildable alongside UMS. Missing generic X server declarations belong in
xddx; libdrm BO/CS and mode declarations come from the existing, single
2.4.110 archive and retain their notices and hashes. Each generated DDX
adaptation is exact-match checked and listed in PATCHES.md. Raw nm checks
precede symbol localization because included C code can collide.

A callable copy bridge must validate the current KMS screen, VT/master,
BO-backed source/destination and geometry before entering upstream code.
It must retain BO references during a copy, flush the DDX CS, propagate
provider failures and refuse calls after leave/loss. A host encoder model
is not evidence of a complete KMS display lifecycle: the actual module's
`radeon_modeset_init` and drmmode resource/CRTC path must exist before a
KMS screen can be published. Missing lifecycle services remain explicit
implementation work, never an owner policy question.

Research compared the retained ATI release (radeon_kms.c EnterVT/LeaveVT,
radeon_dri2.c 438–499 and radeon_exa_funcs.c), libdrm 2.4.110's
radeon/meson.build and BO/CS implementations, and the pinned kernel's
render-only load against [Linux KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[DRM master/render-node rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html)
and [X.Org DDX VT lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
Windows 98 Resource Kit wrkc24_3.htm:202–212 was read locally for the
accelerated/software fallback boundary; it does not specify X.Org ABI.


### 20.1 Implemented copy slice and remaining KMS prerequisites

The optional KMS source composition compiles all four KMS units, with the
Dri2 unit included once by the copy bridge. The bridge accepts two real
server-owned EXA pixmaps; it checks master, active VT, screen identity,
DDX limits, pitch/size, BO manager and distinct handles before retaining
the BOs. The original full-region previous-front wait precedes the shared
private GC CopyArea dispatch. That dispatch clips BO-only pixmaps and calls
the original DDX PrepareCopy/Copy/DoneCopy. The DDX flush submits its real
libdrm CS; no CPU mapping or replacement chip encoder is involved. Error
exits latch the existing server fault and release temporary references.
The libdrm persistent-BO references remain until reset_bos, as upstream.

The host fixture records a deterministic 40-dword 2D-copy stream with two
relocations. A separate real-module test replays it through r300_cs_parse,
checks source/destination pitch-offset relocation and CP IB submission.
This does not emulate 2D pixels or instantiate a KMS screen. The complete
KMS source graph still has explicit unresolved native DRM/EXA/DRI2/event
services, listed by the source gate; that list is not a production
allowlist. The module's existing load remains render-only (empty mode
configuration, modeset_init omitted, OBJECTS policy), and its reserved
scanout/VRAM-heap scheme is still the UMS owner's scheme. Replacing it
requires the actual upstream Radeon display/connector/encoder/I2C/CRTC
path and KMS memory ownership before the DDX can initialize drmmode.

Consequently the live Gallium PRESENT path is not switched to this entry,
the client direct-scanout fence_finish is not yet replaced, and no claim
of operational end-to-end D-G7/G8 is made. The CPU fallback and earlier
reservation protections remain. These are remaining implementation items;
Round 12 already settled the policy. K2's link and packaging remain untouched.

## 21. Round 13 contract

The integration now links the staged Radeon object into RADEON.CKM. Display
bring-up must use Linux v6.1.100's `radeon_modeset_init` and its actual
display, CRTC, encoder, connector and I2C implementations. The shared DRM
layer already compiles the KMS object/helper core and bit-banged I2C;
the family's old reduced declaration overlay must not shadow those
headers or define the same services a second time. Excluded later ASICs
remain explicit exclusions. CONFIG_DRM_FBDEV_EMULATION remains off:
CiukiOS owns the console, as documented by the shared layer.

The loader must unwind initialized display objects before device/TTM
destruction, including failed loads. KMS PROVIDER publication requires
real display objects, the KMS service bit and KMS-owned VRAM; the old
native owner's reserved subheap is insufficient. Neither a compilation
gate nor a host display model grants that ownership. Source composition
and the runtime transition are verified separately, with missing work
reported explicitly until the full transition is operational.

The dependency order is KMS bring-up, native libdrm and DRI2/EXA lifecycle,
events and authenticated-primary sharing, VRAM back-buffer PRESENT, then
the integrated exclusion/reset/VT/teardown proof. The original DDX copy
and throttle and Linux reservation rules remain binding. No successful
missing-service stub, render-node sharing exception or new panic path is
allowed. All included-C units receive a raw nm duplicate-definition audit
against the shared layer before localization.

Research checked [Linux 6.1 KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[DRM primary/master permissions](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[buffer sharing and reservations](https://docs.kernel.org/6.1/driver-api/dma-buf.html)
and [X.Org VT lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
against the pinned local Radeon `radeon_display.c:1577-1669`,
`radeon_kms.c`, ATI 6.14.6 and libdrm 2.4.110 sources. The stable-tree
source endpoint was unavailable online; the local SHA256SUMS remain the
source oracle. The read-only Windows 98 Resource Kit `wrkc24_3.htm:202-212`
confirms the accelerated/software fallback boundary, not the Linux/X.Org ABI.

### 21.1 Display implementation and present integration boundary

The staged module now compiles twelve display/connector/encoder/CRTC/DDC
units on the actual shared headers. A private `kms_provider` load parameter
declares the ownership transfer. Provider loads request the shared KMS
service and PROVIDER policy, run device initialization followed by the real
`radeon_modeset_init`, and call `radeon_modeset_fini` before device/TTM
destruction. A provider must receive the complete zero-based real-VRAM
heap. The old native owner's subheap and a truncated heap fail with
-EACCES before TTM becomes live. A zero parameter retains the transitional
OBJECTS path; it is not a complete native KMS DDX admission.

The listed `0002-modeset-errors.patch` propagates mode-config, CRTC,
workqueue, CRTC registration and gamma-store allocation errors, cleaning
partial resources. Host injection covers both CRTC records and gamma stores,
including the second CRTC, and checks the allocation ledger. Missing ASIC
CRTCs also block publication.
Original Radeon source bytes stay unchanged; the patch is applied to a
generated copy. The exact upstream pitch helper is extracted from the
vendored fbdev unit without registering a Linux console. The Linux 6.1
base GCD/backlight/ACPI header inputs retain their original provenance.

The seven existing family fixtures exercise real CRTCs and primary-node
GETRESOURCES, render-node refusal, master drop/reacquire and unauthorized
master refusal, CRTC disable, then display-before-TTM teardown. The
COMBIOS fixtures use upstream's generic connectors. The synthetic ATOM
ROM lacks a connector table: its zero connectors are reported as zero,
not treated as a physical-output proof. No displayed-pixel claim follows
from these object/lifecycle tests.

The K2 native owner still initializes the private parameter to zero. Its
live scanout/cache/cursor handover and actual KMS DDX activation are not
implemented here. Linux backlight-class registration remains explicitly
unsupported (-EOPNOTSUPP), while native firmware/platform control remains
outside this Linux class interface. The existing BIOS-clock policy reaches
the upstream neutral compute-clocks branch on DPMS; it has no DPM states.
DP/AUX and the RV515 scaler are later-silicon exclusions, never successful
stand-ins for R300/R4xx display functions.

Round 13 therefore remains partial: finish the native ownership transition,
then the native libdrm/DRI2/EXA lifecycle and event/sharing services, actual
VRAM back-buffer PRESENT through the DDX, and the fully connected
CPU/2D/3D, VT, reset/loss/quarantine and teardown proof. The previous
client direct-scanout fence wait remains until that complete path replaces
it. None of these remaining implementation items requires a policy choice.

### 21.2 Round 13 continuation: native DDX file and sharing contract

The native DDX transport uses actual primary files of a bound KMS PROVIDER,
never the transitional UMS heap. Its caller holds the existing display/DRM
reservation for every entry. Descriptors are private monotonically allocated
tokens, not pointers or host file descriptors. The transport preserves
upstream DRM authentication/master checks, ioctl sizes and negative errno.
Closing a file with live kernel BO views refuses with EBUSY; a generation
cannot end while files or views remain. Loss rejects new work but still
permits GEM_CLOSE, view release and file release. No successful modeset or
presentation is inferred from opening this transport.

KMS providers may explicitly opt into global GEM names, as Linux DRI2 does.
The shared layer still sends GEM_FLINK/OPEN through upstream DRM_AUTH and
render-node restrictions. The Radeon provider opts in only when it owns all
VRAM; the old OBJECTS owner keeps its scanout-only name grant. Other modules
retain their current refusal. This is a private kernel service extension,
not a new userspace ABI or a permission exception.

The transport maps only offsets returned by a successful GEM_MMAP on that
same file, using a referenced GEM kernel view, and retains that view until
munmap. It never maps arbitrary aperture addresses. Version, master and
event operations run through real DRM files. Event reads are nonblocking
and retain the pinned kernel's event framing; DDX callback dispatch belongs
to the server lifecycle. Complete native display/EXA activation remains a
separate prerequisite for publishing the live PRESENT provider.

The private transport currently has eight file slots and 128 mapping
records. A GEM view that aliases another live mapping at the same kernel
address returns EBUSY: munmap carries no fd and must never release another
file's view. Distinct-address mappings remain valid. This bounded kernel
view service is not a complete replacement for process mmap; the native
EXA lifecycle must account for its alias behavior before admission.

Sources checked for this continuation: [Linux DRM userspace and master
rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[KMS ownership](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[reservation and sharing](https://docs.kernel.org/6.1/driver-api/dma-buf.html), the pinned
`drm_auth.c`, `drm_file.c`, `drm_gem.c`, `radeon_bo_gem.c:138-185`, and
ATI `radeon_dri2.c:438-499`. The native transport replaces OS file/mapping
services only; original BO/CS encoding and previous-front throttling stay
upstream's. The read-only Resource Kit `wrkc24_3.htm:202-212` retains the
fallback rule after failed driver initialization.

Native libdrm wrappers retain the two libdrm return conventions (`drmIoctl`
returns -1 and sets the instance errno; `drmCommand*` returns negative
errno). The six pinned libdrm_radeon BO/CS/surface units compile once in
the KMS composition, with allocator and mmap names bound to platform glue.
The event dispatcher validates complete records before invoking the DDX's
callbacks. No syscall, forged master flag or unconditional successful
event callback replaces a missing service.

The real transport test exposed a shared PID identity defect: alternating
client operations recreated `struct pid`, so Linux's pointer comparison in
`drm_master_check_perm` refused a former master. Live PID records must be
reused until their final get_pid reference is put, matching that upstream
identity rule. The correction applies to the shared layer, with the
alternating authenticated-primary/master test as its regression oracle.

### 21.3 Round 13 continuation: native EXA storage contract

Before activating KMS, the single native server must own driver-managed
pixmap lifetimes. Registration validates the allocation/destruction,
offscreen and CPU-access callbacks as one set; mixed pixmaps additionally
need upload/download. Screen hooks wrap the existing FB/MI hooks rather
than replacing their object tracker. A pixmap's final reference releases
its driver storage exactly once. The embedded screen header is borrowed,
so its driver private must be released without freeing the header.

CPU pointers for driver storage exist only between balanced prepare/finish
calls. Repeated accesses to the same pixmap nest and call the driver once;
the matching finish uses the index actually passed at prepare. Preparation
refuses away/borrowed/faulted screens, and final release remains possible
after loss. Mixed storage migrates through the driver's upload/download
callbacks, preserving a valid old copy on failure. External CPU headers
remain borrowed. No allocator or mapping failure is converted to success.
This is native server glue; ATI BO allocation, tiling, mapping and GPU
encoding remain the pinned driver's code. The native display transition
must wait for these storage and DRI2 services, not enable a provider flag
ahead of them.

Research: the retained X server 1.7.7 archive's exa/exa_driver.c,
exa/exa_mixed.c and exa/exa.c (nested access and pointer hiding), compared
with ATI 6.14.6 radeon_exa.c:301-382,449-610 and radeon_dri2.c:438-499.
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[DRM KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html) and
[reservation lifetime](https://docs.kernel.org/6.1/driver-api/dma-buf.html)
require ownership and teardown to remain separate from object allocation.
Full pixmap transfer rather than damage-region tracking is a conservative
native migration choice, not an alteration of the ATI encoder. Public
SDK and syscall ABI records are unchanged.

The native libdrm BO personality cannot cache a kernel vmap across CPU
accesses as a Linux process caches a faultable mmap. The native view retains a
placement-specific address; caching it across a TTM move can name stale
storage. The upstream ttm_bo_vmap does not pin BO placement.
Its generated BO unit therefore releases the kernel view at the final
bo_unmap, clears the cached pointer, and balances map_count on every failed
map/wait. An unmap refusal keeps both the pointer and the count for retry.
Original library bytes remain unchanged and the alteration is restricted
to the native DDX composition, not the Gallium winsys.

The shared native DRI2 registry implements the pinned version-3 storage
interface for tracked native pixmap drawables: copied screen metadata,
referenced drawables, transactional buffer-set replacement/reuse, and the
driver's actual CopyRegion/DestroyBuffer callbacks. Authentication and
master queries are port hooks into the real DRM primary. It advertises no
vblank scheduler or X client protocol. The pinned 1.7.7 DRI2 header is
version 3, while ATI's frame/flip scheduler needs version 4 and list/client
resources; that ABI/service gap remains explicit work, not empty handlers.

### 21.4 Native event-loop contract

The native server supplies the block/wakeup registration and descriptor
readiness boundary used by ATI's drmmode_init. The order follows the pinned
X server dix/dixutils.c:373-489 and os/WaitFor.c:216-232: screen block,
registered block callbacks, nonblocking platform readiness, registered wakeup
callbacks in reverse order, then screen wakeup. TimerCheck runs on the same
serialized display worker. This is platform event-loop glue, with no host
select syscall, parallel event thread or fabricated readiness.

Registrations belong to their screen allocation owner. Removal during a
dispatch marks records deleted; the outer dispatch reclaims them only after
callbacks return. New registrations wait for the next dispatch. Ownership
transitions and destruction refuse during a dispatch. Failed registration
cannot silently enable DRM events. Closing a failed or completed screen
releases its registrations before freeing callback closures. Descriptor masks
contain native integer tokens rather than POSIX fd bit positions, so growing
monotonic transport tokens never index past FD_SETSIZE. A bounded mask covers
the native provider's eight files; exhaustion is an explicit failure.

The DRM readiness query calls the real file's upstream poll operation under
the shared layer's serialized frame. It consumes no event and checks owner
loss. The DDX's original wakeup callback then calls the existing libdrm event
reader. This does not supply the still-missing version-4 frame scheduler,
front-buffer mapping lifecycle or KMS display handover.

Research: [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[Linux DRM file/master rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
the unchanged retained dixutils.c and ATI drmmode_display.c:1480-1537, and
Linux 6.1.100 drm_file.c's drm_poll. No public SDK/syscall ABI changes.

The intentional NoopDDA block callback uses an exactly typed shared thunk
instead of an incompatible function-pointer cast. K2's existing xddx
scanner also counts registered callback/closure addresses, including records
pending dispatch deletion. Registration's library retention record names
xddx_destroy: whole-server teardown releases all registrations, while the
normal remove API can retire individual callbacks earlier.

### 21.5 Native BO-view alias leases

Linux process mmaps have distinct virtual ranges; kernel TTM views of the
same BO may instead share one address. The native BO library therefore
uses an explicit monotonically allocated mapping lease, returned only for
its file, handle and successful full-object GEM_MMAP offset. Release checks
the lease, address and size together. Repeated mappings and authenticated
imports may alias without allowing one library object to release another's
view. Unscoped mmap/munmap retain the previous ambiguity refusal and cannot
release scoped views. Leases retain the GEM reference through handle close,
reject stale tokens, and block file/generation release until balanced.

This resolves address identity, not TTM placement stability: the final BO
unmap still releases the native view, and a long-lived front map must be
reconciled with modeset pin/migration before ScreenInit can be admitted.
No fabricated faultable mmap or unconditional VRAM pin is introduced.
Research: [Linux reservation/sharing](https://docs.kernel.org/6.1/driver-api/dma-buf.html),
the retained drm_gem_ttm_helper.c and libdrm radeon_bo_gem.c, compared with
the native view registry. Original sources and Gallium mmap behavior stay
unchanged; adaptations are confined to the native DDX library personality.

Source audit clarification: the accelerated R300 front path itself does not
retain an initial front BO map (`radeon_kms.c:1346-1353` maps only the shadow
fallback). The persistent mappings that still need activation work are the
cursor upload path and the software/shadow front path; a blanket claim that
every accelerated front is persistently mapped would be incorrect.

Host proof also needs a truthful 2D memory model: the existing CP model
executes TTM's BITBLT_MULTI packets but formerly only recorded the DDX's
type-0 DST_HEIGHT_WIDTH launches. Extend the test model with bounded linear
8/16/32-bit source-copy ROP, pitch/offset, direction, clipping and write-mask
interpretation. Unsupported tiled/other ROP launches fail the test. This
permits byte checks through real ATI upload/download/copy, not a claim of
hardware timing, tiling or active scanout. References: AMD R5xx Acceleration
v1.5 (https://r500.idk.st/doc/R5xx_Acceleration_v1.5.pdf), ATI's original
radeon_exa_funcs.c and radeon_reg.h, and the existing independent native
2D model. This changes only host tests, never the production encoder.

### 21.6 Native KMS activation prerequisites: cursor views and server helpers

The native transport returns a direct kernel TTM view rather than a faultable
Linux process mmap. Cursor BOs therefore map only during the serialized upload
callback and unmap before KMS SetCursor can pin/migrate them to VRAM. Allocation
registers the BO with drmmode without retaining a view. A failed map or unmap
latches the existing recoverable display fault; no pixel write or subsequent
show is admitted after failure. Shadow/software scanout mappings still need
their own placement-safe lifecycle before the complete native display owner
is activated. This change does not add permanent BO pins.

Missing shared X server helpers use the retained 1.7.7 algorithms, with
instance/record validation at the native entry boundary. Closest-mode selection,
subpixel order, video clipping, Render projective transforms and EXA usage
accounting are device-independent services shared by all ports. Any rotation
or client service that remains unavailable must still refuse truthfully.
Legacy libdrm ioctl wrappers use the single 2.4.110 source archive and the
actual primary-file transport: the KMS module, not a successful substitute,
decides whether a legacy ioctl is supported. Legacy mmap must never bypass
the native transport's GEM offset/handle authorisation. Every generated view
retains upstream notices and receives the raw external-symbol duplicate audit.

Research: [Linux KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[DRM file/master rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[TTM/sharing](https://docs.kernel.org/6.1/driver-api/dma-buf.html),
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
the retained ATI drmmode_display.c cursor upload and radeon_kms.c BO allocation,
and the original X server/libdrm archives. No public userspace ABI changes.

KMS VT transitions must propagate the real primary-file master result.
Failed SetMaster returns before vtSema or mode work. Cursor hide happens
before DropMaster, because Linux 6.1 cursor ioctls require the current
master. Hide/move/show ioctl failures latch the recoverable display fault;
failed DropMaster retains the active server/VT record for a retry. This
does not grant a new master or complete the native framebuffer transition.

The connected event fixture must execute ATI's original DRM wakeup callback
over the native sparse mask and the real readiness/queue/libdrm reader, not
only a fixture callback. A refused or malformed read latches the recoverable
server fault and the native worker returns failure. Successful event framing
still uses the original libdrm callbacks; this does not implement ATI's
version-4 scheduling or a synthetic event/completion queue.

### 21.7 Continuation round 2: native modeset transaction

The native server's existing single-desktop boundary accepts only
RR_Rotate_0 without a client transform. Its xf86CrtcRotate service must
implement the identity/translation branch of X server 1.7.7 xf86Rotate.c:
retire an old rotation shadow through the driver's destroy callback,
publish mutually inverse fixed/floating transforms and bounds, and release
old filter parameters. Rotation/Render shadow composition still requires
the shared server's complete rotation services and must refuse before
changing retained state. This does not add a second modesetter.

ATI's drmmode_set_mode_major remains the encoder of the mode request.
Native libdrm failures must become FALSE, never a negative errno interpreted
as TRUE. Gamma/connector DPMS failures and a latched server fault stop the
transaction; temporary connector arrays are released on every exit. The
retained CRTC state is rolled back on a refusal. A failed gamma operation
precedes SetCrtc; a failed SetCrtc must not turn on connector DPMS or mark
the CRTC active. Kernel ownership/master and reservation checks remain in
the real DRM ioctls. Native views must not survive a placement-changing
SetCrtc: the accelerated front already has no persistent view, while the
shadow path needs upload-scoped views before production activation.

The actual-module fixture shall run the original ATI mode callback and
VT callbacks over real framebuffer/CRTC ioctls, with errors and retained
resource lifetimes observed. It is component evidence until the complete
native scanout/cursor/cache retirement, whole-VRAM transfer and server
PreInit/ScreenInit/CreateScreenResources integration are connected.

Sources: [Linux KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[DRM master rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
the exact retained X server 1.7.7 xf86Rotate.c:373-529 and ATI 6.14.6
drmmode_display.c:317-450. Every upstream view change is recorded in
PATCHES.md; original archived files stay byte-exact.

Shadow fallback uses the same upload-scoped lease policy as the cursor:
the shared shadow service may register a paired begin/end access callback
around its pinned packed-copy algorithm. It calls end exactly once after
a successful begin, including copy failure, and retains damage on any
failure. The Radeon begin callback maps the current front BO through real
libdrm/TTM; end unmaps it before the serialized update returns. Neither
initial BO allocation nor resize retains a front view. The native shadow
window validates the mapped size, pitch, row and offset. This preserves
the upstream software fallback without a stale view across KMS pinning.

DRI2 registration must precede EXA initialization, as ATI's original
RADEONScreenInit_KMS does. Registration stores callbacks/metadata after
the real primary-master check; it grants no drawable or BO access. DRI2
operations require a ready EXA screen. This ordering prevents a valid KMS
ScreenInit from silently disabling DRI2 merely because EXA initializes
later in that same upstream function.

The connected model's ordinary DMA page runs use a shared memfd backing,
so its vmap service can construct real contiguous virtual aliases of
several noncontiguous runs. Every page is checked against its DMA record;
partial mapping failure releases the alias. Writes through either alias
are immediately visible, and unmap releases only the view. No production
allocation limit, TTM policy or copy-back simulation is introduced.

**Amendment (fx-r300 c21, lead decision 2 of 2026-11-29): the rotation
shadow follows upstream.** ATI 6.14.6's `drmmode_crtc_shadow_allocate`
(drmmode_display.c 503-544) allocates the rotation BO in VRAM, maps it with
`radeon_bo_map(rotate_bo, 1)` for the shadow's whole lifetime and hands
`rotate_bo->ptr` to xf86Rotate.c as `rotatedData`;
`drmmode_crtc_shadow_destroy` (575-590) unmaps it with the BO. That
persistent CPU view is admitted as the one exception to the upload-scoped
view rule above. Reason: the view never crosses a placement change of its
BO. The rotation BO is the scanout of a rotated CRTC (`rotate_fb_id`), so the
module keeps it pinned while it is scanned out. A rotation, unrotation, mode
change, VT leave (`xf86RotateFreeShadow`, HAVE_FREE_SHADOW) or close first
destroys the shadow, and with it the view, before the CRTC scans another
framebuffer, exactly as upstream orders it (xf86Rotate.c `xf86RotateDestroy`
before `set_mode_major`'s SetCrtc on the front). The redisplay itself draws
into the shadow with the GPU (R300 Composite, 21.33); the view is what
upstream's software fallback would use. No ATI patch is added. The
evidence is the step 4b host proof of 21.33.

### 21.8 Continuation round 3: retained native DRI2 attachments

The native renderer needs a retained DDX back-buffer attachment before the
live PRESENT chain can replace the legacy direct-scanout path. Add a private
server lease over the existing DRI2 drawable/buffer registry. Acquisition
returns only a monotonically allocated token and copied name/pitch/format/
geometry, never a borrowed DDX or BO pointer. It retains one drawable
reference and permits one presenter per drawable. Buffer replacement is
refused while the lease exists; a copy validates the current drawable,
master, VT, EXA CPU access and geometry again. Release drops that reference.

Mode changes, VT leave, 3D borrowing and stopped screen teardown invalidate
leases before the DDX changes ownership or frees its buffers. Invalidation
does not touch imported client GEM handles: upstream GEM retains those BOs
until their own last handle closes. Tokens never wrap or become valid in
another screen generation. No successful completion event is synthesized.
The existing serialized display/DRM reservation is required around every
entry, including cancellation; this service is not a new scheduler.
The copy call also names its expected drawable: a token for an old screen
pixmap cannot copy into a replacement front. ATI revalidates that front
against its current front BO on every submit. The shared CRTC mode/origin
entry points refuse live EXA CPU access and invalidate attachments before
invoking a hardware-changing callback, including direct desired-mode calls
which do not pass through the native server's SwitchMode wrapper.

ATI's private endpoint validates its real KMS/EXA primary/master state and
uses this lease to expose the actual DRI2 VRAM back buffer. Submission
executes the original DRI2 CopyRegion and flushes ATI's indirect CS. Keep
the pinned previous-front radeon_bo_wait; the source writer is ordered by
the actual kernel reservation fences. A submitted copy is not evidence
of a vblank, a displayed frame or full server activation. The host proof
must open the name on a separate primary, observe authentication refusal,
authenticate via the master's real magic ioctl and verify independent
handle lifetime after the DDX lease and buffer are destroyed.

This component remains usable only after the shared whole-VRAM takeover
transaction and full DDX lifecycle exist. Neither native admission nor the
Gallium wire/API is changed by adding it. The missing version-4 DRI2
client/resource scheduler remains a separate dependency. References:
[DRM file/master and GEM sharing](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[reservation synchronization](https://docs.kernel.org/6.1/driver-api/dma-buf.html),
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
and the retained ATI 6.14.6 radeon_dri2.c create/destroy/copy callbacks
(especially the full-front throttle at lines 472-487).

### 21.9 Continuation round 4: connected Gallium/DDX component proof

Before native takeover can be admitted, test the retained attachment with a
real Mesa 21.3.9 r300 context rather than only a CPU-written source pattern.
The supplemental host adapter opens a separate real primary, authenticates
its magic through the DDX master, and forwards the Gallium personality's
ioctls to that file. Its MAP/UNMAP bridge borrows the existing native kernel
BO views; it is explicitly not the ILP32 process mapping/wire oracle. Linux
GEM permissions, command validation, reservations, TTM placement, CP/IB and
fence delivery remain the actual module's. Private PRESENT fallback must
fail, so a successful frame proves import of the offered DDX back name.
The official `--gallium-ddx` test option preserves its ordinary ILP32 tier
and adds an LP64 executable for the existing LP64 Gallium host library;
never load that library into the i386 executable. The sandbox-only runner
executes just the supplemental LP64 tier, leaving ILP32/H1 to the lead.

Render a clear and a triangle, let Gallium's current presentation blit write
that imported VRAM back, then call the retained DDX submit endpoint. Check
the actual front's independently predicted pixel values after the original
DDX CopyRegion/CS path. Reject a wrong sharing name and the unauthenticated
file, check CPU exclusion, and destroy the context before closing its file
or releasing the attachment. Audit the dynamic module's external boundary
against the executable's definitions before loading it. Keep library code
in its existing shared object, with its hidden internal libdrm symbols;
do not include or duplicate another libdrm C composition in the executable.

This proves connected rendering/storage/copy components. The current
Gallium direct-target fence wait remains observable and is not removed by
test glue. Complete fbdev takeover, native Probe/PreInit/ScreenInit and the
shared client/event scheduler are still necessary before changing the
production PRESENT transport or its protection. The existing pinned DDX
previous-front wait remains unchanged. No displayed-frame or hardware
result follows from the host raster/CP model.

Sources: [Linux GEM/master rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[reservation synchronization](https://docs.kernel.org/6.1/driver-api/dma-buf.html),
the retained Mesa r300/radeon winsys resource_from_handle/flush paths,
ATI 6.14.6 radeon_dri2.c:438-499 and the existing private Gallium frontend.

The host 3D model must execute, rather than silently ignore, the GPU blit's
textured point sprite. Extend only the documented single-indirection
2D nearest/clamp sampler for unsigned 8:8:8:8 surfaces, with channel swizzle,
pitched linear/macro/micro storage and GA point-coordinate stuffing. Reject
other filters, formats, levels, coordinate sources and shader operations.
The new connected fixture checks the model's unsupported-operation count
as well as front pixels. Reference the retained AMD R3xx register manual:
GA_POINT_S/T0/1 and GA_POINT_SIZE (lines 1070-1110), GB_ENABLE
(1243-1320), TX_FILTER0/FORMAT0/1/2/OFFSET (2581-2990), US_CODE_ADDR/OFFSET
(3480-3515) and US_TEX_INST (3625-3650). The AMD PDF endpoints were checked
online but returned HTTP 403; use the already retained text and hashes,
cross-checked with the pinned Mesa r300_render.c:1197-1204 encoder. This
model is a test oracle, not a replacement driver or silicon qualification.

### 21.10 Native EXA offscreen use accounting

Implement the remaining shared ExaOffscreenMarkUsed import over native
resident locked areas. X server 1.7.7 exa_offscreen.c:471-481 updates an
associated area's last_use from a screen counter; driver-managed pixmaps
have no such EXA area and are unchanged. The native screen owns the
counter. Resolve a resident pixmap to an allocated area only when its
entire addressed image lies inside that area's usable interval. A front,
foreign/invalid pixmap, gap, overlapping span, inactive/faulted screen or
EXA_HANDLES_PIXMAPS BO must not acquire area ownership or update another
allocation. This does not add eviction or make an unimplemented migration
path succeed. Preserve unsigned counter wrap as upstream. Test against
distinct area records and explicit invalid/driver-managed cases.

### 21.11 Continuation round 5: shared fixed-point Render transforms

Complete PictureTransformPoint through pixman 0.46.4, the release already
retained for native regions. The primary X server 1.7.7 render/matrix.c:76-81
delegates directly to pixman_transform_point. Retain the original matrix
source and its notice, pin its file/blob hashes, and generate only that
function and its complete integer helper closure. Retain upstream affine
rounding, signed projective division, zero-divisor refusal, 48.16 saturation
and final 16.16 range checks, including upstream's output-on-failure
semantics. Native glue supplies matching integer records with explicit
copies; no incompatible pointer alias or floating-point approximation.

The public entry refuses NULL records before entering upstream arithmetic.
Every non-NULL 16.16 vector fits the imported 31.16 precondition, so no
assertion can add a production abort/panic path. Give selected helpers
internal linkage. Test affine and projective cases against independent
integer/rational expectations, negative ties, zero divisors and overflow;
audit the raw server, sibling libraries and Radeon module for duplicate
definitions before localization. This resolves one server service only;
it neither changes display ownership nor admits rotation/compositing or
the unfinished native KMS lifecycle.

Research: [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[pixman upstream release announcement](https://www.mail-archive.com/pixman%40lists.freedesktop.org/msg04824.html),
and [exact tagged source mirror](https://github.com/X11Libre/mirror.fdo.pixman/blob/pixman-0.46.4/pixman/pixman-matrix.c).
The release tag resolves to 9cc163c9da0fb4da430641715313d95a6ec466d9;
its region32 file is byte-identical to this repository's retained input.

### 21.12 ATOM display component evidence

Replace the two ATOM fixtures' absent display metadata with synthetic,
explicitly versioned ATOM_SUPPORTED_DEVICES_INFO 1.1 and ATOM_FIRMWARE_INFO
1.1 tables as defined in Linux v6.1.100's original atombios.h. Provide a
DACA/VGA and internal-TMDS/DVI-D connector with distinct mux identifiers,
and explicit reference/input/output clock limits. The real Radeon parser
must construct the connector/encoder graph, the real KMS ioctls and ATI
mode/VT/cursor/EXA/DRI2 callbacks must run, and the connected Gallium tier
must verify rendered front pixels for R423 and RV410 as for COMBIOS.
Retain an explicit absent-table negative case; no fabricated DRM object
or success callback replaces parsing. These synthetic metadata/clock
values are test inputs, not a board-ROM or monitor/panel qualification.
The native DDX fixture must derive ChipFamily from the actual device ID,
using the original ATI table, instead of calling every board RV350.

Sources: [Linux v6.1.100 ATOM layout](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/radeon/atombios.h),
radeon_atombios.c:880-1078 and radeon_display.c:843-855 in the same pin,
and the [KMS object model](https://docs.kernel.org/6.1/gpu/drm-kms.html).

### 21.13 Continuation round 6: shared rotated packed shadow service

Retain `miext/shadow/shrotate.c` byte for byte from the already hash-checked
X server 1.7.7 archive, and build its general rotation/reflection algorithm
once in the shared shadow translation unit. This supplies the existing
`shadowUpdateRotatePacked`/Weak ABI for 1/4/8/16/32-bit packed pixels; the
original word-based routine does not implement 24-bit rotation. Existing
unrotated 24-bit packed uploads stay supported. Accept exactly one RandR
rotation and optional X/Y reflection, with zero normalized as upstream's
shadowAdd does. Do not enable CRTC rotation or claim a Render compositor:
their scratch/transform/damage lifetimes are still separate missing work.

Reuse the existing screen/VT/instance/damage and paired-access transaction.
Validate the selected copy function and geometry before registering damage;
reject inconsistent function/format/rotation combinations without publishing
state. Window callbacks must return aligned, nonempty word ranges and any
fault must stop the copy, retain damage and unwind a successful view begin.
Recursive mutations remain rejected. The rotated output geometry is derived
from the source and quarter-turn; window providers own placement bounds.

List deterministic safety adaptations separately from the pristine source:
native pixmap access and private core name; checked bank callback with its
output size initialized on every call; signed 64-bit source-word indices
instead of pointers that can walk outside the allocation or 32-bit indices
that overflow at an extreme padded pitch;
zero padding only beyond the rotated logical width, avoiding the original
rounded-edge reads beyond the first/last row; a defined zero result for the
32-bit word shift. Valid pixel traversal, rotation/reflection directions and
word expansion remain upstream's. Test all 16 rotation/reflection choices,
five source formats, odd/tiny dimensions and padded pitches against an
independent per-pixel coordinate oracle, plus callback/VT/access/teardown
failures and raw nm/sibling/module duplicate-definition checks.

Primary research: [exact tagged X server source](https://github.com/XQuartz/xorg-server/blob/xorg-server-1.7.7/miext/shadow/shrotate.c)
(read online and compared with the retained archive),
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [Linux KMS ownership](https://docs.kernel.org/6.1/gpu/drm-kms.html).
The read-only Resource Kit `wrkc24_3.htm:202-212` retains the established
in-memory fallback model; no private material is imported.

### 21.14 Continuation round 7: native CRTC cursor transforms

Restore the pinned `xf86Cursors.c` rotation/reflection image algorithms and
its transformed-position branch in the shared server. Retain the hotspot
from a successful native mono/ARGB cursor selection, and use the CRTC's
actual `f_framebuffer_to_crtc` matrix, then the original inverse cursor
rotation for hotspot subtraction. Select the original
`pixman_f_transform_point` from the already pinned pixman-matrix.c alongside
the integer helper closure. Kernel execution uses the existing private
software floating-point runtime, with the ordinary instruction/import and
raw-symbol audits; no second pixman library or hardware algorithm is added.

Before any floating-to-integer conversion, check finite values, homogeneous
division failure and the rounded integer range. Preserve upstream's
`floor(value + 0.5)` rounding for negative values as well. An unrepresentable
position hides that head rather than programming an invalid position. Faults
stop dispatch before a later head; hidden/away cursors stay hidden. Validate
one RandR rotation and optional reflections before registration or upload.
Do not infer transforms from the mode or alter the CRTC matrix here.

Support the native Interleave0 whole-plane bitmap layout for both reads and
writes in the rotated mono path, in addition to the pinned interleaved
layouts. Keep retained images independent of caller memory, including
overlapping reloads; geometry/type/VT/fault preflight precedes selection.
Test 32/64 mono and mono-to-ARGB images, nonsquare ARGB images, all sixteen
rotation/reflection combinations, transformed hotspots, clipping, fractional
rounding, singular/nonfinite/extreme matrices, OOM, reload and teardown
against an independent coordinate and packing oracle.

This is a cursor service prerequisite, not a CRTC shadow compositor or the
missing `xf86ForceHWCursor` software-sprite selection/lifetime service.
The shared whole-VRAM transfer, production activation and PRESENT chain
remain subject to 21.7 and the outstanding shared-service interfaces.

Primary research: the [exact tagged server cursor source](https://github.com/XQuartz/xorg-server/blob/xorg-server-1.7.7/hw/xfree86/modes/xf86Cursors.c)
(read online and compared with the retained file), pinned pixman
`pixman-matrix.c:825-849`, [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [Linux KMS ownership](https://docs.kernel.org/6.1/gpu/drm-kms.html).

### 21.15 Continuation round 8: shared RandR transform records and composition

Implement the pinned server 1.7.7 `randr/rrtransform.c` lifecycle and complete
rotation/reflection/client-matrix/viewport composition in the shared transform
unit. Use the existing pixman 0.46.4 matrix source and private software floating
point runtime; compile each helper once, with no external pixman definitions.
Restore RRTransformRec's filter/parameter/geometry members and matching floating
matrix records. Init/copy/fini must own filter parameters independently; failed
allocations preserve the old record and finalization is repeatable. Filters are
borrowed, pinned server records, as upstream.

A checked native entry point builds all matrices in local records, validates
one rotation plus optional reflections, viewport coordinates in -32767..32767
and positive signed 16-bit dimensions, checks finite/invertible client matrices,
and publishes all three matrices and the nontranslation classification together.
Derive the client's floating matrix/inverse from its authoritative fixed matrix,
as RandR's SetCrtcTransform path does, rather than trusting inconsistent cached
floating values. Preserve the pinned transform order and homogeneous rescaling
on fixed multiplication overflow. Use floating absolute value in that rescale
(the old source uses integer abs on a double); reject nonfinite/zero divisors
and unrepresentable conversion before a C integer cast. Widen pixman's identity
comparison subtraction so full-range 16.16 matrices cannot overflow it.

The identity CRTC path must consume this same checked computation. CRTC creation
initializes both owned transform records and destruction frees both. Continue
to refuse shadow-dependent mode changes until the CRTC/Render compositor and
placement/view lifetimes exist: correct matrices alone do not authorize them.

Primary research: [RandR 1.3.1 specification](https://www.x.org/releases/X11R7.6/doc/randrproto/randrproto.txt)
(rotation/reflection and projective transforms), [X.Org server lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
the [pinned rrtransform source](https://gitlab.freedesktop.org/xorg/xserver/-/blob/xorg-server-1.7.7/randr/rrtransform.c)
and the retained server archive (SHA-256 in UPSTREAM.json), and
[pixman matrix source](https://raw.githubusercontent.com/servo/pixman/master/pixman/pixman-matrix.c)
compared with the already retained exact 0.46.4 source. The web reader could
retrieve the specification, design and pixman mirror; exact server/tag readers
failed, so the retained archive is the version authority. No repin is made.

### 21.16 Continuation round 9: registry aperture transfer and alias lifetimes

The first takeover prerequisite belongs in the shared resource registry. Add
an atomic `registry_replace_mmio` operation on an exclusive MMIO claim only
after its successful quiesce proof has returned. Replace its range, owner and
generation together in the same slot, returning a CLAIMED successor. Check
all other reservations before allocating the new generation or changing any
record. Failure preserves the old proven QUIESCING claim and the caller's
output; no release/claim interval admits an unrelated writer. A full resource
table must not prevent replacement of an existing slot. Quarantine, firmware,
discovery, ACTIVE, CLAIMED and unproven QUIESCING claims cannot use this path.

An active exclusive aperture can lend bounded CPU alias references through
`registry_mmio_view_open/valid/close`. These are references to one owner, not
new overlapping exclusive claims or permissions to access a BO. Retain an
immutable parent handle/generation, half-open physical interval and fresh view
generation in a bounded private table. Opening validates containment and
leaves output untouched on failure. Every parent quiesce, release, explicit
takeover and atomic replacement is refused while any view is retained. Closing
marks a view draining before calling the caller's drain/revoke proof outside
the IRQ lock; the parent stays pinned throughout the callback. Recursive close
fails. A failed proof retains the pin and quarantines the parent. A successful
retry can retire that alias but cannot revive the quarantined owner. Parent
quarantine invalidates all view access immediately without freeing references.
Reused view slots, edited descriptors and old parent/view generations fail.
Validity is a snapshot, not an access critical section: the owning subsystem
must serialize actual mapping access against quarantine/close and count its
readers until the close proof drains them.
Proof/context pointers are used only during close and never retained in the
registry, including on failure; no module callback survives its invocation.

The production out-of-probe fbdev worker must still stop the accelerator and
retire scanout/cursor/cache/console/presenter mappings before replacing the old
claim. Only after native KMS initialization may it activate the whole-aperture
claim, pin the actual front BO, validate its VRAM placement/geometry/cache type,
open the contained registry view and publish it through delegated fbdev glue.
The registry view does not establish BO placement, mapping attributes, CPU/GPU
exclusion or a confirmed display mode. The reverse path first withdraws and
closes every view, stops DMA, proves idle, then replaces the claim with the
confirmed firmware frame. A failed restore keeps resources withheld or
quarantined; these primitives do not automatically publish a CPU writer.

Research: Linux 6.1 [aperture ownership](https://docs.kernel.org/6.1/driver-api/aperture.html)
requires removing the old framebuffer driver before native initialization;
[KMS framebuffer objects](https://docs.kernel.org/6.1/gpu/drm-kms.html)
retain real backing objects and validated metadata. The
[X.Org VT lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
retires cursor/cache and mapping access on leave. These establish the lifetime
requirements; the registry token/state API is CiukiOS platform glue. The
read-only Windows 98 Resource Kit `wrkc24_3.htm:202-212` confirms shared software
drawing and initialization fallback, without granting concurrent framebuffer
ownership. No upstream algorithm or release pin changes in this continuation.

The existing eight-owner rollback fixture relies on section GC to link only
the real release helper. Its optional ASan run must use ELF `-z start-stop-gc`:
otherwise GNU ld's conservative start/stop retention roots sanitizer metadata
for unrelated driver operation tables and their unlinked dependencies. This
is the [documented ELF metadata GC behavior](https://lld.llvm.org/ELF/start-stop-gc.html).
Keep all sanitizer instrumentation and the fixture's normal leak detection;
do not supply success stubs for unused driver services or disable sanitizer
global checking. The default UBSan path remains supported as well.
The standalone PCI BAR fixture must reserve registry boot backing before
`registry_init`, matching kmain; an unallocated table cannot produce a PCI
inventory and must not be mistaken for a BAR-sizing regression.

### 21.17 Continuation round 10: fbdev aperture transaction

Extend the shared fbdev mode transaction before native activation. A worker
outside Probe/PreInit calls the existing `fbdev_change_begin`: this stops the
old accelerator, drains entered jobs/DRM transactions, retires flip/cursor/cache
state through the owner's stop, revokes console and framebuffer mappings and
proves the framebuffer claim idle. Only then may
`fbdev_change_take_aperture(start, bytes, owner, out)` atomically replace that
exclusive claim with a containing, page-aligned aperture. It returns a private
immutable handle/generation/range token and a CLAIMED resource, not permission
to publish pixels. Failure leaves the admitted change and old claim untouched;
the worker must confirm/commit a restored mode or leave output withdrawn.
The caller activates the resource before hardware access, retaining all module,
BO, mapping and device lifetimes. The token retains no module pointer/callback.

While the native token is outstanding, keep submissions and framebuffer access
withdrawn. Generic change commit/withdraw/reset/end cannot reopen the display
or release the native owner's claim. Firmware is barred until
`fbdev_aperture_quiesce(token, proof)` returns successfully. Its proof runs
outside the presenter and registry locks and must stop DMA, retire all retained
views/BOs and mappings, and confirm firmware register restoration. Registry
quiescence itself refuses views still pinned; the caller must close them first.
Refuse recursive stop/restore/end and stale/edited tokens. A false proof keeps
the aperture quarantined and the display withheld. A busy refusal preserves
the lease for a later stop. No callback or context is saved past the call.

After successful stop, the firmware broker may restore and validate a mode.
`fbdev_aperture_restore(token, confirmed)` atomically narrows the stopped claim
to the confirmed, contained linear framebuffer with a fresh generation, maps
and activates it, then publishes it to the console. Check geometry, overflow,
window capacity, and physical containment before replacing ownership. Only a
successful publication consumes the token and permits `fbdev_change_end`.
Failed mapping/activation retains quarantine and the closed transaction; a
failed firmware restore must not call the publication operation. This API does
not itself run firmware or attest that a mode was confirmed: that remains the
firmware broker's existing contract, as for `fbdev_change_commit`.

This completes the shared withdrawal/atomic-transfer/confirmed-return building
block, not a native activation worker or delegated KMS framebuffer publication.
Native activation still needs a pinned real front BO, validated placement/cache
attributes and a registry view, CPU/GPU arbitration, and integrated module/VT
lifetimes before it can end this transaction and enable drawing. Do not call
these new services from the existing radeon2d Probe callback, manufacture a
front BO, or set kms_provider merely because transfer primitives now exist.

Research: [Linux 6.1 aperture ownership](https://docs.kernel.org/6.1/driver-api/aperture.html)
requires retirement of conflicting generic framebuffer access before native
initialization. [Linux 6.1 KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html)
requires backing-object lifetimes rather than a bare framebuffer address.
[X.Org's VT lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
requires stopped cache/cursor/mapping access on leave. These sources establish
the ordering; the token API is CiukiOS platform glue, with no upstream algorithm
or source-pin change.

### 21.18 Continuation round 11: retained native front BO

Before delegated fbdev publication, provide a private front-buffer lease in
the KMS module. Acquire through the native DDX primary file only while it is
master, using the real framebuffer ID and active CRTC. Retain the framebuffer
lookup reference and an additional Radeon VRAM pin; never create a synthetic
front object. Validate single-plane linear packed RGB, geometry, BO extent,
visible VRAM containment and the TTM I/O mapping's physical/cache request.
The returned immutable descriptor has a nonreused token, framebuffer/CRTC
identity, geometry, format, physical interval and TTM cache request. It is metadata,
not permission for an unguarded CPU mapping. Failed acquisition leaves output
unchanged. An outstanding lease prevents its file close and module unload.

CPU access is a synchronous callback, with no callback/context retained.
Revalidate the descriptor, file/master, active CRTC and BO placement, try the
BO reservation without waiting, and refuse while any reader or writer fence
is unsignaled. Map through TTM, verify its physical interval and cache request,
run the callback under the reservation, then unmap and release it on success
or callback error. Refuse reentrant access/release and native transport
mutation while this callback runs. This preserves implicit synchronization
without adding a completion wait per frame. Dropping master or changing the
CRTC invalidates access immediately but leaves the pin retained for explicit
retirement. Release removes only this service's pin and framebuffer reference,
including after master loss. Owner-initiated loss first requires the existing
owner's stopped-DMA/fence-completion policy; framebuffer/BO destruction remains
upstream TTM work. A terminal layer BUG/hung operation retains the lease and
module for this boot, as it retains every other module resource.

This is the real-BO lifetime prerequisite, not fbdev publication or a native
activation worker. The worker must retain its module/binding, open and retain
the contained registry view, serialize publication/access/withdrawal against
quarantine and all display jobs, and retire that view before releasing the BO
lease and stopping the aperture. A successful component lease must not enable
`kms_provider` in today's UMS Probe or reopen the aperture transaction.
The descriptor's `ttm_caching` deliberately records TTM's request, not an
attestation of the applied PTE/MTRR type. The existing platform may strengthen
WC to UC; the owner `io_map` seam discards that result. Delegated publication
still needs an authoritative applied-type query before creating any alias.

Research: Linux 6.1 [KMS framebuffer lifetimes](https://docs.kernel.org/6.1/gpu/drm-kms.html)
and [reservation synchronization](https://docs.kernel.org/6.1/driver-api/dma-buf.html),
compared with the exact retained v6.1.100 `drm_framebuffer_lookup`,
`radeon_bo_pin/unpin`, `radeon_ttm_io_mem_reserve` and legacy/ATOM CRTC base
updates. Use upstream TTM mapping and pinning; the lease/access protocol is
CiukiOS platform glue. No register algorithm or upstream source changes.

### 21.19 Continuation round 12: authoritative I/O mapping query

Before publication, preserve the applied cache result from the existing
kernel mapping service. Add private `linuxdrm_iomap_query(address, bytes,
physical, applied)` for use within a serialized layer operation. It only
describes a nonempty interval contained in a live layer mapping of the current
device; it neither pins that mapping nor authorizes access. Reject overflow,
unknown/unmapped addresses, device loss/quarantine, missing provenance, WB and
unknown cache types. Outputs remain unchanged on failure. The caller retains
the module, BO reservation, mapping and external display/registry exclusion
through query and use. Pointer reuse is not an identity token.

Record physical address and applied type for platform-created mappings.
Append optional owner `io_query` for owner-created and whole-BAR mappings;
it must describe its actual retained mapping, never infer a type from the
request. Without it, old owners continue mapping but query fails truthfully.
Validate its physical result against the layer's original mapping interval.
Radeon's on-demand owner records the kernel's per-map WC/UC result and physical
interval, forwards this query through the existing grant/owner/platform chain,
and rejects queries after unmap or hold retirement. The owner adapter retains
the grant and forwards its `io_ctx` to map, query and unmap for the entire
module lifetime, including failed-load cleanup. Front acquire/access check
the applied mapping query before exposing pixels. Whole-BAR mappings lacking
an authoritative owner query remain undescribed. No public SDK ABI changes.

Research: [Linux 6.1 device I/O](https://docs.kernel.org/6.1/driver-api/device-io.html)
requires explicit mapping lifetimes; [x86 PAT](https://docs.kernel.org/6.1/x86/pat.html)
tracks memory types to avoid conflicting aliases. The retained v6.1.100
`ttm_bo_util.c:283-310` chooses an ioremap from `bus.caching`, while
`radeon_ttm.c:268-295` supplies that request. Neither proves the platform's
applied type. Preserve the platform result, without changing those upstream
bytes. This prerequisite does not enable native activation or publication.

### 21.20 Continuation round 13: delegated front publication and withdrawal

Add private fbdev native-front services within the outstanding aperture
transaction. A publication owns a page-covering registry view under that
same exclusive aperture; it never makes a second exclusive framebuffer
claim or a persistent CPU alias. Its provider retains the actual front BO,
primary file, module and binding until successful withdrawal. Publication
first validates the front geometry and a synchronous access to the real
BO, including authoritative physical/applied UC or WC mapping metadata.
The mapping callback describes the actual BO's byte extent and every
geometry/colour-layout field; compare these with the requested publication
before invoking any pixel callback. A contained physical address alone
cannot establish that the BO backs the complete requested frame.
No retained mapping or callback invocation on failure is reported as success.

The private API is `fbdev_native_publish(aperture, frame, provider, ctx,
publication)`, `fbdev_native_snapshot(publication, out)`,
`fbdev_native_access(publication, pixels_callback, ctx)` and
`fbdev_native_withdraw(aperture, publication)` (fbdev_native.h). The mapping
provider type is `int (*)(void *, fbdev_native_map_fn, void *)`; its mapping
callback receives `const struct fb_device *actual` and an applied cache type.
The pixel callback is `int (*)(void *, const struct fb_device *)`.

The provider's access operation calls its supplied mapping callback exactly
once, under the real BO reservation and after testing every reader/writer
fence. The callback sees only a local fb_device copy and a transient pointer;
neither may escape. fbdev holds its presenter throughout provider access,
validates the view both before and after the callback, drains CPU stores
before the provider unmaps/unreserves, rejects reentry and normalizes
positive provider errors to EIO. Descriptor and query outputs remain
unchanged on failure. Cache information is an applied platform result, not
TTM's request. The Radeon bridge uses the existing real front access and
linuxdrm_iomap_query within that access; it supplies no new map or GPU code.

Publication has a fresh nonreused generation. Snapshot returns geometry
without a mapping. Legacy fbdev and console mappings remain withdrawn:
their direct pointers, including the console's panic writer, cannot be
published as a BO-reservation protocol. The future native rendering worker
must consume the scoped service for every CPU operation before native
activation is admitted. This service does not end the aperture transaction,
pretend to run ATI ScreenInit, or enable the existing UMS Probe's provider.

Withdrawal takes the presenter, refuses reentry, invalidates the publication
before closing its registry view, and closes only after all synchronous
access has returned/unmapped. It never drops the provider's BO itself;
the worker releases that pin after successful withdrawal, then stops DMA,
settles fences, and uses aperture_quiesce/confirmed aperture_restore. A
quarantined parent remains quarantined after withdrawal. Retained provider
function/context addresses participate in K2's module-reference scan until
successful withdrawal, including error paths. A failed close retains them
and excludes access. No callback address or context survives successful
withdrawal. A stale token cannot access a later publication at the same BO
or CPU address.
If validation fails and closing the unpublished view also fails, retain
the internal record with token zero and leave the caller's output untouched;
`withdraw(aperture, 0)` is its explicit cleanup. Zero cannot withdraw a
successful publication. Generation exhaustion is a bounded refusal, never
token reuse.

Research: Linux 6.1 [aperture ownership](https://docs.kernel.org/6.1/driver-api/aperture.html),
[KMS object lifetimes](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[reservation synchronization](https://docs.kernel.org/6.1/driver-api/dma-buf.html)
and [PAT alias rules](https://docs.kernel.org/6.1/x86/pat.html) establish the
single owner, retained BO and scoped mapping requirements. Compare with
retained v6.1.100 drm_framebuffer_lookup/put, radeon_bo_pin/unpin and TTM
kmap/kunmap. The native token/callback protocol is CiukiOS platform glue.
X.Org's [VT lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
requires withdrawing access on ownership loss; its online 1.9.3 description
does not replace the pinned 1.7.7 ABI. No upstream source or pin changes.

### 21.21 Continuation round 14: DRI1/GLX entry points without a DRI1 screen

The native KMS link still imports seven DRI1 server-module entry points
and the GLX visual hook. They are referenced by `radeon_dri.c`,
`radeon_accel.c`, `radeon_crtc.c` and `radeon_driver.c`, which build
in the same ATI 6.14.6 objects. They are never used on a KMS screen:
`RADEONPreInit_KMS` (`radeon_kms.c` 660-679) opens the DRM master and
initializes DRI2 only, and `RADEONScreenInit_KMS` (`radeon_kms.c` 941-943)
initializes only `radeon_dri2_screen_init`. On Linux with xorg-server
1.7.7, the DRI1 module is loaded and resolves these entry points. However,
it creates no DRI1 screen private for a KMS screen.

The shared server provides that state. `DRIScreenInit` keeps its refusal
and publishes no `DRIScreenPrivKey` private (pinned `dri.c` 362-366).
Every screen's `DRI_SCREEN_PRIV` therefore stays NULL. The server defines
the pinned entry points with the branch upstream reaches for a NULL private:

| Entry point | Pinned xorg-server 1.7.7 source | Result without a DRI1 screen |
| --- | --- | --- |
| `DRIGetContext` | `dri.c` 2246-2253 | 0 |
| `DRIGetSAREAPrivate` | `dri.c` 2237-2244 | NULL |
| `DRILock`, `DRIUnlock` | `dri.c` 2191-2197, 2212-2218 | Return without DRM or SAREA access |
| `DRICloseScreen` | `dri.c` 640-763: whole body inside `if (pDRIPriv)` | No effect |
| `GlxSetVisualConfigs` | `glx/glxscreens.c` 228-233: compatibility stub kept for DDX drivers | No effect |

Two upstream entry points dereference the private without checking it:
`DRIFinishScreenInit` at `dri.c` 597-598 and `DRIGetDeviceInfo` at
`dri.c` 1569. Upstream reaches them only after a successful
`DRIScreenInit`, so calling them on a screen without DRI1 is a driver
error. CiukiOS has no panic path for it. It latches the current server
fault (`dri1_screen_absent`) and returns FALSE, without writing any
output. The xddx README lists this deviation.

`xf86LoaderCheckSymbol` still reports neither `GlxSetVisualConfigs` nor
`drmAvailable`. A GLX extension module is absent, so `RADEONDRIGetVersion`
(`radeon_dri.c` 1348) keeps disabling DRI1 at its first check. The
visual hook does not advertise GLX or DRI1, and none of these entry
points opens, maps, locks or authenticates DRM.

After this change the KMS link has 14 imports instead of 22. Eleven are
the module's native transport operations. Three are missing shared services:
`radeon_dri2_frame_event_handler` and `radeon_dri2_flip_event_handler`
(DRI2 v4 scheduling, 21.8), and `xf86ForceHWCursor`. The last needs the
ramdac sprite state (`CurrentCursor`/`SWCursor`/`ForceHWCursorCount`/
`HWCursorForced`, pinned `ramdac/xf86Cursor.c` 405-435). The shared cursor
model does not keep that state; it decides per request. This change does
not admit native activation, a DRI1 provider or the GLX extension.

#### 21.21.1 Lane regressions found by full suites and the official ILP32 tier

The earlier sandboxed continuations ran only selected suites and an LP64
model, so four of this lane's own changes broke tests nobody reran.
This continuation found and fixed them:

- **Shared LeaveVT** (`xddx/server.c`, 3822368e3). The lane made any fault keep
  the screen ACTIVE, so that a failed DropMaster does not hand back the
  display. That also changed the earlier contract for a non-physical port
  whose quiesce had already failed (a failed EXA marker). In that case
  LeaveVT completes, the VT is left and the error is still reported
  (`tests/host/mga_ddx_test.c` scenario). The fix compares the fault latch
  before and after LeaveVT. Only a fault that LeaveVT itself latches keeps
  ACTIVE/vtSema. Both contracts are tested: MGA leave, and Radeon's failed
  DropMaster in `radeon_kms_ddx_libdrm_test.c`. Remaining edge: if quiesce
  has already latched a fault, a later LeaveVT failure cannot latch its own,
  so that port still leaves the VT. Closing this needs a per-callback fault
  record in the shared server.
- **xf86Crtc.c view** (C1-C4) and **shrotate.c view** (W7-W14). These were
  documented as prose but not as `| ID |` rows in
  `third_party/xorg-server-headers/PATCHES.md`, which the shared-view
  provenance test requires. The rows are added; no generated byte changes.
- **Shared CRTC fixture** (`test_openchrome_ddx.py`). It compiled the server
  without the production `SERVER_DEFINES`. Without `RENDER`, the pinned
  `xf86CrtcSetScreenSubpixelOrder` body is compiled out, so the lane's
  subpixel-order assertions could not pass. The fixture now uses the
  production configuration and its `native_helpers.c` unit.
- **Official ILP32 KMS tier** (`test_radeon_kms.py`, the first lead rerun).
  It did not link. For i386 ASan, clang passes `--export-dynamic`, while
  x86_64 uses the runtime's `.syms` list. Every global function then
  becomes a `--gc-sections` root, and the native DDX/fbdev fixture objects
  pull in services the executable never calls. The ILP32 link adds
  `--no-export-dynamic`; GNU ld still exports symbols that linked shared
  libraries reference, including the sanitizer's malloc. The USERPTR case for
  an address above 4 GiB now follows Linux i386, the kernel's own model:
  `radeon_gem_userptr_ioctl` checks no range, and
  `mmu_interval_notifier_insert`, `get_user_pages` and `find_vma` take
  `unsigned long`, so the address is truncated to the caller's own memory.
  On LP64 it stays -EFAULT. The live Gallium fixture now opens its module
  with `RTLD_NODELETE`, as a process keeps it until exit. Before this,
  repeated dlclose unmapped Mesa's `pthread_once` globals and LSan reported
  their allocations as unsymbolizable leaks. Only the existing named upstream
  suppression remains.

#### 21.21.2 Completion after the interrupted final run (2026-11-28)

The final sequential rerun was cut short when systemd-oomd stopped every
lane at 00:26 on 2026-11-28, during `test_render3d.py`. The rerun was
finished, and every other host suite that compiles `fbdev.c`, includes
`display_test.c` or `fbdev_test.c`, or checks the shared generated views
was run as well. That found three more defects from this lane, all fixed:

- **`display_test.c` generation stub** (continuation 13). The fixture
  gained `gen_alloc` for `fbdev_native_publish`. The three present-mode
  includers (`display_present_modes_test.c`, `display_present_frames_test.c`,
  `display_capture_system_test.c`) define their own counting allocator, so
  they stopped compiling (`test_render3d.py` owner test,
  `test_presenter_display.py`). The stub is now compiled only without
  `DISPLAY_PRESENT_MODE_TEST`. It stays unreachable in this fixture,
  because the registry view it follows is refused.
- **Shared-view provenance in `test_vesa_ddx.py`**. The pixman matrix
  view (continuation 5) has its own patch namespace
  (`third_party/pixman/PATCHES.md`, M1-M5) and no `Patches applied` line.
  `C5` (the trailing-whitespace pass) had no table row. The expected ID set
  lacked C1-C5, H26-H28 and W7-W14. The test now checks the pixman view
  against its own document. The C5 row and the missing IDs are added.
- **Reused patch IDs**. Continuation 8 labelled the `rrtransform.c`
  adaptations T1-T4, but T1-T8 already identify the `fi1236.c`,
  `msp3430.c` and `tda9885.c` rows. Set-based provenance checks cannot
  see such a collision, and the table attributed rrtransform's changes to
  other files. The generator and PATCHES.md now use R1-R4, with table
  rows. Only the view's header comment changed, not a code byte.

Three failures in the same runs are not from this lane and are identical
on `main`. `test_render3d.py` `test_registry` expects the literal
`nv2d_nv61_backend()` call, which fx-kmod K2 (84addcd82) moved behind the
NV61 operations table. `test_presenter_display.py`
`test_window_present_families` finds DRM driver tables in `intel2d`,
`linuxdrm` and `vmwaresvga`, which its family list does not name.
`test_bootmap3.py` expects `{voodoo_buffers_reserve,` in `core/main.c`.
They are reported to the lead and not edited here.

### 21.22 Continuation 15: the three shared services, LeaveVT's fault record, patch-ID uniqueness

The directive asks for `xf86ForceHWCursor` and the two DRI2 event handlers
"with their client/drawable/event lifetimes, as X.Org 1.7.7 implements
them". The pinned server archive (SHA-256 in
`third_party/xorg-server-headers/UPSTREAM.json`) settles both.

**DRI2 is version 3 in 1.7.7.** `hw/xfree86/dri2/dri2.h:74` defines
`DRI2INFOREC_VERSION 3`: CreateBuffer, DestroyBuffer, CopyRegion and Wait,
with no ScheduleSwap, GetMSC or ScheduleWaitMSC. Its lifetimes are a
refcounted drawable private (`dri2.c:97-132`), buffers reused or destroyed
on each GetBuffers, and a `dri2DrawableRes` resource on the X drawable that
destroys the private with the drawable (`dri2ext.c:175, 195, 427`). There
are no events. The shared native registry (21.3) already implements this
for native pixmap drawables (the native composition has no X protocol
client; its client is the present path).

The 1.7.7 tree also ships no `include/list.h`. ATI 6.14.6 needs both
`DRI2INFOREC_VERSION >= 4` and `HAVE_LIST_H` for its scheduler
(`radeon_dri2.c:60-62`, `configure.ac:236-247`), so on the pinned server it
compiles lines 503-1307 out, including `radeon_dri2_frame_event_handler` and
`radeon_dri2_flip_event_handler`. `drmmode_display.c:1437-1478` still names
both from its vblank and flip callbacks. libdrm calls those callbacks only
for `DRM_EVENT_VBLANK` and `DRM_EVENT_FLIP_COMPLETE` on the DDX's own DRM
file. The only ATI requesters are the compiled-out scheduler's
`drmWaitVBlank` calls with `DRM_VBLANK_EVENT` (`radeon_dri2.c:990, 1010,
1208, 1245`) and `radeon_do_pageflip`, whose only caller is the same block
(`:671`). The 1.7.7 loader opens modules `RTLD_LAZY`
(`hw/xfree86/loader/dlloader.c:136-142`): the two references stay unbound
and are never called.

The native composition is static, so the two references need definitions.
`third_party/xf86-video-ati-6.14.6/ciuki/radeon_dri2_events.c` defines both
with the upstream signatures. Each calls `xddx_unbound_symbol`, the shared
server's equivalent of a first call through an unbound lazy reference: it
logs ld.so's message and latches the `unbound_symbol` fault, so the server's
use of the device ends the bounded way. `event_data` belongs to the
scheduler that does not exist and is never touched. This is not a
successful stub. `test_radeon_ddx.py` proves on the KMS target objects that
nothing requests either event: no relocation names `drmWaitVBlank`,
`radeon_do_pageflip` has no caller, `drmModePageFlip` is reached only from
`radeon_do_pageflip`, and each handler has exactly one strong definition
(the scheduler block would add a second). Adopting DRI2 version 4 (X.Org
1.8 or later) would be a server pin change, not part of this port.

**xf86ForceHWCursor** (`ramdac/xf86Cursor.c:405-435`) needs the ramdac
screen record. The shared server now keeps it per screen
(`struct xddx_ramdac`): CurrentCursor (a retained copy of the platform's
mono planes and colours or ARGB image), SWCursor (initially TRUE as
`xf86InitCursor` sets it), isUp, x/y, ForceHWCursorCount and
HWCursorForced. The platform gives the sprite's cursor with
`xddx_cursor_set`, the server's `xf86CursorSetCursor` (`:296-374`). It
decides as upstream: vtSema, then ForceHWCursorCount or the driver's
UseHWCursorARGB or UseHWCursor with the size limit. It shows a hardware
cursor through `xf86SetCursor` (`xf86HWCurs.c:113-155`: realize, hide
unless UPDATE_UNHIDDEN, load, recolour unless ARGB, position, show).
Otherwise it hides it, or loads the transparent realization for
SHOW_TRANSPARENT (`:157-176`), and returns -EOPNOTSUPP: the platform draws
it. The optional services callback `sprite(ctx, software)` is
misprite's SetCursor; `xddx_cursor_software` reads the same state.

`xf86ForceHWCursor` follows the upstream counting exactly: replay on the
first request when the current cursor is software (HWCursorForced), and on
the last release when it was forced. The arithmetic of unbalanced calls is
upstream's. A screen without `xf86InitCursor` has no record, as upstream
(ATI checks `info->cursor` first). A failed record allocation latches
`cursor_force_record`. `xddx_cursor_use` and `xddx_cursor_argb` do not ask
the driver while the count is held, as the short circuit at `:337` does.
`xddx_cursor_move` moves only a hardware cursor that is up, as
`xf86CursorMoveCursor` (`:378-397`). CloseScreen hides an up cursor first,
as `xf86CursorCloseScreen` (`:122-134`) does, and the generation end frees
the record. Deviation: without RENDER, an ARGB-only platform cursor stays a
software cursor even when forced; upstream would realize the mono planes
that the DIX derives, which this platform cursor does not carry.

ATI's only callers are its DRI1 TransitionTo3d/To2d
(`radeon_dri.c:2218-2219, 2259-2260`). DRIScreenInit keeps its refusal
(21.21), so they stay unreachable in the KMS composition. The DRI1 fixture
keeps the DDX's reference trapped through `--wrap`.

The KMS link now imports only the module's eleven transport operations;
the three services are gone from every composition's import list.

**LeaveVT's per-callback fault record** closes the 21.21.1 edge.
`xddx_leave` holds an earlier quiesce fault in `fault_hold` and runs
LeaveVT on an empty latch. LeaveVT's own fault, for example a failed
DropMaster, then keeps ACTIVE/vtSema even after that earlier fault. A
LeaveVT that completes still leaves the VT, and the first fault stays the
reported one. The shared hardware exclusion honours the held fault: engine
waits, halt-on-fault register and port accesses, physical accesses and new
mappings. During LeaveVT, ATI's `ciuki_radeon_faulted()` guard after the
cursor hide therefore sees only LeaveVT's own faults, and DropMaster is
attempted as upstream's LeaveVT always attempts it.

**Patch-ID uniqueness.** `test_xddx.py` `test_patch_ids_name_one_change`
checks each namespace (a generator's PATCHES list and the PATCHES.md it
cites: the X server views and the VESA views). Every applied ID needs a
table row. An ID may name changes to one file only, except E2, D6 and E7,
which apply one change to sibling files. An ID has one table row, except
the include mechanism I1. Every generated one-file view lists only its own
file's IDs. Continuation 8's T1-T4 reuse is exactly what this rejects (the
negative control is in the validation record).

**A lane regression found by the wider battery.** `test_vmware_ddx.py`
failed with this lane's shared server, though not with main's. Continuation
13 made the pinned `xf86CrtcSetScreenSubpixelOrder` (SHARED `crtc.c`,
compiled under RENDER) call `PictureSetSubpixelOrder`, which was defined
only in the EXTRA_SERVER unit `native_helpers.c`. The VMware port's host
model and its standalone object link SHARED only. The definition now sits
in `crtc.c`, beside its caller. Its trailing alignment padding then
differs between the RENDER and plain configurations. That padding is not
function code, and `test_xddx.py`'s layout comparison now drops it.
`test_tdfx_ddx.py`'s i386 model fails
identically with main's shared server and headers, so it is not this
lane's.

**Remaining, unchanged in kind.** The native activation worker still
needs ATI Probe/PreInit/ScreenInit_KMS to run against the bound provider
(the shared server reports `DRICreatePCIBusID` built in, and
`ciuki_radeon_drm_begin` binds the bus identity that
`drmCheckModesettingSupported` then accepts). That run has not been
executed in any host model yet. CRTC rotation still needs 1.7.7
`xf86Rotate.c`'s Render composition (a per-CRTC shadow, root damage and
`CompositePicture` with the CRTC transform). That requires the pixman
compositor, which the tree does not carry: only `pixman-matrix.c` is
pinned. `xf86CrtcRotate` keeps refusing non-identity transforms. Production
Gallium PRESENT still depends on the worker.

Sources: the retained xorg-server 1.7.7 archive (`dri2/dri2.h`, `dri2.c`,
`dri2ext.c`, `loader/dlloader.c`, `ramdac/xf86Cursor.c`,
`ramdac/xf86HWCurs.c`, `ramdac/xf86CursorPriv.h`; extracted to the session
scratchpad and deleted afterwards), pinned ATI 6.14.6 (`radeon_dri2.c`,
`radeon_dri2.h`, `drmmode_display.c`, `radeon_dri.c`, `configure.ac`) and
libdrm 2.4.110 (`xf86drmMode.c` drmHandleEvent). The X.Org design document
([DESIGN](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
cursor and VT sections) states the same contracts. No network fetch was
needed beyond the pinned archives.

### 21.23 Continuation 16: the ATI KMS activation worker on the module model

The X server's InitOutput for one Radeon on the bound KMS module is
`ciuki_radeon_kms_activate` and its exit `ciuki_radeon_kms_deactivate`
(`third_party/xf86-video-ati-6.14.6/ciuki/radeon_kms_activation.[ch]`,
private kernel interface). Nothing in it programs the chip; modes, memory
and command submission go through the module's ioctls. The sequence is
upstream's:

1. `xddx_open` runs DriverRec RADEON's libpciaccess PROBE_DETECT match
   (`radeon_probe.c:279-309`).
2. `ciuki_radeon_drm_begin(pid, generation)` binds the display generation's
   DRM lease and bus identity.
3. `xddx_enter` runs `radeon_pci_probe` → `radeon_get_scrninfo`
   (`radeon_probe.c:142-232`). It selects the KMS entry points only when
   `xf86LoaderCheckSymbol("DRICreatePCIBusID")` (built into the shared
   server) and `drmCheckModesettingSupported` on the device's own bus id
   (`:118-125`) accept. Then `RADEONPreInit_KMS` (`radeon_kms.c:603`),
   `RADEONScreenInit_KMS` (`:918`) and `RADEONCreateScreenResources_KMS`
   (`:157`, which runs `drmmode_set_desired_modes`) follow.
4. A screen that came up through the UMS entry points (the module refused
   KMS) is not admitted here: the worker closes it and returns -EOPNOTSUPP.

Teardown follows the server and Linux. CloseScreen runs first
(`RADEONCloseScreen_KMS`, `:865-901`, which drops DRM master). The server
process's exit follows, as Linux performs it: `exit_mm` (every mapping the
process still has, here the module's BO views) before `exit_files`
(`drm_release` of every DRM file it still holds). ATI never closes its DRM
file or unmaps its front BO; the process exit does. The DDX's libdrm
transport (`ciuki/radeon_drm.c`) therefore records what `drmOpen`, `mmap`
and the BO map return, bounded as the module's own tables (8 files, 128
views; a full table refuses before anything is opened or mapped).
`ciuki_radeon_drm_exit` releases views, then files, then the generation's
lease. Then FreeScreen and the server's memory go (`xf86DeleteScreen` →
`RADEONFreeScreen_KMS`). A refusal (a retained front lease, a quarantined
device) stops at the first failure and keeps the rest for a retry.

The request the worker accepts is the one PreInit_KMS can honour: depth
8, 15, 16 or 24 (24 at 32 bpp, `RADEONPreInitVisual`, `radeon_driver.c:1312`), a mode up to 4096
pixels per side, and a pitch already aligned to the 64 pixels
`drmmode_get_pitch_align` gives linear R300-R4xx scanout
(`drmmode_display.c:1210-1216`). The mode itself must be one of the
connector's probed modes (`find_mode`).

**Host proof** (`tests/host/radeon_kms_activation_test.c`, run by
`test_radeon_kms.py`'s display tier against the real module on every
board: R300, R350, RV350, RV380, R420 with COMBIOS; R423 and RV410 with
ATOM). The composition is the whole KMS source set of
`radeon2d/ddx_build.py sources(kms=True)` with the one server, audited for
duplicate strong definitions and combined into one object. Its only global
name is `rk_ddx_activation`, and its only module imports are the eleven
`radeon_kms_ddx_*` transport operations. The fixture checks:

- refusals before any server exists: unaligned pitch, another vendor, a
  zero generation;
- ATI's own probe selects KMS and PreInit/ScreenInit/CreateScreenResources
  run on the module. The checks cover the entry points, the R300..RV410
  family, EXA, the front BO, the buffer manager and CS, vtSema, the
  virtual size and display width, the current mode, DRM master, and the
  kernel's CRTC scanning the DDX's framebuffer at 640x480;
- EXA driver pixmaps: the screen pixmap's CPU pointer exists only between
  PrepareAccess and FinishAccess (`radeon_exa.c:360-381`); its storage is
  the front BO CreateScreenResources attached (`radeon_kms.c:181-190`);
- the X server's drawing reaches the scanout: PutImage (EXA
  `UploadToScreen`, `RADEONUploadToScreenCS`, `radeon_exa_funcs.c:464`)
  and a solid fill (`RADEONPrepareSolid`/`RADEONSolid`, `:159`, `:222`),
  read back from the model's VRAM at the CRTC base and pitch the module
  programmed (Linux `radeon_legacy_crtc.c:472-557`). KMS `WaitMarker`
  returns at once (`RADEONSync`, `:72-80`): the queued commands reach the
  module when the server goes to sleep (`RADEONBlockHandler_KMS`'s
  `radeon_cs_flush_indirect`, `radeon_kms.c:195-208`), one
  `xddx_dispatch` turn;
- LeaveVT drops master and refuses drawing; EnterVT takes master back and
  sets the desired mode on the same framebuffer. `drmmode_set_desired_modes`
  first runs `drmmode_copy_fb` (`drmmode_display.c:237-312`): the
  framebuffer the CRTCs showed at PreInit (read once into
  `drmmode_crtc->mode_crtc`) is copied into the front, or, with none (no
  fbcon on this module), the front is cleared. X then repaints through
  exposures. The fixture checks the cleared front and new drawing after it;
- a second activation while this server lives is refused (-EBUSY);
- deactivation leaves no server allocation, no forbidden BAR, register or
  port access by the DDX, and no file of that generation in the module (a
  new generation opens and ends).

Model additions this needed, all from primary documents:

- **A DDC2B monitor** on GPIO_VGA_DDC (0x60): VESA E-DDC at I2C address
  0x50 with the NXP UM10204 bus protocol, driven by Linux's
  `radeon_i2c.c` bit-banging over i2c-algo-bit. Its EDID 1.3 (a 640x480@60
  detailed timing, established 640x480/800x600/1024x768, range limits) is
  test input, not a monitor qualification. Without it the probed list is
  empty and PreInit_KMS fails with "No modes", which is the natural
  negative control.
- **The ATOM GPIO_I2C_Info table** (data table 10, `atombios.h`) in the
  synthetic ATOM ROM, with Linux's R4xx mask quirk
  (`radeon_atombios.c:47-60`).
- **PPLL_REF_DIV/P2PLL_REF_DIV ATOMIC_UPDATE_R** reads as completed
  (`radeon_reg.h`): `radeon_pll_write_update` spins on it without a bound
  (`radeon_legacy_crtc.c:229-234`).
- **The solid brush blit** (GMC_BRUSH_SOLID_COLOR, ROP3 P) beside the
  existing copy.

**An upstream Linux 6.1.100 defect reached by this path (R423/RV410 with
an ATOM BIOS).** With `radeon.r4xx_atom=0` (the default) R4xx boards use
legacy encoders even with an ATOM BIOS (`radeon_atombios.c:1007-1015`).
The internal TMDS encoder's `enc_priv` is therefore a
`struct radeon_encoder_int_tmds` (`radeon_legacy_encoders.c:1784-1788`).
`radeon_add_atom_connector` still attaches the `coherent` property to
every DVI connector (`radeon_connectors.c:2108, 2169, 2227`).
`radeon_connector_set_property` then reads and writes that `enc_priv` as
a `struct radeon_encoder_atom_dig` (`:538-557`): byte 1 of
`tmds_pll[0].freq` is loaded as a bool and may be overwritten with 1.
ATI 6.14.6 sets every range property when it creates its outputs
(`drmmode_output_create_resources`), so every X start on such a board
reaches it. On hardware this can change which TMDS PLL value
`radeon_legacy_tmds_int_mode_set` selects for a DVI pixel clock.
UBSan's bool check found it. The upstream bytes are kept, and the host
tier exempts `radeon_connectors.c` from the bool check (listed with the
reason in `radeon_kms/build.py HOST_SANITIZER_EXEMPTIONS`). Whether to
carry a listed fix is the lead's decision. Such a fix must key on the
encoder kind, not on the ASIC: the object-table path
(`radeon_atombios.c:669`) creates atom encoders even on pre-AVIVO boards.

What this does not yet do: the production display owner does not call the
worker. That needs the DDX composition linked into RADEON.CKM behind its
existing `radeon_kms_ddx_*` exports, the display owner's activation call,
and the scoped CPU access of 21.20 on every native CPU view. The
interfaces are unchanged from Continuation 13 item 1.

### 21.24 Continuation 16: the R300/R4xx GL module (ciukigl-r300.dll)

fx-gpuhist round 18 found that no GL module was staged in the image and
added `scripts/win32/glmodules.py`. That script records ATI R300 (DRM
family 11) as a software fallback because no module recipe existed.
opengl32 already names the module (`sdk/win32/opengl32/module.c`
`gl_module_dll`: `GL_MODULE_FAMILY_R300` → `ciukigl-r300.dll`).

The recipe is the profile module of lead decision D1, as for svga, i915
and nv30. `sdk/gallium/profiles.py MODULE_FAMILIES` gains `r300`.
`FAMILY_LIBRARIES['r300']` lists the family's libraries: `libr300`, the
radeon winsys `libradeonwinsys`, `libgalliumvl_stub` (which
`r300_screen.c`'s video entry points reference), and libdrm 2.4.110's
`libdrm_radeon` (`radeon_surface.c`, the winsys' surface manager), which
`build.py profile_libdrm_commands` compiles for the profile with libdrm's
meson flags. `families.c` already lists softpipe and r300 under
`CG_MODULE_FAMILY_R300`; the glue is `r300.c`. Then
`build.py build_profile(folder, 'pe', jobs, 'r300')` produces
`ciukigl-r300.dll`, which is exactly the call `glmodules.py` makes per
module.

The staging change for `glmodules.py` is on wt/gpuhist, not on this
branch; the lead merges it. It is `build/codex/c16/glmodules-r300.patch`,
which applies to wt/gpuhist `57add889c`:

- `MODULES` gains `'CIUKIGL-R300.DLL': ('r300', 11, 'ciukigl-r300.dll')`;
- `FALLBACK` loses family 11. With no other entry it becomes `{}`;
- gpuhist's `test_glmodules_image.py`, the Setup CD component list and the
  release-source inventory follow the change.

The module goes to `C:\WINDOWS\SYSTEM` like the others. Its notices are
the existing Mesa 21.3.9 and libdrm 2.4.110 ones. `test_gallium_profiles.py`
audits the DLL as it audits the other family modules. The audit covers:
i386 DLL, subsystem 4.0, base 0x6A000000, exactly the boundary exports,
only reviewed msvcrt/kernel32 imports, i686 + x87 instructions only,
`r300_screen_create`, `radeon_drm_winsys_create` and
`r300_create_context` present only in this module, and libdrm_radeon's
surface functions linked from their own objects. The focused run
(`--pe-family r300`) also loads it under Wine by name and draws the
softpipe frame through it.

### 21.25 Continuation 16: the Render compositor, step 1 (pixman, the whole library)

CRTC rotation and reflection in 1.7.7 are `hw/xfree86/modes/xf86Rotate.c`:
a per-CRTC shadow pixmap, root-window damage, and `xf86RotateCrtcRedisplay`,
which composites the damaged region into the shadow with
`CompositePicture` under the CRTC's transform and filter. Render's
software path ends in pixman (`fb/fbpict.c` `fbComposite` →
`pixman_image_composite`). An EXA driver such as ATI may accelerate it
(`exaComposite` → R300's `radeon_exa_render.c`) and fall back to the same
fb path. The shared server carries neither the Render picture layer nor
pixman's compositor: only `pixman-matrix.c` and the region units are
pinned (21.11, `third_party/pixman/README.md`). `xf86CrtcRotate` therefore
keeps refusing non-identity transforms. The directive asks for the
complete compositor ported from the pinned release (driver rule 3: the
whole library).

**Step 1 (this continuation): the library, with upstream's own oracle.**

- **Source.** The pinned release archive `pixman-0.46.4.tar.xz` (SHA-256
  `a098c339…1239`, the pin of `third_party/pixman/README.md`) is now kept
  in `third_party/pixman/`. `src/kernel/drivers/video/xddx/pixman_build.py`
  checks the hash and extracts `pixman/` and `test/` by exact member name.
- **Units.** Every unit of upstream's library target: the 32 files of
  `pixman/meson.build` `pixman_files`, unmodified.
- **Configuration.** Upstream's `meson.build` with every SIMD option
  disabled (mmx, sse2, ssse3, vmx, arm-simd, neon, a64-neon, mips-dspr2,
  rvv, loongson-mmi), and openmp, gtk, libpng, timers and gnuplot off.
  These are meson options of upstream's build (`meson.options`), not
  patches. pixman then runs its generic C implementations
  (`pixman-general.c`, `pixman-fast-path.c`, `pixman-noop.c`) chained by
  `pixman-implementation.c`, as on a processor without those extensions.
  The kernel compiles no SIMD code, and the i686 baseline does not
  guarantee SSE2. The recipe spells out what meson's probes answer for
  clang `-m32` on Linux glibc, one probe per line (`HOST_I386_CONFIG`),
  written as `pixman-config.h` (upstream's `configure_file` output name),
  plus `pixman-version.h` from its `.in`.
- **Oracle.** `tests/host/test_xddx_pixman.py` builds the library and
  upstream's test utilities, then runs the 35 programs of
  `test/meson.build` `tests` (thread-test included, as meson adds it with
  pthreads) as `meson test` does: no arguments, 120 s timeout, exit 77 =
  skip. The ten fuzzer programs check their CRC32 over the default
  iteration count against upstream's expected checksum: blitters, affine,
  scaling, rotate, glyph, composite-traps, cover, solid, matrix and
  region-contains. A second tier repeats everything under ASan and UBSan
  (no recovery), with the fuzzers over a bounded range. Program output
  goes to files with only the tail kept. The archive is checked to
  contain no SIMD implementation and the generic ones.
- **Three upstream idioms** found by that tier. Upstream bytes are kept; the
  library units are exempted (the third for three units only), listed with the
  sites in the test, and the test programs keep every check.
  - The wide (float) combiners are stored as `pixman_combine_32_func_t`
    (`pixman-implementation.c:205, 209`) and called through it
    (`pixman-general.c:230`). Every parameter is a pointer or a same-width
    integer, so the call is ABI-exact on i386; it is exempted from
    `-fsanitize=function`.
  - 16.16 fixed-point arithmetic wraps on the fuzzers' extreme inputs
    (`pixman-edge-imp.h:175`, `pixman-radial-gradient.c:497`). Upstream
    builds without `-fwrapv`; the host tier exempts
    `-fsanitize=signed-integer-overflow`, and the kernel profile compiles
    pixman with `-fwrapv` so that the wrap is defined (the kernel's
    `CFLAGS` do not have it).
  - Float-to-unsigned conversions whose operand upstream assumes is in
    range: `pixman_gradient_walker_pixel_32` (`(uint32_t)(f.x + .5f)`,
    `pixman-gradient-walker.c:216-219`, whose comment states the values
    are already normalized), `accum_float` (`pixman-bits-image.c:231-234`,
    float pixels accumulated into unsigned sums) and `float_to_unorm`
    (`pixman-utils.c:93`, whose clamp a NaN passes). stress-test's random
    gradients, filters and float formats reach all three (-9.46 and -4.6e8
    in the recorded runs); the conversion is undefined (C99 6.3.1.4). The
    sites were collected with a recoverable scratch build of stress-test,
    and only these three units are exempted from
    `-fsanitize=float-cast-overflow` (`UNIT_SANITIZER_EXEMPTIONS`). The
    host's SSE conversion and the kernel profile's soft-float
    `__fixunssfsi` may give different low bits for such inputs, so the
    digest comparison of step 1 below must cover stress-test's cases and
    record any difference rather than assume equality.
- **Allocation failure.** stress-test asks for buffers larger than an
  i386 process can map (`pixman_composite_trapezoids` → `create_bits`,
  a 2.7 GB `calloc`, `pixman-bits-image.c:1273`). glibc returns NULL and
  pixman fails the image creation cleanly; ASan aborts by default. The
  sanitized tier sets `allocator_may_return_null=1`, which is the C
  library's behaviour, not an exemption.

**Next steps, in order (not done in this continuation):**

1. **The kernel profile of the same 32 units.**
   - The configuration differs only in platform probes: no pthreads,
     `PIXMAN_NO_TLS` (upstream's single-threaded option in
     `pixman-compiler.h`; the server is single-threaded), no constructor
     support (`pixman-private.h:820` then initialises lazily), no
     `HAVE_FLOAT128`, `SIZEOF_LONG` 4.
   - The floating point goes through the server's private soft-float
     runtime (`softfloat.c`), completing the libgcc names pixman needs.
   - libm: `ceil`, `floor`, `sqrt`, `sqrtf`, `fabs`, `sin` and `exp`, taken
     from the same upstream libm as `xddx/math`.
   - `malloc`/`calloc`/`realloc`/`free` go through the server's tracked
     allocator. `fprintf` (`_pixman_log_error`) goes to the server log.
     `getenv` (`PIXMAN_DISABLE`) answers none.
   - A digest comparison of fuzzer CRCs between the native and the
     soft-float builds, as the drivers' register digests are compared
     today (21.11).
   - Census, with the server's kernel flags and include set (a scratch
     compile of the 32 units; nothing committed from it):
     - The freestanding libc subset (`xddx/include/libc`) lacks
       `<time.h>` (`pixman-private.h:26`) and `stderr`
       (`pixman-utils.c:359`, `pixman-region.c:348`). Its `assert.h`
       needs the release profile (NDEBUG), as the selected
       `pixman-matrix.c` view already uses.
     - **`general_composite_rect`** (`pixman-general.c:127-173`) keeps a
       `3 * SCANLINE_BUFFER_LENGTH` (24 KiB) scanline buffer on the stack,
       with a heap fallback only for wider rows. Its 24,836-byte frame
       exceeds the kernel's 4 KiB frame limit, which the build enforces as
       an error. This needs a lead decision: a listed patch that always
       takes upstream's own heap path, or running the compositor on a
       stack sized for it.
     - **clang aborts** ("Do not know how to soften this operator's
       operand") on `pixman-linear-gradient.c` and
       `pixman-radial-gradient.c` under the kernel's soft-float target
       flags. The operator still has to be identified, as a compiler
       limitation and not a source change. One way around it is a
       hard-float object whose floating point is isolated in the kernel's
       FPU-save discipline, if one exists for the server; otherwise a
       listed workaround.
     - Unresolved runtime names after those units: libgcc `__divdi3`,
       `__udivdi3`, `__floatdisf`, `__lesf2`, `__ltsf2` (the server's
       `softfloat.c` provides the rest); libm `atan2`, `ceil`, `exp`,
       `floor`, `sin`, `sqrt`, `sqrtf`; libc `calloc`, `free`, `getenv`,
       `malloc`, `memcmp`, `printf`, `strchr`, `strlen`, `strncmp`; and the
       stack protector's `__stack_chk_fail`/`__stack_chk_guard`, which the
       kernel provides.
2. **The Render picture layer of 1.7.7** (`render/picture.c`, `mipict.c`,
   `fb/fbpict.c`, `fbtrap.c`, the EXA Render hooks of `exa/exa_render.c`)
   on the shared server, with ATI's R300 Composite hooks reachable.
3. **`xf86Rotate.c`** (shadow allocation through the driver's
   `shadow_allocate`/`shadow_create`, damage, redisplay in the block
   handler) replacing `xf86CrtcRotate`'s refusal, with the host proof of
   a rotated CRTC's scanout against a pixman-composited oracle.

### 21.26 Continuation 17: listed Linux patch 0003, the `coherent` encoder kind

Lead decision 1 of Continuation 17 (2026-11-28): carry a listed fix for the
upstream type confusion found by UBSan in Continuation 16 (21.23), keyed on the
encoder kind as the ATOM path expects, and keep the reproduction for an
upstream report (publishing is the owner's call).

- **Defect (Linux v6.1.100, also on mainline as of 2026-11-28).** On an R4xx
  ATOM board, `radeon_setup_enc_conn` reads SupportedDevicesInfo first
  (`radeon_display.c:849-853`); that path creates legacy encoders unless
  `radeon.r4xx_atom=1` (`radeon_atombios.c:1007-1015`), whose TMDS `enc_priv`
  is a `struct radeon_encoder_int_tmds` (`radeon_legacy_encoders.c:1698,
  1784-1788`). The ATOM connectors it adds carry `coherent`
  (`radeon_connectors.c:2108, 2169, 2227`), and `radeon_connector_set_property`
  uses that `enc_priv` as a `struct radeon_encoder_atom_dig`
  (`radeon_connectors.c:538-557`): `coherent_mode` overlays byte 1 of
  `tmds_pll[0].freq`. ATI 6.14.6 sets every range property when it creates its
  outputs, so each X start on such a board alters the legacy TMDS PLL table.
- **Fix** (`radeon_kms/patches/0003-coherent-encoder-kind.patch`, listed in
  `third_party/linux-radeon-6.1.100/PATCHES.md`): `atombios_encoders.c` gains
  `radeon_encoder_is_atom()`, true only for an encoder whose funcs are
  `radeon_atom_enc_funcs`, the table only `radeon_add_atom_encoder` installs
  (`atombios_encoders.c:2617-2619, 2715-2781`). The `coherent` branch returns
  0 for any other TMDS encoder, as it already does when the encoder or its
  `enc_priv` is absent. The check does not key on the ASIC or on
  `radeon_r4xx_atom`: the object-table fallback creates ATOM encoders on the
  same ASICs. The property stays attached; no register programming changes.
- **Build.** `radeon_kms/build.py PATCHES` maps each listed patch to its units;
  `patch_part` applies each file's hunks to its own generated copy. The host
  tier's `-fno-sanitize=bool` exemption of `radeon_connectors.c` is removed.
- **Evidence.** `rk_display_coherent` (`tests/host/radeon_kms_harness.c`)
  drives the property through `DRM_IOCTL_MODE_OBJ_SETPROPERTY` (as ATI's
  `drmmode_output_set_property` does) on every board after ATI's activation.
  The encoder kind it expects is derived independently of the patched
  predicate, from upstream's creation rule (pre-AVIVO, `r4xx_atom` 0, a
  SupportedDevicesInfo table present). Legacy TMDS bytes must stay identical
  through three settings; an ATOM dig's `coherent_mode` must follow the value.
  The R423 and RV410 ATOM boards report legacy encoders, the COMBIOS boards
  no `coherent` property. Three deliberate controls withhold the patch: UBSan
  stops at `radeon_connectors.c:554` ("load of value 255 ... type 'bool'"),
  with the bool check off the harness sees the PLL bytes change (harness line
  633), and both are kept as the local reproduction
  (`build/codex/c17/coherent-upstream-reproduction.md`).

### 21.27 Continuation 17: pixman's kernel profile (Render compositor, step 2a)

Lead decision 4 of Continuation 17: a listed pixman patch that takes upstream's
own heap path in `general_composite_rect`, and the two gradient units fixed
under the kernel's soft-float flags the same way. Lead decision 2: the release
archive stays in `third_party/pixman/`.

- **C1** (`third_party/pixman/patches/C1-general-heap-scanline.patch`):
  `general_composite_rect` no longer keeps its 24 KiB stack buffer; every call
  takes upstream's heap path (`pixman_malloc_ab_plus_c`, the same zero fill and
  16-byte alignment, `free` at the end). The 24,836-byte frame was a hard
  error under the kernel's 4 KiB frame limit.
- **C2** (`patches/C2-double-to-int64.patch`): the abort under the kernel's
  flags reduces (llvm-reduce) to one LLVM instruction, `fptosi double to i64`
  (also its constrained form under upstream's `-ftrapping-math`). The X86
  backend cannot soften it on i686 without x87; `-msoft-float` does not avoid
  it. It is a compiler limitation, not a pixman defect. Thirty source
  conversions produce it: 4 in `pixman-linear-gradient.c`, 6 in
  `pixman-radial-gradient.c`, 12 explicit `(overflow_int_t)` casts in
  `pixman-region.c`'s `_translatef` and 8 `primitive_t` -> `overflow_int_t`
  assignments in `_translate` (double -> int64 only for region64f; the region
  units failed only once the census's `stderr` error was gone). Each goes
  through `PIXMAN_CIUKI_DOUBLE_TO_INT64`, which is the C conversion itself
  unless the configuration names a routine; the kernel profile names the
  shared soft-float runtime's `__fixdfdi`. `-Wfloat-conversion` finds no
  remaining site.
- **Soft-float runtime** (`xddx/softfloat.c`): `ciuki_sf_to_int64`
  (`__fixdfdi`; truncation toward zero; a NaN or out-of-range value, undefined
  in C, gives INT64_MIN, the integer-indefinite value of the host's x87
  FISTP/FISTTP, so both builds agree on the undefined inputs the fuzzers
  reach), `ciuki_sf_single_from_int64` (`__floatdisf`) and
  `ciuki_sf_from_int64` (`__floatdidf`), each a single round-to-nearest-even
  of the exact integer. `tests/host/xddx_int64_test.c` compares them with the
  host's conversions over every exponent, every magnitude with the ties around
  each rounding point and 4 million random values.
- **libm.** Four more pristine members of the retained newlib 4.5.0.20241231
  archive (`e_atan2.c`, `s_atan.c`, `e_exp.c`, `ef_sqrt.c`) and
  `xddx/math/entries.c` (`sqrt`, `sqrtf`, `exp`, `atan2`); `libc/math.h`
  declares them. `tests/host/xddx_libm_test.c` compares them with the host libm.
- **Configuration** (`pixman_build.py KERNEL_CONFIG`, `KERNEL_PLATFORM`):
  `PIXMAN_NO_TLS` (the server runs pixman in one execution context), no
  pthreads, constructors, `__float128` or vector extensions (lazy
  `get_implementation`), SIMD disabled as in the host profile, `-fwrapv`,
  NDEBUG. The X server's allocator (`xddx_malloc` family) serves pixman,
  except `pixman-implementation.c`, whose `malloc` is bound to the glue's
  static three-entry pool: the implementation chain and its
  `fast_path_cache` outlive every server instance (pixman never frees them,
  and `xddx_free_all` releases the server heap at each server exit).
  Messages go to the server log, `getenv` answers nothing, `strchr` is the
  glue's; an empty generated `time.h` satisfies `pixman-private.h:26`.
- **Build.** `xddx/build.py server_library_units` returns the 33 units (32
  library units and `xddx/pixman_glue.c`) with their arguments;
  `build_kernel.py xddx_server_objects` compiles them with the server, so
  `link_server` and `link_ports` see pixman like every server unit. With no
  caller yet, `--gc-sections` keeps none of it in VMM.ELF.
- **Evidence** (`tests/host/test_xddx_pixman.py kernel`): the units compile
  with the kernel's CFLAGS (4 KiB frame limit as an error) and contain no
  x87/MMX/SSE instruction (`build_kernel.py audit_disassembly`); the real
  server objects linked by `link_server` with all 252 pixman entries exported
  leave nothing undefined beyond `ALLOWED_UNDEFINED`; upstream's programs
  linked against the soft-float objects (and the kernel-compiled runtime and
  libm, renamed to a private prefix because their calling convention returns
  a double in EDX:EAX) reproduce upstream's ten fuzzer CRC32s, which the
  plain tier reproduced with hardware floating point, and pass their own
  checks; the implementation chain comes from the static pool.

### 21.28 Continuation 17: contract for the display owner's production call of the activation worker (not implemented)

Status: contract only; no code in this continuation. Two inputs need the
lead before code (decisions 1 and 2 of the Continuation 17 report).

**Today.** On R300/R4xx, radeon2d (`driver.c start_with_io`) is the display
owner: it publishes its native `accel_ops` (`fbdev_accel_probe`) on the
firmware's VBE scanout, and `kms_host.c` configures the KMS module's
render3d backend as a guest for 3D (`radeon_kms_backend_operations`). The ATI
KMS composition and `ciuki_radeon_kms_activate` run only in the host model
(21.23); `scripts/build_kernel.py MODULES` gives RADEON.CKM no DDX recipe.

**Target (round 12 rule).** With the radeon KMS module bound, the X driver
runs in KMS mode on it and the kernel module owns CRTCs and memory; UMS only
where no module is bound; one owner at a time, hand-over as VT switch.

1. **Module recipe.** A new `src/kernel/drivers/video/radeon2d/build.py`
   with the module-recipe interface `module_port_object` reads (`sources()`,
   `flags(frame_limit)`, `includes()`, `EXPORTS`), returning `ddx_build.py`'s
   KMS composition (`sources(kms=True)` and its flags/includes) and
   `EXPORTS = "ciuki_radeon_kms_*"`. RADEON.CKM gains
   `"recipes": ["drivers/video/radeon2d/build.py"]`. The port imports the
   kernel's one X server (`link_server` keeps those names global), and its
   eleven `radeon_kms_ddx_*` imports resolve inside the module against
   `radeon_kms/ddx_transport.c` (staged object). Measured host-target size of
   the composition: text 976,702, data 37,496, bss 1,879 bytes (61 objects,
   `build/codex/radeon-kms-size.json`), against today's module. This is
   decision 2: the boot-memory and module budget.
2. **Owner call.** In `start_with_io`, after the KMS backend is configured,
   when the module is selected for this device and the firmware scanout's
   layout is one ATI accepts (`kms_mode_valid`: 8/15/16/24-bit depth, pitch a
   multiple of 64 pixels and at most 4096), radeon2d calls
   `ciuki_radeon_kms_activate(pci, services, options, n, pid, generation,
   layout, mode, &x)`:
   - `services`: radeon2d's `struct xddx_services` (register window and
     aperture map/unmap through the registry, alloc/free/log/now_us as the
     rage128 and matrox owners give them);
   - `pid`/`generation`: the display generation's DRM lease, created by the
     owner for the server process (one per activation; 21.23 exit rules);
   - `layout`/`mode`: the firmware mode as the desired mode
     (`drmmode_set_desired_modes`).
   On success the owner's `accel_ops` become the DDX's (the rage128 `ddx.c`
   pattern): solid/copy/pattern through the activated screen's EXA hooks,
   `sync` the block handler's `radeon_cs_flush_indirect` plus the module's
   fence, cursor through `drmmode`'s cursor (no CP idle wait), `dpms` through
   the connector property, `stop`/`power` as LeaveVT/EnterVT, `cpu_ready`
   false outside the scoped CPU access of 21.20. The fbdev presenter moves
   to the KMS front buffer object through the delegated front publication
   of 21.20 (front lease, applied-cache query, withdrawal); the firmware
   scanout is released only after the first EnterVT succeeds.
3. **Release.** `ciuki_radeon_kms_deactivate` at owner release, at the
   VBE/DOS hand-back (after it the firmware scratch restore of D9) and at
   unload; a refusal (busy front, quarantined device) keeps the instance and
   the owner retries as today's stop does.
4. **Failure.** Any activation error leaves radeon2d's native owner (or the
   VESA fallback, D7 quarantine) in place with the reason recorded; no panic
   path; the module's two-failure marker (D23) also covers a hang during the
   first activation per boot.
5. **Evidence before admission.** `test_kmod_build.py` (RADEON.CKM links the
   recipe with no import beyond the export table), `test_radeon_ddx.py`
   ("lifecycle not admitted" becomes the admitted KMS lifecycle), the display
   model (`test_display_driver_model.py`) driving start/stop/power/release
   through the owner with the module model of `radeon_kms_cp_test.c`, then
   QEMU (lead) and the T23/E500 boards.

Decision 1 for the lead: confirm that the activated ATI KMS driver replaces
radeon2d's native 2D owner on R300/R4xx whenever RADEON.CKM's KMS module is
selected (the round-12 rule implies it; it moves 2D acceleration of these
boards from radeon2d's engine code to ATI's EXA on the module).

### 21.29 Continuation 18: RADEON.CKM's KMS port, the provider owner and the owner's accel_ops

Lead decisions of 2026-11-28 16:55 applied: (1) the ATI KMS driver is the
2D owner on R300/R4xx whenever RADEON.CKM's KMS path is selected (driver
rule 3: the complete upstream DDX + DRM replace radeon2d there; radeon2d
stays for the boards KMS does not drive); (2) no fixed size budget for
RADEON.CKM, which loads only on Radeon boards; its size is recorded in the
module inventory below.

**Implemented (host-proved).**

1. **Module recipe.** `src/kernel/drivers/video/radeon2d/build.py` is the
   module-recipe interface `module_port_object` reads: `sources()`,
   `flags()`, `includes()` are exactly `ddx_build.py`'s KMS composition
   (`sources(kms=True)`), `EXPORTS = "ciuki_radeon_kms_*"`. RADEON.CKM's
   `MODULES` entry gains `"recipes": ["drivers/video/radeon2d/build.py"]`.
   A recipe may now name `MODULE_IMPORTS`: names another object of the same
   module defines. `module_port_object` allows them undefined in the port
   object, and the module link resolves them. For RADEON.CKM these are the
   eleven `radeon_kms_ddx_*` transport operations of the staged
   `radeon_kms` object (`ddx_transport.h`), never kernel imports. The port
   imports the kernel's one X server (305 names) and exports
   `ciuki_radeon_kms_activate`, `_deactivate`, `_idle`, `_scanout` and
   `_driver`.
   **Module inventory (decision 2):** the port object adds text 959,272,
   data 37,432 and bss 1,884 bytes (`radeon-kms-module-port-size.json`,
   `test_radeon_ddx.py` KMS target, kernel CFLAGS, 4 KiB frames, no FPU/SIMD).
   That is about 235 RO pages on top of the 113 RO pages
   `docs/validation/fx-kmod-k2.md` measured for RADEON.CKM, so about 350
   pages, which makes RADEON.CKM the largest display module (SIS.CKM was
   129). The KM6 band guard (largest display + largest audio + two
   largest NIC + largest add-in ≤ 1,024 pages, `kmod_build.band_guard`)
   leaves about 670 pages for the other terms. The canonical build checks
   it and fails if it is exceeded. Its `kmod_build.report` gives the exact
   figure for the image.
2. **Activation helpers** (`ciuki/radeon_kms_activation.c`, KMS
   composition):
   - `ciuki_radeon_kms_idle(x)` is upstream's CPU-access precondition
     (`RADEONPrepareAccess_CS`, `radeon_exa.c:355-359`):
     `radeon_cs_flush_indirect`, then `radeon_bo_wait` on the front (the
     wait libdrm's `bo_map` performs; `radeon_dri2.c:484` throttles the
     same way).
   - `ciuki_radeon_kms_scanout(x, out)` gives the DRM file ATI opened, the
     framebuffer `drmmode_set_desired_modes` attached and the first enabled
     CRTC scanning it (`drmmode_crtc->mode_crtc->crtc_id`), plus the
     front's layout. These are what `radeon_kms_ddx_front_acquire` takes.
3. **The owner's accel_ops** (`radeon2d/kms_ddx.c`, a RADEON.CKM source),
   the rage128 `ddx.c` pattern on the shared server's entry points:
   - `fill_rect`/`copy_rect` go through `xddx_fill`/`xddx_copy` (EXA
     `RADEONPrepareSolid/Solid`, `RADEONPrepareCopy/Copy`) and complete
     with `ciuki_radeon_kms_idle`. The KMS `WaitMarker` returns at once
     (`RADEONSync`), so this keeps the legacy accel contract ("success
     proves completion").
   - `pattern_rect` is -EOPNOTSUPP: EXA 1.7.7 has no mono 8x8 hook, and
     nothing is submitted.
   - The cursor is the 32x32 accel cursor as X's CurrentCursor: ARGB plus
     the mono bitmaps for `xddx_cursor_set` (drmmode's CRTC cursor through
     `xf86_cursors_init`), with the accel contract's visibility kept.
   - `dpms` is the server's DPMSSet.
   - `power` is LeaveVT/EnterVT, as X.Org 1.7.7 `xf86PM.c` does for a
     driver without PMEvent.
   - `stop` makes the engine idle and hides the cursor. The VT and the
     server stay for the worker's deactivation.
   - A server fault or timeout quarantines the ops.
4. **The provider owner** (`radeon_kms/provider.c`, staged with the
   module):
   - The module is the display's KMS provider: `kms_provider`, heap
     `[0, VRAM size)` (device.c refuses anything else), CRTCs and CP for
     the whole load. There is no 2D save/restore and no per-CS presenter
     section, as in Linux, where radeon.ko owns the chip from probe to
     remove.
   - Load checks the identity and the family's microcode, binds the port
     and runs `radeon_kms_load`. A board without acceleration is unloaded
     again (-19).
   - Unload refuses with -16 while a DRM file or front lease is live.
     Otherwise it runs `radeon_kms_unload`, unbinds, then turns bus
     mastering off and reads it back.
   - The BIOS scratch words that the load changes
     (`radeon_combios_initialize_bios_scratch_regs`: DRV_LOADED, display
     switching off) go back through the module's own D9 restore in
     `device.c`, as Linux's suspend/resume pair does
     (`radeon_device.c:1614, 1694`; `radeon_atombios.c:4101-4127`). The
     test checks them after unload. A first draft of the provider also
     saved and restored them itself; the deliberate control
     (`provider-no-scratch`) showed that copy was redundant, so it was
     removed.
   - The guest owner's binding excludes it (`radeon_kms_bind` -16).
   - A fault makes it LOST: the caller's quarantine hook runs, and unload
     only goes through a mapping the caller still vouches for.

**Host evidence:**
- `test_radeon_kms.py` display tier, all 7 boards:
  - `radeon_kms_ddx_ops_test.c` runs on the activated server: fills, a
    plain and an overlapping copy, refusals, the CRTC cursor, DPMS, the
    power pair, stop;
  - `test_provider_owner` covers provider load, a live-file refusal,
    ATI's activation and the accel ops on the provider, unload, scratch
    back, bus mastering off, the guest exclusion and the identity
    refusals.
- `test_radeon_ddx.py` KMS target: the production recipe's port link.
- `test_xddx.py`: `module_port_object` for every module recipe, now
  including RADEON.CKM.

**Not yet the production call.** Nothing calls `radeon2d_kms_ops_start` or
`radeon_kms_provider_load` in the kernel yet. Analysing the call showed two
shared-core prerequisites that design 21.28 did not name:

- (P1) **The presenter over a native publication.** `fbdev_native_publish`
  keeps every legacy writer withdrawn (21.20: no console or device
  pointer). After publication the desktop, the console and DOS windows
  have nothing to draw into; 21.28's "the presenter moves through the
  delegated publication" has no fbdev implementation.
  - Recommended design, from two existing precedents: the writers draw
    into a kernel RAM shadow, and a display task presents the damage into
    the real front inside `fbdev_native_access` (scoped CPU access under
    the BO reservation, fences checked).
    - Precedent 1: fbdev's windowed frame buffer (fx-vesaddx, `fbdev.c`
      "windowed (banked) frame buffer": the writers draw into a RAM
      shadow; `window_round` presents it about 30 times a second).
    - Precedent 2: ATI 6.14.6's own KMS ShadowFB (`radeon_kms.c:174-180,
      286-293, 982-999`: `fbScreenInit` on a calloc'd shadow and
      `shadowUpdatePackedWeak` into the front BO).
  - The accel_ops of item 3 would then serve the presenter's queued
    commands (`write_rect` through `xddx_image`, EXA `UploadToScreen`)
    instead of drawing behind the shadow.
- (P2) **The display service's transaction.** Activation must run inside
  a stopped mode change (`fbdev_change_begin` stops radeon2d's native
  owner and releases its claims). The hand-back to firmware (VBE mode set,
  DOS, power) must run:
  1. deactivation (`ciuki_radeon_kms_deactivate`);
  2. front release;
  3. `radeon_kms_provider_unload`;
  4. `fbdev_aperture_quiesce` with the provider's stopped proof;
  5. the firmware broker's mode set;
  6. `fbdev_aperture_restore`.

  `core/display.c` runs every change today, and none of these steps has a
  caller there.

**The worker sequence**, a RADEON.CKM file once P1 and P2 are decided.
Every step undoes the previous ones on failure, and radeon2d's native
owner, or VESA with D7 quarantine, keeps the display.
1. `fbdev_change_begin`.
2. Claim BAR2 and map it (the provider host's register window).
3. `fbdev_change_take_aperture(BAR0, VRAM)`, then activate the lease.
4. `radeon_kms_provider_load` (io_map/io_query: kms_host.c's freeable
   ioremap with the applied-type record).
5. `ciuki_radeon_kms_activate`:
   - services: alloc/free/log/now only; map, register and port access
     refused, since the KMS DDX never maps a BAR (`PreInit_KMS`
     `info->MMIO = NULL`);
   - pid/generation: a display generation's lease;
   - layout/mode: the firmware mode.
6. `ciuki_radeon_kms_scanout` → `radeon_kms_ddx_front_acquire` →
   `fbdev_native_publish(radeon_kms_native_front_access)`.
7. `radeon2d_kms_ops_start`, then the presenter of P1.

Teardown runs in reverse: ops stop, withdraw, front release, deactivate,
provider unload, quiesce, firmware restore, aperture restore, change end.

Decisions for the lead: P1's design (shadow presentation recommended) and
P2's owner (core/display.c's change transaction or a display-service
worker). Both are shared-core changes outside this lane's files, and P1
also serves the other KMS lanes (i915, nouveau61).

Research: xf86-video-ati 6.14.6 `radeon_exa.c:340-382`,
`radeon_exa_funcs.c:72-80`, `radeon_dri2.c:470-487`, `radeon_kms.c:157-218,
286-293, 865-1000`, `drmmode_display.h:69-78`; libdrm 2.4.110
`radeon_bo_gem.c bo_map`, `radeon_bo.h radeon_bo_wait`; Linux 6.1.100
`radeon_atombios.c:4101-4127`, `radeon_combios.c:3416-3438`, `radeon_device.c:1008, 1052, 1608-1700`; xorg-server 1.7.7
`hw/xfree86/common/xf86PM.c` (suspend/resume as LeaveVT/EnterVT),
`exa/exa.h` (ExaDriverRec: no mono pattern hook), `miext/shadow` and X.Org
DESIGN (VT lifecycle). No upstream source changes.

### 21.30 Continuation 19: the KMS scanout as the display's frame (P1), the hand-over in the display transaction (P2), the RADEON.CKM worker

Lead decisions of 2026-11-28 17:40 ("follow Linux"):

- **P1.** Once the KMS front is published, the desktop, the console and
  DOS windows draw straight into it. The pinned scanout buffer object is
  mapped for CPU access through the aperture, as Linux `drm_fb_helper` /
  radeonfb do. A RAM shadow with a damage copy is used only where Linux
  uses one: deferred I/O, or a BO the CPU cannot map. This is a shared
  display-core helper that the i915 and nouveau61 lanes can also use.
- **P2.** The hand-over and the hand-back to VBE run in `core/display.c`'s
  mode-change transaction: one owner of display transitions, as
  `drm_fb_helper` restore and lastclose are in Linux.

**Linux reference (primary sources).**
- `drivers/gpu/drm/radeon/radeon_fb.c` (Linux 6.1.100, pinned in
  `third_party/linux-radeon-6.1.100`):
  - `radeonfb_create_pinned_object` (lines 127-211): creates the GEM
    object in VRAM, pins it (`radeon_bo_pin_restricted`, line 191), then
    calls `radeon_bo_kmap` (line 200). The mapping is kept while the
    object stays pinned and released by `radeonfb_destroy_pinned_object`
    (`radeon_bo_kunmap`, then unpin, lines 113-125).
  - `radeonfb_create` (lines 213-305) sets `info->screen_base =
    rbo->kptr` and `info->fix.smem_start = rdev->mc.aper_base +
    (radeon_bo_gpu_offset(rbo) - rdev->mc.vram_start)` (lines 270-274):
    fbcon draws into the aperture mapping of the pinned BO, with no
    shadow.
- `drivers/gpu/drm/drm_fb_helper.c` (Linux 6.1.100), the generic
  emulation:
  - `drm_fbdev_use_shadow_fb` uses a shadow only when
    `mode_config.prefer_shadow_fbdev || prefer_shadow || fb->funcs->dirty`.
  - `drm_fb_helper_generic_probe` otherwise uses `drm_client_buffer_vmap`
    and `screen_base = map.vaddr_iomem`.
  - The shadow case is `vzalloc` + `fb_deferred_io` with `drm_fbdev_defio
    .delay = HZ / 20`.
  - `drm_fb_helper_damage` accumulates the union clip, and
    `drm_fb_helper_damage_work` / `drm_fb_helper_damage_blit` copy the
    damaged rows into the BO under `drm_client_buffer_vmap`. A failed copy
    merges the clip back for the next run.
- Restore and lastclose:
  - `drm_fb_helper_lastclose` → `drm_fb_helper_restore_fbdev_mode_unlocked`
    → `drm_client_modeset_commit`. It never steals the display from an
    active master (the comment in `drm_fb_helper_set_par`).
  - `radeon_driver_lastclose_kms` (`radeon_kms.c:636-639`) only calls
    `drm_fb_helper_lastclose`.

**P1, `fbdev_native_attach` / scanout phase (drivers/fbdev.c; declared in
`ciuki/fbdev_native.h`).**
1. Inside the stopped change that took the aperture
   (`fbdev_change_take_aperture`, registry lease activated), and after
   `fbdev_native_publish` (a LIVE publication of the pinned front), the
   lifecycle worker calls
   `fbdev_native_attach(lease, publication, flags, accel)`.
2. **Direct case (flags 0, radeonfb's case).**
   - One scoped provider access proves that the provider still vouches
     for the BO: actual geometry, physical range and an applied UC/WC
     cache type, all fences signalled.
   - fbdev then maps the published frame's physical range through its own
     change window with the **same** applied type:
     `vmm_alias_write_combined` for WC (the framebuffer MTRR must cover
     it, as Linux `ioremap_wc` inside `arch_phys_wc_add`), `vmm_replace_mmio`
     for UC. No MTRR is reprogrammed, so the provider's TTM mapping and
     this one never disagree on the memory type.
   - The frame becomes `device`: present, with the registry lease handle
     and generation. `console_framebuffer_changed` publishes it.
   - `accel` (the owner's `accel_ops` on that front, or NULL for CPU only)
     becomes the live accelerator.
   - The change ends, and `aperture_phase` is `APERTURE_SCANOUT`.
3. **Shadow case (`FBDEV_NATIVE_SHADOW`, a BO the CPU cannot map: Linux
   `drm_fbdev_use_shadow_fb`).**
   - `device.mapped` is a zeroed kernel RAM shadow of the frame.
   - Every fbdev writer's `present_end` and `fbdev_console_end` add their
     rectangle (the console: its rows) to one union clip, as
     `drm_fb_helper_damage` does.
   - The scanout task copies the damaged rows into the front every 50 ms
     (`HZ / 20`) inside `fbdev_native_access`, under the provider's
     reservation and fence checks. A refused copy merges the clip back,
     as `drm_fb_helper_damage_work` does.
   - No accelerator is admitted on a shadow (the engine would draw behind
     it).
   - None of the three KMS lanes (radeon, i915, nouveau61) needs this
     case today: their Linux fbdev maps the BO directly. It exists so that
     a driver whose Linux fbdev has a `dirty` callback can use the same
     helper.
4. **Change while attached.**
   - `fbdev_change_begin` stops the accelerator as for any frame. It then
     revokes the scanout mapping (console withdrawn, writes drained) and
     returns the phase to `APERTURE_HELD`. The publication stays LIVE, and
     the registry lease is **not** quiesced (that is the hand-back's DMA
     proof, step 3 of P2).
   - The worker may then re-attach (a hand-back refused before it touched
     anything), or withdraw and hand back.
   - `fbdev_firmware_ready` stays false in the scanout phase and in HELD:
     no VBE call while the KMS module owns the CRTCs.
5. **Exclusions.**
   - Attach requires the presenter free, no drawing claim, no engine
     request, no batch, no 3D preparation, and no accelerator.
   - A failed attach leaves the publication LIVE and the change admitted,
     with nothing mapped.
   - `fbdev_native_withdraw` refuses (-EBUSY) while attached.

**P2, the display's KMS scanout owner (core/display.c; `ciuki/display.h`).**
- A display driver registers one `struct display_kms_scanout` provider:
  `handover(ctx, firmware)`, `handback(ctx)` and `restore(ctx, confirmed)`.
- `display_kms_register` records the provider and wakes the display
  worker. `display_kms_unregister` refuses (-EBUSY) while the scanout is
  attached.
- **Hand-over** (`display_kms_poll`, on the display worker, in the desktop
  mode only):
  - Preconditions: no switch, full screen, check, present lease, awaiting
    frame, display grant, or failed-attempt latch.
  - Sequence: `switching`, `fbdev_change_begin`, then `handover(ctx,
    &firmware)`.
  - Success: the provider attached, and the change ended inside
    `fbdev_native_attach`.
  - Failure: the provider undid every step it took and returned the
    aperture to the firmware frame itself (quiesce, then `restore`). The
    display then re-commits the firmware frame through `restore()` if it
    is still revoked, and ends the change. After two failures in a row
    the provider is latched off for the boot (design D7: bounded retries,
    then VESA).
- **Hand-back** (every display transaction that needs firmware video or a
  native mode provider while the scanout is attached, as
  `drm_fb_helper_restore_fbdev_mode` gives the display back):
  - `display_set_impl` (present leases and VBE desktop mode changes),
    `display_check_begin/end`, the frame watchdog's restore,
    `recover_mode` and the firmware hand-back of an unbinding module all
    begin through `change_begin_firmware()`.
  - That function runs `fbdev_change_begin`, then, while the scanout is
    attached, `handback(ctx)`: the provider's ops stop, withdraw, front
    release, the server off its VT, the module frozen (c22, 21.35; c19:
    deactivate and unload), then `fbdev_aperture_quiesce` with the
    provider's DMA-stopped proof. After it `fbdev_firmware_ready()` is
    true.
  - c22 (21.35): a present lease's transaction then calls the provider's
    optional `release`, which drops the kept module and server before the
    firmware mode's 2D owner starts (its 3D backend binds the same device).
  - The firmware mode set follows (`apply`). Its commit becomes
    `restore(ctx, confirmed)` (`fbdev_aperture_restore`), because the
    retired frame's claim is still the aperture lease.
  - A refused hand-back leaves the scanout attached with its ops stopped.
    The provider re-attaches (`fbdev_native_attach` again), and the
    transaction fails with the provider's error. No firmware call runs
    beside a live KMS module.
- **Re-hand-over.** When the desktop is back in a firmware mode and no
  lease or full screen owns the display, the worker hands over again,
  as an X server's EnterVT re-applies its modes (c22: on the kept module
  and server, 21.35). The radeon2d native owner that `fbdev_change_end`
  restarted is stopped by that next change.

**The RADEON.CKM worker (`src/kernel/drivers/video/radeon2d/kms_worker.c`).**
- radeon2d's start registers it for R300/R4xx boards when the KMS module
  is linked and selected (`radeon_kms_host_start` configured), and the
  firmware layout is one ATI accepts (`kms_mode_valid`: 8/15/16/24-bit
  depth, pitch a multiple of 64 pixels and at most 4096 pixels).
- `handover` runs, every step undone on failure:
  1. Claim and map BAR2 (the provider host's register window).
  2. `fbdev_change_take_aperture(BAR0, VRAM)`, then activate the lease.
  3. `radeon_kms_provider_load`.
  4. `ciuki_radeon_kms_activate` (no map, register or port service; the
     generation's lease; the firmware mode as the desired mode).
  5. `ciuki_radeon_kms_scanout`, then `radeon_kms_ddx_front_acquire` (the
     pin), then `fbdev_native_publish(radeon_kms_native_front_access)`.
  6. `radeon2d_kms_ops_start`.
  7. `fbdev_native_attach(lease, publication, 0, &ops)`.
- `handback` (**replaced by c22, 21.35**; this was c19's): withdraw,
  front release, deactivate, provider unload, then
  `fbdev_aperture_quiesce`. Its proof is the provider's: bus mastering
  off, read back. Since c22 the module and the server stay (freeze,
  LeaveVT); this sequence is the fallback for a module that cannot be
  frozen and the `release` op's.
- `restore` is `fbdev_aperture_restore` with the confirmed firmware frame,
  then the BAR2 release (c22: a frozen module keeps BAR2, SUSPENDED).

**Implemented in Continuation 19 (host-proved).**
- **P1.** `fbdev_native_attach`, `fbdev_native_attached` and
  `fbdev_native_shadow_round` (drivers/fbdev.c), with the
  `APERTURE_SCANOUT` phase:
  - `fbdev_change_begin` detaches without quiescing the lease;
  - `fbdev_native_withdraw` refuses while attached;
  - `fbdev_flip_firmware_ready` is false outside `APERTURE_NONE`.
  - The new vmm references are weak, so the host fixtures that include
    fbdev.c without a scanout link unchanged.
  - Evidence: `tests/host/fbdev_native_test.c` `scanout_tests` on the
    production fbdev and the real registry.
- **P2.** `display_kms_register`, `display_kms_unregister`,
  `display_kms_attached` and `display_kms_references` (counted with the
  display slots), plus `change_begin_firmware`, `frame_commit` and the
  `kms_poll` hand-over (core/display.c).
  - Mode-setting transactions hand back: check begin/end, the watchdog's
    restore, the desktop mode set and leases, the recovery ladder, the
    module hand-back and the DOS full screen.
  - Firmware-only operations are refused while attached: DPMS (the
    accelerator's own DPMS is used first), panel sync, power-state save.
  - A failed firmware restore keeps its change admitted for the recovery
    ladder.
  - Evidence: `tests/host/display_kms_test.c` (`test_display_modes.py
    test_kms_scanout`) on the real display service and fbdev.
- **The RADEON.CKM worker.** `radeon2d/kms_worker.c` (a RADEON.CKM
  source), with its kernel environment in `kms_host.c`:
  - BAR2 claim and mapping;
  - configuration space and BIOS shadow shared with the guest path;
  - the module's io maps over the aperture lease (kms_vram.c);
  - X services for memory, clock and log only.
  - radeon2d's start calls `radeon_kms_host_worker_start`, and the module
    exit calls `radeon_kms_host_worker_stop`.
  - Evidence: `tests/host/radeon_kms_worker_test.c` in the activation
    composition on the module model, 7 boards (`test_provider_owner`).
- **Registration is not yet admitted** (`kms_host.c scanout_admitted`
  returns false). While the provider owns the module, the guest 3D
  backend (`radeon_kms_bind` admits one owner) is unavailable until the
  production Gallium PRESENT runs on the provider. This is the lead's
  decision; see the Continuation 19 report.

### 21.31 Continuation 20: DOS full screen and the kept power path under KMS; pixman step 3, the Render picture layer

Lead decisions of 2026-11-28 18:20: (1) the RADEON.CKM worker stays off
until the production Gallium PRESENT lands, and is switched on in the same
change; (2) hand over again after every desktop firmware mode change, as X
does on VT return; (3) a suspend that the module's power path refuses
aborts the suspend, as Linux does.

**The kept power path while the scanout is attached (decision 3).**
Linux suspends a KMS device with the driver's own path: the PCI driver's
`radeon_suspend_kms` (fbdev set to suspended through
`drm_fb_helper_set_suspend`, VRAM evicted, the CP stopped) and
`radeon_resume_kms` (re-post, `drm_helper_resume_force_mode`); no VBIOS
state save runs beside the driver. A failing driver callback fails the
system suspend (`dpm_suspend` returns the callback's error). ATI 6.14.6 KMS
registers no `PMEvent`; X.Org 1.7.7 `xf86PM.c` then suspends with LeaveVT
and resumes with EnterVT, which re-applies the desired modes on the same
front (`drmmode_set_desired_modes`). Hence, in `core/display.c`:

- `power_suspend_kept` with `kms_attached`: `fbdev_power_begin`, then the
  accelerator's power(false) (the KMS owner's `power_op`: LeaveVT) only.
  No `driver->power` or `biosvm_video_power_state` call. The scanout stays
  attached; `fbdev_firmware_ready` stays false throughout.
- A refusal at either step (no power op: -EBUSY; the module's own error
  otherwise) is the suspend's result: the grant suspension is undone and
  the firmware stop path is not tried (it would need firmware video beside
  the module). Before this continuation the kept path ran the firmware
  state save while attached (production `biosvm_video_power_state` then
  refused it through `video_owner`, so every suspend under KMS ended
  refused by `change_begin_firmware`).
- `display_power_resume` under KMS: the accelerator's power(true) only
  (EnterVT). A failure drops the accelerator (fbdev's existing
  `power_resume_failed` quarantine), and the recovery of the mode
  (`recover_mode`) hands the scanout back to the firmware frame through
  the P2 transaction.

**The DOS full screen while attached.** `display_fullscreen_begin` already
begins through `change_begin_firmware` (21.30 P2), so the hand-back runs
before the video BIOS sets the DOS mode; a refused hand-back re-attaches
and the VM continues windowed (-EBUSY: retried). The return restores the
firmware frame the hand-over replaced, not the module's front: the
display now records that frame at the hand-over (`kms_firmware`) and
checks the BIOS's restored layout against it (pitch and base included),
then commits it through the provider's `restore`. The worker hands over
again after the desktop's first frame (decision 2).

**Host evidence.** `tests/host/display_kms_test.c` (production display.c
and fbdev.c): DOS entry/exit with the step trace (stop, hand-back,
withdraw, DMA proof, BIOS DOS mode, provider restore, hand-over after the
frame); refused hand-back at entry; failed restore at the return; the kept
power cycle (LeaveVT/EnterVT only, no firmware save/restore, generation
kept); refused module suspend (busy, error, missing power op: each
returned as the suspend's error); failed EnterVT recovered through the
hand-back. Deliberate controls: firmware save beside the module, no abort,
the return checked against the module's front.

**pixman step 3: the Render picture layer (`xddx/render.c`).**
Upstream structure: `render/picture.c` creates and validates pictures and
dispatches `CompositePicture` → `ReduceCompositeOp` → the screen's
`ps->Composite`; `mi/mipict.c` (render/mipict.c) supplies the composite
clip and region; `fb/fbpict.c` `fbComposite` turns pictures into pixman
images and calls `pixman_image_composite`; EXA's `exaScreenInit` wraps
`ps->Composite` with `exaComposite` (exa_render.c), which tries the
driver's solid fill and `CheckComposite`/`PrepareComposite`/`Composite`/
`DoneComposite` over the region's boxes, then falls back to
`ExaCheckComposite` (CPU access, fbComposite).

- **Records.** `PictureRec`, `SourcePict`, `PictFilterRec` (xddx_dix.h),
  `PictFormatRec` and `PictureScreenRec` (xddx_render.h) are the pinned
  1.7.7 records, member for member; slots for procedures this server does
  not link (glyphs, trapezoids, triangles, indexed colormaps, window and
  colormap wrappers) keep their place as typed pointers and stay NULL.
  The picture record keeps the old stub's tag, so the ports' declarations
  and designated initialisers are unchanged.
- **Opt-in.** `struct xddx_hooks driver_render` (false by default). Without
  it `fbPictureInit` stays the registration it was and `GetPictureScreen`
  answers NULL, so the existing ports' Composite wrappers (VMware cursor,
  SiS) keep their reviewed path. The ATI KMS descriptor opts in.
- **Views** (generate.py, whole upstream functions, PATCHES.md K1-K5):
  picture.c, filter.c, mipict.c, dixutils.c, exa_render.c, as listed
  there. K1/K2/K4 remove the window branches (no windows: a picture is
  created on a pixmap, a window drawable is refused with BadMatch), K3
  frees `filter_params` in FreePicture (1.7.7 leaks them), K5 converts the
  alpha before a shift into bit 31 (UBSan found the undefined shift).
- **Native parts, upstream lines cited.** `PictureInit`/`miPictureInit`/
  `fbPictureInit` (no resource types: no client creates IDs here); the
  default formats follow `PictureCreateDefaultFormats` for the native
  screen (the root TrueColor/DirectColor visual from the screen's masks
  and offsets, the server's pixmap depths), with the table on the heap
  (upstream's 8 KiB stack table breaks the 4 KiB frame limit);
  `PictureCloseScreen`'s teardown runs in the screen fini, and filter.c's
  name table is released with the server heap. `dixLookupResourceByType`
  answers "no such resource" (no client resources), so ChangePicture's
  alpha-map and clip-mask IDs refuse as an unknown ID does.
- **fbComposite** is split at its one hand-over: `render.c` reads the
  PicturePtr into plain records (`xddx_render_pixman.h`) exactly as
  `create_bits_picture`/`set_image_properties` read it, and
  `render_pixman.c`, compiled with pixman's own headers like
  `pixman_glue.c`, builds the images and composites (fbpict.c 146-185,
  210-226, 236-409). Gradient sources are not created by any selected
  path; a picture without bits or a solid fill composites nothing.
- **exaComposite**: the source repeat removal, `exaTryDriverSolidFill` (1x1
  repeating or solid source with Src, or Over without source alpha; pixel
  conversion through the selected `exaGetRGBAFromPixel`/
  `exaGetPixelFromRGBA`), `exaTryDriverComposite` and the CPU fallback. No
  migration (the native EXA keeps driver pixmaps resident); "accel
  blocked" is the native EXA's `xddx_exa_pixmap_valid`. The copy
  (`exaCopyNtoN`), tiled fill (`exaFillRegionTiled`) and two-pass
  component-alpha shortcuts are not taken: upstream falls through to the
  same driver composite or fallback when they fail, which draw the same
  pixels.
- **Linking.** render.c is a SHARED server unit; render_pixman.c is a
  server library unit (pixman_build.py kernel_units), so the kernel and
  module links resolve `xddx_pixman_composite`, which render.c references
  weakly (ALLOWED_UNDEFINED in combined objects).

**Host evidence.** `tests/host/test_xddx_render.py` (-m32, ASan/UBSan; the
whole shared server, pixman 0.46.4 in the host-i386 profile,
render_pixman.c): opt-in, default formats and filters, CreatePicture/
ChangePicture/transforms/filters, ten composites (Src/Over/Add, clipping,
negative origin, repeat, quarter turn, bilinear scale, a8 mask, solid
source, op reduction) byte-identical to an independent pixman oracle
(`xddx_render_oracle.c`), FreePicture and teardown with every heap block
back, and exaComposite with a recording driver (the clipped region's
boxes, refusals falling back after the engine wait, the solid path's
converted pixel).

**Not in this step.** ATI's R300 Composite hooks are now installed on a
screen that has a picture screen (`radeon_exa_funcs.c` with RenderAccel)
and are reached by `exaComposite`; their run on the activated KMS server
against the CS checker and the R300 engine model is step 3b, with
`xf86Rotate.c` (step 4) as the first in-server caller. Glyphs,
trapezoids and triangles (render/glyph.c, mitrap.c, mitri.c, fbtrap.c) have
no in-server caller and stay unlinked.

Research: xorg-server 1.7.7 (pinned archive) `render/picture.c` 145-428,
613-713, 715-806, 1062-1300, 1368-1420, 1505-1732; `render/filter.c`;
`render/mipict.c` 41-490, 608-643; `fb/fbpict.c` 146-185, 210-409,
486-501; `exa/exa.c` exaScreenInit (Composite wrap);
`exa/exa_render.c` 130-349, 636-783, 887-1083; `exa/exa_unaccel.c`
ExaCheckComposite; `hw/xfree86/common/xf86PM.c`; xf86-video-ati 6.14.6
`radeon_kms.c` 1037 (fbPictureInit), `radeon_exa_funcs.c` 849-868 (R300
hooks); Linux 6.1.100 `radeon_device.c` `radeon_suspend_kms`/
`radeon_resume_kms`, `drm_fb_helper.c` `drm_fb_helper_set_suspend`;
pixman 0.46.4 `pixman.h` (image, transform, filter, repeat API).

### 21.32 Continuation 20 (second session): pixman step 4, `xf86Rotate.c` on the shared server

Upstream structure (X.Org 1.7.7 `hw/xfree86/modes/xf86Rotate.c`, pinned
archive): `xf86CrtcRotate` computes the CRTC's transform
(`RRTransformCompute`); an untranslated identity that fits the screen
retires any shadow (`xf86RotateDestroy`), anything else asks the driver for
a per-CRTC shadow (`shadow_allocate` now, `shadow_create` at the next
`xf86RotatePrepare`), creates the screen's rotation damage
(`DamageCreate(..., DamageReportNone, ...)`) and wraps the screen's
`BlockHandler`. `xf86RotateBlockHandler` → `xf86RotateRedisplay` registers
that damage on the screen pixmap, intersects it with each transformed
CRTC's `bounds` and composites the damaged boxes into the shadow
(`xf86RotateCrtcRedisplay`: `CreatePicture` on the root, `SetPictureTransform`
with `crtc_to_framebuffer`, the CRTC filter, `CompositePicture(PictOpSrc)`),
then empties the damage. `xf86CrtcSetModeTransform` calls `xf86CrtcRotate`
in the server's own modeset path; drivers with `set_mode_major` call it
themselves (ATI 6.14.6 `drmmode_set_mode_major`, drmmode_display.c 397,
which then scans out `rotate_fb_id`). `xf86CrtcSetOrigin` calls it before
`set_origin`; `xf86CrtcCloseScreen` calls `xf86RotateCloseScreen`; ATI's
LeaveVT calls `xf86RotateFreeShadow` when the server declares it
(`HAVE_FREE_SHADOW`, configure.ac 220 `AC_CHECK_DECL` on `xf86Crtc.h`,
which 1.7.7 declares at line 774).

**Contract.**

- **Source.** `hw/xfree86/modes/xf86Rotate.c` imported byte for byte into
  `third_party/xorg-server-headers/src` (UPSTREAM.json, SHA256SUMS). A
  generated view (`gen/xf86Rotate.c.inc`, whole functions:
  xf86RotateCrtcRedisplay, xf86CrtcDamageShadow, xf86RotatePrepare,
  xf86RotateRedisplay, xf86RotateBlockHandler, xf86RotateDestroy,
  xf86RotateFreeShadow, xf86RotateCloseScreen, xf86CrtcFitsScreen,
  xf86CrtcRotate) is included by a new server unit `xddx/rotate.c`.
  Listed patches X1-X5 (PATCHES.md):
  - X1: the composite source is the screen pixmap with the root visual's
    format (`PictureMatchVisual`), not the root window: the native server
    has no windows (K1). Without a compositing manager the root window's
    contents with `IncludeInferiors` are the screen pixmap's pixels, so
    the composite reads the same bits. `compGetWindowVisual`/
    `compWindowFormat` are not selected.
  - X2: a CRTC whose `shadow_create` returned no pixmap is skipped by the
    redisplay (1.7.7 would build a picture on a NULL drawable); the next
    prepare retries `shadow_create` and damages the whole CRTC.
  - X3: the source picture is freed when the destination picture or the
    transform fails (1.7.7 returns and leaks it per redisplay).
    X2's and X3's defects are still in current xserver master (checked on
    2026-11-28 through the GitHub mirror); an upstream report is the
    owner's call, the reproductions are kept (host test and controls).
  - X4: `xf86CrtcRotate` is renamed `xddx_xf86CrtcRotate_core` (static);
    `rotate.c` exports `xf86CrtcRotate` as a checked wrapper (below).
  - X5: the bounds helpers are the pinned pixman's `pixman_transform_bounds`
    and `pixman_f_transform_bounds` (`pixman-matrix.c`, M1 selection),
    reached as `xddx_transform_bounds`/`xddx_f_transform_bounds`, since
    the kernel also links the whole pixman library under the upstream
    names (render_pixman.c).
  - X6: `xf86RotateCloseScreen` also unregisters and destroys the rotation
    damage and restores the wrapped `BlockHandler` while a CRTC is still
    transformed (1.7.7's `xf86RotateDestroy` returns early then). The
    native screen pixmap is borrowed, never destroyed, so nothing else
    would release that damage before the next generation, which would
    otherwise inherit a freed damage pointer and a stale wrap. Upstream
    reached the same end in 2014 (`61afe950e6a1`: the damage dies with the
    screen pixmap and close forgets it; `3319e7041ff8`: the block handler
    unwraps itself when no damage remains).
  - X7: `xf86RotateFreeShadow` is renamed `xddx_xf86RotateFreeShadow_core`
    behind a wrapper that returns when the screen has no CRTC
    configuration: a driver's LeaveVT may run after a failed or 2D-only
    start (the radeon CP fixture's LeaveVT does), and 1.7.7 dereferences
    the configuration unconditionally.
- **Kept as pinned, reported** (c21: both fixes are now backported as
  listed patches R5 and X8, 21.33). Two 1.7.7 behaviours stay, as the owner's
  decision to keep the server at 1.7.7 implies; carrying their upstream
  fixes is a lead decision:
  - `RRTransformCompute` translates rotations and reflections by
    `height-1`/`width-1` (rrtransform.c 186-241): a rotated CRTC shows the
    frame shifted by one pixel, the opposite edge transparent. Upstream
    `80d1a548d6ce` (2010-06-22, first in 1.9.0) uses `height`/`width` and
    adjusts xf86Cursors.c's hotspot rounding with it (the shared cursor
    transform of round 7 follows 1.7.7).
  - The identity branch of `xf86CrtcRotate` calls `xf86RotateDestroy`
    before clearing `transform_in_use`, so the screen's rotation damage
    stays registered after an unrotation until close (harmless: the
    redisplay skips untransformed CRTCs and empties it). Upstream keys the
    cleanup on `rotatedData` since `245cb8e94fd1` (2011-10-03, first in
    1.12.0).
  Sources: the freedesktop xserver history through its GitHub mirror
  `freedesktop-unofficial-mirror/xorg__xserver` (gitlab.freedesktop.org
  and cgit refused automated access on 2026-11-28).
- **Checked wrapper** (replaces crtc.c's identity-only service, 21.7).
  Before the upstream body: the server is healthy, the CRTC's mode and
  origin are inside the protocol's 16-bit coordinate space (as before), and
  a CRTC that needs a shadow (rotation, reflection, a non-identity client
  transform, or a translation that does not fit), and any CRTC with a client
  transform at all, is admitted only when (a) the screen has
  a Render private (`driver_render`, 21.31: only the ATI KMS descriptor
  today) and (b) the driver supplies `shadow_allocate`, `shadow_create`
  and `shadow_destroy`. Otherwise it is refused before any state changes,
  exactly as before this step, so every other port keeps its behaviour
  (1.7.7 would call a NULL `shadow_allocate`, or redisplay a screen that
  has no Render private). After the body a latched server fault (a driver
  callback failed) answers FALSE.
- **Bounds.** `pixman_f_transform_bounds` converts `floor`/`ceil` of each
  transformed corner to `int` and stores it in a 16-bit box. The wrapper
  first transforms the four corners and refuses non-finite or
  out-of-range (outside [-32768, 32767]) results before the upstream body
  runs, so no conversion is undefined (C99 6.3.1.4). `floor`/`ceil` come
  from transform.c's bounded private helpers, as M5 does.
- **Modeset.** `xf86CrtcSetMode` admits a rotation; `crtc.c` follows
  `xf86CrtcSetModeTransform`: the server's own path calls `xf86CrtcRotate`
  after the mode fixups (a driver with `set_mode_major` calls it itself),
  and a refusal restores the saved mode, origin and rotation. The native
  server only calls it there when the CRTC is or becomes transformed
  (rotation other than `RR_Rotate_0`, `transform_in_use`, or a shadow
  present), so an unrotated mode_set port runs exactly the transaction it
  ran before. `xf86CrtcSetOrigin` does the same before `set_origin`. The
  firmware-kept path (fx-ddxr128) still refuses a rotation.
- **Lifetimes.** `xf86RotateCloseScreen` runs in the native
  `xf86CrtcCloseScreen` (randr.c `native_close`) before the RandR records
  go, as 1.7.7 does; the rotation damage is owned by the server's damage
  list (released with its owner at generation end like any damage). The
  wrapped BlockHandler follows upstream (it stays wrapped; `fbScreenInit`
  installs a fresh chain each generation). `EnableLimitedSchedulingLatency`/
  `DisableLimitedSchedulingLatency` are native no-ops: the native server
  has no client scheduler (dix/dispatch.c uses them to shorten client
  time slices).
- **ATI.** `ciuki/config.h` defines `HAVE_FREE_SHADOW` as upstream's
  configure does against 1.7.7's `xf86Crtc.h`, so the KMS LeaveVT frees
  the shadows (radeon_kms.c 1205-1207); listed in the ATI PATCHES.md.

**Host proof** (`tests/host/xddx_render_test.c`, -m32, ASan/UBSan, the
whole shared server and pixman): a CRTC with ATI-shaped shadow hooks
(`set_mode_major` calling `xf86CrtcRotate` as drmmode_display.c does) on a
Render screen. For RR_Rotate_90, 180, 270 and Reflect_X: the modeset
allocates the shadow, the first block handler composites the whole CRTC,
a later damaged rectangle recomposites only its transformed bounds, and
each time the whole shadow equals the independent pixman oracle composited
with the same `crtc_to_framebuffer` transform. Then: the return to
RR_Rotate_0 retires the shadow and the damage; `shadow_allocate` failure
restores the previous mode; `shadow_create` failure is skipped (X2) and
recovers at the next prepare; `xf86CrtcSetOrigin` moves the transform
and the shadow is redrawn; close while rotated releases shadow, damage and
the wrap (X6); a screen without the Render opt-in, a driver without shadow
hooks and an invalid rotation are refused with nothing changed; the
bounds helpers refuse corners outside the 16-bit box; every heap block
returns. The pixel comparison leaves out x8r8g8b8's unused byte, which
pixman's 90/270-degree fast path copies and its general path sets.

**Not in this step.** The ATI KMS run of the same transaction on the
activated server against the radeon module model (`drmmode_crtc_shadow_*`
through real libdrm/TTM, the rotated scanout read back) is step 4b, with
step 3b (R300 Composite hooks under the CS checker). CiukiOS has no caller
that requests a rotation: the desktop settings expose none, so the
service is reachable only through the X server interfaces.

Research: xorg-server 1.7.7 (pinned) `hw/xfree86/modes/xf86Rotate.c`
46-527, `xf86Crtc.c` 253-423 and 737-760, `xf86Crtc.h` 649-681 and 774;
`dix/dispatch.c` (`EnableLimitedSchedulingLatency`); xf86-video-ati 6.14.6
`configure.ac` 220-223, `src/drmmode_display.c` 390-420 and 503-616,
`src/radeon_kms.c` 1200-1210; pixman 0.46.4 `pixman-matrix.c` 586-640 and
1014-1061.

### 21.33 Continuation c21: upstream rotation backports, step 3b (R300 Composite on the activated KMS server), step 4b (rotation on it)

Lead decisions of c21 (2026-11-29): the X server stays on 1.7.7 (owner
decision 2026-11-28); bug fixes from later upstream releases are backported
as listed patches; ATI's rotation buffer follows upstream (21.7 amendment).

**1. Backports (contract).**

- `80d1a548d6ce` (xserver 1.9.0, "rotation: fix cursor and overlap of one
  pixel"): listed patch R5 on `rrtransform.c` (`RRTransformCompute`
  translates rotations by `height`/`width` and reflections by the whole
  extent). The same commit changes `xf86_crtc_set_cursor_position`: the
  hotspot pixel's centre (`+ 0.5`) is transformed and floored. On this
  server that branch is the native H2 glue, so `transform.c`
  `xddx_transform_position` changes for every port's cursor. Host proof:
  the cursor point oracle (floor of the transformed pixel centre, exact
  rationals), the positioning case, and a check that for all 16 rotations
  and reflections the cursor hotspot lands on the CRTC pixel that scans out
  the pointer's frame pixel (`xddx_cursor_transform_test.c`
  `rotated_hotspot`), with production transforms from
  `xddx_transform_compute`. The RandR composition oracle
  (`xddx_randr_transform_test.c`) and the xf86Rotate proof
  (`xddx_render_test.c` section 7: every CRTC pixel shows a frame pixel, no
  transparent edge, `SetOrigin` bounds `[1, 65)`) carry the new geometry.
- `245cb8e94fd1` (xserver 1.12.0): only its `xf86RotateDestroy` hunk, as
  listed patch X8. The damage cleanup keys on a remaining `rotatedData`, so
  the rotation damage goes with the last shadow at unrotation. The commit's
  `driverIsPerformingTransform` member is a 1.12 ABI addition (`XF86_CRTC_VERSION`
  4) that the pinned 1.7.7 `xf86CrtcRec` and every pinned DDX lack; it is
  not carried. Host proof: section 7's unrotation now finds no rotation
  damage, and the block handler, still wrapped as upstream leaves it,
  returns at once.

**2. Step 3b: ATI's R300 Composite hooks on the activated KMS server.**

Upstream structure: ATI 6.14.6 installs `R300CheckComposite`,
`R300PrepareComposite`, `RadeonComposite` and `RadeonDoneComposite`
(radeon_exa_funcs.c 849-863) when RenderAccel is on, for every family below
RS400. Its KMS EXA is mixed (`EXA_HANDLES_PIXMAPS | EXA_MIXED_PIXMAPS`): a new
pixmap lives in system memory until an accelerated operation migrates it.
1.7.7's `exaTryDriverComposite`/`exaTryDriverSolidFill` call
`exaDoMigration(..., TRUE)` after the composite region is computed
(exa_render.c 313-321, 717-736). `exaDoMigration_mixed`
(exa_migration_mixed.c 74-108) gives each pixmap a driver pixmap and copies
its system data in, unless one is pinned in system memory. The
`accel_blocked` that gates the attempt is only `exaSetAccelBlock`'s driver
limits (exa.c 183-204, exa_mixed.c 86-88).

Contract (render.c, exa_pixmaps.c):
- `do_migration` in the native `exaTryDriverComposite`/`exaTryDriverSolidFill`
  at the upstream points, for mixed screens only. The driver-pixmap and
  classic screens keep their resident pixmaps; their behaviour is unchanged.
  - The native `exaMoveInPixmap` is the migration step. It creates the
    driver pixmap and uploads the whole authoritative system copy through
    the driver's `UploadToScreen`. Where upstream keeps a damage record, the
    native EXA keeps the whole copy, so the pixels are the same.
  - A pixmap under CPU access or with external storage counts as pinned
    (`xddx_exa_access_pinned`, new), and then nothing migrates, as upstream.
- `accel_blocked` of a mixed pixmap still in system memory is
  `exaSetAccelBlock`'s width, height and pitch limits, on the pitch
  `exaSetFbPitch` gives. Before this change, the native check (offscreen
  validity) refused every such pixmap before the migration.
- The persistent-view rule of 21.7 is unchanged for these pixmaps: the
  migration writes through `UploadToScreen`, and no view outlives it.

Host proof (`tests/host/radeon_kms_composite_test.c`, linked into the
activation composition, run after the accel ops on 7 boards, in both the
module harness and the provider owner, ILP32 ASan/UBSan and LP64):
- Source and mask pixmaps start in system memory (mixed) and are written
  through `exaPrepareAccess`, as a client PutImage does.
- `CompositePicture` runs Src, Over, Over with an a8 mask, and a clipped
  composite with a source offset into the front.
- Each composite is one driver composite and no software one. The source
  and mask migrated before `R300PrepareComposite`. The 3D engine model drew
  the region: exactly the 10 x 8 visible pixels in the clipped case.
- The CRTC scanout equals Render's operators on premultiplied ARGB within
  one step per channel: the engine's precision is its own, and the CB's
  conversion rounding is undocumented.
- The stream passes the module's `r300_cs_parse` and is fetched by the CP
  from an IB.

The R300 engine model (a test oracle, `tests/host/radeon_kms_r300_model.c`)
gains:
- the blend unit: [R3XX] RB3D_BLENDCNTL 301-420 and RB3D_ABLENDCNTL 122-160,
  the D3D and GL factor codes, COMB_FCN 0-7, separate alpha. Constant-colour
  factors and DISCARD_SRC_PIXELS stay refused;
- point-sampled textures with the clamp modes ATI uses: [R3XX] TX_FILTER0
  CLAMP_S/T wrap, last texel, and border colour (TX_BORDER_COLOR, "same
  format as the texture"), for 8:8:8:8 and 8-bit texels.

The first run, before these additions, reported "blending
(RB3D_BLENDCNTL.ALPHA_BLEND_ENABLE)" after the checker had accepted the
stream: the producer is ATI's unchanged code.

**3. Step 4b: rotation on the activated ATI KMS server.**

The transaction is upstream's:
- RandR's `xf86RandR12CrtcSet` → `xf86CrtcSetMode` → ATI
  `drmmode_set_mode_major` → the shared `xf86CrtcRotate` (21.32).
- `drmmode_crtc_shadow_allocate` (VRAM rotation BO, persistent view per the
  21.7 amendment, `drmModeAddFB`) → SetCrtc on `rotate_fb_id`.
- The server's block handler: `xf86RotateBlockHandler` →
  `CompositePicture(PictOpSrc)` from the front into the shadow pixmap with
  `crtc_to_framebuffer`, which is R300 Composite with a transform (step 3b),
  then `RADEONBlockHandler_KMS` flushes the CS.
- Unrotation destroys the shadow, framebuffer and view, then SetCrtc on the
  front. With X8 the damage goes too.
- LeaveVT frees the shadows (HAVE_FREE_SHADOW). EnterVT's
  `drmmode_set_desired_modes` rotates again from the desired state that
  RandR records.

The native accel entry points (`xddx_fill`/`xddx_copy`/`xddx_image`) do not
wrap GC operations, so they report no damage. A rotated CRTC is redrawn from
damage reported through the damage layer (`DamageRegionAppend`), as X's GC
damage wrappers report it. Connecting CiukiOS's own desktop drawing to that
damage is part of giving the desktop a rotation setting, which CiukiOS does
not have (21.32).

Host proof (`rk_r300_rotation`, same composition and boards). The CRTC
scanout of the model's VRAM equals the frame through the RandR rotation
with R5 (transparent black outside the frame, Render RepeatNone) for:
- RR_Rotate_90: the whole CRTC is redrawn at the first dispatch turn, one
  driver composite;
- a reported damage: exactly 30 x 40 pixels redrawn; no damage, no
  composite;
- RR_Rotate_180 at the same size: the shadow BO is kept and redrawn;
- a VT leave and enter while rotated: the shadows are freed, then rotated
  again on the desired state, with the frame repainted after EnterVT
  clears the front;
- Reflect_X and RR_Rotate_270;
- unrotation: no rotation BO, framebuffer or view left, no rotation damage,
  the CRTC scans the front, the front's pixels unchanged.

Throughout, the CRTC's framebuffer is checked through `drmModeGetCrtc`, the
3D model reports nothing unsupported, and the activation teardown returns
every server allocation.

Research:
- xserver history (GitHub mirror `freedesktop-unofficial-mirror/xorg__xserver`,
  read-only): `80d1a548d6ce` and `245cb8e94fd1` diffs.
- xorg-server 1.7.7 (pinned archive):
  - `exa/exa_render.c` 253-349, 636-783;
  - `exa/exa_migration_mixed.c` 74-120;
  - `exa/exa_mixed.c` 60-100;
  - `exa/exa.c` 183-213;
  - `randr/rrtransform.c` 172-248;
  - `hw/xfree86/modes/xf86Cursors.c` 320-345;
  - `hw/xfree86/modes/xf86Rotate.c` 277-311.
- xf86-video-ati 6.14.6:
  - `radeon_exa_funcs.c` 845-870;
  - `radeon_exa_render.c` 1136-1700, 2160;
  - `drmmode_display.c` 380-420, 503-616;
  - `radeon_kms.c` 1200-1210.
- AMD "R3xx 3D Register Reference" rev 1.0 (2008): RB3D_ABLENDCNTL (122-160),
  RB3D_BLENDCNTL (301-420), TX_BORDER_COLOR (2463), TX_FILTER0 (2581-2640).

### 21.34 Continuation c21: production Gallium PRESENT on the KMS provider, the worker switched on

Lead decision 1 of Continuation 20: switch the RADEON.CKM worker on in the
same change that completes production Gallium PRESENT, so that R300/R4xx 3D
never falls back to software. Lead decisions of Round 9-12 (D-G7/G8):
present as DRI2 does with the X.Org DDX. The client renders into a VRAM
back buffer the server names, and the server copies it to the front with
the GPU (radeon_dri2_copy_region), under the kernel's implicit
synchronization. Clients are authenticated through the primary as Linux
does. The pinned previous-front throttle (radeon_dri2.c 472-487) stays.

**Upstream structure (the model).**
- Mesa's DRI2 loader opens the primary node, gets a magic
  (`drmGetMagic`), and the X server authenticates it (`DRI2Authenticate` →
  ATI's `drmAuthMagic` on the master).
- `DRI2GetBuffers` returns the drawable's BackLeft buffer by flink name
  (ATI `radeon_dri2_create_buffer`, a VRAM BO). st/dri imports it
  (`dri2_allocate_textures`, `resource_from_handle`,
  WINSYS_HANDLE_TYPE_SHARED → GEM_OPEN, DRM_AUTH) and renders into it.
- `DRI2CopyRegion`/`DRI2SwapBuffers` makes the server copy back → front
  with the GPU (`radeon_dri2_copy_region`: EXA copy, `radeon_bo_wait` of
  the front as the throttle).
- The client never waits for its own fence. The kernel orders the server's
  CS after the client's (one ring on R300; radeon_cs's reservation fences).

**Contract.**
1. **Kernel server endpoints** (ATI `ciuki/radeon_kms_activation.c`, private
   RADEON.CKM interface, one server turn each):
   - `ciuki_radeon_kms_authenticate` (`DRI2Authenticate`);
   - `ciuki_radeon_kms_present_acquire` (`radeon_ddx_present_acquire`: the
     screen pixmap's retained VRAM back, its name and pitch);
   - `ciuki_radeon_kms_present_submit` (`radeon_ddx_present_submit`: the
     DRI2 copy and the CS flush);
   - `ciuki_radeon_kms_present_release`.
   - Each refuses a stale server, a latched fault or an inactive VT.
2. **Worker.** `kms_worker.c` gives the 3D backend a provider record (the
   attached frame's lease generation and size, plus the four operations)
   through a new env hook, `present`, right after the attach. At the
   hand-back it withdraws the record before anything else, while the server
   is still active. A refused withdraw that re-attaches gives the record
   again. `kms_host.c` forwards the record to
   `radeon_kms_backend_operations.provide`, and `scanout_admitted()` is now
   true.
3. **Backend provider mode** (`kms_owner.c`, while a provider record is
   given):
   - **Qualification:** the service's generation must equal the record's.
   - **reserve:** binds the provider's loaded module device, with no load.
     **unreserve:** releases the back.
   - **Layout:** a whole-mode OPEN acquires the back once (it is held until
     the last client goes) and names it in `ciuki_drm_info.back`, with
     `color_pitch`; `front` is 0. A smaller client gets no back. Its
     PRESENT then has nothing to copy (-EOPNOTSUPP): the provider keeps no
     CPU copy path into its front.
   - **Authentication:** a new optional adapter owner hook, `authenticate`
     (`linuxdrm/adapter.[ch]`, a listed layer change for fx-gpuplat).
     - An OPEN whose layout names a back opens the client's file on the
       primary node instead of the render node, as Mesa's DRI2 loader does.
     - The owner gets its magic (upstream `drm_getmagic` through the module,
       `radeon_kms_file_magic`), and the server's master authenticates it.
     - Upstream `drm_gem_open_ioctl` (DRM_AUTH) then admits the back's
       name: the module runs with `gem_names` as a full KMS provider.
   - **PRESENT:**
     - The client's GEM handle must name the back object
       (`radeon_kms_handle_name`), with offset 0, the back's pitch and the
       whole mode.
     - The server's copy then runs inside the display's presenter section
       (`fbdev_render3d_enter` of the record's generation). That excludes
       the desktop's accel_ops, which drive the same single-threaded
       server. The section's engine sync is the front-idle wait at the same
       point as upstream's throttle.
     - A server fault (-EIO) loses the backend (render3d quarantine).
   - **Withdrawal:** the service's clients are closed first (their DRM files
     hold the module that the provider unloads at the hand-back), the owner
     is unregistered, and the back is released on the live server.
     A client's next request then fails, as after any display change; a new
     service is created on the next generation.
4. **Client** (`sdk/gallium/r300.c`, with `sdk/mesa/device.c` passing
   `back`). When the layout names a back:
   - import it by name (the round 7 import, keyed by name);
   - blit the frame into it, `flush_resource`, flush;
   - drop the fence without waiting;
   - send PRESENT with the imported back's KMS handle and pitch.

   The legacy direct-scanout path (`front` named by the guest owner) and the
   CPU fallback are unchanged. They serve the boards and starts where the
   KMS worker is not attached (radeon2d stays the 2D owner there,
   Continuation 18 decision 1).
5. **No ABI change.** `ciuki_drm_info.back` and `struct ciuki_drm_present`
   already exist (abi.h); no syscall or message number is used.

**Host proof** (activation composition, display tier, 7 boards, ILP32
ASan/UBSan and LP64). On each worker cycle, while the real worker's scanout
is attached and its record is with the real backend (forwarded by the glue
as `pw_present` does):
- QUERY and smaller clients get no back. The whole-mode OPEN gets the
  back's name and pitch, and the same back on a second layout.
- `reserve` binds the provider's device.
- A primary client's GEM_OPEN of the name is refused with -EACCES before
  the owner's authenticate hook, and admitted after it.
- The client writes a frame into the back. Shape refusals: another pitch,
  a smaller frame, an unknown handle, a lease without the back.
- PRESENT runs the server's GPU copy, and the CRTC scanout of the model's
  VRAM equals the frame.
- The counters show one present, one authentication and the section
  closed.
- `unreserve` releases the back, and a new layout acquires it again.
- At the hand-back the record is withdrawn before the unload, and the
  clients are closed.

The live Mesa r300 client on this path (the LP64 `--gallium-ddx` tier,
`rk_gallium_render_back`) still runs against the component harness. Its run
on the worker's server is listed as remaining (section 6 of the report).

### 21.35 Continuation c22: the module kept loaded across the firmware hand-back (lead decision 2 of 2026-11-29)

Lead decision 2 (2026-11-29 01:45): "as Linux, the module stays loaded
across a hand-back to the firmware/VT switch; client files stay open, the
server drops and regains master, and clients resume." This replaces the
c19 hand-back (CloseScreen, server exit, module unload) of 21.30.

**Linux and X.Org (primary sources).**
- X.Org 1.7.7 `hw/xfree86/common/xf86Events.c` `xf86VTSwitch`: leaving
  calls the driver's `LeaveVT` and clears `vtSema`; entering calls
  `EnterVT`. `hw/xfree86/dri2/dri2.c` has no VT hook: DRI2 drawables and
  their buffers survive a VT switch.
- xf86-video-ati 6.14.6 `radeon_kms.c` `RADEONLeaveVT_KMS` drops DRM
  master (`radeon_drop_drm_master`), `RADEONEnterVT_KMS` sets it and
  `drmmode_set_desired_modes`.
- Linux 6.1.100: radeon.ko stays bound across a VT switch; its clients'
  files stay open. Where the device is used by something else while the
  driver stays bound (hibernation image creation), the driver's own pair
  for a powered device runs: `radeon_drv.c` 404-414
  `radeon_pmops_freeze` = `radeon_suspend_kms(dev, false, true, true)`,
  `radeon_pmops_thaw` = `radeon_resume_kms(dev, false, true)`
  (`radeon_device.c` 1543-1765): displays off (connector DPMS), front
  buffers and cursors unpinned (except the fbdev object), VRAM evicted,
  fences waited (forced on failure), BIOS scratch saved, the asic's
  suspend (`r300_suspend`/`r420_suspend`: CP, write-back, IRQ and GART
  off), hpd fini, the GART table evicted, AGP suspend; families below
  CEDAR are not reset at freeze. The thaw: AGP resume, `radeon_resume`
  (`r300_resume`: GART off, clocks, asic reset, re-post through the BIOS
  tables `radeon_combios_asic_init`/`atom_asic_init`, `r300_startup`),
  IB ring tests, scratch restored, cursors pinned, `drm_helper_resume_
  force_mode` and DPMS on.
- libdrm 2.4.110 `xf86drm.c` 624-632: `drmIoctl` repeats a request that
  answers EINTR or EAGAIN.

**Why the freeze, not only LeaveVT.** On Linux the console that takes the
VT is the KMS driver's own fbdev; here the firmware (VBE mode set, DOS full
screen) reprograms the chip and writes VRAM through the whole aperture. So
the module is frozen with its own PM pair, which leaves nothing of it in
VRAM except pinned kernel objects (stolen VGA memory) and nothing mapped,
and the aperture is quiesced with that proof.

**Worker (`radeon2d/kms_worker.c`), new stage SUSPENDED.**
- `handback`: the 3D provider record goes *away* (clients and the DRI2
  back kept, every request waits), the publication is withdrawn (refusal:
  re-attach as before, the record back), ops end, the front released, the
  server leaves its VT (`xddx_leave`: LeaveVT, master dropped), the module
  frozen (`radeon_kms_provider_suspend`), the aperture quiesced with the
  frozen proof (provider FROZEN and no aperture mapping of the module
  live). QUIESCED with `frozen`.
- Fallback: when the front release, LeaveVT, freeze or quiesce fails, the
  c19 path runs from that point (record withdrawn, clients closed,
  CloseScreen and exit of the away server, unload of the possibly frozen
  module, quiesce with the unloaded proof).
- `restore`: `fbdev_aperture_restore`, then BAR2 released in both cases
  (as after c19, the firmware mode's radeon2d 2D owner claims it: a
  refused register claim would make its start fail, and fbdev blocks an
  accelerator whose start failed); frozen: SUSPENDED, otherwise IDLE.
- `handover` from SUSPENDED: layout check, BAR2 claimed again and given
  to the frozen provider (`radeon_kms_provider_rehost`: the same function,
  range and window), the aperture taken (refusal: BAR2 released again,
  still SUSPENDED, nothing owed), `radeon_kms_provider_resume` (thaw),
  then the server back on its VT (`xddx_enter`: EnterVT) when the firmware
  layout and size are the server's, or a new server on the same module
  (CloseScreen and exit, then activation with the new mode: a new
  `epoch`) otherwise; then front, publication, ops and attach as at a
  first hand-over, and the record back (`away` cleared, the new frame's
  generation, the epoch). Any failure provides NULL (clients closed) and
  unwinds from ACTIVE (CloseScreen, unload, quiesce, owed).
- `release` (new optional op of `display_kms_scanout`): from QUIESCED-
  frozen or SUSPENDED, the record withdrawn, CloseScreen and exit of the
  away server, the frozen module unloaded (from SUSPENDED BAR2 is claimed
  again for the unload's off writes, then released). `core/display.c` calls it in a present lease's transaction
  (`display_set_impl` with `delegated`) right after the hand-back: the
  lease's firmware mode restarts radeon2d, whose guest 3D backend
  (kms_owner.c guest mode) binds the same device (`radeon_kms_bind`: one
  binding). A lease at the desktop's own layout never hands back (the
  same-layout early return of `display_set_impl`) and keeps the provider.
- `unregister` from SUSPENDED releases first.

**Module (`radeon_kms/device.c`, `provider.c`).**
- `radeon_kms_freeze`/`radeon_kms_thaw`: `radeon_pmops_freeze`/`_thaw`
  through `linuxdrm_call`; after the freeze the VGA BIOS's scratch words
  are written back (D9; the module's own were saved by
  `radeon_save_bios_scratch_regs` for the thaw). A thaw that leaves no
  acceleration (`accel_working` cleared by the ring tests) quarantines.
- While frozen the module's interrupt action is disabled (`disable_irq`,
  enabled again before the thaw), because BAR2 goes back to the firmware
  mode's 2D owner: a shared line must not run the handler against
  registers the module no longer holds. Listed CiukiOS difference: Linux's
  freeze keeps the handler (its registers stay the driver's;
  `r100_irq_disable` masked the chip's sources).
- Gate while frozen: every client ioctl except `GEM_CLOSE` answers
  -EAGAIN (libdrm's `drmIoctl` repeats it, so a Mesa client waits as a
  frozen process would); the module's CPU present answers -EAGAIN, its
  idle check answers 0 (every fence was waited for or forced), its polled
  interrupt progress is skipped. The DDX's in-kernel libdrm (`radeon_drm.c`
  `drmIoctl`) does not repeat: the server never spins.
- Amendment (fx-hostfail, 2026-12-07): the gate also admits
  `DROP_MASTER`. Since fx-gpumerge round 6 (0eb305d3b) ATI's private
  `radeon_drm.c` is gone and the server uses the shared libdrm-2.4.110 core
  (`xddx/drm.c` `drmIoctl`). That core repeats EINTR/EAGAIN as upstream
  libdrm does, within a 4096-try and `XDDX_ENGINE_BUDGET_US` budget, and then
  records `xddx_drm_retry_timeout`. A frozen `-EAGAIN` for the release's
  CloseScreen `drmDropMaster` (`radeon_kms.c` 898) therefore faulted the
  server, refused the release and left the module bound. Linux 6.1.100
  `drm_dropmaster_ioctl` (`drm_auth.c` 298-331) touches no hardware: it
  checks permission, current master, `dev->master` and the lessor, then
  calls `drm_drop_master`. That function runs `driver->master_drop`, which
  radeon does not define, and then `drm_master_put`. So the frozen module
  passes the request to upstream and upstream's answers apply. A file that
  was master and dropped it at LeaveVT gets `-EINVAL` (CloseScreen's normal
  case). The current master drops (0). A file that was never master gets
  `-EACCES`, because this port grants no `CAP_SYS_ADMIN` (`capable()` is
  false). No lessee can exist here: `file_clone_open` refuses
  (`ciuki_linuxdrm.h`), so `CREATE_LEASE` never yields one, and while frozen
  `CREATE_LEASE` waits like every other request. Every other DRM request,
  `SET_MASTER` included, still answers `-EAGAIN`. Host test:
  `radeon_kms_cp_test.c` `rk_provider_keep_away`.
- `radeon_kms_provider_suspend`: freeze, no aperture mapping of the module
  live (counted around the platform's `io_map`/`io_unmap`), the PCI
  command word saved, bus mastering off and read back (Linux's suspend
  path: `pci_save_state`, `pci_disable_device`; the device stays in D0).
  `_resume`: the command word back and read back (`pci_restore_state`),
  then the thaw. `_rehost`: the caller's new claim of the same window.
  Resume and unload of a FROZEN module refuse (-16) while the window is
  not held. Unload from FROZEN: `radeon_driver_unload_kms` on the stopped
  device.

**Backend (`radeon2d/kms_owner.c`).** The provider record gains `away`
and `epoch`. Away: nothing is closed; QUERY/OPEN layouts, authentication,
back acquisition and PRESENT answer -EAGAIN; a back release is owed until
the return. Back from away with the same epoch: the back kept (DRI2
buffers survive a VT switch), an owed release done; a new epoch: the back
(and the window back, 21.36) died with its screen; a client that names it
gets -ENODEV.

**Shared server (`xddx`), listed native changes.**
- `xddx_leave` no longer cancels DRI2 presenter tokens (1.7.7 dri2.c has
  no VT hook); close and mode changes still do.
- `exaDriverFini` on a screen closed while its VT is away releases the
  pixmap storage through the driver's DestroyPixmap without a sync and
  frees the offscreen area records without their save callbacks (only
  when no work is pending: `needsSync` clear, as xddx_leave's quiesce
  leaves it; pending work still keeps everything), as
  upstream 1.7.7 does (`exaDestroyPixmap_driver`, `ExaOffscreenFini`).
  Before, the fini returned early and the DDX's CloseScreen freed its
  ExaDriverRec while storage records still named it (ASan
  heap-use-after-free found by the first run of this hand-back).

**The shared 3D lease core (not this lane).** CiukiOS ends a 3D client's
lease at every display generation change: the attached frame gets a new
generation at each `fbdev_native_attach`, `render3d_native_init` attaches
services per frame generation, and `drm.c` dispatch refuses a request
whose generation is not the service's (`drm_admits`, `lease_live`). So a
Win32 GL client's requests after the return are refused (EACCES) by
`drm.c` before they reach the backend, which kept its file. The module,
the server and the backend now keep everything a resumed client needs;
the interface asked of the render3d/drm core is in the c22 report
(decisions).

**Test model.** The synthetic COMBIOS ROM of `radeon_kms_cp_test.c` gains
the memory configuration table at header +0x48 (every COMBIOS POST has
one; `combios_write_ram_size` writes CONFIG_MEMSIZE from it at the
re-post). Without it the thaw's re-post wrote 0 and the next load sized
VRAM as 8 MiB.

### 21.36 Continuation c22: windowed GL on the KMS provider, DRI2 drawables of windows (lead decision 3 of 2026-11-29)

Lead decision 3: implement the X server's DRI2 per-drawable buffers for
windows so windowed clients get their own back buffer as on X.Org; the
kernel window present interface is fx-gpuhist round 24's.

**Upstream.** X.Org 1.7.7 `dri2.c`: `DRI2CreateDrawable(pDraw)`,
`DRI2GetBuffersWithFormat` (the driver's `CreateBuffer` per attachment,
sized to the drawable), `DRI2CopyRegion(pDraw, region, dest, src)` (the
driver's `CopyRegion`). xf86-video-ati 6.14.6 `radeon_dri2.c`
`radeon_dri2_create_buffer` (BackLeft: a new pixmap of the drawable's
size with its BO, flinked; FrontLeft of a window: `GetWindowPixmap`),
`radeon_dri2_copy_region` (439-506: a scratch GC of the destination's
depth, the region as clip, `ValidateGC` on the destination, the previous
front waited for on a whole-drawable swap, `CopyArea` of the back). For a
window the destination is the window: its composite clip is the clip
list, and its drawing lands in its pixmap (the screen pixmap without
Composite) at the window's origin.

**fx-gpuhist round 24 interface (wt/gpuhist, uncommitted when read on
2026-11-29, read-only).** `drm.c` sets `window_open` on a window
drawable's service; the adapter records the client's
`CIUKI_DRM_IOCTL_PRESENT` object as the window's picture; PRESENT_WINDOW
calls the owner's `present_window_bo(ctx, file, record, lease, fb,
rect[][6], count)` with rect = {source x, source y, destination x, y,
width, height}, clipped to the screen; count 0 is the idle proof.

**Native implementation.**
- `xddx/dri2.c` window records: no WindowRec exists here, so a window is
  its shape (a DrawableRec of type DRAWABLE_WINDOW with the window's size
  and the screen's depth/bpp) and a token. `xddx_dri2_window_acquire`
  creates its back with the driver's `CreateBuffer(BackLeft)` of that
  size; no FrontLeft is created (it is the screen pixmap).
  `xddx_dri2_window_back` returns it while the server owns its VT;
  `_release` is `DestroyBuffer`. Close and mode changes release every
  window (invalidate); a VT switch keeps them.
- ATI glue `radeon_present.c` `radeon_ddx_window_acquire/copy/release`:
  the back must be a VRAM EXA pixmap of the screen's bpp;
  `radeon_ddx_window_copy` is `radeon_dri2_copy_region`'s window case with
  the screen pixmap as destination: the boxes (1..32, each inside the
  window and the screen) unioned as the region, a scratch GC with it as
  clip, `ValidateGC` on the screen pixmap, a whole-window swap waits for
  the front, `CopyArea(back, screen, 0, 0, w, h, x, y)` with the
  SwapbuffersWait vsync setting, then the CS flushed. Activation glue
  `ciuki_radeon_kms_window_*`; worker provider ops `window_acquire`,
  `window_submit`, `window_release`.
- Backend: `radeon_kms_backend_window_layout` (the window client's OPEN
  gets its own back of the window's size by name; QUERY acquires nothing)
  and `radeon_kms_backend_present_window` (the recorded object must be
  that back, whole, in its pitch; the rectangles must share one window
  origin; the server copies through their destination boxes). One window
  back per service (the drm.c service has one client at a time), released
  at the client's close; away/epoch rules of 21.35.
- **Merge with fx-gpuhist round 24 (the lead):** in `kms_owner.c`
  `layout()`, `if (g.prov && s->window_open) return
  radeon_kms_backend_window_layout(s, a, info);` before
  `provider_layout`; in gpuhist's `present_window_bo`, `if (g.prov) return
  radeon_kms_backend_present_window(ctx, file, record, lease, screen,
  rect, count);` first. No other interface is added.

**Host proof** (display tier, 7 boards, both cycles, ILP32 ASan/UBSan and
LP64): a 200x120 window at (100,50) on the attached 640x480 server; QUERY
acquires nothing, a window larger than the screen is refused, the OPEN
gets a back (pitch at least 800) and the same one again; a primary client
authenticated through the server opens it, writes a frame; refusals (two
window origins, another pitch, a lease without the back, another screen);
count 0 copies nothing; PRESENT_WINDOW through two boxes (the top 60 rows
whole, the left 120 columns of the bottom 60) puts the frame on those
boxes at the CRTC scanout while the covered part and the outside keep
their pixels; a whole-window swap (one box) updates the window; the close
releases the back.

### 21.37 Continuation c23: the lease epoch of the shared 3D lease core (lead decision 1 of 2026-11-29 04:02)

Lead decision 1: "implement the optional lease_epoch hook in the shared
display-lease core and drm.c yourself (this lane owns the change; list it as
a core change in the design document), so kept clients resume end to end".
This closes the dependency recorded at the end of 21.35.

**Linux and X.Org.** A DRM file stays open across a VT switch: X.Org 1.7.7
`xf86VTSwitch` calls the driver's LeaveVT/EnterVT, xf86-video-ati 6.14.6
`RADEONLeaveVT_KMS`/`RADEONEnterVT_KMS` drop and set DRM master, DRI2
drawables survive (dri2.c has no VT hook), and a client's ioctls either
wait in the kernel or are repeated by libdrm 2.4.110 `drmIoctl`
(xf86drm.c 624-632) while the driver answers EAGAIN. The client never
reopens its file.

**Listed core change (shared 3D lease core, not this family's code).**
- `render3d.h`: `struct render3d_backend` gains the optional
  `uint32_t (*lease_epoch)(void *device)`: nonzero while a client opened now
  would keep its file across a display generation change; the same value
  across a kept hand-back; another value (or 0) once that state is gone.
  NULL or 0 keeps the old behaviour (every generation change ends every
  client).
- `drm.c`: a client records the generation of its OPEN (`origin`: every
  request it sends names it) and the backend's epoch at that OPEN.
  `drm_carry(service, generation)` (under the lifetime exclusion; -EBUSY
  while another holder has it): for a kept application client (not the
  desktop's animation client) whose backend still answers its epoch, with
  no live render3d context and no job, MOVED (the service and the client
  move to the new generation when the backend qualifies it) or PARKED (the
  device is away: everything stays at the old generation); NONE otherwise.
  `drm_kept_generation` maps a request that names the kept client (pid,
  token, context handle) by its origin or current generation to the
  client's current generation; `drm_client_kept` answers whether the client
  is kept.
- `core/render3d_transport.c`: `service_open` carries the service instead
  of closing it (SERVICE_PARKED while the device is away: then only the
  kept client is served); the direct CONTROL/CONTROL_REF, WAIT_VBLANK and
  AGES paths call `service_current` (the same carry) instead of refusing
  a generation change; the entry check admits the kept client whose window
  region still exists; `kept_route`/`kept_dispatch`: a kept client's
  request without a live lease (device away, or the desktop has not yet
  published the window at the new generation) goes to its device without
  the lease's screen authority: device requests reach the driver (which
  answers for itself: EAGAIN while frozen), an OPEN waits (-EAGAIN), a
  window swap reports a mode change (-ENODEV, which opengl32's window path
  already handles by waiting for USER's new generation), a lease
  presentation stays refused; the reap's liveness (`reap_live`) keeps such
  a client while its window region exists and its epoch holds.
- `core/display_drawable.c`: `display_drawable_kept(pid, handle)`: the
  caller's window region exists, whatever its generation (no side effect).
- Unchanged: every other client, the desktop's animation client, present
  leases (a DOS session revokes them first), the K2 unbind (a kept client
  is foreign: the module stays loaded, as rmmod refuses an open file).

**This family (`radeon2d/kms_owner.c`).** `lease_epoch` answers a
`lifetime` number while the KMS provider record is held and the backend is
not lost: a new number for each new provider record and for each new server
screen at a return (c22 epoch change); 0 without the provider (radeon2d's
guest module ends its clients at every change, as before).
`radeon_kms_backend_stop` from radeon2d's guest stop while the provider is
away leaves the provider's service and its client alone (counted as
`kept_stops`); the provider's release or withdrawal closes them.

**Host proof.** `tests/host/render3d_lease_epoch_test.c` (lane
c23-lease-epoch of `scripts/test/host_kmod_tests.sh`): a Win32 GL client
(opengl32's gate back-off in libdrm's restart loop) through the real
transport, drm.c and render3d.c: kept across a DOS session (EAGAIN from its
device, the back-off, completion after the return on the same file, no
reopen), before and after the desktop republishes its window, two more
sessions, a foreign token or context refused, its CLOSE; controls without
the hook, with a new epoch, with the window destroyed while away, with a
quarantined service or a live render3d context. `radeon_kms_cp_test.c`'s
kept-client fixture (7 boards, both tiers) checks the provider's epoch
while away and after the return (same screen: same epoch; new screen:
another one) and the guest stop that keeps the service.

### 21.38 Continuation c23: a full-screen game at another mode through the running X server (lead decision 2)

Lead decision 2: "the X-faithful route, setting the game's mode through the
running X server (RandR), with no hand-back; the kept-module release stays
only as the fallback when the server cannot set the mode."

**Upstream.** X.Org 1.7.7 offers two RandR requests for this:
- RandR 1.2 `RRSetCrtcConfig` (randr/rrcrtc.c `RRCrtcSet` ->
  hw/xfree86/modes/xf86RandR12.c 1140-1248 `xf86RandR12CrtcSet`): the mode
  is set on a CRTC with `xf86CrtcSetModeTransform` (the driver's
  `set_mode_major`: xf86-video-ati 6.14.6 drmmode_display.c 315
  `drmmode_set_mode_major`, `drmModeSetCrtc` on the same framebuffer), the
  screen keeps its size; the desired mode is saved for EnterVT.
- RandR 1.0 `RRSetScreenConfig` (randr/rrscreen.c 914-947): when the size
  changes, every CRTC off, `RRScreenSizeSet` (xf86RandR12.c 680-745
  `xf86RandR12ScreenSetSize`: the driver's resize, ATI's
  `drmmode_xf86crtc_resize`, drmmode_display.c 1248-1431, a new front
  buffer object of the new size), then `RRCrtcSet` with the mode.

**Contract (this round: the CRTC route).** A present lease whose mode the
running server can show on its screen as it is (same depth and pixel
format, no larger than the screen, a mode of that size in the connector's
probed list) is set with `RRSetCrtcConfig`'s server path: the screen, its
front buffer object and its pitch stay; the CRTC scans the top-left
width x height of that front. The lease's frame is that window of the front
(the front's pitch, the mode's size). The return to the desktop's mode is
the same request with the desktop's mode. Everything else (another depth,
8 bpp, a mode larger than the screen, a size no output offers, a refresh
request) keeps c22's path: hand-back, kept-module release, firmware mode.
`RRSetScreenConfig`'s resize (a new front object, so a new frame
generation and mapping) is not implemented this round and is listed.

- `display_driver.h` `struct display_kms_scanout` gains two optional
  operations: `mode_valid(ctx, target)` (read-only: 0 when the provider can
  set the target's width/height/bpp on its running server, -EOPNOTSUPP
  otherwise) and `mode(ctx, target)` (inside an admitted change whose
  begin detached the scanout: 0 when the target is shown and the front
  attached again at the new size (fbdev_native_attach, change ended);
  -EOPNOTSUPP with nothing changed; another error after the provider put
  the previous mode back and re-attached, or left the change admitted with
  no frame (the display latches the provider off, as for a failed
  hand-back)).
- `core/display.c`: a delegated (present lease) mode change while the
  provider is attached and accepts `mode_valid` takes path `kms-randr`: no
  BIOS preparation, `fbdev_change_begin`, `mode`, no hand-back, no
  firmware mode set; the lease's return to the desktop's mode takes the
  same path. A refusal of `mode` keeps the lease request failed (the game
  sees the mode set fail), never a half-done firmware path.
- Worker (`radeon2d/kms_worker.c`): `mode_valid` (attached, the target's
  bpp the frame's, no larger than the server's screen, a probed mode of
  that size: `ciuki_radeon_kms_crtc_valid`); `mode`: the provider record
  away (3D requests wait), the publication withdrawn, the ops ended, the
  CRTC set through the server (`ciuki_radeon_kms_crtc_set`: the compat
  output's CRTC, the probed mode of that size, native `xf86CrtcSetMode`,
  which already follows `xf86CrtcSetModeTransform` and saves the desired
  mode), then the same pinned front published again as a frame of the
  mode's size with the front's pitch (`radeon_kms_native_front` gains the
  visible width/height that kms_front.c reports), the ops and the attach;
  the provider record back with the frame's size and a new epoch (native
  `xf86CrtcSetMode` invalidates the screen's DRI2 buffers at every mode
  set, `xddx_dri2_invalidate`, so the clients of the old epoch end as
  after a new screen, 21.35). A failure sets the previous mode back and
  re-attaches.
- Two checks that assumed frame = screen follow the CRTC window: the
  owner's accel_ops (`kms_ddx.c` `radeon2d_kms_ops_start`) accept a frame
  no larger than the screen at the screen's pitch (their operations stay
  inside the frame), and the worker's DRI2 back acquisition (`p_acquire`)
  accepts the screen's back when it covers the frame.
- The 3D client of the game opens after its lease: its whole-mode OPEN
  gets the server's DRI2 back of the screen (larger than the mode; the
  client draws its mode-sized frame at the back's pitch) and PRESENT is
  the server's GPU copy, whose visible part is the CRTC's window.

**Listed differences.** Without the X protocol, CiukiOS's clients get no
DRI2 invalidation: a mode set on the server ends the old epoch's clients
(their files are closed by the core, 21.37) instead of invalidating their
buffers. The resize route (`RRSetScreenConfig`) is the fallback's job this
round.

### 21.39 Continuation c23: the back-off while the device keeps a client waiting (lead decision 3)

Lead decision 3: "a short back-off on the CiukiOS side (not in libdrm)".
`sdk/win32/opengl32/drm_backoff.h`, used by `mesa.c` `exchange()` (the gate
every classic adapter and every Gallium module's libdrm personality
reaches): the first EAGAIN of a device request (CONTROL, CONTROL_REF,
WAIT_VBLANK, AGES, UPLOAD, READ) returns at once; each further one in a row
pauses 1, 2, 4, 8, 16, then 32 ms (kernel32 Sleep; the host model's
`gl_test_pause_ms`) before it is returned to libdrm's `drmIoctl`, which
repeats it (`sdk/gallium/libdrm.c` keeps upstream's restart, bounded at
65536: about 35 minutes of waiting). Any other answer ends the streak;
OPEN keeps its own bounded retry (`open_transient`); QUERY and CLOSE never
wait. Host proof: `mesa_wgl_test.c` (the real gate) and the end-to-end test
of 21.37.

### 21.40 Continuation c23: the c22 addendum, six USERPTR/AGP checks of `test_radeon_kms.py`

fx-gpuhist round 24 reported six CHECKs failing in its tree
(`radeon_kms_cp_test.c:3137, 3142, 3145, 3147` USERPTR and `:2888` twice,
the AGP attempt marker). **Cause:** wt/gpuhist was based on an integration
head (cf1d232a7) that lacked two integration fixes: fx-integfix7
(85893fd64: the AGP marker callback expects no forced fallback, driver rule
1 of fx-gpugates) and fx-integfix9 (8786df95a: `untagged_addr` as Linux's
width-preserving identity macro). The overlay's
`static inline unsigned long untagged_addr(unsigned long)` narrowed the
64-bit ioctl address on i686, so 0x140000000 became 0x40000000 before the
listed patch 0001 (`radeon_ttm_tt_set_userptr`: no page zero, nothing above
32 bits, no range crossing 4 GiB) could refuse it; the aliased handle kept
a pin and a notifier through the later negative checks (3142-3147). The
two AGP failures were the old expectation (a persisted fallback) against
fx-gpugates' diagnostic-only marker.

**This lane's own tree** passed because continuation 14 had changed the
test instead (an ILP32 branch accepting the alias as "Linux i386
behaviour", 21.21.1). That reading is withdrawn: Linux 6.1's
`untagged_addr` is the identity macro of include/linux/mm.h (x86 has no
tags in 6.1), and CiukiOS's listed patch 0001 exists precisely to refuse
such an address before the unsigned-long GUP/notifier arguments truncate
it. **Fix (no check loosened):** the overlay takes integfix9's macro and its
compile-only check (`tests/host/radeon_kms_userptr_compile_test.c`, run by
the kernel tier); the USERPTR check expects -EFAULT on both tiers again and
also that nothing stays pinned; the AGP marker callback takes integfix7's
stricter expectation (no error, no fallback). The merge of this lane and
the integration now agrees on these lines.

### 21.41 Continuation c24: the fx-gpuhist round 25 merge, the two window calls of 21.36 on `present_window_bo`, the window client end to end through `drm.c`

The lead's `git merge wt/gpuhist` (round 25, 5872aace1) stopped with 17
conflicted files. Every marker is resolved keeping both sides; where both
branches had implemented the same thing, one implementation remains (one
definition per symbol, as the kernel links them):

- **Two definitions of X's block/wakeup handler list.** This lane's native
  event loop (`xddx/events.c`, 21.4) and fx-gpuhist's historical DIX
  (`xddx/dix_legacy.c`) each defined `RegisterBlockAndWakeupHandlers` /
  `RemoveBlockAndWakeupHandlers` (X.Org 1.7.7 dix/dixutils.c has one list
  per server). `events.c`'s list stays; `dix_legacy.c`'s
  `xddx_legacy_block/wakeup` run that list through `xddx_events_run`
  (block handlers in registration order, wakeups reversed, a removal during
  the pass seen at once, a registration made during it run from the next
  pass, no recursion, the caller's allocation owner kept);
  `xddx_legacy_release` releases the owner's handlers through
  `xddx_events_release`. `OSTimePtr` takes upstream's type (1.7.7
  include/os.h: `typedef struct timeval **OSTimePtr`; fx-gpuhist had
  `struct timeval *`), so `XddxBlockProc` is `BlockHandlerProcPtr`.
- **Two definitions of `GlxSetVisualConfigs`.** This lane's no-DRI1-screen
  stub (`xddx/dri.c`, 21.21) is retired; fx-gpuhist's native GLX visual
  registry (`xddx/glx.c`) is the one definition (without a GLX screen owner
  it ignores the call, as the stub did).
- `ScreenRec`: both appended members kept (`SourceValidate`, then
  fx-gpuhist's legacy privates and window hooks).
- `linuxdrm/adapter.h`: `authenticate` (c21) and `present_window_bo`
  (fx-gpuhist round 24/25) both kept; `render3d.h`: `lease_epoch` (c23) and
  `drm_window_clip`/`drm_window_x1r5g5b5` kept; `radeon_kms/device.c`: the
  frozen check (c22) before fx-gpuhist's rectangle present; the server's
  busy guards of both lanes kept in order (`xddx_destroy/close/enter/leave`,
  `xddx_free_all/free_owner`).

**The two window calls (21.36), on fx-gpuhist's interface.** In
`kms_owner.c`:
- `layout()`: `if (g.prov && s->window_open) return
  radeon_kms_backend_window_layout(s, a, info);` before `provider_layout`;
- `present_window_bo()`: `if (g.prov) return
  radeon_kms_backend_present_window(ctx, file, frame, record, lease,
  screen, rect, count);` first.

Round 25 (lead decision 2 of fx-gpuhist) made the adapter hold the
record's object (`frame`) and forbade resolving `record->handle` again. So
`radeon_kms_backend_present_window` takes `frame` and reads its flink name
with the new `radeon_kms_object_name(file, frame, &name)` (device.c, under
`object_name_lock` as `radeon_kms_handle_name`; -EACCES for an object of
another device). A NULL frame or another object is refused before the
server is asked; the back's handle closed while the adapter holds the
object still presents (a Linux framebuffer's objects outlive their
handles).

**End to end through `drm.c`** (host tier, 7 boards, ILP32 ASan/UBSan and
LP64): `tests/host/radeon_kms_drm_e2e.c` swaps the glue's service table for
the real adapter's (`adapter.c` compiled with every global renamed `e2e_`,
since the glue defines the unprefixed registration names) and drives the
real `drm.c` as the transport does (CONTROL_REF with a copied
`ciuki_drm_ioctl_ref`, user memory a bounded arena at a 32-bit address,
PRESENT_WINDOW of screen boxes): QUERY plans nothing; a window larger than
the screen is refused; OPEN gets the window's own back and an
authenticated primary file; GEM_OPEN by name; PRESENT records the frame;
PRESENT_WINDOW through two boxes and the whole window puts the frame on
those boxes at the CRTC scanout (covered part and outside unchanged); a box
outside the window is refused by the adapter; GEM_CLOSE of the handle
leaves the held back copyable; CLOSE releases the back. **Kept client:**
opened while attached, the worker's hand-back keeps the module frozen; the
carry parks the client (the firmware's generation), its PRESENT_WINDOW
answers EAGAIN; after the resume the carry moves it to the new generation
and the same file and handle swap again through the server.

### 21.42 Continuation c24: the DRI2 invalidation of kept clients (lead decision 2 of 2026-11-29 10:52)

Lead decision 2: "No X protocol, so no DRI2 Invalidate event: give kept
clients the equivalent (an invalidate notification through the CiukiOS DRM
transport so they re-query their buffers, as DRI2InvalidateBuffers does)
instead of ending them."

**Upstream.** X.Org 1.8+ `hw/xfree86/dri2/dri2.c` `DRI2InvalidateDrawable`
sends `DRI2_InvalidateBuffers` to every client that asked buffers for the
drawable (the 1.7.7 pin has no such event: c23's reason to end clients);
Mesa's loader (`src/glx/dri2.c` event handling -> the driver's
`invalidate`, a drawable stamp) makes the next validation call
`DRI2GetBuffers[WithFormat]`, which returns the buffers of the drawable's
current size (new names); the client keeps its connection and its DRM
file. xf86-video-ati's screen resize and CRTC set invalidate the screen's
DRI2 buffers.

**Contract.**
- **ABI (`abi.h`):** `CIUKI_DRM_BUFFERS 14u`, the next request kind after
  main's highest (`CIUKI_DRM_AGES 13u`). On the open client (context,
  token, generation as any request), width/height the drawable's current
  size (inside the screen), format/levels as at OPEN; address/bytes one
  `ciuki_drm_info` (or the V1 record), filled with the new layout and
  copied back. EOPNOTSUPP for a family that never invalidates; EAGAIN
  while the device is away. The notification is the errno `ESTALE` (116,
  already in the CiukiOS set) on the request that named an invalidated
  buffer (PRESENT of the back, PRESENT_WINDOW): the frame is not shown.
- **Transport and framework:** `render3d_transport.h` accepts BUFFERS with
  OPEN's record sizes; the worker path copies its record back (an output
  kind, as OPEN). `drm.h` `struct drm_driver` gains the optional
  `buffers(private, args, info)` (last member: the positional tables of
  the classic families are unchanged); `drm.c` dispatches BUFFERS as a
  client request under `drm_use`, checks the size against the screen,
  keeps only the flags the OPEN was laid out for, and makes the result
  the client's info.
- **Adapter (`linuxdrm/adapter.c` `ld_buffers`):** the owner's `layout`
  asked again with the request kind and the client's window-ness as at its
  OPEN (`window_open` set around the call, as drm.c sets it around an
  OPEN); the new layout replaces the lease; the window's recorded frame
  (an invalidated buffer) is dropped; a layout naming a DRI2 back for a
  render-node file is refused (that file cannot open a name: the client
  reopens).
- **Owner (`kms_owner.c`):** the provider record gains `invalidations`.
  When the record comes back with the same epoch and another count, the
  server invalidated its DRI2 buffers: the backs the clients held become
  stale (`stale_name`, `stale_win_name`), the lifetime (21.37) stays, so
  the core carries the clients; a PRESENT naming the stale back, or a
  PRESENT_WINDOW of the stale window back, answers ESTALE
  (`stale_refusals`). The provider layouts acquire on BUFFERS as on OPEN.
  A flink name stays allocated while any handle holds its object (Linux
  `drm_gem_object_handle_free` drops it with the last handle), so a new
  back that has a stale or dead back's name means that object is gone: the
  mark is cleared (this also closes a latent c22 case for `dead_name`).
- **Worker (`kms_worker.c` `mode`):** `xf86CrtcSetMode` through the
  server counts an invalidation instead of a new epoch (same server, same
  screen). A server restart for another layout (21.35) still takes a new
  epoch and ends the clients.
- **Client:** `sdk/mesa/ciuki_mesa.h` `struct cm_display` gains the
  optional `buffers(opaque, width, height, &front, &back, &color_pitch)`
  (last, as `registry`); `sdk/mesa/device.c` implements it for
  buffer-object families with CIUKI_DRM_BUFFERS (the request names the new
  size; later requests carry it). `sdk/gallium/r300.c` `present`: an
  ESTALE PRESENT of the DRI2 back asks `buffers` at the drawable's size
  once, drops the stale import, imports the new back by name and presents
  the same frame into it; the slot keeps the re-queried layout while the
  display still names the one it replaced. The kernel's ESTALE travels
  unchanged through `drmIoctl`'s errno, so r300.c compares the CiukiOS
  value (116) itself (the PE C library has no ESTALE).

**Host proof.**
- Through `drm.c` and the adapter (7 boards, all tiers): a full-screen
  client of the present lease opened on the 1024x768 desktop's screen back
  presents; the game's 640x480 is set through the server (21.38); the
  record keeps its epoch with one more invalidation; the carry moves the
  client (c23 closed it here); its PRESENT of the old back answers ESTALE;
  BUFFERS at 640x480 gives a new back by name (BUFFERS beyond the screen
  refused by drm.c); its frame reaches the CRTC scanout.
- Live Mesa r300 (LP64 `--gallium-ddx`): a second mode set through the
  server invalidates the back the live client acquired before it; the
  production r300.c present meets ESTALE, asks `cm_display.buffers` once,
  imports the new back (two GEM_OPENs) and presents the frame: the
  triangle at the CRTC scanout.

### 21.43 Continuation c24: `host_kmod_tests.sh --group` (lead decision 4)

fx-kmod is merged and gone; this lane owns the selector. `--group PATTERN`
(repeatable, a bash glob on the group name) runs only the matching
groups, through runner.sh's unchanged `host_run_group`; `--list` prints
every group name and runs nothing; a pattern that matches no group fails
(exit 2); no option runs the whole suite as before.

### 21.44 Continuation c24: a game mode larger than the desktop's screen through RandR's screen resize (lead decision 1 of 2026-11-29 10:52)

Lead decision 1: "Screen-resize route for game modes larger than the
desktop: yes (new front buffer and frame generation, as the X server's
RandR screen resize)." This completes 21.38's CRTC route.

**Upstream.** X.Org 1.7.7 `randr/rrscreen.c` 914-947 `ProcRRSetScreenConfig`:
when the size changes, every CRTC is set off (`RRCrtcSet(crtc, NULL)` ->
`xf86RandR12CrtcSet` 1140-1248: `crtc->enabled = FALSE`,
`xf86DisableUnusedFunctions`), `RRScreenSizeSet` ->
`hw/xfree86/modes/xf86RandR12.c` 680-745 `xf86RandR12ScreenSetSize`
(`EnableDisableFBAccess(FALSE)`, the driver's `config->funcs->resize`, the
screen and its pixmap take the size, `EnableDisableFBAccess(TRUE)`), then
`RRCrtcSet` with the mode. xf86-video-ati 6.14.6
`drmmode_display.c` 1269-1449 `drmmode_xf86crtc_resize` (unchanged): the
pitch aligned (`drmmode_get_pitch_align`, 64 pixels on R300), a new front
buffer object in VRAM, `drmModeAddFB`, `radeon_set_pixmap_bo` and
`ModifyPixmapHeader` on the screen pixmap, `set_mode_major` for the enabled
CRTCs, the old framebuffer removed and the old object unreferenced. X.Org
1.7.7 `exa/exa_driver.c` 126-171 `exaModifyPixmapHeader_driver` accepts the
new header and pitch.

**Contract.**
- **ATI glue** (`radeon_kms_activation.c`, listed in ATI `PATCHES.md`):
  `ciuki_radeon_kms_screen_valid(server, w, h, bpp)` (read-only: the compat
  output's probed MODE_OK mode of that size, inside the CRTC configuration's
  size range `xf86CrtcSetSizeRange` gave, unrotated, the screen's bpp, a
  size the screen does not have) and `ciuki_radeon_kms_screen_set(server,
  w, h)` (the sequence above; the native server has no root window,
  panning or RandR event; a refused resize leaves the old screen and mode,
  -12; a mode refused after the resize puts the old size and mode back,
  -5).
- **Worker** (`kms_worker.c`): the route is the resize when the target does
  not fit the screen (`ciuki_radeon_kms_crtc_valid` refuses it), or when it
  is the size the screen had before the first resize and the screen is
  another size now (`home_width/height`: the size a client restores with
  the same request on its return). `mode_valid` asks
  `ciuki_radeon_kms_screen_valid` for that route. `mode`: the provider
  away, the publication withdrawn, the ops ended; `screen_set`; one DRI2
  invalidation (21.42: clients kept); `front_renew`: the scanout's new
  framebuffer retained (`radeon_kms_ddx_front_acquire`, the pin), then the
  old front released, the server's screen recorded (`layout.pitch_pixels`,
  `mode`) so a later EnterVT compares the right screen; then the frame of
  the new front published (a new frame generation in the same whole-VRAM
  aperture lease), the ops and the attach, the provider record back. A
  refusal after the resize undoes it (the old size, its front retained,
  the previous CRTC window when it was one). A front the worker cannot
  retain after a successful resize ends the change with no frame (the
  display latches the provider off, as a failed hand-back).
- **Native EXA** (`xddx/exa_pixmaps.c`): `modify_header` refused to change
  the dimensions or pitch of a pixmap with driver storage ("not behind the
  driver's back"); the screen pixmap is exempted, since its storage is the
  DDX's front and the DDX attaches the new one before setting the header
  (as `exaModifyPixmapHeader_driver` allows); its pitches follow the new
  header. Without this, ATI's `ModifyPixmapHeader` return (ignored by
  upstream) left EXA drawing with the old pitch into the new front.
- **Display core:** unchanged. `core/display.c` takes the `kms-randr` path
  whenever the provider's `mode_valid` accepts the target (21.38); the frame
  the provider attaches may now be larger, at another address and pitch.

**Host proof** (`radeon_kms_worker_test.c`, 7 boards, ILP32 ASan/UBSan and
LP64): the fixture's monitor offers 640x480, 800x600 and 1024x768, so a
640x480 desktop and an 800x600 game. A size with no probed mode
(1280x1024) is refused. A full-screen client is opened through `drm.c` on
the desktop's screen back; the game's mode is set through the server: no
hand-back, no firmware, no new module or server; the frame is 800x600 at
pitch 3328 (832 pixels) at a new front address; the fixture's pixel and an
EXA fill at the new screen's corner are at the CRTC scanout (whose
displayed width is 800); the record keeps its epoch with one invalidation;
the kept client gets ESTALE, BUFFERS at 800x600, and its frame reaches the
scanout. The return to 640x480 is a second resize: the screen and its
front are 640x480 again at pitch 2560, `home` cleared.

**Listed differences.** No RandR events or root window (no X protocol);
panning is not supported (the native server never pans). A desktop whose
width is not a multiple of 64 pixels gets an ATI front of the aligned width
at the hand-over (seen with an 800x600 firmware desktop: an 832x600 frame);
this predates c24 and is listed for the lead.

### 21.45 Continuation c25: a desktop's frame has its mode's width; ATI's 64-pixel alignment is the pitch only (lead decision of 2026-11-29 13:03)

Lead decision: "an 800x600 desktop must show an 800x600 frame; keep ATI's
64-pixel pitch alignment as the pitch only (as the upstream ATI driver
does), not as the visible width; host tests at 800, 1024, 1152 and 1400
widths." This replaces the listed difference at the end of 21.44.

**Cause.** The shared server (`xddx/server.c` `xddx_enter`) wrote the
layout's pitch into the screen's Display subsection as its `Virtual`
line, and `xddx/crtc.c` `xf86InitialConfiguration` copied it into
`virtualX`. Every UMS port sizes its screen that way on purpose. For ATI
KMS it made the screen 832 pixels wide for an 800x600 mode, so the front
(`drmModeAddFB(virtualX, ...)`), the published frame and the 3D provider
record were 832x600. Separately, the worker took the firmware's VBE pitch
as the server's pitch and refused any frame whose pitch was not a multiple
of 64 pixels, so a BIOS 800x600 or 1400x1050 desktop with
`LinBytesPerScanLine = width * cpp` never reached the KMS owner at all
(`kms_host.c` `pw.reason = "layout"`).

**Upstream.**
- X.Org 1.7.7 `hw/xfree86/modes/xf86Crtc.c` 2311-2460
  `xf86InitialConfiguration`: with no `Virtual` line
  (`scrn->display->virtualX == 0`) the virtual size is
  `xf86DefaultScreenLimits` (1028-1081): every enabled CRTC's desired mode,
  plus every probed mode of a CRTC-capable output when the driver cannot
  grow the screen (both orientations, as upstream compares them), clamped to
  the configuration's size range; the result becomes the Display's and the
  screen's `virtualX/Y`; a configuration below the minimum fails; a screen
  that cannot grow keeps that size as its maximum.
- xf86-video-ati 6.14.6 `drmmode_display.c` 1516: `drmmode_pre_init` calls
  `xf86InitialConfiguration(pScrn, TRUE)`; `radeon_kms.c` 803-805:
  `pScrn->displayWidth = RADEON_ALIGN(pScrn->virtualX,
  drmmode_get_pitch_align(pScrn, cpp, tiling))`; `drmmode_display.c`
  1181-1217: 64 pixels for a linear R300-R4xx surface (`256 / bpe` only when
  tiled; the 1.7.7 server keeps the scanout linear, 21.23). The front object
  is `displayWidth * cpp` bytes per row and `drmModeAddFB` gets `virtualX`
  as the framebuffer's width (`drmmode_display.c` 1789-1800,
  `radeon_kms.c` 1253-1368). The screen is the mode's width; the pitch is
  aligned.

**Contract.**
- **Shared server (core change, listed):** `struct xddx_hooks` gains the
  optional `virtual_from_mode` (last member; `xddx_virtual_from_mode()`,
  default false). When a port sets it, `xddx_enter` leaves the Display's
  `virtualX/Y` at 0, and `crtc.c` `xf86InitialConfiguration` follows
  upstream's no-`Virtual` branch above, with the requested mode as the
  enabled CRTC's desired mode. Every other port keeps `Virtual =
  pitch_pixels` (default unchanged, no other port's behaviour changes).
- **ATI glue** (`radeon_kms_activation.c/.h`, listed in ATI `PATCHES.md`):
  `kms_hooks.virtual_from_mode` returns true; `CIUKI_RADEON_KMS_PITCH(w)`
  is `RADEON_ALIGN(w, 64)`; `kms_mode_valid` requires the layout's
  `pitch_pixels` to be exactly that for the mode's width (the server's
  layout is the `displayWidth` PreInit_KMS computes).
- **Worker** (`kms_worker.c` `radeon_kms_worker_layout`): the firmware frame
  gives the mode, depth and bpp; the server's pitch is
  `CIUKI_RADEON_KMS_PITCH(width)`. The firmware pitch is only checked as a
  well-formed frame (a whole number of pixels, not below the width). The
  RandR paths (21.38, 21.44) are unchanged: `drmmode_xf86crtc_resize`
  already set `virtualX` to the requested width and aligned only the pitch.

**Host proof** (`radeon_kms_worker_test.c`, 7 boards, ILP32 ASan/UBSan and
LP64): `rk_ddc_monitor(1)` puts a second fixture monitor on the VGA DDC line
(the 21.23 CRT plus the standard timings 1152x864@75 and 1400x1050@60 and a
130 MHz pixel-clock limit). For desktops of 800x600, 1024x768, 1152x864 and
1400x1050 at 32 bpp and 800x600 at 16 bpp, each with the VBE pitch
`width * cpp`: the worker's layout pitch is the aligned width; the hand-over
attaches; the display's frame, the pinned front and the server's scanout
are the mode's width and height on the aligned pitch (800: 3328 bytes,
1400: 5632 bytes); the CRTC's displayed width (`CRTC_H_TOTAL_DISP`) is the
mode's; the fixture's last visible pixel and an EXA fill ending at the last
visible column are at the CRTC scanout, the pitch padding (800: column 800)
is not filled; the 3D provider record has the mode's size; the cycle ends
with the hand-back, release and restore. `radeon_kms_activation_test.c`:
`CIUKI_RADEON_KMS_PITCH` of 800/1024/1152/1400 is 832/1024/1152/1408, and a
layout of 896 or 800 pixels for an 800-pixel mode is refused before any
server exists. The earlier refusal of a 650-pixel firmware pitch is now a
640-pixel screen on ATI's 640-pixel pitch; a firmware pitch below the width
and a width above 4096 are refused. Deliberate controls
(`build/codex/c25/negative.py`): the Display `Virtual` kept at the pitch,
the worker passing the firmware pitch, `kms_mode_valid`'s old rule, and the
screen sized to the aligned width each fail the focused test.

### 21.46 Continuation c25: `struct drm_driver` tables use designated initializers (lead decision 3 of 2026-11-29 13:03)

Lead decision 3 accepted the trailing `buffers` member of 21.42 and asked
to convert the seven classic positional tables to designated initializers.
Done for `rage128`, `radeon2d`, `nv2d`, `sis`, `mach64`, `tdfx` and
`unichrome` `mesa_owner.c` (the field each value had by position, NULL and 0
entries dropped since a designated initializer zeroes them; Rage 128's note
that it has no `control_out` kept as a comment), and for the eleven
positional test tables (`mesa_wgl_test.c`, `mesa_unichrome_wgl_test.c` x2,
`mesa_sis_wgl_test.c` x2, `mesa_nouveau_wgl_test.c`, `mesa_mga_wgl_test.c`,
`drm_framework_test.c` x4). No `struct drm_driver` table in the tree is
positional any more (`mach64_window_present_test.c`'s `{0}` aside), so a
future member appended to `struct drm_driver` needs no edit of the families.
21.42's "the positional tables of the classic families are unchanged" is
superseded: c24 appended a `NULL`, c25 removes positional initialization.

## fx-gpumerge round 3: the lane on the installed line (2026-11-30)

The merge into the installed line (upd12x + fx-gpuhist round 28 + fx-tridentxp round 11) changes these
interfaces of this lane; the rationale and sources are in `xddx.md` ("fx-gpumerge round 3") and the merge
report (`build/codex/gpumerge-report.md`, round 3):
- The display's KMS scanout registration (21.30) is `display_kms_scanout_register` /
  `display_kms_scanout_unregister`: the installed line's i915 persistent KMS console provider already owned
  the name `display_kms_register`. The two exclude each other (and an adopted render console): one KMS
  display owner per boot.
- DRI2 (21.22, 21.36): the server has one DRI2 for the ATI and nouveau DDX ports. `DRI2INFOREC_VERSION` is
  4 (xorg-server 1.9.0 layout) because nouveau 1.0.1 needs the scheduling interface; ATI still compiles its
  scheduler out (`HAVE_LIST_H` absent), passes a version-4 record without one, and its storage, present and
  window paths are unchanged. A swap on a screen without a scheduler is 1.9.0's blit.
- The event loop (`xddx_dispatch`) also runs `FlushCallback` at the start of each pass (1.7.7
  `FlushAllOutput`), so `radeon_flush_callback` now flushes the indirect CS there; the ATI host fixtures
  (present CS golden included) pass unchanged.
- EXA storage: `exa_pixmaps.c` is the one storage; it now also refuses to destroy a driver BO's last
  reference while a fault is latched (the installed line's retention rule).
- `ciukigl-r300.dll` stays unstaged in the image (family 11 on the software fallback) until the lead admits it.

## fx-gpumerge round 4: the R300 GL module in the image; DRI2 retains on fault (2026-11-30)

Lead decisions 2 and 5 on the round-3 questions:
- **Decision 2.** `ciukigl-r300.dll` is staged as every other family's module: `scripts/win32/glmodules.py`
  `MODULES['CIUKIGL-R300.DLL'] = ('r300', 11, 'ciukigl-r300.dll')` (exactly the change of 21.24), `FALLBACK`
  becomes `{}`, the Setup CD component lists `/WINDOWS/SYSTEM/CIUKIGL-R300.DLL`, and the release inventory names
  the module under Mesa 21.3.9 and libdrm 2.4.110 (`libdrm_radeon`). The selection is the existing one: the
  radeon_kms linuxdrm module reports family 11 (`radeon_kms/device.c`, `RADEON_KMS_GALLIUM_FAMILY`), opengl32's
  first-device QUERY names it and `gl_module_dll(11)` loads `ciukigl-r300.dll` (`gallium_module_select_test.c`).
  `tests/host/test_glmodules_image.py` checks the staging, the absence of fallbacks and that the kernel's family
  number selects the staged DLL (`test_kernel_families_select_the_staged_modules`). Host evidence only: the module
  has run only under the PE audit of `test_gallium_profiles.py` (Wine, softpipe frame) and the host models.
- **Decision 5.** `DRI2CloseScreen` returns without releasing anything while the owner's fault is latched, as
  EXA keeps a faulted driver's BOs (`exa_pixmaps.c destroy_pixmap`, `exa.c exaDriverFini`); the server's own screen
  teardown (`objects.c xddx_objects_screen_fini`) closes it after the owner's recovery and never destroys the
  generation's pixmaps while DRI2 records still name them. `xddx_dri2_storage_test.c` checks both halves.

## fx-radeonops: ownership reconciliation and retained teardown

The original D4 is superseded by section 20 and continuations 18–25: the
R300/R4xx provider owns display and memory and ATI 6.14.6 runs drmmode on
it. Linux v6.1.100 `radeon_drv.c:594-619` has a MODESET/GEM/RENDER driver;
`radeon_kms.c:151-163` initializes device and display. ATI's
`radeon_probe.c:113-139,173-195` selects KMS by the device's modesetting
query, including R100/R200 when KMS is available. The retained v4.4 DRI1
port is not a KMS provider. The R100/R200 migration proposal and the
document-by-document admission inventory are in
`build/codex/radeonops-report.md`; the lead decides that migration.

The retained Linux v4.4 `radeon_drv.c:637-674` also defaults to KMS:
modeset -1 becomes 1 and selects kms_driver with DRIVER_MODESET. Its
disabled-modesetting branch selects driver_old only with
CONFIG_DRM_RADEON_UMS. The CiukiOS DRI1 import explicitly excludes that
release's KMS implementation; this is a port selection, not an upstream
R100/R200 hardware rule. Its original source hash
`74b244a00cc4e9a9533430637b8d7031dd966ff82fca020248e81fb2bb3f0bbe`
matches the retained SHA256SUMS. The
[v4.4 source endpoint](https://raw.githubusercontent.com/torvalds/linux/v4.4/drivers/gpu/drm/radeon/radeon_drv.c)
was checked online but inaccessible; the exact retained source is the oracle.

Independent lifetime requirement: a worker cleanup refusal must retain the
first unreleased resource and every dependency, with its exact retry stage.
Do not withdraw a BO's lifetime underneath a refused publication close,
close the server underneath a live front lease, or erase a server pointer
after refused deactivation. Firmware restoration remains barred until all
steps and the DMA-stopped proof succeed. This is platform glue; upstream
DDX, DRM and Mesa algorithms and source pins are unchanged.

A failed `fbdev_native_publish` can retain a draining view with token zero
(21.20). Both initial handover and RandR publication must retire it before
the front BO or server. The worker enters the publication stage before
calling publish; a close refusal retains that stage. Under the worker's
held, serialized aperture transaction with IF=1, EINVAL for token zero denotes no
matching unpublished view; a nonzero token never treats EINVAL as success.
If the failed provider returns with IF=0, cleanup and RandR hide retain
the entire stage without attempting release: the registry's IF check also
returns EINVAL. A later IF=1 transaction retries it. The host failure fixture
covers this sixth cleanup boundary, IF-off refusal and RandR close retries.

Resize has the same dependency rule: if release of the old front and the
newly acquired replacement both refuse, keep the replacement's BO/file
identity in the worker. Cleanup retries that lease before the old front,
the server and the module. Never discard a refused replacement release's
identity in a stack temporary. Both leases remain under the same aperture
transaction; no new DRM or public interface is introduced.

Primary research, compared with those retained releases:
[Linux KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[DRM file/master lifetimes](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[BO reservations](https://docs.kernel.org/6.1/driver-api/dma-buf.html) and
[X.Org VT/close lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The read-only Resource Kit `wrkc24_3.htm:202-212` supplies the generic
fallback requirement, not an X.Org or Linux interface definition.

Frozen provider cleanup also needs the real `DRM_IOCTL_DROP_MASTER`.
ATI's `RADEONCloseScreen_KMS` calls it even after LeaveVT dropped master.
The shared libdrm core retries EAGAIN, so refusing this operation as frozen
would time out and retain every later server resource. Linux 6.1.100
`drm_auth.c:298-330` checks the actual file/master and returns EINVAL when
it is already dropped. The copied Radeon `kms_driver` has no master_drop
callback: this release changes DRM state only. Admit DROP_MASTER while
frozen alongside GEM_CLOSE, preserving the upstream checks and errors.
SET_MASTER, modesets and GPU work remain gated until thaw. This is a
platform freeze-gate correction, not a successful synthetic release.

Host evidence for this change: ATI DDX 32 tests (one i386 execution skip),
unified xddx 11, shared render3d 40, display modes 13, hwreport 4 and kmod
73 groups passed. The full Radeon KMS suite with the supplemental live
LP64 Gallium/DDX tier passed on seven synthetic boards, including all
retained-release, IF-off, RandR/resize and same-generation reset fixtures.
ABI target/native checks and API/schema generators passed. LSan was
explicitly omitted and the official i386/H1 adapters remain lead reruns.
The shared presenter has one unchanged SiS window-present failure, outside
this lane. Complete-family admission remains open; the exact commands,
source inventory, ownership proposal and missing implementations are in
`build/codex/radeonops-report.md`.

## fx-radeonops Round 2 ownership amendment (2026-12-03)

The lead's Round 2 decision extends the existing KMS provider to R100/R200.
It supersedes the older R100/R200 DRI1-only policy in this record and in
radeon-ddx-port.md. Linux 6.1.100 `radeon_asic_init` selects `r100_asic`
for R100/RV100/RV200/RS100/RS200 and `r200_asic` for R200/RV250/RV280/RS300;
`r100_cp_init_microcode` selects R100_cp.bin and R200_cp.bin respectively.
These complete ASIC, CP, CS checker and display units already belong to the
pinned module composition. ATI 6.14.6 `radeon_probe.c:113-139` selects KMS
by the provider's modesetting capability, without an R300 cutoff. The one
primary/master and ATI drmmode/EXA/DRI2 lifecycle must therefore serve the
older chips too; the v4.4 DRI1 renderer is fallback after failed takeover.

Mesa 7.11.2 `radeon_bocs_wrapper.h` selects real libdrm BO/CS through
HAVE_LIBDRM_RADEON; without that define its GEM constructors deliberately
return NULL. Enabling kernel identities alone does not port this userspace
branch. The GEM-based classic driver must use real DRI2 attachments and the
existing authenticated native transport, rather than reinterpret DRI1 heap
offsets as handles. Admission requires connected rendering and presentation
evidence as well as provider bring-up. No support tier rises on identity tests.

Primary sources: [Linux 6.1 KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[DRM primary/master](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[pinned Linux module](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon?h=v6.1.100),
[ATI 6.14.6](https://www.x.org/releases/individual/driver/xf86-video-ati-6.14.6.tar.bz2),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2).
Exact branch behavior is checked against the retained, hash-pinned sources.

The platform filter now admits the 30 discrete pre-R300 primary IDs from
the same v6.1.100 PCI table (123 total). The host module fixture adds
R100 5144, RV100 5159, RV200 5157, R200 514c, RV250 4966 and RV280 5960.
Its MC idle register model supplies RADEON_MC_IDLE as well as R300_MC_IDLE;
writeback assertions follow radeon_wb_init's pre-R300 refusal and CRTC
counts follow RADEON_SINGLE_CRTC. It drives actual ATI KMS/EXA CPU uploads,
solid/copy, cursor, DPMS and VT operations through the original module.
The older boards have separate display-only freeze/thaw/firmware cycles;
R300-specific Composite/rotation/Gallium fixtures remain the seven-board
R300/R4xx tier and are not classic-renderer evidence. The two unchanged
R100/R200 microcode files are also installed at the vendor-qualified KMS
names; their flat DRI1 fallback names remain available.

The production kms_host selector still selects R300/R4xx, and the classic
process adapter still constructs a DRI1 screen. Whole-family migration is
therefore incomplete. The real classic GEM/CS source composition and its
process transport are described in mesa-drm-port.md's Round 2 section and
the upstream PATCHES/UPSTREAM records; neither supplies a production
DRI2 drawable/context loader or connected classic WGL presentation yet.

### fx-radeonops Round 2 continuation: pre-R300 production selection

Supersedes the preceding missing-production-selector statement: the
production worker permits the already admitted 30 discrete pre-R300 IDs,
and provider layouts select private classic KMS renderer 23. Renderer 7
remains the native DRI1 failed-takeover fallback; renderer 11 remains the
R300/R4xx Gallium module. The single KMS owner/master is unchanged.

The new classic DRI2 loader and WGL routing use the pinned Mesa 7.11.2 and
libdrm 2.4.110 sources. The six older host-board fixtures now connect real
classic contexts, GEM attachment tiling, CS validation/CP and ATI PRESENT,
in addition to their existing EXA pixels and display freeze/thaw cycles.
Their CP model has no R100/R200 raster oracle, and their live classic
context is destroyed before firmware handback. Classic pixel validation,
connected WGL pixels, a kept classic context across reset/handback and
hardware-free capability contexts remain admission work. The seven
R300/R4xx rendering fixtures retain their existing pixel evidence.
The detailed patches, limits and commands are in `mesa-drm-port.md`, the
three upstream records and `build/codex/radeonops-report.md`.

### fx-radeonops continuation: capability queries and classic connected pixels

The new classic query adapter uses the original Mesa 7.11.2 constructors
without BO storage or a kernel client. Device operations remain refused;
only the copied PCI identity is supplied locally. This supersedes the
preceding missing-capability-context statement.

The six classic connected fixtures now keep a context across separate GPU
reset and firmware freeze/thaw transitions, then drive production WGL
fullscreen and clipped-window presentation through the actual Linux DRM
and ATI DDX. Colour samples and unchanged regions are checked using a
host-only R100/R200 pipeline. It uses canonical linear storage for tiled
surfaces and therefore does not qualify the physical tiling layout or
silicon precision. R300/R4xx retain their separate, unchanged model and
pixel evidence. Classic retained-context resize and IGP admission remain
open, as do the other numbered obligations. No support tier or ID is added.
Details, source references and test boundaries: `mesa-drm-port.md`'s
classic capability continuation and `build/codex/radeonops-report.md`.

### fx-radeonops continuation: classic tiled storage and drawable resize

Recorded 2026-12-03. The host classic pipeline now uses complete unchanged
Mesa 7.11.2 span address definitions for raw tiled colour/texture storage,
with independent golden address/bank-flip and tiled-copy fixtures. The six
classic-board connected tests render through the real Linux checker/CP
and ATI DDX with this layout, including existing reset and firmware cycles.
Floating interpolation and limited primitive/state coverage still prevent
a complete silicon-precision claim. R300's existing model is unchanged.

The private classic DRI2 loader separates drawable dimensions from screen
state and stages replacement attachments before updating the stamp through
the original Mesa invalidation/resize code. Allocation/query refusal keeps
the old drawable; incomplete import retains storage and blocks rendering
until retry. The context survives native and WGL growth/shrink. One connected
classic window context traverses 320x240, 130x70, 402x302, 320x240 with actual
ATI scanout samples on each frame. See `mesa-drm-port.md`'s new continuation
and the Mesa PATCHES/UPSTREAM record for exact sources and boundaries.
No device ID, hardware evidence or admission tier is added. IGPs and the
later original admission rows remain open; the report lists them in order.

### fx-radeonops continuation: legacy KMS PLL wait supervision

Recorded 2026-12-03. Original admission row 31 is implemented by listed
patch `0004-pll-update-deadline.patch` on the generated complete Linux
6.1.100 `radeon_legacy_crtc.c` unit. Its two atomic-update write polls
retain their register sequence and now use a 500 ms deadline, a 10 us
poll delay and a finite 100000-iteration ceiling when time stops. A timeout
uses the existing shared DRM hung-wait unwind: device quarantine and
retained lifetimes, with no atomic-update write and no new panic path.
This does not supply multi-CRTC hardware rollback. The upstream finite
10000-read completion workaround remains unchanged.

Primary references rechecked online: [pinned source](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon/radeon_legacy_crtc.c?h=v6.1.100)
and [KMS error and lifetime rules](https://docs.kernel.org/6.1/gpu/drm-kms.html).
The source endpoint was inaccessible; exact lines 229-265 were checked
against the retained hash-pinned unit and `radeon_reg.h` bit definitions.
The generated-view patch and host wrapper are in the Linux PATCHES/UPSTREAM
records; all other source code and versions are unchanged. Both heads have
success, advancing-time timeout and stopped-time timeout fixtures in the
real module/DRM frame; raw nm and target compilation remain required.
Exact results and all still-open admission rows are in the report.

### fx-radeonops continuation: 16-bit spans and the omitted RV280 primary

Recorded 2026-12-03. The classic source audit found aliased addresses in
Mesa 7.11.2's 16-bit macro colour and R200 depth span functions. The listed
generated-view correction, independent byte-uniqueness checks and actual
RGB565/Z16/Z24/stencil readback are described in `mesa-drm-port.md` and the
Mesa PATCHES/UPSTREAM record. Full fixed-function raster state and precision
coverage remains separate from CPU span correctness.

The next device-coverage row includes RV280 primary ID 1002:5965. Pinned
Linux 6.1.100 `include/drm/drm_pciids.h:135` selects CHIP_RV280 and pinned
Mesa 7.11.2 `include/pci_ids/r200_pci_ids.h:16` selects RV280. Add it to the
native R200 nomination group and the connected AGP/COMBIOS fixture, using
the existing complete r200 ASIC, firmware, ATI drmmode/EXA/DRI2 and Mesa
GEM/CS paths. Native readback/refusal/quarantine and connected rendering,
reset, resize and firmware handback must pass before updating the generated
ledger's ID list; the family's partial tier stays unchanged.

Sources researched: [pinned Linux table](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/include/drm/drm_pciids.h?h=v6.1.100),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
[ATI 6.14.6](https://www.x.org/releases/individual/driver/xf86-video-ati-6.14.6.tar.bz2)
and [X.Org KMS driver matrix](https://www.x.org/RadeonFeature/). Exact
identity behavior comes from the retained hash-pinned tables; the online
archive/source endpoints were inaccessible. The feature matrix is only a
family cross-check. IGP stolen-memory ownership and the later admission
rows are still open; 5965 is a discrete board, not IGP qualification.

For the following nomination row, ATI 6.14.6 `radeon_probe.c` chooses KMS
from the provider's modesetting capability, independently of radeonfb
acceleration. CiukiOS must likewise allow a read-only native scanout
qualification refusal to nominate the complete KMS owner after releasing
its register claims. The nomination carries only PCI identity, display
generation, platform services and the existing firmware aperture extent;
it creates no native engine, mapping, client or successful 2D operation.
Only the activated provider may select rendering for this candidate.
Lost/quarantined or retained claims must still block takeover. Successful
native activation and its existing fallback path remain available.

The 38 frozen R300/R4xx IDs listed in the admission report already have
upstream ASIC, CS, firmware and display source coverage. Their nomination
and module metadata must match the pinned Linux table, and connected
fixtures must exercise each added identity with explicit AGP or PCIe
capabilities and a COMBIOS/ATOM source fixture. The PCI table selects the
family; the detected PCI capability selects the bus path, not a marketing
name or a missing PCI-table bus flag. Output-class qualification
remains row 7; these synthetic firmware tables are not OEM board evidence.

The expanded external-CRT fixture must declare its connector on Mobility
RV380. Pinned `radeon_combios.c:1534-1585` otherwise guesses an LVDS panel
first when the COMBIOS connector/LCD tables are absent, and the fixture
then lacks the requested larger mode. Supply an explicit COMBIOS VGA
connector entry with VGA DDC, following the original table parser at
2306 onward (header pointer +0x50, connector type 2, DDC type 3). This
changes only synthetic ROM input; it neither disables a production output
nor qualifies LVDS/panel/OEM behavior. The original generic fallback
connector fixtures on the existing boards remain available.

### fx-radeonops continuation: RGB565 and integer fragment evidence

The host classic pipeline now decodes RGB565 colour and copy textures,
Z16/Z24 comparison/write enable, S8 operations and masks, alpha compare,
blend factors/equations and R200 separate alpha, plus masked logic. Its
independent packet tests and real Mesa GEM/CS tests are specified in
`mesa-drm-port.md`'s integer-fragment continuation. Connected contexts cover
32/16-bit colour with both 16/24-bit depth on each of the seven existing
classic board fixtures, with final ATI PRESENT samples at the programmed
scanout. GPU-state counters must confirm consumption of the tested
fragment states; software-only drawing is not that evidence. Raster
rounding/interpolation, dithering and complete fixed-function coverage
remain separate open work. Support tiers remain partial. The separately
listed Mesa R100 stencil selection correction is in `mesa-drm-port.md`.

Repeated provider load after COMBIOS POST must preserve the fixture's
detected VRAM size. Pinned Linux 6.1.100 `radeon_combios.c:3262-3321`
uses different memory-config semantics before R200: the revision-zero
table is a RAM probe list, whereas R200 reads a scalar MiB size. Supply
the actual detected-memory table (misc-info pointer at header +0x5e,
revision 1; detected-table pointer at misc +7; detected revision 0,
MEM_CNTL at +1, MiB at +5) on the synthetic COMBIOS boards. Assert that
CONFIG_MEMSIZE remains the measured model size after reset, thaw and
reload. Do not weaken the production whole-VRAM ownership check to hide
an inconsistent firmware fixture. This is independent of IGP stolen-RAM
reservation, which remains missing.

Sources researched: [pinned Linux stable Radeon](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon?h=v6.1.100),
[Linux 6.1 KMS](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2)
and [OpenGL 1.3](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf).
The exact retained stable source governs the firmware table; online source
and archive access limitations are recorded in the implementation report.

The new fresh RGB565 handover/freeze/final-release sequence exposes
`WARN !bo->pin_count` on R100 5144 and RV100 5159 in a fresh normal
`test_radeon_kms.py --skip-h1 --gallium-ddx -tclassic` run. The default
full-suite run does not emit that record; parent-suite state/logging still
needs isolation. The same normal LP64 binary without either live Mesa
module emits the warning on 5144, 5159, 5157, 514c and 4966 during its
ordinary 32-bit display lifecycle; this is a display-lifetime class defect,
not evidence of a stencil arithmetic defect. Host backtraces locate
`radeon_crtc_disable` via `__drm_helper_disable_unused_functions` and
`drm_crtc_helper_set_config`. The full `radeon_suspend_kms` already unpins
the primary framebuffer (`radeon_device.c:1571-1599`), while final CRTC
disable unpins its retained framebuffer again (`radeon_legacy_crtc.c:1089-1104`).
Correct pin ownership for teardown of a frozen display graph remains an
implementation obligation, including partial close/retry, resume and all
CRTCs; passing pixel checks and eventual allocation release do not qualify
that path. Keep the warning visible. Do not add a pin-count guard to hide
an ownership error or restart hardware after firmware handback merely to
balance a reference. This is separate from the corrected Mesa R100 stencil
selection and from the still-open multi-head rollback contract.


### fx-radeonops continuation: frozen display pin ownership

Recorded 2026-12-03 after reading `date`. The frozen-final-close defect
above is a CRTC pin ownership defect. Linux 6.1.100 `radeon_device.c`
releases each primary/cursor pin at suspend but retains the graph for
resume; `radeon_legacy_crtc.c` and `radeon_cursor.c` normally release those
pins again at disable/replacement. CiukiOS may retire that retained graph
without resuming the device. Track the exact suspended BO separately for
each CRTC and role in private platform glue. Record only the successful
suspend unpin, consume that recorded release at final disable/replacement,
and clear it only after successful repin on thaw. Never infer ownership
from a shared BO's aggregate pin count. The complete original suspend,
resume, modeset, cursor and DRM framebuffer destruction algorithms stay
in place; a listed generated-view patch binds their pin transitions to
this glue. Legacy CRTCs serve all R100-R4xx chips, including ATOM encoder
boards; AVIVO/DCE families remain outside this lane.

Required evidence includes independent per-CRTC primary/cursor pin counts,
shared-BO clone accounting, partial retirement and repeated release,
reservation refusal, thaw/repin, and connected final close with and without
live GL modules. WARN records must stay visible and fail clean-display
checks, including runs where no log callback was initially bound.

Primary sources attempted online:
[Linux stable 6.1.100 Radeon](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon?h=v6.1.100),
[Linux KMS lifetime model](https://docs.kernel.org/6.1/gpu/drm-kms.html),
[ATI 6.14.6](https://www.x.org/releases/individual/driver/xf86-video-ati-6.14.6.tar.bz2).
The stable/source/archive endpoints refused access; KMS documentation was
readable. Exact retained hash-pinned source controls all call sites.
This changes no public ABI, hardware support tier or memory limit.


The pin audit also measures force-mode recovery: `radeon_gpu_reset` calls
`drm_helper_resume_force_mode` (`radeon_device.c:1851`) without first
releasing primary pins. Reprogramming the retained same-CRTC BO must reuse
that CRTC's pin; acquiring it anew adds a pin on every recovery/EnterVT.
The same ownership glue records the active scanout and resolves its real
GPU address under the original BO reservation. Replacement BOs and other
CRTCs still acquire their own original restricted pins. Connected fixtures
require CRTC + native-front pin count two before/after reset and after
thaw, zero graph pins after freeze, and unchanged reset/resume counters
through staged frozen retirement. The global DRM WARN counter also gates
each clean display lifecycle independently of the bounded log capacity
(`linuxdrm/port.c:169` drops later text records; it does not stop counting
WARNs). This explains why absence of a warning in the larger suite was
insufficient evidence in the preceding continuation.


Successful `radeon_display.c:597-598` page-flip graph replacement must also
transfer the active CRTC pin identity to the already pinned new BO; the
original deferred old-BO release stays unchanged. The private ownership
fixture checks two real BOs, a foreign old-BO pin and force-mode followed
by frozen final retirement. It does not replace full page-flip/event or
whole-screen rollback evidence. The fourth complete Linux source view is
listed in patch 0005 and PATCHES/UPSTREAM; patch 0002 still applies first.


The full matrix's global WARN audit exposed another pin owner: the PCIe
GART page-table BO. Thirty-three PCIe-board lifecycles produced 528
`ttm_bo_unpin` warnings after freeze followed by disable/fini. Exact Linux
6.1.100 `radeon_gart.c:153-183,196-212` pairs successful pin with kmap;
failed kmap unpins, and successful unpin clears gart.ptr. Listed generated
patch `0006-gart-map-lifetime.patch` uses that existing map ownership to
make repeated retirement idempotent, retaining it if reservation refuses.
It does not inspect pin_count or suppress the warning and preserves the
ASIC's original off writes. Frozen checks also require zero page-table
pins and no GART mapping. A host-only linker observer prints actual WARN
sites even when the shared text log budget is exhausted. The complete
52-board lifecycle must add zero WARNs before this class is qualified.
The original [pinned Radeon source](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon/radeon_gart.c?h=v6.1.100)
and [KMS lifetime model](https://docs.kernel.org/6.1/gpu/drm-kms.html) govern
the correction; source-browser access remained unavailable.
### fx-radeonops continuation: subpage native GEM views

Recorded after `date -Is` returned `2026-12-03T18:41:22+01:00`.
Connected original classic texture uploads request subpage BO mappings.
Linux GEM rounds storage to pages, while libdrm 2.4.110 retains the
requested object size (`radeon_bo_gem.c:145-176`). The native DDX transport
previously required that size to equal the page-rounded TTM view size;
its refusal exposed unchecked texture-upload mapping failure in Mesa.
The private native mapping adapter must accept a request whose page
rounding equals the retained BO extent. A missing page, an oversized
request or an unrelated handle/offset remains refused. Keep the requested
length for lease/address/unmap identity, and retain the whole real BO view
for release; no partial BO or new process mapping permission is added.
Primary references: [mmap](https://www.kernel.org/doc/man-pages/online/pages/man2/mmap.2.html),
[DRM memory management](https://docs.kernel.org/6.1/gpu/drm-mm.html),
and the retained complete Linux 6.1.100 GEM/TTM and libdrm 2.4.110 source.
Native small-BO fixtures must check final-byte access, oversize/truncation
refusal, close while mapped, exact-length unmap and clean destruction.

### fx-radeonops resume: optional upstream diagnostics

Recorded after `date -Is` returned `2026-12-14T10:35:10+01:00`.
Admission row 30 requires the complete pinned Linux 6.1.100
`radeon_benchmark.c` and `radeon_test.c`, already retained and hashed in this
import. Compile both whole units and forward private load parameters to
`radeon_benchmarking` and `radeon_testing`; their original calls in
`radeon_device_init:1474-1491` retain acceleration checks and option semantics.
The original 1024 benchmark iterations and complete size/mode sweeps stay.
R100-R4xx have one ready graphics ring, so the complete upstream syncing
test legitimately finds no pair; no extra ring or completion is fabricated.

Source review found two diagnostic cleanup defects: a fully successful
move sweep retains all pinned/reserved GTT objects, and a benchmark failure
before pinning still attempts unpin. List any corrections as generated-view
patches, retaining the original copy, allocation, fence and verification
algorithms. Test real copy/fence completion, option reset between loads,
allocation failure and clean pin/allocation release through the existing
module register model. No public SDK/ABI change or new panic path.

Research: [pinned move/sync diagnostics](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon/radeon_test.c?h=v6.1.100),
[pinned benchmarks](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/radeon/radeon_benchmark.c?h=v6.1.100)
and [Linux DRM memory lifetimes](https://docs.kernel.org/6.1/gpu/drm-mm.html).
The stable browser refused access; exact call/cleanup paths were read from
the retained hash-pinned files, without changing their release pin.

### fx-radeonops final round: power management (`radeon_pm.c`) and backlight

Recorded after `date -Is` returned `2026-12-19T15:56:36+01:00`. This section
supersedes the round-1 statements above that power management is not
admitted (sections 3.2 and the load description: "PM (`radeon_pm_init`) is
not admitted") and resolves admission rows 17 and 18 of the resume table.

**Power management (row 17).** The pinned Linux 6.1.100 `radeon_pm.c` is
compiled whole. R100-R4xx take `radeon_pm_init`'s default case, the profile
method (`radeon_pm_init_old`): engine clock (`radeon_legacy_set_engine_clock`
on COMBIOS boards, `radeon_atom_set_engine_clock`/`_memory_clock` on R420
ATOM boards), voltage GPIO, reduced-speed SCLK and PCIe lanes through the
ASIC's `r100_pm_misc`/`rv370_set_pcie_lanes`, with the upstream ring drain,
VRAM-object unmap (the layer's revoke/refault, design 12) and vblank
references around each change. The BIOS decides the states:
`radeon_combios_get_power_modes` gives a Mobility board with a PowerPlay
table a battery state beside the default; every other COMBIOS board has one
state, so `radeon_pm_compute_clocks` returns at once and nothing changes on
desktop cards. The default profile never changes a clock
(`r100_pm_init_profile`/`r420_pm_init_profile`). `radeon_pm_fini_old`
restores the default state before unload, so the native owner gets the
posted clocks back; a thaw re-posts the chip and `radeon_pm_resume_old`
applies the profile again.

Platform glue (no upstream byte changes, PATCHES.md):

- `power_profile` and `power_method`, which `radeon_pm_late_init` creates on
  the KMS provider when there is more than one state, reach the module's
  device-file registry (build.py UNIT_DEFINES for radeon_pm.c; port.c) with
  drivers/base/core.c and kernfs semantics. `radeon_kms_device_file(name,
  store, out, bytes)` (ciuki_radeon_kms.h) reads and writes them as sysfs
  does: a zeroed PAGE_SIZE page for show (`sysfs_emit`), one NUL-terminated
  write of at most PAGE_SIZE - 1 bytes for store (an empty write reaches no
  callback), under the DRM service reservation like an ioctl; -EAGAIN while
  frozen, -ENODEV when not loaded, quarantined or lost.
- `power_supply_is_system_supplied` (PM_PROFILE_AUTO) is the shared layer's
  `linuxdrm_power_supply_is_system_supplied`, from the optional appended
  platform member `power_supplied`; the kernel platform answers from
  `power_source_snapshot` (ACPI or APM; off-line 0, otherwise 1, and 1
  without a provider, as power_supply_core.c answers without any supply).
- hwmon: `radeon_hwmon_init` registers only RV6XX-and-later thermal types;
  both hwmon calls are bound to the excluded trap. The COMBIOS thermal-chip
  probe (`i2c_new_client_device` for lm63/adm1032/f75375) gets the layer's
  -ENODEV, which upstream ignores: no hwmon client driver exists, as on a
  Linux kernel built without those drivers.

One upstream defect is fixed by listed generated-view patch
`0008-pm-clock-info-release.patch`: each state's `clock_info` is a separate
allocation of the BIOS parsers and `radeon_pm_fini_old` frees only the state
array (v6.1.100 and mainline master alike), so every load/unload leaked it;
the host LeakSanitizer run caught it on the first COMBIOS load. The patch
releases the kept states' modes at fini, COMBIOS's unfilled second state and
its allocation-failure states, and the ATOM 1-3 parser's slot and array when
no mode is valid. PPLib parsers and `radeon_pm_fini_dpm` (R600 and later)
are outside the frozen families and unchanged.

Behaviour against Linux, checked in primary source
([radeon_acpi.c](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/gpu/drm/radeon/radeon_acpi.c),
[radeon_kms.c](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/gpu/drm/radeon/radeon_kms.c),
[power_supply_core.c](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/power/supply/power_supply_core.c),
[apm_power.c](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/power/supply/apm_power.c)):
`radeon_acpi_init` returns before registering its AC notifier when
`!ASIC_IS_AVIVO(rdev)`, so on R100-R4xx Linux re-evaluates `auto` only at a
DPMS or mode change; the port behaves the same and wires no AC event.
Linux on an APM-only machine has no power_supply class device and answers 1;
CiukiOS reads the APM line status (off-line is battery), as nv2d already
does from the same record. The firmware hand-back (`radeon_kms_freeze`) keeps
the profile's clocks, as upstream `radeon_suspend_kms` does; whether to
return to the default state before handing the device to the firmware is a
lead decision (report), not a silent deviation. Decided 2026-12-19 (decision
2): the freeze returns to the default state; see the section on the round
after the final round below.

Host evidence (`tests/host/test_radeon_kms.py`, `-tpm` selects it alone):
the registry, `sysfs_emit` and lib/kstrtox.c parsers directly; the layer's
supply answer; a desktop board's single state without files; Mobility
COMBIOS PowerPlay boards RV350 (AGP, rev 5), RV380 (PCIe, rev 7 voltage
table, four lanes) and RV100 (R100 ASIC table): default/low/auto (battery
and mains)/dynpm/profile writes with the engine PLL, voltage GPIO,
reduced-speed SCLK and PCIe width they program, refusals (unknown word,
oversize write, profile while dynpm, short read buffer), frozen refusal,
thaw re-application and the default state after unload.

**Backlight (row 18).** `radeon_encoder_add_backlight` with the default
`radeon_backlight = -1` (radeon_drv.c 173) sets `use_bl = false` for every
family below R600 on non-PowerMac builds and calls
`acpi_video_register_backlight()`. The native `radeon_legacy_backlight_init`/
`radeon_atom_backlight_init` are therefore unreachable on the admitted
families with Linux's default, and the `backlight_device_register` refusal
in excluded.c is never reached. Panel brightness on these laptops belongs to
the ACPI video method, which the CiukiOS kernel backlight service provides
(core/backlight.c, acpi/video.c) for every display driver. Offering the
non-default `radeon.backlight=1` native path would need a backlight-class
provider in the shared layer and a new backlight method in the kernel
service: a lead/owner decision (report), not implemented here. Decided
2026-12-19 (decision 3): upstream's default stays.

### fx-radeonops final round: the lease holder's backs at its close

Recorded 2026-12-19 (lead review of fx-drmrender, finding 3). With the KMS
provider the lease holder's DRI2 back and window back (`kms_owner.c`
`back_acquire`/`window_acquire`) were given back only at the device's
unreserve. fx-drmrender's render clients keep the device reserved after
the lease holder closes, so both backs stayed with the closed client.
The linuxdrm adapter now calls an optional owner hook, `client_closed`
(`linuxdrm/adapter.h`, appended), from `ld_close` after the lease holder's
file is released (`linuxdrm_close` succeeded; an unwound release keeps the
client and calls nothing). The Radeon KMS owner releases both backs there,
under the same presenter-section rule as the unreserve (`provider_turn`;
owed while the server is away from its VT); the unreserve's own release
then finds nothing held. On integration with fx-drmrender the call is the
lease holder's alone (`!c->render`): a render client never holds a back.
The backs are acquired by the lease holder's OPEN layout (this design's
21.34 and 21.36), so they are that client's resources and go with it; the
device's reservation is a separate lifetime. The upstream X server's
`hw/xfree86/dri2/dri2.c` could not be fetched for this round (the
freedesktop GitLab refused automated access), so no claim about its code
is made here.
Host tests: `linuxdrm_adapter_test.c` (the hook once per lease-holder
close, also the reap's, never for a QUERY) and `radeon_kms_worker_test.c`
(the live classic DRI2 client with its window back: both backs released
by the close while the device stays reserved, nothing left at the
unreserve).

### fx-radeonops final round: large-file build flag of the libdrm_radeon units

The classic Mesa recipe (`sdk/mesa/drivers/radeon/recipe.py`) compiles the
pinned libdrm 2.4.110 `radeon/` units into the Mesa library. Upstream
libdrm 2.4.110 builds only with Meson (`meson_version : '>= 0.53'`), and
Meson compiles every C unit with `-D_FILE_OFFSET_BITS=64` on every target
other than MSVC and Darwin (`mesonbuild/compilers/compilers.py`
`get_largefile_args`, checked in Meson 1.5.2). `libdrm_macros.h`
`drm_munmap` asserts the resulting 64-bit `off_t` at compile time. The
recipe now gives the libdrm units the same flag. It changes only a 32-bit
glibc host build: the PE build binds a 64-bit `off_t` for these units in
`gem_platform.h`, the CiukiOS sysroot's `off_t` is `int64_t`
(`ciuki/abi.h`), and no PE or sysroot header reads the macro. The GEM
mapping offset crosses into CiukiOS code as `uint64_t`
(`cm_radeon_gem_mmap`), so the Mesa units need no matching flag. Without
it, the `-m32` host builds of the Mesa library stop at that assert: seen in
`test_mesa_i915_wgl_kernel.py`, and `test_mesa_x86asm.py` and
`test_mesa_ref_wire.py` build the same library with the same `-m32`
flags. The lane's own i386 test passed the flag to the whole library
itself, so it never showed the gap. `libdrm_nouveau` follows the same rule in
`tests/host/test_nv30_port.py`.

### fx-radeonops round after the final round: IGP admission (row 4) and the lead decisions of 2026-12-19

Recorded after `date -Is` returned `2026-12-19T23:42:04+01:00`. The lead's
decisions of 2026-12-19 20:53 on section 7 of the final-round report; this
section supersedes the open statements above that the IGPs, the hand-back
power state and the backlight method await a decision.

**Row 4: the RS100/RS200/RS300 IGPs (Radeon IGP 320/340/345, 7000 IGP,
9000/9100 IGP).** These parts have no local memory: the frame buffer is
system RAM the BIOS takes from the top of memory and programs into the
chip's `NB_TOM` (0x15c, `radeon_reg.h` 1169). Linux 6.1.100 reads it and
trusts it: `r100_vram_init_sizes` (r100.c 2791-2797) sets
`real_vram_size = ((tom >> 16) - (tom & 0xffff) + 1) << 16` and writes
`CONFIG_MEMSIZE`; `r100_mc_init` (2842) places VRAM at
`(NB_TOM & 0xffff) << 16`; `radeon_get_bios` (radeon_bios.c 595) reads the
video BIOS from the start of the aperture (`igp_read_bios_from_vram`),
falling back to the PCI ROM. The port now runs that code unchanged:

- `radeon_kms_identify` (port.c) admits `RADEON_IS_IGP` for CHIP_RS100,
  CHIP_RS200 and CHIP_RS300 only (the ten IDs of `drm_pciids.h` for these
  families). RS400/RS480 (`RADEON_IS_IGPGART`) and later IGPs stay refused:
  their GART is a separate IGP GART engine outside the frozen families.
- radeon2d matches the ten IDs in group `RADEON_IGP` (engine.h). The native
  2D qualification has no model of a UMA frame buffer, so
  `radeon_engine_prepare` refuses the group read-only and the device is
  nominated to the KMS provider (`radeon_kms_host_nominate`), the same path
  every R300/R4xx primary takes. The register BAR is the whole 64 KiB
  (`RADEON_MIN_MMIO_SIZE`). The guest/DRI1 owner refuses an IGP
  (`owner.c`, -EOPNOTSUPP): it is provider-only.
- Before the bind, `radeon_kms_load` reads `NB_TOM` and asks the shared
  linuxdrm helper `linuxdrm_stolen_memory("radeon", base, bytes)`
  (gpu-platform-complete.md, the stolen-memory section). The kernel
  platform accepts only a range the boot E820 map lists as reserved, or
  leaves unlisted at the top of memory, and that the PMM owns no page of
  and the kernel maps nowhere cacheable. A refusal is a record
  (`[3d] radeon-kms igp refused device=... reason=...`) and the load
  returns before any register write: no ring, no microcode, MC untouched.
  `NB_TOM` all ones or with its top below its start is `nb_tom_invalid`.
  The value proved first is kept for the boot; a later load that reads a
  different value is refused (`nb_tom_changed`), because upstream
  `r100_mc_program` (r100.c 3846-3852) writes `R_00015C_AGP_BASE_2`, the
  same offset, on families above RV200 (RS200 and RS300). Whether the IGP
  keeps `NB_TOM` across that write is a hardware question (report).
  Review r2 finding 4 (2026-12-20): the first successful IGP load of the
  boot reads `NB_TOM` once more right after the bind (after
  `r100_mc_program`) and records `[3d] radeon-kms igp nb_tom after
  load=0x%08x proved=0x%08x changed=%d`, so the first hardware boot
  answers the question without a reload; later loads do not repeat it.
- The provider's heap must be the `NB_TOM` size (`reason=vram_size`):
  `ciuki_radeon_kms_ttm_init` already requires heap end ==
  `real_vram_size` for every board, and on an IGP the heap comes from the
  VBE memory size while `real_vram_size` comes from `NB_TOM`.
- The GART: on an AGP IGP, the host bridge's GART is Linux 6.1.100
  `drivers/char/agp/ati-agp.c`, now vendored unmodified in
  `third_party/linux-agpgart` and linked into the agpgart port
  (docs/validation/fx-agpport.md, ati-agp amendment). On a PCI IGP the
  r100 PCI GART runs as on any PCI board.
- Cache aliases: Linux maps the aperture write-combined and never maps the
  stolen range through its linear map because the range is not E820 RAM.
  CiukiOS asks `vmm_cache_alias_ok(base, bytes, PCD|PWT)` for the range, so
  a cacheable kernel mapping of the stolen pages refuses the bind
  (`cached_alias`).

Host evidence (`tests/host/test_radeon_kms.py`, `-tigp` selects it alone):
identity of 133 IDs (RS100 2, RS200 4, RS300 4, RS400 refused); loads of
0x4137 (RS200, AGP), 0x5834 (RS300, PCI GART), 0x7834 (RS350, AGP) and
0x4336 (RS100, PCI GART) on an IGP model with `NB_TOM` = 0x0fff0c00
(64 MiB at 192 MiB) and a reserved E820 entry: VRAM placement, MC,
`CONFIG_MEMSIZE`, ring in GTT, the accepted record; the provider freeze and
thaw on the proved range; refusals with matching and non-matching E820
tables (RAM over the range, ACPI data inside it, no map), `nb_tom_invalid`,
`nb_tom_changed` with a writable `NB_TOM`, a heap other than the `NB_TOM`
size; the unlisted top-of-memory case accepted. Each refusal leaves no
ring packet, microcode word, DMA allocation or firmware reference.
`tests/host/test_agpgart.py` runs the ati-agp bridge on an RS200 host
bridge model (-m32: the GATT uses `unsigned long` entries).

Review r2 hardening of the ati-agp glue (2026-12-20):
- The port's `writel`/`writew`/`writeb` (`ciuki_linux.h`) ask
  `ciuki_agp_is_window` before the store: a register window publishes the
  pending GATT writes first; any other target (a GATT store through the
  write-back direct map) is marked pending by `ciuki_agp_note_write` after
  the store, so a publish between the two cannot clear the mark of a store
  still to come (finding 7).
- `pin_bridge` counts the level-2 tables from the bridge's current size
  (`A_SIZE_LVL2(current_size)->num_entries / 1024`), not from
  `agp_num_entries`, which subtracts `agp_memory_reserved` (finding 8;
  0 for ATI, so no change today).
- The port's `ioremap` refuses a window below 1 MiB, empty or past 4 GiB,
  and the kernel platform (`agpgart.c`) one over an E820 RAM entry: an
  unassigned BAR1 (`pci_resource_start` 0, which `ati_configure` maps
  unchecked, as intel-gtt does with MMADR) fails the bridge with -ENOMEM
  before `IG_AGPMODE` or any BAR1 store (finding 8; Linux would store
  through physical 0). Host evidence: `agp_test` `ati-igp-no-bar1`.
- Hardware evidence to collect: a discrete AGP Radeon in the AGP slot of an
  RS100/RS200/RS250/RS300 board now binds the ati-agp GART, as on Linux
  (review r2, answer 4b).

**Decision 1, power-management user surface.** Not in the first ISO. The
upstream default profile applies (the default profile never changes a
clock on these families). The Windows 98 ATI display driver's PowerPlay
tab is recorded as a later item; `power_profile`/`power_method` remain
reachable only through `radeon_kms_device_file`.

**Decision 2, hand-back with a non-default profile.** Implemented in
`device.c` (`freeze_pm_default`/`freeze_pm_restore` around
`radeon_pmops_freeze`): before the upstream freeze the glue selects the
default profile with the upstream entry points (`PM_PROFILE_DEFAULT` and
`radeon_pm_compute_clocks`, as `radeon_pm_fini_old` does at unload; a
dynpm board first goes through the `power_method` store with "profile"), so
the firmware receives the chip at the default state, a known VBE state.
The user's choice is written back without touching the chip, in the state
Linux's own freeze leaves it (an active dynpm board SUSPENDED, as
`radeon_pm_suspend_old` would leave it), so the thaw's
`radeon_pm_resume_old` and `radeon_pm_compute_clocks` behave as on Linux: a
profile is applied again; a dynpm board whose displays are off stays in
MINIMUM at the re-posted default clocks until a CRTC turns on (radeon_pm.c
1243-1253, 1274-1309, 1749-1757). Single-state boards are untouched.
`radeon_kms_status().freeze_default_clocks` counts these freezes. Host
evidence: the `-tpm` boards (profile high and dynpm through freeze and
thaw: default engine clock, voltage GPIO and PCIe width while frozen; the
high profile back after the thaw; dynpm kept, at the default clocks).

**Decision 3, backlight.** Upstream's default stays (`radeon.backlight=-1`):
on R100-R4xx the ACPI video method owns the panel, through the CiukiOS
kernel backlight service. No native radeon backlight path is offered.

**Decision 4, row 12 (multi-CRTC rollback).** The upstream xf86-video-ati
behaviour is the contract: a multi-CRTC set stops at the first CRTC that
fails and restores the software records of the CRTCs (radeon-ddx-port.md);
no whole-screen hardware rollback contract is added.

**Decision 5, row 32 (PRIME).** After the ISO, as a shared linuxdrm
directive for every family, not in this lane.

Rows 3/13/22/23, 7 and 19 stay recorded as they are in the final-round
report.
