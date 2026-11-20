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
34 are compiled as they are; `atipreinit.c` is compiled from its generated
view `ciuki/gen/atipreinit.c` (item 3). Not compiled: `atidri.c` (DRI is off,
item 1), `atimach64exa.c` and `atimach64render.c` (EXA is off, item 1;
`atimach64render.c` is `EXTRA_DIST` upstream).

| # | Adaptation | Where | Reason |
| --- | --- | --- | --- |
| 1 | `config.h`: `PACKAGE*`, `VERSION`, `HAVE_XEXTPROTO_71`; the i386 `configure.ac` results `TV_OUT`, CPIO (no `AVOID_CPIO`), DGA (no `AVOID_DGA`), `USE_XAA`/`HAVE_XAA_H`. Not defined: `USE_EXA` (the `exa` server module is not in the imported xorg-server inventory, as for ViRGE), `XF86DRI`/`XF86DRI_DEVEL` (the DRI1 kernel module runs inside the kernel, `mach64/mesa`; the X DRI extension, SAREA and drm client library have no CiukiOS counterpart), `XFree86LOADER` | `ciuki/config.h`, `xddx/include/xddx_dix.h` | The configuration an i386 xorg-server 1.7.7 build of the driver has, minus the server modules CiukiOS does not provide. |
| 2 | `malloc`/`calloc`/`realloc`/`free` name the X server heap (`xddx_malloc` ...), `<string.h>` is included as the server's `os.h` does | `ciuki/config.h`, `xddx/xserver.c` | 6.9.x mixes the C allocator and `xnfalloc` (buffers from `xnfalloc` are released with `free`). One heap, supplied by the platform. |
| 3 | `CARD8 BIOS[BIOS_SIZE]` (64 KiB) in `ATIPreInit` becomes `static CARD8 BIOS[BIOS_SIZE]` | `ciuki/generate.py` -> `ciuki/gen/atipreinit.c` | The kernel's 4 KiB stack-frame limit. The array is only read up to `BIOSSize`, which stays 0 because no BIOS image is copied (item 6); one driver instance per boot (item 8). The test checks that the view differs from upstream in this line only. |
| 4 | `inb/outb/inl/outl`, `MMIO_IN*/MMIO_OUT*`, `MMIO_MOVE32` (= `MMIO_OUT32`, as i386 `compiler.h`), `usleep` are platform service calls | `xddx/include/xddx_dix.h`, `xddx/xserver.c` | Every access goes through the CiukiOS leases (block I/O BAR1, VGA ports, the BAR2 register page, the A0000h window, the cursor page) and through the register model on the host. Width and order unchanged; 32-bit port access uses `port_in32/port_out32`. |
| 5 | Reads of `FIFO_STAT` (block 0 + 310h) and `GUI_STAT` (+338h) are supervised as one wait group | `ciuki/m64_port.c` (`waits`), `xddx/xserver.c` | `ATIMach64WaitForFIFO` and `ATIMach64WaitForIdle` loop on `ATIMach64PollEngineStatus` without a bound. Past 500 ms the wait is answered with an idle status and `engine_timeout` latches; no register write is added or removed. |
| 6 | Sub-modules `vbe`, `int10`, `ddc` absent; I2C buses do not initialise | `xddx/xserver.c` | As for ViRGE: the firmware broker and the monitor service own the video BIOS and EDID. Consequences in upstream code: no BIOS copy, so `ati_bios_clock` takes the reference clock from the `ReferenceClock` option default (14.318 MHz) and the PLL reference divider from the chip; the LCD panel size, timings and clock are read from the LCD and shadow CRTC registers (`atipreinit.c`, the path upstream uses when the BIOS has no panel table); TV-out probing is skipped; "I2C bus Mach64 initialisation failure" is logged. Decision recorded in `docs/design/mach64-ddx-port.md`. |
| 7 | X server objects are registrations only: fb, mi, XAA GC layer, pixmap cache, offscreen manager (`xf86InitFBManagerArea`, linear allocations refused), Xv dispatch, DGA, shadow FB | `xddx/xserver.c`, `xddx/server.c` | CiukiOS draws through its display service; the server role calls the registered entry points directly in the server's order (`docs/design/mach64-ddx-port.md`). XAA's scanline colour expansion and the 1-bit cursor interleave were added to the shared server role for this driver. |
| 8 | One driver instance per boot | `xddx/server.c` | Static `BIOS` (item 3) and the driver's statics, as one X server process. |
| 9 | The mode list is the server's default list; `xf86ValidateModes` calls `ValidMode(MODECHECK_INITIAL)` after `xf86SetModeCrtc(INTERLACE_HALVE_V)` as `xf86InitialCheckModeForDriver` does | `xddx/xserver.c` | `ATIValidMode` applies the panel limits and stretching only in that call. |
| 10 | `m64_port_dri_sync` runs the register restore of upstream `ATIMach64Sync`'s `NeedDRISync` branch (compiled upstream only with `XF86DRI_DEVEL`), with the driver's `NewHW` images and MMIO-cache invalidation, in upstream's order and FIFO groups; `SetWord(v, 1)` is spelt `(CARD32)v << 16` | `ciuki/m64_port.c` | The kernel DRI1 module (Mesa 7.11.2 mach64 over drm.git mach64) is the DRI client; this is the hand-back the X server performs after DRI rendering. Upstream's `(CARD16)(-1) << 16` word mask is a signed overflow in C. |
| 11 | `m64_port.c` undefines `VGA_DAC_MASK`/`VGA_DAC_DATA` between `vgaHW.h` and `atiregs.h` (same values) | `ciuki/m64_port.c` | The driver never includes `vgaHW.h`; the port includes both. |

Upstream behaviour kept as it is (observed by the host model, listed for the
hardware trial): `ATIFindVGA` writes 16h/0Eh to 46E8h and 01h to 102h on every
PreInit (VGA wake; dropped when the platform cannot lease those ports);
`ATIMach64Detect` writes and restores a test pattern in `SCRATCH_REG0`;
`MMIOCache` is on by default; `BUS_CNTL` gets `BUS_APER_REG_DIS` (registers
leave the linear aperture) because the register block is the BAR2 aperture;
the hardware cursor image lives in the last KiB of video memory; DPMS off
clears `LCD_ON` and sets the CRTC sync disables; the default-mode panning
warnings ("cannot scroll to bottom right corner") are logged at PreInit.
