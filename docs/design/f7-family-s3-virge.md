# S3 ViRGE family: X.Org DDX port (fx-s3virge)

Status 2026-11-16: the family's display driver is the complete X.Org
**xf86-video-s3virge 1.10.4** DDX, ported as a whole. It replaces the two
independent implementations this document used to describe: the Haiku-derived
2D backend of f2-118 (`s3virge/engine.c`, `registers.h`) and the restricted
S3d 3D candidate of f7-32 (`virge3d.c`, `virge3d.h`, `virge3d_probe.c`), which
are deleted with their tests. Host model tests are the gate; no ViRGE has
run this code (see "Hardware confirmations").

Chips (upstream `S3VPciChipsets`, vendor 5333h): ViRGE 5631, ViRGE/VX 883D,
ViRGE/DX and GX 8A01, ViRGE/GX2 8A10, ViRGE/MX 8C01, ViRGE/MX+ 8C03,
Trio3D 8904, Trio3D/2X 8A13. The last two are new to CiukiOS.

## 3D: none, by upstream

Driver method rule 3 asks for the complete Mesa driver and its Linux DRM
module. For this family neither exists upstream in a usable state:

- Mesa 7.11.2 (the version the shared Mesa core is ported from) ships no
  ViRGE driver: `src/mesa/drivers/dri/` holds i810, i915, i965, mach64, mga,
  nouveau, r128, r200, r300, r600, radeon, savage, sis, swrast, tdfx and
  unichrome ([archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
  checked in the staged tree).
- Mesa 6.5.3 still carried `src/mesa/drivers/dri/s3v`
  ([archive](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz)).
  It submits through DMA buffers of a kernel DRM module
  (`s3v_macros.h:43-106`, `s3v_tritmp.h:764-775`), its limits and alpha test
  are FIXMEs (`s3v_context.c:92-94`, `s3v_state.c:54-70`), and it was dropped
  from Mesa before 7.11.
- Linux v6.1 `drivers/gpu/drm/` has no ViRGE module (the S3 entry is
  `savage` only; [tree](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm?h=v6.1),
  checked in the staged tree): the module the old Mesa driver needs is not
  there to port.
- Mesa 21.3.9 `src/gallium/drivers/` has no ViRGE driver either.

There is therefore nothing to port, and rule 3 forbids writing one. The
driver's `render3d` is NULL: OpenGL on this family is the software renderer,
and the `3d-s3virge` marker, heap and probe of f7-32 no longer exist.

## Structure

```
third_party/xf86-video-s3virge-1.10.4/
  upstream/            the release archive, byte for byte (37 files)
  ciuki/s3v_port.[ch]  the ViRGE instance of the shared layer: driver record,
                       wait registers, mode limits, state report
  ciuki/config.h       the driver's autoconf macros
  SHA256SUMS UPSTREAM.json NOTICE.txt PATCHES.md
third_party/xorg-server-headers/     xorg-server 1.7.7, byte for byte (shared union: 32 files)
  include/  the xf86 DDX interface headers (xf86str.h, xf86.h, vgaHW.h,
            xaa.h, xf86Cursor.h, xf86xv.h, dgaproc.h, ...)
  src/      vgaHW.c (the X server's VGA module), xaaROP.c
  data/     vesamodes, extramodes (the default mode list)
src/kernel/drivers/video/xddx/       shared X server service layer (all DDX ports)
  include/  xddx_port.h (interface), xddx.h (internals), xddx_dix.h and the
            per-name wrappers for dix/mi/fb/X11/pciaccess/libc headers
  xserver.c X server services drivers call        server.c the server's role
  softfloat.c binary64 arithmetic                 defmodes.inc (generated)
  generate.py integrity + generated modes         build.py compile/link recipe
src/kernel/drivers/video/s3virge/
  ddx.[ch]   CiukiOS events -> port entry points; rectangle, cursor, colour
             conversions; the arena
  driver.c   display_driver, leases and mappings, marker, quarantine, the
             mode-provider transaction
  build.py   the driver's recipe
```

All eight upstream sources are compiled unmodified: `s3v_driver.c`,
`s3v_accel.c`, `s3v_dac.c`, `s3v_hwcurs.c`, `s3v_i2c.c`, `s3v_dga.c`,
`s3v_shadow.c`, `s3v_xv.c`. So is the X server's `vgaHW.c`, which programs
the standard VGA registers (CRTC, sequencer, graphics, attribute, DAC, font
planes). CiukiOS code never writes a ViRGE register: `driver.c` and `ddx.c`
contain no register number, and the host test asserts that.

The kernel build compiles the driver, the port and the shared layer with the
kernel's code-generation flags into one relocatable object
(`s3virge_ddx.o`) whose only global symbols are `s3v_port_*`. X server names
(`xf86Screens`, `vgaHWInit`, ...), driver statics and the soft-float run-time
names stay local, so several DDX ports link side by side and no other kernel
code can start using floating point through them.

## Events and upstream entry points

| CiukiOS event | Port call | Upstream entry points, in X server order |
| --- | --- | --- |
| Driver start on the shell screen's framebuffer (`display_driver.start`) | `virge_ddx_start` → `s3v_port_enter` | first use of a layout: `S3VProbe`, `S3VPreInit`, `S3VScreenInit` (`S3VMapMem`, `S3VSave`, `S3VModeInit` → `vgaHWInit`, `S3VWriteMode`, `S3VAccelInit`, `S3VDGAInit`, `S3VHWCursorInit`, `S3VInitVideo`), palette load, `SaveScreen` unblank; later starts: `S3VEnterVT` (`S3VEnableMmio`, `S3VSave`, `S3VModeInit`) |
| Driver stop: mode change, exclusive lease taken by the firmware, monitor sleep through the firmware, shutdown (`accel_ops.stop`) | `virge_ddx_stop` → `s3v_port_leave` | XAA sync, cursor hide, `S3VLeaveVT` (`S3VWriteMode` of the saved state, `vgaHWRestore`, `S3VDisableMmio`) |
| Application mode: DOS VBE pass-through, DirectDraw/ChangeDisplaySettings present modes (`display_mode_provider.begin`, `set_mode`) | `virge_ddx_lease_begin` → `s3v_port_enter` | same layout: `S3VSwitchMode` (`S3VModeInit`), `S3VAdjustFrame`; other depth or pitch: `S3VCloseScreen`, then the new layout's `S3VPreInit`/`S3VScreenInit` |
| Provider end | `virge_ddx_lease_end` → `s3v_port_leave` | `S3VLeaveVT` |
| Fill, copy, 8x8 pattern | `s3v_port_fill/copy/pattern` | `S3V_FillRect`, `S3V_BlitRect` (the driver's DGA functions: `S3VSetupForSolidFill` + `S3VSubsequentSolidFillRect`, `S3VSetupForScreenToScreenCopy` + `S3VSubsequentScreenToScreenCopy`), `S3VSetupForMono8x8PatternFill` + `S3VSubsequentMono8x8PatternFillRect`, then `S3VAccelSync` |
| Cursor shape, colours, position, visibility | `s3v_port_cursor_*` | `S3VHideCursor`, `S3VLoadCursorImage`, `S3VSetCursorColors`, `S3VSetCursorPosition`, `S3VShowCursor` |
| Monitor power (`accel_ops.dpms`, new) | `s3v_port_dpms` | `S3VDisplayPowerManagementSet` |
| Recovery | inside the calls above | `S3VGEReset` (upstream's own timeout and mode-set paths); nothing else resets the chip |

A layout is what an X server run fixes at `PreInit`: bits per pixel, depth
and line pitch. The port keeps up to six `ScrnInfoRec`s (least recently used
is discarded) so that returning to a layout is an `EnterVT` or `ScreenInit`
without a second `PreInit`. `SwitchMode` therefore serves mode changes inside
one layout; a change of depth or pitch is a server restart, as in X.

Display ownership, leases, the activation marker, quarantine and the
security model stay above the driver, unchanged. `driver.c` claims the VGA
port ranges, the 64 KiB register window (BAR0 + 16 MiB), the last page of
video memory (cursor image; without it the port runs with Option
`SWCursor` and its framebuffer base is a reserved, never-mapped window,
`aperture_trap.h`, fx-e500cursor round 2) and the A0000h window (font planes; without it the port reports
a secondary head and upstream saves the mode only). The reserved windows
keep their addresses across stop/start, so `LeaveVT`/`EnterVT` need no
remapping; all leases are released at stop, before the firmware may run.

## Decisions

1. **Unmodified upstream, shared service layer.** The port compiles upstream
   as it is and supplies the X server around it (lead decision 2026-11-16
   15:12: one `xddx` layer for all DDX ports, xorg-server headers vendored
   once). `PATCHES.md` in both third-party trees lists every adaptation; none
   edits an upstream file.
2. **Floating point.** Upstream computes PLL dividers in `double`. The port
   keeps that code and links exact integer binary64 routines
   (`xddx/softfloat.c`), private to the driver object, instead of rewriting
   `S3VCommonCalcClock` in integers. Evidence: more than 30 million differential
   operations against the host CPU, and identical register-sequence digests
   for all 1,040 mode scenarios between the native and the soft-float build.
   Directive fx-xddx selects this shared soft-float runtime over new
   driver-specific integer PLL rewrites; upstream double code stays unchanged.
3. **Wait supervision.** `S3VWaitFifoMain`, `S3VWaitFifoGX2` and
   `S3VWaitCmdGX2` have no bound and `VerticalRetraceWait` spins three
   million reads. The service layer answers a wait that exceeds its budget
   (engine 500 ms, upstream's stated MAXLOOP intent; retrace 40 ms) with the
   value that ends the loop. An engine wait latches `engine_timeout`: the
   driver is quarantined, rectangles are withdrawn, the cursor keeps working
   and stop still runs upstream's restore. A retrace wait continues, as
   upstream does after its own limit. Driver rule 1: real hangs are detected
   and contained; no register write is added.
4. **Modes.** No xorg.conf and no DDC module: the monitor's mode list is the
   server's default list (VESA DMT plus the half-size double-scan modes),
   validated with the limits `S3VPreInit` gives `xf86ValidateModes` and by
   `S3VValidMode`. The shell screen is entered at 60 Hz (or the lowest
   default rate above it).
5. **Formats.** The driver starts on 16 bpp (5-6-5 and 5-5-5) and packed
   24 bpp shell screens. 32 bpp stays with the firmware and software drawing:
   upstream registers no acceleration there ("32 bit Accel currently broken")
   and its 1,023-pixel width clamp is not a whole number of CRTC offset
   units. Application modes are the four legacy VBE tuples (640x480 and
   800x600 at 8 and 16 bpp); other tuples and VGA modes use the firmware.
6. **Upstream limits kept.** No solid fill on the Trio3D, no colour expansion
   on GX2 and Trio3D/2X, image writes only with a raster operation
   (`NO_GXCOPY`), opaque colour expansion only (`MONO_TRANS_BUG`). CiukiOS
   uses fill, copy and pattern; expansion and image writes are ported and
   tested but have no CiukiOS caller.
7. **DPMS.** `accel_ops` gains an optional `dpms` entry (last member) and
   `display_monitor_power_native`; `display.c` asks the driver first and falls back to the
   firmware path when a driver has none. Only this driver implements it.
8. **Not connected:** XVideo (`S3VInitVideo` runs and registers its adaptor;
   nothing dispatches `PutImage`), shadow framebuffer and rotation (options
   off), DDC/I2C probing (the monitor service owns EDID), VBE through int10
   (`USE_INT10` is 0 upstream).
9. **BIOS strings.** The kernel gives the driver no video BIOS image, so
   upstream's `find_bios_string` heuristics are skipped: the MELCO WGP-VG
   memory-clock default (74 MHz) is not applied, and the MX reference clock
   is the guess upstream always takes.

## Host gate

`tests/host/test_s3virge_ddx.py` (in `scripts/test/host_kernel_tests.sh`):

- integrity of both imported trees and of the generated mode list;
- `s3virge_ddx_test.c` on `s3virge_ddx_model.h`, a register-level model of
  the family (VGA and S3 extended registers, the 2D engine executing BitBLT
  commands on a private video memory, STREAMS, cursor storage), for all
  eight chips: every validated layout and mode with the displayed mode
  decoded back from CRTC, pitch, PLL and pixel-format registers; `LeaveVT`
  and `CloseScreen` returning every saved register; `EnterVT` and
  `SwitchMode` reaching the register image of `ScreenInit`; fills, copies in
  four overlap directions, patterns, colour expansion and image writes
  against a software reference; cursor image, colours, position; DPMS;
  palette; options; time bounds; fault latching; service failures;
- the 1,040 register-sequence digests (`s3virge_ddx_golden.txt`) in the
  native build and in a 32-bit build without x87/SSE;
- `s3virge_softfloat_test.c`;
- `s3virge_glue_test.c`: `ddx.c` on the same model (shell screen start/stop,
  plain and published application leases, cursor and colour conversion,
  degraded configurations, the arena);
- the kernel-flag objects: only `s3v_port_*` exported, only the kernel's C
  subset needed, no FPU/SSE instruction, glue under `-Wall -Wextra -Werror`;
- wiring and the removal of the old code.

The model is a test double written from the register definitions in the
driver and the S3 data book; it is not evidence about silicon.

## Hardware confirmations

None of this ran on a ViRGE. To confirm on a card (serial log records
`[s3virge] start result=...`, `[accel] driver=s3virge ...`,
`[display] native_s3virge phase=...`):

1. Start on the firmware's 16 bpp shell screen: picture stable at the DMT
   timing, `start result=0`, `engine_timeouts=0`.
2. Extended register access without a CR38/CR39 unlock (upstream never
   writes them; it relies on the state the BIOS leaves).
3. Fill, copy and pattern output and the activation comparison
   (`reason=active`); on the original ViRGE and VX, blits 26-32 pixels wide at
   16 bpp (upstream records `BLT_BUG` but avoids no width).
4. Hardware cursor shape, colours and position at 16 and 24 bpp; on GX2/MX
   the inverted mask and true-colour stack.
5. Stop and start around a full-screen DOS session and a mode change:
   firmware mode restored, `EnterVT` picture identical.
6. Application modes 101h, 103h, 111h, 114h through the provider.
7. STREAMS modes: 24 bpp everywhere, 16 bpp on DX/GX, GX2 and MX.
8. ViRGE/MX with the flat panel on (LCD clock path, centring), MX reference
   clock guess; Trio3D engine reset sequence; ViRGE/VX clock doubling.
9. Monitor power states through `S3VDisplayPowerManagementSet`.
10. Mode-set duration (model: `PreInit` + `ScreenInit` under 0.4 s, `EnterVT`,
    `LeaveVT` and `SwitchMode` under 0.2 s with retraces; bounded without).

## Sources

| Source | Version, pin |
| --- | --- |
| [xf86-video-s3virge](https://www.x.org/releases/individual/driver/xf86-video-s3virge-1.10.4.tar.bz2) | 1.10.4, SHA-256 `1cd00d6e71fdbd70dafe3beb8911d22cbdc5ef7b32d2d81c454ac8a18c967fb8` |
| [xorg-server](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2) | 1.7.7, SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`: `hw/xfree86/vgahw`, `xaa`, `ramdac/xf86HWCurs.c`, `common/xf86Helper.c`, `xf86Mode.c`, `xf86cmap.c`, `modes/xf86Modes.c`, `common/modeline2c.awk`, `vesamodes` |
| [S3 ViRGE data book](https://vgamuseum.info/images/doc/s3/virge.pdf) | August 1996, SHA-256 `9178eb4f908b709c34e7245c048c99413741ab42a8605cc03b92d4ad0318d34f` (register numbering used by the model) |
| [MesaLib 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2), [MesaLib 6.5.3](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz), [Linux v6.1](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm?h=v6.1) | absence of a ViRGE 3D driver and DRM module |

Validation record: [`docs/validation/fx-s3virge.md`](../validation/fx-s3virge.md).

## Package integration: functional admission

`fx-integgfx` keeps the S3d backend/probe/test deletions. The imported DDX
continues to expose no hardware 3D backend. The `fx-3dgate` policy also applies
to its remaining 2D saved-block probe: reference pixel differences increment
the shared deferred diagnostic counter and do not return an invented I/O
error. Actual primitive errors, engine completion failures, cursor errors,
restoration and lease checks retain their existing refusal paths. This is
the same policy used by `native.c:video_probe_pixels`; no upstream register
sequence changes. The production probe is exercised by
`tests/host/s3virge_admission_test.c` through the display-model host gate.

## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

The existing 2D DDX probe already treats raster differences diagnostically and contains command/idle/cursor failures. The historical Mesa s3v port is incomplete; its R3D_NOT_IMPLEMENTED boundary remains. No new 3D path is enabled here.
