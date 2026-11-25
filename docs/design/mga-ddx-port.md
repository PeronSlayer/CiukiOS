# Matrox G-series DDX port (fx-ddxmga)

The written directive selects the complete xf86-video-mga 2.0.1 driver on
the shared `xddx` native server profile. Register programming belongs to
upstream; the platform supplies resource leases, memory, time, PCI access
and display ownership. The existing Mesa 7.11.2 / Linux MGA WARP owner
remains the sole 3D owner. No userspace ABI is added.

## Primary sources and decisions

- [X.Org release archive](https://www.x.org/releases/individual/driver/xf86-video-mga-2.0.1.tar.xz),
  SHA-256 `27a33b70837965bb4a5f27fd260be085ca5bba837a4e62907f093c2f205603ab`.
  `src/Makefile.am` names the complete common driver, XAA arc and optional
  EXA and X DRI components. The native profile uses XAA, as the existing
  ports do. X DRI registration is replaced by the existing CiukiOS Mesa/DRM
  boundary; it must never create a second DMA or framebuffer owner.
- [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
  describes PreInit, ScreenInit, SwitchMode, EnterVT, LeaveVT and CloseScreen.
  Exact server types follow the pinned 1.7.7 archive in the shared layer.
  MGA retains its own DAC, BIOS/PInS, mode, cursor, output and DPMS routines.
- MGA `mga_storm.c` supplies XAA engine initialization and drawing, including
  the directional copy and FIFO waits. `mga_dacG.c`, `mga_g450pll.c`,
  `mga_dh.c` and `mga_bios.c` supply G200/G400/G450/G550 clocks and outputs.
  The platform must supervise waits rather than invent clock recipes.
- [Linux stable 6.1.100 MGA module](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/mga?h=v6.1.100)
  and the existing `matrox/mesa_drm.c` provide WARP/DMA ownership. A handback
  must prove primary, secondary and WARP DMA idle before restoring XAA's
  engine state; a 2D-only idle indication is insufficient.
- Windows 98 Resource Kit chapter 24, “Display Driver Overview”, local
  read-only `build/rskt/wrkc24_3.htm`, describes common DIB drawing and a
  generic display fallback on driver initialization failure. CiukiOS keeps
  its software/VESA recovery policy outside the chip driver. This text is
  not an X server ABI specification.

## Resource and failure contract

Bind only the POSTed primary G-series PCI owner (102b:0520, 0521, 0525,
2527). BAR0 is framebuffer, BAR1 registers, BAR2 the optional ILOAD alias.
Mapping sizes and reported VRAM must come from the platform inventory;
the port must not destructively discover RAM behind the presenter's back.
Cursor storage must be disjoint from the visible framebuffer and the 3D
heap. Modes must fit that layout and pass the monitor policy.

The server and driver share one platform allocation domain. Driver and
server symbols are localized in one relocatable object except `mga_port_*`.
Every compilation-view change is exact-match, reproducible and enumerated
in `third_party/xf86-video-mga-2.0.1/PATCHES.md`; upstream files and archive
remain byte-for-byte intact.

Initialization failure returns an error to the display manager. A timeout
latches the first fault; the platform quarantines further submissions and retains
resource guards until the existing idle proof succeeds. No new panic path,
image variant or independent hardware owner is allowed.

## Evidence

Host gates verify archive provenance, compilation views, driver sequences
against fake MMIO/VGA/DAC state, modes, cursor, accelerated drawing, DPMS,
VT cycles, failures and WARP handback; target gates compile under canonical
kernel flags, inspect undefined and external symbols and audit no FPU/SIMD.
Existing MGA/Mesa and shared xddx regression suites run sequentially.
LeakSanitizer and H1 are lead reruns outside the sandbox. No host model
qualifies real G200/G400/G450/G550 clocks, connectors or silicon: physical
board/tester logs remain required for each board and output configuration.

## DOS mode transaction

The four existing legacy tuples (640×480 / 800×600, indexed 8 or RGB565)
use the same upstream ScreenInit/SwitchMode/LeaveVT path. The display
transaction first stops the desktop owner and lends its quiescing 1 MiB
framebuffer lease. The MGA provider acquires register/cursor/VGA leases,
programs the tuple and supplies a temporary linear alias. End revokes that
alias, restores the saved desktop through LeaveVT and releases every lease.
For the existing RGB565 tuples the provider also publishes a native Win32
lease. Publication synchronizes and hides the cursor, revokes temporary
framebuffer/cursor/VGA/register aliases and releases all mode claims. The
upstream server records, including the desktop snapshot, remain dormant.
The production engine reacquires its own claims and rebinds the driver's
cached mapping pointers without another ScreenInit or mode save. Its stop
detaches again; provider end reacquires mode claims and calls LeaveVT to
restore the original desktop. A failed idle proof retains claims and the
snapshot for recovery. Indexed Win32 leases retain the firmware path until
their separate palette/retrace interface is qualified.

fx-xddxinteg: the shared `xf86ValidateModes` enforces the driver's pitch
increment, and upstream G-series MGA rounds pitches to 64 pixels at 8/24 bpp
and 32 at 16/32 bpp (`mga_dacG.c` Roundings, `MGAGetPitch`). The 800×600
indexed tuple (0x103, pitch 800) is therefore declined by
`mga_port_mode_valid` and keeps the firmware path; a refused switch leaves the
active mode intact. The other three tuples satisfy the rounding.

A release retry distinguishes CLAIMED, ACTIVE and already QUIESCING
resources. It never quiesces the same claim twice. If publication withdrew
only some aliases, end first finishes every partial release, then acquires
fresh ACTIVE claims before rebinding and restoring the desktop.

The private `mga_port_rebind` operation changes mappings only, while the
platform serializes requests and owns all three mappings again. It updates
the server mapping ledger, each live MGA screen's IOBase/FbBase/FbStart,
MMIO ILOAD pointer, vgaHW pointers and screen pixmap. It writes no register
and never replaces a saved mode. No drawing request is permitted between
detach and rebind.

## Upstream and shared-server boundaries

The release's Makefile selects XAA or EXA; they are alternative acceleration
configurations. This port builds the complete common/XAA configuration.
X DRI registration is supplied by the existing CiukiOS Mesa/DRM owner,
which must remain unique. Compiling the optional X DRI server path would
require a shared DRI1 screen/context/SAREA/visual and libdrm FD adapter,
not a second MGA DMA initializer. EXA would require a shared EXA pixmap and
Render service before selecting that alternative profile.

The [official MGA manual](https://xorg.freedesktop.org/archive/X11R7.0/doc/html/mga.4.html)
documents HAL-dependent outputs. The exact 2.0.1 `mga_driver.c` refuses
MergedFB without that proprietary HAL. Independent G450/G550 second-head
exposure also needs shared xddx physical-head/entity ownership and an OS
display/output selection API: the current screen slots represent cached
pixel layouts of one primary output. Preserve the upstream refusal and
the POSTed primary policy; never invent HAL behavior or treat a cached
layout as a second physical head.

## The DDX beside the Mesa client's retained DMA (fx-xddxinteg round 3)

fx-legacydrm round 6 keeps a Mesa G200/G400 client's primary DMA running
between its requests under a parked claim (`docs/design/mesa-drm-port.md`
L.8.1, L.12.2). The xf86-video-mga DDX is the 2D owner of the same engine.
The two share it the way the upstream X server and the MGA DRI1 module do:

- Upstream (xf86-video-mga 2.0.1 `mga_dri.c` 82-160, 184-195, 233-244;
  `mga_macros.h` 67-75): when the lock comes back from a 3D context,
  `MGADRISwapContext` clears `haveQuiescense`. The next XAA operation runs
  `CHECK_DMA_QUIESCENT`, i.e. `MGAGetQuiescence`: `MGAWaitForIdleDMA`
  (`DRM_MGA_FLUSH` with `DRM_LOCK_QUIESCENT | DRM_LOCK_FLUSH`, the kernel's
  `mga_do_wait_for_idle`), then the 2D register state (MACCESS, PITCH, PLNWT,
  colours, origins, OPMODE, clipper) and the cleared XAA caches.
- CiukiOS: fbdev refuses every 2D request while a 3D claim is held or
  parked, so the DDX never draws while the ring runs. The ring's release
  (`matrox3d_mesa_ring_end`: the display worker's poll after the hold,
  PRESENT, transfers, guards, open of another client, close, a pending mode
  change) proves the primary DMA idle, writes the 2D owner's register set back
  (`restore_state`, with which the synchronous paths and the PRESENT blit end
  too), and only then calls the DDX's return
  (`matrox_engine.ddx_restore`, `mga_port_restore`: `MGAStormSync`,
  `MGAStormEngineInit`). The DDX's return refuses while `dma_pending` is set.
  A failed idle proof is the owner's loss; the DDX is not called.
- The hardware cursor is the one DDX path that meets the running DMA: fbdev
  passes cursor requests through a parked claim (fx-hlcursor, fx-gldemo2).
  Upstream's cursor callbacks (`mga_dacG.c` `MGAGLoadCursorImage` 1945-1957,
  `MGAGSetCursorPosition` 1984-1998, Show/Hide/SetCursorColors) touch only
  STATUS's retrace bit, the DAC and the cursor's own VRAM. The X server calls
  them without `CHECK_DMA_QUIESCENT` or the XAA Sync. `matrox/ddx.c`'s
  cursor operations therefore end without the drawing-engine sync of the
  other operations (`cursor_result`). Before round 3 they synchronised the
  engine, which waited for the client's queued DMA and quarantined the owner
  at the DMA bound.

Evidence (host): `tests/host/mesa_mga_owner_test.c` (no DDX return while the
ring is parked; one after each release, inside the claim, with the channel
drained and the 2D owner's MACCESS/PITCH back; none after a failed idle
proof) and `tests/host/mga_ddx_platform_test.c` (cursor image, move, show
and off with the primary DMA running: no wait, `dma_pending` kept, no
quarantine, no drawing or setup register written, CURPOS programmed; the
DDX's return refused until the idle proof). A real G200/G400 board is still
required.
