# Cirrus DDX port (fx-ddxcirrus)

## Contract and primary sources

The display owner is the complete **xf86-video-cirrus 1.5.3** DDX, on the
shared native xddx server profile. The upstream common, Alpine and Laguna
translation units in `src/Makefile.am` are compiled together; chip selection
uses `CIRPciChipsets` and the driver's own `CIRProbe`, `AlpProbe` and
`LgProbe`. GD5446 has no 3D engine. This port publishes no hardware 3D
capability and does not invent a Mesa/DRM handback for that chip.

Primary inputs researched before implementation:

* [X.Org release archive](https://www.x.org/releases/individual/driver/xf86-video-cirrus-1.5.3.tar.bz2),
  expected SHA-256 `edc87b20a55259126b5239b5c1ef913419eab7ded0ed12ae9ae989460d7351ab`.
  The [release index](https://xorg.freedesktop.org/archive/individual/driver/)
  identifies this exact release. Source inspection initially used the
  [upstream release tag mirror](https://github.com/X11Libre/xf86-video-cirrus/tree/xf86-video-cirrus-1.5.3);
  the complete distribution is now imported from the hash-verified archive,
  with all driver C/header bytes compared against that tag before import.
* `cir_driver.c`, `alp_driver.c`, `lg_driver.c`, `alp_xaa.c`, `alp_xaam.c`,
  `lg_xaa.c`, the hardware cursor and I2C files: register programming,
  memory detection, panel probing, mode clocks, DPMS and saved-state VT
  restoration remain upstream's. Both PIO and MMIO XAA are retained.
* [xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
  fixes the server ABI. Missing services belong in xddx once, without a
  Cirrus-specific copy of server vocabulary.
* [QEMU v9.2.0 cirrus_vga.c](https://github.com/qemu/qemu/blob/v9.2.0/hw/display/cirrus_vga.c):
  GD5446 register masks, sequencer memory straps, VGA MMIO aliases,
  hidden DAC access, blitter start/reset and cursor address encoding define
  the host replay model. A model pass is not guest or board qualification.
* Windows 98 Resource Kit, `wrkc24_3.htm`, “Display Driver Overview” and
  monitor power management (read-only local book): shared software drawing
  and generic display recovery after initialization failure stay outside
  the chip DDX. No book content is redistributed.

## Lifecycle and resources

One CiukiOS display registry owner supplies the PCI function, exclusive VGA
port leases, register aperture, framebuffer and legacy VGA mappings,
allocation, clock and delays. The DDX does not size BARs, enable bus
mastering or acquire another owner. Every mapped range must be within the
adopted PCI aperture or the explicit legacy VGA lease. Framebuffer mapping
must cover the detected VRAM because upstream accesses cursor and scratch
storage beyond the visible frame.

Start runs upstream Probe, PreInit and ScreenInit on the presenter's exact
geometry/depth/pitch. A boot attachment keeps firmware scanout; explicit
application modes run the complete upstream mode setter. LeaveVT restores
the saved VGA/extended state for firmware/DOS handoff. A changed layout
closes the previous generation. Stop hides the cursor and synchronizes
before LeaveVT and resource release. No framebuffer geometry is published
until the upstream mode and the platform's frame agree.

Acceleration goes through registered XAA callbacks, hardware cursor through
the driver's cursor callbacks, DPMS through the registered power callback.
Unsupported primitives return an error for the existing software path.
Alpine packed 24-bpp is preserved (including GD5446); supported pitches
come from upstream validation, never a power-of-two-only approximation.
Laguna's tile layout must agree with upstream's selected line-data record.
Laguna's upstream `EXPERIMENTAL` CRTC MMIO accessors remain enabled as in
the release; the model includes those byte-wide indexed aliases. The
shared XAA bridge honors `ONLY_LEFT_TO_RIGHT_BITBLT` with the original
server's rightmost-first strips for overlapping same-row copies
(`hw/xfree86/xaa/xaaCpyArea.c`, xorg-server 1.7.7).

All upstream waits are supervised at the shared access boundary, including
indexed graphics status and direct Laguna queue reads adapted to MMIO
services. A fault is latched within the shared budget. It prevents more
drawing and quarantines an engine whose idle state cannot be proved;
resource release must never turn a synthetic timeout answer into an idle
proof. PreInit/ScreenInit allocation or mapping refusal cleans up and leaves
the existing VESA/software fallback available. No new panic paths.

## Evidence and provenance

Keep pristine release source, COPYING, archive SHA-256, inventory hashes,
NOTICE and an exhaustive PATCHES.md under
`third_party/xf86-video-cirrus-1.5.3/`. Generated compilation views preserve
upstream programming; adaptations are exact-match and reproducible.

Host gates cover provenance, all selected source objects under kernel
flags, no FPU/SIMD, only `cirrus_port_*` exports, and a relocatable link with
all existing DDX ports. Sanitized models exercise real DDX sequences for
GD5446 QEMU register replay, modes and depth/pitch refusal, fill/copy,
cursor, DPMS, VT cycles and bounded failure. Platform tests cover leases,
ownership and fallback. Related xddx/display regressions run sequentially
at nice 19. LSan and i386 H1 are lead-only sandbox exclusions. QEMU,
canonical images and real-board/tester-log qualification remain lead gates.

Build completeness is checked against the pristine `src/Makefile.am`, not
just the port recipe's own list. Every upstream C source must appear once
in the compiled source set, as either its pristine file or its documented
generated view; every listed header must exist in the imported inventory.
The gate also checks that the imported source directory contains no omitted
C source. This is independent of the release-archive admission gate.

## Shared native monitor capability

The Cirrus port enables the shared upstream 1.7.7 I2C, DDC transport, EDID
parser and EDID mode conversion (including DMT, CVT/GTF and monitor quirks)
through its registered `struct xddx_hooks` callbacks `driver_i2c`/`driver_ddc`
(fx-xddxinteg; the lane first used a build flag `XDDX_NATIVE_DDC` and a
Cirrus-only `xddx/monitor.c`, now the single shared modules). Other recipes keep their current profile.
The shared server sets monitor properties and validates EDID sync/clock
ranges before a mode is selected. Server list/name utilities are compilation
views of the corresponding 1.7.7 functions, without the unrelated X config
file parser. Imported files and every compilation-view transformation are
listed in the common xorg-server PATCHES.md. The native service has no X
signals or X property clients; bus registrations are discarded before a
screen's allocation owner is freed.

## Verification after server unification

The host register replay and production-owner fixture compile the Cirrus
sources with the port's configuration and the single server source set
with `xddx/build.py:SERVER_DEFINES`/`server_includes`. No Cirrus configuration
header reaches the server. The fixture uses the server's configuration
when inspecting server records; original driver configuration remains
unchanged. This tests the same RENDER/PANORAMIX layouts as integration.

The target gate uses `scripts/build_kernel.py:ddx_port_objects` and
`xddx_server_objects`, then the shared `link_ports` operation. It checks
each server symbol has one definition, driver and server external symbols
do not overlap, only `cirrus_port_*` escapes, all other unresolved symbols
are on the shared platform allowlist, and the result has no FPU/SIMD.
It prints text/data/bss sizes for the driver alone, its kernel glue and
the port linked with the common server. These are object measurements,
not an estimate of canonical-image boot-map headroom.

Release provenance is a required host assertion, with no missing-archive
skip: the original tarball must match its pinned SHA-256, its complete
regular-file inventory must match `UPSTREAM.json`/`SHA256SUMS`, and each
imported file must equal the archive bytes. Generated views remain outside
that pristine inventory and are checked separately.

## Kernel reservation and display transactions

The production adapter requires the boot record's measured VRAM extent;
it does not infer aperture size from the visible frame or write PCI BARs.
It rejects RAM/kernel overlap, maps all VRAM with the presenter's cache
policy and leases only the tail beyond the presenter's existing resource.
Alpine register space is 4 KiB, Laguna 16 KiB; the VGA legacy window is
64 KiB. Separate color/mono VGA port leases avoid the parallel-port gap.

Before opening the DDX the adapter reserves 2 MiB of NORMAL pages. The
fragmentation-tested allocator returns them after its final allocation is
freed, including refused initialization. Unified-server host measurements
are 216,880 bytes for a 640x480 generation, 219,600 for the 1024x768x24 boot
frame and 1,140,240 while cycling six cached layouts plus eviction. The reservation
includes allocator metadata and margin beyond that observed peak; it is
not a change to a system memory limit. Reservation refusal returns before
hardware access. Available/reserved RAM on physical target profiles remains
a hardware qualification measurement; host peaks do not stand in for it.

Application/DOS mode transactions borrow the display service's quiescing
framebuffer lease, use upstream EnterVT/ModeInit and LeaveVT, and restore
the firmware state before returning that lease. Layout/cache teardown
clears cursor/XAA registrations before freeing a screen. A timeout retains
unsafe mappings and quarantined ownership rather than claiming idle. The
adapter preserves the existing durable acceleration-attempt marker and
the activation pixel probe.

## Loadable module CIRRUS.CKM (fx-xddxinteg round 4, 2026-11-25)

The DDX is fx-kmod's first loadable module (`docs/design/kernel-modules.md`
KM1 and section 11). `CIRRUS.CKM` links `driver.c`, `ddx.c`, `module.c` and
the combined port object of `build.py`; none of them is in `VMM.ELF`.

- `module.c` declares the provider exactly as `driver.c`: id `cirrus`, name
  `Cirrus Logic GD54xx (X.Org DDX)`, attempt leaf `accel.cfg`, provider BAR 0,
  no 3D mask, and the thirteen IDs of `matches[]` in order. The Laguna
  GD5462 (0x00d0), GD5464 (0x00d4) and GD5464BD (0x00d5) records name
  framebuffer BAR 1 (`CKM_PCI_ID_BAR`), as `frame_bar` and upstream
  `lg_driver.c` 492-499 do; the GD5465 (0x00d6) keeps BAR 0. The registry's
  stub nominates a Laguna board from that record before the load, and the
  class verify proves `framebuffer_bar_for` agrees after it.
- The three kernel MMIO windows are reserved once per load (with the
  capacity each was reserved with) and reused across starts and mode
  transactions. The module's `exit`, `cirrus_module_exit`, gives them back
  with `vmm_release_mmio` once every alias is revoked, so unloading and
  reloading the module does not grow the MMIO region.
- `stop` never returns a transient result: an engine fault or a failed
  LeaveVT is settled (`-EIO`, `-ETIMEDOUT`), which the display hand-back
  treats as the point of no return.

The official release archive is imported and verified. All 42 distribution
files are byte-exact to that archive; every driver C/header also matches
the earlier release-tag inventory. The source admission gate is mandatory
and runs alongside the unified-server host models. Lead-side LSan/i386,
canonical-image, guest and board qualification remain separate evidence.
