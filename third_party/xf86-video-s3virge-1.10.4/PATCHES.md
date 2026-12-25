# xf86-video-s3virge 1.10.4 in CiukiOS: changes to upstream

**No upstream file is modified.** `upstream/` is the release archive
(`xf86-video-s3virge-1.10.4.tar.bz2`, SHA-256
`1cd00d6e71fdbd70dafe3beb8911d22cbdc5ef7b32d2d81c454ac8a18c967fb8`) byte for
byte; `SHA256SUMS` lists all 37 files and
`src/kernel/drivers/video/xddx/generate.py --check` verifies them. All eight
`upstream/src/*.c` files are compiled as they are (`s3v_driver.c`,
`s3v_accel.c`, `s3v_dac.c`, `s3v_hwcurs.c`, `s3v_i2c.c`, `s3v_dga.c`,
`s3v_shadow.c`, `s3v_xv.c`). There is no generated or edited copy.

What differs from the driver's life inside an X server is the environment it
is compiled and run in. Every item is outside `upstream/`:

| # | Adaptation | Where | Reason |
| --- | --- | --- | --- |
| 1 | `config.h` supplies `PACKAGE_VERSION*`; `XSERVER_LIBPCIACCESS`, `HAVE_XEXTPROTO_71`, `XFreeXDGA`, `XvExtension`, `DPMSExtension` are defined; `USE_INT10`, `unmap_always`, `S3V_DEBUG`, `MetroLink`, `XFree86LOADER` are not | `ciuki/config.h`, `xddx/include/xddx_dix.h` | The configuration an xorg-server 1.7 build of the driver has. Without `XFree86LOADER` the module-loader record `s3virgeModuleData` is not compiled; the port calls `S3VIRGE.Probe` directly. |
| 2 | `MMIO_IN*/MMIO_OUT*`, `inb/outb`, `usleep` are platform service calls instead of inline instructions | `xddx/include/xddx_dix.h` | Access goes through the CiukiOS lease that owns the device (and the register model on the host). Width and order of every access are unchanged. |
| 3 | Reads of `SUBSYS_STAT_REG` (8504h), `ADV_FUNC_CNTR` (850Ch) and VGA input status 1 are supervised | `ciuki/s3v_port.c` (`waits`), `xddx/xserver.c` | `S3VWaitFifoMain`, `S3VWaitFifoGX2` and `S3VWaitCmdGX2` loop without a bound and `VerticalRetraceWait` spins up to 1,000,000 reads three times. A wait that exceeds 500 ms (engine) is answered with the value that ends the loop and latches `engine_timeout`; a retrace wait that exceeds 40 ms continues, as upstream does after its own spin limit. No register write is added or removed. |
| 4 | `double` arithmetic (`S3VCommonCalcClock`, `refclk_fact`, option frequencies) runs on integer binary64 routines in the kernel | `xddx/softfloat.c` | The kernel has no FPU/SSE code. The routines round to nearest-even exactly; the register-sequence digests of all 1,040 mode scenarios are identical between the native and the soft-float build. |
| 5 | The video BIOS prefix (`pci_device_read_rom`) is limited to the 1,024 bytes of the driver's buffer; the kernel offers no BIOS image | `xddx/xserver.c`, `s3virge/driver.c` | libpciaccess would copy the whole ROM into `find_bios_string`'s 1,024-byte buffer. Without an image the driver skips its BIOS-string heuristics (MELCO WGP-VG memory clock default; the MX reference clock is guessed from the MCLK PLL either way). |
| 6 | Sub-modules `vbe`, `int10` and `ddc` are reported absent | `xddx/xserver.c` (`xf86LoadSubModule`) | The firmware broker and the monitor service own the video BIOS and EDID in CiukiOS. The driver then skips VBE/DDC probing (`S3Vddc1`, `S3Vddc2`, `S3VProbeDDC` stay compiled, not called). |
| 7 | The X server objects are registrations only: no fb, mi, XAA GC layer, pixmap cache, offscreen manager, Xv dispatch or shadow layer | `xddx/xserver.c`, `xddx/server.c` | CiukiOS draws through its own display service. The server role calls the registered entry points directly, in the server's order (see `docs/design/f7-family-s3-virge.md`). `S3VInitVideo` runs and registers its adaptor; nothing dispatches `PutImage`. |
| 8 | One driver instance per boot | `xddx/server.c` (`xddx_open` returns -EBUSY for a second) | The driver keeps `pix24bpp` and the BIOS prefix of `find_bios_string` in static storage, as one X server process does. |
| 9 | The mode list is the server's default list (`xf86DefaultModes`), validated with the limits `S3VPreInit` gives `xf86ValidateModes` | `xddx/server.c`, `xddx/defmodes.inc` | No xorg.conf and no DDC: the monitor section is the VESA default mode set. |
| 10 | A layout whose line is not a multiple of 8 bytes is refused | `ciuki/s3v_port.c` (`s3v_port_mode_valid`) | `S3VModeInit` programs the scanline offset as `(displayWidth * bytes) >> 3`; upstream's clamped 1,023-pixel virtual width at 32 bpp would shear the picture. |
| 11 | Private retained DRI restoration calls original `S3VGEReset`, then matches its zero hardware bases in the software row-base cache | `ciuki/s3v_port.c`, `.h` | Exact 5631/XAA screen only, no cleared fault or synthetic idle. The physical owner supplies full idle proofs before and after the routine and retains resources on failure. No register sequence is rewritten. |

Trio3D fill composition (`ciuki/s3v_port.c`, fx-hlaccel): upstream's
`SetupForSolidFill` remains absent. The native fill seam establishes one
pixel through registered ImageWrite `GXand` with zero then `GXxor` with
its color (`NO_GXCOPY` and `ROP_NEEDS_SOURCE` restrictions stay), then grows disjoint rectangles
through the registered screen-copy engine. CPU input is exactly two
native-pixel dwords regardless of area. Every step completes through the
shared bounded sync; failure after the seed cannot become a software replay.
The model checks 8/16/24-bit colors, one-pixel and full owned-band fills,
constant input, actual copy registers, and a fault after the seed changed.
32-bpp retains upstream's no-acceleration refusal.

Upstream behaviour kept as it is (observed by the host model, listed for the
hardware trial): the driver never writes the S3 lock registers CR38/CR39;
`S3VLeaveVT` leaves CR85 = 1Fh on GX2/MX and CR40 bit 0 set on the Trio3D;
no solid fill on the Trio3D; no colour expansion on GX2 and Trio3D/2X; no
acceleration at 32 bpp; `BLT_BUG` is recorded but no blit width is avoided.
