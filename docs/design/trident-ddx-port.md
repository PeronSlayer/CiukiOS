# Trident DDX port

Directive: `fx-ddxtrident`. Contract written before implementation.

Primary inputs:

- [X.Org release index](https://xorg.freedesktop.org/releases/individual/driver/)
  and [xf86-video-trident 1.4.0 archive](https://www.x.org/releases/individual/driver/xf86-video-trident-1.4.0.tar.xz),
  SHA-256 `7f76219ca7d7dc6061aa3c2aa59bc2a63895b8e6217e413ce315949f57b0189b`.
  The exact cached archive was inspected. `src/Makefile.am` determines the
  source inventory; `trident_driver.c`, `trident_dac.c`, `trident_i2c.c`,
  `blade_xaa.c` and `xp_xaa.c` determine the hardware sequences.
- [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt):
  Probe, PreInit, ScreenInit, SwitchMode, EnterVT, LeaveVT and CloseScreen.
  Exact signatures come from the shared pinned xorg-server 1.7.7 headers.
- Windows 98 Resource Kit, chapter 24, `wrkc24_3.htm`, read from the lead's
  read-only extraction: shared DIB drawing, generic fallback after failed
  display initialization, and display-driver DPMS. No book text is copied.

## Boundary and decisions

The complete unmodified release and archive belong in
`third_party/xf86-video-trident-1.4.0`; every compilation adaptation must be
listed in its `PATCHES.md`. Use the shared native xddx profile, private
combined symbols and its binary64 runtime. Extend missing server services
there once, never with a second Trident server shim. XAA is upstream's
selected default; unavailable X server facilities must fail explicitly.

Admission is restricted to upstream's Blade3D, CyberBlade/e4, i7/i7D,
i1/i1D, Ai1/Ai1D, BladeXP, CyberBladeXPAi1, XP4 and XP5 PCI identities
(1023:9880/9540/8400/8420/8500/8520/8600/8620/9910/8820/2100/2200).
Other Trident generations are retained as upstream source but not admitted.
No new 3D implementation: `R3D_NOT_IMPLEMENTED` remains authoritative.

Platform glue owns BAR1's 128 KiB register aperture, VGA port ranges,
A0000h text/font window and the last VRAM page used by the cursor. Hardware
access requires active resource generations. Cursor absence uses upstream
SWCursor; CyberBlade i7 through Ai1D retain upstream's cursor prohibition.
Register programming, PLLs, panel/stretch policy, cursor and DPMS remain
upstream routines. Application and DOS modes use the existing display mode
provider transaction; LeaveVT restores the saved firmware display before
firmware/DOS ownership resumes. The former Linux-donor 2D owner is retired
only when this lifecycle and its host tests are complete.

Engine and retrace loops use the shared bounded wait supervision. Failed
initialization returns to the firmware/software path only after restoration
and idle proof; an unsafe engine retains its leases and a rejecting guard.
No new panic paths, PCI sizing, DMA, interrupts or AGP.

## Evidence contract

Host tests must execute the DDX on fake indexed VGA and MMIO registers:
all admitted identities, 8/16/32-bit modes, mobile panel detection,
fill/copy/pattern where offered, cursor prohibition and payload, DPMS,
mode/VT cycles, allocation/map failures, engine timeouts and fallback.
The target gate compiles with kernel flags, checks no FPU/SIMD, restricts
exports to `trident_port_*`, and links all DDX objects to detect collisions.
LSan and H1 evidence is the lead's outside the sandbox. No stock QEMU
Trident device exists; real-board/tester evidence remains required.

The Trident sources also call binary32 arithmetic and libm for clock
measurement, optional gamma and XVideo colour controls. The shared arithmetic
layer will retain binary32 rounding and use the existing SDK's pinned
[Newlib 4.5.0.20241231](https://sourceware.org/pub/newlib/newlib-4.5.0.20241231.tar.gz)
fdlibm subset for pow/sin/cos and their dependencies. Import unchanged sources,
retain notices, provide only platform/header glue, and keep their symbols
private to the combined DDX object. No kernel FPU use is permitted.

## Implemented mapping

The production owner now calls `trident_ddx_*` and `trident_port_*`; the
Linux-donor engine and its fixtures are retired. All 17 release C units
compile, alongside shared xddx, VGA, I2C/EDID, soft arithmetic and the pinned
Newlib math subset. Only `trident_port_*` escapes the combined object.

| Event | Implementation |
| --- | --- |
| Boot activation | Exact PCI/format/resource checks, durable `trident.cfg` attempt marker, Probe/PreInit/ScreenInit at the validated framebuffer geometry, activation reference under the presenter. Upstream programs the native mode; this port does not add a kept-scanout recipe. |
| Drawing | Upstream XAA DGA solid/copy hooks, programmed mono pattern, sync. Shared direct XAA expansion/image entry points remain available. Native EXA dispatches the registered screen-pixmap solid/copy/wait hooks on the upstream-supported chips. |
| Cursor | Original register/image routines and interleave-32 conversion. Reserved cursor page; SWCursor if it cannot be leased, with a reserved, never-mapped framebuffer base (`aperture_trap.h`). After start, on every upload and in a DOS mode lease the port's own `FbBase + CursorOffset` must be the leased page; a mismatch is refused (`[trident] cursor refused`) and the port restarts with SWCursor (fx-e500cursor round 2). i7–Ai1D keep upstream's hardware prohibition. The kernel uses software cursors on indexed surfaces because its cursor colours are native palette indices; direct DDX RGB cursor operations remain available. |
| Panel / EDID | Original LCD detection and panel mode limits/stretch programming, original I2C callbacks through the shared X server protocol and base-block EDID interpreter. As in the release, Trident's late DDC2 read is diagnostic; it does not replace the OS monitor catalogue with an invented timing list. Native DDC1/VBE module loading remains absent. |
| Power | Original four DPMS states through the shared registered callback. |
| DOS/application mode | Existing display provider transaction, 8/16-bit legacy VBE tuples, native mode set, palette and LFB publication, LeaveVT restoring the firmware mode/fonts before handoff. The primary VGA font aperture is mandatory. |
| Stop / restart | Upstream LeaveVT/EnterVT, cursor hidden, engine synchronized, mappings revoked before resource release. Configuration changes close the old screen and initialize the new one. |
| Refusal | Failure before hardware ownership leaves firmware/VESA and software rendering available. A DDX fault or failed mode restoration retains leases and the rejecting CPU-access guard; synthetic timeout answers never certify idle. |
| 3D | R3D_NOT_IMPLEMENTED. No 3D handback exists for this family until source archaeology establishes a complete upstream pair. |

The shared native I2C service is explicitly enabled by a port hook. Existing
ports retain their earlier capability choice until separately enabled and
qualified. Shared cleanup unregisters I2C buses before freeing their owning
screen allocations or destroying the server; it never leaves the upstream
bus list pointing into a released arena.

## Host evidence and qualification limits

`test_trident_ddx.py` checks exact archive/source integrity, generated views,
36 ID/depth mode/VT cases, Blade/XP/XP4 fill/copy/pattern pixel results,
EXA solid/copy, cursor paths/prohibitions, panel state restoration, DPMS,
allocation failure sweeps, mapping failures, bounded hangs, the event glue,
resource generations, partial lease cleanup and the unsafe fallback guard.
The binary32 differential test covers four million results. Separate shared
DDC tests cover valid/corrupt EDID and bus cleanup; since fx-xddxinteg they run
the shared pristine `ddc.c` (registered screen, probe-answering bus, the EEPROM
device retained on the bus as upstream DDC2MakeDevice does). The target
object audit uses kernel flags and checks FPU/SIMD and undefined/exported
symbols. The six-port shared gate links all objects together.

This is host evidence. LSan and i386 execution are lead gates outside the
sandbox; real-board/tester logs remain necessary for clocks, panels, DDC
wires, visible raster/cursor behavior, DPMS and DOS restoration. Optional X
Render, XVideo clients, shadow/rotation, ISA and PC98 facilities have no native
OS clients and are not claimed. See the implementation report for exact
commands, results and the source-archaeology dependency.

## Round 2 activation audit

The [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
distinguishes colour depth from framebuffer bits per pixel. The pinned
release accepts depth 24 at both 24 and 32 bits per pixel, as does this
port's format admission. The native activation probe must therefore reserve
four bytes per pixel for both its saved image and its software reference.
The previous three-byte allocation was insufficient for the admitted 32-bit
surface. Keep the existing 16-by-16 probe and diagnostic-only comparison
policy; restore every saved byte only after the engine is proven idle.
Add a sanitizer regression that executes the production probe with all five
admitted depth/storage pairs, padded scanlines, rejected primitives and
failed idle proof. This changes platform safety, not upstream chip recipes.
The upstream model also covers depth 15 and packed 24 on every admitted ID;
packed 24 keeps upstream's acceleration refusal. Every allocation-failure
case must restore the saved VGA CRTC image. The event glue verifies matching
presenter attachment to a fullscreen lease, rejection of a mismatched tuple,
presenter stop retaining that lease, and a mode-provider layout switch before
firmware restoration.
