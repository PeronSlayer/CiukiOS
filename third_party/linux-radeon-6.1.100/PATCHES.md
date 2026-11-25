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

Compiled unchanged in round 1 (kernel CFLAGS and the host tier):
`r100.c r200.c r300.c r420.c radeon_asic.c radeon_device.c radeon_gart.c
radeon_irq_kms.c radeon_ring.c radeon_ib.c radeon_fence.c radeon_sa.c
radeon_semaphore.c radeon_sync.c radeon_cs.c`, against the CiukiOS Linux
service headers of `src/kernel/drivers/video/radeon_kms/include/`. Build
flags differing from Linux's: warning suppressions only (`build.py flags()`),
plus Linux's own `-fno-delete-null-pointer-checks`.

CiukiOS code that stands where Linux code would be (not a change to upstream,
listed so nothing is hidden):

| CiukiOS file | Stands for | Until |
| --- | --- | --- |
| `radeon_kms/params.c` | the `module_param` definitions of `radeon_drv.c` 146–176 (same defaults) | `radeon_drv.c` is compiled (round 2) |
| `radeon_kms/port.c` | kernel services (slab, MMIO, firmware loader, PCI config, work queues, `list_sort`, polled `request_irq` delivery) | — (platform glue) |
| `radeon_kms/excluded.c` | VGA arbiter/switcheroo clients and the display-only DRM helpers (neutral refusals); the two traps every excluded-family or not-admitted symbol is bound to | each admitted unit replaces its traps |
| `tests/host/radeon_kms_harness.c` | host tests only: the TTM/GEM/dma-fence/dma-resv services and `radeon_object.c`'s API (a double) | fx-gpuplat's services (round 2) |

Not imported (outside the frozen device list or later rounds' sources that are
not part of this lane): see `UPSTREAM.json` `excluded_units`.
