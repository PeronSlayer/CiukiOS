# xddx: the X server service layer shared by the DDX ports

Lead decision 2026-11-16 15:12: every X.Org DDX port (Savage, VESA, ViRGE,
Rage 128, Matrox, i810, i830, SiS, VIA, 3dfx, NVIDIA, Radeon, Mach64, VMware)
uses one CiukiOS implementation of the X server services the drivers call,
at `src/kernel/drivers/video/xddx/`, with the upstream X server headers
vendored once in `third_party/xorg-server-headers/`. This document describes
the layer as the S3 ViRGE lane (fx-s3virge) created it; the Savage lane
(fx-savageddx) had not created these paths when this was written, and its
shims (`third_party/xf86-video-savage-2.3.9/ciuki`) are to be folded in.
A port adds what its driver needs here, never a private copy.

## Contents

| Path | Role |
| --- | --- |
| `third_party/xorg-server-headers/include/` | xorg-server 1.7.7 DDX interface headers, unmodified: `xf86str.h`, `xf86.h`, `xf86Opt.h`, `xf86Module.h`, `xf86Pci.h`, `xf86PciInfo.h`, `vgaHW.h`, `xaa.h`, `xaarop.h`, `xf86Cursor.h`, `xf86cmap.h`, `xf86xv.h`, `fourcc.h`, `xf86fbman.h`, `dgaproc.h`, `xf86i2c.h`, `xf86DDC.h`, `edid.h`, `vbe.h`, `xf86int10.h`, `shadowfb.h` |
| `third_party/xorg-server-headers/src/` | `vgaHW.c` (generic VGA register save/restore/mode init/palette/fonts/blanking), `xaaROP.c` (raster-operation helpers), unmodified, compiled into each port |
| `third_party/xorg-server-headers/data/` | `vesamodes`, `extramodes`: the server's default mode list |
| `xddx/include/xddx_dix.h` + wrappers | What those files take from the device-independent server (`misc.h`, `scrnintstr.h`, `regionstr.h`, ...), the X protocol headers, libpciaccess, `compiler.h` and (`include/libc/`, kernel builds only) the C library. Upstream names, layouts and values; only members the ports read |
| `xddx/include/xddx_port.h` | The interface platform glue uses: services a platform supplies (`struct xddx_services`), PCI identity, options, layout, mode, and the server-role calls `xddx_open/enter/leave/close/destroy`, 2D, cursor, DPMS, palette, fault |
| `xddx/include/xddx.h` | Internals shared with a driver port: `struct xddx`, `struct xddx_screen`, `struct xddx_driver` (driver record, wait registers, mode limits, generation hook, drawable rows) |
| `xddx/xserver.c` | X server services: memory with ownership per screen configuration, messages (errors and warnings only), device access with wait supervision, PCI entity/probe/options, depth/weight/visual, mode validation and CRTC values, XAA/cursor/DPMS/colormap/DGA/Xv registration, absent sub-modules |
| `xddx/server.c` | The server's role: Probe/PreInit/ScreenInit/EnterVT/LeaveVT/SwitchMode/CloseScreen in the server's order, layout cache, default-mode pool, palette (re)load, the XAA call sequences for fill/copy/pattern/expand/image, cursor realisation (`xf86HWCurs.c`), DPMS, SaveScreen |
| `xddx/softfloat.c` | Exact binary64 add/sub/mul/div/compare/convert for drivers that compute in `double`; the kernel has no FPU code |
| `xddx/generate.py`, `defmodes.inc` | Integrity of the imported trees (`SHA256SUMS`) and the default mode list rendered as the server's `modeline2c.awk` does |
| `xddx/build.py` | Compile flags, include order and the combine step |

## Rules

1. **Nothing here programs a chip.** Register programming is the unmodified
   driver and `vgaHW.c`. The layer is the environment and the caller.
2. **Upstream files are never edited.** A port's and the server tree's
   `PATCHES.md` list the adaptations, all outside the imported files.
3. **One object per driver.** `build.py` links a driver, its port and the
   shared sources into one relocatable object and keeps only that driver's
   port interface global (`llvm-objcopy --keep-global-symbol`). Each driver
   thus has its own copy of the shared code and of X's global names, its own
   statics, and its own soft-float run-time: no clashes between ports, and no
   floating point leaking to other kernel code. Sharing is of source, not of
   run-time state.
4. **Services, not owners.** Mappings, ports, time and memory come from the
   platform glue of each driver (`struct xddx_services`), which owns the
   CiukiOS leases. The layer never claims a resource.
5. **Waits are supervised.** A driver lists the status registers its wait
   loops poll (`struct xddx_wait`). Past the budget an engine wait is answered
   with its terminating value and latches a fault; a retrace wait continues.
6. **One layout per ScrnInfoRec.** Bits per pixel, depth and pitch are fixed
   at `PreInit`, as in X. `xddx_enter` chooses ScreenInit, EnterVT, SwitchMode
   or CloseScreen + ScreenInit; up to six configurations are kept.

## What a new port adds

- `third_party/<driver>/upstream/` + `SHA256SUMS`, `UPSTREAM.json`,
  `NOTICE.txt`, `PATCHES.md`; `ciuki/config.h`; `ciuki/<name>_port.[ch]` with
  the `struct xddx_driver` descriptor, its mode limits, hooks and thin
  wrappers of the `xddx_*` calls under the driver's own prefix;
- `src/kernel/drivers/video/<family>/build.py` (sources, include dirs,
  exports) and the platform glue;
- any server header or module it needs that is not yet vendored, in
  `third_party/xorg-server-headers` (same version, original path recorded);
- any service the layer lacks, in `xserver.c`/`server.c`, in the same style
  (for example int10/VBE through a kernel firmware broker, DRI1 screen hooks,
  EXA, several register apertures: `reg_read`/`reg_write` address the first
  register mapping today).

Open points for the lead: the Savage lane's integer-PLL adaptation and this
layer's soft-float are two answers to the same constraint (see
`f7-family-s3-virge.md`, decision 2); the firmware-broker interface the
Savage lane documents is not part of the layer yet because the ViRGE driver
does not call the BIOS.
