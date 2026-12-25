# Linux stable v6.1.100 radeon (R300/R4xx KMS) in CiukiOS: changes to upstream

Round 13 continuation 13, platform glue only: new radeon2d/kms_front.c
adapts the existing actual front-BO access to fbdev's delegated publication
service. It queries the retained TTM mapping inside the real reservation,
converts only the three admitted exact little-endian UAPI layouts to native
geometry, and forwards the actual extent/physical/applied cache metadata.
The shared fbdev service owns its contained registry view and presenter;
no second claim, persistent alias, new DMA/GPU algorithm or upstream code
is supplied. K2's RADEON.CKM composition includes this small provider.
The native activation/rendering worker and DRI client/event lifetimes still
need integration. See family contract 21.20. No pinned upstream bytes,
patches, manifests, firmware or archives change.

Round 13 continuation 12, platform glue only: the aperture owner retains each
mapping's physical interval and actual kernel WC/UC result. The private
grant/owner/platform chain forwards an optional query and retains the grant's
`io_ctx` through map/query/unmap, including load rollback. Native front acquire
and access validate that actual mapping metadata before exposing pixels;
unverifiable/WB/unknown or mismatched mappings fail with cleanup. The TTM cache
request in the immutable front descriptor remains a request. Shared layer
changes are listed in its PATCHES.md and family contract 21.19. No retained
upstream bytes, patches, source manifests, firmware or algorithms change.

Round 11 (2026-11-27), platform glue only: device.c no longer waits for
scanout completion inside each CS ioctl. radeon_kms_scanout_clear tests the
real scanout BO reservation with DMA_RESV_USAGE_READ before the native
owner parks. Pending GPU readers or writers refuse CPU borrowing, while
the retained claim excludes native 2D. Full claim release still drains the
upstream fences and stops the CP before restoring 2D. The source-backed
CPU PRESENT retains its existing reservation wait/reset policy. No Linux
source, source patch, permission flag or build recipe changes in this round.
The merged ATI DDX still lacks an operational copy provider; no replacement
GPU copy encoder or KMS modeset path is supplied by these prerequisites.

**No upstream file is modified** (fx-r300 round 1, 2026-11-25). Every file
under `drivers/`, `include/`, `COPYING` and `LICENSES/` is the byte-exact
v6.1.100 file: `linux-6.1.tar.xz` (SHA-256
`2ca1f17051a430f6fed1196e4952717507171acfd97d96577212502703b25deb`) with
`patch-6.1.100.xz` (SHA-256
`6b901fd4fb2d20d305f982bc6feb5f1f92c6161752c15bb808c4ef080b173a95`) applied,
both as listed in kernel.org's `sha256sums.asc`; `r100.c`, `radeon_cs.c` and
`radeon.h` were compared with git.kernel.org's `stable/linux.git` at tag
`v6.1.100`. `SHA256SUMS` lists all 100 files; `tests/host/test_radeon_kms.py`
verifies them.

Generated at build time, as the upstream Makefile does (`$(obj)/%_reg_safe.h:
$(src)/reg_srcs/% $(obj)/mkregtable`): `r100_reg_safe.h`, `rn50_reg_safe.h`,
`r200_reg_safe.h`, `r300_reg_safe.h`, `r420_reg_safe.h`, by the unchanged host
program `mkregtable.c` (`src/kernel/drivers/video/radeon_kms/build.py
generate`). The generated files are build outputs, never committed.

Round 2 (2026-11-25) changes no upstream byte either; `SHA256SUMS` still
verifies all 100 files.

Compiled unchanged in round 1 (kernel CFLAGS and the host tier):
`r100.c r200.c r300.c r420.c radeon_asic.c radeon_device.c radeon_gart.c
radeon_irq_kms.c radeon_ring.c radeon_ib.c radeon_fence.c radeon_sa.c
radeon_semaphore.c radeon_sync.c radeon_cs.c`, against the CiukiOS Linux
service headers of `src/kernel/drivers/video/radeon_kms/include/`. Build
flags differing from Linux's: warning suppressions only (`build.py flags()`),
plus Linux's own `-fno-delete-null-pointer-checks`.

Compiled unchanged from round 2 on, with the same flags: `radeon_object.c
radeon_ttm.c radeon_gem.c radeon_prime.c radeon_kms.c radeon_bios.c
radeon_combios.c radeon_atombios.c atom.c radeon_clocks.c radeon_agp.c`, and
`radeon_drv.c`, which `src/kernel/drivers/video/radeon_kms/device.c` includes
unchanged (its ioctl table and `struct drm_driver` are `static`), as round 1's
host harness included `r300.c`/`r420.c`. Host sanitizer tier only:
`radeon_gem.c` gets `-fno-sanitize=null` like `radeon_cs.c` (both form
`&fpriv->vm` from the NULL `driver_priv` of a pre-Cayman file before testing
the family).

CiukiOS code that stands where Linux code would be (not a change to upstream,
listed so nothing is hidden):

| CiukiOS file | Stands for | Until |
| --- | --- | --- |
| ~~`radeon_kms/params.c`~~ | removed in round 2: `radeon_drv.c` itself now defines the module parameters | — |
| `radeon_kms/port.c` | kernel services (slab, MMIO, firmware loader, PCI config and expansion ROM, work queues, `list_sort`, `request_irq` on the platform's line claim with polled fallback, `__wake_up_common`, `schedule_timeout`) | — (platform glue) |
| `radeon_kms/excluded.c` | VGA arbiter/switcheroo clients and the display-only DRM helpers (neutral refusals); round 2: neutral answers of `radeon_pm.c` (PM not admitted), `radeon_uvd.c`/`radeon_vce.c` handle frees and `radeon_vm.c` `radeon_vm_bo_invalidate` (no UVD/VCE/VM on R300/R4xx), `radeon_atom_encoder_init`/`radeon_atom_disp_eng_pll_init` (no encoder objects, no DCE4 PLL), the `drm_open/release/poll/read` file operations (registration); the two traps every excluded-family or not-admitted symbol is bound to | each admitted unit replaces its entries |
| `radeon_kms/fence.c` | `drivers/dma-buf/dma-fence.c`, `dma-resv.c` (thin adapter) | fx-gpuplat compiles them once |
| `radeon_kms/ttm.c` | `drivers/gpu/drm/ttm/` (thin adapter; differences in its header comment) | fx-gpuplat compiles TTM once |
| `radeon_kms/gem.c` | `drm_gem.c`, `drm_vma_manager.c`, `drm_prime.c` refusals (thin adapter) and the decision-D3 mapping table | fx-gpuplat round 2-3 |
| `radeon_kms/device.c` | `radeon_driver_load_kms` without the display path, `drm_ioctl.c` (`drm_ioctl`, `drm_version`, `drm_getcap`, `GEM_CLOSE`), `drm_file.c` open/close order | fx-gpuplat's shared dispatcher (4.2) for the `drm_ioctl.c` part |
| `tests/host/radeon_kms_harness.c` | host tests only: builds ioctl arguments and reads the device record | — |

Not imported (outside the frozen device list or later rounds' sources that are
not part of this lane): see `UPSTREAM.json` `excluded_units`.

## Round 3 (fx-r300, 2026-11-25)

No upstream byte changed. Since round 3 the units listed above compile against
the shared Linux DRM layer's headers (`src/kernel/drivers/video/linuxdrm/include`,
`<ciuki_linuxdrm.h>`, and the upstream headers vendored unchanged in
`third_party/linux-drm-6.1.100/include`) with the layer's flags (`-std=gnu11
-D__KERNEL__ -fno-strict-overflow -fno-delete-null-pointer-checks`) plus the
warning suppressions of `build.py flags()`, and link against the layer's
compiled upstream DRM core, GEM, vma manager, dma-fence and dma-resv
(`scripts/linuxdrm_combine.py combine_module`). The CiukiOS files that stand
where Linux code would be, superseding the round-2 table above:

| CiukiOS file | Stands for | Until |
| --- | --- | --- |
| `radeon_kms/include/ciuki_radeon_kms_ldrm.h`, `_kms.h`, `_ttm.h` (+ 42 one-line forwarders) | the Linux headers the layer does not carry: PCI, firmware, IRQ, DMA, asm/unaligned, list_sort, the display/I2C/ACPI/switcheroo declarations `radeon_mode.h` names, the TTM declarations of `ttm.c` | the layer's round 3 (TTM, DMA, IRQ, firmware) |
| `radeon_kms/port.c` | the owner's PCI function, register BAR and VRAM aperture, contiguous DMA, firmware loader, `request_irq` (claimed line through `linuxdrm_call`, polled fallback), expansion ROM, `list_sort`; installs the layer's platform | — (platform glue) |
| `radeon_kms/excluded.c` | the two traps; neutral answers on admitted paths (PM, UVD/VCE/VM, ATOM encoder/PLL, VGA/switcheroo clients, KMS poll/lock/DPMS/hot-plug, `drm_vblank_init`, `drm_mode_object_find`, `drm_need_swiotlb`, `drm_firmware_drivers_only`); PRIME refusals | the layer's KMS/vblank units if ever admitted |
| `radeon_kms/ttm.c` | `drivers/gpu/drm/ttm/` (thin adapter, round 2 semantics) | the layer compiles TTM |
| `radeon_kms/device.c` | `radeon_pci_probe`/`_remove` on the layer's bind; `radeon_driver_load_kms`/`_unload_kms` without the display path (D4); `kms_driver`/`radeon_driver_kms_fops` copies with the `.open` hook, no `.lastclose`, an `unlocked_ioctl` wrapper (USERPTR refusal, D7 policy, D3 revoke on GEM_CLOSE) and no `.mmap`; the D3 mapping table | — (registration glue) |
| ~~`radeon_kms/fence.c`, `radeon_kms/gem.c`~~ | removed in round 3: the layer's `dma-fence.c`, `dma-resv.c`, `drm_gem.c`, `drm_vma_manager.c` | — |

## Round 4 (fx-r300, 2026-11-25)

No upstream byte changed. Added unchanged from `linux-6.1.100.tar.xz`
(SHA-256 `b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9`,
the kernel.org `sha256sums.asc` value recorded in `UPSTREAM.json`):
`drivers/gpu/drm/drm_gem_ttm_helper.c` and `include/drm/drm_gem_ttm_helper.h`
(Linux's `drm_ttm_helper`, `drivers/gpu/drm/Makefile:55`; `radeon_gem.c`
names `drm_gem_ttm_vmap/vunmap/mmap`), compiled into the module because the
shared layer does not compile it. Since round 4 the module runs on the
layer's compiled TTM (`drivers/gpu/drm/ttm`, every unit of its Makefile with
`CONFIG_AGP`), page/DMA/io-mapping service, AGP seam (`CONFIG_AGP` is the
layer's, so `radeon_agp.c` compiles with its upstream body), `request_irq`
and `request_firmware`; round 3's thin TTM adapter and the family's DMA,
firmware and interrupt glue are deleted. Build-level interpositions (the
call is renamed for one unit at compile time by `build.py UNIT_DEFINES`; the
glue calls the layer's upstream function and adds the CiukiOS rule):

| Unit | Interposed call | Glue | Why |
| --- | --- | --- | --- |
| `radeon_ttm.c` | `ttm_range_man_init_nocheck`, `ttm_range_man_fini_nocheck` (via the inline `ttm_range_man_init/_fini`) | `device.c` `ciuki_radeon_kms_range_man_init/_fini` | the VRAM manager may hand out only the owner's 3D heap (gpu-platform-complete.md 12.2): the upstream manager is created, then the VRAM below and above the heap is held by pinned kernel objects created with the upstream `radeon_bo_create` before any other VRAM object; released before the upstream fini |
| `radeon_agp.c` | `agp_copy_info` | `port.c` `ciuki_radeon_kms_agp_copy_info` | the layer's `agp_copy_info` leaves `agp_kern_info.device` NULL (its `struct pci_dev` is opaque) and `radeon_agp_head_info` dereferences it (lines 210-211); the glue fills it with the host bridge the platform's seam reports |

The CiukiOS files that stand where Linux code would be, superseding the
round-3 table:

| CiukiOS file | Stands for | Until |
| --- | --- | --- |
| `radeon_kms/include/ciuki_radeon_kms_ldrm.h`, `_kms.h` (+ 28 one-line forwarders) | the Linux headers the layer does not carry: PCI and the pci_ids vendors `radeon_agp.c` names, byte order/`strlcpy`/wait-queue internals, the register-window `readl`/`writel` redirection, `asm/unaligned`, `list_sort`, `set_memory_uc/wb` (IGP-only, trapped), the userptr/display/I2C/ACPI/switcheroo declarations | — (family overlay) |
| `radeon_kms/port.c` | the owner's PCI function, configuration space and expansion ROM, every register access through the owner's accessors, `list_sort`, the identity table, the `agp_copy_info` host bridge (above), `r100_cp_init_microcode`'s file name per family for the owner | — (platform glue) |
| `radeon_kms/excluded.c` | the two traps; neutral answers on admitted paths (PM, UVD/VCE/VM, ATOM encoder/PLL, VGA/switcheroo clients, KMS poll/lock/DPMS/hot-plug, `drm_need_swiotlb`, `drm_firmware_drivers_only`); PRIME refusals. Round 4: `drm_vblank_init` and `drm_mode_object_find` are the layer's | the layer's KMS units if ever admitted |
| `radeon_kms/device.c` | `radeon_pci_probe`/`_remove` on the layer's bind; `radeon_driver_load_kms`/`_unload_kms` without the display path (D4), with the upstream AGP head; `kms_driver`/`radeon_driver_kms_fops` copies (`.open` hook, no `.lastclose`, `unlocked_ioctl` wrapper: USERPTR refusal, D7 policy, D3 close on GEM_CLOSE, the private PRESENT, `-ENOTTY` for other non-DRM types; no `.mmap`); the VRAM heap reservation (above); the D3 mappings as vmas driven through the layer's fault collector; `radeon_kms_idle` | — (registration glue) |
| `radeon_kms/owner.c` | the radeon2d handover (no Linux counterpart) | — |
| ~~`radeon_kms/ttm.c`, `radeon_kms/adapter.h`, `include/ciuki_radeon_kms_ttm.h`, the TTM/firmware/swap/set_memory/encoder/fourcc/framebuffer forwarders~~ | removed in round 4: the layer's TTM, page/DMA, firmware and the vendored upstream headers | — |

Upstream defects absorbed by the glue: `radeon_driver_unload_kms` frees
`rdev->agp` only when `rdev->rmmio` was mapped (radeon_kms.c 69-81: the
`done_free` path leaks the AGP head); the glue frees it on both paths.

## Round 5 (fx-r300, 2026-11-25)

No upstream byte changed, no file added. One more build-level interposition
(`build.py UNIT_DEFINES`), and the glue's use of further upstream functions:

| Unit | Interposed call | Glue | Why |
| --- | --- | --- | --- |
| `radeon_cs.c` (603, 679: `radeon_cs_handle_lockup`), `radeon_gem.c` (261: `radeon_gem_handle_lockup`) | `radeon_gpu_reset` | `device.c` `ciuki_radeon_kms_gpu_reset` | a device the owner lost reads `0xffffffff`, and `radeon_ring_backup` (radeon_ring.c 304-330, reached from `radeon_gpu_reset`) indexes the ring with the read-back `rptr_save_reg` before masking it; the glue refuses the reset after LOST (-ENODEV) and otherwise calls the upstream function |

Upstream functions the glue now calls (design f7-family-radeon-r300.md 13):
`r100_cp_disable` and `r100_cp_init(rdev, 1024 * 1024)` (r300's suspend/resume
pair, r300.c 1472 and 1422) to stop the CP between 3D sessions and restart it;
`radeon_fence_driver_force_completion` + `radeon_fence_process` after bus
mastering was proved off in a LOST teardown; `disable_irq_nosync` (the
layer's) when the owner loses the device. The superseding glue table changes
only in what `device.c` and `owner.c` do (see the design section); the
CiukiOS defaults differ from upstream's module parameters in
`radeon.lockup_timeout` (5000 ms, range 1..8000, decision D19b) and
`radeon.agpmode` (only -1 admitted, D15).

## Round 6 (fx-r300, 2026-11-25)

No upstream byte changed, no upstream file added. One more build-level
interposition (`build.py UNIT_DEFINES`): a forced first line for one unit.

| Unit | Interposition | Glue | Why |
| --- | --- | --- | --- |
| `r420.c` | `-include radeon_kms/include/ciuki_radeon_kms_r420.h`: declares the unit's own static `r420_cp_errata_init`/`r420_cp_errata_fini` (defined unchanged later in the same unit, 206-240) and defines two exported wrappers `ciuki_radeon_kms_r420_cp_errata_init/_fini` | `device.c` CP park/unpark | on the families `radeon_asic_init` binds to `r420_asic` (CHIP_R420, CHIP_R423, CHIP_RV410; radeon_asic.c 2356-2365) upstream's CP stop and restart are `r420_suspend` (errata fini before `r100_cp_disable`, r420.c 339-343) and `r420_startup` (errata init right after `r100_cp_init`, 287-292): "RV410 and R420 can lock up if CP DMA to host memory happens while the 2D engine is busy" (210-215). The module restarts the CP for every 3D session (design 13.2), so both belong to the pair |

Upstream functions the glue now calls in the CP park/unpark pair (design
f7-family-radeon-r300.md 14.3): `radeon_wb_disable` after `r100_cp_disable`
(r300.c 1473, r420.c 344) and `radeon_wb_init` + `radeon_fence_driver_start_ring`
before `r100_cp_init` (r300.c 1402-1410, r420.c 267-275): `radeon_wb_init`
clears the write-back page (radeon_device.c 494), so the CP's write-back copy
of the ring's read pointer does not keep the previous session's value after
`r100_cp_init` forces the hardware pointer to 0 (r100.c 1188-1192; read by
`r100_gfx_get_rptr`, 1072-1083), and `radeon_fence_driver_start_ring` rewrites
the last fence value there and takes its scratch register again
(radeon_fence.c 816-853). The round-5 pair (CP only) failed at the third
restart of an RV350 in the host model. GART and the interrupt handler stay
enabled between sessions (upstream's suspend disables them because the device
sleeps). The module's BAR0 length is now the CPU window radeon2d maps for it
(the heap's end, design 14.1), which leaves `r300_mc_program`'s
MC_FB_LOCATION top at max(CONFIG_MEMSIZE, CONFIG_APER_SIZE) (r100.c 2790-2816);
the handover owner refuses a BIOS top that upstream would move (owner.c
prepare, `mc_top_moves`).

## fx-gpuplat round 6 merge (2026-11-25)

No upstream byte changed. `drivers/gpu/drm/drm_gem_ttm_helper.c` and
`include/drm/drm_gem_ttm_helper.h` are no longer held here: the shared layer
compiles them once for every TTM module from `third_party/linux-drm-6.1.100`
(byte-identical, `UPSTREAM.json` `round6_merge`). The round-4 interposition
of `radeon_agp.c`'s `agp_copy_info` is gone: the layer fills
`agp_kern_info.device` with the seam's host bridge (gpuplat round 5, D17).
The glue's stand-ins of `list_sort`, `pci_resource_flags`,
`drm_kms_helper_poll_enable/disable`, `drm_modeset_lock_all/unlock_all`,
`drm_helper_hpd_irq_event`, `drm_helper_connector_dpms` and
`drm_helper_resume_force_mode` are gone: the layer compiles `lib/list_sort.c`,
`drm_probe_helper.c`, `drm_modeset_lock.c` and `drm_crtc_helper.c` unchanged
(its round 4), and `struct pci_dev`/`struct pci_bus`/`struct resource` with
`pci_resource_*` are the layer's one PCI vocabulary (gpu-platform-complete.md
16.6). `device.c` initialises the mode configuration the way
`radeon_modeset_init` begins (`drm_mode_config_init`, radeon_display.c), with
no mode object (D4), and cleans it at unload.


## Round 7 (2026-11-25)

No upstream byte changed; no new interposition. CiukiOS glue only
(`src/kernel/drivers/video/radeon_kms/`, design section 15):
- `radeon.agpmode` as Linux: the round-5 refusal of every value but -1 is
  gone (the default stays upstream's -1, `radeon_drv.c` 150); the layer's
  listed patch 0001 re-binds AGP memory (fx-gpuplat N8).
- `device.c`: the module's BAR0 is mapped on demand through the owner's
  `io_map` (the layer's ioremap); the VRAM below the 3D heap is split into
  the owner's scanout as a pinned device-type GEM object (made a GEM object
  the way `radeon_gem_object_create`, `radeon_gem.c` 133-134, does) and a
  pinned kernel object for the rest; the scanout's flink name is made as
  `drm_gem_flink_ioctl` makes one; `name_open` admits only that name for the
  file the owner granted it to (the driver's `.open` wrapper records the
  grant, a `.postclose` wrapper of `radeon_driver_postclose_kms` drops it);
  a CS that wrote the scanout object is waited for before it returns; the
  private PRESENT ioctl became `radeon_kms_present` (the owner's
  `present_bo` CPU fallback), the adapter answering type-'C' requests; the
  VRAM PRESENT source is the object's own `radeon_bo_kmap`.
- `owner.c`: the CP is retained between requests and the claim parked
  (D19 replaced); `radeon_kms_owner_poll`/`_release`.

## Round 8 (2026-11-25)

No upstream byte changed; no new interposition. CiukiOS glue only
(`src/kernel/drivers/video/radeon_kms/`, design section 16):
- Owner decision 2026-11-25 15:32: the CiukiOS default of the module
  parameter `radeon.agpmode` is 0 (`radeon_kms_default_params`,
  `RADEON_KMS_AGPMODE_DEFAULT`), a deliberate difference from the
  vendored `radeon_drv.c` 150 (`radeon_agpmode = -1`). The vendored file is
  unchanged: the glue assigns upstream's `radeon_agpmode` before each load,
  as `radeon.agpmode=0` on the Linux command line would. Upstream's own
  paths still pick the mode (`radeon_agp_init`) and fall back to the PCI or
  PCIE GART (`radeon_agp_disable` in `r300_init`/`r420_init`,
  `radeon_device_init`'s retry when acceleration fails on AGP).
- `device.c` passes the function's subsystem IDs to the layer's
  `linuxdrm_owner` (and so `pdev->subsystem_vendor/device`), which upstream's
  AGP-mode quirk list (`radeon_agp.c` 46-128) matches; reports the GART the
  load ended on.
- The layer changes this round made for it (a freeable ioremap, the kernel
  platform's AGP seam) are CiukiOS code in `src/kernel/core/vmm.c` and
  `src/kernel/drivers/video/linuxdrm/`, no Linux file
  (gpu-platform-complete.md section 15, round 8 note).

## Round 9 (2026-11-26)

No upstream byte, source pin or link switch changed. The native owner now
accepts upstream MC relocation, rebases its saved 2D pitch/offsets and
updates radeon2d's base before the idle proof. Firmware scratch restoration
at unload/firmware stop remains the existing path. The stolen VGA object
and 30 s GEM wait remain upstream's. LOST calls the shared owner-quarantine
API. The shared adapter opens a render minor for DRIVER_RENDER modules;
the module records its progress callback in the per-owner step fields.
USERPTR dispatch now reaches upstream argument validation/notifier refusal
instead of returning the CiukiOS EOPNOTSUPP blanket refusal. Full USERPTR
still needs the integration's user-memory hooks and the upstream
radeon_mn unit; no dummy pinning/notifier success is supplied.

The module's owner has a separate durable AGP bring-up attempt, raw marker
key `agp-r300kms`, before the first bridge access. A previous unfinished
attempt chooses agpmode -1 (3D retained), commits agp=0 while preserving
other display3d settings, then clears the AGP record. Its overlapping D23
load record is retired so that the AGP failure does not also disable 3D.
An unavailable marker store chooses PCI GART. The boot setting now accepts
agp=auto|0|1 (auto -> agpmode 0 for this family); legacy families retain
their previous automatic policy. Successful/bounded bring-up ends the
AGP attempt; LOST retains it. No change to the upstream AGP retry logic.


## Round 10 (fx-r300, 2026-11-26)

Added byte-exact stable radeon_mn.c (SHA-256 edfa78d1539050858fc249089b7e351e00200352b86cf7aca2ca7c437b8430be).
Its original MIT/AMD notice is retained. The verified stable patch does not
touch this base-archive file. CONFIG_MMU_NOTIFIER is enabled for every family
unit; radeon_mn_register/unregister and invalidation are upstream's bodies.
The GUP, VMA and SG adapters in port.c use the shared actual process pins,
private-RAM checks and page/DMA services, replacing not-admitted traps.
The former drm_prime_sg_to_dma_addr_array refusal is replaced by the shared
layer's SG DMA page walk (no dma-buf FD-sharing claim).

**Listed source patch:** radeon_kms/patches/0001-userptr-pin-error.patch
(SHA-256 a5986e47657919d9cf9c6b3309d703a6aee5ca58d711af35588ea81c25dd3a4c), applied with
--fuzz=0 to a generated radeon_ttm.c under build/external. The vendored file
stays unchanged. It propagates radeon_ttm_tt_pin_userptr failure from
backend_bind and changes release_sg to sg_free_table(ttm->sg), preserving
the table object owned by populate/unpopulate. Regression evidence:
non-anonymous ranges and pin failure previously returned a usable handle;
now they fail without a pin/notifier leak. Both changes are required for a
safe USERPTR path; they change no register programming or valid submission.

**Build-level IRQ adaptation:** the family overlay maps request_irq to
request_threaded_irq(NULL, original_handler, flags | IRQF_ONESHOT). The
unchanged Radeon handler runs in thread context, serialized by the shared
DRM reservation; the platform queues a real device worker and holds the
shared level line until all queued members complete. Polled mode retains
actual handler progress in thread context. No upstream IRQ byte changes.

**Owner glue:** a separate eight-word snapshot and native-owner firmware
callback restore BIOS scratch after LOST through a freshly validated
register lease, after verified CP/bus-master stop. Failure retains resources
and blocks firmware hand-back. It never re-admits the lost module's MMIO.

The USERPTR patch also rejects page zero, an address above 32 bits or a
range crossing 4 GiB before the 64-bit ioctl address reaches unsigned-long
GUP/notifier arguments. These cannot be CiukiOS process pages; the check
prevents truncation into an unrelated valid range on the i686 target.

## Round 13

The display composition now builds the unchanged `radeon_display.c`,
`radeon_connectors.c`, `radeon_encoders.c`, `radeon_i2c.c`,
`radeon_legacy_crtc.c`, `radeon_legacy_encoders.c`, `radeon_legacy_tv.c`,
`atombios_crtc.c`, `atombios_encoders.c`, `atombios_i2c.c`,
`radeon_cursor.c` and `atombios_dp.c`. Reduced family KMS/EDID/I2C
declarations are replaced by the shared pinned Linux headers. The
`drm_helper_hpd_irq_event` declaration now has its actual bool return type.
The obsolete neutral `radeon_atom_encoder_init` and
`radeon_atom_disp_eng_pll_init` replacements are removed.

Four exact files from the pinned **Linux 6.1 base archive** are added:
`include/linux/gcd.h`, `lib/math/gcd.c`, `include/linux/backlight.h` and
`include/acpi/video.h`. Their original notices and per-file hashes are
retained; `UPSTREAM.json.round13_base_helpers` distinguishes their base
origin from stable-patched Radeon units. The gcd implementation is compiled
unchanged. The build extracts the exact `radeon_align_pitch` function and
copyright preamble from the retained `radeon_fb.c` into a generated unit:
this shares upstream pitch rules without bringing in a Linux fbcon.

Platform substitutions, all explicit:

- `radeon_object.c` calls `ciuki_radeon_kms_ttm_init` in place of
  `radeon_ttm_init`. It checks a KMS provider's whole-VRAM ownership before
  TTM becomes live, then calls upstream. Rejection cannot leave a removed
  VRAM manager for CP teardown to dereference. The native subheap is never
  converted implicitly into display ownership.
- The load/unload glue calls the real `radeon_modeset_init/fini` for a
  provider and declares LINUXDRM_SVC_KMS / LINUXDRM_KMS_PROVIDER. Display
  destruction precedes device/TTM destruction as in `radeon_kms.c`.
  Transitional render-only callers remain OBJECTS until the native DDX
  lifecycle transfers display and all VRAM. This is unfinished integration,
  not a complete KMS DDX admission claim.
- CONFIG_DRM_FBDEV_EMULATION is off in the shared port. Explicit fbdev
  entry points keep no Linux console state and never disable the CiukiOS
  scanout. `radeon_audio_detect/mode_set/dpms` have the upstream neutral
  result on pre-DCE2 chips, with checked preconditions. No baseline chip
  has this audio block.
- Linux backlight-class registration has no platform provider and returns
  ERR_PTR(-EOPNOTSUPP); upstream encoder initialization handles this and
  frees its data. No fake device is returned. This remains an unsupported
  platform service. The !CONFIG_ACPI_VIDEO inline answers are the original
  header's; the DMI adapter has !CONFIG_DMI semantics, used only for later
  iMac exceptions. FB constants and the switcheroo DDC flag are the Linux
  header values (the platform has no switcheroo handler).
- DP/AUX and the RV515 TV scaler references from generic display tables
  are classified as later-display exclusions. R300/R4xx have no DP/AUX
  engine; these functions fault if reached. The existing frozen PCI list
  and ASIC exclusions are unchanged. Actual R300/R4xx display, vblank and
  I2C services have been removed from NOT_ADMITTED: a missing definition
  now fails the build.

No original Radeon unit is edited. Raw module/shared-layer nm collision
checks and the actual relocatable link precede symbol localization.

`patches/0002-modeset-errors.patch` applies with --fuzz=0 to the generated
`radeon_display.c`. It checks mode-config initialization and changes the
private CRTC allocator to return errors. Failed CRTC/workqueue,
drm_crtc_init and gamma-store allocation are propagated; partial CRTC
resources are released, and modeset initialization stops at the failed
CRTC. No register programming, valid mode sequence or public interface is
changed. The loader also refuses a successful initialization with fewer
CRTCs than the ASIC declares. Host fault injection covers both hardware
CRTC records and gamma stores and checks the complete allocation ledger
after unwind.

`radeon_pm_compute_clocks` uses the original neutral branch of
`radeon_pm.c:1692-1699,1810-1816`: under the existing BIOS-clock policy
there are fewer than two power states and no DPM method. It verifies those
preconditions rather than trapping valid DPMS callbacks. It does not add
or implement a new clock-management policy.

### Round 13 continuation: native front-buffer retention

`src/kernel/drivers/video/radeon_kms/front.c` is new platform glue, compiled
with the staged module. It uses the original DRM framebuffer lookup/put,
Radeon BO pin/unpin, TTM kmap/kunmap and reservation/fence services. Native
primary-file wrappers retain a real active CRTC framebuffer and its visible
linear VRAM BO, verify TTM physical/cache-request metadata, and provide
synchronous CPU access under the BO reservation. Unsignaled readers/writers
refuse access without a completion wait. Callback pointers are never retained.
File close/module unload refuse retained front leases; explicit retirement
releases only the extra BO pin and framebuffer reference. A full CPU memory
barrier precedes unmapping/releasing the reservation, since the shared layer's
`wmb` is only a compiler barrier. This is lifetime glue, not chip programming,
a new scanout allocator, or an operational native fbdev/DDX activation worker.
The source locally suppresses the existing upstream TTM header's signedness
warning around those includes, as the host Linux-side harness already does;
the new glue itself keeps strict warnings and the existing sanitizer profile.
No original upstream file or source pin changes.
The private descriptor names the TTM cache request explicitly; the existing
owner mapping seam may strengthen WC to UC without reporting that result.
An authoritative applied-type query remains required before delegated fbdev
publication creates any CPU alias. This service creates no persistent alias.

### Continuation 17: listed patch 0003, the `coherent` encoder kind (lead decision 2026-11-28)

`patches/0003-coherent-encoder-kind.patch` (SHA-256
89b0805c396494b556a6277416eef0067c1b1dbdf5adb5e8a0444d643869e088) applies
with --fuzz=0 to generated copies of `atombios_encoders.c` and
`radeon_connectors.c` under build/external; `radeon_kms/build.py PATCHES`
lists both units and `patch_part` applies each file's hunks to its own copy.
The vendored files stay unchanged.

Upstream defect: on an R4xx board with an ATOM BIOS, `radeon_setup_enc_conn`
reads the SupportedDevicesInfo table first (`radeon_display.c:849-853`), and
that path creates **legacy** encoders unless `radeon.r4xx_atom` is set
(`radeon_atombios.c:1007-1015`; `radeon_drv.c:149` default 0). The legacy
internal TMDS encoder's `enc_priv` is a `struct radeon_encoder_int_tmds`
(`radeon_legacy_encoders.c:1784-1788`, allocated at `:1698`). The same
supported-devices path adds ATOM connectors, and `radeon_add_atom_connector`
attaches the `coherent` property to every DVI connector
(`radeon_connectors.c:2108, 2169, 2227`). `radeon_connector_set_property`
then reads and writes that `enc_priv` as a `struct radeon_encoder_atom_dig`
(`radeon_connectors.c:538-557`): `coherent_mode` (`radeon_mode.h:424`, byte 1)
overlays byte 1 of `tmds_pll[0].freq` (`radeon_mode.h:140-143, 408-411`).
xf86-video-ati 6.14.6 sets every range property when it creates its outputs
(`drmmode_display.c` `drmmode_output_create_resources`), so every X start on
such a board writes it; the TMDS PLL table that
`radeon_legacy_tmds_int_mode_set` consults for the DVI pixel clock is then
altered.

Change: `atombios_encoders.c` gains `bool radeon_encoder_is_atom(struct
drm_encoder *)`, true only for encoders whose funcs are
`radeon_atom_enc_funcs` (the table only `radeon_add_atom_encoder` installs,
`atombios_encoders.c:2617-2619, 2715-2781`); `radeon_connector_set_property`
returns 0 for the `coherent` property when the TMDS encoder is not an ATOM
encoder, as it already does when the encoder or its `enc_priv` is absent.
The check keys on the encoder kind, not on the ASIC or `radeon_r4xx_atom`
(the object-table fallback creates ATOM encoders on the same ASICs). No
register programming, valid ATOM path or public interface changes; the
property stays attached (userspace sees the same object properties).

Evidence: `tests/host/radeon_kms_harness.c rk_display_coherent` drives the
property through `DRM_IOCTL_MODE_OBJ_SETPROPERTY` on every board after ATI's
activation; legacy TMDS PLL bytes must stay identical, an ATOM dig's
`coherent_mode` must follow the value. The upstream reproduction (the units
without 0003) is kept locally in `build/codex/c17/` (UBSan: `load of value
255, which is not a valid value for type 'bool'` at `radeon_connectors.c:554`;
plain: the PLL bytes change); reporting it upstream is the owner's call.
The host-tier `-fno-sanitize=bool` exemption of `radeon_connectors.c`
(Continuation 16) is removed.

## fx-radeonops: native lifetime glue (no upstream byte changes)

The source pin remains Linux v6.1.100. `radeon_kms/device.c` admits the
real DROP_MASTER ioctl while frozen, alongside GEM_CLOSE: ATI 6.14.6
CloseScreen repeats that release after LeaveVT. `drm_auth.c:298-330`
retains its permission checks and EINVAL for an already dropped master;
the copied kms_driver has no master_drop hardware callback. Other frozen
requests remain gated until thaw. `radeon2d/kms_worker.c` stops cleanup
at the first refused release and retains its exact resource/retry stage,
including a failed publication's retained unpublished (token-zero) view
before front/server destruction. Initial handover and RandR publication
use the same lifetime rule. A provider returning with IF clear retains its
entire stage until an IF-set retry; the registry close's IF refusal must
not be confused with an absent unpublished view. Resize also retains a
replacement front's identity when release of both old and replacement
leases refuses; cleanup retries the replacement before the old front and
the server.
No register/CS/display algorithm, generated upstream view or source hash
changes. Tests inject refused publication/front/server/module/quiescence
release on the actual module/DDX model and test a live hang/reset without
a display-generation change. See the family's fx-radeonops design record
and `build/codex/radeonops-report.md` for results and remaining obligations.

## fx-radeonops Round 2 (2026-12-03)

No pinned upstream source or patch changed. `port.c` extends its PCI-table
filter and firmware-name forwarding to the 30 discrete R100/R200 primary
IDs; `device.c` inventories both existing pinned firmware files. The
unchanged `r100.c`, `r200.c`, `radeon_asic.c`, `radeon_device.c` and display
units supply ASIC/GART/CS/display behavior. The 13-board host suite tests
actual ATI KMS/EXA activation and classic display freeze/thaw separately
from the seven R300/R4xx Gallium rendering boards. IGP admission and the
production classic DRI2/WGL migration are still missing.

### Round 2 continuation: classic renderer routing

No additional upstream patch. The production kms_host selector now permits
discrete pre-R300 takeover with the same provider/ATI KMS path. The private
renderer identity is 23 on those chips and 11 on R300/R4xx; the classic
fallback is selected until an older chip actually publishes its KMS
provider. Initial native BAR bounds remain group-specific; the worker
acquires the full upstream register aperture itself. The actual module,
CS checker, CP and ATI PRESENT are exercised with classic Mesa on six
older synthetic boards. Pixel, kept classic context and reset evidence
remain distinct from that protocol result. UPSTREAM.json records the
continuation without changing any input hash.

## fx-radeonops continuation: bounded legacy KMS PLL update polls

Recorded 2026-12-03. `0004-pll-update-deadline.patch` adapts only the two
unbounded atomic-update write polls in the complete pinned Linux 6.1.100
`radeon_legacy_crtc.c` (`radeon_pll_write_update` and
`radeon_pll2_write_update`). The build applies it with `--fuzz=0` to a
generated view; original source bytes and SHA256SUMS stay unchanged.
The original PLL selector/read and masked update sequence stays intact.
A busy poll waits 10 us, and the existing shared DRM hung-wait frame
unwinds at 500 ms or 100000 busy iterations if the clock stops. It records
and quarantines the device, retaining its resources; it adds no panic or
successful completion value. The existing finite 10000-read completion
workaround stays unchanged.

The host gate compiles that entire production view exactly once with two
test-only entry wrappers for its static polls. Raw nm checks it alongside
the module/layer/DDX libraries before hiding. Both heads cover delayed
completion, stuck busy with advancing time, stopped clock, no update after
failure, and real DRM quarantine/refusal of subsequent operations. Timed
out children retain the quarantined device until process termination, as
the kernel retains it until power-off. See the continuation report for
exact commands, results and remaining display-driver admission work.

## fx-radeonops continuation: independent native nomination

Linux stable 6.1.100 source units and all existing generated-view patches
are unchanged. Platform `radeon2d/driver.c`, `module.c`, `kms_host.c` and
`kms_owner.c` add the omitted RV280 5965 and 38 frozen R300/R4xx primaries
to nomination/metadata. A read-only native layout refusal can nominate KMS
after its register claims are released; no native engine or successful 2D
operation is fabricated. A sparse candidate carries identity/generation
only, and rendering remains unavailable until the actual KMS provider is
published. Quarantine revokes candidate eligibility too. The KMS worker
retains its existing independent module/MMIO/BO ownership and lifecycle.

The host matrix adds each new identity, using explicit PCI capabilities
and synthetic BIOS inputs. The pinned table selects the ASIC family;
NEW_MEMMAP is not a BIOS type or a PCIe capability flag. In particular
the complete r300_init rejects ATOM on RV380, so that group's fixtures
use COMBIOS. Native nomination, source/target/nm, actual module/DDX/Mesa
and retained-context display tests are in the continuation report. IGP
stolen-memory admission and output-class/OEM evidence remain separate.


## fx-radeonops: frozen display graph retirement (2026-12-03)

Linux stable v6.1.100 pinned bytes and hashes remain unchanged. Listed
`radeon_kms/patches/0005-suspended-display-pins.patch` adapts generated
views of the complete `radeon_device.c`, `radeon_legacy_crtc.c` and
`radeon_cursor.c`. Their suspend unpins, successful repins and final
primary/cursor unpins call private platform ownership helpers in
`radeon_kms/device.c`. Each CRTC and role records its exact suspended BO;
final retirement consumes that record instead of another owner's pin on
a cloned BO. Successful thaw clears only the corresponding record.

The legacy primary pin call also reuses the CRTC's existing pin when
force-mode recovery/EnterVT reprograms the same retained BO. Upstream
`radeon_gpu_reset` calls `drm_helper_resume_force_mode` without the PM
unpin; adding a fresh pin on that path left an extra pin after reset.
The original reservation, address, modeset, DPMS and BO destruction paths
still run. No BO pin-count guard, warning suppression, register recipe,
new panic, or restart of a frozen device is introduced.

The recipe now composes all listed patches for a unit in declaration
order with fuzz=0, including both 0004 and 0005 on the legacy CRTC unit.
The generated-view digest covers original bytes and every patch part.
No extra C translation unit is included or linked; existing raw `nm`
audits continue to cover the full layer/module/DDX composition.

Host fixtures count pins independently of logs and test one-head R100,
two-head shared-BO ownership, a foreign pin, primary/cursor suspend,
repin/retirement and reservation refusal. Connected tests cover final
frozen close/retry without thaw, reset/EnterVT pin balance, repeated
reload and actual ATI/Mesa presentation. They are register-model evidence,
not physical-output or whole-family admission.


The same listed patch also binds `radeon_display.c:597-598`'s successful
page-flip graph update to the ownership transfer helper. The new BO is
already pinned by the original flip path; its queued old-BO unpin remains
unchanged. A pin-identity fixture uses two real BOs and a foreign old-BO
pin to verify that subsequent force-mode/freeze/retirement uses the new
owner. This is ownership accounting, not complete page-flip/event evidence.
The recipe composes this patch after existing modeset-error patch 0002.


## fx-radeonops: PCIe GART map/pin retirement (2026-12-03)

Listed `0006-gart-map-lifetime.patch` adapts the complete Linux 6.1.100
`radeon_gart.c` compilation view. `radeon_gart_table_vram_pin` acquires
its pin and kmap together; failed kmap releases the pin. Successful unpin
clears gart.ptr only after reservation/unmap/unpin. Repeated PCIe GART
disable/fini during frozen final teardown must therefore consume that
map/pin ownership only once. The existing non-NULL gart.ptr records it;
a failed reservation retains it for retry. The new guard checks that
ownership, never bo->pin_count. The ASIC's original off-register writes,
TTM release and every original page-table update remain intact.

The full 52-board warning counter exposed 528 double-unpin warnings over
33 PCIe-board lifecycles after the front correction; bounded text logging
had hidden them. A host-only linker observer keeps actual WARN sites
visible beyond that text budget. Frozen pin checks now include the PCIe
page-table BO and mapping, and the complete matrix must add no WARNs.
No pristine source byte, library copy, public ABI or support tier changes.

## fx-radeonops resume: complete optional diagnostics

Linux 6.1.100 `radeon_benchmark.c` and `radeon_test.c` are compiled whole.
Private `radeon_kms_params.testing` and `.benchmarking` forward the original
module options, reset on every load. Original `radeon_device_init` chooses
the paths; default zero, test bitmask, 1024 iterations and every sweep stay.

Listed generated-view `0007-diagnostic-cleanup.patch` changes only:

- `radeon_test.c`: release the successful sweep's pinned/reserved GTT BOs
  before freeing their pointer array. Error cleanup already clears those
  pointers; the common cleanup skips them. Without this, a fully completed
  sweep leaks its BO references, pins and reservations.
- `radeon_benchmark.c`: record successful source/destination pin acquisition
  and unpin only those owned pins in cleanup. Creation/reservation/pin errors
  otherwise reach an unowned unpin and emit a WARN.

Allocation, copy methods, byte verification, fences, source files and version
remain upstream's. No new hardware recipe, success stub or public ABI.
See the resume contract in `docs/design/f7-family-radeon-r300.md` and the
exact serial host evidence in `build/codex/radeonops-report.md`.

## fx-radeonops final round: power management (2026-12-19)

Linux 6.1.100 `radeon_pm.c` is compiled whole (build.py UPSTREAM_UNITS);
round 1's neutral answers for `radeon_pm_init`, `_fini`, `_suspend`,
`_resume`, `_late_init` and `radeon_pm_compute_clocks` are gone from
`excluded.c`. Pinned bytes are unchanged; one listed generated-view patch
(below) fixes an upstream leak. R100-R4xx take
the profile method (`radeon_pm_init` default case, `radeon_pm_init_old`);
COMBIOS boards get a second (battery) state only on a Mobility board with
a PowerPlay table (`radeon_combios_get_power_modes`), ATOM boards from the
PowerPlay data table (`radeon_atombios_get_power_modes`).

Call-site interpositions (build.py UNIT_DEFINES, for radeon_pm.c only):

- `device_create_file`/`device_remove_file` reach port.c's per-device
  registry (`ciuki_radeon_kms_device_create_file`/`_remove_file`) instead
  of the shared layer's accepted-and-never-shown default, with
  drivers/base/core.c and kernfs semantics (no device: 0; a second file of
  one name: -EEXIST; removal by name). device.c `radeon_kms_device_file`
  reads and writes them for the native owner (sysfs show/store contract).
- The forced first line `include/ciuki_radeon_kms_pm.h` declares the
  registry and maps `kstrtoint`/`kstrtou32` (the hwmon fan stores) to
  port.c's lib/kstrtox.c implementation.

Overlay headers (radeon_kms/include): `linux/hwmon.h` (declarations; the
two calls are bound to the excluded trap because `radeon_hwmon_init`
registers only RV6XX-and-later thermal controllers), `linux/hwmon-sysfs.h`
(the v6.1 `sensor_device_attribute` record and macros), `linux/sysfs.h`
(`attribute_group`, `__ATTR`, `DEVICE_ATTR`, `kobj_to_dev`, `sysfs_emit`
with fs/sysfs/file.c semantics in port.c) and `linux/power_supply.h`
(`power_supply_is_system_supplied` through the shared layer).

Shared layer (listed, appended optional member): `linuxdrm_platform
.power_supplied` and `linuxdrm_power_supply_is_system_supplied` (mem.c):
power_supply_core.c's answer, 1 without the member; the kernel platform
(`linuxdrm/kernel.c ldk_power_supplied`) reads `power_source_snapshot`.
`device_create_file`/`device_remove_file` in `ciuki_linuxdrm.h` are now
`#ifndef`-guarded so one unit can interpose them; every other unit keeps
the default.

Behaviour notes against Linux: `radeon_acpi_init` returns before
registering the AC notifier for pre-AVIVO ASICs, so Linux re-evaluates
`auto` only at DPMS/modeset on these boards; the port does the same (no
event wiring). `power_supply_is_system_supplied` on an APM-only machine is
1 in Linux (no power_supply class device); CiukiOS reads the APM line
status (off-line 0, on-line or backup 1), as nv2d does.

Listed generated-view `0008-pm-clock-info-release.patch` (radeon_pm.c,
radeon_combios.c, radeon_atombios.c): each power state's `clock_info` is a
separate kcalloc of the BIOS parsers, but `radeon_pm_fini_old` frees only
the state array (v6.1.100 and mainline master alike), so every load/unload
leaked them (the host LeakSanitizer run found two per COMBIOS load). The
patch frees `power_state[i].clock_info` for the kept states in
`radeon_pm_fini_old`; `radeon_combios_get_power_modes` frees the second
state's modes when no table filled it (every desktop board) and both on its
allocation-failure path; `radeon_atombios_parse_power_table_1_3` frees the
first slot's modes when no mode was valid, and
`radeon_atombios_get_power_modes` frees that parser's empty state array
before its single-state fallback replaces the pointer. The PPLib parsers
(tables 4-6) and `radeon_pm_fini_dpm` belong to R600-and-later boards,
outside the frozen families, and keep upstream's code. No parsing, clock or
state-selection logic changes.
