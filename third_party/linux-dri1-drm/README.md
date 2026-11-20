# Pinned Linux DRI1 modules

The `via/` directory contains all three supplied VIA files from Linux stable
v6.1.100. Original per-file notices are retained. `SHA256SUMS` records the
original bytes, before the documented Ciuki platform changes;
`UPSTREAM.json` identifies their upstream paths. No tarball or firmware is
included.

The Ciuki branch in `via_dri1.c` currently compiles the original command
verifier, hazard tables, PCI parser and VRAM memory manager. Linux PCI
probing, unrestricted mapping, video DMA, AGP ring and IRQ lifecycle remain
in the original Linux branch. They are retained source, not a claim of
completed platform admission. See
[the validation record](../../docs/validation/fx-mesaunichrome.md) for the
precise boundary and pending owner-interface decision.

The `radeon/` directory holds the Linux v4.4 DRI1 radeon module (the last
release with the UMS/DRI1 paths) for the R100/R200 Mesa port of fx-gap61:
`radeon_cp.c`, `radeon_state.c`, `radeon_mem.c`, `radeon_irq.c`,
`drm_buffer.[ch]`, `ati_pcigart.[ch]` and the headers they include. All
files are compiled unchanged against the private Linux service headers of
`src/kernel/drivers/video/radeon2d/mesa/include`; see
[the validation record](../../docs/validation/fx-gap61-gpufam.md).

The `tdfx/` directory holds the Linux v6.2 tdfx DRM module (the last
release that shipped it; removed in v6.3) for the 3dfx Mesa port of
fx-gap61: `tdfx_drv.c`, `tdfx_drv.h`, `Makefile` and `drm_pciids.h`
(`tdfx_PCI_IDS`). Every file is compiled or kept unchanged against the
private Linux service headers of `src/kernel/drivers/video/tdfx/linux`;
see [the validation record](../../docs/validation/fx-mesatdfx.md).

The `mach64/` directory holds the drm.git mach64 module ("DRM module for the
ATI Rage Pro", never merged into Linux mainline) from libdrm-2.4.14, the last
tag that ships the kernel trees: `shared-core/mach64_dma.c`, `mach64_drm.h`,
`mach64_drv.h`, `mach64_irq.c`, `mach64_state.c` and `linux-core/mach64_drv.c`
(git blob ids in `UPSTREAM.json`, original bytes in `SHA256SUMS`, MIT/X11
notices in `NOTICE.txt`). The three `.c` units of shared-core are compiled
unchanged against the private Linux DRM service header of
`src/kernel/drivers/video/mach64/mesa/include`; see
[the validation record](../../docs/validation/fx-mesamach64.md).

