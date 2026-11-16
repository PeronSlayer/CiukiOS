# Vendored X server headers of the DDX ports

One copy for every ported driver (lead decision 2026-11-16 15:12). `upstream/`
keeps the release paths of xorg-server 1.7.7; `SHA256SUMS` lists every file
and nothing there is edited. A lane that needs another upstream header adds
it here, with its row in `SHA256SUMS` and in `xddx/generate.py`.

| Header | Used by | Change in the generated view |
| --- | --- | --- |
| `hw/xfree86/vbe/vbe.h` | VBE module, VESA driver | I1: `#include` directives as comments (the including unit includes `xddx/include/xserver.h` first) |
| `hw/xfree86/vbe/vbeModes.h` | VBE module, VESA driver | I1. The header tests `_VBE_MODES_H` but never defines it; it is included once |

Interfaces whose upstream headers depend on the whole server tree (xf86str.h,
xf86.h, xf86Opt.h, scrnintstr.h, xf86int10.h, vgaHW.h, pciaccess.h) are not
vendored: `src/kernel/drivers/video/xddx/include/xserver.h` declares the
members and functions the drivers use, with the upstream names.
