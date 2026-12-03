# CiukiOS adaptations of xf86-video-trident 1.4.0

No upstream file is modified. `upstream/` is the complete release, byte for
byte, and the exact `.tar.xz` archive is retained beside it. SHA256SUMS
covers both. `ciuki/generate.py --check` verifies every generated view.

| ID | File | Adaptation and reason |
| --- | --- | --- |
| T1 | `ciuki/config.h` | Native xddx server 1.7.7 configuration, XAA and libpciaccess enabled, package 1.4.0. C allocation names map to xddx's tracked allocator. ISA, PC98, VBE_INFO are not selected. |
| T2 | `ciuki/gen/trident_dac.c` | Replace the X offscreen-area allocation of cursor storage with the platform-reserved 4 KiB page at VRAM end. Blade3D retains its upstream strict 4 MiB address limit and uses 3FE000h when necessary. All original cursor register/image routines and the i7–Ai1D prohibition remain. The original allocator block stays under `#if 0`. The frame must fit below that page; otherwise the platform passes upstream SWCursor. |
| T3 | `ciuki/gen/trident_driver.c` | Check failed TRIDENTRec, EntityInfo and ClockRange allocations before dereference. Guard XAA Sync on a failed XAA allocation in LeaveVT and CloseScreen, preserving the enclosing XAA/EXA `else` binding. The server returns allocation failures instead of terminating a process. |
| T4 | `ciuki/gen/trident_i2c.c` | Check the I2CBus allocation before dereference. |
| T5 | `ciuki/gen/trident_driver.c` | Replace GammaBrightness's only sscanf call with `xddx_scan_gamma`, the shared bounded numeric parser. No libc scanf dependency or kernel FPU is introduced; gamma computation itself is the original routine using Newlib fdlibm pow. |
| T6 | `ciuki/trident_port.c`, `.h` | Descriptor, exact admitted IDs, read-only mode limits, wait-register metadata, generation cleanup and prefix wrappers. No chip programming. Trident's enum chipset tokens are resolved by the shared server. Refuse EXA on BladeXP/CyberBladeXPAi1: upstream only implements XAA on those chips, but its EXA option would otherwise leave an absent EXA record for LeaveVT. |
| T7 | `ciuki/trident_port.c`, `.h` | Private retained DRI restoration invokes the original installed `InitializeAccelerator` and XAA DisableClipping hooks on the exact 8500/9910 XAA screen. No new register sequence, fault clearing or idle claim. The physical owner requires full idle before and after, retaining resources on failure. |

Every C source named by upstream `src/Makefile.am` is compiled: XAA, EXA,
DGA, mode/PLL/panel/TV, I2C, cursor, shadow and XVideo sources. Only three
sources use generated views (T2–T5). The shared X server services live once
under `src/kernel/drivers/video/xddx`; their own changes are listed in
`third_party/xorg-server-headers/PATCHES.md`. Newlib's exact subset and
header/platform adaptations are recorded in `third_party/newlib-xddx-math`.

XAA is the driver default. Native EXA dispatch supports the screen pixmap's
solid/copy/sync hooks; it does not invent an X Render or pixmap-migration
client. The OS's existing drawing/cache services remain its native clients.
The native profile has no XVideo client, rotation/shadow screen, ISA banking,
PC98 or X int10/VBE server module. Those optional server facilities are
unavailable/refused; their complete driver source is retained. The DOS and
firmware handoff uses native LeaveVT/EnterVT and the canonical OS firmware
path, with VGA/font restoration. There is no second firmware executor.
3D stays NOT_IMPLEMENTED; no Mesa/DRM owner is manufactured.
