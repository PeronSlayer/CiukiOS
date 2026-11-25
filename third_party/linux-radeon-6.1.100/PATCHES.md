# Linux stable v6.1.100 radeon (R300/R4xx KMS) in CiukiOS: changes to upstream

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
