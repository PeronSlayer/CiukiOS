# SiS DDX port (fx-ddxsis)

## Contract and primary research

The display owner for SiS 300/305/540/630/730 and 315/330 is the complete
[X.Org xf86-video-sis 0.12.0 release](https://www.x.org/releases/individual/driver/xf86-video-sis-0.12.0.tar.bz2).
The upstream [release inventory](https://xorg.freedesktop.org/archive/individual/driver/)
identifies this release. The cached archive is SHA-256
`119d3f17d53c862ec4bf891ed696a6f1d32cdf8bd11d944a9f0ad24625333a5b`.
`src/Makefile.am` defines the source composition; `sis_driver.c` implements
Probe/PreInit/ScreenInit, mode switching, DPMS, Save/Restore and VT lifecycle;
`init.c`, `init301.c`, `initextx.c`, `sis_vb.c`, `sis_setup.c`, `sis_dac.c`
implement the output/bridge/panel/UMA and DDC paths. These remain the authority
for register programming. `sis300_accel.c` and `sis310_accel.c` supply XAA;
`sis_cursor.c` supplies cursor operations. No donor register recipe is added.

The [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
defines the server lifecycle; exact declarations come from the shared pinned
[xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
headers, not the newer design document's ABI. All added server vocabulary
belongs in `src/kernel/drivers/video/xddx`, never a private server fork.
Windows 98 Resource Kit chapter 24, “Display Driver Overview” (read-only
`wrkc24_3.htm`), supplies the generic drawing/display-failure model: unsupported
primitives use software; failed native admission retains firmware/VESA.

## Boundary and admission

One relocatable SiS port exports only `sis_port_*`; the shared build helper
localizes X server, compiler runtime and upstream globals. All pristine
release files and notices are retained, with their archive and file hashes.
Compilation-view changes are reproducible and enumerated in `PATCHES.md`.
No public SDK or userspace ABI is introduced.

A refused open must leave the current owner's relocated poll descriptors
and 3D loan intact. Install the card-specific retrace descriptor only after
the shared server has admitted the new instance; a concurrent/unsupported
open request must not change the live owner's wait supervision.

Platform glue owns PCI discovery, leases, mappings, monitor policy, time,
allocation, failure quarantine and framebuffer ownership. The DDX owns
modes, bridge and panel configuration, DDC/EDID, cursor, DPMS and XAA. Port
operations follow the shared xddx lifecycle; bounded waits latch a fault,
stop further hardware submissions and fail admission without a panic.
DOS/firmware handoff must leave the DDX VT and release native mappings before
firmware access. Resume executes the driver's EnterVT. A failed idle proof
retains/quarantines resources rather than pretending firmware access is safe.

SiS 300 keeps its separate Mesa 7.11.2 `sis` / Linux DRM owner. Every 3D
section synchronizes the DDX before lending and invalidates/reestablishes 2D
state when returned. SiS 315 has no admitted complete 3D client: its 2D DDX
does not imply hardware 3D support. Source archaeology is a separate lane.

## Verification and evidence boundary

Host tests must compile the upstream source composition under target flags,
audit undefined symbols and FPU/SIMD, link all DDX ports together with nm
collision checks, and exercise the driver's sequences through fake indexed
ports/MMIO/framebuffer mappings: mode sets, panel/UMA discovery, XAA fills
and overlap copies, cursor, DPMS, VT cycles, allocation/map refusals and stuck
engine fallback. Host model results are not silicon qualification. Physical
SiS boards/tester logs remain necessary for bridge/panel/DDC/UMA correctness.
No QEMU or image build is performed by this lane's implementer.

The source-composition gate derives the unconditional C list directly from
the pristine release's `src/Makefile.am` and checks the actual recipe inputs:
all 19 units appear exactly once. Its sole conditional C unit, `sis_dri.c`,
belongs to the excluded X DRI extension; the separate native SiS 300 owner
supplies 3D. Display unit fixtures for the existing Savage cursor evidence
and ViRGE admission compile exact production-function ranges with their
original source locations. This keeps ASan enabled without pulling unrelated
hardware registration tables into those function-only fixtures. The complete
driver target/link gates remain separate.

Loan failure tests also run the real DDX with a stuck model engine before
take and return: a failed take grants no loan, and a failed return retains
the loan, mappings and allocations. Drawing, modes, cursor, power, teardown
and VT exit stay blocked while lent. Only the fixture's explicit restored
engine and idle proof permit handback and a verified next 2D fill; no
automatic recovery of an unproved engine is asserted.

## Shared service extensions required by the release

The upstream `sis_setup.c` reads host bridge configuration for UMA sizing and
ESS137x presence, so the optional shared PCI service must cover enumerated BDF
configuration discovery, in addition to the existing GPU-only callback.
Unpermitted writes fail and latch a fault; no synthetic successful host
bridge write is permitted. Iterators retain discovered records for the port
lifetime. File opens/ioctls for Linux sisfb always fail in the native server.
X protocol extension registration also fails explicitly (no X clients).
DualHead and MergedFB are X desktop facilities outside CiukiOS; CRT2 panel,
mirror, TV, DDC and bridge code remain present. SIMD memcpy probing selects
the upstream portable libc branch. BIOS scratch access requires a leased
firmware service rather than a direct low-memory mapping.

EDID parsing uses the pristine 1.7.7 `interpret_edid.c`, compiled once in the
shared xddx layer. The SiS `config.h` routes the driver's own
`xf86InterpretEDID` call (a stack buffer in `SiSDoPrivateDDC`) to
`xddx_interpret_edid_copy` (`xddx/edid.c`), which validates the 128-byte block
and hands the upstream parser an owned copy (fx-xddxinteg). The
shared binary64 runtime is extended with binary32 conversions/arithmetic,
preserving the upstream float fields and expressions. Transcendentals (the
driver calls `pow`, `sin` and `cos`) used the already vendored Bellard Tiny
Math Library until fx-xddxinteg round 2; they are now the newlib 4.5.0.20241231
fdlibm selection every DDX port shares (`third_party/newlib-xddx-math`,
`xddx/build.py` `libm()`), compiled into the private port object with the same
soft-float code generation. No new PLL or scaler mathematics is substituted for
upstream code.

## Kernel event adapter and allocation lifetime

The existing `sis_engine` remains the resource/3D owner record. Its `sis_io`
transport is retained for the already integrated Mesa owner; 2D and cursor
entry points dispatch through an event table installed by `sis/ddx.c` to the
DDX, and contain no chip recipes. The production 3D memory-enter/leave hooks
lend/reclaim the DDX while the presenter excludes desktop requests. Reclaim
invalidates upstream XAA queue-credit state. The DDX never becomes a second
resource owner.

The platform maps the declared VRAM aperture with framebuffer cache policy,
borrowing the presenter's frame and reserving the final 1 MiB for upstream
queue/cursor/scanline storage. The upstream layout must fit this reservation;
otherwise native admission fails. This does not increase or shrink a hardware
memory limit: the detected VRAM size is checked against the upstream result,
and the existing 3D heap ends before the reservation. VGA memory and both
legacy port ranges have their own claims. `kpages_alloc/free` back individual
X allocations with their exact service sizes, avoiding the small-heap request
limit and keeping these records out of the image BSS. All pages return at
successful close; an unproved engine stop retains the port and its leases.

The SiS source audit additionally requires host-bridge writes: `init.c`
`SiS_SetCRT1FIFO_630` writes arbitration at 50h/A0h on 540/630/730;
`SiS_Handle760` writes bytes 7Eh/8Dh and MIO+85h only for combined UMA/LFB.
The optional shared catalogue service therefore accepts checked PCI writes;
the SiS platform permits only those upstream RMW fields on its enumerated
SiS host bridge and claims the MIO byte if present. GPU BAR/decode writes
remain unavailable. These are catalogue writes, separate from the unchanged refusal of GPU decode/BAR writes.

Upstream `SiS_SetCRT1FIFO_630` initializes `queuedata` only for graphics modes,
but uses it unconditionally in text-mode restore. A compilation view selects
the same upstream FQBQ table before that branch; no register sequence is
invented. The non-DRI compilation view also guards `loadDRI = TRUE` with
`SISDRI`: without the X DRI extension upstream otherwise carves an unused
8 MiB X/DRI split on a 16 MiB 300 model and places scanline buffers there.
The independent CiukiOS Mesa owner keeps its inventory-derived heap.

## DOS mode-provider transaction

The display registry exposes the four existing native DOS VBE tuples (640x480
and 800x600 at 8/16 bpp) through the DDX. Preflight is read-only and requires
this boot's admitted SiS owner. Begin runs only after the presenter's frame
lease is QUIESCING; it acquires the same resources, enters the DDX mode and
borrows the stopped frame. Set-mode executes SwitchMode or closes/reopens a
layout as the shared server requires. End executes LeaveVT/CloseScreen and
revokes every alias before the existing firmware desktop recovery. Other
DOS tuples use the existing VESA/software fallback. The optional Win32
publish promotion is not advertised by this provider.

Monitor validation must honor the ranges the DDX derives from EDID/bridge
policy. The shared native validator therefore follows server 1.7.7
`hw/xfree86/common/xf86Mode.c:xf86CheckModeForMonitor` (1% sync tolerance,
interlace/doublescan/VScan refresh, reduced blanking and maximum pixel clock),
plus the optional platform `timing_allowed` veto. An unset range supplies no
invented monitor limit. Unit coverage must reject out-of-range timings.

The kernel retrace callback must distinguish the upstream void wait's early
exit from an observed retrace. `sis_port_wait_vblank` uses shared wait
supervision: no supervised status reads means unavailable, an expired time
budget or the upstream 65,536-read watchdog means timeout. Neither result
quarantines the drawing engine. The original wait routine is unchanged.

## 3D session entries (fx-sis315, fx-sis315win)

The SiS 315/330 3D session appends to the DDX's own VRAM command queue through two port entries,
`sis_port_queue3d` (verified 3D streams) and `sis_port_copy3d` (the window present and the swap: upstream's EXA copy
sequence of `sis310_accel.c`, `SiSPrepareCopy`/`SiSCopy`, between two video-memory surfaces). Both use the release's
SISVRAMQ macros and shared write pointer and leave the queue's setup (`sis_driver.c SiSEnableTurboQueue`) as the driver
made it; see `third_party/xf86-video-sis-0.12.0/PATCHES.md` and `docs/design/gpu-historical-ports.md` "fx-sis315win".
