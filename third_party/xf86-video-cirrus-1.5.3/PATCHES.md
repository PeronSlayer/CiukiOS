# xf86-video-cirrus 1.5.3 on CiukiOS

**No upstream file is modified.** `upstream/` initially contains every
non-dot file of the upstream release tag, verified against its Git blob
ids. `UPSTREAM.json` deliberately records `archive_verified: false` until
the exact official archive is available. `ciuki/generate.py --import-archive
PATH` checks its SHA-256, compares every driver C/header file with the tag,
stores the original archive, imports the complete distribution and updates
the manifest. `--check` verifies all imported file hashes and compilation
views without writing. The source/provenance admission is incomplete while
the archive flag is false; a successful source compilation does not close it.

`src/kernel/drivers/video/cirrus/build.py` compiles every C file in
`src/Makefile.am`: common (`cir_driver`, `cir_dga`, `CirrusClk`,
`cir_shadow`), Alpine (`alp_driver`, `alp_hwcurs`, `alp_i2c`, `alp_xaa`,
`alp_xaam`) and Laguna (`lg_driver`, `lg_hwcurs`, `lg_i2c`, `lg_xaa`).
XAA is enabled; this release has no EXA or Mesa/DRM 3D owner. `CIRProbe`
selects the exact chip. No DDX feature implementation is replaced by a
CiukiOS register recipe. Source selection follows the release's normal
X.Org 1.7.7/libpciaccess configuration (no dynamic module loader, no PC98
hardware, no 1/4-bpp fb modules).

| Item | Adaptation | Reason |
| --- | --- | --- |
| 1 | `ciuki/config.h` supplies package version/configuration, `HAVE_XAA_H` and shared native server vocabulary. | Replaces autoconf's platform configuration, not driver logic. |
| 2 | Allocator names `malloc/calloc/realloc/free` map to xddx's tracked heap. | Matches the X allocator family and returns the whole generation on exit. The port source undefines these macros before accessing `xddx_services.free`. |
| 3 | `alp_driver.c` and `lg_driver.c` views insert a kept-attachment branch at ModeInit, and skip AdjustFrame/SaveScreen while kept. | At boot, check the presenter's existing mode read-only; keep the driver's SavedReg/ModeReg and original save/restore. Explicit modes execute the complete original mode setter. Kept Alpine uses the upstream PIO engine when firmware has not enabled MMIO. Both checks refuse mismatched pitch, format, geometry or start address. |
| 4 | `lg_xaa.c` view replaces its one direct volatile QFREE read with `MMIO_IN8(pCir->IOBase, QFREE)`. | Same register/read width, through the shared bounded wait supervisor; all other MMIO already uses compiler.h. |
| 5 | Both PreInit views reject zero detected video memory immediately after setting FbMapSize. | A failed CountRam mapping otherwise permits an apparent successful ScreenInit with no framebuffer/cursor. This makes allocation/mapping failure return to the firmware path. |
| 6 | Alpine's MemCFG1/MemCFG2 reads use an unsigned-long temporary and convert it to CARD32. | The upstream cast of a CARD32 pointer to unsigned long is only valid on the 32-bit target. It otherwise writes eight bytes in the 64-bit host model. The register value is unchanged. |

The generator requires every patch anchor to match exactly once. The rest
of each view is the original file. Its changes to programming order are
only the explicit kept-attachment branches; the ordinary mode, VT, DPMS,
cursor and acceleration sequences remain upstream's.

`ciuki/cirrus_port.c` supplies the driver descriptor, clock/layout preflight,
driver-state inspection, lifecycle forwarding and the driver's wait
register descriptions. `cirrus_laguna.c` keeps Laguna's private enums in
their own translation unit. The kernel `driver.c` supplies PCI/resource
leases, a reserved NORMAL-page pool, mappings, clock, durable activation
marker, quarantine and display mode transactions; `ddx.c` converts bounds,
pixels and cursor bitmaps. These are platform/server roles.

All X server compatibility work is in the shared xddx tree and the common
`third_party/xorg-server-headers/PATCHES.md`: native DDC/EDID mode services,
discrete pitches, 32-pixel/noninterleaved cursors, indexed waits, write
suppression after a fault, loader registration, PCI memory checks and
options. No private copy of a server shim is included here. Kernel linking
localizes every defined symbol except `cirrus_port_*`; the nm and actual
relocatable-link gate covers all six DDX libraries, including C sources
included by the native monitor module.

GD5446 is 2D-only. There is no hardware-3D capability or fabricated
handback to an absent 3D stack. Hardware/QEMU qualification remains separate
from the host model and object evidence.
