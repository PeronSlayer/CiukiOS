# Rage 128 DDX port (fx-ddxr128)

The display owner is to run the complete xf86-video-r128 6.12.1 DDX through
xddx, replacing the earlier donor 2D engine. The existing Mesa/DRM CCE owner
retains its transport, verifier and display exclusion contract. No new public
ABI, panic path, PCI configuration writes or independent display owner.

## Research and decisions before implementation

* [Official X.Org release index](https://www.x.org/releases/individual/driver/)
  lists the pinned 6.12.1 archive (2022-12-04). Its exact cached tar.xz has
  SHA-256 `7d023c2b171f1664e43d12a1d21674079d8065536f82bb95b448bfce4981c741`.
  Retain the complete release and COPYING, compile the eight unconditional
  `src/Makefile.am` units with XAA. EXA and the X-server DRI extension are
  configure-time alternatives; CiukiOS Mesa uses its existing kernel owner.
* [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
  driver interface and VT switching: PreInit, ScreenInit, SwitchMode,
  EnterVT/LeaveVT and CloseScreen remain upstream entry points. The driver
  uses RandR 1.2 CRTC/output callbacks even for one desktop. Extend xddx's
  shared server service implementation, rather than cutting out those paths
  or implementing a card-specific replacement mode engine.
* The release's `r128_crtc.c`, `r128_output.c`, `r128_driver.c` and
  `r128_cursor.c` define PLL/DDA programming, BIOS panels, GPIO DDC, DPMS,
  cursor allocation and saved-state restore. The xorg-server 1.7.7
  `xf86Crtc.h`, `xf86Crtc.c`, `xf86RandR12.c` and I2C interfaces define the
  callback ordering. Keep chip programming in those upstream DDX units.
* [Linux r128 CCE](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/r128?h=v6.1.100)
  and the existing `mesa_cce.c`/`mesa_platform.c` own CCE state. Drain that
  owner before DDX reset/restore; restore DDX 2D state on return. Do not
  enable the DDX's unrelated X DRI server transport.

## Contract

One display and one firmware handoff, with bounded register access through
xddx services. Status waits include GUI FIFO/idle, pixel-cache flush, PLL
atomic update and retrace. A timeout latches a fault and suppresses further
hardware accesses; never retry forever or release leases without idle proof.
The firmware frame must remain valid at boot; explicit application modes
use upstream CRTC/output mode_set callbacks. Cursor and offscreen storage
must fit independently leased VRAM and must not overlap the Mesa heap.

Host admission must exercise the actual DDX against fake MMIO/PLL/VGA/BIOS:
PCI rejection, normal and failed mode setup, cursor, XAA fill/copy/pattern,
DPMS, repeated VT cycles, timeout suppression and cleanup. Target compile,
undefined-symbol and duplicate-symbol audits cover all shared ports. Real
DDC, panels, analogue timing, CCE coexistence, DOS and firmware restoration
still require the lead's device/board evidence. No image qualification is
claimed by host checks.

## Implementation shape and boundaries

`rage128/driver.c` retains PCI ownership, activation markers and generation
checks. It leases BAR2 registers, VGA ports/font aperture and a 16 KiB VRAM
tail. The DDX receives a synthetic framebuffer base whose only dereferenceable
part is that tail (the established tdfx mapping convention). The shared fb
service only registers scanout; X clients cannot request pixmaps or Xv video.
The cursor allocator uses complete-pitch rows inside the tail; the existing
Mesa heap ends at its start. fx-e500cursor round 2: after start, on every
image upload and in a DOS mode lease the glue checks the port's own images
(`r128_port_info.cursor_image`, `cursor_bytes`: `cursor_offset + c * 1 KiB`
per CRTC, stored at `info->FB + cursor_offset + fbOffset`) against the mapped
tail; a mismatch is refused with a `[rage128] cursor refused` record (written
after the presenter's exclusion) and the port restarts with upstream's
Option "SWcursor", whose framebuffer base is a reserved, never-mapped window
(`drivers/video/aperture_trap.h`). Normal pages back a 256 KiB first-fit allocation
arena while the DDX is open, returned when its final allocation is freed.

`rage128/ddx.c` maps presenter events onto r128_port_* and validates the
framebuffer generation before hardware requests. Activation checks the running
primary CRTC's geometry, pixel format, pitch, linear offset and cursor-off
state, retains its timings, and runs upstream ScreenInit/engine initialization.
The mode provider advertises the existing DOS legacy tuples; other requests
continue to VESA. Application modes run upstream CRTC/output callbacks;
LeaveVT/CloseScreen restore saved firmware state. A published application
frame keeps the same DDX generation while the presenter's leases transfer.

CCE initialization and every submission preserve the existing register
save/restore set. Once CCE has stopped and that set is restored, the optional
private `ddx_reclaim` callback invalidates the DDX FIFO credit cache and runs
its own idle sequence. Existing presenter exclusion and CCE teardown before
LeaveVT remain. This is not an expansion of AGP/IRQ/flip admission.

Amendment (fx-xddxinteg round 2, 2026-11-25). With fx-legacydrm round 4 the
Mesa owner may keep the CCE running between requests (the retained claim);
the reclaim also runs when that claim is released (A2) and after a power
resume, both after the register set is restored. The DDX owner's
`accel_ops` gain what the native owner (`engine.c`) has: `set_pause`,
`wait_vblank` (upstream `R128WaitForVerticalSync` through
`r128_port_wait_vblank`, bounded as a retrace wait), `panic_home`
(`r128_engine_panic_home`: CCE micro-engine stopped, CRTC_OFFSET_CNTL and
CRTC_OFFSET 0, register writes only) and `power`. xf86-video-r128 6.12.1
registers no `PMEvent`, so the X server's power path (xorg-server 1.7.7
`hw/xfree86/common/xf86PM.c` `suspend`/`resume`) is LeaveVT and EnterVT;
R128LeaveVT stops the CCE before `R128Restore` and R128EnterVT starts it
after the mode. The DDX owner's suspend therefore idles the engine, suspends
the Mesa client (`r128_mesa_owner_power(false)`; a page-flipping client
refuses with nothing touched), hides the cursor and runs LeaveVT; its resume
re-attaches to the scanout the firmware restored (`r128_port_attach`, the
same read-only proof as the owner's start), then resumes the client. A
failed resume is the owner's loss. Host evidence: `r128_ddx_test.c`
`binding` (order, port states, refusal, a resume whose restored scanout
differs) and `mesa_r128_platform_test.c` (reclaim counts).

The shared service adds pristine X server I2C, EDID parsing, EDID mode/quirk,
CVT and GTF code. It implements CRTC/output dispatch once in xddx and adds a
fallback from DGA hooks to XAA hooks for DDXs without DGA acceleration wrappers.
Binary32 arithmetic/conversions and nearest/even rint are integer-backed on
i686. The default single desktop is mirrored across connected outputs using
the upstream possible_crtcs masks; no second independent desktop or rotation
API is exposed. The pristine DDC module supplies checksum validation, retries and E-EDID
segment reads; output mode probing requests the complete EDID. Its extension
allocation has a generated failure guard. The GPIO EEPROM host model verifies
both the base block and an extension through the upstream I2C engine.

The Windows 98 Resource Kit, chapter 24 troubleshooting (`wrkc24_4.htm`,
read-only local extraction), corroborates retaining a generic VGA/display
fallback after vendor initialization errors. No Resource Kit text or media
is included in the port.

See `third_party/xf86-video-r128-6.12.1/PATCHES.md` for every source adaptation.


The platform retains the presenter's exact pitch in the driver's existing
8-pixel pitch units instead of its default 64-pixel rounding. This matters for
800-pixel legacy modes and firmware modes; every accelerator/CRTC calculation
still uses upstream's displayWidth. A layout change starts a fresh DDX server
configuration after LeaveVT, so the 256 KiB arena need not retain six cached
PreInit records and font copies. The host model exercises 640/800 at 8/16 bpp
in one mode transaction. These are platform layout/lifetime policies, listed
in PATCHES.md, not alternative register algorithms.


The Mobility host fixture supplies a bounded fake ATI panel/PLL BIOS and runs
kept attachment, DPMS, explicit panel modes and restore. Kept configuration
uses the saved CRTC enable mask, so cursor/DPMS cannot enable a firmware-disabled
secondary head. Invalid BIOS table pointers are refused through the checked
reader and PLL/setup propagation. See [host validation](../validation/fx-ddxr128.md).

The native cursor and DPMS callbacks obey the same generation exclusion as
drawing: a stale lease quarantines the engine and withdraws CPU access proof
before entering the DDX. Invalid/unsupported requests alone do not quarantine.
The R128 opt-in to latched-fault suppression also covers cursor VRAM uploads,
not only MMIO: the shared cursor service rejects the request before copying
into the mapped tail. Other DDXs retain their independent cursor policy.
Mode requests validate format and pitch before changing the active transaction.
These are platform ownership guards; upstream cursor/DPMS sequences stay intact.
