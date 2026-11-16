# Changes to upstream code in the CiukiOS VESA driver port

`upstream/` is byte for byte the xf86-video-vesa 2.3.0 release; `SHA256SUMS`
lists every file and nothing there is edited. `ciuki/generate.py` writes
`ciuki/gen/vesa.c.inc` and `ciuki/gen/vesa.h.inc`, the text the kernel compiles, with
the shared generator `src/kernel/drivers/video/xddx/generate.py` and exactly
the replacements below; `--check` fails when an upstream file or a generated
file differs. Each replacement must match the upstream text exactly once.

The driver's VBE code is the X server's VBE module. Its changes are listed in
`../xorg-server-1.7.7-vbe/PATCHES.md`, those of the vendored X server headers
in `../xorg-server-headers/PATCHES.md`.

| Id | File | Upstream | Port | Reason |
| --- | --- | --- | --- | --- |
| I1 | `vesa.c`, `vesa.h` | `#include ...` | the directive as a comment on the same line | The X server headers do not exist in CiukiOS. `xddx/include/xserver.h` declares the server interface, and `vesa/ddx.c` includes it and the views in dependency order, so no include directory is added to any build. Line numbers stay those of upstream. |
| V1 | `vesa.c` `VESASetModeParameters` | `RefreshRate = 100 * ((double)PixelClock / (double)(HTotal * VTotal))` | the same quotient in 64-bit integers | The kernel has no floating point. The conversion to `CARD16` truncates in both forms. |
| V2 | `vesa.c` `VESAValidMode` | `float v;` | `int v;` | Loop counter over the monitor's vertical refresh range, now in whole Hz. |
| V3 | `vesa.c` `VESAPreInit` | `hsync[0].lo > 31.5`, `= 31.5` | `VX_HSYNC_31_5` (31500 Hz) | Sync ranges are integers in Hz (`ciuki/xserver.h`). |

The compiled object (driver, VBE module and server glue in one unit) contains
no x87 or SSE instruction and needs only `memcpy`, `memset`, `__udivdi3` and
the stack protector from the kernel (`tests/host/test_vesa_ddx.py`).
