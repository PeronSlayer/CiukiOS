# Intel i740 whole-DDX port contract (fx-ddxi740)

Status: all seven upstream C units and an isolated xddx adapter are implemented
and exercised by the host model; production replacement is **not admitted**.
The requested upstream pin is **xf86-video-i740 1.3.6**. The current owner
remains the donor-based implementation described in
[intel-legacy-2d.md](intel-legacy-2d.md). This document records the boundary
and acceptance requirements before implementation; it does not replace that
implementation's evidence or claim new device support.

## Primary sources and repository comparison

- The [official X.Org release index](https://xorg.freedesktop.org/archive/individual/driver/)
  lists the [1.3.6 bzip2 release](https://www.x.org/releases/individual/driver/xf86-video-i740-1.3.6.tar.bz2)
  and its detached signature. It also lists 1.4.0; the directive nevertheless
  pins 1.3.6. An index entry does not establish a local archive hash or source
  integrity. The requested archive was unavailable in the checked local
  caches and shell download failed; no SHA-256 is asserted here.
- The [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
  describes Probe, PreInit, ScreenInit, mode switching, EnterVT, LeaveVT and
  CloseScreen. Its lifecycle requires saving restorable state, restoring it
  before relinquishing hardware, and distinguishing persistent driver data
  from per-generation allocations. This published document describes server
  1.9.3; the repository's pristine **1.7.7** inventory determines exact ABI
  signatures. Use the existing [xddx contract](xddx.md).
- The owner's read-only Windows 98 Resource Kit, chapter 24,
  `wrkc24_3.htm`, “Display Driver Overview,” describes shared drawing
  services and generic display recovery after driver initialization fails.
  This supports retaining CiukiOS software drawing and firmware fallback;
  it does not specify X.Org records or i740 register sequences.
- `src/kernel/drivers/video/i740/driver.c` currently derives its FIFO and
  cursor code from commit `1f13c18a17914a6e919e604d1dc5589eb18f0141`, rather
  than compiling the requested release. `i740_engine_prepare` installs
  native drawing operations, and `start` checks firmware scanout, acquires
  MMIO/VGA resources and performs the activation pixel probe. There is no
  i740 DDX recipe in `scripts/build_kernel.py`.
- The existing `render_family` explicitly reports `R3D_NOT_IMPLEMENTED`.
  Keep that result: the directive assigns the missing Mesa/DRM pair to
  source archaeology. i810 DRM and Linux i740fb are not substitutes.

## Import and compilation requirements

### Continuation on the unified server

The signed release tag is now readable through the
[X11Libre mirror](https://github.com/X11Libre/xf86-video-i740/tree/xf86-video-i740-1.3.6):
annotated tag `472be8976bffbb5a9c796f7a0462b1821f73ec72`, commit
`4ec050e2c080c5b8f24b4a11912489aa515c3b27`. GitHub reports the tag signature
valid. Authenticate every retained file against its Git blob ID and retain
the tag record, complete tree, notices and measured SHA-256 inventory.
This permits source-faithful implementation; the exact release archive and
comparison with these files remain an admission gate, explicitly unfulfilled.
Do not label a locally reconstructed tarball as the X.Org release archive.

The read-only `third_party/xf86-video-i740-1.3.6/ciuki/compare_release.py`
compares a supplied bzip2 release with the retained signed-tag inventory.
It measures the original archive, checks every distributed tag file against
both recorded hashes, and inventories all regular release members, including
generated build files. Only `.gitignore` and the maintainer bootstrap
`autogen.sh` may be absent from the distribution. Reject missing required
files, mismatches, duplicate or noncanonical paths, links, special files and
oversized inputs without extracting anything or changing the tree. Its
JSON is a comparison result, not release authentication: a synthetic archive
can contain matching tag files too. Original X.Org bytes and independent
provenance remain required before importing the complete distribution or
registering the candidate. Tests use synthetic archives only as parser and
comparison fixtures, never as evidence for the unavailable release digest.
The implementation uses the documented
[tarfile member/`extractfile` interface](https://docs.python.org/3/library/tarfile.html)
without filesystem extraction and
[`BZ2Decompressor.decompress(max_length=...)`](https://docs.python.org/3/library/bz2.html)
to bound the entire expanded tar before parsing extended metadata. Reject
trailing compressed streams and hidden payloads after the tar terminator so
the resulting inventory cannot silently omit concatenated content.

The actual `src/Makefile.am` names seven C units: acceleration, cursor,
DGA, driver, I2C, IO and video. Compile all seven. The signed source uses
XAA and the libpciaccess interface selected by the shared server ABI 6;
configure that interface against the shared 1.7.7 headers. Chip register reads and
writes in generated views dispatch through the existing xddx services,
preserving upstream offsets, values and order. Keep upstream files pristine.

Follow the unified server contract in [xddx.md](xddx.md): a port recipe
names only its driver/glue files plus the common recipe's services; the
canonical kernel compiles those services once. Register per-port behavior
through `struct xddx_hooks`, never by defining shared server symbols.
Opt in to I2C/DDC only after the real upstream callbacks and waits are tested.
Firmware-mode preservation, state restoration and failed-start guards must
be qualified before replacing the current owner. Build and test an isolated
port first; do not register a partial replacement in the production registry.

The [original author's i740 documentation](https://www.xfree86.org/current/i740.pdf)
describes accelerated 8/15/16/24-bit drawing, a hardware cursor, programmable
clocks and text-mode restoration. It explicitly excludes acceleration at
32 bits per pixel and interlaced modes. The pinned source is authoritative:
test those refusals rather than advertising unqualified hardware support.

Measure canonical target driver/glue text, data and BSS separately from the
single shared server, and record the result and exact command in the report.

The source audit identifies two additional shared prerequisites: the i740
cursor allocates a rectangular `xf86fbman` offscreen area, and its XAA mono
pattern callback takes framebuffer coordinates rather than programmed bits.
Supply these services once in xddx. A per-port `driver_offscreen` capability
defaults false, preserving existing ports until their new paths are qualified.
The i740 fixture opts in. Store reservations in the screen's existing
allocation arena, bound them by the mapped framebuffer and the driver's
offscreen box, exclude visible rows, reject overlap and allocation failure,
and release them with the generation. No moving X pixmaps exist here; pinned
reservations do not move or evict one another. Refuse unsupported requests.

For non-programmed mono patterns, follow the pinned server's
`hw/xfree86/xaa/xaaPCache.c:XAAWriteMono8x8PatternToCache`: upload the eight
mono bytes to reserved framebuffer storage and pass its pixel coordinates
to the driver's callbacks. Screen-origin patterns need no rotation. Sync
before rewriting storage, prove its mapped byte extent, and retain its
reservation until the generation ends. A rejected request submits nothing.

Import the exact release archive, its notices and complete source inventory
under `third_party/xf86-video-i740-1.3.6/`. Retain the original archive,
compute its SHA-256 from actual bytes, record its URL/version/license in
`UPSTREAM.json`, and inventory the pristine files in `SHA256SUMS`. Keep
upstream files unchanged. Every compilation-view or behavior adaptation
belongs in `PATCHES.md`, with the exact source location and reason; generated
views must have reproducible generation and check modes.

Derive the compiled source list and enabled features from the pinned
`configure.ac` and `src/Makefile.am`, and document every conditional omission.
An acceleration-only selection is insufficient. Use the common
`src/kernel/drivers/video/xddx/build.py` source/include/flag/link helpers and
the canonical kernel flags. Export only `i740_port_*` from one combined
object; X server symbols and binary64 helpers stay private. Audit undefined
symbols, stack frames, FPU/SIMD instructions and an actual relocatable link
with every existing DDX. Check included C sources for duplicate external
symbols with `llvm-nm` and the combined link.

Do not register the new recipe or remove the old owner until its replacement
and tests are complete. The obsolete native implementation and its tests
must then be migrated together, so two i740 hardware owners cannot coexist.

## Platform and lifecycle requirements

### Round 7: delegated scanout publication

The existing `display_mode_provider.publish` contract requires temporary
aliases and all mode claims to end before fbdev claims the application
layout. Preserve the original desktop snapshot across that transaction.
This is a transfer within one display owner, not a VT switch: calling
LeaveVT here would restore the desktop instead of publishing the application.
The [X.Org lifecycle design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and pinned `I740Save`/`I740LeaveVT` establish why the saved state must survive
until the actual end of the application lease.

Use the existing upstream idle predicates and HideCursor callback, verify
the cursor-enable bit is clear, then suspend the port's entry points before
withdrawing mappings and claims. A distinct transport handoff API requires
that suspended-port proof; ordinary release still requires restoration.
Keep the same single shared-server instance, X allocations and saved state.
Remap only into the retained virtual windows. Resume drawing only after the
new framebuffer's exact geometry, physical extent, PCI identity and live
resource generation have been checked. Do not call EnterVT or ScreenInit
on this return: either would replace the original desktop snapshot.
Attempting resume consumes the previous idle proof. If its new idle probe
fails, retain live mappings and require a fresh stop proof before withdrawal;
do not label that live, faulted engine suspended.

The published accelerator's stop repeats idle/hide and withdraws authority
without changing scanout. Provider end reacquires against the presenter's
current quiescing framebuffer, resumes only for checked destruction and
restores the original desktop before final release. Failure of idle/hide
retains mappings; a failed release retains its handles and snapshot for
retry. A stale lease, mismatching layout or failed reacquisition admits no
drawing. If no accelerator starts after publication, end still restores.
Complete clears the transaction only after successful restoration/release.
Publish only the existing qualified RGB565 native modes; indexed leases
continue through firmware until their separate palette contract is met.
Test successful/repeated handoffs, no-start return, stale generations,
partial claim/map/release cuts, unsafe stop retry and final snapshot recovery.

Keep the borrowed framebuffer resource's exact byte extent when checking
generations and claiming the offscreen remainder. After all claims succeed,
round its mapping prefix up to a page, using the presenter's cache attributes
for the entire shared boundary page. Map the remaining offscreen pages UC.
The boundary-page tail is already exclusively claimed; this neither expands
the borrowed resource nor creates a mixed-cache alias. The 800x600 RGB565
mode has a 960,000-byte resource and a 962,560-byte mapping prefix. Host
fixtures check both UC and existing WC prefixes and page-aligned mapping
requests; physical cache/firmware qualification remains with the lead.

### Round 6: restoration before production admission

Recheck the pinned `I740Save`, `I740Restore`, `I740EnterVT` and cursor callbacks
against the [X.Org VT contract](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The upstream mode snapshot omits the seven cursor registers, extended cursor
palette and framebuffer bytes overwritten by cursor uploads. Preserve those
with the existing indexed/DAC accessors and mapped framebuffer, retaining the
upstream register definitions and programming sequences. Save cursor backing
before its first upload in each VT interval; restore it before restoring the
original cursor enable bit. Preserve the DAC mask as well. Read back restored
cursor registers, palette and backing before relinquishing the device. A
fault or mismatch retains the snapshot and resource authority for an explicit
stop retry. No primitive is replayed.

The shared fbman mono cache similarly saves its eight original bytes on first
upload, and supplies a checked restore operation. Only the qualified i740 port
calls it before LeaveVT/CloseScreen. Other ports keep their existing lifecycle.
An EnterVT after an away interval takes a fresh mode/font/cursor snapshot:
firmware and DOS may have changed it while CiukiOS had no drawing authority.
Mark VT ownership before the first mode-programming write so even a failed
ScreenInit has an explicit restoration obligation. A complete restoration
clears that obligation; partial restoration must not release mappings.

Enabled firmware cursors remain refused during boot attachment until the
production presenter can transfer visible cursor ownership without duplicate
sprites. Test their preservation during explicit modes independently. These
checks are prerequisites for replacing the donor owner, not runtime admission
of the isolated port. Exact release archive authentication remains required.

The kernel transport is a separate, host-tested private unit. It borrows the
presenter's exact framebuffer lease and claims only the remainder of VRAM,
the measured PCI MMIO BAR, both VGA port intervals and the legacy font
aperture. It verifies BAR sizes, firmware/E820 exclusion and disjoint ranges
before any claim. Every register/port/map request checks all live generations;
the framebuffer and font mappings are bounded. Withdraw mappings only after
the port has been destroyed or an explicit successful idle/LeaveVT proof.
Failed quiesce/release retains its handle instead of forgetting authority.
Addresses are reserved once and remapped in place on reacquisition. The
caller must not install this transport as a second display owner: canonical
registration and retirement of the donor remain one admission transaction.

`owner.c` is the replacement display driver, packaged in INTEL.CKM by the
fx-kmod integration directive. The donor `driver.c` is test-only. It uses the existing marker,
software pixel comparison, quarantine and display-provider records. Native
DOS modes use the existing four legacy VBE tuples; delegated RGB565
publication follows the retained-snapshot transaction above. An unsafe
stop or provider end retains the rejecting accelerator and mapped resource
authority. A healthy stop restores upstream state, withdraws aliases, then
permits software/firmware fallback. No image contains both i740 owners.

Chip programming stays in upstream code. CiukiOS glue owns resource leases,
bounded mappings, allocations, clocks, monitor policy, activation markers,
quarantine and display events. Reuse the shared service record; resolve
missing X server services in xddx once. In particular, the initial native profile's
I2C initialization and EDID readers returned failure/NULL. Rounds 2–5 below
supply opt-in shared I2C, DDC and monitor/property services; their disabled
default does not qualify i740 pins or retrace waits. Inventory the pinned
driver's actual monitor/panel calls before enabling those shared services. Do not invent panel hardware or silently remove a
source path to obtain a successful compile.

There is one display owner. Preserve the firmware picture during boot
attachment, and validate its geometry, format and storage against the
presenter's framebuffer. Explicit mode changes use upstream mode validation
and programming; expose them through the existing mode-provider lifecycle.
Save enough state to restore the original firmware/DOS display at LeaveVT.
Reacquire current-generation leases before returning from DOS or firmware,
and reject stale ownership. Repeated mode and VT cycles must free
per-generation allocations without invalidating persistent driver state.

Route drawing, cursor, palette, blanking and DPMS through the callbacks the
DDX registers. Validate extents, strides, pixel formats and offscreen storage
before submission. Document the pinned driver's host-mono behavior and any
safety refusal explicitly; the previous donor's disabled mono path is not
proof that a new release is safe or unsafe.

Every wait must terminate with a measured deadline and a frozen-clock cap.
A failed initialization or operation returns a bounded error and records
the reason; add no panic path. Before software/firmware recovery, prove the
engine idle and restore/release the hardware state. If that proof fails,
retain the rejecting guard and resource authority. Never replay a possibly
submitted overlapping copy through software. A missing hardware-3D owner
continues to yield software rendering or explicit refusal.

## Admission evidence

| Gate | Required evidence |
| --- | --- |
| Provenance | Archive SHA-256, pristine complete file inventory, notices, reproducible views and a complete adaptation list |
| Driver model | Actual upstream source compiled through shared xddx; fake registers/MMIO run the driver's own mode, cursor, acceleration and VT sequences |
| Modes and outputs | Every pinned PCI ID and supported depth/layout; mode validation/programming; monitor limits; valid/invalid/missing EDID and DDC failure; every actual upstream panel/output path |
| Drawing and cursor | Pixel results against swdib, copy overlap in both directions, boundary refusals, payload/position/colors/show/hide, reserved storage and guard bytes |
| Lifecycle | Repeated mode switches, EnterVT/LeaveVT, DOS/firmware restoration, current-generation leases, close/destroy, allocation balance and failed-start cleanup |
| Faults and recovery | Claim/map/allocation cuts, dead reads, slow/frozen engine, timeout, partial initialization/restoration, safe VESA/software recovery and unsafe guard retention |
| Target | Canonical i686 object compilation, no FPU/SIMD, stack-frame limits, allowed undefined symbols, private exports, collision-free link with all existing ports |
| Regression | Shared xddx, VESA, ViRGE, Savage, Mach64 and 3dfx host gates, plus migrated Intel/display ownership tests, sequentially at nice 19 |
| Outside sandbox | Repeat sanitizer gates with leak detection enabled; any applicable i386 H1 adapter gate; lead integration build/runtime checks |
| Physical board | Exact PCI/revision/subsystem, video BIOS, image identity and logs; visible modes/DPMS/cursor/drawing, DOS/firmware transitions, recovery and tester evidence |

Existing host gates validate the current source state only. They cannot
admit this port before the upstream import and actual i740 DDX model exist.

## Round 2: shared I2C prerequisite

The i740 release archive remains unavailable. The independently available
prerequisite is the native server's I2C service, using the complete
`hw/xfree86/i2c/xf86i2c.c` from the already pinned X server 1.7.7 release.
Its archive was rehashed against the existing provenance record before
import. The existing ViRGE, Mach64 and 3dfx sources already use the
`xf86i2c.h` interface; this work does not infer i740 register programming
from them. The exact i740 call inventory still requires the release.

[NXP UM10204](https://www.nxp.com/docs/en/user-guide/UM10204.pdf),
sections 3.1.4–3.1.6 and 3.1.9, supplies the independent protocol checks:
START/repeated START, byte acknowledgement, the receiver's final NACK and
clock stretching. The retained X server implementation remains the source
of the protocol sequences; the fixture checks their wire results.

Replace only the native I2C stubs. Keep DDC/EDID and firmware module
availability unchanged until those full modules are ported and tested.
Native I2C is an explicit per-port capability, off by default. Enabling it
for Mach64 also enables upstream TV-addon probes, as the register-sequence
regression demonstrated. Existing ports keep their reviewed behavior; a
port overrides `xddx_driver_i2c()` only after pin resource ownership
and the newly reachable probe paths have been qualified. The protocol
fixture explicitly enables this capability. The future i740 adapter needs
the same qualification before enabling it.
Registration alone sends no traffic. The shared implementation retains the
upstream bit/byte/address and repeated-start/stop sequences, callbacks,
per-device timeouts, lookup and destruction. Platform adaptation replaces
the wall-clock busy delay with the existing bounded platform delay service,
normalizes a nonpositive rise/fall step to prevent a nonterminating loop,
and makes bus enumeration return an error on allocation failure. Reject
NULL buses and revalidate callbacks after a failed initialization; upstream
installs its generic transaction pointer before validating them. Unlink
bus/device registries before their screen allocation owner is freed, and
unlink all registries before destroying the server allocation arena.

Evidence required: a fake I2C slave must check outgoing bytes, read bytes,
ACK/NACK, repeated starts, final read NACK, stop after failure and finite
clock stretching with both moving and frozen clocks. Check independent
screens, duplicate registration, device lookup, enumeration allocation
failure and screen/server cleanup, including reopen. Compile this same
module under canonical target flags and link all existing ports to check
private symbols. These gates qualify the shared prerequisite only.

## Round 3: native DDC readers and EDID interpretation

The exact i740 release is still unavailable. Continue the independently
available shared prerequisite using the pinned server's complete `ddc.c`,
`interpret_edid.c` and `print_edid.c`, with pristine provenance and generated
views. Keep the native DDC capability disabled by default and independent
of I2C qualification; existing ports must retain their reviewed traces.
Enable the reader capability only in its host fixture until an adapter
qualifies its pin callbacks and retrace waits. DisplayID remains the pinned
server's unimplemented reader, truthfully returning NULL.

The pinned `ddc.c` owns DDC1 framing/retries, DDC2 addresses, timeout values,
base checksum validation, E-EDID segment writes and retry order. Adapt only
recoverable allocation/cleanup, malformed-data bounds and the signal mask
(the kernel has no SIGIO handlers). Reject invalid base headers/checksums,
never interpret uninitialized extension bytes, and never mark an incomplete
extension read complete. Restore the I2C stop callback after segment writes.
Caller-owned raw blocks remain caller-owned on interpretation failure;
successful readers return a monitor and its raw allocation to the caller.
Both allocations use the current screen's existing arena.

EDID interpretation contains binary32 fields and quirk calculations. Supply
private integer binary64-to-binary32 conversion and binary32 division,
multiplication and subtraction through
the existing soft runtime. Keep upstream arithmetic types and rounding.
The [LLVM compiler-rt narrowing implementation](https://raw.githubusercontent.com/llvm/llvm-project/main/compiler-rt/lib/builtins/fp_trunc_impl.inc)
confirms round-to-nearest, ties-to-even, gradual underflow and quiet NaNs.
Use differential host checks including ties and subnormal boundaries; no
FPU/SIMD instructions may enter target objects.

This scope does not supply X root-window properties or monitor-mode policy:
`ddcProperty.c` calls `xf86EdidMonitorSet` in the server's modes subsystem,
plus X atom/property registration. Keep `xf86SetDDCproperties` refusing until
those complete services are supplied and qualified. Reader success is not
whole-DDC, whole-i740 or display admission. Record the exact dependency in
the report. Test DDC1 rotated framing, missing signal, checksum errors,
DDC2/E-EDID retry/segment behavior, malformed/absent data, options,
allocation cuts and balanced screen/server cleanup before integration.
The DDC host gate also supplies an outside-sandbox i386 runtime method:
the same shared module is compiled without FPU, while the separate oracle
translation unit uses host SSE arithmetic. Compile/link it in the sandbox,
but defer execution (H1) to the lead; canonical target auditing remains a
separate gate. No sandbox exception is encoded in the test script itself.


## Round 4: native atoms and pending root properties

The exact driver archive remains unavailable. Complete the atom/property
prerequisite independently, comparing the pinned archive's `dix/atom.c`
and `hw/xfree86/common/xf86Helper.c:xf86RegisterRootWindowProperty` against
[xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2).
Replace native MakeAtom's hash-only token with collision-safe, length-aware
interning, lookup-only behavior, predefined protocol atoms and reverse lookup.
Atoms belong to the server, surviving individual screen eviction. Dynamic
atom creation is bounded and allocation failure returns None. No panic path.

Pending root properties retain request order and replace by atom identity,
using X protocol error results. Validate live screens, atoms, format (8/16/32),
item-count overflow and arena buffer capacity before changing state. A
successful registration transfers its arena-allocated value to the target
screen's owner; failure leaves ownership with the caller. Replacement frees
the previous value, including when the caller changes allocation owner.
Reject foreign buffers and values already owned by another pending property;
zero-length values may be NULL. The internal query returns borrowed data only
until replacement/screen eviction. This is server-side storage: CiukiOS has
no X root window or X client property protocol to publish through.

Keep all tables in the active server record, unlink screen properties before
freeing their arena, and clear server atom/property registries before bulk
free. Tests cover old hash collisions, length handling, known atoms,
lookup-only behavior, allocation cuts, failed replacement, independent
screens, wrong arena owner, invalid/overflow lengths and balanced reopen.
The full DDC module remains unavailable: do not compile ddcProperty.c or
enable xf86SetDDCproperties until complete upstream monitor mode/range policy
has been supplied and qualified. Existing ports keep their loader behavior.

## Round 5: native EDID monitor mode policy

Compare the complete `hw/xfree86/modes/xf86EdidModes.c`, `xf86cvt.c` and
`xf86gtf.c` from the pinned [X server 1.7.7 archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
with the missing native monitor service before implementation. Import their
pristine bytes and the complete `xf86Modes.c`/`xf86Mode.c` provenance inputs;
the compilation view selects only the mode-list helpers actually required
by EDID. Do not replace existing native mode validation/CRTC programming.
The complete EDID policy keeps upstream established/DMT/standard/detailed/
CVT/EstIII timings, quirks, preferred modes, reduced blanking, physical size,
range extraction/guessing and configured-range precedence. CVT/GTF retain
their arithmetic and rounding; integer soft-float supplies the missing
binary32 operations and round-to-even integral rounding. No chip programming.

Every recoverable allocation must be checked. Build monitor changes against
a temporary record and commit only a complete new mode list; allocation
failure frees the partial list and preserves existing policy and allocations.
Validate screen identity and range counts; a failure must not create a panic.
Retain the caller's ownership of the EDID record and raw bytes. New mode
records/names belong to the target screen arena even when another screen
called the service. Default native DDC opt-in stays disabled, and loader
behavior stays unchanged until the property module is qualified.

Host tests cover actual generated timing algorithms, DMT precedence and
reduced modes, standard timing revisions, preferred-mode quirks, detailed
interlace/stereo/invalid timing, config precedence, inferred ranges, mode
list deduplication, allocation cuts and screen/server cleanup. Run native
sanitizers and canonical symbol/no-FPU/combined-link gates; compile the i386
arithmetic/reader fixture but leave execution and leak detection to the lead.

Complete the remaining `ddcProperty.c` from the same archive using native
atoms and pending properties. Preserve its EDID1/EDID2 checksum/property
selection and DisplayID no-op. Stage up to two property values and new monitor
policy before publishing either. A checked batch operation preallocates every
missing property node and commits without further allocation; failure frees
only staged allocations, preserving old property values, monitor policy and
list links. Interned atom names may persist after a failed request, as in X.
Check raw data capacity before extension/EDID2 copies; complete raw data and
EDID2 need tracked allocations with sufficient storage, while a base EDID1
retains the API's readable-128-byte caller precondition. Default card ports
keep DDC disabled; only a port qualifying the full native DDC capability may
load the module. Pending properties are internal server storage, not an X
client protocol or a monitor-to-display-catalogue integration.

The integer nearest-even operation was compared with
[LLVM libc NearestIntegerOperations.h](https://raw.githubusercontent.com/llvm/llvm-project/main/libc/src/__support/FPUtil/NearestIntegerOperations.h),
including signed zero and half-integer ties. No LLVM source is copied. The
source audit also found two bounds defects in the pinned EDID mode policy:
detailed standard-timing descriptors contain five entries (base EDID has
eight), and EstIII's six bytes include bits beyond its 44-entry timing table.
Generated views pass actual descriptor lengths and ignore reserved table
indices; tests cover the final descriptor, reserved bits and bit zero. All
adaptations, including those safety fixes, are listed in shared PATCHES.md.

## fx-integfix6: the held units in the nomination test (2026-11-26)

`tests/host/test_display_driver_model.py` (`test_integrated_nomination_tables`)
previously held `i740/ddx.c`, `i740/platform.c` and `i740/owner.c` outside
production. The fx-kmod integration directive supersedes that hold: all
three join INTEL.CKM with the complete i740 DDX recipe. The donor
`driver.c` stays in the repository for its regression tests and is excluded
from production (it defines the same `i740_driver`). The target symbol gate
and the module loader test check this boundary. Host admission is distinct
from pending board evidence. See `docs/validation/fx-kmod-integration.md`.
