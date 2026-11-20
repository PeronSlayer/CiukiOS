# Mach64 DDX port (fx-gap61, lane mach64ddx)

Directive `fx-gap61` (G5, owner 2026-11-19), AGENTS.md driver method rule 3:
the 2D of a GPU family comes from its X.Org DDX, ported whole onto the shared
`xddx` services. The ATI Mach64 / Rage Pro / Rage LT Pro / Rage Mobility 2D
owner is now **xf86-video-mach64 6.9.7**; the Haiku-derived engine of f2-114
(`mach64-2d.md`) is retired. The Mesa 7.11.2 mach64 driver over the drm.git
mach64 module (fx-mesamach64) runs on the new owner.

## Sources (primary) and what they decided

| Source | Decision |
| --- | --- |
| [xf86-video-mach64 6.9.7](https://www.x.org/releases/individual/driver/xf86-video-mach64-6.9.7.tar.xz), SHA-256 `50d78abf…481ba`; the 6.9.6 and 6.10.0 archives from the same directory compared | 6.9.7 is the last release that builds against pre-1.18 servers (6.10.0 dropped that); 6.9.7 − 6.9.6 = `boolean` rename, typos, EXA Render fixes. Imported unmodified: `third_party/xf86-video-mach64-6.9.7/` (`PATCHES.md` lists every adaptation). |
| Its `configure.ac`, `src/Makefile.am` | The i386 build: CPIO and DGA sources, TV-out, XAA; EXA only with the server's `exa` module, DRI only with the X DRI extension. |
| `atipreinit.c`, `atiprobe.c`, `atividmem.c`, `atimach64.c`, `ativalid.c`, `aticonsole.c`, `atimode.c` | Probe through BAR2 (+400h block 0) and BAR1 block I/O; the panel (LTPro/XL/Mobility) is read from `CONFIG_STATUS64_0`, `LCD_INDEX/LCD_DATA` and the shadow CRTC registers when the BIOS has no panel table; the panel clock from the PLL; modes smaller than the panel are stretched; `ATILeaveVT` restores the whole saved state. |
| [xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2) `hw/xfree86/common/xf86Mode.c` (`xf86InitialCheckModeForDriver`), `ramdac/xf86HWCurs.c` (`RealizeCursorInterleave1`), `xaa/xaaBitmap.c`, `mi/miline.h`, `dix/dixutils.c` | The server behaviour the shared layer now reproduces for this driver (below). |
| [Linux v6.12 `drivers/video/fbdev/aty/atyfb_base.c`](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/aty/atyfb_base.c), [`include/video/mach64.h`](https://github.com/torvalds/linux/blob/v6.12/include/video/mach64.h), `mach64_accel.c` | Independent cross-check of register numbers, the auxiliary aperture (Linux uses BAR2 + C00h, X uses BAR2 + 400h: the 4 KiB aperture decodes the 2 KiB register file twice) and the engine semantics the host model implements. |
| Windows 98 Resource Kit (read-only `build/rskt`): ch. 24 `wrkc24_3.htm` (display drivers, Energy Star/VESA DPMS monitor power), ch. 30 `wrkc30_4.htm` (power schemes, monitor off) | Monitor power is driven through the display driver's DPMS states; the generic display path remains the fallback when a driver fails. No book text is copied. |

## Shape

```
display registry / fbdev ── mach64/driver.c  leases, services, marker, quarantine, 3D owner record
                             mach64/ddx.c     event mapping (start=ScreenInit, stop=LeaveVT, 2D, cursor, DPMS, DRI)
                             ─ m64_port_* ─  third_party/xf86-video-mach64-6.9.7/ciuki/m64_port.c
                                              upstream/src/*.c (+ ciuki/gen/atipreinit.c)
                                              xddx: xserver.c, server.c, softfloat.c, vgaHW.c, xaaROP.c
mach64/engine.c ── owner record + 3D register transport; m64_dri_restore -> m64_port_dri_sync
mach64/mesa_platform.c, mach64_3d*.c ── unchanged consumers of the owner record
```

Build: `src/kernel/drivers/video/mach64/build.py` → `mach64_ddxport.o` exporting
only `m64_port_*` (`scripts/build_kernel.py`, the shared xddx DDX loop).

## Resources (driver.c)

| Lease | Why (upstream) |
| --- | --- |
| BAR2 page (MMIO) | `ATIMapApertures` register page; block 1 at +0, block 0 at +400h; also the 3D transports' view (+800h/+C00h). |
| BAR1, 256 ports | `inr/outr` (CPIO, `ATIIOPort`), `ATIMach64ProbeIO` block I/O. 32-bit accesses through the new `port_in32/port_out32` services. |
| VGA ports 3C0h–3DFh, 3B0h–3BBh | `ativga.c`, vgaHW save/restore. |
| 46E8h, 102h (optional) | `ATIFindVGA` wake sequence; writes dropped when not leasable. |
| A0000h, 64 KiB | `pci_device_map_legacy` in `ATIMapApertures` (fails PreInit if absent). |
| Last page of video memory (cursor) | `CursorOffset = VideoRAM − 1 KiB`; the only part of the linear aperture the driver dereferences. Without it: Option `SWCursor`. |

No PCI configuration writes, BAR sizing, bus mastering, interrupts or AGP.

## Events

| CiukiOS | DDX |
| --- | --- |
| driver start (after the activation marker) | `PciProbe` → `ATIPreInit` → `ATIScreenInit` at the firmware framebuffer's geometry (`m64ddx_describe`: same width, height, bpp, pitch; pitch a 64-byte multiple; a default-list mode). The programmed screen must equal the presenter's frame (`geometry_mismatch` otherwise, LeaveVT). Then the activation pixel probe (fill + copy, cursor registers) under `fbdev_accel_probe`. |
| FILL / COPY / PATTERN, sync | XAA `SetupForSolidFill`/`ScreenToScreenCopy`/`Mono8x8PatternFill` (via the driver's DGA hooks), `ATIMach64Sync`. |
| cursor set/move/show | `xf86CursorInfoRec`: `RealizeCursorInterleave1` image at `CursorOffset`, `SetCursorColors`, `SetCursorPosition`, show/hide. |
| DPMS | `ATISetDPMSMode` (CRTC sync disables, LCD power on the panel). |
| stop (mode change, exclusive lease, DOS full screen, shutdown) | 3D owners closed first, idle proof, `ATILeaveVT` (restores CRTC, PLL, DSP, LCD panel registers, DAC, VGA), leases released. |
| after each DRM submission / present | `m64_port_dri_sync`: upstream `ATIMach64Sync` NeedDRISync restore. |
| engine hang | xddx wait supervision: 500 ms, `engine_timeout`, quarantine. |

## Shared layer additions (xddx)

All additive; ViRGE (1040 golden digests), Savage and VESA suites unchanged:
`pci_id_match`/`PciProbe` probing; `pci_device_map_legacy`; `inl/outl` and
optional 32-bit port services; grouped status waits (`xddx_wait.group`) and
port-decoded waits; `ValidMode(MODECHECK_INITIAL)` with CRTC timings; screen
pixmap hooks (`GetScreenPixmap`, `ModifyPixmapHeader`); scanline colour
expansion; 1-bit cursor interleave; `BIT_ORDER_IN_BYTE` handling for 8x8
patterns; `xf86InitFBManagerArea`, offscreen-linear refusals, Xv generic
adaptor/offscreen image registrations, I2C stubs, absent-vbe/int10 entry
points that latch a fault if reached; `NoopDDA`, `SetTimeSinceLastInputEvent`,
`PixmapBytePad`, `REGION_UNINIT`, `MMIO_MOVE32`, `xf86ServerIsExiting`; the
freestanding libc subset gained `stdio.h` (integer-only `snprintf`),
`ctype.h`, `strcasecmp`/`strncasecmp`/`strerror`, `getpagesize`, `abs`;
`softfloat.c` gained exact binary32 widening and comparisons. Fixed a
use-after-free in `xddx_enter`'s PreInit-failure path.

## Decisions (lead/owner)

1. **E500 firmware lease vs DDX mode setting.** f2-114 kept the firmware
   panel and scanout untouched; this directive asks the DDX to own mode
   setting including the panel. Implemented: the shell screen enters at the
   firmware's exact geometry, so on the E500 the DDX reprograms the same
   1024x768 (or whatever the firmware chose) panel mode from the panel's own
   registers, and LeaveVT returns every saved register before DOS or the
   firmware touch the adapter. If the owner prefers to keep the firmware's
   registers on the E500 until a mode change is requested, that is a policy
   in `driver.c`, not a driver change.
2. **No video BIOS image** (vbe module absent): reference clock from the
   option default (14.318 MHz), panel from registers. Correct for the panel
   (the panel clock round-trips through the same reference); a CRT mode on a
   board whose crystal is not 14.318 MHz would get a wrong pixel clock. A
   ROM-image service for the native profile needs a contract amendment of
   `xddx.md` ("native VBE entry points remain absent").
3. **MMIO cache on** (upstream default) with the upstream DRI restore list.
4. **Application/DOS modes** keep the firmware path (no Mach64 mode provider in
   this lane); the DDX only gives the adapter back (LeaveVT) first.

## Host evidence

`tests/host/test_mach64_ddx.py` (integrity, model + digests native and
soft-float, kernel glue, target objects, wiring), `test_xddx.py` (four ports
linked together), `test_s3virge_ddx.py`, `test_savage_ddx.py`,
`test_vesa_ddx.py`, `test_mach64.py`, `test_mach64_3d.py`,
`test_mesa_mach64.py`, `test_display_driver_model.py`. Model evidence only;
E500 qualification is the lead's (log lines in
`docs/validation/fx-gap61-mach64ddx.md`).
