# Pinned Linux DRI1 modules

The `via/` directory contains all three supplied VIA files from Linux stable
v6.1.100 and the v6.1.100 `include/drm/drm_pciids.h` (byte-identical to the
tdfx copy; its `viadrv_PCI_IDS` gives the module's chipset families).
Original per-file notices are retained. `SHA256SUMS` records the original
bytes, before the documented Ciuki platform changes; `UPSTREAM.json`
identifies their upstream paths. No tarball or firmware is included.

`via_dri1.c` is compiled twice. The PIO port
(`src/kernel/drivers/video/unichrome/mesa_drm.c`) compiles the original
command verifier, hazard tables, PCI parser and VRAM memory manager for each
client. The whole module (`src/kernel/drivers/video/unichrome/via_drm`,
fx-viadrm) compiles the original Linux branch in full — AGP command ring,
IRQ/vblank/events, PCI DMA blit engines, XvMC futex, lifecycle and ioctl
table — against private Linux 6.1 service headers. Every change to the
upstream text is listed in [`via/PATCHES.md`](via/PATCHES.md). See
[the fx-mesaunichrome record](../../docs/validation/fx-mesaunichrome.md),
[the fx-viadrm record](../../docs/validation/fx-viadrm.md) and
[the module contract](../../docs/design/via-drm-complete.md). Admission of
the ring and the interrupt line on a board remains a lead decision.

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


The `i810/` directory holds the Linux v6.1.100 i810 DRM module
(byte-identical in v6.2.16, the last release; removed in v6.3 by commit
`cab18866feade5ffa0cadc5e632528b2050e8e28`). The fx-mesai810 port compiles
its verifier and emitters with `CIUKI_DRM_PORT`. The whole module
(`src/kernel/drivers/video/i810/i810_drm`, fx-intelops) compiles every
function against private Linux 6.1 service headers. Every change is listed in
[`i810/PATCHES.md`](i810/PATCHES.md); see
[the module contract](../../docs/design/i810-drm-complete.md).
