# Radeon DDX port contract (fx-ddxradeon)

The required replacement for the donor-based Radeon 2D owner is the complete
Radeon paths of xf86-video-ati 6.14.6 on the shared xddx server (1.7.7 ABI).
The existing native owner remains the operational fallback until the replacement
passes its lifecycle and failure gates; an imported source inventory alone does
not admit hardware or replace the owner.

## Primary sources and decisions

- [ATI 6.14.6 release](https://www.x.org/releases/individual/driver/xf86-video-ati-6.14.6.tar.bz2),
  SHA-256 `aa5286b3e4f0187d7df14785c06dd800255d9405205dbf061da5d77df86bec36`:
  `src/Makefile.am` determines the complete source groups. The Radeon driver
  contains both UMS (`radeon_driver.c`, legacy and ATOM CRTC/output code) and
  KMS (`radeon_kms.c`, `drmmode_display.c`). They are distinct ownership paths.
  `radeon_probe.h` and generated PCI tables determine chip identification;
  no new register recipes or marketing-name inference are permitted.
- [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
  describes Probe, PreInit, ScreenInit, mode switches, EnterVT/LeaveVT and
  CloseScreen. Exact declarations come from the pinned
  [server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2).
  RandR CRTC/output, I2C/DDC and EXA services belong in xddx, with the same
  shared inventory as the existing DDXs; no Radeon-private X server shim.
- Windows 98 Resource Kit, chapter 24, Display Driver Overview (read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc24_3.htm`, paragraphs
  following that heading): failed driver initialization retains the generic
  display path; software handles operations the hardware owner cannot provide.
  This is fallback policy, not an X.Org ABI specification.

The [Linux 6.1 KMS documentation](https://docs.kernel.org/6.1/gpu/drm-kms.html)
describes framebuffer/plane/CRTC/encoder/connector objects and the requirement
to wait for rendering before a flip. The DDX KMS glue must use those kernel
objects and their lifetimes rather than race a second UMS scanout owner. This
is generic 6.1 documentation, not qualification of the pinned 6.1.100 module.

The release archive is retained with the complete extracted tree, its licenses,
per-file hashes and an explicit adaptation ledger. Upstream files stay pristine;
compilation views must name and verify each changed fragment.

## Ownership and R300 KMS coordination

R100/R200 retain the existing Mesa 7.11.2 / Linux v4.4 DRI1 renderer. UMS
DDX accesses may run only inside the display owner's serialized 2D section.
Before a Mesa submission, drain the DDX engine; before 2D resumes, restore the
DDX engine context using upstream code. VT leave drains rendering, hides the
cursor, restores saved display state, and only then permits DOS/firmware access.
A timeout quarantines the owner and does not release an unproved-live engine.

R300/R4xx use the fx-r300 lane's Linux 6.1.100 KMS/TTM/GEM module and Gallium
21.3.x, not the R100/R200 DRI1 adapter. The Radeon DDX KMS path must consume
that lane's shared DRM services (device open/version/caps, resources/connectors,
CRTC/encoder/EDID properties, framebuffer/BO creation/map/domain/relocation,
submission/fence/wait and master/lifecycle). No UMS register owner may remain
active while KMS owns scanout, and no UMS mode set may race a KMS CRTC commit.
The kernel-side interface belongs to fx-r300; this lane must document missing
services and must not invent a second KMS implementation. The transition must
revoke 2D/3D requests before changing master, then revalidate framebuffer, pitch,
format, cursor and generation before publication. Failure keeps VESA/software.

The concrete consumer ABI is upstream's libdrm/libdrm_radeon interface:
`configure.ac:144` requires libdrm >= 2.4.36. Required headers include
`xf86drmMode.h`, `radeon_bo_gem.h`, `radeon_cs_gem.h` and their BO/CS/surface
dependencies. The driver consumes `drmModeResPtr`, `drmModeFBPtr`,
`drmEventContext`, `struct radeon_bo_manager`, `struct radeon_bo` (including
its mapped `ptr`), CS and surface-manager records. The provider must preserve
these source interfaces, translate fd/device/master operations to the one
kernel owner, and define BO mapping/lifetime, tiling, submission, bounded
waits, page-flip/vblank event delivery and revoke/close behavior. A static
per-source call inventory is recorded in the implementation report's linked
`build/codex/radeon-kms-interface.txt`; it is a coordination aid, not a new
libdrm implementation or a hardware-support declaration.

## Admission gates

### Continuation on the unified server

The incoming fx-xddxinteg server is authoritative. Radeon uses its one
`server_sources()` inventory, default RENDER/PANORAMIX configuration and
newlib-xddx-math import. The former Radeon recipe's `extended.c`, private
pixman instantiation and second newlib composition must not be linked beside
that server. Additional consumed services belong in shared xddx units, with
one definition per symbol; they may not replace another port's server through
link-time interposition. Raw `nm` checks precede localization, and a real
`link_ports` link checks the common-server boundary before garbage collection.

The [X.Org driver lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and pinned ATI `src/Makefile.am`, `radeon_probe.c` and `radeon_driver.c`
remain the source of truth for the driver inventory and entry points. The
[KMS object/lifetime model](https://docs.kernel.org/6.1/gpu/drm-kms.html)
still requires the actual fx-r300 primary-device, BO and scanout provider;
the integrated kernel's render-only Radeon service is not that provider.
Failure to supply a service remains a reported dependency and must not be
turned into a successful display-owner registration. Compile and native
fake-MMIO evidence are reported separately from operational owner admission.

Measure the target driver's own object, the uncollected server composition
and the collected exported entry points separately. An inventory-only export
can make collection discard the driver; its small size is not a prediction
of the eventual operational module's footprint.

The unified CRTC cursor multiplexer needs retained mono/ARGB uploads and VT
reloads for Radeon. Extend that one multiplexer with the already reviewed,
checked 1.7.7 `xf86Cursors.c` selection; do not link two implementations.
Keep the unified CursorBits/CursorRec vocabulary. Detach before CRTC destroy
and before owner heap reclamation. Upstream's absent UseHWCursorARGB hook
accepts an image when LoadCursorARGB exists, matching the mono hook default.
XvMC keeps its original allocator/destructor and refuses screen registration
while its protocol provider is absent. Neither utility grants DRM ownership.

Native output properties and gamma records also use the earlier checked
RandR selections, now attached to the unified CRTC objects. Preserve the
unified mode transaction; add one registry with failure-atomic publication,
property/resource callbacks and teardown before any CRTC/output is freed.
This adds native records, not an X protocol endpoint or hotplug/rotation
provider. Allocation refusal must leave the preceding screen hooks intact.

Damage/packed-shadow registration uses the earlier checked native bindings,
attached to the unified CPU pixmaps. Replace the shared refusal placeholders,
not the shared MI/pixman algorithm: transactional region wrappers call that
one existing region core and latch allocation refusal. Detach registrations
before a scratch/CPU pixmap is destroyed and before bulk owner reclamation.
EXA driver-private payloads remain borrowed, stored through the unified DIX
private subsystem and accepted only for tracked native pixmaps. No wrapper
creates a BO, migrates a pixmap or grants a hardware owner lease.

Complete lifecycle tests must exercise the upstream driver's own sequences:
PCI matching for all declared baseline IDs, mode/panel/DDC/EDID discovery, mode
sets, DPMS, hardware cursor, XAA/EXA operations and overlap, repeated VT cycles,
Mesa handback, and bounded failure with the VESA/software path retained.
Host fake registers prove sequences only. RV100 QEMU proves no hardware 3D;
R100/R200/R300/R4xx boards and tester logs remain the lead's qualification.
Target compilation must pass the kernel flags, no-FPU and permitted-undefined
symbol audits, and the combined DDX must export only its prefixed seam. Link
all DDX objects together and inspect nm, including C sources included by other
C sources. LSan and H1 gates are lead reruns outside the sandbox.

## Continuation round 3 service contract

Pinned `hw/xfree86/common/xf86Bus.c` defines entity-private allocation,
sharable/shared flags and primary initialization as distinct state. The native
server has one PCI entity per instance; screen configurations do not manufacture
extra hardware instances. Entity-private records belong to the instance, survive
individual screen teardown, and reset on whole-instance heap release. Allocation
refusal returns an error and preserves existing indices and records. Negative
or out-of-range entity/private indices never address memory. Tests interleave
two instances and discard/recreate screen configurations.

Scratch pixmaps own their headers, not their pixel storage. Framebuffer access
disable saves and clears the screen pixmap pointer; enable restores it once.
Repeated disable must not overwrite the saved pointer. CRTC DPMS dispatch uses the pinned server ordering: outputs before CRTCs
on power-off, CRTCs before outputs on power-on, and no hardware callbacks
while away from the VT.

The optional FI1236/MSP3430/TDA9885/UDA1380 modules must execute the complete
pinned server algorithms over the shared I2C engine, with their notices intact.
They may be reported available only in a source composition that links them.
Their device detection must survive allocation refusal and NACK without leaving
registered devices or tracked allocations. Module registration is not board
qualification. Theatre and Xv extension services remain separate obligations.

Unknown ATOM command-table versions must latch the server's existing failure
status and return immediately to the caller with its actual failure type. The
kernel has no process to terminate; replacing `exit` by a returning no-op would
allow execution with invalid command arguments and is prohibited. No register
algorithm changes are authorized by this error adaptation.

The remaining scalar math imports use the same pinned newlib 4.5.0.20241231
release as config/sdk-pins.json, compiled as integer-only kernel code through
the existing soft-float runtime. Import the generic fdlibm routines and their
complete dependency closure, retaining archive, per-file digests and licenses.
Select upstream's __OBSOLETE_MATH=1 generic implementation, rather than linking
an SDK libm built for the process FPU ABI. The kernel has fixed nearest/even
rounding and no errno/fenv endpoint; IEEE result-producing cores are used
without the process errno wrappers. This is a private server service, not an
SDK change. Validate exact elementary operations, bounded error for transcendental
functions, exceptional values and target no-FPU/undefined/nm checks. Primary
reference: [newlib libm documentation](https://sourceware.org/newlib/libm.html).

## Continuation round 5 mode contract

The next shared service imports complete pinned CRTC mode dispatch definitions:
output fixups before CRTC fixup, output prepare before CRTC prepare, CRTC mode
programming before output programming, gamma before CRTC/output commits, and
exactly one unlock when the lock hook requests it. Allocation failure and a
rejected fixup restore the previous software mode without touching hardware.
The native wrapper rejects absent configuration/callbacks, an inactive VT,
pre-existing faults and unsupported transforms before dispatch. Identity
rotation is the only admitted path until the shared rotation/shadow engine is
ported; a refusal must not masquerade as successful rotation support.

Void hardware callbacks can latch an xddx fault. Stop dispatch at that callback,
restore the saved software state and return failure; the future owner must
quarantine the lease and restore verified scanout before publishing anything.
Software restoration is not hardware rollback. Desired-mode and single-mode
dispatch retain the pinned closest-mode policy, while propagating faults and
retaining previous mode records on failure. Whole-screen rollback remains a
lifecycle admission requirement, including failures after another CRTC commits.
Lead decision 2026-12-19 (fx-radeonops row 12) closes that requirement as the
upstream behaviour, with no new contract: `xf86SetDesiredModes` stops at the
first CRTC whose `xf86CrtcSetModeTransform` fails (pinned xorg-server 1.7.7
`modes/xf86Crtc.c` 2608-2610), and the failing CRTC's software records (x, y,
rotation, mode, transform) are restored by `xf86CrtcSetModeTransform` (377-385)
and by the driver's `drmmode_set_mode_major` (xf86-video-ati 6.14.6
`src/drmmode_display.c` 437-442). CRTCs committed before it keep their new
mode, as on Linux/X.Org.
Initialize CRTC gamma storage deterministically rather than upload uninitialized
heap bytes. No public SDK change or alternative DRM owner is introduced.

Native CRTC screen setup follows the pinned CreateScreenResources/CloseScreen
wrapping order, replacing the X protocol object registry with native records.
Allocate all records, arrays and independent RandR gamma ramps transactionally
before publishing any native pointers. Resource creation runs the previous
screen hook before output create_resources, EDID and pending-property dispatch;
any callback fault or allocation refusal aborts publication and detaches all
records. Repeated creation is idempotent. Close detaches properties/records,
unwraps both hooks and then calls the saved CloseScreen. Destroying a CRTC or
output also detaches the registry before freeing it. Whole-instance or screen
heap release must detach first, even after a failed ScreenInit. A borrowed
registry supplied by a host/provider remains borrowed. No X clients, automatic
hotplug, rotation/transform support or physical output qualification is implied.

The native cursor binding imports the pinned CRTC image conversion, colours,
viewport position and show/hide dispatch. CiukiOS owns snapshots of realized
mono and ARGB images, colours, position and visibility for reload; it has no
X input device or X cursor resource/refcount registry. Those X-only entry
points are omitted, not synthesized. Native callbacks must validate dimensions,
VT and all active CRTC hooks before hardware access, stop on a latched fault,
and refuse rotation/transform paths until their shared engine exists. Reload
replays the retained image/colours/position and restores previous visibility;
positioning or loading a hidden cursor must not expose it. Hide must work for
VT handoff without a registered native cursor image. Cursor state is detached
on normal close, native CRTC destruction and owner/all heap cleanup. Snapshot
allocation and registration failure must unwind completely. The native ARGB
callback receives a borrowed view for the duration of upload; no X cursor
resource ownership crosses this boundary.

## Continuation round 6 region and shadow contract

Use the repository's pristine pixman 0.46.4 region core for native 16-bit
X.Org regions, with tracked allocation and private linkage. The pinned server
1.7.7 regionstr.h delegates these operations to pixman; the existing rectangle
vocabulary is layout-compatible. Keep canonical bands, empty regions, deep
copy, aliasing, intersection, union, subtraction and clipped translation.
Compute allocating operations into a temporary: allocation refusal preserves
the destination and latches the existing fault when a void damage API cannot
report failure. No bounding-box approximation may turn holes into damage or
clip coverage. Reuse the already pinned source and notices in third_party/pixman;
the [upstream release index](https://www.cairographics.org/releases/) is the
primary provenance reference. No new process/SDK region ABI is introduced.

Native damage registrations attach only to native pixmap drawables; there is
no X window tree or GC interception. Import the pinned damage report-level
algorithms and explicit DamageDamageRegion dispatch. Support immediate and
after-operation reports, with independent pending storage. Refuse unsupported
window registrations and callback-time registration/destruction rather than
inventing X resources. Damage notification is explicit after native writes;
the caller must retain the serialized display context and drawable lifetime.

Packed shadow copies use the complete pinned shpacked.c algorithm. The native
binding replaces the X GetImage/global block-handler registry with the existing
per-screen BlockHandler/CloseScreen chain and an explicit flush. Setup and
registration are transactional; repeated add/remove/close and owner/all heap
release detach before memory reclamation. The pixmap is borrowed. Flush checks
VT ownership, geometry, stride, fault state and identity rotation before any
window callback. Windows must return an aligned, nonempty, whole-word span;
zero-size/unaligned/refused windows stop with the existing fault, retain damage
and never spin. A failed or partially completed copy retains all dirty regions;
it proves no hardware rollback. Rotation/reflection and absent X GetImage
endpoints remain refused. This service neither admits EXA nor replaces the
Radeon display owner.

## Current implementation status

### Continuation round 4 service contract

Output records and EDID-to-mode discovery use the pinned server's complete
algorithms in shared xddx. The native server has no xorg.conf parser: output
creation clones the pinned option schema without a named Monitor section;
it does not pretend to parse a configuration file. Creation is transactional
under allocation refusal. Destroy frees output-owned options, EDID/raw bytes,
names and probed modes, and removes the output from its CRTC configuration.
Replacing EDID with the same pointer is safe. Detaching EDID clears physical
dimensions and the compatibility monitor's borrowed DDC pointer. EDID mode
construction retains DMT, detailed/established/standard/CVT/GTF timings and
the upstream monitor quirks. Allocation refusal cannot dereference a missing
mode or retain a partially constructed list. No claim of RandR publication,
mode commit/rollback or a connected physical monitor follows from these
record and source tests. The exact source is server 1.7.7, rather than the
newer online DDX design document linked above.

Radeon callers with borrowed raw EDID (the legacy BIOS stack buffer and
ATOM framebuffer/scratch storage) take an owned snapshot before parsing.
Custom EDID monitor clones also copy raw bytes independently. Replacing or
destroying a custom monitor frees its own record and bytes; output snapshots
remain valid. Rejected/ignored monitors and failed panel parsing free owned
inputs. The ATOM fake-EDID record must contain at least a base block before
the parser can read it. These ownership adaptations are listed individually
in the ATI patch ledger; the shared parser's borrowed-input API is unchanged.

The native RandR property store imports the pinned property operations.
Output records own their property metadata and current/pending values;
configure/change/delete are transactional and validate lengths before
allocation. Native property notifications increment a serial on the output;
there is no X protocol event delivery. Driver set/get-property callbacks are
forwarded through the output's native xf86Output record. As in the pinned
xf86RandR12OutputSetProperty, an output without a property handler accepts
stored values; an absent native output is refused. Pending values are committed explicitly.
Property registration alone does not admit a display or publish an output.
Source corrections (including the pinned double-free and byte-count errors)
are enumerated in the server adaptation ledger and covered by host fixtures.

The shared native read-only file service is optional at the private platform
boundary. Open/read/close callbacks operate on opaque platform handles; the
server tracks at most eight streams per instance and closes each before its
screen heap is freed. Partial reads and provider errors propagate; missing
callbacks, writes, handle exhaustion and allocation refusal fail. It supplies
no host filesystem or Linux /proc emulation. Radeon custom EDID must require
an exact 128-byte read, valid EDID header/checksum and a successfully decoded
record before publishing it. Theatre 200 firmware uses this same read-only
service; a missing provider or missing microcode refuses initialization.
Theatre modules retain complete upstream algorithms under distinct static
link namespaces, with dispatch by the detected RT100/RT200 ID. Static loader
availability must correspond to compiled modules; register read failure
cannot consume an uninitialized word. Firmware segment counts/sizes and
poll loops are bounded, without new register recipes or panic paths.

Native RandR first-output lookup and gamma records use the pinned server's
algorithms. A private per-screen registry must be initialized and populated
by the future CRTC ScreenInit provider before publication; missing registry
or callback refuses the operation. The registry borrows its output/CRTC
arrays and must detach before they are reclaimed. Gamma updates store the
record's ramps, preserve the upstream VT/inactive-CRTC rules and propagate
allocation/hardware-latch failure. Resizing uses the new ramp count, fixing
the pinned allocation-size error. These helpers do not create a RandR
screen, assign outputs, commit a mode or supply rollback.

### Continuation round 2 service contract

The next source-admission step uses the pinned server's actual I2C protocol
engine and CVT calculator in shared xddx services, rather than driver-local
implementations. A native port opts in explicitly; existing firmware-profile
DDC refusals stay in place. I2C registration lists belong to the current xddx
instance, and screen teardown must unregister buses before freeing their owning
allocations. Default bit delays use the platform delay service. Tests must cover
ACK/NACK, clock stretching timeout, byte transfers, duplicate registration,
allocation refusal and repeated instance/screen teardown. Source imports retain
their exact archive bytes and notices; generated adaptations are enumerated.

The compiler's binary32 operations required by CVT and Radeon are implemented
in the shared integer soft-float runtime. Addition and multiplication use the
existing binary64 arithmetic on exactly widened operands; division retains an
integer remainder as a sticky bit before narrowing to avoid double rounding.
Narrowing uses nearest/even with gradual underflow,
and integer conversion truncates toward zero. Random and boundary comparisons
against native binary32 are mandatory, alongside the existing binary64 tests.
The calling-convention names follow the
[GCC soft-float runtime contract](https://gcc.gnu.org/onlinedocs/gccint/Soft-float-library-routines.html);
rounding behavior is checked against native C casts, not inferred from the
manual's ambiguous use of "truncate" for floating-point narrowing.

These services do not admit the still-incomplete DDX lifecycle. The required
fx-r300 interface remains the ownership/BO/KMS contract above; no replacement
kernel DRM interface or synthetic-success service is introduced here.

Standalone mode utilities use complete selected function definitions from the
same server archive (selection and allocation-failure guards are recorded in
its patch ledger). X configuration-file parsing is outside this kernel server.
The PCI block-read API is limited to the conventional 256-byte configuration
space already exposed by xddx, reports transferred bytes, and propagates read
errors. Configuration writes continue to be refused by the platform. They must
not be advertised as supported simply to resolve a link dependency.

The two legacy PLL update loops require a separate supervisor: upstream writes
the PLL selector before each read, so the existing consecutive-MMIO-read
supervisor resets its budget every iteration. The compilation view must bound
both loops through a common platform helper, keep upstream's INPLL/OUTPLL
sequences, latch the failure and return before issuing the update when the
PLL remains busy. Use the existing 500 ms engine budget and a finite iteration
ceiling if the clock stops. This proves only return from the source routine;
runtime quarantine and lease retention still belong to the admission gate.

This worktree contains the complete ATI release, 16 reproducible driver/media
compilation views, source classification directly through RADEONCards, the
shared server header/vocabulary imports, and a host-only UMS build recipe.
It compiles every unconditional UMS translation unit under canonical kernel
flags; no FPU/SIMD instructions or duplicate definitions are admitted by that
source-stage test. The recipe is not in the canonical build and is not the
operational Radeon display owner.

The source model invokes the real RADEONAccelInit/XAA callbacks (fill, masks,
four overlap directions and sync), both legacy cursor heads/ARGB upload, both
upstream PLL algorithms, both heads' DPMS and common/CRTC register save/restore
over eight cycles, and the shared wait supervisor. Both PLL update paths have
success and stuck-busy cases, including a stopped platform clock. It enumerates all 134
source IDs through RV410 and exercises 15 subfamilies at 8/16/32 bpp. The model now uses the actual shared entity store; it supplies no substitute
hardware programming. ASan/UBSan cover CiukiOS code and ASan covers upstream code, as in
the existing DDX tests. The stuck engine proves the wait latch, not quarantine,
lease retention or display fallback: those still need runtime glue and tests.

The opt-in shared server also runs the actual pinned I2C byte engine,
E-DDC reader (including segment addressing and checksum retry), EDID parser,
CVT calculator and selected mode helpers. Its host tests cover bus-instance
isolation, teardown, failed allocations, CEA bounds and partial PCI read errors.
The binary32 runtime passes 2,104,680 differential checks against native C.

The full source-stage object has 11 unresolved server/extension services
outside the kernel allowlist. The host gate writes their exact names to
`build/codex/radeon-ddx-dependencies.txt`. That list must be emptied by real
shared implementations/imports before kernel admission; it is not an extension
of the permitted kernel symbols. DRI1, EXA and KMS sources are present in the
release and explicitly inventoried as unported conditional source groups.
Complete PreInit/ScreenInit, mode/panel discovery and integration of the shared
DDC/EDID/DPMS services, VT and DOS handoff,
3D handback, failure fallback, resource leases and canonical wiring remain
unimplemented. No hardware-completeness claim follows from the source model.

### Continuation round 3 evidence and limits

The staged build contains 52 objects, including all 26 unconditional UMS
translation units and the 17-source generic newlib math closure. The latter
passes 1,000,416 host comparisons (maximum observed transcendental difference
1 ULP); the target objects pass the canonical no-FPU and symbol audit. This is
host evidence, not an i386 execution claim. All math input bytes and the exact
archive are recorded under third_party/newlib-ddx-libm; its pin is the SDK pin.

The shared server now owns the entity flags/private arrays, bounded process
screen-private indices, scratch pixmap headers, idempotent framebuffer pointer
save/restore, XAA version negotiation, selected upstream CRTC record/DPMS
functions, timers and complete FI1236/MSP3430/TDA9885/UDA1380 routines. Native
host tests exercise allocation/NACK failures, isolation/teardown, timer wrap,
repeat/owner dispatch, packet contents, and bounded XOK failure. Runtime
integration must drive the native BlockHandler periodically; the source-stage
model does not prove a live tuner, panel, RandR configuration or Xv endpoint.

Unknown ATOM table versions latch the existing fault and return before further
command execution from their helper. Their immediate mode-setting callers
stop, and the command dispatcher refuses further EXEC requests while faulted;
teardown remains possible. Both host compilation views test all seven prior
exit sites. This does not prove full mode-setting rollback or firmware recovery.

Entity-private arrays are instance-owned. Radeon entity payloads, cached probe
indices and their controller/output pointers still need the generation/reset
handling of the future lifecycle seam; array allocation alone does not make
alternate screen configurations into independent hardware entities.

The unresolved-symbol inventory remains an admission barrier. In particular,
RandR output/properties/gamma/mode configuration, cursor distribution, Xv/XvMC,
pixmap/EXA/damage/shadow services, custom-EDID file I/O and Theatre modules are
not replaced with success stubs. DRI1/EXA/KMS compilation and the runtime
handoff, fallback, leases/quarantine and canonical owner replacement are still
required. The fx-r300 libdrm/BO/KMS provider contract above remains outstanding.

### Continuation round 4 evidence and limits

The staged build has 58 target objects: all 26 unconditional UMS units,
the three complete Theatre implementations plus static dispatch, shared
I/O and the now 18-source math closure. Every imported server file is checked
against the exact 1.7.7 archive, now retained in the server import directory;
all original ATI/newlib bytes also remain checked. Raw nm checks strong
definitions before localization; nm and actual linking check the six final
DDX objects together. No kernel permitted-undefined entry was added.

The source tests now exercise output creation/cleanup and allocation refusal;
EDID-to-DMT/GTF/CVT/detailed/established modes and monitor quirks; atomic
mode-list failure on every allocation; current/pending property metadata,
append/prepend, callback refusal and retry; gamma resize/OOM/plane layout,
VT/inactive dispatch and primary/CRTC lookup order. The RandR registry still
needs the unimplemented CRTC ScreenInit publication/lifetime. Compatibility
monitor lists remain screen-owned and are reclaimed with the screen; these
tests do not prove complete discovery or mode rollback.

Private read-only files pass partial/error/EOF, missing-provider, allocation,
handle-exhaustion, instance isolation and every-owner teardown tests. The
actual custom-EDID helper validates full base-block input and cleans up
failures without modifying immutable options. Theatre detection/dispatch,
RT100/RT200 hue sequences, failed VIP access, stopped DSP, missing firmware
and synthetic firmware parsing/cleanup pass ASan/UBSan fixtures. No kernel
provider currently connects the file callbacks; no real firmware, capture
device, tuner or lid-file support is claimed.

The 19 unresolved services still cover mode/CRTC screen configuration and
commit, cursor distribution, regions, damage/EXA/shadow, DGA and Xv/XvMC.
The full DRI1/EXA/KMS groups, runtime display-owner replacement, leases,
quarantine/fallback and Mesa/DOS handback remain required. The staged build
is not admitted to the canonical image. Round 3 counts above describe its
earlier state; this section supersedes them.


### Continuation round 5 evidence and limits

The staged composition has 60 target objects and 11 unresolved services outside
the unchanged kernel allowlist. It includes every unconditional UMS unit, media,
math, pinned CRTC mode dispatch, native screen records and native CRTC cursors.
New pristine server inputs are rrtransform.c and xf86Cursors.c: 70 original
server files plus the archive are now retained and coherently hashed in both
manifests. Round 3/4 counts and status paragraphs above are historical.

Host ASan/UBSan fixtures test exact mode callback order; every callback fault
including unlock, major-mode OOM, fixup rejection, VT refusal, missing desired
mode, clone route restoration and two-CRTC partial failure. Software records
are restored; hardware rollback/lease quarantine remains the future owner's
responsibility. Native screen fixtures test every record/property allocation,
parent/resource/property callback failure, independent gamma ramps, route
notification, repeated resource creation, normal close and owner/all cleanup.
Cursor fixtures test mono/ARGB snapshots, exact conversion/padding, recolour,
two-head position/clipping, hidden reload, every reload callback fault, VT and
transform refusal, creation OOM, CRTC destruction and owner/all cleanup. The
shared cursor allocator reserves the optional trailing ARGB hooks safely.

These service tests do not complete InitialConfiguration, regions/damage,
EXA/shadow or extension services, the conditional DRI1/EXA/KMS groups, shared
rotation/transforms or the operational Probe/PreInit/ScreenInit/VT replacement
owner. The replacement remains outside the canonical build. Native hook and
record lifecycle evidence must not be reported as actual Radeon scanout,
hardware rollback, Mesa/DOS handback or VESA fallback evidence. The complete
list and exact outside-sandbox checks are in the round-5 implementation report.

### Continuation round 6 evidence and limits

The staged composition now builds 63 target objects, including three shared
region/damage/shadow units, and has six unresolved shared services outside the
unchanged kernel allowlist. Every unconditional UMS unit remains compiled;
DRI1, EXA and KMS conditional groups and the operational owner remain unported.
Five former dependencies are supplied by real native services: intersection,
explicit damage, shadow setup/add and the pinned packed-update weak accessor.

The region fixture checks 867,000 raster coverage results, canonical bands,
deep copies, both destination-alias cases, operation-allocation refusal and
signed-16-bit translation/clipping. Native damage/shadow fixtures exercise all
five report levels, pending reports, clipping, refused accumulation without
callbacks, six packed formats, split bank windows, failed/zero/partial/unaligned
window spans, latched faults, recursive callbacks, mutation/heap-release refusal,
copy-of-damage OOM, VT refusal, close, scratch-header destruction, owner/all
release and instance isolation. All dirty data survives a failed flush; this
is recovery state, not rollback of prior framebuffer writes. Final ASan/UBSan
host evidence and exact unrestricted reruns are in the round-6 report.

The existing pixman core is checked against its already recorded source hash;
its original archive is absent from this worktree. A retrieval attempt could
not resolve the upstream host in the sandbox. Retaining the exact archive
identified in third_party/pixman/README.md is still required before admission;
this neither changes the source pin nor blocks other independent lane work.
Initial output configuration, EXA, DGA and Xv/XvMC helpers, rotation/transforms,
complete Radeon lifecycle/ownership/rollback/DOS/Mesa handback and fallback
remain implementation obligations. No hardware support or canonical admission
is added by these host service results.

### Round 7: bounded initial output configuration

The next shared dependency is `xf86InitialConfiguration`. Pinned server 1.7.7
`xf86Crtc.c` owns detection, range/default-mode validation, preferred/aspect/
fallback selection, clone/CRTC scoring, desired-mode records, initial gamma
and compatibility-mode publication. Reuse its whole definitions, with explicit
allocation and callback-fault exits. `xf86Modes.c` supplies the validators,
list duplication and pruning. Native default modes come from the same existing
`defmodes.inc` generated from the retained server's mode data. The online
[DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
is explanatory (1.9.3); the exact retained 1.7.7 source controls behavior.

Discovery runs under the future owner's serialized display lease before any
CRTC becomes active; it does not activate scanout or invoke mode/DPMS/gamma
hardware callbacks. Bound native discovery to two CRTCs, eight outputs and
512 acyclic modes per output, with timings and positions bounded before
arithmetic and CRTC scoring. This bounds the pinned recursive assignment.
Reject native xorg.conf Monitor sections and unsupported rotation/panning;
no parser, X resources or successful transform endpoint is fabricated.
Position/relative-placement and preferred/enable/disable options use the
pinned algorithms. Validate numeric positions before their arithmetic.

On refusal, keep old published mode lists, routing, desired configuration,
gamma data, virtual size and device options. Discovery's latest connection
status and EDID remain owned by their output (DDC callbacks may replace them);
this is record recovery, not I2C or hardware rollback. Discard new temporary
mode lists on any tracked allocation refusal, even if an upstream heuristic
could choose a partial result. No callbacks run after a latched fault or a
failed nested allocation. Reject reentrant discovery, record destruction and
bulk heap reclamation during discovery. Restore the allocation-owner context
after callbacks. A failed discovered owner still requires bounded teardown
and VESA/software fallback as required by the Resource Kit display chapter.
The [KMS ownership contract](https://docs.kernel.org/6.1/gpu/drm-kms.html)
continues to belong to fx-r300; this shared record service supplies no DRM
resources, scanout ownership or Mesa handback.

Pinned `xf86DiDGA.c` distinguishes legacy compatibility entry points from
internal DGA registration: `xf86DiDGAInit` itself returns TRUE without doing
anything in server 1.7.7. Preserve that exact compatibility function and the
pinned mode-enumeration/reinitialization algorithm. Native `DGAAvailable` and
`DGAReInitModes` inspect/update the existing screen-owned registration; no
registration means there is nothing to republish. This does not create an X
DGA client, map a framebuffer or grant concurrent hardware access. Validate
screen identity, bounded mode lists and pixel format before native republication;
allocation refusal preserves the previous registration. Initial configuration
must stop on a real republish failure. Reuse `xf86NameCmp` for the equivalent
parser `xf86nameCompare` spelling; both follow pinned scan.c normalization.

### Round 7: native video helper boundaries

The remaining UMS helpers do not authorize a new X protocol subsystem.
Pinned `exa/exa.c` defines `exaGetPixmapDriverPrivate` as a borrowed driver
payload lookup. Add the equivalent private native pixmap slot, bound to its
xddx instance; getters return NULL for unbound/foreign pixmaps. A setter records
or detaches that borrowed slot only; EXA BO allocation, migration and rendering
still require the complete conditional EXA port. Header destruction never frees
the borrowed driver payload. This private record is not a native process ABI.

Pinned `xf86xv.c:xf86XVFillKeyHelperDrawable` translates clip rectangles and
fills them with a foreground GC while on the VT. Native pixmaps have no X GC
or Window tree, so bind this operation to clipped software pixel writes in the
borrowed CPU storage (8/16/24/32 bpp), preserving bits outside drawable depth.
Reject windows, invalid storage/layout, foreign screen ownership and reentrant
damage dispatch with the existing bounded fault latch. Preserve clipping and
origin semantics, and explicitly report damage after native writes. This is
software work under the serialized display lease, not overlay programming.
Damage failure after a fill requires owner recovery; no framebuffer rollback
is claimed. The existing screen-only helper remains outside this addition.

Pinned `xf86xvmc.c` allocates/frees adaptor records; ScreenInit first refuses
when there is no XvMC extension provider. Native xddx has no such provider, so
preserve that refusal with no hooks or resources published. Import the exact
allocator/destructor and retain the full source as reference. A Radeon-created
adaptor must be destroyed when this refused registration returns (the original
caller leaks it on that path). Do not report XvMC decode support. This resolves
a service boundary without manufacturing an XvMC protocol, decoder or resource
registry. Full EXA and native overlay/textured-video dispatch remain obligations
of the complete operational port.

### Round 8: conditional DRI1 compilation and refusal boundary

Next compile the complete `radeon_dri.c` and the unconditional units with
`XF86DRI`/`DAMAGE` enabled in a separate source-stage recipe. This is a host
compilation profile, not a canonical image variant. Keep the earlier no-DRI
source gate. Use the exact pinned server's DRIInfoRec, SAREA declarations and
whole library-version, allocation, bus-ID and region-ordering definitions.
Existing libdrm-headers supply the real DRM declarations; no kernel ioctl or
DRM/GLX success implementation is invented. Record every unresolved conditional
import for fx-legacydrm/fx-gpuplat. A relocatable source composition is not
runtime admission or Mesa handback. R300/R4xx KMS remains the separate kernel
owner described above.

The pinned ATI DRI initializer must fail safely before DRM allocation when the
native DRI screen provider is absent. Native DRI registration therefore returns
FALSE without installing hooks, changing the output descriptor or allocating
kernel resources. Dependent accessors are unavailable and fail with the existing
bounded fault latch if incorrectly called. The existing authenticated DRI1
owner seam is a separate interface; do not silently present it as the complete
X DRI context/drawable/GLX protocol implementation.

Checked ATI source views must refuse both legacy and native bus-ID allocation
failures, clear freed DRI records after registration refusal, and free the
owned device record on early init failure. Repeated refused initialization
must be safe and leak-free. Preserve original register/CP/GART algorithms.
Test the actual driver initializer with fake DRM calls which must never execute
on provider refusal, every pre-registration allocation failure, unsupported
pixel depths and repeated attempts. Also test pinned bus-ID/version/region
helpers and native instance isolation. Track raw duplicate external definitions
before localization (including included C units), and check coexistence with
other DDX libraries using nm and an actual relocatable link.

Research: [ATI 6.14.6 release](https://www.x.org/releases/individual/driver/xf86-video-ati-6.14.6.tar.bz2)
`radeon_dri.c`, `radeon.h`, `radeon_drm.h`, `radeon_macros.h` and Makefile.am;
[server 1.7.7 release](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
`hw/xfree86/dri/{dri.c,dri.h,sarea.h}` and kdrive/ephyr/xf86dri.h;
[DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
for lifecycle roles (its 1.9.3 description does not override the pinned ABI);
[Linux KMS documentation](https://docs.kernel.org/6.1/gpu/drm-kms.html)
for the distinct kernel ownership obligation. The read-only Resource Kit
chapter 24 display overview again requires generic recovery on init failure.
Private consumed GLX visual declarations follow glproto's glxint.h; they do not
introduce a public SDK record or claim native GLX registration.

Round 8 also stages the complete 12-unit EXA group, with RENDER enabled and
all included render/acceleration definitions intact. Use the pinned EXA 2.5
header and private consumed picture/format/transform declarations from server
1.7.7; these records never cross into an external server or native process.
The upstream UMS dummy buffer-manager branch remains an upstream conditional
and is not a real KMS/BO provider. No dummy success may admit the owner.
Keep EXA screen initialization, pixmap migration, offscreen memory and driver
callbacks unresolved until real shared native implementations exist. A pinned
EXA allocator or pure Radeon format predicate can be tested independently;
that does not qualify rendering, framebuffer access, BOs or hardware dispatch.
Compile and audit the full UMS+DRI1+EXA source composition without discarding
unused sections, require one exact unresolved inventory, and keep the old
UMS/DRI1 gates. Source constants and consumed records are checked against the
retained picture.h/picturestr.h inputs, not handwritten GPU programming.

## Result of the unified-server continuation

The 26 unconditional ATI units, complete DRI1 unit and all 12 EXA units compile
against the one native server. Raw imports beyond the unchanged kernel C set
are zero for UMS, 44 for DRI1 and 47 for EXA. Their exact names and object sizes
are emitted by tests/host/test_radeon_ddx.py into build/codex. Four KMS units
still require the real primary/scanout libdrm provider and are not compiled.
No operational Radeon descriptor or canonical replacement is admitted.

The unified native helpers retain the checked cursor/RandR/damage/shadow
algorithms. Mono-only cursors no longer reserve two ARGB buffers: the fixed
256 KiB Rage 128 arena first exposed allocation refusal, then passed with
255616/262144 bytes peak after format-specific allocation (H24). No memory
limit was raised. ARGB/mixed-head capacity, allocation-failure cleanup and
mono-to-ARGB conversion remain tested. No physical-memory qualification is
claimed by this host arena measurement.

Standalone server recipe cleanup must bind the actual stream/timer units,
not relax the kernel import allowlist. Native RENDER-dependent cursor copying
uses server-owned records allocated with the default larger configuration;
xf86CrtcFuncsRec and the unified CursorBits/Rec fields remain independent of
that configuration. The shared configuration audit names the added cursor
routines explicitly and the existing ports retain their native profiles.

Earlier standalone initial/mode/video service fixtures do not qualify the
unified implementation. The active Radeon gate runs the unified CRTC/EXA,
Intel-owned CPU pixmap/MI-region fixtures, native cursor/RandR/damage/shadow
fixtures and the original Radeon source models. Full initial placement policy,
hotplug/transforms/panning, DGA/XVideo dispatch, EXA migration/Render, DRI/GLX,
KMS, complete device lifecycle, DOS/firmware and Mesa recovery remain admission
obligations. An inventory-only export and a clean source link satisfy none of
those runtime obligations.

### Coordination with integrated fx-r300 D4

The integrated f7-family-radeon-r300.md decision D4 explicitly keeps display
modes in the ATI DDX and never calls radeon_modeset_init; its connector/encoder
paths remain not admitted. ciuki_radeon_kms.h likewise documents
radeon_kms_load as loading without the display path. Opening a primary minor
for render/AGP operations is not a complete DRM mode-object provider.

The earlier Radeon-port contract above asks for the conditional DDX KMS
consumer ABI (xf86drmMode, Radeon BO/CS/surface and mode/master/event lifetimes).
The lead must reconcile that operational branch with D4 and freeze the actual
provider interface with fx-r300/fx-gpuplat. Source-stage UMS/DRI1/EXA builds
make neither an architectural choice nor an admission here. Do not turn the
existing not-admitted mode paths into successful stubs or race a second
scanout owner to complete a link. The current source-level call inventory is
build/codex/radeon-kms-interface.txt; the operational owner remains unchanged.


A source-only KMS header-closure check against the retained libdrm 2.4.110
archive identified additional pristine input requirements before compilation:
xf86drmMode.h, radeon_bo.h/radeon_bo_gem.h and radeon_cs.h/radeon_cs_gem.h
are present in that exact archive but are not yet in the shared selection.
The exact server 1.7.7 DRI2 header reports DRI2INFOREC_VERSION 3; its matching
DRI2 protocol tokens input is not retained. Do not upgrade that ABI merely to
select the newer scheduling branch, and do not replace the missing constants
with invented native values. radeon_dri2.c also unconditionally includes
sys/stat.h and fcntl.h; their use must be checked when its source view is
admitted. The source-only probe supplied no implementations, changed no
tracked files and qualified none of the four KMS units.


## fx-r300 Round 12: KMS ownership and the copy entry

The lead's 2026-11-27 Round 12 decision supersedes any earlier open
ownership question: a bound Radeon KMS module owns CRTCs and memory, and
the ATI DDX must run drmmode over it. UMS is used only without a bound KMS
module. This requires the real module display objects and master/VT
lifecycle; merely setting XF86DRM_MODE cannot transfer ownership.

The opt-in KMS composition now compiles all four upstream KMS files and
exports a private radeon_ddx_present_pixmaps entry. It consumes existing,
server-owned BO-backed EXA pixmaps, verifies KMS, active VT, master and
front-BO identity, retains the BOs, invokes the original DRI2 FrontLeft
CopyRegion/throttle and flushes the EXA CS. xddx supplies only a clipped
pixmap-copy dispatch into the DDX callbacks. The source-stage dependencies
are explicitly inventoried; no missing service returns fabricated success.
The native radeon2d owner is not replaced by this source-stage library.

Still needed before connecting Gallium PRESENT: upstream radeon display
bring-up and PROVIDER policy, the actual DDX lifecycle on the unified
server, native libdrm primary/BO/map/CS/mode/event transport, EXA-managed
pixmap registration/migration and DRI2 buffer import/lifetimes. The pinned
1.7.7 DRI2InfoRec is version 3: the release's scheduling functions guarded
by USE_DRI2_SCHEDULING are absent while drmmode references their event
handlers. No no-op event callbacks are supplied to hide that dependency.
These are implementation dependencies, not an undecided owner policy.

## fx-radeonops Round 2: R100/R200 KMS decision

The lead selected the same KMS ownership for R100/R200 as R300/R4xx,
superseding the older R100/R200 UMS-only paragraphs above. The existing
ATI 6.14.6 drmmode/EXA/DRI2 source path runs unchanged over the extended
Linux 6.1.100 provider on six additional discrete-chip host fixtures.
They cover actual driver activation, BO-backed drawing/copy, DPMS/cursor,
VT and display freeze/thaw. The complete production migration still needs
the classic Mesa DRI2 drawable/context adapter, native renderer routing
and connected WGL fullscreen/window present; the native host selector has
not been changed ahead of that implementation. The complete source and
remaining-obligation inventory is build/codex/radeonops-report.md.

### fx-radeonops Round 2 continuation: shared KMS renderer routing

Discrete R100/R200 now enter the same production KMS worker and ATI
6.14.6 drmmode/EXA/DRI2 provider as R300/R4xx. Its private renderer identity
is 23 (the existing classic Mesa library's new DRI2 loader), versus 11 for
R300 Gallium and 7 for a failed-takeover DRI1 fallback. A pre-R300 device
selects the KMS backend only after a provider is present. The native
initial mapping retains its chip group's bounds; the worker independently
acquires the full upstream register BAR. No public SDK/DRM record changes.

The continuation runs real Mesa 7.11.2 contexts and libdrm 2.4.110 GEM/CS
through the actual module's CS checker/CP and ATI PRESENT on six older
synthetic boards. Scripted WGL separately exercises fullscreen/window
routing, invalidation and retained cleanup. Neither test is a classic
raster oracle or a connected WGL/scanout pixel result. See the continuation
in `mesa-drm-port.md` and the implementation report for the generated-view
patches and exact remaining admission work; no support level rises here.

### fx-radeonops continuation: classic WGL through the activated ATI server

The six classic-board fixtures connect production WGL to the complete
Mesa 7.11.2 radeon/r200 drivers, actual Linux 6.1.100 GEM/CS and ATI 6.14.6
PRESENT/PRESENT_WINDOW. They check fullscreen colour samples, two visible
window boxes, an untouched gap and untouched outside pixels. One classic
context also survives separate GPU reset and firmware freeze/thaw cycles
on the same server/epoch. Capability queries use storage-free original
Mesa objects and issue no kernel operation. The native LP64 DC/lease/wire
facade is supplemental; the canonical-surface model is not a physical
macrotiling/precision oracle. The missing full admission items and exact
commands remain in the implementation report and `mesa-drm-port.md`.

### fx-radeonops continuation: resized classic drawables on the ATI server

Recorded 2026-12-03. Classic test storage now honors raw tiling using complete
pinned Mesa 7.11.2 span helpers and independent address fixtures. The same
classic window context can change dimensions without replacing its screen
or GL context; original Mesa DRI2 invalidation consumes staged attachments,
and the actual ATI DDX presents each resized frame. Allocation/query/import
refusal and retry are covered separately. WGL routes resize through an
optional private module operation; modules without it return EOPNOTSUPP.
No public SDK/kernel ABI or ATI source byte changes. The connected model
remains limited in raster state/precision and the whole-family/output
admission rows remain open. Source records, exact host commands and lead
reruns are in `mesa-drm-port.md` and the continuation report.


### fx-radeonops continuation: frozen graph and raster boundary checks

The native Linux provider now tracks each CRTC's retained primary pin and
its suspended primary/cursor releases. Frozen CloseScreen retirement and
retry consume the recorded release without thawing the chip; force-mode
recovery/EnterVT reuse that CRTC's existing pin. The complete Linux source
views, listed patch and independent lifetime checks are recorded in
`f7-family-radeon-r300.md` and the Linux PATCHES/UPSTREAM ledger. Connected
classic fixtures also cover numeric raster/depth boundaries, scissor,
culling and flat shading through the original Mesa and ATI paths, as
specified in `mesa-drm-port.md`. Full precision and the later admission
rows remain open; this continuation raises no hardware-support tier.

### fx-radeonops continuation: connected clipping and strip fixtures

The classic connected gate now covers the original Mesa general vertex
record, six canonical clip planes, a behind-eye provoking vertex, culled
triangle-strip parity and clipped colour interpolation on all seven
classic fixtures and four visuals. The independent packet model keeps
homogeneous clipping before division and original flat colour across its
generated polygon. Source decisions and exact host precision limits are
in `mesa-drm-port.md`'s homogeneous-clipping continuation. The ATI/DDX and
kernel provider code are unchanged; this is additional host evidence, not
complete precision or whole-family operational admission. The later
admission obligations retain their order in the continuation report.
