# OpenChrome 0.6.0 DDX platform contract

The fx-ddxchrome directive pins the complete
[xf86-video-openchrome 0.6.0 release](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2).
Archive SHA-256: `da2975c6379358de52c1257710c67eb59139a7f0a1cd28d00cc64cc3e1c02f75`.
The archive and its unmodified extraction are kept together under
`third_party/xf86-video-openchrome-0.6.0/`. Its source Makefile selects
EXA (H2 and H6), two UMS CRTCs, analog, flat panel, TMDS and TV outputs,
I2C/DDC, memory management and video overlays. Unlike the older donor,
0.6.0 has no XAA backend. Compiling an older XAA donor is not this port.

The [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
defines the PreInit, ScreenInit, mode, EnterVT, LeaveVT and CloseScreen events.
Exact interfaces follow the pinned xorg-server 1.7.7 source, particularly
`hw/xfree86/modes/xf86Crtc.h`, `xf86Crtc.c`, `xf86Cursors.c`, `xf86RandR12.c`
and `exa/exa.h`. Missing server facilities belong in the shared xddx layer,
never in a VIA-specific imitation of the X server.

The local Windows 98 Resource Kit `wrkc24_3.htm`, Display Driver Overview,
describes shared DIB drawing, device acceleration and generic display recovery
when initialization fails. It supports the existing single-owner and fallback
policy; it does not specify X.Org interfaces. No private book text is copied.

## Required services and lifetime

The native xddx service contract supplies checked resource mappings, port I/O,
allocation and monotonic wait supervision. OpenChrome additionally needs
RandR CRTC/output registration and mode selection; EXA registration and screen
pixmap dispatch; real I2C transactions and EDID interpretation; PCI reads of
the northbridge and memory-controller function for UMA sizing. Those services
must retain 1.7.7 semantics and be tested independently of register programming.
PCI configuration writes and KMS ownership are not implied by a UMS DDX port.
Failed or absent services must return failure before admission, with the VESA
owner and software rendering available. There are no new panic paths.

DDX ownership must cover both register mappings (MMIO and BLT), the framebuffer,
legacy VGA ports and the VGA save area. Every acquisition must have symmetric
cleanup, including failed PreInit and ScreenInit. Engine waits are bounded by
the shared 500 ms budget; faults quarantine the owner. A rejected start must
not publish acceleration or free mappings still used by an engine.

The upstream `VIAEnterVT_internal` saves CRTC/output state, applies desired
modes, restores video and (with DRI1) restarts the ring/offscreen state.
`VIALeaveVT` locks DRI, synchronizes, stops the ring, saves video and restores
outputs/CRTCs. The Mesa/VIA DRM owner must bracket each lending operation with
the presenter serialization and prove idle before DDX reclaim. Do not start a
second graphics owner or advertise an unimplemented DRI restore as complete.

## Admission and evidence

Source integrity, all-source compilation under kernel flags, permitted undefined
symbols, a no-FPU audit and relocatable linking with existing DDX ports precede
admission. Host register models must exercise the upstream mode, output, cursor,
EXA, UMA and VT sequences, fault bounds and resource rollback. Existing UniChrome,
Mesa and shared DDX suites must stay green. Host evidence cannot qualify a real
VIA board. The lead owns LSan/H1 reruns and board/tester evidence.

## Source compilation findings and current admission state

The 23 non-DRI translation units compile on the native profile. This is a
source-compilation milestone, not a runtime port. The source recipe is not in
the canonical builder and its combine operation refuses unresolved services;
the ordinary xddx undefined-symbol allowlist is unchanged. The existing VIA
owner is still the runtime owner. New pristine CRTC/RandR/parser/shadow headers
are imported once into the server inventory; DIX/render vocabulary and
freestanding C declarations are in shared xddx, not in the chip directory.
The new RandR/Damage records are compilation vocabulary, not server services.

Source inspection identifies additional lifecycle work beyond symbol resolution:

- `via_ums.c:viaMapMMIO` maps MMIO, a separate BLT aperture and VRAM. The current
  `xserver.c:pci_device_map_range` classifies a second non-WC mapping as VRAM
  and has only one register slot. It cannot represent these three mappings.
- `viaPreInit` retains mappings for later driver callbacks. `server.c:xddx_enter`
  currently releases PreInit mappings, as earlier ports require. OpenChrome
  needs an explicit shared lifetime contract and rollback before use.
- `VIACreateScreenResources` binds the root pixmap to the front buffer; the
  current server role never calls CreateScreenResources. EXA also needs real
  pixmap dispatch and offscreen allocation; existing linear allocation returns
  NULL. Merely returning TRUE from exaDriverInit is unsafe.
- UMA reads use pci_device_find_by_slot(0,0,0,0/3) and the parent bridge. The
  current config_read service supplies only the graphics function.
- Native I2CBusInit and DDC return failure/NULL. Panel and encoder callbacks
  require the upstream I2C/DDC services and their timeouts, not those stubs.
- Native `server.c` dispatches XAA only; OpenChrome's upstream EXA hooks need
  shared dispatch, sync and cursor/output registration. The two CRTC save and
  restore paths must be tested through EnterVT/LeaveVT, including failure.
- The existing binary64 runtime lacks binary32 arithmetic/conversion routines
  used by EXA/overlay code; overlay color conversion also needs sin/cos/fabs.
  No floating-point instruction is emitted by the current source build, but
  unresolved arithmetic symbols must be implemented and verified before link.

The upstream [OpenChrome installation guide](https://wiki.freedesktop.org/www/Openchrome/Installation/)
explains the separate DDX, Mesa and DRM components. Its
[configuration guide](https://wiki.freedesktop.org/www/Openchrome/Configuration/)
records that EXA can run without DRI. Those pages contain historical material;
the pinned release's Makefile and actual VT/DRI code determine this port's
obligations. Non-DRI compilation does not satisfy DRI restore or DRM completion.

## Upstream EXA command model

`tests/host/test_openchrome_ddx.py` compiles the release's EXA H2/H6 callbacks,
PCI command flush and portable video copy with ASan/UBSan. The model supplies
only screen/pixmap lookup, message handling and a register transport. It
checks literal register offsets and values for solid fill, forward/reverse
copy, 8/16/32-bpp mode encoding, misaligned pitch and incompatible-depth
refusals, partial plane-mask refusal and planar video copies with padding.
This does not exercise ScreenInit, panel detection, mode setting or VT.

The generated MMIO macros call the shared access services with unchanged
32-bit widths and offsets. UBSan exposed signed-shift undefined behaviour in
the release's H2/H6 mode mask and ROP expressions; widened/unsigned operations
preserve the intended register bits. Every adaptation is in the generator
and PATCHES.md; pristine upstream bytes stay intact.

The release's Solid preparation uses `drawable.depth` for viaAccelSetMode,
whereas Copy preparation uses `drawable.bitsPerPixel`. A depth-24, 32-bpp
screen therefore refuses Solid in the current source, while Copy succeeds.
The model preserves and explicitly checks this refusal; it does not invent a
new hardware sequence. Runtime EXA dispatch must use software fallback for a
refused preparation, as the normal EXA contract requires.

## Coordination requirements for the VIA DRM completion lane

The current `uc_mesa_host.submit` contract (mesa_drm.h) consumes verified
MMIO register/value pairs and is synchronously idle on success. The existing
`mesa_drm.c:replay_state` relies on the owner restoring its HC/2D baseline
after each request. Replacing the owner must preserve that postcondition and
serialize DDX/DRM accesses through the presenter before any shared transport
or context publication changes. A successful link alone cannot certify it.

OpenChrome's DRI1 VT code additionally locks/unlocks the client state,
invalidates `ctxOwner`, synchronizes the engine, cleans/reinitializes the ring
and saves/restores offscreen data. The DRM-completion lane and the DDX port
must exercise those operations, failure retention and stale-generation
refusal together. No new DRM interface or second owner is introduced by this
source-compilation preparation. The missing DRI restoration is an outstanding
implementation item, not an approved omission.

## Round 2 shared-service implementation contract

The next independent step uses the pinned server's actual
`hw/xfree86/i2c/xf86i2c.c`, `ddc/ddc.c` and `ddc/interpret_edid.c`.
Import these byte for byte into the one server inventory and generate views
through its existing exact-match generator. Keep the upstream bit-banging,
clock-stretch deadlines, repeated-start/ACK/NACK/STOP protocol, bus/device
registration, DDC retry/checksum and EDID decoding. Replace only the default
wall-clock spin delay with the synchronous platform microsecond delay; a
stopped host clock must not turn a short I2C delay into an infinite loop.
I2C bus registration is generation-owned: unregister buses before discarding
a screen's allocations, including failed PreInit and final close. Driver
supplied bus hooks remain authoritative. Existing ports may use the real
services but no module or runtime admission is implied by linking them.
Allocation failures and malformed input must return NULL/FALSE with balanced
cleanup; documented view corrections cover upstream failure-path leaks.

The shared integer runtime also gains binary32 add/subtract/multiply/divide,
round-to-nearest-even binary64 narrowing, signed/unsigned integer conversions
and missing comparisons. Binary32 operations must round once at binary32
precision (binary64 division followed by narrowing can double-round).
Use integer significands and guard/round/sticky bits, test against native
hardware over edge patterns and deterministic randomized inputs, and audit
the canonical i386 objects for FPU/SIMD and unapproved external symbols.
The compiler helper contracts are documented by
[GCC's soft-float runtime interface](https://gcc.gnu.org/onlinedocs/gccint/Soft-float-library-routines.html);
actual target ABI remains the repository's i386 soft-float convention.
This does not supply the remaining RandR/EXA server ABI or VIA DRM ownership
services, and must not enable the incomplete OpenChrome object in the kernel.

For native EXA dispatch, xddx registers the pinned `ExaDriverRec` and validates
its ABI version, framebuffer interval and required hooks. Its existing public
2D operations dispatch screen-pixmap Solid/Copy with GXcopy and full plane
mask, call Done, then MarkSync/WaitMarker before returning. A failed Prepare
returns the existing unsupported-operation result for software fallback;
there is no successful no-op drawing. XAA-only pattern/expansion operations
continue to refuse an EXA-only screen. This native service has no X Render
clients or pixmap migration requests; it must not claim those server paths.
CreateScreenResources runs after successful ScreenInit, exactly once per
generation; fb records the drawable geometry/format and supplies the default
resource callback that a driver may wrap. Invalid pixmap ranges are refused
before reaching the engine. RandR output/cursor dispatch and offscreen BO
allocation remain separate requirements for admitting OpenChrome.

The native linear framebuffer service owns only the explicit pixel interval
passed to `xf86InitFBManagerLinear`, checked against the platform framebuffer
mapping. It uses nonmoving first-fit allocations with the requested pixel
alignment, never evicts a live BO, and refuses growth unless the same offset
still fits. Its record/callback fields follow 1.7.7 `xf86fbman.h`; no X client
or area-to-linear conversion is offered. The range is inactive until explicitly
initialized, preserving earlier ports' refusal of unsupported allocations.
Driver CloseScreen frees BOs before unmapping; the shared generation cleanup
also clears any remaining allocation records after a failed start. This is
BO storage for the native presenter, not an implementation of EXA's X pixmap
migration/eviction machinery.

I2C activation is a per-port capability (`xddx_driver_i2c`, weak default
false), following the existing link-time module/wait hooks. The I2C model
opts in; the future admitted OpenChrome descriptor must opt in after testing
its actual bus callbacks. Existing ports keep their qualified I2C refusal.
This is necessary because enabling a previously refused Mach64 bus changes
its later save/restore register traffic even when its functional tests pass;
its approved golden traces must not be silently replaced by this lane.
The service implementation and source pin remain shared. Activating another
family's bus requires that family's callback/failure qualification.

## Round 3 native mode/CRTC service contract

Use the pinned server's `xf86Modes.c`, `xf86Mode.c` and `xf86cvt.c` for
mode duplication, timing equality, list append, status diagnostics and CVT.
Keep pristine files in the single server inventory; generated function views
select complete named functions, with exact-match allocation-failure fixes.
The native profile supplies mode names through its integer formatter. Validate
CVT dimensions/rate before its arithmetic; allocation refusal returns NULL.

The native CRTC service uses the pristine `xf86Crtc.h` records. Registration
is bounded (32 CRTCs/outputs), fallible and screen-owned. SetMode supports
identity rotation only until the shared rotation/pixmap service exists; refuse
other rotations before invoking hardware. Preserve the 1.7.7 ordering: publish
candidate state, lock, output fixups, CRTC fixup, output prepare, CRTC prepare,
CRTC mode set, output mode set, initial gamma, CRTC commit, output commit,
unlock. A refused fixup restores the old metadata and unlocks without register
programming. A latched transport fault stops later callbacks and returns FALSE;
metadata rolls back but hardware restoration is not claimed. The existing owner
must retain/quarantine that hardware. DPMS Off visits outputs before CRTCs;
other states visit CRTCs before outputs, and an away VT touches nothing.

These native services do not advertise the X RandR protocol, rotations,
initial output-mode assignment, EDID-to-mode policy or DRM ownership. Those
remaining services must be implemented/qualified before runtime admission;
no loader registration or successful placeholder substitutes for them.

EDID mode construction uses the complete pinned `xf86EdidModes.c` (including
DMT/established/standard/detailed timings, interlace and monitor quirks) and
`xf86gtf.c`, with the shared CVT utility. Audit every fallible mode/name
allocation; a missing mode never becomes a NULL dereference. The integer
runtime supplies round-to-nearest-even `rint` at the native fixed rounding
mode, including signed zero. The [GNU C Library rounding reference](https://sourceware.org/glibc/manual/latest/html_node/Rounding-Functions.html)
documents default rounding and the distinction from rounding ties away from zero. The native server has no floating exception flags
or caller-selectable rounding mode. Output EDID records own their raw block and
decoded record; replacement and destruction release both. The compat monitor
borrows that record. EDID/DDC property protocols remain unavailable, and no
X RandR property publication is claimed.
