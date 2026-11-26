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
  EXA and X DRI components. The native profile defaults to XAA and builds
  the EXA alternative (`AccelMethod=EXA`). X DRI registration still requires
  the shared owner-backed services listed below. The existing CiukiOS
  Mesa/DRM boundary remains the sole DMA/framebuffer owner.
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
snapshot for recovery. The accepted 640x480 indexed tuple also supports a
Win32 lease with temporary register-only palette/retrace access, as specified
in the unified-server continuation below.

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
configurations. This port builds the complete common/XAA/EXA configuration.
X DRI registration still requires a shared DRI1 screen/context/SAREA/visual
and libdrm FD adapter to the existing CiukiOS Mesa/DRM owner, which must
remain unique. That owner alone does not supply the registration API.
The shared EXA screen-pixmap services now
support the alternative's solid/copy/sync path; full pixmap migration and
Render dispatch remain shared-server prerequisites for those operations.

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

## Continuation on the unified server

The shared server now provides the pinned EXA ABI and synchronous scanout
pixmap solid/copy/sync dispatch (`xddx/exa.c`, `server.c`). Build the complete
optional `mga_exa.c` alongside XAA, retaining upstream's XAA default and
`AccelMethod=EXA` selection. Reuse those shared services without embedding
server code in this port. Exercise both choices through the original mode,
fill/copy, cursor, DPMS, VT and cleanup paths. EXA Render registration is
not an OS Render dispatcher or a pixmap migration implementation; those
shared capabilities remain prerequisites for exposing those operations.

Generation failure and normal CloseScreen must retire the selected EXA
record exactly once, including re-entry and mapping rebinding. Handback
continues only after the existing owner proves all WARP/DMA idle; neither
EXA compilation nor X DRI source registration grants a second engine owner.
`mga_dri.c` still needs the complete shared X DRI/libdrm registration and
owner-backed map/buffer/IRQ services: the current `xddx/dri1.c` lifecycle
helper is not that interface. Do not supply successful placeholder calls.

For an indexed Win32 lease, use the same retained upstream mode transaction
as RGB565. Palette updates must call the upstream LoadPalette while temporary
register claims are active, with no framebuffer remap or engine sync. The
lease's vblank service must observe an actual transition into retrace, with
both a time and a poll bound; stopped or wedged scanout returns an error.
Every temporary alias is withdrawn and its resource claim released before
returning. A failed release is retained for retry by provider end. Invalid
entry ranges or an inactive/wrong-depth lease cannot touch hardware. These
callbacks use the existing private display-provider interface, not a new ABI.

The primary-source basis remains the exact release `src/Makefile.am`,
`mga_exa.c`, `mga_driver.c` (acceleration selection and CloseScreen),
`mga_dacG.c` (MGAGLoadPalette/its deferred callback) and `mga_driver.c`
(MGAAdjustFrame's out-of/into-retrace wait at 0x1FDA), the
[X.Org lifecycle design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
and the [MGA manual](https://xorg.freedesktop.org/archive/X11R7.0/doc/html/mga.4.html).
The manual explicitly distinguishes open G450/G550 second-head support
from HAL-dependent G400 paths. Independent heads still need a shared entity
and OS output-selection/VRAM-lease contract; cached layouts are not heads.
Measure the port-only and shared-server object sizes under canonical target
flags and GC roots; report these separately from whole-image headroom.

EXA's native offscreen service is a resident, locked-only byte allocator in
the driver's `[offScreenBase, memorySize)` interval. It preserves arbitrary
positive alignment (including 192), non-overlap, OOM refusal and upstream's
explicit-free rule (no save callback); teardown invokes save before removing
each remaining area. Unlocked/migratable pixmaps are refused until shared
EXA migration exists. This covers MGA's Xv allocation call, which requests
locked storage; it does not introduce Xv dispatch. The reference is pinned
server `exa/exa_offscreen.c`, allocation/free/swap-out contracts. MGA EXA's
busy wait uses byte `Status+2` bit 0, the same drawing-engine bit as its
original dword bit 16, so the existing bounded engine supervisor handles it
without changing cursor retrace polling of the status dword.


## Continuation round 3: platform rejection and teardown

Before acquiring VGA claims or changing the current owner, native startup
must validate its transport callbacks, framebuffer format, byte pitch,
visible extent, cursor reservation and upstream mode limits. The accepted
packed formats are those used by the pinned `mga_dacG.c:MGAGInit` and shared
server's depth/weight setup: indexed 8, RGB555/RGB565 and BGR byte ordering
for packed 24/32-bit scanout. Unsupported layouts return EOPNOTSUPP without
hardware writes, allocations or owner changes. In particular bpp values
below 8 must never reach a bytes-per-pixel division. A retained publication
still rejects identity/layout mismatches before modifying its saved state.

Hardware cursor colors are RGB values, as in upstream
`mga_dacG.c:MGAGSetCursorColors` and X.Org's cursor recoloring contract.
An indexed framebuffer pixel is a palette index, not an RGB bitfield. The
native indexed owner must provide `accel_cursor.exact_rgb`; otherwise cursor
setup returns EOPNOTSUPP before hiding or rewriting the existing cursor.
It must not divide by the indexed framebuffer's zero RGB masks. Exact RGB
continues to work while the existing WARP owner has pending DMA, without
engine synchronization.

The unified server's `xddx_destroy` is a checked operation. Propagate its
error through the private MGA wrapper and retain the platform port pointer
and resource guards until destruction succeeds. After LeaveVT, disable
drawing even when a later close proof refuses destruction; a retry also
handles an already closed server without repeating LeaveVT. Test refused
release and retry against the actual server lifecycle, as well as malformed layouts
against the real platform fixture. These are platform changes only; no
upstream chip sequence, public ABI or second WARP authority is introduced.

## Continuation round 4: partial detach and resource retries

The [X.Org VT lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
withdraws normal drawing access before disabling I/O. The pinned driver's
`MGALeaveVT` and `MGACloseScreen` restore while they still own that access.
CiukiOS's retained publication must obey the same ordering even when
`registry_release` refuses a claim: after detach begins, clear the native
engine's active/shape flags before revoking aliases. Keep the restore hook,
port and unreleased claims for the existing stop/end retry, but reject all
drawing, cursor and DPMS requests while detached.
The retained WARP return hook must also refuse an inactive/detached owner;
retaining a cleanup hook does not permit engine reinitialization through
stale mappings. Inactive synchronization uses the existing platform idle
proof against the caller's still-owned register lease, as quarantine does,
rather than entering a closed or dormant X server screen.

Neither a fresh start nor a retained reattachment may adopt leftover VGA
aliases or claims. Reject startup with EBUSY before changing the caller,
owner, mappings or hardware; the previous stop or provider end must finish
its checked release first. A QUIESCING or merely CLAIMED resource is not an
ACTIVE lease. Test every VGA claim, activation and map failure, each
partial-release position, rejected reattachment, and successful cleanup and
reattachment with the original desktop snapshot. The registry semantics
are `core/registry.c:registry_activate/registry_quiesce/registry_release`;
no register programming or shared-server interface changes are needed.

## Continuation round 5: provider transaction authority

The [X.Org VT lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
restores the saved screen while the old owner still controls its resources
(`mga_driver.c:MGALeaveVT/MGACloseScreen`). The display service calls native
prepare before stopping the desktop, and end only after stopping the
application (`core/display.c`). A refused end while the published application
is still attached must leave mode, indexed DAC metadata, mappings and claims
unchanged. It cannot invalidate a lease that it has refused to take back.

After end has begun cleanup, a remaining mode register/cursor claim or alias
and a retained provider screen keep the original framebuffer/PCI authority.
Prepare and begin must refuse a new transaction until end completes its
checked release, including a failure before ScreenInit. Retained application
reattachment must also refuse a palette callback's unreleased register claim.
Prepare may still
run against the ordinary active desktop before its stop. Test every provider
claim/activation/map failure, partial mode-claim releases, unchanged state on
refused requests and recovery through end. Mode switching requires a live
native transaction; framebuffer uploads also require the borrowed lease's
original generation, range and QUIESCING state. Losing that authority must
refuse uploads before touching pixels. These are private platform guards;
the upstream sequences and shared/public interfaces stay unchanged.

## Continuation round 6: monochrome transfer service

The pinned `mga_storm.c:680-713,1726-1845` registers an MSB-first screen-
origin pattern and LSB-first, dword-padded scanline color expansion on
little-endian hosts. Its direct scanline buffer is the MMIO ILOAD aperture;
wide scanlines use RAM scratch followed by `XAAMoveDWORDS`, with upstream
FIFO chunking and split blits at `MaxBlitDWORDS`. The shared server must
distinguish device buffers from RAM in both single- and multi-aperture
profiles and issue device transfers through its checked 32-bit MMIO
service. RAM scratch still takes ordinary byte writes. `XAAMoveDWORDS`
must use that same device service; no register sequence, FIFO accounting,
source bit order or chunk size is changed. This follows the release's XAA
callback contract and the [X.Org offscreen/driver design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).

Host evidence compares every framebuffer byte with a software oracle after
unrotated patterns and narrow/wide scanline uploads, including partial-byte
tails, stride padding, direct/indirect FIFO paths, split blits and rebound
MMIO mappings. EXA must explicitly refuse primitives it does not register.
The model observes the original driver's launch, clip, pattern and ILOAD
writes; it must not synthesize uploads outside those writes. This closes
native monochrome transport evidence, not the shared DRI1/output services.

## Continuation round 7: scanline image uploads

The pinned MGA `mga_storm.c:743-763,1853-1926` registers scanline image
writes, with `NO_GXCOPY`, dword padding and RAM scratch, followed by the
driver's FIFO-sized ILOAD chunks. The shared native `xddx_image` service
must dispatch these callbacks when no direct image-write callback exists.
Follow the pinned X server 1.7.7 `xaa/xaaImage.c:XAAWritePixmapScanline`
ordering: setup, rectangle, fill the selected buffer, scanline callback,
rotate the buffer index and synchronize. Read the buffer pointer again on
each row; the driver may change it. Stage unaligned sources bytewise with
zero dword padding, without reading beyond the final source pixel. Respect
the selected callback family's raster-operation restrictions before any
driver call. Device staging uses the existing checked dword service; RAM
staging uses ordinary writes. No chip sequence or upstream source changes
are required. This is native upload dispatch, not X GC/pixmap migration.

Host evidence must observe the driver's actual color ILOAD stream and
compare the complete visible framebuffer with an independent raster-op
oracle across all accepted depths, unaligned sources, row/tail padding,
multiple scanlines, FIFO chunks and rebound mappings. Rejected copy uploads
must leave registers and pixels untouched. This follows the release's XAA
contract and [X.Org offscreen/driver design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).

## Continuation round 8: EXA image uploads

Native image requests on a resident EXA screen pixmap dispatch its registered
`UploadToScreen` only for GXcopy, with checked bounds, signed pitch and source
span arithmetic, then synchronize. A refused callback returns unsupported;
a latched transport fault takes precedence. This adds no migration or GC
dispatch. The pinned X server 1.7.7 EXA upload contract takes packed pixels,
a byte stride and returns Bool; native callers need no readable row padding.

The pristine MGA 2.0.1 `mga_exa.c:mgaUploadToScreen` assumes an ILOAD BAR
and reads a whole padded dword from the source tail. In this port that BAR
is absent by design. Its generated view must retain the complete upstream
setup/launch/mark sequence, and replace only the transfer loop with checked
32-bit writes through `ColorExpandBase` (the driver's MMIO fallback).
Use the driver's FIFO-sized chunks and WAITFIFO ordering from pinned
`mga_storm.c:mgaSubsequentImageWriteScanline`, restarting the aperture offset
at each chunk. Assemble each dword from available source bytes and zero the
tail; never dereference ILOADBase or read caller padding. The existing
shared MMIO supervisor bounds FIFO waits. Refuse a failed setup or FIFO wait
before transferring bytes, and return immediately on a failed device write.
No new register programming, public ABI, memory limit or DMA owner is added.

Host evidence must compare every visible framebuffer byte for GXcopy on
all existing XAA/EXA family/depth fixtures, including unaligned narrow and
wide rows, final-row redzones, FIFO chunks and rebound mappings. Shared
dispatch tests must cover missing/refused callbacks, raster-op rejection,
pitch/bounds/state validation and fault propagation before synchronization.
Source pin: [MGA 2.0.1](https://www.x.org/releases/individual/driver/xf86-video-mga-2.0.1.tar.xz);
the [X.Org design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
supplies lifecycle context; the pinned 1.7.7 source defines this ABI.
