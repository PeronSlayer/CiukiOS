# xf86-video-mach64 6.9.7 in CiukiOS: changes to upstream

**No upstream file is modified.** `upstream/` is the release archive
(`xf86-video-mach64-6.9.7.tar.xz`, SHA-256
`50d78abffa7c8227e6f187976f23a244ae2095e97f08de275529b70fba9481ba`, fetched
from <https://www.x.org/releases/individual/driver/>) byte for byte;
`SHA256SUMS` lists all 107 files and `ciuki/generate.py --check` verifies them.

Version choice: 6.9.7 (2022) is the last release that still compiles against
X servers older than 1.18 (6.10.0 removed that compatibility); the shared
layer reproduces xorg-server 1.7.7. 6.9.7 differs from 6.9.6 only by the
`OptionInfoRec` `boolean` member rename (guarded for ABI < 25), typo fixes and
EXA Render composite fixes (not compiled here).

Compiled: the i386 `mach64_drv_la_SOURCES` of `upstream/src/Makefile.am`,
in its order, with `ATIMISC_CPIO_SOURCES` (`ativga.c ativgaio.c atibank.c
atiwonder.c atiwonderio.c`) and `ATIMISC_DGA_SOURCES` (`atidga.c`): 35 files.
31 are compiled as they are; `atipreinit.c`, `atilock.c`, `aticonsole.c` and
`atimode.c` are compiled from their generated views `ciuki/gen/<file>`
(items 3, 12 and 13; round 2, fx-gap61 mach64ddx2, 2026-11-20). Every view
change is an exact-match block marked `CiukiOS view (PATCHES.md item N)`;
the host gate checks that no upstream line is dropped. Not compiled: `atidri.c` (DRI is off,
item 1), `atimach64exa.c` and `atimach64render.c` (EXA is off, item 1;
`atimach64render.c` is `EXTRA_DIST` upstream).

| # | Adaptation | Where | Reason |
| --- | --- | --- | --- |
| 1 | `config.h`: `PACKAGE*`, `VERSION`, `HAVE_XEXTPROTO_71`; the i386 `configure.ac` results `TV_OUT`, CPIO (no `AVOID_CPIO`), DGA (no `AVOID_DGA`), `USE_XAA`/`HAVE_XAA_H`. Not defined: `USE_EXA` (the `exa` server module is not in the imported xorg-server inventory, as for ViRGE), `XF86DRI`/`XF86DRI_DEVEL` (the DRI1 kernel module runs inside the kernel, `mach64/mesa`; the X DRI extension, SAREA and drm client library have no CiukiOS counterpart), `XFree86LOADER` | `ciuki/config.h`, `xddx/include/xddx_dix.h` | The configuration an i386 xorg-server 1.7.7 build of the driver has, minus the server modules CiukiOS does not provide. |
| 2 | `malloc`/`calloc`/`realloc`/`free` name the X server heap (`xddx_malloc` ...), `<string.h>` is included as the server's `os.h` does | `ciuki/config.h`, `xddx/xserver.c` | 6.9.x mixes the C allocator and `xnfalloc` (buffers from `xnfalloc` are released with `free`). One heap, supplied by the platform. |
| 3 | `CARD8 BIOS[BIOS_SIZE]` (64 KiB) in `ATIPreInit`: upstream's function body becomes `static Bool ciuki_ATIPreInit`, and `ATIPreInit` is a wrapper that allocates the buffer with `calloc(1, BIOS_SIZE)` (the server heap, i.e. the driver's port arena), runs the body and frees it; inside the body `#define BIOS (*ciuki_bios)` keeps the array type (`SizeOf(BIOS)` unchanged). A failed allocation fails PreInit | `ciuki/generate.py` -> `ciuki/gen/atipreinit.c` | The kernel's 4 KiB stack-frame limit, and (lowmem2, 2026-11-20) the 16 MiB kernel boot map: the former `static` copy occupied 64 KiB of image `.bss` on every machine. The array is only read up to `BIOSSize` (the image of item 12, or 0). |
| 4 | `inb/outb/inl/outl`, `MMIO_IN*/MMIO_OUT*`, `MMIO_MOVE32` (= `MMIO_OUT32`, as i386 `compiler.h`), `usleep` are platform service calls | `xddx/include/xddx_dix.h`, `xddx/xserver.c` | Every access goes through the CiukiOS leases (block I/O BAR1, VGA ports, the BAR2 register page, the A0000h window, the cursor page) and through the register model on the host. Width and order unchanged; 32-bit port access uses `port_in32/port_out32`. |
| 5 | Reads of `FIFO_STAT` (block 0 + 310h) and `GUI_STAT` (+338h) are supervised as one wait group | `ciuki/m64_port.c` (`waits`), `xddx/xserver.c` | `ATIMach64WaitForFIFO` and `ATIMach64WaitForIdle` loop on `ATIMach64PollEngineStatus` without a bound. Past 500 ms the wait is answered with an idle status and `engine_timeout` latches; no register write is added or removed. |
| 6 | Sub-modules `vbe`, `int10`, `ddc` absent; I2C buses do not initialise | `xddx/xserver.c` | As for ViRGE: the firmware broker and the monitor service own BIOS calls and EDID. The BIOS *image* the vbe path would have copied reaches the driver through item 12. TV-out probing is skipped; "I2C bus Mach64 initialisation failure" is logged. |
| 7 | X server objects are registrations only: fb, mi, XAA GC layer, pixmap cache, offscreen manager (`xf86InitFBManagerArea`, linear allocations refused), Xv dispatch, DGA, shadow FB | `xddx/xserver.c`, `xddx/server.c` | CiukiOS draws through its display service; the server role calls the registered entry points directly in the server's order (`docs/design/mach64-ddx-port.md`). XAA's scanline colour expansion and the 1-bit cursor interleave were added to the shared server role for this driver. |
| 8 | One driver instance per boot | `xddx/server.c` | The driver's statics, as one X server process. |
| 9 | The mode list is the server's default list; `xf86ValidateModes` calls `ValidMode(MODECHECK_INITIAL)` after `xf86SetModeCrtc(INTERLACE_HALVE_V)` as `xf86InitialCheckModeForDriver` does | `xddx/xserver.c` | `ATIValidMode` applies the panel limits and stretching only in that call. |
| 10 | `m64_port_dri_sync` runs the register restore of upstream `ATIMach64Sync`'s `NeedDRISync` branch (compiled upstream only with `XF86DRI_DEVEL`), with the driver's `NewHW` images and MMIO-cache invalidation, in upstream's order and FIFO groups; `SetWord(v, 1)` is spelt `(CARD32)v << 16` | `ciuki/m64_port.c` | The kernel DRI1 module (Mesa 7.11.2 mach64 over drm.git mach64) is the DRI client; this is the hand-back the X server performs after DRI rendering. Upstream's `(CARD16)(-1) << 16` word mask is a signed overflow in C. |
| 11 | `m64_port.c` undefines `VGA_DAC_MASK`/`VGA_DAC_DATA` between `vgaHW.h` and `atiregs.h` (same values) | `ciuki/m64_port.c` | The driver never includes `vgaHW.h`; the port includes both. |
| 12 | After the (absent) vbe block of `ATIPreInit`: `if (!BIOSSize && !(flags & PROBE_DETECT)) BIOSSize = xddx_video_bios(pScreenInfo, BIOS, BIOS_SIZE);` | `ciuki/generate.py` -> `ciuki/gen/atipreinit.c`; `xddx/xserver.c` | Lead decision 2026-11-20 (xddx.md "Video BIOS image"): the initialised video BIOS image upstream copies from the int10 view at `BIOSseg << 4` comes from the platform `rom` service, validated exactly as upstream validates its copy (55h AAh, nonzero size byte, size = byte 2 * 512, at most `BIOS_SIZE`; "Unable to correctly retrieve adapter BIOS." otherwise). Everything downstream is upstream: `ati_bios_clock` (programmable clock type, `refclk` from the clock table), `ati_bios_mmedia`, `ati_bios_panel_info`. Without an image the `ReferenceClock` default (14.318 MHz) and the LCD registers remain the fallback. |
| 13 | Firmware scanout kept: (a) `ATIUnlock`/`ATILock`: the `CRTC_EN` off/on reset pulse is skipped, the final `CRTC_GEN_CNTL` value is written; (b) `ATIEnterGraphics`: the `SCREEN_SAVER_ON` blank and the `AdjustFrame` call are skipped; (c) `ATIModeSet`: `ciuki_m64_keep_scanout()` loads only the hardware cursor registers, the `GEN_TEST_CNTL` GUI reset and the draw engine (`ATIMach64Set` with the accelerator-CRTC section skipped) and returns. All three apply only while `ciuki_m64_scanout_kept()` is true | `ciuki/generate.py` -> `ciuki/gen/atilock.c`, `aticonsole.c`, `atimode.c`; `ciuki/m64_port.c` (`m64_port_attach`); `xddx/server.c` (`xddx_driver.scanout_kept`: no colormap install or unblank) | Lead decision 2026-11-20 (f2-114 rule on the E500): at boot the DDX takes over the draw engine and the cursor of the firmware's mode and programs no CRTC, PLL, LCD, DSP, DAC or palette register; a mode is programmed only by an explicit `m64_port_enter` (application/DOS modes), whose `LeaveVT` restores the saved firmware state. While kept, `LeaveVT` restores the engine and cursor state and `ATILock` the lock registers. Host evidence: the model's picture snapshot (CRTC, DSP, PLL, LCD, DAC, palette) is identical and no CRTC reset, blank, PLL, DAC-data, panel-off or timing write occurs on Rage Mobility, LT Pro, XL, Rage Pro, Rage IIc and a tail-MMIO 264VT-B. |

Upstream behaviour kept as it is (observed by the host model, listed for the
hardware trial; with the scanout kept (item 13) these still run in PreInit,
ATIUnlock and ATIModeSave, and none changes the picture in the model): `ATIFindVGA` writes 16h/0Eh to 46E8h and 01h to 102h on every
PreInit (VGA wake; dropped when the platform cannot lease those ports);
`ATIMach64Detect` writes and restores a test pattern in `SCRATCH_REG0`;
`MMIOCache` is on by default; `BUS_CNTL` gets `BUS_APER_REG_DIS` (registers
leave the linear aperture) because the register block is the BAR2 aperture;
the hardware cursor image lives in the last KiB of video memory; DPMS off
clears `LCD_ON` and sets the CRTC sync disables; the default-mode panning
warnings ("cannot scroll to bottom right corner") are logged at PreInit.
