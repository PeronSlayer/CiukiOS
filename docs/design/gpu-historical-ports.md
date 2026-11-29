# Historical GPU ports (fx-gpuhist)

## Trident native 32-bit visual binding (Round 13 continuation)

Research clock (`date -Is`): `2026-11-27T14:26:25+01:00`.
Compared the exact [original Trident DDX](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c#L164)
with the native adapters and Mesa colour renderer. The original has eight
32-bit RGBA visual templates and byte-correct back/depth allocation offsets,
but its 32-bit branch incorrectly reports a 16-bit colour buffer and ignores
the depth-loop variable. The native adapter's blanket 16-bit requirement
also makes the existing XP renderer (which requires four-byte colour)
unreachable. The shared GLX adapter confuses colour-buffer size with X visual
depth when the colour buffer includes alpha.

Decision: retain the whole original DDX and make explicitly listed CiukiOS
generated-view corrections: 32-bit buffer size and depth/stencil presence
matching its existing loop. Admit the existing 24-depth/32-bpp Trident
screen as well as 16/16, calculating stride and VRAM checks from cpp.
Keep S3's original 16/16 restriction. Do not change the native screen,
invent visual IDs, admit packed 24-bpp or claim a hardware renderer.
The [matching shared X server](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/glx/glxscreens.c#L279)
derives X visual depth from RGB component bits, independently of alpha;
the existing GLX binding must accept that alpha-only difference while
preserving exact RGB masks and all-or-nothing registration. Check original
DDX device-private cpp, pixel pitches, byte offsets, all visual variants,
native context creation/destruction and every setup OOM path in both
formats. Existing physical resource/clip/alias providers and XP flow-control
requirements remain mandatory; visual setup does not replace them.

## Trident i1 CPU submission flow control (Round 13 continuation)

Research clock (`date -Is`): `2026-11-27T13:32:34+01:00`.
Compared the actual `historical/trident_submit.c` executor and retained
original `blade_accel.c`/`trident_regs.h` with VIA's original
[VT8601A rev.1.82 manual](https://device.report/m/d3fa37cfc12b4eea6a4ad0b70eec9e76c7680b123496f8cabcf911099bc34730),
pp.113, 116–118. GE status at 0x2120 distinguishes command-buffer-full
(bit 25) from outstanding PCI writes (bit 23). Sequential vertex loading
can keep the setup engine busy until all three vertices arrive; waiting
for full engine idle between these words would stop forward progress.
The existing whole-primitive idle proofs remain necessary but do not
replace individual write admission.

Decision: the existing copied executor polls those two buffer status bits
before each i1 register write, through the SAME core's checked read/delay
services. Check the request deadline again after the status read. Use the
shared per-request poll budget so a stalled clock cannot allow unbounded
polling across words/primitives. Do not poll setup/raster busy bits inside
the vertex stream, reset an engine or program the hardware Wait Mask.
One complete, last-flagged triangle is submitted between full idle proofs;
the documented vertex/attribute capacity therefore suffices without another
queued triangle. A same-device read orders each preceding posted write,
as required by Linux's [device-I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html).
Do not apply these i1 bits to XP; its exact-chip write provider remains
required. Keep all pins and failed-write state for the existing cleanup.

This completes this CPU colour executor's buffer-admission step, not its
actual allocation/clip/alias providers, full family D5 or runtime admission.
No hardware-memory limit changes; Resource Kit `wrkc30_3.htm:426–436`
continues to assign graphics heap/mapping management to system/driver code.

### Cleanup callback exclusion

Research clock (`date -Is`): `2026-11-27T13:36:56+01:00`.
Compared the same core's cleanup paths against Linux's
[DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
and [object lifetime/reservation rules](https://docs.kernel.org/6.1/gpu/drm-mm.html#gem-objects-lifetime).
The retained pin/unpin callbacks exclude core reentry, but the preceding
idle/revoke callbacks still allowed a direct recursive core reclaim. That
could release tokens or erase pending state while the outer cleanup still
borrowed it. Native-server dispatch guards alone do not protect direct
core entry.

Decision: reuse the existing core callback exclusion around full-idle and
alias-revoke providers, including the server's global revoke callback.
Route core reuse/reclaim/close, native-server idle and both historical
family idle calls through one shared `dri1_dma_idle` helper. Keep cleanup
authority after generation loss; do not require live client admission for
idle/revoke. Refusal and positive provider errors keep the existing retry
semantics. No new lock, heap, owner, provider callback or public ABI.

## Physical completion polling (Round 13 continuation)

Research clock (`date -Is`): `2026-11-27T11:12:28+01:00`.
The S3 [ViRGE DB019-B data book](https://www.bitsavers.org/components/s3/DB019-B_ViRGE_Integrated_3D_Accelerator_Aug1996.pdf),
sections 15.6.2, 22 and 23, specifies command-DMA pointer equality,
eight free command FIFO entries, sixteen free S3d FIFO entries and engine
idle. Video DMA clears its enable bit on completion. The direct PDF fetch
was denied; those sections were readable in the indexed original manual.
Compare the retained original DRM `s3v_dma_is_ready` and DDX
`WaitDMAEmpty`, `WaitCommandEmpty`, `WaitIdleEmpty`: none alone covers all
these conditions. Bind physical 5631 idle to their conjunction, including
video DMA, with read-only ordered device accesses. Mask the documented
pointer bits (15:2), rather than the inaccurate `0x00fc` header constant.

The VIA [VT8601A rev.1.82 manual](https://device.report/m/d3fa37cfc12b4eea6a4ad0b70eec9e76c7680b123496f8cabcf911099bc34730),
pp.59, 62–64 and 113, documents i1 PCI/AGP completion and GE/buffer status.
For exact 1023:8500, poll all busy engines, command-buffer-full and posted
PCI writes, PCI transfer commands and all three AGP busy channels. The
current CPU-register renderer requires command-list buffering and AGP
channels disabled; refuse enabled modes without resetting or discarding
work. This includes the block-write busy bit omitted by upstream's
`BLADEBUSY` macro. No i1 status encoding is assigned to 9910 XP: its external
full-idle provider remains mandatory until its exact completion grammar is
recovered. Existing 2D support is unchanged.

Both physical callbacks keep the existing resource provider context, use
the retained mapping during close after admission/generation loss, and
recheck authority after each sample and delay. Bound by the existing
500-ms deadline, monotonicity, poll count and cumulative requested delays
even if the clock stalls; give a safe point every 10-us polling delay.
No reset, free, revoke, recursive close or cached idle result occurs here.
The Linux [device-I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html)
requires same-device reads to complete posted writes; the
[DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html) requires
allocations to outlive device access. Keep the existing shared transaction's
failure retention and mandatory verifier/revoke providers. These changes
provide completion glue, not runtime admission or full D5 authority.

## Retained upstream 2D restoration (Round 13 continuation)

Research clock (`date -Is`): `2026-11-27T10:47:23+01:00`.
The Linux [device-I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html)
requires a same-device read for posted-write completion, and its
[DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html) requires
storage to remain valid until device access ends. The retained
[ViRGE 1.10.4 source](https://www.x.org/releases/individual/driver/xf86-video-s3virge-1.10.4.tar.bz2)
uses `S3VGEReset` to restore accelerator registers and `S3VEngineReset` to
initialize its cached source/destination bases. The retained
[Trident 1.4.0 source](https://www.x.org/releases/individual/driver/xf86-video-trident-1.4.0.tar.xz)
installs `InitializeAccelerator` for Blade and XP. Online source-file
requests were unavailable; inspected those exact retained original units.
Both drivers' original Sync routines may reset on timeout and return void;
their return alone is not a full DMA/3D retirement proof.

Bind the physical transaction's `native.restore2d` to a private family port
entry calling these existing upstream routines directly. Require the SAME
retained transaction to be closing with native/server/device already
detached, and require the mandatory full idle provider before and after
restoration. Preserve the provider's original context and normalize positive
errors to failure. A failed proof or restoration retains the outer map,
native screen, storage pool and CPU exclusion for retry. Generation loss
closes admission but does not erase the retained cleanup authority. Never
call outer stop/sync recursively, clear a latched DDX fault, or use the 2D
Sync return as the full idle proof. Restrict this entry to the exact
implemented DRI chip IDs and XAA; existing 2D-only paths are unchanged.

ViRGE also resets its cached source/destination row bases to match the zero
bases written by `S3VGEReset`. Trident invokes its installed original
accelerator initializer and original XAA DisableClipping hook where present.
The existing bounded X server wait service supervises upstream accesses;
faults and recorded engine timeouts refuse hand-back. The physical full idle
provider remains responsible for engine/queue/DMA completion and posted
writes. The Resource Kit's read-only chapter 30 AGP section assigns mappings
and initialization to the system; it supplies no missing chip idle grammar.

Comparing the actual native service path exposed two additional requirements:
Trident's ordinary register/VGA callbacks reject a revoked registry
generation, and the original service's void delay callback discards errors.
During the direct restore call only, route byte/word/dword MMIO and VGA
ownership checks through the retained physical cleanup authority. Preserve
access widths with aligned, bounded ordered accesses. Latch the first
access/delay error, suppress later restoration accesses and return the latch
to the outer transaction even if upstream returned success. Delays retain
the existing 1-ms safe points and 50-us interrupt-disabled fallback, with
retained-authority checks at every safe point. Clear this temporary scope
after every upstream return; reset its error only for a fresh cleanup retry.
Ordinary 2D service behavior and registry admission are unchanged. No client
or normal submission receives this authority.

This supplies restoration glue, not automatic DRI registration, full D5
resources/grammar, revocation, client authority or hardware qualification.

## Physical I/O binding (Round 13 continuation)

Research clock (`date -Is`): `2026-11-27T10:03:50+01:00`.
The Linux [device-I/O contract](https://docs.kernel.org/6.1/driver-api/device-io.html)
requires ordered register accesses and a device read for posted-write
completion. The [DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
separates coherent store publication from completion; the
[PCI driver guide](https://docs.kernel.org/6.1/PCI/pci.html) requires enabling
the device, its resources and bus mastering through the PCI service.
Compared with the retained physical drivers, their DRI open entries still
accepted separate clock/MMIO/port callbacks despite owning those services.

Bind clock, bounded delay, ordered aligned 32-bit MMIO and logging directly
in each physical driver. Preserve the resource provider context for the
mandatory verifier, idle and revoke callbacks. Validate normal work against
the exact active registry/screen generation. During closing, use the same
retained mapping/lease authority even after registry generation loss; stop,
release and remapping remain blocked by the embedded transaction. This
cleanup authority does not reopen submission admission. No cleanup callback
calls the outer driver's stop/close recursively.

The exact CPU register set comes from retained original
`s3v/upstream/linux/s3v_dma.c` (subsystem and command-DMA controls only), and
from the independent Trident i1/XP colour decoders and their cited original
register documentation. The
[pinned ViRGE DRM tree](https://github.com/freedesktop-unofficial-mirror/mesa__drm/tree/b41983cae938f50772f2aabed6a3502101505b96/linux)
and original DDX web fetches were unavailable; retained original bytes were
inspected. ViRGE client state/geometry still goes through copied, verified
DMA. Trident status is read-only and i1/XP write sets are separate. Restrict
DRI open to the implemented exact-chip paths (5631, 8500, 9910); this does
not restrict the existing whole 2D drivers. VGA access exists only for
ViRGE's original CR66 reset path. Delays use the existing `hw_delay_us`
safe points, check generation before each step and after the final step,
propagate delay failures, and reject intervals beyond the DMA wait bound.

ViRGE's native DDX bus-master callback uses the existing
`ciuki_agp_pci_master` service with the retained display owner's exact PCI
record. That service enables upstream bridges and the requester via the
ported PCI core; no new config-cycle writer, AGP bring-up, GART or PCI scan
is introduced here. Missing service and every service failure refuse.
Trident's current CPU-register renderer has no bus-master request.

The shared PCI regression exposed a stale host fixture: `agp_test.c` still
stored expected AGP policy as a Boolean and expected the old off default.
The existing `system_settings.h` contract and R300 family contract already
use `agp=auto|0|1`. Correct only the fixture to retain the unsigned auto
state, test the documented default/override rules and round-trip all three
AGP states with every shadow/overlap state, comments and LF/CRLF. Production
settings and their public header stay unchanged.

The owner's read-only Windows 98 Resource Kit chapter 30, `wrkc30_3.htm`,
"Supporting Accelerated Graphics Port", assigns device initialization and
system-to-video mappings to the system. It is context for shared ownership,
not a register or completion specification, and is not copied into the tree.

Neither a memory fence nor existing 2D sync proves full 3D/DMA idle. Full
engine/queue idle, trusted surfaces/clips/LRU, alias revocation and the
production native/process frontend remain mandatory prerequisites. Direct
upstream 2D restoration is bound as described above. No permissive provider,
runtime/image admission or hardware result follows from this binding.

## Physical display transaction boundary (Round 13 continuation)

Research before implementation: the [Linux DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires allocations to outlive device access, while the [device-I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html)
requires a device read to complete posted writes. The [XFree86 driver interface](https://www.x.org/archive/X11R6.8.2/PDF/DESIGN.pdf)
retains the driver's screen through CloseScreen. Comparing those requirements
with `s3virge/driver.c` and `trident/driver.c` exposes an outer-lifetime gap:
the shared DRI transaction can refuse retirement, but the physical owners
previously did not consult it before LeaveVT, remapping or releasing leases.

Embed one immovable `gpuhist_dri_owner` in each existing physical owner.
Its private open entry accepts only the current active, unpaused modern
screen, exact framebuffer/register extents and registry generation, the
family's original-native adapter on that same screen/PCI identity, the
existing shared kernel storage provider and the family's fixed DMA table.
The caller supplies a measured storage budget and the still-mandatory full
verifier, bounded exact-chip full idle and alias revoke providers; the
physical driver binds its own clock, delay, ordered I/O and direct upstream
2D restoration as above.
No default provider or automatic open at 2D start is appropriate. The real
registry-backed liveness predicate must be used by the DRI transaction;
client metadata and a provider's claimed generation are insufficient.
The private `*_dri_describe` entry returns the current borrowed X port,
registry generation, register token and measured display extents, so the
trusted native frontend can configure its record without guessing hidden
physical state. This snapshot holds no independent lease; failure clears
it and open rechecks it under the same reservation.

Close this SAME transaction before CPU/2D hand-back, LeaveVT, release or
application-mode entry. A failed close, including after failed open, retains
all outer mappings, windows, leases and the native screen. An in-flight open
also blocks those operations. K2 scans the embedded owner through the
existing shared retained-owner list; no extra allocator, server, DRM core
or public ABI is introduced. Normal server extension shutdown must still
precede published DRI detach. Restoration callbacks must use their retained
native/physical authority directly, not recursively call the outer driver's
stop or CPU hand-back operation.

This closes the physical lifetime boundary, not the remaining full grammar,
trusted surfaces/LRU/clips, measured production storage policy, process/file
and native/PE/WGL frontend. It does not promote runtime/image admission.

Research clock: `date --iso-8601=seconds` → `2026-11-25T20:12:56+01:00`.
This implements the partial-source recovery authorized by `fx-gpuhist.md`.
It supersedes the *method restriction* of the source archaeology record;
it does not turn unfinished upstream code into qualified hardware support.

## Sources and platform contract

The next Round 12 continuation follows the retained `xf86dri.c` and
`drimodule.c` at the Trident pin above, and the wire records in the original
Mesa archive's `src/glx/x11/xf86dristr.h`/`xf86dri.h`. Online fetches of the
pinned units and release archives returned cache misses; the retained bytes
are the implementation reference. The DRI project's
[ViRGE](https://dri.freedesktop.org/wiki/S3Virge/) and
[Trident](https://dri.freedesktop.org/wiki/Trident/) status pages remain
readable and explicitly describe unfinished drivers and locking defects.
Decision: retain the whole loader/protocol units and their local-client
restriction, add bounded native extension dispatch and copied replies on the
existing server, and resolve windows only in the authenticated native client
namespace. Neither a protocol opcode nor an XID authenticates a display lease.
GLX visual records belong to the current server/screen generation and must
match actual screen visuals; no host-global borrowed table is a runtime
registration. These shared services do not by themselves admit GPU commands.

Round 12 continuation: the matching historical DRI providers require real
`CreateNewResourceType`, `AddResource`, `FreeResourceByType`, client teardown
and lookup services before their screen callbacks can be connected. The
[retained Trident server revision](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/GL/dri/dri.c)
and the [ViRGE revision](https://github.com/hatarch/dri-xc/blob/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/GL/dri/dri.c)
use the same DRIInfoRec layout (only notices differ in their dri.h files).
Online requests for these pinned files failed; the retained original files
were inspected instead. Resource semantics were checked against the original
`dix/resource.c` in the retained [X server 1.7.7 archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2):
unlink before deletion callbacks, exact type matching, several types per XID,
and invoke the registered destructor when resource allocation fails. Native
resource storage belongs to the existing serialized X server instance; it is
not a second server, an authentication mechanism or a hardware lease. Before
hardware resource destructors run, the owner must prove drain and revoke its
client mappings. Native limits fail recoverably and add no panic path.

The continuation adds shared `xddx/dix_resources.c` and `dix_legacy.c`:
256 native client namespaces, 64 resource types, at most 4096 resources and
borrowed windows, 16 old screen/window private indexes, and 16 block/wakeup
registrations. Resource IDs use the pinned 256-client XID partition (21
resource bits); invalid IDs, inactive clients and exhaustion refuse. These
are native server policy limits, not GPU or guest memory limits. Resource
destructors run after unlink, and client/screen teardown blocks new additions.
The existing stopped-screen path releases resources before extension close;
the tracked allocator refuses cleanup during resource/legacy callback dispatch.
Server close/destroy also refuse callback reentry before changing lifecycle
state, so a destructor cannot invalidate its own screen/allocator mid-call.
Old `DevUnion` slots never alias the existing keyed `PrivateRec` lists.
Window records, tree links and clip regions are borrowed from their caller
until explicit fini; no X protocol or window visibility engine is implied.
The block/wakeup dispatcher follows the registration/reverse-registration
ordering in original `dix/dixutils.c`; mutations take effect safely on a
snapshot of registration identities, and tree traversal has a hard visit bound.

`historical/dri_server.py` generates **whole**, namespaced compilation views
of the retained Trident revision's `dri.c`, `xf86dri.c`, `drimodule.c` and the
complete matching DRI headers, verifying all six original Git blobs first.
The two wire headers come from the SHA-256-checked original Mesa archive.
All three translation units and native `dri_frontend.c` link without section
removal against the actual shared native DIX/GLX/extension services and a
separately labelled host DRM model. All 60 native exports survive, with the
same i686 export set and no FPU instructions. The old DRIContextType widens
to intptr_t only for the host view; on i386 it remains the original int-sized
callback token. Protocol version 4.1.0 comes from the original wire header,
not the newer DRIInfo 5.4 record. No original byte or inventory hash changes.

The production shared server now retains extension dispatch callbacks and
allocates real bounded error/event ranges. Each audited native provider must
explicitly enable its extension; all other registrations stay undispatchable.
Dispatch accepts only a live registered ClientPtr identity, copies/aligned
requests (up to 64 KiB), checks length before any handler and bounds replies
with zero X11 padding. Failure publishes no partial reply. Dispatch, teardown
and allocator reentry are mutually excluded. Native window lookup resolves
only unambiguous borrowed windows in that client's namespace and supports
attribute-read access; client indexes copied into another record are refused.
Borrowed windows retain the native client's lifetime generation; recycling a
client slot exposes none of its earlier windows. New context IDs also refuse
IDs still reserved by borrowed windows, including stale or ambiguous records.
This is a private kernel frontend, not an X socket or guest-memory transport.

`xddx/glx.c` copies DDX configuration templates and the array of borrowed
private values into screen-owned storage. The native frontend must install
actual ScreenRec visuals, then bind one unique visual ID per template.
Publication is transactional and checks generation, masks, class and depth;
DRI refuses absent/stale GLX records. Up to 256 RGBA visuals are supported.
No desktop-to-native window/clip adapter or automatic visual synthesis is
implied. Real DDX registration must still call this interface at runtime.

The original loader now checks a generation-bound, live display-owner
provider and all 22 DRM imports before enabling the original protocol.
Missing imports and AddExtension OOM refuse and can be retried; extension
resources/handlers initialize once, reset unregisters handlers, and the next
generation resets its indexes. Protocol replies are initialized, swapped
version fields are correct, context IDs must belong to the calling client,
and drawable/context destruction cannot cross screens or clients. Repeated
drawable creation returns the existing hardware token with a bounded count.

The native view replaces the original drawable-lock forced takeover with
compare/exchange, at most 4096 attempts and 500 ms (both bounds apply).
Wrong-owner unlock leaves the lock unchanged. DRM lock/unlock failures retain
the lock reference and latch the server fault; no lower tree callback runs
after failed acquisition. This is a failure latch, not registry quarantine or
proof of device idle. The original close/destructor paths still ignore some
DRM failures and require owner preflight and error-retention binding.

The generated provider and `historical/dri_frontend.c` remain outside
production recipes. It is not linked or registered by the production build.
The host gate exercises both complete generations, native visual registration,
loader/import/OOM retry, original callbacks, malformed/swapped protocol,
client isolation/death and bounded lock failures. This does not authenticate
a display lease or supply runtime DRM operations: the model is still the
only DRM provider. Original DDX binding, actual window/clip/visual frontend,
DRM mapping/context/lock/SIGIO services, complete D5/resource checking, SAREA
conversion/ownership, flush/idle/revoke/quarantine and safe 2D handback remain
required before GPU admission. No user MMIO/DMA authority is added.

The [Mesa 6.5.3 release](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz)
contains the complete `s3v` and `trident` drivers and their matching Mesa core.
[Official release notes](https://docs.mesa3d.org/relnotes/6.5.3.html) date it
April 27, 2007, and publish MD5 `39f33ea64e34e2d5b20640b008b57649`.
Keep its original archive, distribution licence and per-file notices. A driver
directory from this release cannot use Mesa 7's private context ABI. Build it
with its own core and isolate its external symbols before linking other Mesa
libraries. No original source is rewritten in the vendor directory.

The [DRI branch record](https://dri.freedesktop.org/wiki/CvsBranches/) names
the unfinished side branches. The drm.git conversion survives in a
[read-only mirror](https://github.com/freedesktop-unofficial-mirror/mesa__drm).
Recovered files are checked against the pinned Git blob IDs, then SHA-256
manifested. A locally packed source snapshot is labelled as such; it is not
the lost original CVS release tarball. Its byte content, commit and retrieval
URL are recorded separately from Mesa's original release archive.

The shared GPU platform's D5 requires a kernel command verifier. Client MMIO
and executable DMA mappings are not admissible. Copy the entire submission
before validation; validate every opcode/register, target surface, stride,
clip, texture/depth range and ownership generation before the first hardware
write. Execute from kernel-owned memory only, with bounded FIFO/idle waits.
On timeout retain the allocation and quarantine ownership until the device
is idle; never free memory that a bus master can still read. Close, revoke,
allocation failure and 2D handback require separate tests. Reuse the shared
DRI1 ownership/interrupt services; do not introduce a second Linux platform.
No new panic paths or public ABI numbers are needed for source recovery.

## ViRGE / Trio3D

[Upstream status](https://dri.freedesktop.org/wiki/S3Virge/) identifies a
partial fixed-function renderer, missing features and 2D/3D locking defects.
The Mesa Makefile selects all fourteen translation units; preserve them all.
The DRM branch is `s3virge-0-0-1-branch`, commit
`b41983cae938f50772f2aabed6a3502101505b96` (upstream commit date
`2002-07-03T17:53:27Z`). It contains the six `s3v*` kernel files and its
templated DRM core. The branch entry reports DRM 2.0.0. SAREA/ioctl constants
must be compared with the Mesa client before connecting the transport.
Its DMA dispatcher trusts client commands and has unbounded waits; recovering
it is not a verifier implementation. Several driver files retain author-only
Max Lingua notices: preserve them without inventing an SPDX identifier or
claiming that another driver's licence applies to them.

The first model must consume the actual upstream triangle command stream,
then independently rasterize the chip's fixed-point setup registers and
compare pixels. A CPU triangle drawn by a replacement renderer is not that
test. Trio3D `5333:8904` and Trio3D/2X `5333:8a13` require exact-engine
evidence; the ViRGE support statement and current 2D DDX are insufficient.
Fog, texture corner cases, lighting/clipping and locking remain explicitly
partial. Current runtime admission stays closed until the verifier and owner
are connected and tested.

The host oracle compares **original**, unpatched client/module records:
`drmS3VInit` and `drm_s3v_init_t` have matching sizes and every field offset,
but the SAREA records disagree. Mesa's `S3VSAREARec` omits the module's initial
`dirty` word and trailing `vertex_prim`. Consequently `nbox` is at 0 versus 4,
and every following shared field is shifted. The recovered DMA file assigns
the private SAREA pointer but does not dereference these fields, so this oracle
does not establish a currently observed corruption. It establishes that the
declared shared records cannot be assumed compatible. The oracle reports this compatibility
gate open; it does not patch an unreviewed shared-memory ABI into agreement.

The private `sdk/mesa-historical` probes compile all fourteen upstream units;
their colour-only primitive uses the original emitter and vertex translator.
The new kernel-side helper validates exactly an 18-word `0xb53c..0xb57c`
colour/geometry packet, every edge row and reserved field. It admits no state,
addresses, texture, depth, DMA controls or kernel ioctl. It is a D5 building
block, **not a complete family verifier**. It is packaged inside S3.CKM by the fx-kmod integration directive; no
historical 3D client is registered by this change. The independent setup-register model uses the S3
[databook](https://vgamuseum.info/images/doc/s3/virge.pdf), sections 15.4.5.2
and 19.4 (read-only cached PDF, SHA-256 recorded in the report); it exercises
300 colour pixels, vertex permutations, negative colour deltas and malformed
packets. It does not qualify exact subpixel edge rules or other 3D states.

## Riva 128 / NV03

[Utah upstream](https://utah-glx.sourceforge.net/) distinguishes its XFree3
and XFree4 modules and names Mesa 3.2 as its dependency. Its
[FAQ](https://utah-glx.sourceforge.net/faq.html) describes Riva PIO without
DMA/AGP. The original source release candidates are
[`utah-glx-src-levent-20030220.tar.gz`](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/levent-20030220/)
(listed upload `2003-02-28T03:18:38Z`) and
[`utah-glx-nvworks-src.tar.gz`](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/).
Project-level MIT metadata does not replace inspecting NVIDIA and per-file
notices. Neither client bytes nor a source hash can be inferred from a release
listing. The recovered backend must have an actual NV03 triangle path; Mesa
nouveau's commented-out NV03 initializer and its NV04 path are not substitutes.
An eventual PIO verifier must restrict object classes and methods, patch all
surface/texture offsets from owned allocations and bound FIFO waits. It must
not expose the old X server's privileged mappings to applications.

## Trident Blade / CyberBlade

[Upstream status](https://dri.freedesktop.org/wiki/Trident/) identifies the
unfinished `trident-0-0-2` experiment. DRM commit
`774076fdf65587255ff17e9fcd53b842775eadbf` (upstream commit date
`2003-04-03T15:55:44Z`) contains `linux/trident.h`, `trident_drv.c` and the
templated core. The entry identifies Alan Hourihane and retains its original
permissive grant with the VA Linux warranty notice; it
reports DRM 1.0.0. Mesa selects five translation units and explicitly calls
this a CyberBladeXP driver. Its loader expects DDX 4.0.0 / DRI 3.1.0 /
DRM 1.0.0. Disabled texture initialization/state is an upstream limitation,
not completed by this port. Preserve the full attributed/no-publicity notice.

Its original direct MMIO helpers must become a copied register stream. The
verifier must restrict setup/state/vertex methods, require complete vertex
records, validate drawable dimensions/pitches and owned colour/depth ranges,
and prohibit arbitrary engine resets or global display programming. The chip
model must decode the emitted vertex FIFO and verify triangle pixels. Exact
Blade3D/i1/Ai1 coverage cannot be inferred from CyberBladeXP.

The recovered source has an additional limitation: `trident_draw_triangle`
in `trident_tris.c` has an **empty body**. A separate `DrawTriangle` routine
programs hardcoded coordinates. The private capture shim records its FIFO
without exposing MMIO, and the host decoder samples 115045 interior pixels
from the first hardcoded triangle. The normal callback emits zero writes.
This is evidence of the preserved experiment, not application rendering.
All five original driver units compile. Round 2 adds the matching whole
core/client host link and context lifetime tests described below; no kernel
owner, complete Trident verifier or runtime backend is supplied by the probe.

## Intel i740

[DRI Intel](https://dri.freedesktop.org/wiki/Intel/) explicitly excludes i740.
[XFree86 4.3 driver status](https://www.xfree86.org/4.3.0/Status17.html) and
the [vendor-authorized release announcement](https://www.redhat.com/en/about/press-releases/press-i740)
describe display acceleration, not a released OpenGL client. Utah's own list
names i810, not i740. No i740 GL client was established in the inspected Mesa
6.5.3/7.11.2 inventories. The bounded search result is **no open renderer
located**, not proof that no source exists anywhere. Keep the existing i740
2D path and software GL. There is no recovered command grammar on which to
base a renderer/verifier or first hardware triangle; do not relabel i810.

## SiS 315 / 330

[DRI SiS](https://dri.freedesktop.org/wiki/SiS/) excludes 315 and Xabre.
The [DDX author's documentation](https://xorg.freedesktop.org/archive/X11R7.5/doc/SiS.html)
and the existing byte-inspected `xf86-video-sis-0.12.0` distinguish the 300
renderer from preliminary `sis315` screen/SAREA/queue glue. Utah names 6326,
not a 315/330 renderer. No separately licensed vendor GL source payload was
located. This is **partial infrastructure, no open renderer located**; SiS300,
fbdev, DirectFB 2D and XGI branding cannot fill the missing client. Keep the
315/330 software descriptor. A verifier requires the missing exact command
definitions, not the SiS300 grammar. Round 18 derived those definitions from
SiS's own Windows ICD under the owner's interoperability decision
(`docs/design/sis315-3d-commands.md`) and added the renderer, verifier and
owner; see "Round 18". Round 19 admitted the 315/330 descriptor
(`R3D_UNQUALIFIED`, first-use functional test, fault containment), completed the
renderer with every feature the ICD drives on the chip and registered
`ciukigl-sis315.dll` with opengl32 (DRM family 17); see "Round 19".

## Completion ledger

| Family | Recovered / verified here | Still partial or absent |
| --- | --- | --- |
| ViRGE | Original Mesa release; historical DRM and complete DDX directory; all 14 client units plus complete matching core link; bounded staging/error rollback; explicit original SAREA field conversion; whole three-unit DRI host provider and shared native GLX/window/protocol services; actual 28-import shared DMA/SAREA adapter and kernel context/file ownership; whole original DRI DDX host/target binding with eight GLX templates, all 17 setup allocation failures, exact retained DMA INIT, staging-only buffer views, PCI-owner error handling and busy/revoke/lower-cleanup retention; mandatory verified-DMA publication, idle-before-alias-revoke reclaim, retained grant rollback and one stable final drain with retryable rejected-INIT cleanup; serialized copied 608-to-616 client-state submission with original client/DDX/kernel host and i386 layout oracles; colour primitive model and copied colour-state stream validator bound to the original DMA host gate; author-only notices accepted by the owner in Round 9; authenticated native client/file cleanup before DIX destruction, per-file alias/grant reclaim through the original ViRGE semaphore path, retained failure/revocation and foreign-file isolation; scoped ordinary context/drawable/fullscreen cleanup with one idle proof and retained preflight refusal | Production client/server SAREA lifetime and transport admission; target/WGL packaging, production DDX and physical BO/MMIO/registry owner binding, full D5 state/resource verifier and owner/revoke/hang integration; textures/depth/other states; board evidence |
| Trio3D/2X | Existing 2D path and bounded source search | Exact 3D engine/source coverage; no model triangle or runtime admission |
| NV03 Riva 128 | Rounds 14-15: whole Utah-GLX driver, Mesa 3.2 core and server GLX layer as one module built for the host, the native SDK and PE (pinned X11 client headers, committed generated decoder); capture transport, D5 verifier/executor and the retained 3D session (depth 15, copied streams, durable marker, VRAM claim, revoke, idle proof, 2D hand-back through the upstream `RivaResetGraphics`) in RIVA128.CKM on the production owner; chip model to a rendered triangle on the owner's own VRAM partition (see "Round 15") | opengl32/WGL family registration (a `cm_driver` for private DRM id 16 whose context is the Utah module's GLX path), the embedding server's XFree86 3.3 record layouts, exact-chip evidence (Round 16 records the frontend) |
| Trident | Original Mesa release, historical DRM skeleton and whole DDX/server source; all five client units and matching core link; the same complete DRI host provider, actual 28-import DMA/SAREA device adapter and guarded native teardown as ViRGE; original HIDE_X_CONTEXT swaps and three setup OOM rollbacks; complete original DRI DDX host/target-object binding with immutable version/exact register descriptors, native deferred loader startup, all fifteen setup OOM paths and retained DDX visual/info lifetime; i1/XP application colour triangles/quads; bounded Mesa CPU fallback for primitive/state/texture/depth paths; independent kernel decoder of both copied colour grammars with owned-surface/clip/vertex checks; copied submission and ordered colour execution on the existing shared DMA core, real context/file checks, bounded drain/deadline, retained write/revoke/idle failures and host pixel model; authenticated native client/file teardown, contextless alias/grant reclaim, native generation reuse and stable per-file destructor proofs; scoped ordinary cleanup and drawable/fullscreen refusal propagation | Hardware texture/depth, other Blade encodings, target/WGL packaging, production DDX and physical BO/MMIO/registry owner binding, full verifier/owner/revoke/hang integration and exact-chip evidence |
| i740 | Primary Intel/DRI/XFree86/Utah search; Mesa inventories; cached Intel 290617-003 API/performance manual inspected | No open GL renderer located; no source hash or first 3D triangle can be claimed |
| SiS 315/330 | Round 17 widened source search; Round 18: grammar derived from the vendor ICD (captures and disassembly, both chip classes) and written as `docs/design/sis315-3d-commands.md`; CiukiOS encoder and Mesa 6.5.3 render stage with swrast fallback; kernel verifier, executor and retained owner in SIS.CKM sources and the DDX queue writer; host chip model, triangle and feature scenes, owner lifetime, mutation sweep, vendor-vs-CiukiOS and Mesa-swrast diagnostics | Round 19: admission as `R3D_UNQUALIFIED` with the first-use functional test, the ICD's fog/stencil/culling/mipmap/two-unit/environment/format/32-bit depth/clipping sequences, `ciukigl-sis315.dll` (WGL, family 17) and the kernel-side swap done; hardware runs (exact-chip items E1-E13) remain |

Source recovery, compilation, verified model rendering, kernel-owner wiring,
target-module/ABI checks and real-board qualification are separate gates.
The report records the actual results per family. An absent first triangle
or missing upstream source remains open; neither compilation nor a capability
string closes it. The lane may say `LANE COMPLETE` only after all required
family work is done.

The Windows 98 Resource Kit was consulted read-only: `wrkc12_1.htm` separates
the 2D and 3D interfaces; `wrkc24_3.htm` describes incremental acceleration,
the shared DIB engine and display fallback. It supplies historical context,
not open driver code, chip command definitions or redistribution rights.
No book text or proprietary Windows payload is imported.

## Round 2: matching whole-client closure and lifetime

Research clock: `date -Is` → `2026-11-25T20:58:16+01:00`.

Recovered preserved CVS conversions of both original DDX branches:

| Family | Immutable upstream directory / date | Locally packed snapshot SHA-256 |
| --- | --- | --- |
| ViRGE | [s3virge](https://github.com/hatarch/dri-xc/tree/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/drivers/s3virge), commit `a592905214636cc30f941a0f9b921c5f4a4a5e6f`, `2002-07-03T17:53:27Z` | `aaaf92479a231cc82e9b95e2f11655b9a78483949618aec0a79755cba37e419e` |
| Trident | [trident](https://github.com/hatarch/dri-xc/tree/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident), commit `5311402930543531922c1dc7517f59086236178d`, `2003-05-09T09:02:51Z` | `593935c991fceadbe2cb345fad2576ec425f5fe62c362d4a9056b629bc4b218d` |

`third_party/historical-dri1-ddx` retains every file in each family directory,
their original notices, exact blob IDs and their matching `xf86drm.h`.
ViRGE also supplies the complete original hash/PRNG helper units to both
clients: 24 recovered files for ViRGE, 23 for Trident. These are locally
packed source subsets, not recovered original upstream release archives.
The file-content oracle checks every exposed byte against its immutable Git
blob and the snapshot. Several ViRGE 3D files still have only author comments;
the DDX's permissive 2D notice does not settle their redistribution licence.

The original [xf86drm.h](https://github.com/hatarch/dri-xc/blob/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/os-support/xf86drm.h)
defines `drmHandle` as unsigned long. Mesa 6 uses the fixed-width Linux
`drm_handle_t`. The record oracle therefore uses each original header rather
than redefining the old handle as the new type. Every screen-record field
matches on i386 (assembly constants, no target execution); native LP64
layouts disagree and cannot be used as a wire ABI. ViRGE's original DDX
SAREA agrees with its client, confirming that the module, rather than the
DDX, has the two extra words. The original module mismatch remains open.

Build all 180 matching Mesa core C units and seven common DRI units, plus
the complete original hash/PRNG helpers. The private loader shims expose
the original static driver tables without replacing any renderer logic.
ViRGE's obsolete exported screen bootstrap was disabled upstream; simply
compiling that unit let its unused callbacks disappear. Both whole host
modules now retain every compiled section and resolve every Mesa/DRI/libdrm
private symbol without host libGL or libdrm. Expat and the ordinary host C
and math libraries remain host dependencies. Per-family symbol maps isolate
all driver/core/utility/platform definitions, checked with `nm`.

Reuse the existing `sdk/mesa/dri_platform.c` device/libdrm personality. Its
`CIUKI_MESA_DRI6` compilation excludes only the Mesa 7 drawable wrappers;
its fake descriptors, RAM maps, command callbacks and vblank service are the
same implementation. No second kernel platform or device owner is created.
Trident's byte and dword MMIO helpers both use opaque copied captures;
ordinary RAM apertures in the screen test do not grant GPU access.

The matching core's texture callback contract (`main/texobj.c`) requires the
driver's DeleteTexture to destroy the core object as well as driver data.
ViRGE omitted this, retaining ten default/proxy texture objects per context.
The build copy now calls `_mesa_delete_texture_object`. It also releases the
texture heap and screen descriptors and initializes vertex stride on every
context. Trident now invokes its existing `tridentFreeVB`. Upstream bytes
remain unchanged, and every adaptation is listed in `PATCHES.md`.
The original [libdrm utilities](https://github.com/hatarch/dri-xc/tree/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/os-support/linux/drm)
keep their algorithms; their build copy checks PRNG initialization, frees
the temporary state and bounds the final iterator increment.

Host tests cover 32 repeated screen lifecycles, each screen allocation
failure, the first two context allocation failures, 16 repeated original
context constructors/destructors with zero tracked retained allocations,
descriptor close refusal, and the full hash utility API with 1024 full-width
keys. The hash tests include table/PRNG/bucket allocation rollback, collisions,
lookup/delete/iteration and teardown. These explicit counters complement
ASan/UBSan; they are not a LeakSanitizer pass or exhaustive context OOM proof.

The context test intercepts ViRGE's raw `ioctl(fd, 0x41)` reset and refuses
it. Upstream ignores that error; its DMA-get loop also lacks an error bound.
Neither path is ready for runtime admission. The host models have no hardware
execution authority, and these context tests do not invoke GL drawing.

### Required shared-service integration

The old DDX and templated kernel units are recovered but are **not yet built
or bound**. The current xddx headers/services do not supply the historical
server DRI ABI. Required contracts, with the original source definitions
retained in the recovered files:

- xddx: `DRICreateInfoRec`/`DRIDestroyInfoRec`, `DRIScreenInit`/
  `DRIFinishScreenInit`/`DRICloseScreen`, `DRIGetSAREAPrivate`,
  `DRIQueryVersion`, `GlxSetVisualConfigs` and the context/swap/init/move-buffer
  callbacks in `s3v_dri.c` and `trident_dri.c`. They must borrow the existing
  display owner's lease and publish copied screen/layout/clip records, with
  no new physical maps or parallel display owner. Trident also calls
  `DRIMoveBuffersHelper`.
- DRI1/linuxdrm: the old module's INIT/CLEANUP, MAP/BUF allocation and
  `drmDMAReq` request/send services need a binding to the shared DRI1 pool,
  copied commands and bounded waits. ViRGE's `s3v_dma`, `s3v_dma_init`,
  `s3v_dma_dispatch`, `s3v_do_cleanup_dma`, reset/status/lock helpers currently
  refer to the old templated `drm_device_t`/`drm_buf_t`/`drm_device_dma_t`,
  inode/file and wait/timer vocabulary. Importing its entire old DRM core as
  a parallel kernel platform is disallowed. IRQ/vblank must reuse
  `dri1_kernel_claim`/bind/release and the existing `dri1_driver` hooks.
- The module record bridge must represent all 72 INIT bytes, the validated
  i386 screen records and the SAREA revision conversion explicitly; copying
  the client record directly into the incompatible module layout is invalid.
- D5 remains family work: full state/texture/depth/resource grammar,
  kernel-owned command memory, lease-generation validation, idle-proved
  release, timeout retention/quarantine, revoke and 2D handback. The narrow
  colour packet helper cannot admit the rest of the recovered DMA stream.

The private `cm_dri_device` and `__DriverAPIRec` seams allow host work to
continue without inventing that server ABI. Native/PE target packaging and
WGL module selection follow the shared platform's D1 contract only after
those transport/verifier gates close. No runtime family is nominated here.

For NV03 the [Utah release listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/levent-20030220/)
is still readable but did not yield source bytes. An additional historical
[maintainer manifest](https://github.com/pld-linux/glx/blob/8549b70b378d56d6b8697d4114b1a717f353a76c/glx.spec)
identifies `glx-20000407.tar.bz2`, Mesa 3.1 and NV03 support, with recorded
MD5 `e822567d4f92a5f864b736f92df35d48`. The distfile endpoint failed DNS
from the sandbox; that MD5 is maintainer metadata, not a verified payload
hash or individual NVIDIA licence. No NV03 code or first triangle is claimed.
The [Debian woody source tree](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/)
provides another recovery route: its inspected top-level inventory includes
`mesa`, `servGL`, `libGL` and `LICENSE`, and the inspected
[`servGL/hwglx` inventory](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL/hwglx/)
includes `nv` beside `i810`, `sis6326`, `s3virge` and the other original
backends. Fetches of the actual `nv`, `mesa` and licence contents were
inaccessible; the original tarball download failed DNS. An inventory is
neither a per-file notice audit nor proof of a compatible complete payload.
i740/SiS315/330 retain the bounded negative primary-source findings above;
no renderer is inferred from 2D sources or from another engine's client.

## Round 3: bounded ViRGE client transport

Research clock: `date -Is` → `2026-11-25T21:09:45+01:00`.

Rechecked the [original module command definitions](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/s3v_drm.h),
the actual Mesa archive's `s3v_macros.h`, `s3v_context.c`, `s3v_inithw.c`
and `s3v_lock.h`, and the [unfinished upstream status](https://dri.freedesktop.org/wiki/S3Virge/).
The original constructor ignored reset failure; its DMA-get macro retried
without a bound, inspected an uninitialized granted count on failure, and
indexed the RAM map without validating the returned record. Send errors
were ignored and the staging buffer was immediately rotated.

Keep the whole renderer and change only build-copy transport glue:

- Acquire each of the two original 64 KiB RAM buffers with **one** shared
  `drmDMA` request. A successful zero grant is `-EBUSY`, never a retry loop.
  Validate count, index, exact size, map descriptor, alignment and distinct
  buffers before using either. No MMIO or physical DMA mapping is obtained.
- Send/reset/lock/flush/unlock use the existing `cm_dri_device.command`
  personality. Original ioctl numbers 0x41/0x4a/0x4b/0x4c become driver
  indices 1/10/11/12 with no payload, following `drmCommandNone`. The client
  header's stale CLEANUP index 1 is **not** used as a reset definition:
  cleanup is the module INIT command 0 with a typed `func` payload. The
  shared owner must distinguish the payload and command, and refuse all
  controls until its ownership/verifier gates are satisfied.
- Latch the first transport error and expose it on the private context;
  signal `GL_INVALID_OPERATION` through the matching Mesa core. Constructor
  failure invokes the original complete destructor. After a runtime error,
  emit/reserve/flush/control/acquire cannot write staging memory or invoke
  the transport again. Failed sends preserve the active buffer and count.
- Bound every packet reservation and emission; reject oversized, nested,
  unreserved or incomplete packets. Preserve the original register packing
  and triangle arithmetic. The primitive capture uses this same transport
  and the actual matching error service, with no empty core replacement.

The command callback must finish consuming/copying client staging bytes
before returning success and must itself have bounded owner waits. These
are requirements on the missing kernel bridge, **not** properties proved
by the host copy callback. Client checks do not verify untrusted GPU
commands, establish a lease, release DMA allocations or prove engine idle.
Spans/texture uploads and original driver locking still need the full
owner/error audit; no runtime driver nomination follows from these tests.

The current `xddx/include/dri1.h` only supplies the four generic lifecycle
hooks; it still has none of the historical `DRICreateInfoRec`,
`DRIScreenInit` or original `DRIInfoRec`/GLX services listed above. Retain
that exact dependency rather than binding historical DDX units to empty
callbacks. The original 2.4 DRM templates also remain outside the shared
6.1 linuxdrm vocabulary; no parallel legacy DRM core is imported.

Rechecked [Utah's FAQ](https://utah-glx.sourceforge.net/faq.html), source
listing, [DRI Intel](https://dri.freedesktop.org/wiki/Intel/),
[DRI SiS](https://dri.freedesktop.org/wiki/SiS/), the
[i740 release](https://www.redhat.com/en/about/press-releases/press-i740)
and [DDX author documentation](https://xorg.freedesktop.org/archive/X11R7.5/doc/SiS.html).
Utah source-byte acquisition and the bounded i740/SiS315/330 negative
renderer findings remain unchanged. The read-only Resource Kit display
fallback context was consulted again; no proprietary material is imported.

The private `s3v_records.c` converter now represents every common field in
the two **original** SAREA types explicitly, including all clip rectangles
and the texture-list sentinel. It initializes padding to zero and takes
module-only `dirty`/`vertex_prim` as explicit client inputs (Round 9). The
roundtrip test poisons source/destination padding, checks signed/large values
and every field, and compiles the converter for i386 without execution.
This removes the mechanical record-conversion task from the dependency
list; the owner still needs synchronized copies and command/resource checks.
The two module-only values carry no authority. It does not validate
the contents, authorize a command, synchronize SAREA access or alias the
client and module records. The incompatible-layout oracle stays intact.

An additional concrete NV03 recovery lead is the preserved
[Debian Utah snapshot 0.0-cvs-20010702-3](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/)
with its [hardware directory inventory](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL/hwglx/).
That inventory includes `nv`, `s3virge`, `i810` and `sis6326`, and bundles
a `mesa` directory. It does not list an i740/SiS315 renderer. Fetching the
`nv` directory, licence and original archive did not succeed in this run;
no file bytes, hash or NV03 licence is inferred from the inventory. Record
the exact version/path for subsequent acquisition rather than relying only
on the SourceForge release names.

## Round 4: CPU access and partial-constructor failures

Research clock: `date -Is` → `2026-11-25T21:22:46+01:00`.

Rechecked the [original Mesa release](https://docs.mesa3d.org/relnotes/6.5.3.html),
[DRI ViRGE status](https://dri.freedesktop.org/wiki/S3Virge/) and
[Trident status](https://dri.freedesktop.org/wiki/Trident/), then compared the
pinned archive's `s3v_span.c`, `s3v_texmem.c`, both context constructors and
the matching core's helper creation/destruction routines. The span templates
perform CPU framebuffer access after `HW_LOCK`, even when flush/lock failed.
Texture upload likewise ignores the lock error and clears dirty state.
Both constructors ignore all four helper-creation results; the matching
VBO helper also dereferences its first allocation without checking it.

Decision: retain the original templates/rendering and adapt their CPU-access
boundary to return before touching framebuffer/readback data on flush or
lock failure. Preserve dirty texture state on transport/unlock error.
Check helper, texture-heap and driver vertex-store allocation; unwind only
created helpers in reverse order. Restore the VBO helper's allocation-failure
return and rollback. These are private build-copy lifetime/error adaptations,
not a new renderer, public ABI or runtime admission. Host tests must exercise
the original callbacks and actual allocator failures, with every created
allocation returned to the screen baseline. This does not establish complete
OOM safety of the historical core's nested pipeline/attribute allocations.

The same audit found unchecked framebuffer/front/back/depth allocations in
both drawable factories and an omitted copy of Trident's existing `cpp`
screen field. Restore that record copy and release partially attached
framebuffers on allocation failure; do not supply Trident's absent span
callbacks. Tests cover each actual allocation for single/double buffering
and 16/24-bit depth, plus ViRGE's texture-bind OOM and six original CPU
texel conversions. The tests preserve original conversion results; they
do not establish GL texture-format conformance (for example, the original
luminance conversion uses its luminance value as alpha). No general texture
address/size verifier or kernel lease is supplied by these client fixes.

[Utah's FAQ](https://utah-glx.sourceforge.net/faq.html) was rechecked for its
different GLX/core model. The pinned Debian `nv` directory and archive index
were retried through the web tool and remain inaccessible. No source bytes,
licence or hash are inferred from those failed fetches. The Resource Kit's
`wrkc24_3.htm` display-driver/fallback section remains context, not a source
of renderer code; no proprietary content is imported.

## Round 5: drawable failure and current-context boundaries

Research clock: `date -Is` → `2026-11-25T21:43:11+01:00`.
Rechecked the [matching Mesa release](https://docs.mesa3d.org/relnotes/6.5.3.html)
and the pinned archive's `main/renderbuffer.c`, `main/context.c`, and both
original drawable factories/current-context callbacks. The software attachment
helpers return allocation failure, but `_mesa_add_soft_renderbuffers` discards
it. These clients request only stencil/accumulation from that wrapper; call
those existing helpers directly and unwind the partial framebuffer on failure.
Preserve the original software renderbuffer storage and rendering functions.

The matching core explicitly accepts a null context in `_mesa_make_current`.
ViRGE's callback dereferences its drawable before reaching that branch; move
the null handling before any drawable access. This version of the core's
binding service returns void; no boolean result is inferred from later Mesa.
These are private build-copy adaptations, not a new renderer or public ABI.
The upstream [ViRGE](https://dri.freedesktop.org/wiki/S3Virge/) and
[Trident](https://dri.freedesktop.org/wiki/Trident/) limitations remain.

The same original core's `_vbo_CreateContext` ignores allocation failure in
`vbo_exec_vtx_init`; test its third allocation and call its existing destructor
if `buffer_map` is absent. After successful attribute initialization,
`_mesa_initialize_context` frees the shared group on dispatch allocation OOM
and continues into table initialization. Instead call its complete original
`_mesa_free_context_data` and return failure. That destructor also decrements
the shared group's reference count, preserving an existing sharing context.
These tests cover the two dispatch allocations and the VBO allocation
boundary; they are not an exhaustive core-initialization OOM qualification.

## Round 6: shared-state and texture-initialization rollback

Research clock: `date -Is` → `2026-11-25T21:55:21+01:00`.
Rechecked the [Mesa 6.5.3 release/checksum](https://docs.mesa3d.org/relnotes/6.5.3.html)
and its exact `main/context.c`, `texstate.c`, `texenvprogram.c` and `texobj.c`
bytes. Several shared hash-table allocations are unchecked; their cleanup
also omits the ATI shader table. Check every table immediately and use the
existing partial shared-state cleanup before any attributes acquire references.
Test every allocation from the real core constructor through entry to attribute
initialization, without replacing any helper with a successful stub.
The original texture-object factory also initializes an unchecked malloc
result; return NULL before that initialization so its existing callers can
take their checked failure paths.

Texture initialization creates the texenv cache and five proxy objects. Check
the cache allocation, clear proxy pointers after its existing partial cleanup,
and guard absent proxies/cache storage during destruction. At the existing
attribute-init failure boundary all preceding attribute initializers have run;
use the full original context-data destructor instead of freeing an existing
sharing group's storage. Balance each context's actual texture-unit bindings
when destroying it, so failed and successful shared construction preserve the
surviving context's texture references. This does not qualify shared resident
ViRGE textures, command verification, or earlier attribute initialization OOM.
All adaptations remain exact-match checked build-copy glue; no archive or
installed public SDK header changes. Shared-platform D5 and section 6 still
require complete kernel verification and real owner/quarantine services before
runtime admission. The unfinished [ViRGE](https://dri.freedesktop.org/wiki/S3Virge/)
and [Trident](https://dri.freedesktop.org/wiki/Trident/) paths remain explicit.

The bounded application-path probe uses Khronos's original
[glVertexPointer](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Refpages/main/gl2.1/glVertexPointer.xml)
and [glDrawArrays](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Refpages/main/gl2.1/glDrawArrays.xml)
contracts: enable a tightly packed three-component float array and draw three
vertices as `GL_TRIANGLES` with constant colour. Use the real current-context
and namespaced dispatcher, ordinary RAM staging and the existing transport
callback. It must not call the primitive probe directly or substitute a
renderer. Inspect the original pipeline failure before any adaptation; this
experiment alone does not admit hardware or a complete command stream.

The first real `glDrawArrays` attempt stops in matching-core
`vbo_exec_array.c:115`: `bind_array_obj` writes `VERT_ATTRIB_MAX` (32) pointers
into its 16-element `generic_array`, then corrupts the following array state.
The original `vbo_exec.h` defines separate 16-element legacy/generic mirrors;
bound the copy by the actual generic mirror's element count. Preserve the
original per-attribute mapping, API and renderer; keep nonrecovering UBSan on.

With that original-array bound restored, the ordinary and fault-instrumented
whole ViRGE modules execute the API draw with no GL error or software fallback.
Retain this as a permanent regression, decoding the copied triangle packet with
the same independent S3 setup-register model used by the primitive probe. Share
that test-only decoder and test all six vertex permutations through the actual
GL dispatcher. Require bounded, recognized model packet headers and actual
copied transport, 300 covered pixels and the expected constant colour. This is
a host GL colour-triangle gate, not a complete state/resource/texture verifier,
kernel execution, WGL packaging or exact-chip qualification. No renderer code
or private core ABI is replaced.

## Round 7: earlier attribute initialization failures

Research clock: `date -Is` → `2026-11-25T22:13:16+01:00`.
Rechecked the [original Mesa release/checksum](https://docs.mesa3d.org/relnotes/6.5.3.html)
and inspected the pinned `context.c`, `bufferobj.c`, `eval.c`, `light.c`,
`matrix.c`, `queryobj.c`, `program.c` and their private declarations. The
context's original attribute initializer ignores evaluator storage failure,
dereferences unchecked buffer/lighting/matrix allocations, and accepts missing
program error-string, query-table and default-array storage. A successful
context must have all of its original required attribute storage.

Use checked boolean results for the three private evaluator/lighting/matrix
initializers, and check the other original attribute allocations at their
context call sites. Their matching declarations change only in extracted
build copies. On failure use the existing full context-data cleanup, guarding
absent lighting lists, matrix stacks, buffer objects and query tables. Preserve
every original allocation and rendering operation on success. Fail every real
constructor allocation, including shared construction, with a surviving
context's reference counts and allocation balance checked independently.
These are original lifetime/error adaptations, not replacement renderers.
They do not supply missing shared-server services, resident-texture ownership,
kernel verification or admission; the platform D5 and section 6 still apply.

The same pinned `t_pipeline.c` discards every stage's existing boolean create
result. Several stage constructors also ignore failed vector/temp storage.
Propagate the original stage results, include the failed stage in partial
destruction, and propagate pipeline failure through the original TNL and
Trident constructors. Check all original vertex/normal/light/fog/texgen/
texmat/point/program-stage allocations without changing successful rendering.
Sweep every allocation in the complete driver constructor, including Trident's
second pipeline installation, in ordinary and instrumented modules and both
shared-context modes. This tests the actual default driver configuration;
alternate program-cache configurations and later GL-call allocation paths
remain separate gates.

The complete-constructor sweep reaches the original `imports.c` aligned-free
implementation with NULL after a failed vertex-stage vector allocation. Its
fallback implementation subtracts an address-header size and dereferences that
invalid address. Return immediately for NULL before this arithmetic, preserving
all non-NULL allocation/free behavior and the original stage destructors.

The software-setup constructor also ignores its nested TNL clipspace buffer
allocation. Check that original buffer after `_tnl_init_vertices` and return
failure to the driver's existing subset destructor. No alternate storage or
success stub is supplied; this check covers the default constructor path.

ViRGE's original texture-function initialization binds the two default texture
objects through a void callback. Its already-checked driver-private allocation
reports Mesa OOM, but construction ignores that error and continues to DMA.
Check the real context error immediately after texture-function initialization
and use the original destructor before transport on failure. Keep the original
callback and successful texture-object initialization unchanged.

The final host gate passes every one of 554 unshared / 534 shared complete
ViRGE constructor allocations and 585 / 567 complete Trident allocations in
both ordinary and fault-instrumented whole modules (4480 injected failures).
Each failure returns no published context, retains no tracked allocation and
preserves the surviving group's five default-texture and three default-program
reference counts. Separate matching-core sweeps cover 473 / 455 allocations
per family plus cache/proxy failures. Both ViRGE whole modules still perform
six real GL colour draws each into the independent 300-pixel register model.
This qualifies the tested 16-bit default visual/configuration, not every GL
allocation path, shared resident textures, resource extents or runtime binding.

## Round 8: preflight original ViRGE texture and span extents

Research clock: `date -Is` → `2026-11-25T22:33:55+01:00`.
Rechecked the [original Mesa release/checksum](https://docs.mesa3d.org/relnotes/6.5.3.html)
and its pinned `s3v_texstate.c`, `s3v_texmem.c`, `s3v_context.h` and matching
`dri_util.h`. The original uploader computes a rounded eight-byte destination,
then writes packed pairs of 16-bit texels without checking the framebuffer,
heap or allocation end. It validates neither the level count nor every level
before starting writes. Its colour-index case constructs an absolute CPU
pointer from a GPU offset. The [upstream status](https://dri.freedesktop.org/wiki/S3Virge/)
already describes an unfinished driver; source recovery does not authorize
these accesses.

Decision: add private client-side preflight to the existing upload boundary,
before allocation/LRU work and again after the existing allocator selects a
block. Validate the declared RAM mapping, heap, block, total size, level range,
all selected image dimensions/formats and every rounded destination before
the first lock or texel write. Preserve the original six packed converters.
Reject the unsafe colour-index path and odd texel counts (the original loop
silently drops the final texel), rather than inventing an upload algorithm.
On refusal keep dirty images and destinations intact and use the existing
sticky GL/transport error. Validate all selected levels as one operation.

This is a memory-bound client guard over trusted matching-core image storage,
not a kernel resource/lease verifier. The declared image pointer/size cannot
prove that application-supplied storage is owned; matching Mesa owns that
storage. Shared resident-texture heaps, padded mipmap layout correctness,
texture hardware state and original DDX/kernel ownership remain separate.

The same source audit found that original span callbacks form framebuffer
pointers before validating their drawable/clip/offset/pitch extents. The
matching `spantmp_common.h` subtracts the drawable origin from absolute clip
rectangles; colour-front, colour-back and depth callbacks use three different
row-stride formulas. Add a private span-entry guard using those exact formulas
and contained clip rectangles, before the original pointer arithmetic and
CPU-lock request. Preserve every original callback and pixel conversion.
Declared screen/drawable/clip arrays come from the trusted loader; this does
not validate arbitrary GL pointer/count arguments or replace copied kernel
resources. Refuse malformed metadata with the same sticky error, preserving
readback output and framebuffer bytes.

The complete ordinary and instrumented ViRGE modules each exercise 37 bad
existing-block records, 31 refusals before allocation, and the real original
allocator/LRU/destructor with both a valid block and a deliberately
out-of-heap selection. Exact-end and rounded destinations have positive
tests. Every existing packed-format gate remains. Each module independently
refuses 1254 span callbacks across front/back colour and depth; positive
cases cover nonzero origins, padded back pitch, empty clips and exact mapping
ends. The i386 gate compiles the private guards without executing an adapter.

The pre-allocation refusals make no allocation, LRU change, lock or write.
If the original allocator selects an invalid block, it has already linked its
owned texture before the second guard runs: no CPU lock or texel write occurs,
dirty images remain set, and the original texture destructor releases the
block and list entry. The host test proves allocation balance through that
cleanup; it does not claim automatic rollback of every field on refusal.

## Round 9: original DMA module and shared ownership services

Research clock: `date -Is` → `2026-11-26T09:32:29+01:00`.
Round 9 supersedes the earlier licence gate: the owner accepts the ViRGE
files' author-only notices. Preserve Max Lingua's attribution verbatim in
credits and source/image inventories; do not assign an invented licence.
`dirty` and `vertex_prim` are client inputs. Conversion never makes them
trusted, and neither field can authorize register or DMA writes.

The pinned [original s3v module](https://github.com/freedesktop-unofficial-mirror/mesa__drm/tree/b41983cae938f50772f2aabed6a3502101505b96/linux)
controls the hardware algorithm. Its `s3v_dma.c` dispatches one buffer, looks
up kernel-created `_DRM_SHM | _DRM_CONTAINS_LOCK` SAREA, and uses the final
DMA buffer as a physical-address table. `drm_dma.h:430–502` grants buffers
from the core freelist and assigns the requesting process. `s3v.h` explicitly
sets `__HAVE_DMA_IRQ` to zero: its timer/poll path must not acquire a made-up
hardware interrupt handler. Use the shared DRI1 wait/IRQ services when a
module actually supplies hooks; do not compile another DRM template core.

Implement shared private DMA ownership/map services beside `dri1_irq.c`,
then compile the complete original `s3v_dma.c` through a checked build view.
Replace only platform services and the documented unsafe assumptions: bound
all waits (including a stalled clock), propagate semaphore/MMIO errors,
remove the automatic reset of an unproven busy DMA engine, clear the freed
private pointer, and validate all init/submission records before entering
upstream. Keep all original functions and dispatch register order. Buffers
mapped to clients are staging; device-readable buffers are separate kernel
allocations. Copy the payload and SAREA, verify the immutable copies before
the first dispatch write, and recheck the active generation after verification.
A timeout/revocation retains DMA memory until the provider proves idle.
The original `drm_dma.context` is a hardware context while buffer grants use
the requesting process/file owner. A required provider callback authenticates
that relationship; the adapter never equates the two ID spaces. Original
printk/error/status lines use the provider's logger and authenticated owner
ID; the upstream disabled debug stream remains disabled. The existing native
X-server 500 ms engine budget bounds the new platform waits, with a separate
poll limit for a stalled clock; these host gates do not calibrate hardware.
The platform verifier is mandatory; this interface does not pretend that the
existing colour-packet validator implements the full ViRGE command grammar.
These are host-testable private services, not a new public ABI or a runtime
admission decision.

The [DRI project](https://dri.freedesktop.org/wiki/CvsBranches/) places ViRGE
on the old side branch; its [status](https://dri.freedesktop.org/wiki/S3Virge/)
distinguishes the later Mesa import from the historical DDX/DRM pair.
The two matching X-server pins are the already retained DDX commits
`a592905214636cc30f941a0f9b921c5f4a4a5e6f` (ViRGE) and
`5311402930543531922c1dc7517f59086236178d` (Trident), with sources under
`xc/programs/Xserver/GL/dri/`. X server 1.7.7's available DRIInfo 5.4.0 is
not their version: it changes callback prototypes and the framebuffer address
type. Do not substitute that source or implement success stubs. Round 9's
module recovery remains a separate prerequisite when pinned bytes cannot be
obtained. The integration branch is inspected read-only because the task's
explicit no-merge rule takes precedence over the directive's merge command.

### Exact Trident upstream gaps (Mesa 6.5.3)

The [release's source](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz)
selects exactly `trident_context.c`, `trident_state.c`, `trident_vb.c`,
`trident_dd.c` and `trident_tris.c`. All five are retained and built with the
matching complete core; no new rendering algorithm fills these gaps:

| Original function / location | Exact upstream behavior |
| --- | --- |
| `trident_draw_triangle`, `trident_tris.c:431` | Empty body. Ordinary application triangles emit nothing. |
| `trident_draw_point` / `trident_draw_line`, `trident_tris.c:416/423` | Only obtain the MMIO pointer and cast it to void. No primitive output. |
| `tridentResetLineStipple`, `trident_tris.c:1055` | Obtains/casts the context; hardware counter reset is only a comment. |
| `tridentRenderFinish`, `trident_tris.c:1049` | Its sole `_swrast_flush` call is guarded by `if (0)`. |
| `tridentDDInitExtensions`, `trident_dd.c:98` | Intentionally empty: upstream advertises no driver extensions. |
| `tridentUnbindContext`, `trident_context.c:347` | Returns `GL_TRUE`; performs no hardware operation. |
| `tridentDDInitSpanFuncs`, `tridentDDInitTextureFuncs`, `tridentInitHW` | Declared in `trident_context.h`, no definitions in the complete original driver. Span/texture initialization calls are under `#if 0`; `tridentInitHW` is never called. No span or texture source unit ships. |
| `tridentUpdateWindow`, `tridentUpdateViewportOffset`, `tridentUpdateTextureState` | References only in disabled blocks (`tridentMakeCurrent` / `tridentRunPipeline`); no definitions ship. |
| `tridentRasterPrimitive`, `tridentDDSetDrawBuffer` | Definitions are present under `#if 0`; raster selection is commented out and draw-buffer selection is not registered. |
| `tridentDDUpdateHWState`, `trident_state.c:493` | Clears `new_state`; all listed alpha/depth/fog/clip/polygon/cull/mask/stipple updates and final emission are disabled. `tridentUploadHwStateLocked` separately emits command-D/full-screen clips only, then clears dirty bits. |
| `tridentCreateContext` | SAREA setup, texture heap/LRU creation and span/texture initialization are disabled. |

`DrawTriangle` is a separate hardcoded debugging experiment; the quad emitter
is active. Neither supplies the empty ordinary point/line/triangle functions.
These facts agree with the [DRI author's unfinished status](https://dri.freedesktop.org/wiki/Trident/).
Implementing missing rendering requires the lead/owner's separate directive.

### Round 9 source search ledger

| Source checked | Result and boundary |
| --- | --- |
| [Utah upstream](https://utah-glx.sourceforge.net/), [FAQ](https://utah-glx.sourceforge.net/faq.html) | NV03/Riva source candidate; matching Mesa 3.2 dependency. Hardware lists name i810 and SiS6326, not i740/315/330. |
| [Utah Debian snapshot](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL/hwglx) | Exact browsable directory inventory: common, i810, mach64, mga, nv, s3savage, s3virge, sis6326. No i740/315/330 directory in this snapshot. Original archive transfer remains unavailable; no verified vendored NV03/core bytes. |
| [SourceForge releases](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/), [levent source](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/levent-20030220/), [nv-works](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/) | Source release listings are readable; archive payloads are not obtained. The CVS browser and CVS snapshot endpoint are inaccessible. |
| [PLD source archive](https://distfiles.pld-linux.org/distfiles/by-md5/e/8/e822567d4f92a5f864b736f92df35d48/glx-20000407.tar.bz2), [Debian original archive](https://archive.debian.org/debian/pool/main/u/utah-glx/utah-glx_0.0-cvs-20010702.orig.tar.gz) | Transfer fails (shell DNS, web inaccessible URL). Archive existence metadata does not establish a payload hash. |
| [DRI CVS branch catalogue](https://dri.freedesktop.org/wiki/CvsBranches/), [Intel status](https://dri.freedesktop.org/wiki/Intel/), [SiS status](https://dri.freedesktop.org/wiki/SiS/) | i740 and 315/Xabre excluded by project status. No exact-engine open client established. Branch browsing itself is inaccessible; do not claim all historical CVS contents were inspected. |
| [XFree86 Intel status](https://www.xfree86.org/4.3.0/Status17.html), [DRI guide](https://www.xfree86.org/4.3.0/DRI.html), [Debian XFree86 source](https://sources.debian.org/src/xfree86/4.3.0.dfsg.1-14sarge7/) | Distinguish display support from GL. Debian contains a nested 59,789,181-byte source archive, not browsable renderer files; the archive was not acquired. |
| [Intel-authorized release](https://www.redhat.com/en/about/press-releases/press-i740) | Releases the i740 XFree86 display driver. It does not supply an i740 OpenGL implementation. |
| [SiS DDX author documentation](https://xorg.freedesktop.org/archive/X11R7.5/doc/SiS.html), [author site](https://www.winischhofer.net/linuxsispart1.shtml), [vendor support](https://www.sis.com/support/) | First document confirms the display/2D family coverage; author/vendor download endpoints are inaccessible. Existing retained `sis_dri.c` contains preliminary `sis315` screen/queue plumbing, not the missing GL client. |
| [Mesa 6.5.3 original archive](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz), retained Mesa 7.11.2 inventory | No `i740`, `sis315` or `sis330` client directories; original Mesa 6.5.3 archive identity is checked by the host suite. No different chip is substituted. |

Conclusion: **no open i740 or SiS315/330 renderer located in the sources that
could be inspected**. Source/download failures leave part of the requested
exhaustive search open; they do not establish universal nonexistence.
NV03 source is positively identified but its complete verifiable payload/core
still needs acquisition. The report retains exact failed curl commands.
The supplied Resource Kit was read at `wrkc12_1.htm:10–25` and
`wrkc24_3.htm:202–212` for display fallback context; no private media is copied.

## Round 10: renderer additions and matching server source recovery

Research clock: `date -Is` → `2026-11-26T14:53:00+01:00`.
The Round 10 owner/lead amendment authorizes new renderer code. Earlier
statements that forbid filling upstream gaps describe the previous rounds.
Vendor originals remain unchanged; additions belong in `sdk/mesa-historical/`
and checked adaptations apply only to temporary compilation copies.

Register sources reviewed before implementation:

- [Original Mesa 6.5.3](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz),
  `trident_tris.c:279–413,438–549`: CyberBladeXP command/vertex register
  ordering, independent triangles and application quad vertex serialization.
  `trident_state.c` supplies viewport/color packing; the pinned historical
  `trident_dri.c:473–535` establishes that DDX pitches are pixels, offsets
  bytes and `cpp` is bytes per pixel. Multiplication by four in the original
  experimental quad cannot be generalized to other formats.
- [VIA VT8601A rev. 1.82](https://www.bitsavers.org/components/viaTechnologies/VT8601A_Apollo_PLE133_North_Bridge_200110.pdf),
  pp. 112–118, readable through its [text mirror](https://device.report/m/d3fa37cfc12b4eea6a4ad0b70eec9e76c7680b123496f8cabcf911099bc34730):
  CyberBlade i1 uses primitive attribute/type at GEbase+30/+3C and an
  ascending sequential input window. These are different from the XP
  experiment's +18/+1C and repeated vertex ports. No XP packet is admitted
  as an i1/Blade3D packet merely because the names are related.
- [Intel support record](https://dri.freedesktop.org/wiki/Intel/) names the
  missing i740 developer manual 290617. A new exact 290617-003
  [manual lead](https://bugs.freedesktop.org/attachment.cgi?id=143001)
  was found, but the payload endpoint returns HTTP 403; register bytes
  have not been inspected. i810 packet locations cannot be assumed.
- [SiS status](https://dri.freedesktop.org/wiki/SiS/) and the
  [original DDX author's documentation](https://xorg.freedesktop.org/archive/X11R7.5/doc/SiS.html)
  distinguish the missing 315/Xabre renderer from 300-series support.
  Existing queue/2D definitions do not document a 315/330 3D vertex stream.

Initial implementation boundary: application-driven XP and i1 colour triangles
through the existing Mesa TNL framework and a bounded copied packet sink,
with explicit refusal of unsupported render state and invalid resources.
This supplies a missing callback, not texture/depth completion or hardware
admission. Preserve software display operation while runtime owner/verifier
integration is unfinished. No success stubs or fabricated register definitions.

The i1 addition follows pp. 115–118 (SE colour/XY stream and primitive
completion), 126/128 (polygon, clipping) and 133 (stride, pixel format and
buffer base). `blade_xaa.c:147–177` confirms GEbase 0x2100 and pixel-stride
units. It supports ARGB8888/RGB565 destination records, colour interpolation
and finite clipped coordinates, with no depth/texture operation enabled.
It is restricted to the documented i1 device 1023:8500. Other Blade engines
require their own register proof; no broad PCI-family admission is added.

The matching Mesa template `tnl_dd/t_dd_vbtmp.h` never populates the old
Trident setup table's stride column. The tiny-vertex emitter advances by
four DWORDs regardless of its stride argument; larger formats use padded
slots. The checked build adaptation assigns a 16-byte tiny stride or the
existing 64-byte allocation stride, for every context. This fixes the
unaligned/incorrect vertex indexing exposed by the first actual GL draw.
The original transform, clip, lighting, colour conversion and TNL traversal
remain the source of application vertices; no software triangle is used to
produce the hardware stream.

### Round 10 extended source search

The connected GitHub reader inspected all 148 branches of
[the DRI XFree86 conversion](https://api.github.com/repos/hatarch/dri-xc/branches?per_page=100),
all 136 branches of [the old DRM conversion](https://api.github.com/repos/freedesktop-unofficial-mirror/mesa__drm/branches?per_page=100)
and all 185 branches of [the old Mesa conversion](https://api.github.com/repos/freedesktop-unofficial-mirror/mesa__mesa/branches?per_page=100).
No branch names identify i740/sis315/sis330; this is branch-name evidence,
not inspection of every file/commit. The XFree86 main and `nv-0-0-1-branch`
`xc/lib/GL/mesa/src/drv` directories contain i810/i830 and sis, with no
i740/315/330 client directory. The retained Mesa 6.5.3 archive and 7.11.2
inventory agree. `sis310_accel.h` provides only an explicitly uncertain
`A3D_FUNCTION`/`CLEAR_Z_BUFFER` opcode and queue/status bits; it does not
specify a 315/330 vertex/state/texture packet. SiS300 fields cannot fill that
gap. The vendor support endpoint is inaccessible; no vendor Linux GL source
was obtained. These searches establish no recovered exact-chip GL client.

Utah upstream/FAQ and the source release listing were checked again.
[Debian's original upload record](https://lists.debian.org/debian-devel-changes/2000/08/msg01622.html)
adds an exact older archive candidate, `utah-glx_0.0-cvs-20000813.orig.tar.gz`
(3,224,039 bytes; metadata MD5 `320a9eba59457822652e0b9c88c17412`).
It is a retrieval lead, not acquired bytes or a SHA-256/licence audit. The
CVS browser and Debian NV directory remain inaccessible. GitHub searches
for `utah-glx`, `glx-xf4`, `servGL/hwglx` and `sis315_dri` found no recovered
driver; the `utah-glx` repository search finds PLD's packaging record only.
No NVIDIA renderer is reconstructed from a newer engine's driver.

The connected GitHub source tool recovered **all eight files** of each
matching `xc/programs/Xserver/GL/dri` directory at the existing ViRGE and
Trident pins. Every original byte count and Git blob identity is verified;
manifests and deterministic locally packed snapshots include them. These
are the actual old modules, not X server 1.7.7 substitutes. The two DRI
implementations need one selected server provider; they must not be linked
twice under identical external names.

The complete core namespace also isolates ELF COMDAT group signatures, as
specified by [LLVM](https://llvm.org/docs/LangRef.html#comdats) and supported
by [objcopy symbol renaming](https://sourceware.org/binutils/docs/binutils/objcopy.html).
The same source paths give ASan's private globals identical group keys in
both cores even after external names are separated. Rename the remaining
local signatures per family, retain both complete cores and instrumentation,
and verify both `nm` definitions and group-key separation. No sanitizer
policy is weakened to solve the discarded-section link failure.

Integration credit/release gates exposed an omitted `linux-sata` import.
The retained manifest/README, [v6.12 donor](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_sil.c)
and canonical driver-source glob establish that its sequence adaptations
are compiled. Add only its existing credit, CD source prefix, release
classification and three licence/provenance paths; change no storage code.

## Round 11: Trident primitive completion and checked Mesa fallback

Research clock: `date -Is` → `2026-11-26T21:47:46+01:00`.
The [Mesa 6.5.3 archive](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz)
is the source of the renderbuffer callback contract (`drirenderbuffer.[ch]`,
`mtypes.h`), software rendering (`swrast/`, `swrast_setup/`), texture storage
and primitive traversal. Keep that complete implementation. Add only checked
framebuffer access and routing in `sdk/mesa-historical/trident_span.[ch]`;
those headers are private, never installed SDK headers. The upstream Trident
point/line slots are empty; the software pipeline must receive those
primitives. Unsupported hardware state must render through Mesa instead of
silently losing fragments or reporting every ordinary state as a GL error.

[OpenGL 1.5](https://registry.khronos.org/OpenGL/specs/gl/glspec15.pdf),
sections 2.14.7, 3.2–3.5 and 4.3, supplies the primitive, flat provoking-colour,
fragment and readback semantics. The matching upstream quad template splits
`(a,b,d), (b,c,d)`. Replace the unbounded experimental XP quad path with two
checked packets reserved together; use the last original vertex's colour for
both flat-shaded triangles. Leave the separate original debug experiment
unchanged. No hand-written point/line/texture software rasterizer is added.

The [VIA VT8601A rev.1.82 manual](https://device.report/m/d3fa37cfc12b4eea6a4ad0b70eec9e76c7680b123496f8cabcf911099bc34730),
p.110, explicitly limits setup-engine triangle extents and interpolated
attribute deltas. The i1 encoder must reject a triangle beyond either bound
before producing output; the caller uses Mesa's original raster fallback.
This adds no XP or other Blade register inference. The original manual's
Bitsavers PDF endpoint returns HTTP 403 here; its existing readable mirror
was inspected. No PDF or proprietary manual text is vendored.

The CPU access contract is explicit: a bound owner's `begin` callback flushes
pending copied commands, proves bounded idle and pins the authenticated
mapping/clip records; `end` releases that pin. Missing hooks, revoke/timeout,
invalid pitches, formats, attachment identities, extents or clips deny access
and retain a sticky context error. The callback contract does not itself
implement a display owner, kernel verifier, lease or idle proof. There is no
host-default success and no hardware registration. Checked views use separate
front/back origins and clip sets, byte offsets, pixel pitches, Y inversion,
RGB565/ARGB8888 and Z16/Z24-in-32 storage. Z24 CPU writes retain the unused
upper byte. General hardware depth layout remains unqualified.

Use those callbacks for Mesa's clear/read/draw/copy/bitmap/accum paths and a
bounded CPU swap, replacing the original infinite hardware busy loop. Keep
normal DRI allocations and destructor ownership. Restore NDC requirements
when returning from swsetup to the hardware pipeline; the upstream fallback
switch unconditionally disabled them. Replace Mesa's null-pointer-member
`SWOffset` idiom with `offsetof`, retaining the actual attribute map and all
sanitizer instrumentation.

RSKT `wrkc24_3.htm:202–212` was read in the owner's read-only extraction.
Its shared DIB fallback model is consistent with retaining a complete shared
software implementation while adapter acceleration is incomplete. It is not
used to infer chip registers or claim native Windows driver compatibility.

Historical research was revisited: [Utah's own FAQ](https://utah-glx.sourceforge.net/faq.html)
and [project page](https://utah-glx.sourceforge.net/) identify the matching
Mesa versions and old/new CVS modules. A new [maintainer release announcement](https://sourceforge.net/p/utah-glx/mailman/message/6961868/)
identifies tag `release_0_10_pre1` and self-contained source archives (metadata
MD5 `e4dddbedc8dfeba6e0a9112684e5054f` for `.tar.bz2`,
`72f2a699e667627ac079e253bc0b47bd` for `.tar.gz`). No payload has been acquired
or verified. Debian's old payload and i740 manual shell probes fail DNS;
the [i740 manual endpoint](https://bugs.freedesktop.org/attachment.cgi?id=143001)
returns web HTTP 403. The [DRI Intel](https://dri.freedesktop.org/wiki/Intel/)
and [SiS](https://dri.freedesktop.org/wiki/SiS/) status pages still distinguish
missing exact-chip clients from i810/SiS300 support. These are retrieval
limits, not proof that all historical archives contain no client.

The lane remains partial: these are private host ports and fallback additions.
Full family D5 verification, historical DRI/DDX integration, runtime owner
binding, other Blade engines, i740/315/330 renderers, recovered NV03 bytes and
native/PE/WGL packaging remain required. No new hardware capability is set.

The fallback GL gate also reaches the old signed `DIV255` blend arithmetic.
Replacing its negative left shift with multiplication by 256 preserves the
same bounded integer expression and rounding. The complete original Mesa
pipeline supplies the previously omitted fog-coordinate and point-attenuation
stages; it is installed through the same checked constructor. The pipeline
selector conservatively routes unsupported raster state to that pipeline and
ignores the dormant two-sided-stencil capability bit only when stencil itself
is disabled. CPU readback must complete any pending copied hardware triangle
through the owner hook before accessing framebuffer bytes. The host model
checks that ordering without granting runtime hardware admission.

## fx-integfix6: the held verifier in the nomination test (2026-11-26)

`tests/host/test_display_driver_model.py` (`test_integrated_nomination_tables`)
previously held `historical/s3v_verify.c` out of production. The fx-kmod
integration directive supersedes the packaging hold: this narrow verifier
joins S3.CKM. This does not admit the unfinished historical 3D client or
replace the full D5 verifier and owner gates. The nomination inventory now
requires this source in the actual module list; `test_gpuhist.py` still
checks its behavior. See `docs/validation/fx-kmod-integration.md`.

## Round 12 continuation: DMA publication and alias lifetime

Research before implementation (2026-11-27): Linux's
[DMA mapping guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires ordering even for coherent DMA allocations. Its
[buffer sharing documentation](https://www.kernel.org/doc/html/v6.1/driver-api/dma-buf.html)
separates CPU visibility, completion and mapping lifetime. The retained
[original ViRGE DMA unit](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/s3v_dma.c)
publishes the bus address and write pointer after preparing a buffer. The
online pinned source request failed; the retained manifest-checked unit was
inspected. The Resource Kit's `wrkc27_2.htm` Hardware Resources/Display
sections describe resource diagnostics, not DMA ordering or revocation.

Decision: the private shared DMA platform must supply coherent DMA storage,
an explicit bounded publication service for the exact verified extent, and
an idempotent alias-revoke service for an authenticated file owner (zero
means all clients). Publication precedes every original dispatch write and
is followed by a generation check. Reclaim proves idle, then revokes that
owner's aliases before scrubbing or transferring any buffer. Failed grant
outputs revoke the recipient's aliases before recycling their grants.
Failed idle/revoke/publication retains resources and closes admission.
Final close stops admission and obtains one idle/revoke proof before the
original module's private state is destroyed; a second fallible drain after
that destruction must not partially tear down the device. Cleanup remains
possible after generation loss. These are required provider obligations,
not default-success callbacks or a new DMA core.

The production holds on `historical/s3v_dma.c` and `drm/dri1_dma.c` remain.
Actual physical-owner publication/revoke providers, synchronized client
SAREA conversion, full D5 verification and 2D hand-back are still required.

## Round 12: copied ViRGE and Trident command verification

Research before implementation: the retained [Mesa 6.5.3 source](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz)
(`trident_tris.c`, application quad) defines the XP register sequence. The
[VIA VT8601A rev.1.82 manual](https://device.report/m/d3fa37cfc12b4eea6a4ad0b70eec9e76c7680b123496f8cabcf911099bc34730),
pp.110, 115–118, 126, 128 and 133, defines i1 setup limits, sequential loading,
polygon control, inclusive clips and surface encoding. The original DDX
`trident_dri.c` defines pixel-pitch/byte-offset units. These interfaces differ:
an i1 sequential-load address must never be interpreted as an XP vertex port
or as an environment register halfway through a primitive.

Decision: implement a separate kernel verifier for exactly the colour-triangle
grammars emitted by the retained client additions. Verify all packets before
any execution; require complete state on each triangle, exact opcodes/order/
access widths, authenticated owner/generation on every referenced surface,
nonoverlapping colour/depth extents, exact pitches/formats/bases/clips and
finite, bounded IEEE binary32 vertices. Parse IEEE quantities with integers;
no kernel floating point. Enforce the i1 setup extent and colour-delta limits
independently of the client builder. Reject unknown state, DMA controls,
texture/depth additions, trailing/partial primitives and undocumented chips.
The XP grammar references a depth surface even for this colour path, so that
surface must be independently owned and validated too.

`historical/trident_verify.c` is compiled only by host and target-object tests
until admission. It is not linked or registered by the production build.
This closes the validation of these two narrow packet grammars only. It does
not supply a DRI server, a display lease, general texture/depth/state rendering,
runtime transport, idle/revoke/2D hand-back or module admission. The existing
ViRGE verifier admission hold remains in force.
`historical/s3v_dma.c` and `drm/dri1_dma.c` are also explicit admission holds:
their recipe's complete source list is checked and compiled by the historical
host/target-object gate. Neither is a production object or a second DRM core.
The nomination test accounts for these real held units instead of treating
unadmitted source as if it were shipped.

For ViRGE, the retained `s3v_tris.c:s3vRenderPrimitive` emits a twelve-register
state record at `0xb4d4..0xb500`; `s3v_regs.h` defines bases, clips, byte
strides and command bits. The [original kernel module](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/s3v_dma.c)
dispatches the entire DMA buffer without interpreting those commands. Decision:
the kernel colour-stream verifier requires this complete state prefix before
any geometry, matching the kernel owner's surface/clip snapshot. For exactly
PCI 5631 and 1555, command `0x83000007` enables autoexecute/hardware clips and
disables texture, fog, alpha and Z; disabled address/state registers are zero.
Only validated colour triangles and identical `CMDCHANGE` records may follow.
A hostile suffix refuses the entire buffer before original DMA dispatch. The
original DMA host gate now uses this verifier instead of admitting a bare
18-word primitive with unspecified inherited destination state. This is still
a colour-only grammar, not the full family D5/resource/runtime implementation.

The [Intel740 datasheet 290618-002](https://www.vgamuseum.info/images/doc/intel/i740.pdf)
is readable, but section 3 explicitly omits the graphics register/instruction
interface. It does not replace Software Developer's Manual 290617; the
[manual attachment](https://bugs.freedesktop.org/attachment.cgi?id=143001)
still returns HTTP 403. The [DRI Intel record](https://dri.freedesktop.org/wiki/Intel/)
and [SiS record](https://dri.freedesktop.org/wiki/SiS/) do not supply missing
exact-engine client/register definitions. The [SiS DDX author's features](https://xorg.freedesktop.org/archive/X11R7.0/doc/html/SiS1.html)
describe display/2D infrastructure, not a 315/330 GL client.

[Utah upstream](https://utah-glx.sourceforge.net/) and its
[FAQ](https://utah-glx.sourceforge.net/faq.html) distinguish the old/new CVS
modules and the Mesa 3.2 dependency; the FAQ explicitly says the Riva path
does not support DMA. The [SourceForge release listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/)
remains readable, but source payloads and the Debian NV directory remain
unavailable here. No source hash, licence audit or exact-engine renderer is
inferred from those failures. K2 family modules have not landed in this
snapshot; packaging/admission stays dependent on their real interfaces and
the runtime work above.

The merged SiS hosted model unsets `__linux__` but deliberately omits the
freestanding libc headers. Its newly shared DRI record unit consequently
could not find `sys/ioccom.h`. A private XDDX include now forwards to the
existing CiukiOS ioctl vocabulary for this profile too; it introduces no
new encoding, host device operation, public header or upstream-byte change.

A further i740 search found archive catalogue entries for Intel manual
290617-001/-002/-003, including a separate hardware-capabilities excerpt.
These are retrieval leads only: the linked PDF requests fail, so no manual
register bytes or renderer are claimed from catalogue snippets. The readable
290618-002 datasheet above remains a separate document. SourceForge's
`utah-glx-nvworks-src.tar.gz` payload also fails shell DNS resolution; no
archive or source files were added from metadata.

## Round 12: native DRI imports on the shared DMA device

The pinned [DRI server](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/GL/dri/dri.c),
[Trident DDX](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c)
and [ViRGE DDX](https://github.com/hatarch/dri-xc/blob/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/drivers/s3virge/s3v_dri.c)
are the callback/loader reference. Online requests returned cache misses;
the retained, blob-verified originals were inspected instead. In particular,
Trident's real kernel name is `trident_dri` and its swap method is
`DRI_HIDE_X_CONTEXT`; ViRGE names `s3v`. Testing a fictional driver with only
`DRI_KERNEL_SWAP` does not exercise Trident's setup or callback lifetime.

The pinned DRM [context](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/drm_context.h),
[map](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/drm_bufs.h)
and [lock](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/drm_lock.h)
units define reserved kernel context zero, SHM containing the lock, context
flags and lock identity. Their retained originals were inspected; those web
requests also returned cache misses. The current `linuxdrm/device.c` refuses
`DRIVER_LEGACY` because its Linux core has CONFIG_DRM_LEGACY off. Decision:
extend the existing shared DRI1 DMA device, rather than instantiate another
historical DRM template or pretend this modern bridge can bind these modules.
[Linux's DRM lifetime guidance](https://www.kernel.org/doc/html/v6.1/gpu/drm-internals.html)
also requires retaining objects visible to clients through teardown.

`drm/dri1_server.c` implements server-side contexts, tags, flags, drawable
tokens and bounded lock operations on the **same** `drm_device_t` and its
kernel-created SHM. The DMA device pins the server binding; both generic
DMA close and original ViRGE module close refuse before destroying anything
while it exists. There is no PCI probe, second allocator, DMA queue or IRQ
owner. The owner supplies immutable generation/framebuffer identity, an
actual magic authentication lookup and a client-alias revoke proof. A real
transport must map the borrowed `xddx_extension_client()` pointer to its
authenticated process/file identity; the X client index is not that identity.
Context ownership can then serve `dri1_dma_platform.context` directly.

Native DRIScreenInit also checks its actual `sizeof(XF86DRISAREARec)` against
the DMA device's private offset before opening or allocating screen state.
The test refuses a four-byte mismatch with unchanged fd/allocation ledgers.
This is a checked shared-prefix identity, not the still-needed 608/616-byte
ViRGE private-record conversion and synchronization.

`historical/dri_backend.c` implements and resolves all 22 original libdrm
imports through this record. Its generation/port-bound handle never replaces
live owner checks. Map requests accept only the device's existing 8192-byte
lock/SAREA and an exact framebuffer descriptor; no raw register/framebuffer
client mapping is provided. Reserved-context lists use pinned adapter storage,
so teardown needs no allocation. Native context swaps invoke the original
callback synchronously under the display reservation, not a Unix signal or
new interrupt handler. The handler APIs retain libdrm's boolean 1/0 convention.
The kernel context stays reserved; ordinary context IDs do not wrap or reuse
within a binding. Failed lock CAS never takes another party's token.

Full close first stops admission, proves hardware idle, then revokes every
client alias. Failure quarantines the shared DMA record and preserves all
storage, tags and callback records. Cleanup authority survives generation
loss. Only after both proofs may teardown discard a dead/corrupt client's
lock word. Ordinary context deletion drains without closing other clients.

The production shared X server now honors drain/detach hooks before closing
extensions, unmapping screen resources, freeing the allocator or advancing
the generation. Optional DIX guards run before unlinking a GPU resource.
A failed client cleanup retains the original client identity, denies new
requests and leaves records pinned for explicit retry. The frontend owner
must retain ClientRec/windows/clips while `xddx_client_closing` is true.
Failed guards cannot mutate/reenter the resource database. Screen teardown
and allocator cleanup stop when guarded resources remain. The original
DRI's context/drawable/fullscreen destructors use these guards in the native
build view. Request allocation scopes follow the validated screen and the
outer dispatcher restores its caller's scope.

Additional checked native-view fixes: check context-tag attachment and close
results, report a retained context deletion as failure, release both hidden
Trident stores after successful close, and clear failed FinishScreenInit
stores/context pointers to prevent double frees during retry. Original vendor
bytes are unchanged. Both real swap methods, the original protocol, separate
process/X identities, client-death retention, hostile lock words, stopped
cleanup/revoke and three Trident setup OOM paths are host-tested; every
allocation returns to its ledger. All original units link without section GC
against these imports and the actual shared server; nm checks namespaces and
duplicate strong definitions, and canonical i686 objects pass the FPU audit.

`historical/dri_backend.c` and `drm/dri1_server.c` remain admission holds,
compiled only by host and target-object tests until admission. Neither is
linked or registered by the production build. The shared X server safety
hooks are production code; they do not install an historical GPU provider.
Actual historical DDX translation units, the real family's reserved BO/MMIO/
registry authority and platform callbacks, SAREA-layout synchronization,
complete D5 state/texture/depth validation, transport and 2D hand-back still
need binding before hardware admission. No renderer, module/image inclusion
or hardware capability is added by this server service work.

## Round 12: original ViRGE DDX binding research

Before implementing the next binding, compare the retained, blob-verified
[ViRGE DDX](https://github.com/hatarch/dri-xc/blob/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/drivers/s3virge/s3v_dri.c)
and matching `s3v_common.h` against the retained original `linux/s3v_dma.c`,
`s3v_drm.h` and `drm_bufs.h`. Online requests for the pinned source returned
cache misses; the [DRI authors' status](https://dri.freedesktop.org/wiki/S3Virge/),
[DRM ownership documentation](https://www.kernel.org/doc/html/v6.1/gpu/drm-internals.html)
and [X server porting specification](https://www.x.org/releases/X11R7.7/doc/xorg-server/Xserver-spec.html)
were readable. The DDX has two AddBufs calls, an unchecked MapBufs result,
unchecked bus-string allocation, an incomplete INIT record, pointer-sized
SAREA clearing, and disabled IRQ/scatter-gather paths. Preserve the entire
original translation unit and its disabled rendering/IRQ paths in a checked
build view; enumerate every correction in PATCHES.md.

Use the same preallocated DRI1 DMA device for the two exact buffer descriptors.
Native MapBufs exposes only kernel staging storage, excluding the hardware
address table; it is not a userspace mapping or client authentication API.
Track its allocation and pin close until idle/revoke and unmapping succeed.
The original INIT must agree with the already pinned owner initialization;
complete back/depth/texture fields from the validated family layout, never
reinitialize or free the DMA device through an old fd. PCI bus mastering is
requested through the existing owner callback, with errors propagated.
Disabled IRQ/SG imports need no success stubs or new interrupt owner.
Keep this adapter under the existing production admission hold until physical
owner, full D5 verification, synchronized client SAREA, revoke and 2D hand-back
are implemented and qualified. The read-only Resource Kit's
`wrkc27_2.htm` Hardware Resources and Display sections describe diagnostics,
not GPU command encodings or authority; no kit material is copied.

The implemented host/target gate executes the whole original ViRGE DDX,
same original DMA module and whole original shared server, including all
17 setup allocation failures. All 18 INIT words must match the retained
owner record; an INIT is a native handshake, not a second initialization.
Eight original GLX templates, an actual context and staging-only buffer
descriptors are covered. A cleanup failure after the earlier drain proof
retains every family record, quarantines the device and invalidates that
proof so idle/revoke is repeated. Buffer descriptor allocation ownership
is independent of its mutable returned fields. The added four DRM imports
bring the shared native adapter to 28. Every original source byte remains
unchanged; all view adaptations are listed in the vendor PATCHES.md.

The remaining renderer/source search was repeated against the
[Intel datasheet 290618-002](https://www.vgamuseum.info/images/doc/intel/i740.pdf),
[DRI Intel record](https://dri.freedesktop.org/wiki/Intel/),
[DRI SiS record](https://dri.freedesktop.org/wiki/SiS/) and
[SiS author's document](https://www.x.org/archive/X11R7.0/doc/PDF/SiS.pdf).
The datasheet describes engine features and transport, without supplying
the missing complete rendering instruction definitions; the 290617
[attachment](https://bugs.freedesktop.org/attachment.cgi?id=143001) still
refuses access (403). The author's DRI option applies to SiS300, not 315/330.
No exact-engine renderer or instruction payload was recovered. Round 10
already authorizes their implementation when the required definitions are
available; no new scope decision is requested.

[Utah's own source instructions](https://utah-glx.sourceforge.net/) and
[nv-works listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/)
remain readable; actual SourceForge and Debian archive GET attempts both
failed DNS (curl exit 6). No source/hash/licence recovery is claimed from
a listing. Only Cirrus is currently in the K2 MODULES list; none of these
held family adapters is added to an image or advertised as hardware 3D.

## Round 12: original Trident DDX and immutable owner descriptors

Research before implementation: the pinned [Trident DDX DRI unit](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c)
checks DRM 1.0 and registers an exact 128 KiB register descriptor before
publishing its original GLX configurations. The corresponding retained
[DRM module](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/774076fdf65587255ff17e9fcd53b842775eadbf/linux/trident_drv.c)
provides its version/name/date/description. Online pinned-source requests
returned cache misses; the retained blob-verified units were inspected.
[Linux DRM's version and lifetime contract](https://www.kernel.org/doc/html/v6.1/gpu/drm-internals.html)
was available online: report the actual bound driver's version and retain
owner-visible storage through teardown.

Decision: extend the existing DRI1 server configuration with optional immutable
version metadata and the already pinned owner's exact register extent. No
client address becomes an ownership proof. AddMap may return the existing
register token only for an exact extent/type/flags match; Map continues to
refuse raw register and framebuffer aliases. Version queries return tracked
copies, never writable owner metadata, and outstanding copies pin backend
unbinding. Missing metadata is a refusal for the original DDX admission path.

Compile the entire original Trident DRI translation unit as a checked build
view, preserving its upstream bytes and every definition. A private adapter
record supplies only its consumed DDX fields; it must never be cast from the
newer native Trident driver's driverPrivate. Keep every upstream empty/disabled
rendering callback explicit. Any required native cleanup and missing-declaration
repair must be recorded as CiukiOS glue, not claimed as original hardware
rendering. Whole-unit/no-section-GC links, real backend version/map services,
allocation-failure and retained-close tests precede production admission.

The original DDX also exposed a loader-order bug: module loading precedes
ScreenInit, while extension initialization requires the DRI screen-private
index. Native backend loading now stages the actual original ExtensionModule;
the display frontend explicitly starts it after the original screen/finish
callbacks. The original drimodule import validation still runs. Fixture
providers can retain their previous immediate-start behavior. This follows
the retained drimodule/xf86dri/dri units and the [X server porting specification](https://www.x.org/releases/X11R7.7/doc/xorg-server/Xserver-spec.html)
(available online); the pinned xf86Init.c online request returned a cache
miss. Staging does not publish a client protocol endpoint or manufacture a
screen, visual, owner or device.

The complete original Trident DRI DDX now links on this shared provider in
host/target-object gates. Its version/map/GLX/context/setup/close paths execute,
including all fifteen setup allocation failures, version refusal, busy/revoke
retention and exact allocation ledgers. The additional reserved-context OOM
case revealed an unchecked original tag allocation; the checked native server
view now fails and unwinds it. Every build-copy adaptation is listed in
`third_party/historical-dri1-ddx/trident/PATCHES.md`. Native DDX symbols resolve
to the actual linked functions; no fixture substitutes its original callbacks.
The original empty/disabled rendering callbacks remain unchanged. The added
transition callbacks only prove shared-device quiescence; physical 2D ownership
hand-back still requires the real owner transaction.

`historical/trident_ddx.c` is compiled only by host and target-object tests
until admission. It is not linked or registered by the production build.
The production shared X server only stores/clears a deferred extension pointer;
it does not install this adapter. K2's current MODULES list still has Cirrus
only. No historical module or capability is added to an image, and the new
host DDX closure does not establish physical BO/MMIO/registry leases, a full
verifier or runtime hardware 3D.

## Round 12 continuation: one copied client-state submission

Research clock: `date -Is` returned `2026-11-27T01:06:42+01:00`.
Before implementation, rechecked the [Linux DMA mapping guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html),
[buffer sharing/synchronization](https://www.kernel.org/doc/html/v6.1/driver-api/dma-buf.html)
and the DRI project's [ViRGE](https://dri.freedesktop.org/wiki/S3Virge/)
and [Trident](https://dri.freedesktop.org/wiki/Trident/) records. Online pinned
ViRGE module/DDX and Mesa archive requests failed; the retained, manifest-checked
original `s3v_dma.c`, `s3v_drm.h` and client/DDX `s3v_dri.h` were inspected.
The read-only Resource Kit `wrkc27_2.htm` Hardware Resources/Display ranges
describe diagnostics and supply no alternative GPU synchronization protocol.

Decision: add a private, serialized kernel submission entry point carrying the
original 608-byte client SAREA and explicit untrusted dirty/primitive values
in one copied record, along with the hardware context and owned buffer index/
extent. Convert every common field into a zero-padded 616-byte module record.
The existing shared DMA core pairs this kernel snapshot with its copied staging
commands, verifies both before publication, and the whole original module
dispatches only that verified DMA copy. Never temporarily overwrite the shared
SAREA or reinterpret one layout as the other. A concurrent client mutation may
yield arbitrary input, but cannot alter the resulting verified kernel copies.
The existing display/DRM reservation serializes the transaction; copying alone
does not implement an application/client mutex or make its inputs trustworthy.

Keep the original command path for the original kernel-layout fixture and
server composition; it does not become an admitted client transport. The new
entry point is also private and held from production: the real display owner,
authenticated process/file transport, full family verifier and 2D hand-back
remain required. This supplies a concrete conversion/submission operation for
that transport, not a new public ioctl, client mapping, DMA core or capability.

The whole original-DDX/server fixture also exercises this entry point with
the actual shared server's context/file ownership service: a valid caller
reaches its explicitly rejecting verifier, while another file, an X client
index, kernel context zero and another file's buffer are refused before
publication. The fixture still forbids every GPU register/port write.

The remaining-source recheck found no newly readable payload. The
[Intel DRI record](https://dri.freedesktop.org/wiki/Intel/) still excludes i740;
the [290617-003 manual attachment](https://bugs.freedesktop.org/attachment.cgi?id=143001)
returns HTTP 403, and the attempted [Bitsavers directory](https://bitsavers.org/components/intel/Intel740/)
is inaccessible. Exact-title/order-number search results remain retrieval
leads, not inspected instruction definitions. The [SiS DRI record](https://dri.freedesktop.org/wiki/SiS/)
and [original DDX author's document](https://www.x.org/archive/X11R7.0/doc/PDF/SiS.pdf)
remain readable; the latter restricts DRI to 300 and separately describes
315/330 RENDER acceleration. No exact 315/330 renderer or 3D definitions
were recovered. [Utah upstream](https://utah-glx.sourceforge.net/) still names
Mesa 3.2 and separate glx/glx-xf4 modules, while its
[FAQ](https://utah-glx.sourceforge.net/faq.html) describes the non-DMA Riva path.
The [nv-works release listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/)
remains readable. Actual nvworks and Debian original-archive GETs fail DNS;
the [Debian NV source directory](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/glx/servGL/hwgl/nv/)
is inaccessible. No bytes, hashes, per-file licence audit or renderer are
claimed from metadata. K2's current MODULES table still lists Cirrus alone;
all historical source inventory entries remain unshipped.

## Round 12 continuation: Trident execution on the existing DMA device

Research clock: `date -Is` returned `2026-11-27T01:23:24+01:00`.
Rechecked the [Linux DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html),
[buffer synchronization contract](https://www.kernel.org/doc/html/v6.1/driver-api/dma-buf.html),
and [Trident project status](https://dri.freedesktop.org/wiki/Trident/).
The [VIA VT8601A rev.1.82 manual](https://device.report/m/d3fa37cfc12b4eea6a4ad0b70eec9e76c7680b123496f8cabcf911099bc34730)
pp.64, 113–115 distinguishes buffered register writes, engine completion and
PCI write-buffer state. An idle proof must include every relevant engine and
pending command/write buffer. The manual applies to i1, not XP. Pinned online
[Blade](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/blade_accel.c)
and [XP](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/xp_accel.c)
fetches failed; inspected the retained originals' sync paths and the existing
Mesa-derived XP and documented i1 packet encodings. The Resource Kit's
`wrkc27_2.htm` Hardware Resources/Display sections describe resource diagnostics,
not a command protocol.

Decision before code: add a private Trident submission operation on the SAME
`drm_device_t`/`dri1_dma_platform`, using its mandatory context, copy, verifier,
publication, bounded write and idle services. The caller supplies a pinned
kernel target binding separately from the copied, untrusted context/index/count
record. The independent colour decoder checks the entire prepared kernel
stream and all register extents before any hardware write. No client pointer,
SAREA value or copied target grants resource authority. Preserve packet order;
require the existing owner's bounded full idle proof before each primitive and
after the final primitive. Check monotonic time against the existing shared
500 ms transaction budget after each drain and before each write. The provider must support bounded ordered writes
for the exact chip, including command-buffer flow control; no i1 status mask
is assumed for XP. A write/idle/generation fault retains the pending buffer
until the existing reclaim/close drain and alias-revocation path succeeds.
There is no new platform, DMA allocator, PCI discovery, public ABI or renderer.

`src/kernel/drivers/video/historical/trident_submit.c` closes the private
execution gap for the already supported colour packet grammars; production
nomination remains held. Physical BO/MMIO/registry pins,
the complete D5 verifier, actual native/PE/WGL transport, full SAREA lifetime,
and real 2D restoration still need the existing display owner. Host execution
is not a physical-runtime result or permission to package an admitted module.

`HistoricalGPU.test_trident_shared_submission` links the actual encoder,
independent verifier, new execution operation, and existing DMA/server/IRQ
core without section removal. It checks real shared-server file/context
ownership, both packet orders and decoded interior pixels, input/target
mutation after copying, whole-stream and MMIO-extent refusal, allocation and
every input-copy failure, verifier/publication failure, deadline/clock rollback,
every write failure/revocation, and pending-buffer retention across failed idle
and alias revocation. All five kernel units receive canonical i686 compilation,
cross-object nm duplicate/import closure and no-FPU audits. No target process
or physical GPU runs in this gate.

Source-recovery continuation: followed Debian's actual package breadcrumbs,
which remove the CVS `glx/` prefix. The readable
[package root](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3),
[servGL](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL) and
[hwglx listing](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL/hwglx)
confirm an `nv` directory alongside i810, mach64, mga, s3savage, s3virge and
sis6326. The actual
[NV directory](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL/hwglx/nv)
and package LICENSE/core requests still failed through the browser; both
original-archive shell GETs failed DNS. The earlier `glx/servGL/hwgl/nv/`
URL is not this Debian package's path. This corrects the retrieval lead,
not the unavailable payload/hash/notice status. Utah's own
[architecture record](https://utah-glx.sourceforge.net/docs/overview.txt)
requires the matching Mesa 3.2 core; its archive GET also failed in the browser.
No complete archive or per-file payload was recovered or reconstructed.

The [Intel DRI status](https://dri.freedesktop.org/wiki/Intel/) and
[original i740 release announcement](https://www.redhat.com/en/about/press-releases/press-i740)
do not establish a released i740 renderer. The exact Intel 290617-003
[attachment](https://bugs.freedesktop.org/attachment.cgi?id=143001) remains
HTTP 403. The retained i740 DDX register header supplies no triangle encoding.
The [SiS DRI status](https://dri.freedesktop.org/wiki/SiS/) and
[DDX author's manual](https://www.x.org/archive/X11R7.0/doc/PDF/SiS.pdf)
still separate 300-series DRI from 315/330 RENDER acceleration. Rechecked
retained `sis310_accel.h`: queue/engine-idle flags and an explicitly uncertain
`A3D_FUNCTION` constant do not define triangle vertices/state. No i810 or
SiS300 instruction format is substituted for these engines.

## Round 12 continuation: authenticated client death and retained DMA grants

Research clock: `date --iso-8601=seconds` returned
`2026-11-27T01:41:40+01:00`. The pinned original
[DRM release path](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/drm_drv.h)
(`731–834`) reclaims a closing file's buffers and handles its lock before
dropping the file; [drm_dma.h](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/drm_dma.h)
(`214–237`) deliberately retains buffers still on hardware. Both browser
fetches failed; these exact retained originals were inspected. The original
[DRI server](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/GL/dri/dri.c)
and [X server resource source archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
also failed online retrieval. Existing retained source and the shared DIX
implementation establish that deleting context resources alone does not close
the associated DRM file. The readable [DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
and [synchronization documentation](https://www.kernel.org/doc/html/v6.1/driver-api/dma-buf.html)
require separate completion, visibility and lifetime handling. Resource Kit
`wrkc27_2.htm:165–175,212–215` documents resource/display diagnostics, not a
GPU completion or file-release protocol.

Decision before code: connect native `FreeClientResources` to the existing
historical backend BEFORE unlinking any resources, including clients with no
remaining context resource. Associate a real authenticated process/file token
with the live native ClientPtr and its lifetime generation when authentication,
a DRM context or a drawable is requested through the original protocol. An X index is never
used as that token. Several file tokens may belong to one native client;
sharing one token across different native client lifetimes or borrowing the
server's own file token is refused. Direct
trusted DDX calls do not invent a native client association.

The same shared DRI1 server closes admission for that file before invoking its
required owner reclaim callback. That callback uses `gpuhist_s3v_dma_reclaim`
for ViRGE (including its original semaphores) or `dri1_dma_reclaim` for Trident:
full idle, then per-file alias revocation, then clearing the grants. Failed
idle/revocation retains every client/resource/tag/allocation and the file's
closing state; cleanup remains callable after generation loss. A successful
global preclose is already a complete idle/revoke proof. Clear a dead file's
lock with compare/exchange only after this proof, preserving any other file's
lock. Context/drawable destructors reuse the stable per-file proof; a second
fallible idle after DIX unlink must not invalidate it. Ordinary context
deletion must not close a file or invalidate another context of that file.

File tombstones and native associations use the existing 256-context policy
bound; exhaustion refuses rather than reusing a closed token within the same
server binding. Tokens belong to the kernel transport and are not reusable
client IDs. This is a lifecycle service on the existing device, not a new
DMA allocator, physical display owner, public ABI or runtime GPU admission.
Full physical owner/D5/SAREA/2D restoration and client transport remain
required before the held families may ship.

The related I/O audit found that `offset()` returned `d->error` after a
failed liveness check. A closing/quarantined device can still have a zero
error field, so this incorrectly accepted an unset MMIO offset. Register
access, delay and the original ViRGE semaphore adapter now latch and return
the actual refusal. Blocked-state fixtures permit no provider MMIO access
and require FIFO failure without spinning. File admission is also rechecked
after verifier/publication callbacks; reclaim clears orphaned pending flags
and the deferred task's borrowed data after the complete idle/revoke proof.

### Source-retrieval correction and remaining engines

Continuation research clock: `date --iso-8601=seconds` returned
`2026-11-27T01:55:28+01:00`. A direct request for
[Intel 290617-003](https://bugs.freedesktop.org/attachment.cgi?id=143001)
returned 403 again, but opening its indexed search result recovered a cached
7187-line PDF view. This supersedes the earlier *unreadable manual* status.
Sections 2.2.2/Figure 2-9 (2-11–2-12), 3.2 (3-1–3-2), and 4.1.4.3
(4-13–4-14) describe API-side vertices, Windows driver interfaces and batching.
They do not specify triangle command headers, state opcodes, render-target
registers or submission/idle programming. No raw hardware encoding or released
open i740 renderer was recovered from these sections; the renderer remains
open under the Round 10 authority. No i810 instructions are substituted.

The readable [SiS DDX author's manual](https://www.x.org/archive/X11R7.0/doc/PDF/SiS.pdf)
and [DRI status](https://dri.freedesktop.org/wiki/SiS/) still do not supply a
315/330 command grammar. [Utah's architecture](https://utah-glx.sourceforge.net/docs/overview.txt),
[FAQ](https://utah-glx.sourceforge.net/faq.html) and
[nv-works archive listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/)
remain readable. The corrected Debian `servGL/hwglx/nv` directory and raw-file
requests failed, as did the Mesa 3.2 archive browser request. Actual SourceForge
and Debian archive GETs again failed DNS, producing no source payload. The
cached i740 manual does not resolve the independent Utah or SiS source gaps.

## Round 12 continuation: scoped ordinary resource deletion

Research clock: `date -Is` returned `2026-11-27T02:09:26+01:00`.
Before implementation, compared the retained matching
[DRI server](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/GL/dri/dri.c)
(`693–716`, `841–856`, `988–1067`, `2009–2042`) with the native DIX guard
and shared DRI1 server. The original removes context tags last, but DIX
unlinks a resource before its destructor. The native guard's idle proof was
followed by another fallible idle in context/drawable destruction. On that
second failure, the tag/private survived without its native resource handle.
The original drawable path also decremented its reference count before a
guard could refuse, and fullscreen close always reported success.
Online requests for this exact original and the pinned
[DRM context implementation](https://github.com/freedesktop-unofficial-mirror/mesa__drm/blob/b41983cae938f50772f2aabed6a3502101505b96/linux/drm_context.h)
failed; retained source bytes are used, with existing manifest gates.
The readable [Linux DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
separates lifetime/completion from coherent visibility. Resource Kit
`wrkc27_2.htm:165–175,212–215` supplies resource/display diagnostics rather
than a hardware release protocol.

Decision before code: extend the private DIX guard with an optional paired
completion callback. A successful historical guard closes server AND raw DMA
admission until that callback, under the same display reservation. Prove idle
once before unlink, check/release only the retiring context's lock with CAS,
and retain the native handle/tag/private on any preflight failure. Destructors
inside the scope reuse its proof; they cannot insert a second fallible idle.
Nested resource deletion may borrow the outer scope; every successful begin
must have exactly one end, even when a destructor returns failure. Keep all
other files, contexts, locks and DMA grants live after successful ordinary
deletion. Client/global close proofs remain independent. This is a scoped
cleanup service, not a permanent idle cache, file-close operation or runtime
admission. Correct drawable reference-count/refusal handling and report actual
fullscreen close failure in the generated native view. Preserve original
upstream bytes and the existing unguarded AddResource OOM contract; its own
creation-time failure retention still needs separate integration work.

### Retrieval checks for the subsequent families

The newly readable manufacturer-authored [Intel 290618-002 datasheet](https://www.vgamuseum.info/images/doc/intel/i740.pdf)
(April 1998, mirrored original) provides another exact primary document.
Its register-interface overview (3-1) explicitly excludes the detailed
graphics instruction interface; sections 4.1–4.2 explain HPF/LPF/DMA FIFOs,
AGP batch chaining and the pipeline, without triangle/state packet encodings.
This supplements the already inspected 290617-003 API/performance manual,
not the missing exact renderer grammar. No i810 encoding is substituted.
The [SiS driver's author manual](https://www.x.org/archive/X11R7.0/doc/PDF/SiS.pdf)
and [DRI project's status](https://dri.freedesktop.org/wiki/SiS/) again identify
315/330 outside the available 300-series DRI client. Queue-enable bits in
framebuffer/DDX sources cannot supply that missing 3D grammar.

[Utah's own architecture](https://utah-glx.sourceforge.net/docs/overview.txt)
still requires matching Mesa 3.2 and its complete driver/infrastructure.
The [nv-works listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/)
is readable. The [correct Debian NV directory](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL/hwglx/nv/)
and [Mesa 3.2 archive](https://archive.mesa3d.org/older-versions/3.x/MesaLib-3.2.tar.gz)
failed browser retrieval; actual SourceForge and Debian archive GETs both
returned curl exit 6 (DNS failure), with no payload. No new upstream bytes,
SHA-256 or per-file licence inventory is claimed. The integration now provides all family descriptors. Round 13 packages the
retained historical units in those modules; physical admission remains separate.

## Round 13: K2 packaging and creation-time retention (2026-11-27)

Research before implementation: the [Linux module build contract](https://www.kernel.org/doc/html/v6.12/kbuild/modules.html)
requires modules to use the kernel's build interfaces. CiukiOS K2 section 13.1
assigns ViRGE/Trio3D to S3.CKM, Trident to TRIDENT.CKM, NV03 to RIVA128.CKM,
i740 to INTEL.CKM and SiS to SIS.CKM. Package the retained original ViRGE
DMA/DDX and Trident DDX/submission units in their respective family modules.
The whole original DRI server and common DRI1 DMA/server services belong to
the kernel's one shared X server library, with versioned imports from the
family modules. Do not compile a second X server, DMA core, or included .c
copy into a family. Check the actual relocatable objects with nm, preserve
all historical source sections, and use canonical i686/no-FPU flags.
RIVA128/INTEL/SIS already carry their available DDX ports in the correct K2
modules; absent NV03 and i740/315/330 rendering bytes cannot be packaged.
Packaging does not grant physical 3D admission or set an attempt capability.

The [DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires allocation lifetime through device completion, separately from CPU
visibility. The pinned original DRI server allocates context private storage
after creating the DRM context; native AddResource invokes its destructor on
allocation failure. A failed idle can therefore leave live unregistered GPU
state. Reserve native resource storage and context/private allocations before
creating GPU state, and retain any fallible rollback in the normal cleanup
inventory. Allocation failure must never require allocating its own recovery
record. Retain the original sources unchanged and list adaptations in the
build view. The [Trident project record](https://dri.freedesktop.org/wiki/Trident/)
still identifies the upstream driver as unfinished. The [Utah architecture](https://utah-glx.sourceforge.net/docs/overview.txt)
requires the matching Mesa 3.2 core, server infrastructure and complete driver;
no unrelated NV generation or listing constitutes a recovered NV03 port.

Round 13 implementation: `historical/module_build.py` now produces separate
shared and family relocatable objects. The canonical builder places the
complete original ViRGE DRI DDX/DMA in S3.CKM and the complete original
Trident DRI DDX in TRIDENT.CKM, beside its colour verifier/submission adapter.
The kernel builds one original DRI server and common DMA/server core through
its existing shared X server library. It imports the existing DRI1 queue
services from the IRQ core. Generated historical/private DRM headers enter
the K2 interface hash. Repeated builds of the same output are supported;
no included .c or common core is compiled twice into a module. The host gate
runs the actual packager and C ELF/manifest loader; it never executes CKM code.
RIVA128/INTEL(i740)/SIS keep their existing DDX module membership. Runtime
Mesa clients remain host libraries; absent renderers are not packaged.

Native creation now reserves a DIX resource ticket before context/drawable
creation and commits it without allocation. Context private storage precedes
DRM context creation. A driver CreateContext callback runs only after its
registration is committed; callback OOM plus busy rollback retains both the
DIX entry and private for guarded retry. The driver-destruction flag prevents
destroying an unsuccessful driver construction. Failed server/dummy/tag/flag
rollbacks retain their private on a screen-owned intrusive list; successful
DRM destruction unlinks it, and CloseScreen retries after idle/revoke, even
after generation loss. Fullscreen allocation failure returns before VT or FB
access changes. Tickets pin client, screen and allocator teardown until they
are consumed or cancelled; consumed pointers are cleared before callbacks.

The whole-server link exposed two previously fixture-only helpers. Native
`miPointerPosition` reads the existing server cursor; `xf86EnableVTSwitch`
updates the same server's fullscreen VT bit. Native mode entry and VT leave
refuse while the bit is set, and guarded fullscreen cleanup releases it.
The [X server porting specification](https://xorg.freedesktop.org/archive/X11R7.7/doc/xorg-server/Xserver-spec.html)
describes the resource/callback ownership model; the retained original DRI
fullscreen implementation supplies the disable/enable calls. Exact online
1.7.7 xf86Events.c requests failed; no claim of retrieving that source online
is made. Host fixtures now use the real services rather than defining them.

Source recovery remains incomplete. Intel's readable [290618-002 datasheet](https://www.vgamuseum.info/images/doc/intel/i740.pdf),
3-1 and 4.1–4.2, describes FIFO/batch architecture while expressly leaving
register/instruction details outside its scope. The [290617-003 attachment](https://bugs.freedesktop.org/attachment.cgi?id=143001)
returned HTTP 403. The [Intel DRI record](https://dri.freedesktop.org/wiki/Intel/)
and [original open-source DDX announcement](https://www.redhat.com/en/about/press-releases/press-i740)
do not supply a triangle command grammar. The [SiS DRI record](https://dri.freedesktop.org/wiki/SiS/)
and [DDX author's manual](https://www.x.org/archive/X11R7.0/doc/PDF/SiS.pdf)
still distinguish supported 300 DRI from 315/330 display support. Utah's
[architecture](https://utah-glx.sourceforge.net/docs/overview.txt),
[FAQ](https://utah-glx.sourceforge.net/faq.html), and [nv-works source listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/)
remain readable. The correct Debian `servGL/hwglx/nv` source/data requests
failed browser retrieval; actual Debian and SourceForge archive GETs failed
DNS (curl exit 6), so no new payload/hash/licence audit is claimed. This is a
recovery limit, not evidence that no archive anywhere contains the sources.
The lane remains partial; physical owner/full D5/SAREA/2D/client transport,
i740/SiS renderers and the full NV03/Mesa 3.2 port remain required.

## Round 13 continuation: target client compilation boundary

Research before implementation: the [Mesa 6.5.3 release record](https://docs.mesa3d.org/relnotes/6.5.3.html)
identifies the matching core and archive. Retain all 180 C core sources,
seven DRI utilities and the original family Makefile lists in both user
targets. The existing host-only recipe does not establish target library
availability. Native clients use the CiukiOS SDK's i686/newlib headers;
PE clients use the existing Wine CRT declarations and x87 calling ABI,
without selecting Mesa's Windows ICD. Neither belongs in a no-FPU CKM.
The [LLVM object-copy contract](https://llvm.org/docs/CommandGuide/llvm-objcopy.html)
provides symbol rewriting for object files. Namespace definitions AND
references consistently, including included .c units, then inspect the
actual target archives with nm. Reject unresolved Mesa/DRI/family internals
and cross-family symbol collisions; record remaining runtime dependencies.
No target execution or discarded-section link can stand in for this check.

The [Windows rendering-context contract](https://learn.microsoft.com/en-us/windows/win32/opengl/rendering-contexts)
requires the current thread's context to match its device and pixel format.
A compiled historical library cannot be advertised through WGL until its
authenticated transport, context dispatch and physical provider meet that
contract. Keep target compilation separate from WGL and image admission.
The current kernel verifiers cover colour subsets, not complete texture and
depth grammars; neither native compilation nor PE packaging extends them.
The real display owner still needs to supply the interfaces in the Round 13
handoff. Preserve all pins after an idle/revoke refusal, as the [DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires allocation lifetime through device completion.

The target recipe now compiles those full inventories, the existing shared
DRI personality and whole libdrm hash/PRNG utilities into separate family
archives. The PE profile also retains the existing `sdk/mesa/pe_runtime.c`
Windows 98 CRT adapters, resolving `ffs`, `_fdclass` and the newer stdio
accessor locally. COFF's compiler-created floating-point/string COMDAT
symbols get per-unit names before ordinary duplicate checking; all external
definitions and references then receive the family namespace. No duplicate
function/data exemption is introduced. Both profiles use x87 with SIMD
disabled; host tests inspect the real formats and disassembly without
executing a target. The target gate needs an existing native SDK, selected
by `CIUKI_HISTORICAL_SDK`; it never rebuilds or modifies that SDK. The pinned
Expat header archive is checked before use, and Expat remains an explicit
runtime dependency of the complete original XML configuration utility.

The sole new upstream build-copy adaptation is `s3v_state.c`: replace its
private Xlib include with `CARD32` declared as `uint32_t`, the only declaration
from that include it uses. Driver state logic is unchanged. Target-only BSD
integer spellings and file operations come from private compatibility
declarations and Wine's existing `io.h`. No public SDK/header ABI is changed.

Fresh research still does not provide i740 or SiS315/330 triangle grammars:
the [Intel DRI record](https://dri.freedesktop.org/wiki/Intel/) excludes i740,
the [Intel 290617 attachment](https://bugs.freedesktop.org/attachment.cgi?id=143001)
again returns 403, and the [SiS DRI record](https://dri.freedesktop.org/wiki/SiS/)
excludes 315/Xabre. The [DDX author's manual](https://xorg.freedesktop.org/archive/X11R7.0/doc/PDF/SiS.pdf)
documents display support, not those 3D encodings. Utah's [upstream](https://utah-glx.sourceforge.net/),
[FAQ](https://utah-glx.sourceforge.net/faq.html) and [nv-works listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/)
remain readable; the Debian archive GET again fails DNS, and the exact
Debian `servGL/hwglx/nv/` browser request fails. The [PLD package recipe](https://github.com/pld-linux/glx/blob/master/glx.spec)
was readable through the GitHub connector (file blob
`8549b70b378d56d6b8697d4114b1a717f353a76c`) and provides distribution
metadata, not a recovered source payload. No new Utah payload, hash or per-file
licence audit is claimed. These retrieval limits do not prove absence of
source in other archives.

Additional primary search through the GitHub connector found the original
[DirectFB SiS315 driver](https://github.com/deniskropp/DirectFB/blob/5b474ffbe2e91b8363b3dd7d2c04cac191dbaa37/gfxdrivers/sis315/sis315.c).
Inspected lines 1–95 (file blob `4717fe7061897b23797016ebe2f1dc858bcdfabf`):
its supported drawing mask contains rectangles/lines, and `sis_check_state`
explicitly refuses `DFXL_FILLTRIANGLE`. This is not a recovered SiS315 Mesa
3D renderer or a source for a 3D vertex/state grammar. No DirectFB source
was vendored, and no 2D primitive was substituted for the requested 3D path.

## Round 13 continuation: shared pinned DMA storage

Research before implementation: the [Linux DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
distinguishes CPU pointers from DMA bus addresses, requires contiguous DMA
storage to remain alive until completion, and requires store ordering even
for coherent allocations. The existing kernel implementation of that contract
is `linuxdrm/kernel.c:ldk_dma_alloc_run`: contiguous direct-map write-back
pages, the MM_DMA charge and an mm_pin token, with retention when unpin or
cache-type restoration fails. Reuse this service; do not introduce another
PMM/DMA allocator for the historical module. Its page alignment alone does
not satisfy the original ViRGE module's 64 KiB CPU AND bus alignment.

Add a private, reservation-serialized historical pool over that same
`linuxdrm_platform`. Track each raw allocation before exposing an aligned
subextent. For DMA, reserve enough whole pages to align the bus subextent,
check that its corresponding CPU pointer has the same alignment, retain the
original bus/base/page count, and return that original tuple at retirement.
For SHM/staging/snapshots, align within the shared heap allocation. Account
for requested raw storage, alignment slack and tracking against the caller's
explicit budget; the lower heap's own headers/page rounding remain charged
by its existing allocator. This adds no physical-memory limit or default
budget.

Publication accepts only the start of a live DMA allocation, its exact bus
address, and a nonempty bounded prefix; it performs an x86 coherent-memory
store fence without SIMD. Reject heap, stale, foreign, interior and oversized
requests. A mismatched free retains its record and storage. Unbind refuses
while any record survives; it never frees live storage as a shortcut. The
DRI1 core still supplies the idle/revoke-before-free proof, including on
generation loss. The adapter neither acquires nor releases display/PCI/MMIO
ownership, and never makes a physical 3D provider eligible. Its kernel bind
uses `linuxdrm_kernel_platform()`; one host gate runs the actual DRI1 core
through the adapter over a modeled lower page service. The existing kernel
platform fixture additionally runs the pool through the actual shared
allocator and pin accounting over its PMM/ledger model. Physical
owner/full D5/SAREA/client transport/2D restoration remain required.

Subsequent source checks for the remaining families: Intel's readable
[290618-002 datasheet](https://old.vgamuseum.info/images/stories/doc/intel/i740.pdf),
section 3 (PDF page 27), explicitly places the register/instruction interface
outside its scope; sections 4.1–4.2 describe the pipeline/FIFOs and require
textures in AGP memory, without the triangle/state packet bitfields. This
does not supply the missing 290617 programming grammar. The [Intel DRI
record](https://dri.freedesktop.org/wiki/Intel/) still excludes i740; the
[SiS record](https://dri.freedesktop.org/wiki/SiS/) still excludes 315/Xabre.
The original [DirectFB SiS315 register header](https://github.com/DirectFB/directfb/blob/e97c8d40ae10585ad10cb55800efcd2ea13fbdf8/gfxdrivers/sis315/sis315_regs.h)
(blob `25ff40d013601ab19aced9840115b889e1c242b1`, inspected lines 1–185)
contains the enum `SIS315_2D_CMD_3D_FUNCTION = 0x08`, but only 2D register,
line/blit and queue layouts. An enum name alone supplies no 3D vertex/state
encoding and does not authorize substituting SiS300's packets.

The Utah [architecture](https://utah-glx.sourceforge.net/docs/overview.txt)
continues to require the matching Mesa 3.2 core, hardware driver and GLX
infrastructure together. The [nv-works listing](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/snapshot%20of%20nv-works/)
is available; actual Debian and SourceForge archive GETs still fail DNS in
the sandbox. GitHub repository search returns the previously inspected PLD
package metadata; exact code searches for `servGL/hwglx/nv`, Riva with
`GLXProcs`, and the nvworks archive filename return no result. Neither a
payload SHA-256 nor a per-file licence audit is newly established. These
checks do not establish that recoverable source is absent elsewhere.

## Round 13 continuation: authenticated copied file transport

Research before implementation: Linux's original
[drm_auth.c](https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/drm_auth.c)
associates a pending, nonzero magic with a particular open file, consumes the
lookup on authentication, and does not authenticate a PID or a context ID.
[drm_fops.c](https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/drm_fops.c)
keeps per-open private state and reclaims buffers before releasing it. The
[DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html) requires
storage lifetime to extend through completion. The historical
[ViRGE](https://dri.freedesktop.org/wiki/S3Virge/) and
[Trident](https://dri.freedesktop.org/wiki/Trident/) records still describe
unfinished drivers; this transport cannot establish their hardware safety.

Repository comparison: `dri_backend.c` already takes an authenticated caller
callback, `dri1_server.c` already retains closed-file tombstones and reclaims
on the same DMA device, and `drm.h` supplies the real kernel transport's
bounded `drm_user_copy`. However, `dri1_dma.c:prepare` passes its OWN staging
and SHM addresses through `copy_from`, mixing kernel snapshots with user
addresses. Such a callback cannot safely become a pure copy_from_user.

Decision: snapshot the core-owned staging/SHM with memcpy under the existing
display reservation; reserve the platform copy callbacks for actual client
addresses. Keep the copied private SAREA path unchanged. Add one private
file-transport binding on the SAME shared server. Kernel-only open takes a
retained per-open identity and authenticated process ID, assigns a bounded
non-reusable file token, and records a separate one-shot magic. Neither an
XID, PID alone, hardware context nor client argument can nominate a file.
The owner enters an explicit per-request scope carrying `drm_user_copy`;
there is no default caller and no kernel-pointer copy fallback. A separate
explicit trusted-server scope supplies the reserved server owner. Pending
magic authentication from a client scope must name that same file; trusted
server scope may authenticate a pending file. The native backend remains
the only authorized route to that kernel callback; no user ioctl is added.

The transport checks immutable server/device generation and current file
admission before and after every fallible user copy. Upload checks the
hardware context, exact granted staging buffer, offset/length, pending state
and the 32-bit user range; it reads into temporary kernel storage and commits
only after another ownership/generation check. No raw staging, SHM, MMIO,
framebuffer or DMA address is returned or mapped. Each file close stops its
admission before the shared idle/revoke/reclaim callback and retains its
identity/token on refusal, including after generation loss. A bound transport
pins server close/unbind. Global preclose may prove idle/revoke first; file
closes then reuse the existing proof, followed by transport unbind and server
close. Exhaustion refuses; no tombstone or file token is recycled in a bind.

This is an internal transport service, not production admission. The physical
owners still must install the same retained display/PCI/registry generation,
full verifiers, ordered chip access, idle/2D restoration and alias revoke.
Native/PE/WGL frontends must enter these scopes from their actual kernel
file/process records and supply the existing kernel user-copy service. They
must not pass a client-derived identity, token or copy callback. No public ABI,
new allocator, second DRM device or capability promotion is authorized here.

Implementation validation uses the actual shared server/core and original
native DRI protocol. The new transport pins server close even when a native
constructor cannot allocate its screen private after opening the fd: retain
the raw server owner, leave/unbind the empty transport and explicitly close
that retained server fd before server/DMA unbind. FinishScreenInit OOM and
client death retain/retry through the same service. A target-style 32-bit
kernel address still goes through the scoped user-copy service and receives
EFAULT; no privileged memcpy fallback exists. GETMAGIC's kernel scalar goes
to the outer copied metadata reply, not a general unauthenticated DMA copy.
The real kernel file/process frontend and physical provider remain unbound.

## Round 13 continuation: shared SAREA submission and lock scope

Research clock: `date -Is` returned `2026-11-27T07:11:05+01:00`.
Read Linux's original [drm_lock.c](https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/drm_lock.c)
and [drm_fops.c](https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/drm_fops.c),
the [DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
and [device-I/O ordering](https://docs.kernel.org/6.1/driver-api/device-io.html).
Compared the retained complete ViRGE module, client/DDX SAREA headers,
native-server mapping/lock services and both copied submission paths.
The module retains a private SAREA pointer but never dereferences it; neither
dispatch completion nor the native DDX supplies a new age-update protocol.
The Resource Kit's `wrkc27_2.htm:136-150` describes driver identification,
not a GPU lock, packet grammar or completion rule.

Decision: the native mapping remains the original 608-byte client/DDX layout.
Add a private ViRGE submission entry that copies only its scalar request from
the authenticated user scope, then snapshots that SAME server's client SAREA
under the kernel-tracked hardware-context lock. Convert to a separate,
zero-padded 616-byte verifier record; never move fields in the shared native
mapping or publish a module layout there. Preserve clips, LRU and ages as
untrusted input. Do not invent age updates or allow those fields to nominate
resources. The existing full owner verifier still checks both immutable
copies before publication or execution.

Bind a submission scope to its real file owner and hardware context for both
ViRGE and Trident. A shared-server submission requires BOTH the kernel lock
record and the current SHM held/context bits; SHM alone grants no authority.
Accept the DRM contention bit. Recheck the scope across copy, verifier,
publication, waits and register access. Refuse nested submissions and native
teardown/lock changes from provider callbacks, and retain pending work after
a post-write failure. End the scope on every return path. Grants and uploads
remain ordinary context-owned storage operations and need no rendering lock.

This is the copied private transport's lock rule. The original mapped-client
fast-lock protocol and real process/file frontend are not yet admitted, so a
client-only CAS cannot substitute for the shared server's lock service. This
change supplies no new physical idle proof, D5 grammar, mapping, public ABI,
runtime capability or image admission. The physical owner/2D integration and
remaining renderers/source recovery still require the directive's work.

## Round 13 continuation: native close and file-transport retirement

Before implementation, compared Linux v2.6.12's original
[drm_release](https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/drm_fops.c)
with the retained original DRI/DDX CloseScreen paths and the shared server's
file pin. Linux reclaims a file's work before freeing its identity, and the
[DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html) requires
storage to remain alive through device completion. A server-wide close can
reuse a full idle/all-alias-revocation proof; an open file or an SHM lock
word cannot supply that proof. The [device-I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html)
still requires the physical provider to drain posted writes separately.

The copied transport currently pins server close until the owner manually
closes every file and unbinds it. Coordinate that retirement in the existing
native backend, before original CloseScreen can unlink contexts, aliases or
family records. Refuse during any current server/client scope, user copy,
DMA submission or nested retirement. First stop admission and invalidate
authentication; then prove shared-server idle and revoke ALL client aliases.
On failure retain the transport, every identity/tombstone, native resource,
DMA allocation and family binding for retry, including after generation
loss. On success retire the file records without allocations or further
fallible per-file reclaim, detach the pin, and let the ORIGINAL DRI/DDX
destructors run. Retiring the transport does not destroy DIX contexts/tags.
Those continue through their existing guarded destructors. A later family
CLEANUP failure retains the original family/DMA state and invalidates the
drain proof as before.

Guard global idle/revoke callbacks against recursive server cleanup as well
as transport reentry. Apply the same retirement to backend-wide drain and
the native drmClose rollback path, so setup OOM before the DRI screen
private exists remains retryable after the owner leaves its request scope.
Never force that scope to end from a destructor. This adds no physical
owner, renderer, client alias, public ABI or runtime admission; the remaining
physical services/full D5/2D restoration still precede admission.

The expanded original-family OOM sweep also exposes the fd bootstrap:
the pinned [DRIScreenInit](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/GL/dri/dri.c)
opens DRM before allocating its screen private, and publishes the family fd
only after success in the checked view. Allocate the native private BEFORE
open, so OOM cannot strand a bare fd when a bound request scope refuses
rollback. Retain the attached private on the four early map/busid failures
and route them through original CloseScreen; never free it after refused
close. Family preclose uses its pinned backend's fd, including failed init
before the family output fd is published. The native private keeps its own
fd for the original destructor. No invalid user fd becomes authority and
no orphan-cleanup allocation or new destructor is introduced.

Retirement does not erase live native DIX clients. If they still own a
context, native drmClose correctly refuses after the safe partial teardown.
Clear the screen's owning myContextPriv/dummyCtxPriv references when their
original context destructor succeeds; a later CloseScreen retry must not
dereference an already freed server private. Test both complete original
families with an authenticated file's real XF86DRI context surviving that
first close, followed by normal FreeClientResources and another original
CloseScreen. No allocation may be needed for any step of this retry.

### Round 13 continuation: retained owner transaction

Research before implementation: the Linux [DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires coherent allocations to outlive their users and distinguishes CPU
publication from device completion. The [device I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html)
requires an appropriate device read to drain posted PCI writes. The DRI
authors still describe [ViRGE 2D/3D coexistence](https://dri.freedesktop.org/wiki/S3Virge/)
as unfinished and [Trident](https://dri.freedesktop.org/wiki/Trident/) as
partial. Comparing those requirements with the separate pool, family DMA,
server and copied-transport lifetimes above leaves an owner transaction
missing. A successful transport retirement alone cannot authorize physical
lease release or 2D reuse.

Add a private transaction over those SAME components. It owns the pool,
DMA platform record, original family DMA device, shared server and copied
transport in one immovable record. It installs the pool allocation and
publication callbacks and the transport's authentication, context and copy
callbacks itself. Mandatory physical live/clock/register/idle/revoke/full
verifier callbacks remain supplied by the retained PCI/display owner. Family
open/close/reclaim callbacks belong to the original family module; the
shared service never imports a family module or another DRM core. Native
attach/detach callbacks use the original DDX/backend/DIX destructors, with
an explicit trusted-server scope around attach only. A failed attach is
still followed by detach, which must handle partial creation and refuse
while any original native resource survives. The transaction does not
create an X server, alias or process/file frontend.

Close refuses active requests, copies, submissions, DIX resource scopes
and recursive provider entry before changing admission. Then it stops
admission, retires the transport, detaches native resources, unbinds the
shared server, closes the original family, restores 2D and finally unbinds
the empty pool. Each fallible step retains its record and every still-owned
resource on failure, including after generation loss. Do not advance a step
until it succeeds. Native attach can retire its transport during a failed
setup; cleanup recognizes that completed step. Full 2D restoration is a
mandatory callback, retried with physical mappings/leases still pinned;
the outer owner may release them only after transaction close succeeds.
The complete open/close path allocates no cleanup records. A failed open
returns its original error even if cleanup also fails; the nonzero retained
generation tells the outer owner that it must retry close before freeing
anything. Copy immutable configuration metadata into the retained record.

This service closes the missing lifetime transaction, not physical admission:
the production drivers still must instantiate it with proven exact-chip
services, trusted render resources/full D5 and original native adapters.
The limited colour verifiers above do not become complete by composition.
The outer owner retains the module bindings for every copied callback and
service context until transaction close succeeds; copying a callback table
does not itself pin its module. The production tables are
`gpuhist_s3v_owner_family` in S3.CKM (original INIT/CLEANUP/reclaim) and
`gpuhist_trident_owner_family` in TRIDENT.CKM (the same shared DMA core,
with no original family INIT record or second DRM template).

### Round 13 continuation: native attachment on the retained screen

Research before implementation: the X.Org [driver interface](https://www.x.org/archive/X11R6.8.2/PDF/DESIGN.pdf)
ties ScreenInit and CloseScreen to the server generation. The retained
original ViRGE `s3v_dri.c` and Trident `trident_dri.c` initialise DRI beside
their screen and free its records through their original CloseScreen paths.
The [ViRGE status](https://dri.freedesktop.org/wiki/S3Virge/) specifically
warns about unfinished 2D/3D coexistence. The Linux [DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
and [posted I/O rules](https://docs.kernel.org/6.1/driver-api/device-io.html)
still require independent physical completion before releasing resources.
Fresh opens of the pinned historical GitHub source URLs failed; compare
the already hashed, unmodified retained files and generated port views,
without claiming a new download.

The owner transaction's native provider has so far existed only in its host
fixture. Put the actual attach/detach adapters in their family CKMs, using
the SAME backend, original DDX, retained X server, Screen and ScrnInfo.
Never create a server, replace driverPrivate, change serverGeneration or
destroy the borrowed screen. Snapshot the attachment inputs before any
provider entry; retain the exact port/screen/generation separately through
failed setup. Restore alloc_owner on every path. Refuse existing GLX visual
state, another backend, the wrong screen/server scope and recursive entry.
Failed setup keeps partial original state until the owner calls detach.

Detach runs the original family CloseScreen and checked DDX/backend unbind,
including after hardware-generation loss, but refuses another native server
generation or live original records. It must not call xddx_free_all,
xddx_extensions_close or free unrelated screen allocations. If the deferred
DRI extension has actually been published, the normal server's existing
CloseDownExtensions must run before detach: do not leave its resource types
registered after backend retirement. Keep unrelated extensions intact when
the DRI extension was never published. These callbacks do not implement the
physical restore2d service or grant runtime/image admission. The physical
owner still supplies the trusted layout, full D5, storage budget, exclusion
and completion proofs before invoking them.

K2 comparison: the existing X server scanner only sees an opened port;
owner setup can retain family/native/physical callbacks before native attach
or after that port has detached. Therefore the shared transaction must keep
an allocation-free intrusive list from before its first provider entry until
its last successful close. Its scanner counts the retained owner, service
contexts, callbacks and storage provider without invoking them. Include that
scanner in the existing display class's reference check and mark shared
owner open as a RETAINS entry, paired with close. A failed open with a
nonzero generation remains visible; every failed cleanup step remains
visible. The scan performs no cleanup or admission, and does not replace
the physical owner's stop/unbind policy. All operations still require the
same display reservation; no second allocator or global GPU owner is added.

Source-access follow-up: the GitHub connector successfully read the original
[ViRGE destructor at the pinned commit](https://github.com/hatarch/dri-xc/blob/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/drivers/s3virge/s3v_dri.c#L628)
and [Trident destructor at its pinned commit](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c#L483),
with blob IDs matching the retained UPSTREAM records. This confirms the
original close ordering; it does not supply physical completion. The
[Intel manual index](https://www.datasheetarchive.com/?q=INTEL740) is now
readable and identifies Intel's 290617-001/-002/-003 manuals, but the linked
manual/performance PDFs failed retrieval; the
[290617 attachment](https://bugs.freedesktop.org/attachment.cgi?id=143001)
returned 403. No packet grammar was recovered. The exact Utah nv-works
archive GET still failed DNS and produced no archive. The already recorded
SiS DRI/DirectFB distinctions remain: a 2D queue or fill-triangle operation
does not describe the 315/330 textured/depth 3D pipeline.

### Round 13 continuation: family-owned native setup records

Research before implementation (2026-11-27): the X.Org
[driver interface](https://www.x.org/archive/X11R6.8.2/PDF/DESIGN.pdf),
sections 3 and 5, ties ScreenInit/CloseScreen to the current server
generation and existing screen. The Linux
[DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires allocations to survive device use; the
[device-I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html)
requires device completion independently of CPU ordering. Compared these
contracts with the retained original DDX init/close units and the actual
physical owner transaction, which currently borrows caller-owned native
records. The Resource Kit AGP section (`wrkc30_3.htm`, lines 426–436,
read-only owner media) likewise describes system-managed mappings, not
client authority to select GPU resources.

Provide an immovable native record in each S3/TRIDENT CKM and an explicit
physical `*_dri_open_native` entry. Configure it without allocation or
provider entry from `*_dri_describe` and the SAME current native screen;
check dimensions, depth, pixel pitch, visible extent and video RAM before
original DDX setup. ViRGE's layout remains an explicit trusted input from
the eventual pinned-resource owner: no inferred allocation or texture heap.
The existing physical open still rechecks generation, DMA/register token,
server extents, measured storage budget and required full-D5/alias providers.

Reserve the native record before physical open; refuse replacement while
reserved, including failed opens before native attachment. Keep the record
and all providers through the existing named physical close, and clear it
only after the whole transaction closes successfully. A failed immediate
rollback leaves the record reserved and CPU drawing excluded for close
retry. Never destroy unrelated extensions or screens; published detach
still follows normal CloseDownExtensions. Keep the old configured-record
entry for its existing callers/tests. This is setup/lifetime glue, not a
second X server/allocator, a resource pin, process ABI or runtime admission.

The concrete private entries are `s3virge_dri_open_native(config, layout)`
and `trident_dri_open_native(config)`, paired with the existing named
physical close. They replace config's native context/attach/detach only;
the rest of the matching DMA/server configuration and actual full-D5/alias
providers remain mandatory inputs. `gpuhist_*_native_prepare/release` are
allocation-free family helpers, with untouched output on preparation error.
Only the physical owner may release their reservation after transaction
close. The native owner/OOM fixture exercises the actual CKM records,
including pre-attach reservation and refusal without allocation; the
physical fixture separately exercises setup and retained-close entry paths.
The CKM reservation also captures the X server generation: pointer reuse
after a server restart cannot validate a previously prepared record.
Preflight and actual attach both recheck it; cleanup can still release an
unattached record after that generation has been lost.

## Round 13 continuation: retained native framebuffer exclusion

Research before implementation: the original [X server framebuffer manager](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/common/xf86fbman.c)
separates allocation/resize/purge from driver synchronization. The retained
native manager in `xddx/fbman.c` has no movable pixmaps, but a prepared DRI
record previously did not prevent another manager allocation or native screen
teardown before backend attachment, or after backend detach during retained
physical cleanup. The original [Trident DDX layout](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c#L471)
uses fixed framebuffer offsets; copying those offsets does not exclude reuse.

Decision: the CKM-owned native preparers acquire an allocation-free, exclusive
hold on their SAME active native framebuffer manager. Refuse existing XAA
linear/area allocations and EXA ownership rather than evict or relocate them.
While held, refuse allocator mutation, ordinary native drawing, VT/mode/screen
teardown and bulk allocator cleanup before side effects. The hold retains the
actual native screen across setup, failed opens, backend detach and physical
2D restoration. Only the named physical close's final native release drops
it, with exact kernel identity and the retained port, including after server
generation loss. Allocator callback reentry cannot establish a hold before
an in-progress allocation is published. K2 marks `xddx_fbman_hold` as retaining
the existing `xddx` table, paired with `xddx_fbman_release`; the shared scanner
observes that identity. No second
allocator or guessed suballocation is introduced.

The [Linux DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires storage lifetime through device completion; the [device I/O guide](https://docs.kernel.org/6.1/driver-api/device-io.html)
distinguishes ordering from completion. This coarse native exclusion supplies
neither completion nor authenticated per-client colour/depth/texture pins,
clips, LRU lifetimes or alias revocation. Keep the existing full verifier and
revoke providers mandatory. Read-only Resource Kit `wrkc30_3.htm:426–436`
likewise assigns AGP mappings/heaps to the system and display driver. Actual
per-client resource binding, full grammar and runtime frontend remain required.

## Round 13 continuation: retained submission resource pins

Research before implementation: Linux's [GEM object and reservation lifetime](https://docs.kernel.org/6.1/gpu/drm-mm.html#gem-objects-lifetime)
keeps backing references separate from file handles and associates rendering
completion with the object's reservation. The [DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
requires mappings to outlive device access; [device I/O ordering](https://docs.kernel.org/6.1/driver-api/device-io.html)
does not turn a posted command write into an engine-completion proof.
Compared with these sources, the SAME `drm/dri1_dma.c` core snapshots command
and SAREA bytes, but has no explicit retained token for the referenced render
resources. Its `dri1_dma_complete` only retires the original command buffer.
An outer native framebuffer hold alone cannot supply per-submission resource
lifetime. Read-only Resource Kit `wrkc30_3.htm:426–436` likewise assigns AGP
mapping and heap ownership to Windows and its graphics driver.

Decision: add paired private `pin_resources`/`unpin_resources` services to
that shared core, mandatory for the historical owner transaction. Pin from
the SAME immutable command/SAREA snapshots before the mandatory full
verifier; the provider must bind verification and execution to those actual
resource/clip/LRU pins. Retain a per-buffer opaque kernel token, including a
partially acquired token returned with an error. No token is a client handle
or authority inferred from a copied layout. Completion/submission return
does not release it. Reuse first proves full idle; reclaim/close first prove
full idle AND successful alias revocation. Failed idle, revocation or unpin
retains the unreleased tokens and backing records for retry, including after
generation loss. Resource provider callbacks cannot reenter lifetime or
submission operations. Cleanup allocates nothing. K2 scans the callbacks and
retained tokens through the existing owner transaction.

The full copy/pin/verify/publication transaction also excludes nested prepare,
buffer reclaim and lifetime changes, including callbacks running outside a
family submission scope. This keeps a recursive verifier/publication callback
from overwriting the just-retained per-buffer token. Native context tags,
handlers, context/drawable deletion and transport/owner teardown cannot
mutate that transaction. Original command-buffer completion retains its pins.

The core permits an absent pair for existing independent DRI1 fixtures; a
half pair always refuses. Historical physical/native setup and owner open
require BOTH services, with no permissive provider. This implements retained
pin lifetime, not the actual family allocator/clip provider, full D5 grammar,
process alias tracking, renderer admission or a new process/SDK ABI.

## Round 13 continuation: native authentication before grant

Research before implementation: the matching original [DRIAuthConnection](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/GL/dri/dri.c#L589)
delegates authentication to the server's libdrm import. Linux's
[drm_getmagic/drm_authmagic](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/drm_auth.c#L94)
keeps a magic tied to an open file and consumes its lookup when granting
authentication. This grant has a lasting effect; a subsequent failed native
identity check cannot undo it safely. The current native adapter calls auth
before validating the X client/generation and its existing file association.
Its error result can therefore leave the real transport file authenticated.

Decision: preflight the SAME scoped kernel file and pending magic without
granting authentication, then validate the active native client/generation,
association uniqueness and available association slot BEFORE the original
authentication callback. Snapshot that checked client, generation and slot;
publish the snapshot only after the callback succeeds, without another native
identity lookup or fallible identity check after the grant.
The preflight token identifies a pending file and grants no caller, copy,
upload, context or DMA authority. Keep the explicit trusted server scope and
the existing original native handshake; user commands cannot call this
in-kernel libdrm import. The display reservation and native dispatch keep
these records stable throughout the operation. Bad magic, foreign identity,
closed file, exhausted association storage and reused X generations leave
authentication and association state unchanged. This advances the copied
client transport boundary, not production process bindings or runtime 3D.

## Round 13 continuation: native mapping lifetime exclusion

Research before implementation: Linux's [device I/O lifetime](https://docs.kernel.org/6.1/driver-api/device-io.html#getting-access-to-the-device)
separates a device address from its CPU mapping; the mapping must survive its
users. The [DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
also requires device access to finish before its backing is released. The
original [libpciaccess mapping interface](https://github.com/freedesktop-unofficial-mirror/xorg__lib__libpciaccess/blob/6bfccc7ec4f0705595385f6684b6849663f781b4/src/common_interface.c)
tracks map/unmap records and returns positive errno on failure. Resource Kit
`wrkc30_3.htm:426–437` assigns graphics heap/mapping ownership to the system
and graphics driver; it does not make a copied layout an allocation.

Audit: the retained native framebuffer hold prevents screen/VT/allocator
teardown, but the shared PCI range/legacy and old VGA unmap entry points can
still invoke the physical provider and erase their mapping records. The PCI
multi-map path can also create new mappings while held. A provider callback
can attempt a new native hold before its mapping record is published or
removed. These holes invalidate the existing retained-owner contract.

Decision: refuse direct mapping mutation while the SAME native framebuffer
hold exists, before invoking any provider. Keep libpciaccess's positive busy
errno, null map output on failure, and the old void VGA unmap's retained
record. Exclude native hold, mapping recursion, screen/VT teardown and bulk
cleanup during mapping provider callbacks, including the bulk map release
path. The original owner releases its hold only after the full existing
transaction closes; normal unmapping can then proceed, also after generation
loss. No new allocator, BO authority, process alias tracker, verifier or GPU
runtime admission follows from this exclusion.

## Round 13 continuation: exclude the retained hardware cursor from 3D

Research before implementation: the recovered [ViRGE DDX layout](https://github.com/hatarch/dri-xc/blob/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/drivers/s3virge/s3v_driver.c#L1666)
reserves the final 1024 VRAM bytes for the hardware cursor before placing
textures, depth and back buffers. The physical CiukiOS driver maps that
cursor's final page separately. The retained native hold blocks allocator
reuse but cannot make that live cursor storage available for rendering.
The original [Trident DDX layout](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c#L471)
already leaves a 4096-byte tail in both back/depth calculations; keep it.
The [DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
and [GEM resource lifetime](https://docs.kernel.org/6.1/gpu/drm-mm.html#gem-objects-lifetime)
separate retained backing from an address descriptor. Resource Kit
`wrkc30_3.htm:426–437` assigns graphics heaps and mappings to the system and
driver, not to a client-provided memory-size field.

Decision: apply one overflow-safe ViRGE layout check at both native prepare
and original DDX bind. Every front/back/depth/texture extent must end before
the reserved cursor; retain existing page alignment, so a page-aligned
texture heap ends at most at the preceding page boundary. Refuse before
acquiring a hold, allocating native records or publishing a family binding.
The independent colour decoder likewise excludes the final 1024 bytes of
the owner's VRAM extent, even for a kernel-supplied colour descriptor. Keep
the reservation with a hidden/software cursor too: visibility is not a
release of its backing. No budget, measured VRAM, physical reservation or
upstream bytes change. These extent checks supply neither actual BO/clip/LRU
pins nor the remaining full state/texture/depth grammar or runtime admission.

## Round 13 continuation: Trident reserved-tail checks throughout submission

Research before implementation: re-read the pinned original [Trident DDX
layout](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c#L471)
through the GitHub file provider, lines 444–485, and compare native prepare,
original DDX bind, both client encoders and the independent kernel decoder.
Both original back/depth allocations stop before a fixed 4096-byte tail.
The actual physical driver retains the cursor page there for admitted 8500
and 9910 chips. The earlier native-layout audit did not cover the encoder
or decoder: both still accepted rendering extents into that tail.

Decision: preserve the same reservation independently in the client extent
check and kernel surface decoder, for i1 colour and both XP colour/depth
surfaces. Check the entire retained allocation, not just the primitive's
small touched region. Use ordered subtraction and a wide pitch product;
zero/undersized VRAM and overflow cannot turn the tail into usable storage.
No register encoding, native layout, resource budget or upstream byte changes.
Client rejection preserves the output packet. Kernel rejection precedes DMA
publication and MMIO, and retains the existing resource pin through failed
revoke and generation loss until successful allocation-free cleanup.

Linux's [DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
and [GEM resource lifetime](https://docs.kernel.org/6.1/gpu/drm-mm.html#gem-objects-lifetime)
still require actual backing references and completion separately from these
bounds. Read-only Resource Kit `wrkc30_3.htm:426–437` describes graphics-driver
heap ownership. These checks add no resource/clip/LRU or process-alias provider
and do not resolve XP completion/write flow or its conservative address
restrictions. Existing partial capability and admission records remain valid.

## Round 13 continuation: cursor exclusion during CPU framebuffer access

Research before implementation: re-read the pinned original [ViRGE memory
layout](https://github.com/hatarch/dri-xc/blob/a592905214636cc30f941a0f9b921c5f4a4a5e6f/xc/programs/Xserver/hw/xfree86/drivers/s3virge/s3v_driver.c#L1666)
and [Trident DRI layout](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/trident_dri.c#L471).
Their cursor reservations also apply to CPU texture uploads and software
fallback reads/writes. Compared these with `s3v_transport.c`'s texture/span
preflights and `trident_span.c`'s shared span/swap view builder: they bound
access by the entire framebuffer mapping, admitting reserved cursor bytes.
Existing GPU command guards do not cover those CPU paths.

Decision: require a framebuffer larger than the reserved tail before
subtracting it, and bound the entire declared ViRGE texture heap and every
selected CPU drawable view before that tail (1024 bytes for ViRGE, 4096 for
Trident). Keep all original pitch/origin/clip rules and sticky error/lease
cleanup. Refuse before texture allocation/LRU movement, lock or texel writes;
Trident still obtains and releases its mandatory CPU lease before building
the view. Swap validates both views before copying any pixel. Exact usable
ends remain valid; a one-byte crossing is refused even with empty clips.
Keep cursor bytes reserved when the cursor is hidden or software-rendered.

The old [XP accelerator setup](https://github.com/hatarch/dri-xc/blob/5311402930543531922c1dc7517f59086236178d/xc/programs/Xserver/hw/xfree86/drivers/trident/xp_accel.c#L114)
also programs a 1 MiB command list, but the active vendored 1.4.0
`xp_xaa.c:XPInitializeAccelerator` no longer does. Do not infer a new physical
reservation or XP completion/queue protocol from that obsolete setup.

Linux's [DMA lifetime guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html)
and [GEM lifetime rules](https://docs.kernel.org/6.1/gpu/drm-mm.html#gem-objects-lifetime)
continue to require retained backing and device completion independently of
these bounds. Read-only Resource Kit `wrkc30_3.htm:426–437` assigns graphics
heap/mapping management to the system/driver. This change supplies no actual
allocation, clip/LRU or process-alias provider and grants no runtime admission.

Source-recovery follow-up: Debian's browsable
[`utah-glx/0.0-cvs-20010702-3`](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/)
lists `mesa`, `servGL`, `libGL`, `include` and `xc-headers`; its
[`servGL/hwglx` inventory](https://sources.debian.org/src/utah-glx/0.0-cvs-20010702-3/servGL/hwglx/)
lists `nv`, `i810` and `sis6326`, rather than i740 or SiS315/330. The online
NV directory, LICENSE and serverglx fetches failed with cache misses here;
both exact archive downloads failed shell DNS. This inventory confirms a
source-recovery route, not compatible NV03 code, a complete notice audit or
acquired archive bytes/hash. The existing missing-renderer/runtime status
therefore remains unchanged.

## Round 13 continuation: Utah-GLX NV03 sources acquired (2026-11-27)

Research before implementation. The shell had no network in earlier rounds;
on 2026-11-27 it did, so the exact archive routes were retried. Sources read:
the Debian archive [pool directory](https://archive.debian.org/debian/pool/main/u/utah-glx/)
and its [`.dsc`](https://archive.debian.org/debian/pool/main/u/utah-glx/utah-glx_0.0-cvs-20010702-3.dsc)
(clear-signed MD5 values of the orig tarball and the Debian diff), the project's
[SourceForge file area](https://sourceforge.net/projects/utah-glx/files/Utah-GLX/)
(`levent-20030220`, `snapshot of nv-works`, `xf420-compat snapshot`,
`not-so-latest stuff`), the Utah-GLX [architecture overview](https://utah-glx.sourceforge.net/docs/overview.txt)
and, inside the archives, `README`, `LICENSE`, `servGL/README.servgl`,
`servGL/hwglx/nv/README.nv`, `mesa/docs/COPYRIGHT` and each file header.

Findings, all measured on the downloaded bytes (hashes in
`third_party/utah-glx-historical/UPSTREAM.json`):

- `utah-glx_0.0-cvs-20010702.orig.tar.gz` (Debian orig tarball of an upstream
  CVS snapshot, 2001-07-02, MD5 verified against the signed `.dsc`) is the
  complete compatible set: `servGL/hwglx/nv` (the Riva 128/TNT driver),
  `servGL/hwglx/common`, `servGL/serverglx` (the server GLX layer and XSMesa),
  the **matching Mesa 3.2 core** (`mesa/`) and the XFree86 3.3.x header subset
  `xc-headers`. `README` line 107 lists "Riva 128, Riva TNT and Riva TNT2 and
  GeForce" support; `riva_glx.c`, `riva_ctx.c` and `riva_tex.c` branch on
  `Architecture == NV_ARCH_03` and `riva_prim.c` has separate NV03 entry points
  (`RivaTriangle3D03`, `RivaLine3D03`, `RivaPoints3D03`, `Riva2Pass*3D03`).
- `utah-glx-src-levent-20030220.tar.gz` (SourceForge, project release) is the
  last upstream snapshot, the project's XFree86 4.x fork (`glx-xf4`). Its nv
  files differ (per-screen `riva_sinfo[]`, `riva_tex.h`) and keep the NV03
  paths, but the archive carries no Mesa core (the overview, by John Carmack with
  Philip Brown's 2002 update, states that a separate Mesa 3.2 codebase is linked
  into `servGL/mesaglx/` by configure): the Debian tree is the matching core for
  porting. It is vendored too, because the owner's X server is
  XFree86-4-class; the choice of generation is a port decision, not an
  acquisition one.
- The 2002 `nv-works` snapshot (SHA-256 recorded in `UPSTREAM.json`) is an
  intermediate state of the same files and is not vendored.
- The upstream Makefile builds five nv units. Compiled i386 against the tree's
  own Mesa 3.2 headers (without `-DXFree86Server`, whose header
  `GL/glx_ansic.h` is in no archive here), they leave exactly 24 external
  symbols, all defined in `mesa/src`, `servGL/serverglx` or
  `servGL/hwglx/common` of the same archive or in libc/libm/libdl. Hardware
  access is via the `glxsym` table and the mapped register block, so a port has
  to supply that table from the shared platform and put the D5 verifier in
  front of the command stream; nothing in the original is a kernel boundary.
- Licences (full audit in `NOTICE.txt`): NVIDIA's royalty-free copyright grant
  for `riva_*.c`/`riva_hw.h` with a user-documentation notice condition (now in
  `docs/credits.md`), MIT-style Utah/SGI/Whitwell/Paul grants, one LGPL-2 header
  (`glxcmds.h`) and Mesa 3.2's XFree86-copyright core with LGPL only in device
  layers that the recipe does not use. The owner accepts every licence.

Decision: vendor both archives unchanged under `third_party/utah-glx-historical`
with the exposed nv/common/serverglx members for inspection, record the
dependency census as a host test (`test_utah_glx_sources`), and classify the
directory "shipped: no" until the port links. No NV03 source is adapted in this
step: the existing gpuplat D5 contract and ViRGE/Trident precedents (copied
capture model, verifier before hardware writes) apply unchanged. The port
itself, the exact Riva 128 command-stream grammar for the verifier and the
registry/packaging remain open.

## Round 14: the Utah-GLX NV03 port (2026-11-27)

Directive: port Utah-GLX NV03 as one driver, replacing `glxsym`'s hardware
table with CiukiOS glue, a copied-capture transport, the Riva 128 command
grammar for the kernel verifier, a chip model to a first rendered triangle
(compared with the upstream software path as a diagnostic) and packaging in
the Riva 128 kernel module. Base generation (lead decision): the Debian
2001-07-02 snapshot; the levent tree stays reference only.

### Research and the missing hardware layer

- The nv units call `GLXSYM(riva).Busy/SetSurfaces2D/SetSurfaces3D`, the
  `Tri03`/`Clip` FIFO objects and `rivaBufferOffset`; those come from the
  XFree86 server's `riva_hw.c`, which **neither Utah archive contains** and the
  pinned xf86-video-nv 2.1.17 DDX has stripped of every 3D object. The original
  is in XFree86 4.1.0 (June 2001, the generation matching the 2001 snapshot):
  `xc/programs/Xserver/hw/xfree86/drivers/nv/riva_hw.c` v1.12, `riva_hw.h`,
  `riva_tbl.h`, taken from
  [xfree86_4.1.0.orig.tar.gz](https://archive.debian.org/debian/pool/main/x/xfree86/xfree86_4.1.0.orig.tar.gz)
  (SHA-256 `3865b12c...7777`). The three members are vendored; the NVIDIA grant
  is in their headers. [Linux 2.6.12 `drivers/video/riva/riva_hw.c`](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/video/riva/riva_hw.c?h=v2.6.12)
  (XFree86 v1.33 derivative) was read as a cross-check: `nv3SetSurfaces3D`
  emits the same `0x80000005/0x80000006/0x80000013` sequence. It is not vendored.
- Entry-by-entry comparison of the nv3 PFIFO/PRAMIN/PGRAPH tables of 4.1.0 and
  of the pinned 2.1.17 (`riva_tbl.h`): identical, including the 3D objects.
  The kernel's 2D engine therefore already defines the 3D objects at 15/16 bpp;
  no new object table is needed. What 2.1.17 dropped is only the `Tri03`
  pointer (`FIFO + 0xE000`) and `SetSurfaces3D`.
- envytools documents [NV3 PGRAPH](https://envytools.readthedocs.io/en/latest/hw/graph/riva/pgraph.html)
  but its NV3 3D page is a stub; the method grammar below therefore rests on the
  `riva_hw.h` object layouts, the `riva_hw.c` fixed-function code and the
  driver's own usage, not on NVIDIA register documentation. That is the main
  assumption of this round.

### Module and glue

`sdk/utah-historical/build.py` builds one module from the unmodified archive
copy: 68 Mesa 3.2 units, the server GLX layer (13 serverglx units, generated
decoder, `glxcommon`), the four NV03-capable nv units and `riva_glue.c` - 87
objects, only libc/libm externals. Replaced units and every build-copy edit are
listed in `third_party/utah-glx-historical/PATCHES.md`. The original
`GlxExtensionInit` runs unchanged: it detects chipset `RIVA128` through
`glxHookSVGAServerSymbols`/`nvHookServerSymbols`, which the glue implements on
the attachment the embedding X server registers; X services keep the XFree86
3.3 layouts of the pinned `xc-headers` (the embedding server must present
those records: `WindowRec`/`ScreenRec`/`PixmapRec`/`GC`).

Defects found by the sanitizer harness and by reading, fixed in the build copy
only: `__glXInitClients` overran its array by one entry; the six CPU
pixel/depth routines had an always-true clip test and an unbounded row address
(now `&&` and a leased-view-bounded pointer).

### Capture transport and grammar

The driver's register macros keep their order and arithmetic but append
`(FIFO byte offset, value)` pairs (capacity 4096; a stream may end only at an
operation boundary with no vertex pending). `Busy` flushes and waits for idle.
Grammar decoded by `src/kernel/drivers/video/riva128/nv3_3d_verify.c`
(independent of the encoder, no floating point):

| Operation | Pairs (offset order is part of the grammar) | Checks |
| --- | --- | --- |
| clip | `0x2300 TopLeft`, `0x2304 WidthHeight` | 15-bit fields; becomes the hardware clip |
| surfaces 3D | `E000=0x80000005`, `E30C=colour`, `E000=0x80000006`, `E30C=depth`, `E000=0x80000013` | colour is the front or back offset, depth is the depth offset of the binding |
| surfaces 2D | same with `0x80000003/4/13` | both offsets front/back |
| state | `E304..E318` six words | texture offset 256-aligned inside the texture region with the mip footprint; format = square size nibble mirrored in 27:24, colour nibble 2/3, no other bits |
| vertex | `F000..F01C` eight words | index reserved bits 15:12 zero; X/Y finite, `|v| < 16384`; Z in [0,1]; 1/w non-negative; S/T finite |
| draw (index bits 11:4 set) | on the vertex word | three distinct loaded slots; bbox clipped by the hardware clip within the surface plus one pixel; needs surfaces and state |
| rop | `0x0300 = 0xCC` | copy only |
| blit | `0x8300`, `0x8304`, `0x8308` | needs 2D surfaces, distinct; both rectangles inside the surface |

Binding and texture region come from the authenticated display owner. State
(surfaces, clip, slots) persists across streams of one binding and changes
only when a whole stream verifies. Assumptions to confirm on a chip: the
vertex-index draw rule (bits 11:4), that Control/Filter/FogColor/AlphaTest carry
no addresses, texture-coordinate wrap/clamp inside the declared size, the
initial clip (treated as the widest). `nv3_3d_exec.c` writes the verified
pairs in order with `FifoFree` flow control per sub-channel, refuses a whole
stream (bad alignment, outside the 64 KiB FIFO area) before the first write,
and ends with the idle proof.

### Evidence (host)

`tests/host/test_gpuhist_utah.py` (3 tests): composition; verifier tests;
whole-driver harness. The harness plays the XFree86 3.3 server, drives the
unmodified `GLXProcs` path through Mesa 3.2 and the nv units (ASan/UBSan), takes
every submission through verifier, executor and a CiukiOS-written chip model:
clear plus a Gouraud triangle (model coverage 41010 px, analytic 41000; versus
the upstream Mesa software path 40894 shared, 116 hardware-only, 108
software-only, mean channel error 3.5/255: diagnostic only), a feature scene
(depth, 64x64 RGB and 256x256 RGBA textures, blend, fog, scissor, lines, points:
every stream accepted) and the swap blit (front equals back). `nv3_3d_verify_test.c`:
15 targeted refusals, a 4608-mutant single-bit sweep executed on a guarded
surface model (0 violations) and executor ordering/flow-control cases.

### Status

Done: whole-driver build and host run, grammar, verifier/executor, K2
packaging of the verifier/executor (`RIVA128.CKM` source list). Open: the
client module for the native/PE targets (the pinned `xddx` headers lack
`X11/Xlib.h`, `Xutil.h`, `Xosdefs.h`, `Xresource.h`, `keysym*.h`, which
`GL/glx.h` needs; the host build uses the system copies); the owner-side
binding/lease/transport wiring into `driver.c`, and the 15/16 bpp mode
(Utah accepts `bpp` 15 or 16 and assumes 565 textures, while the kernel's mode
check admits 16 bpp only as 5-5-5); exact-chip evidence; no hardware readiness
is claimed.

## Round 15: pinned headers, target builds and the RIVA128 3D owner (2026-11-27)

Directive decisions (lead): pin the X11 client headers; accept the three XFree86
4.1.0 members; depth 15 as the XFree86 nv driver runs NV03; generated decoder
committed and regenerated by a test; the grammar assumptions are exact-chip
items.

### Decision 1: pinned X11 client headers

`third_party/xorg-client-headers/` keeps twelve headers byte for byte:
`X.h Xfuncproto.h Xfuncs.h Xmd.h Xosdefs.h Xproto.h Xprotostr.h keysym.h
keysymdef.h` from [xorgproto 2024.1](https://www.x.org/releases/individual/proto/xorgproto-2024.1.tar.xz)
(SHA-256 `372225fd...ccb59`) and `Xlib.h Xutil.h Xresource.h` from
[libX11 1.8.12](https://www.x.org/releases/individual/lib/libX11-1.8.12.tar.xz)
(SHA-256 `fa026f9b...a9a`), with the archives' hashes, every member hash (compared
with the extracted archive at acquisition), the licence files (`COPYING-x11proto`,
libX11 `COPYING`) and PATCHES.md ("none"). The archives are not vendored. The
OpenPGP signatures (keys DSA `67DC86F2...4540`, RSA `2F7DBCAD...2A7`) are recorded but
NOT verified: the build host does not hold the keys and none was fetched.
`sdk/utah-historical/build.py` puts these directories before every host path;
a test runs `clang -M` over five representative units and refuses any `X11/`
header outside the pin. No hand-written compat header exists.

### Decision 4: the generated decoder

`gendecode.tcl` of the pinned archive writes `glxdecode*.c/h`. The four outputs
are committed in `sdk/utah-historical/generated/` with `GENERATED.json` (input and
output hashes, Tcl 8.6.16 patch level; also noted in `config/toolchain.json`
under `generators`). The build copies them after checking the hashes against
the archive's own generator inputs; `test_generated_decoder_matches_gendecode_tcl`
regenerates with `tclsh` and compares byte for byte (skipped without tclsh);
`test_build_without_tclsh_uses_committed_files` proves the build never runs it.

### Native and PE targets

`sdk/utah-historical/target.py` compiles the same 87 units (88 with the PE
runtime) offline for the CiukiOS SDK (`i686-unknown-none-elf`, SDK sysroot,
`-nostdinc`, no SIMD) and for `i686-pc-windows-msvc` with the Windows 98
msvcrt-level headers of the Mesa 6 target (`_MSVCR_VER 120`, `_WIN32` dropped
after `corecrt.h`). Every external definition except `GlxExtensionInit` and five
`ciuki_riva_*` entry points is renamed into `gpuhist_riva128_`, so the 2001 Mesa
3.2 cannot interpose the Mesa 6/21 libraries. Findings: (a) the 2001 `gl.h` gives
every gl* entry `__stdcall` when `_WIN32` is defined, while `glx_varray.c` calls
them without prototypes (cdecl): the PE build undefines `_WIN32` as the Mesa 6 target
does; (b) the XFree86 3.3 `servermd.h` needs `i386`/`linux` to select the x86
layout (no Linux API is used); (c) clang's MSVC target calls `_chkstk` for frames
over 4 KiB and expects it to move `%esp`
([X86FrameLowering.cpp](https://github.com/llvm/llvm-project/blob/main/llvm/lib/Target/X86/X86FrameLowering.cpp),
"MSVC x32's _chkstk ... adjust %esp themselves"): `pe_runtime.c` supplies it, plus
`_fltused` and the `__iob_func` adapter; (d) `dlfcn.h` is a three-function shim
(`riva_glue.c` defines the stubs). Evidence: the ELF module closes against the
SDK's libc/libm (49 runtime names, none unresolved); the PE module imports 51
msvcrt names, every one in `sdk/mesa/compat-pe/msvcrt-exports.json`, no `@N`
decoration, none of the UCRT-only names. Not done: no packaging into a
runtime library or image, no execution on the target.

### Decision 3 and the VRAM partition

NV03 runs depth 15 (5-5-5 in 16-bit words) in the pinned xf86-video-nv
2.1.17 (`riva_port_mode_valid`: depths 8, 15, 24). The verifier, the glue and
the owner admit only `bpp == 15`; 5-6-5 is refused (tests). Utah's texture
formats stay as upstream. `nv3_3d_plan` computes the partition from the display
owner's numbers alone (never the client's): front at VRAM 0 (anything else is
refused), back, depth and texture after it, each 256-byte aligned, texture to
`ram - 0x8000` (the PRAMIN words stay kernel-only), at least 64 KiB of texture
heap (Utah's `RivaInitTextureHeap` keeps two 8 KiB blocks). The glue's
`ram_kbytes` is the usable size, so the unmodified heap ends below the reserved
words. 640x480x16 on 4 MiB: back 614400, depth 1228800, texture 1843200. The
host harness now runs the unmodified Utah code on exactly this layout.

### The retained 3D session

`nv3_3d_owner.c` (RIVA128.CKM) is the Riva 128 counterpart of the Trident/ViRGE
owners for a PIO-FIFO chip without a DMA queue. Records are immovable (it carries
the 32 KiB staging copy). Rules, each with a test (`nv3_3d_owner_test.c`,
`riva128_adapter_test.c`, mutation-checked):

| Step | Rule |
| --- | --- |
| open | the layout is recomputed from the owner's numbers and compared; one client (kernel process token), generation = next number, never reused |
| submit | client token (-EPERM) and generation (-ESTALE) must match; one scoped copy into kernel storage, the verified bytes are the executed bytes (a racing writer after the copy changes nothing); a refused stream leaves state and chip untouched; re-entry is refused; a stall mid-stream returns -EBUSY after exactly the writes already made and quarantines, an idle failure quarantines |
| revoke | the client's CPU mapping first (`revoke_view`, mandatory), then the engine idle proof, then the generation ends; failure keeps the session and the claim |
| hand-back | a session that wrote nothing needs none; otherwise the canned 2D stream (ROP copy, full clip, both 2D surfaces on the front buffer) goes through the same verifier and executor, then the upstream `RivaResetGraphics` (new entry `riva_port_reset_graphics`; the DDX caches `currentRop`, the clip and the pattern shape, which a 3D stream overwrites), then the idle proof |

Wiring in `driver.c` (`gl3d.h`): `riva128_3d_attempt_begin/open/submit/close/
attempt_end`. The 3D session uses the same durable marker file as the 2D owner (file I/O outside the display
reservation: begin before open, end after hand-back; a stale marker blocks, a
hung stream keeps the marker). Open requires the boot RGB555 scanout of an
active, unquarantined, non-DOS-mode owner, claims the off-screen VRAM
(`riva128-3d-vram`), and returns the physical range and the client view. Every
2D engine entry (`fill/copy/pattern`, `sync`, `stop`, `cpu_ready`, DOS mode
preparation) first ends the session (a failed end refuses the operation or
quarantines the stop), so the two writers never overlap. The I/O is the
owner's retained `transport`.

### Decision 5: exact-chip items

Recorded in the hardware-support ledger (`display.nvidia.riva128` notes,
generated by `scripts/hwledger.py`): draw rule on index bits 11:4, no addresses
in Control/Filter/FogColor/AlphaTest, texture-coordinate wrap/clamp inside the
declared size, the widest initial clip, depth 15 with Utah's texture formats.
They are hardware items, not gates.

### Status

Done: items 1-5 of the round, the native/PE client build, the owner wiring with
host tests on the production driver. Open: the frontend (user mapping of the
lease, scoped copy, process authentication: no `process/SDK ABI` exists
for it); the embedding X server presents X.Org 1.7.7 records while the module
needs the XFree86 3.3 layouts; exact-chip evidence; ViRGE/Trident runtime
integration, Trident XP/layout reconciliation and the i740/SiS 315/330
renderers (not started in this round).

## Round 16: the Riva 128 frontend and the signed header pins (2026-11-28)

### Decision 5: signature verification

Both X.Org tarballs were fetched again from <https://xorg.freedesktop.org/archive/individual/>
(the `www.x.org` URLs redirect there), their SHA-256 equals the pins, and `gpg --verify` with the
signers' public keys (fetched by fingerprint from the key servers, kept in
`third_party/xorg-client-headers/keys/` with their detached signatures) reports a good signature:
xorgproto 2024.1 by Olivier Fourdan (primary key `67DC86F2623FC5FD4BB5225D14706DBE1E4B4540`), libX11 1.8.12
by Alan Coopersmith (signing subkey `2F7DBCAD5B30E668BBD516C1CFDF148828C642A7` of
`4A193C06D35E7C670FA4EF0BA2FB9E081F2D130E`). Neither key is in a web of trust, so the signer's identity
rests on the key-server record plus the member comparison; the host test checks the key files against
the recorded fingerprints and the signature hashes.

### Decision 1: the frontend is the platform's, not a new mechanism

The precedent is the Savage and R300 ports: a `render3d_backend` whose `struct drm_driver` the shared
transport (`drivers/video/drm/drm.c`) drives for the process holding the display lease; the transport
authenticates (lease token, generation, process, one client per service). `nv3_3d_drm.c` is that driver
for the retained 3D session of `nv3_3d_owner.c`:

| Request | Behaviour |
| --- | --- |
| QUERY | plans the layout (`riva128_3d_query`, no side effect) and answers `ciuki_drm_info` with private driver id 16 (next free after i915's 15; the Gallium families are 11-14), chipset 0x0018, the VRAM partition of `nv3_3d_plan` |
| OPEN | refuses the desktop's token, a context of another size than the screen, a missing marker volume; durable attempt marker (outside the presenter), then `riva128_3d_open` inside the presenter section; a failed open ends the marker |
| CONTROL SUBMIT | `bytes/8` verified (offset, value) pairs, copied once by the transport, scoped copy into the owner, D5 verifier then executor, idle proof |
| CONTROL IDLE | the explicit barrier of the client's `glFinish` |
| UPLOAD/READ | bounded copies between the transport's buffer and the texture/front/back/depth plane through the kernel's own view of the leased VRAM (`riva128_3d_transfer`); the client has **no** mapping, so the lease's revoke has no client view to remove first (`revoke_view` is a no-op that is always safe) |
| CLOSE / owner stop | revoke, idle proof, 2D hand-back, claim release, view revoke, then the marker (owed to `attempt_retire` when the presenter is held) |
| PRESENT, windowed swap | `-EOPNOTSUPP`: the module's swap is Utah's own blit through the verified stream into the leased full-screen front buffer |

The presenter section (`fbdev_render3d_enter`) is entered in the caller's thread; the 2D owner's `sync`
runs inside it and must not end the very session it protects, so `driver.c` marks the entering task
(`gl3d_entering`). A failed engine proof at entry, or a stream that stalls mid-way, is a lost device
(`render3d_device_lost`, quarantine for the boot, marker kept). The kernel's view of the VRAM is one
reserved 8 MiB window; its alias exists only while a session is open (write-combined when the
framebuffer range covers it, else one uncached alias when `vmm_cache_alias_ok` proves no mixed-type
alias exists, else the open is refused) and is revoked after the idle proof, before the claim ends.
The render family status is `R3D_UNQUALIFIED` with the backend (the other DRM-only families do the same).

### The client library (`sdk/utah-historical/riva_client.c`)

The module's direct stores through `vgaLinearBase` land in a RAM shadow of the leased range; four copied
requests keep it coherent: heap pages whose hash changed since the last sync are uploaded as runs before
the next stream (armed by `ciuki_riva_texture_base`, the one build-copy edit of round 16; the heap is
read once at creation so the first diff is exact); CPU pixels of a plane refresh it from the card when a
stream ran since its last access and record the touched rows, uploaded before the next stream; every
stream leaves the planes stale. Transfers are chunked at 64 KiB. `riva_wire.c` maps this onto the
render3d exchange (`CIUKI_R3D_DRM`), `riva_drm.h` is its API. Evidence: `riva128_adapter_test.c`
(production driver, the real shared transport, the chip model: QUERY layout, shadow content, armed and
unarmed diffs, page runs, long runs, stale refresh, dirty rows, refusals, close, stop, hung stream; client
mutants of the stale marking, the arm check, the row count, the initial read and the run merge fail) and
`test_gpuhist_utah.py` (the two target builds contain the new units).

### Decision 2: the embedding server (not done)

The module's GLX layer reads these 3.3 record fields (measured over `serverglx` and `hwglx/nv`):
client `swapped`, `sequence`, `noClientException`, `index`; drawable `x`, `y`, `width`, `height`, `depth`,
`pScreen`, `type`; window `clipList.extents`, `clipList.data->numRects`, `optional->colormap`; visual
`vid`, `class`, `nplanes`, `redMask/greenMask/blueMask`, offsets, `ColormapEntries`; screen `width`,
`height`, `rootDepth`, `allowedDepths`, `visuals`, `CreatePixmap`, `DestroyPixmap`, `rootVisual`;
`screenInfo.numScreens/screens`; and the services of `GlxDriverSyms`. Compiled against the pinned 3.3
headers they cannot share a translation unit with the 1.7.7 headers of the xddx server, so the glue is two
units joined by a scalar snapshot (3.3-layout mirror records built per request on one side, the 1.7.7
`ClientPtr`/`WindowPtr` reads on the other). It is not written in this round (see the report).

### Status

Done: decision 5, decision 1 (kernel DRM frontend on the production owner and shared transport, client
library and exchange adapter, both targets build), host tests. Open: `cm_driver` registration of id 16 in
opengl32 (the context is the Utah GLX path, which needs the decision-2 records or a module-private server
context); decision 2; the i740 and SiS 315/330 renderers; Trident XP; the ViRGE/Trident runtime
integration; exact-chip evidence.

## Round 17: SiS 315/330 re-search (fx-sis315, 2026-11-28)

The owner decision of 2026-11-26 allows completing a renderer inside Mesa 6.5.3 where no complete historical
source exists, but only "from the documented command grammar". This round re-searched wider for such a grammar.
Result: **none is public**. No renderer, verifier or owner was written, because every one of them would have
to invent the hardware's command words, and a verifier of invented words would certify nothing. The lane is not
complete; the missing inputs are listed under "Exact-chip items" (and in `config/hardware-support.json`,
`display.sis.315` notes, generated from `scripts/hwledger.py`).

### Sources inspected (all fetched 2026-11-28)

| Source | What it contains for 315/330 | 3D grammar? |
| --- | --- | --- |
| Retained `xf86-video-sis-0.12.0` `src/sis.h:195` | `#undef SIS315DRI /* define this if dri is adapted for 315/330 series */`: the DDX's own switch for 315 DRI is off | no |
| Same, `src/sis_dri.c:88-104,335-340,439-446,520-530,609-620,699-745` and `src/sis_dri.h:54-110` | Client name `sis315`, idle poll of `Q_STATUS` (0x85CC) bit 15, default AGP 1X, a 2 MB AGP vertex buffer (`AGPVtxBufOffset/Size`), shared queue write pointer and queue offset in the SAREA; the 315 swap-context hook is a literal `/* ? */` | no (plumbing sizes only) |
| Same, `src/sis310_accel.h` | 2D queue framing, `A3D_FUNCTION` 0x08 as "3D command ?", `A_3DFULLSCENE` 0x00180000 blend flag, queue status bits ("3D engine idle", "3D queue empty") | no |
| Mesa 6.5.3 archive (`MesaLib-6.5.3.tar.gz`, hash pinned by the host suite) `src/mesa/drivers/dri/sis/` | SiS 6326 and 300-series client (`sis_reg.h`, `sis6326_reg.h`); `sis_screen.c` reads `deviceID` and has no 315 branch | no |
| Mesa git history, `gitlab.freedesktop.org/mesa/mesa`, commit list for `src/mesa/drivers/dri/{xgi,sis315,xgixp,sis/sis315}` over all refs | empty for the first three names; the `sis` directory ends with e4344161 "dri: Remove all DRI1 drivers" (2011-08-26) | no |
| Eric Anholt's SiS Mesa DRI rewrite, `people.freebsd.org/~anholt/dri/files/sis-9.diff` (SHA-256 `c6d9ae4b614a0d4d1d00f3b20f2ce113ac5eb71cbea5b018f78d50cd8b4c6323`, 474524 bytes) | 300-series; no 315/0x6325/Xabre device handling (the single textual `315` is a diff hunk header) | no |
| Linux DRM `sis` ([commit 7981bf7d494a](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/commit/?id=7981bf7d494a6c4d45e22c54b0da887e5a67e705), Hellstrom/Airlie 2006, "SiS 315 Awareness") and retained v6.1.100 `sis_drv.c/sis_mm.c` | PCI id table entry, `SIS_CHIP_315` memory-manager awareness (framebuffer/AGP allocation); no command submission | no |
| Linux fbdev `sisfb` v6.12 (already in `import.json`) | modes, 2D accel, queue setup | no |
| DirectFB `gfxdrivers/sis315` at `cd30bf919f1f3823fe97c85c238f9bbace7ef8e2` (`sis315_regs.h` SHA-256 `9633cbb7fa5bfe8e96ef375c0ae8a42b3df417a492a4a5e33fc7d02ad834b3d6`, `sis315.c` `774e056e...`, `sis315_accel.c` `b3983cc4...`) | 2D only: fill/draw rectangle, draw line, blit, stretch blit, colour keys; the `3D_FUNCTION` and `CLEAR_Z_BUFFER` command numbers appear only as enum names; `DFXL_FILLTRIANGLE` is explicitly not accelerated | no |
| X.Org [`xf86-video-xgi`](https://gitlab.freedesktop.org/xorg/driver/xf86-video-xgi) and [`xf86-video-xgixp`](https://gitlab.freedesktop.org/xorg/driver/xf86-video-xgixp) trees (`src/xgi_dri.h`) | Volari V3/V5/V8 (XG40, derived from the 315 engine) DRI record: SAREA with AGP command and vertex buffer offsets, client name `xgi`; no Mesa client in the trees | no |
| libdrm `linux-core/xgi_*.c` (2007 history of `mesa/drm`; XP10/XG47 "Volari 8300" only) | Different chip family; the DRM forwards a user-built command list | no, other chip |
| [freedesktop bug 2761](https://bugs.freedesktop.org/show_bug.cgi?id=2761) (XGI source release) | attachments: Z7 DDX source and patches only | no |
| Ian Romanick, xorg list 2008-04-11 | confirms `xf86-video-xgi` is a hacked `xf86-video-sis`; the XG40 has no open 3D client | no |
| [DRI SiS wiki](https://wiki.freedesktop.org/dri/SiS/), DDX author's [document](https://www.x.org/releases/current/doc/SiS.txt) | 300 series only; 315/Xabre/Volari unsupported | no |
| Launchpad linuxmint #301958 comment 19 (2009-04-01), Debian bug 347448 | a SiS-written closed 3D driver that does not use `__driDriverExtensions`; no source released | binary only, not available |
| Utah-GLX FAQ/inventory (round 14 snapshot), Debian cvs-20010702 `servGL/hwglx` | `sis6326` only | no |

Other searched, found empty: manufacturer register references (SiS posted chipset datasheets for the 530/620/630
and the 300 series at vgamuseum/dosdays; none for the 315/330 3D engine), archive.org copies of vendor SDKs, BSD
drivers (they ship the 300-series DRM and the same DDX), DirectFB 3D, Haiku.

### Findings

1. The 315/330/340 and Volari XG40 3D engine shares the 2D command queue with the 2D engine
   (`sis310_accel.h`, `sis_dri.c`), has a separate 3D idle/queue status, and takes vertices from an AGP buffer. That is
   the extent of the public record.
2. Every open source touching the engine is 2D or plumbing. The renderer, if one was ever written, is the
   closed SiS client; the DDX keeps its DRI switch off.
3. The SiS 300 grammar (Mesa `sis_reg.h`, already used by `sis3d.c` through registers 0x8A20 and up) is a
   different engine. The existing design rule (a verifier needs the missing exact command definitions, not the
   SiS300 grammar) stands. Substituting it would, on a 315, send undefined words to a shared queue that also
   drives the 2D engine and the framebuffer scan-out.
4. No change to the kernel module, Mesa or WGL is therefore made. The 315/330 descriptor stays software GL;
   `attempt_3d_mask` stays 0.

### Exact-chip items (hardware-support ledger, `display.sis.315`)

(1) the 3D command words and their framing in the queue; (2) the vertex layout and AGP vertex-buffer protocol;
(3) the 3D state, texture and Z register map; (4) the 3D idle/reset sequence and its effects on the 2D engine
and the shared write pointer; (5) whether Xabre shares the 315 grammar; (6) 3D pixel formats. Documents only the
owner could provide: a SiS 315/330 3D programming guide, the SiS-written `sis315` client with its DRM, XGI Volari
XG40 documentation, or a 315/330 board for hardware probing (a probing campaign is a separate directive).

### Evidence

`tests/host/test_gpuhist.py::test_sis315_no_public_3d_grammar` pins the offline-checkable facts (the DDX switch is
off, the retained queue/3D flags, the Mesa 6.5.3 archive has no 315/XGI directory and no 315 branch in its SiS
client, the SiS descriptor stays software). The online findings above are dated and hashed where a file was
saved; they are not re-run by the suite.

## Round 18: SiS 315/330 grammar from the vendor ICD and the CiukiOS renderer (fx-sis315, 2026-11-28)

### Legal basis and method

Owner decision 2026-11-28 10:43 (option 1): derive the SiS 315/330 3D command grammar from SiS's own Windows
OpenGL driver for interoperability, then write the Mesa 6.5.3 renderer from that grammar. Legal basis: Directive
2009/24/EC of the European Parliament and of the Council on the legal protection of computer programs, article 6
(decompilation; <https://eur-lex.europa.eu/eli/dir/2009/24/oj>), as implemented in Italy by article 64-quater of
Law 22 April 1941 no. 633 (<https://www.normattiva.it/uri-res/N2Ls?urn:nir:stato:legge:1941-04-22;633>). Its
conditions as applied here: the analysis ran on copies the owner is entitled to use (the owner-supplied driver
pack, ignored by git and never committed or redistributed); the information was not otherwise readily available
(Round 17); the analysis was confined to the command interface needed for a CiukiOS renderer to drive the chip;
the result is used only for that interoperability and is not given to third parties beyond that use; and no
vendor code, table or string enters the tree: CiukiOS keeps only its own specification and its own
implementation. (The two legal texts are cited by their official addresses; they were not re-fetched in this
round.)

Inputs: `Driver/D/A0400` (`sisgl.dll` 6.14.10.3652, SHA-256 `2480ce94...fe15`, INF for PCI 0325/0330/6325) and
`A1600` (`sisgl.dll` 6.14.10.3611, `d97dbe94...99d4`); full hashes in the specification. Method: dynamic
analysis first, as the directive prefers. A CiukiOS-written i386 host harness (kept in the ignored
`build/sis315re/`) maps the ICD at its preferred base, implements its 111 imports, a minimal DirectDraw 7 object
model over a simulated video memory and the display driver's private escape 0x1100, calls the exported
`Drv*` entry points and draws through the returned dispatch table. The ICD builds its command buffer in user
memory and hands it to the display driver (escape sub-command 0x0C); the harness records those buffers. Static
disassembly (`objdump`) settled what the captures could not: the framing (the ICD's own queue-dump routine), the
chip-type table and the escape layouts. Scenes covered: clear, Gouraud triangle, depth (16/24/32-bit, all
functions, mask), all blend-factor pairs used, alpha functions, colour mask, flat, cull, fog, textures (A8R8G8B8,
R5G6B5, nearest/linear, repeat/clamp, four environments), lines, points, scissor, viewport and depth range,
perspective, two window sizes, two pitches, 32- and 16-bit display depth, chip classes 0x400 and 0x800.

### Results

1. The grammar (`docs/design/sis315-3d-commands.md`): queue framing shared with the public 2D DDX constants
   plus the 3D variants (bit 29 single writes, the `0xB68A0000` vertex packet); vertex layouts; primitive words;
   the chip-side transform (matrix 0x95A0, viewport 0x9408, clip 0x8B64/0x8B68) with its per-class formulas; the
   state registers and fields; the per-batch flush and end sequences; the 2D fill packet used for clears; the
   addressing (`VM base + offset`); the closed list of fixed words. Every item carries its evidence.
2. Chip classes: the ICD has 3D builders for class 0x400 (315PRO/325, 650/651/661/741) and 0x800 (330/660/760)
   only; the original 315/315H (class 0x200) has none (E1).
3. Renderer: `sdk/mesa-historical/sis315_emit.c` (encoder) and `sis315_render.c`, a TNL stage inside the
   matching Mesa 6.5.3 core (PATCHES.md Round 18, items 36-38). Because the chip transforms vertices, the stage
   sends object coordinates and `_ModelProjectMatrix` instead of window coordinates (the reason it is a pipeline
   stage and not tnl render functions as in `sis_tris.c`); lighting, texgen and the texture matrix stay in the
   core; unsupported state, clipped vertices and unplaceable textures take the core's swrast path after the
   pending stream is submitted.
4. Kernel (SIS.CKM sources, `scripts/build_kernel.py`): `sis315_3d_verify.c` (closed register list, value rules,
   owned colour/depth surfaces and texture heap, clip inside the drawable, complete draw state, finite floats,
   packet sizes), `sis315_3d_exec.c` (NIL-padded 128-bit groups to the queue writer, idle proof),
   `sis315_3d_owner.c` (layout planner, open/submit/revoke/hand-back/close with the class initialisation stream
   as the 2D hand-back, quarantine). The queue writer is `sis_port_queue3d` in the DDX port glue: the upstream
   SISVRAMQ macros, so the shared write pointer remains the DDX's (`ddx.c` binds it as `ddx_queue3d`).
5. Evidence (host): `tests/host/test_sis315.py`. The encoder's triangle stream and the vendor ICD's captured
   stream render pixel-identical images in the host model for both classes (65536 of 65536 pixels); real GL
   programs through Mesa 6.5.3 render on the hardware path in eight of ten scenes and match Mesa's own swrast
   images (pixel-identical triangle; edge, blend-rounding and line-rasterisation differences elsewhere, all
   printed as diagnostics); the two fallback scenes stay on swrast; about 14000 single-word mutants of the
   feature stream per class are refused or, when accepted, write only inside the binding.

### Status

6. Provider wiring (`sis315_3d_gl.c`, SIS.CKM): the session around the owner (planner from the scanout and the
   region below the DDX's queue/cursor reservation, the `sis315-3d-vram` registry claim and the kernel-only view
   used for texture/back/depth transfers, the durable attempt marker `accel-3d-sis315-1039-%04x.cfg` declared as
   the provider's third attempt file, the presenter section), the DRM frontend (private driver id 17, CONTROL
   SUBMIT/IDLE, transfers) and its render3d backend, and the provider's stop calling the session's stop first.
   Classes from the PCI device: 0325/6325 class 0x400, 0330/6330 class 0x800, 0310/0315/5315 refused (E1).

### Status

Not complete. The sis315 descriptor keeps `R3D_SOFTWARE_ONLY` (and `attempt_3d_mask` 0), so render3d never
attaches the backend and no client reaches the session: admission waits for a first hardware run on a class
0x400 or 0x800 board. WGL registration is not written: opengl32 has no module for the Mesa 6.5.3 build (a
`cm_*` boundary module, as the Gallium families have, whose context is this renderer and whose transport is
DRM driver 17). The provider does not yet hook `attempt_retire` for the 3D marker. No hardware run exists
(E1-E10 in the specification and the ledger).

## Round 19: SiS 315/330 admission, the ICD's remaining features, ciukigl-sis315.dll (fx-sis315 round 3, 2026-11-29)

Lead decisions of 2026-11-28 20:40 (directive fx-sis315, Round 3), under driver rule 1 (a device is enabled when
functional tests pass and real faults are detected and contained) and the owner's rule that no feature is gated
without his permission:

1. Admission. The sis315 descriptor is `R3D_UNQUALIFIED` with `sis315_3d_backend` (`register.c`), the provider's
   third attempt file guards 3D only (`attempt_3d_mask` bit 2) and the session's marker is retired outside the
   presenter (`attempt_retire = sis315_3d_attempt_retire`). Fault containment: every session runs a first-use
   functional test before the client's first stream (`sis315_3d_owner_selftest`, specification Section 11): a
   kernel-built stream (initialisation, a 2D fill, one flat triangle) through the same verifier and executor, the
   idle proof, two pixels read back through the kernel's view. A queue or idle failure quarantines the provider
   (the shared queue is in an unknown state); wrong pixels from an idle engine lose only the 3D path for the boot
   (`lost3d`: the session is handed back to 2D, the marker is kept as a retained attempt, `available()` and
   `plan()` refuse). A retained marker of an earlier boot or a marker that cannot be written also loses only the
   3D path. The stream's words are constants (no floating point in the kernel); the host test compares them with
   the encoder's for the same state, word for word, for both classes and both colour depths. Hardware evidence
   E1-E13 stays the ledger's qualification, not a gate.
2. WGL. `ciukigl-sis315.dll` is a per-family PE DLL behind the `cm_*` boundary over DRM driver 17, as fx-i740 round
   3 did for `ciukigl-i740.dll`: the Mesa 6.5.3 core, the renderer (`sis315_emit.c`, `sis315_render.c`,
   `sis315_spans.c`), the DRI bootstrap (`sis315_dri.c`), the boundary (`sis315_module.c`) and `sdk/mesa/device.c`
   unchanged (`sdk/mesa-historical/sis315_module.py`, built with the Gallium PE profile). opengl32 registers family
   17 (`GL_MODULE_FAMILY_SIS315`, `gl_module_dll`); `scripts/win32/sis315.py` builds and caches it from
   `apps/build_apps.py` and `scripts/build_image.py` stages it in `C:\WINDOWS\SYSTEM` (on a tree with
   `scripts/win32/glmodules.py`, fx-gpuhist round 18, it becomes that recipe's `CIUKIGL-SIS315.DLL` entry). DRM
   family numbers: 16 Riva 128, 17 SiS 315/330, 19 Intel740, 20 S3 ViRGE (fx-gpuhist round 20); 17 is unique.
   The swap is the kernel's PRESENT: after the idle proof the back buffer goes onto the leased scanout with the
   DDX's own screen-to-screen copy (`sis_port_copy`: xf86-video-sis's SiS310 2D path), the back buffer being
   planned a whole number of scanout rows below the front buffer; a CPU copy through the kernel's view is the
   fallback when the DDX refuses the rectangle. Transfers of the planes now honour the surface pitch (the device
   sends packed rows).
3. Capture tree. `build/sis315re` was deleted at the end of the round. The harness source (CiukiOS's own code,
   no vendor code, tables or strings) is `tests/host/sis315_vendor/`; `tests/host/test_sis315_vendor.py` copies the
   pinned `sisgl.dll` from the owner's pack and regenerates every capture into the ignored `build/sis315-vendor/`,
   as fx-tridentxp's vendor test does, then pins the facts the specification cites and prints the diagnostic.

### The ICD's remaining features, each from its own command sequences

Round 3 scenes of the harness (specification Sections 1 and 9) gave: the culled-orientation bit and the absence
of any packet for `GL_FRONT_AND_BACK`; fog modes, parameters and colour; the stencil function, operations and
write mask, and the 3D clear of the 24/8 surface with its pre-transformed quad; the 32-bit depth layouts and the
26-bit floating depth word (from the ICD's own CPU read-back); two texture units, their vertex format, the
combiner words of every GL 1.3 environment for both units and classes and the environment colours; the format
chosen for every GL internal format, wrap fields, filter bits, mipmap level addresses and pitch halfwords; the
per-unit texture-invalidate word written in the first draw after an upload; primitives crossing the near plane
sent unclipped. The renderer drives all of them (fog, stencil, culling on the chip, mipmaps, two units, MODULATE /
REPLACE / DECAL / BLEND / ADD, the ICD's upload formats A8R8G8B8 / X8R8G8B8 / A4R4G4B4 / X1R5G5B5, narrow rows,
Z16 / Z32 / Z24S8, scissored hardware clears, clipped primitives); the states the ICD encodes but CiukiOS leaves to
Mesa are the per-pixel fog hint, polygon line/point modes, texturing on unit 1 alone, LOD bias, DECAL on
non-RGB formats and class 0x800's alpha BLEND of intensity textures.

### Evidence (host)

- `tests/host/test_sis315.py` (7 tests): both classes; the round 2 scenes; the first-use functional test (pass,
  wrong pixels, hang; the stream equals the encoder's); round 3 scenes on the chip model (Z24S8 stencil and 3D
  clear, Z32, two units, A4R4G4B4/X1R5G5B5, BLEND, narrow rows, mipmaps, mirror/border, fog linear/EXP/EXP2,
  culling, near-plane clipping); three mutation sweeps per class (about 15000 mutants each; accepted mutants write
  only inside the binding); Mesa 6.5.3 with real GL calls in eight hardware scenes per class through the CiukiOS
  spans; the WGL module path (`sis315_wgl_test.c`: cm_* boundary, DRI bootstrap and `device.c` over a fake kernel
  made of the real owner, verifier, executor and the chip model: triangle, texture upload, software spans,
  24/8 stencil, present); the wire numbers; the PE build of `CIUKIGL-SIS315.DLL` (imports msvcrt and kernel32
  only, exports exactly the 26 `cm_*` functions opengl32 resolves) and its staging.
- `tests/host/test_sis315_vendor.py` (8 tests, skipped without the owner's pack): regenerated captures, pinned
  facts, and the diagnostic: the CiukiOS verifier accepts the vendor ICD's own streams for every state CiukiOS
  drives (the refused marks are exactly the states left to Mesa, and the ICD's whole-window clear whose clip names
  one row past the window); the vendor and CiukiOS streams for the same triangle, culling and model-view states
  render pixel-identical in the model and the fog states within 2/255 (the fog colour's rounding).

### Status

LANE COMPLETE on host evidence: renderer, verifier, owner wiring with the functional test and fault containment,
DRM frontend with the swap, and WGL registration. No hardware run exists: E1-E13 (specification Section 10 and
the ledger) need a class 0x400 (315PRO/650/661/741) or class 0x800 (330/660/760) board; the canonical build and
the module link of SIS.CKM are the lead's integration check.

## Round 20: the ICD's 24/8 depth layout, the vendor texture pitch, the session unit on the host (fx-sis315 round 4, 2026-11-29)

Lead decisions of 2026-11-29 01:51 (directive fx-sis315, Round 4), under driver rule 2 (copy the vendor's working
sequences):

1. 24/8 depth layout: what the vendor driver does. `sisgl.dll` keeps a 24/8 surface in the 32-bit layout
   (`0xF08`/`0xF18`, depth cleared with the 2D fill) until the context's first stencil use, `glEnable(GL_STENCIL_TEST)`
   or a non-zero `glClearStencil`; its routine at 0x69077BB4 then shifts every depth word right by two on the CPU,
   shifts the depth clear value, and programs the stencil layout `0xF0B`/`0xF1F` for the rest of the context (once,
   GL_RENDER mode, stencil buffer present). Round 4's capture scenes `zslayout` and `zstrigger` and planted depth
   words show each step (specification Section 6.2). The conversion also settles the depth field the model already
   used: the 32-bit encoding shifted right by two in bits [23:0] is the vendor driver's own. CiukiOS now does the
   same: `sis315_target.stencil_layout` in the encoder, the switch in the Mesa glue's `Driver.Enable` and
   `Driver.ClearStencil` hooks (and, a CiukiOS addition, at a stencil draw or clear that finds the surface unswitched),
   the depth plane shifted by the platform through its span transfers (`sis315_planes_stencil_layout`, DRM READ and
   UPLOAD of the depth plane in `ciukigl-sis315.dll`). Round 3's fixed stencil layout is gone.
2. Minimum texture pitch: the vendor's. `sisgl.dll` enforces none: it programs the logarithm of the pitch DirectDraw
   returns (4- and 8-byte pitches accepted in the harness). The vendor's pitch is its display driver's: `sisgrv.dll`
   6.14.10.3652 DdCreateSurface (0x47AC2) gives a surface with an RGB pixel format `lPitch = (bits * width / 8 + 15)
   & ~15` (0x47FF5-0x48021), so 16 bytes minimum. `sis315_texture_pitch` is that formula (unchanged results for the
   power-of-two widths GL 1.x allows).
3. Merge route: unchanged on this branch (`scripts/win32/sis315.py` stays until the lead moves it into
   `scripts/win32/glmodules.py` after fx-i740 and fx-gpuhist).
4. `test_accellost`: sis315 is the seventh worker family. The fixture's family indices are now generated
   (`accellost_family_ids.h`, `ACCELLOST_<NAME>` from the test's family table) and each descriptor's real
   `attempt_retire` symbol is passed in (`HEALTHY_RETIRE`), so no fixture compares a raw index; the healthy-owner
   fixture compiles `sis315_3d_gl.c` itself for sis315 (the session's marker owed after a stop under the presenter,
   retired by the worker; the five injected CLEAR failures block the restart until retried, as `display_driver.h`
   requires of a retirement).

Then: `tests/host/sis315_session_test.c` compiles the kernel session unit `sis315_3d_gl.c` with a fake kernel
(registry, MMIO view, marker files, presenter section, the DDX copy) over the production DRM transport (`drm.c`,
`render3d.c`), owner, verifier and executor, with the host chip model as the engine. Both classes: the attempt
marker, the first-use functional test passing, failing with wrong pixels (only the 3D path lost: marker retained,
`plan()` and the transport refuse, never retired) and hanging (provider quarantined), a retained or unwritable
earlier marker, copied streams and refusals, the idle barrier, pitch-aware plane transfers (packed rows onto a
2432-byte pitch for a 600-pixel mode), the swap through the DDX's copy and its CPU fallback, a copy fault
quarantining, the provider's stop under the presenter without file I/O, `attempt_retire` (cleared, error returned,
nothing owed, kept after a quarantine) and the module release.

### Status

LANE COMPLETE on host evidence (round 4). Hardware items E1-E13 remain; E9 and E10 are narrowed to the board checks
the specification names.

## Round 21: the ICD's 0x8B0C shadow and its words around the layout switch (fx-sis315 round 5, 2026-11-29)

Lead decisions of 2026-11-29 02:33 (directive fx-sis315, Round 5), under driver rule 2 (copy the vendor's working
sequence):

1. Stencil around the layout switch: exactly what `sisgl.dll` emits. A stencil clear before the switch emits no
   command (the ICD's dispatch carries only its state block) and leaves the depth words; the ICD relies on bits 26-31
   of the 32-bit words being zero, which the shift at the switch makes stencil 0. The new capture scene `zstop` plants
   words with zero and with non-zero top bits: they are unchanged by the clear and read stencil 0 and `0x3F` after the
   switch. The scene `zsel` shows that nothing but `glEnable(GL_STENCIL_TEST)` and a non-zero `glClearStencil` in
   `GL_RENDER` switches: after those calls in `GL_SELECT` the surface stays in the 32-bit layout, stencil clears emit
   nothing and a stencil draw goes out in the 32-bit layout. CiukiOS now does exactly that (round 4's extra 3D
   stencil clear and its switches at a stencil draw, span or clear are gone), with one exception: the stencil draw in
   the 32-bit layout, which the verifier refuses (exact-chip item E14), takes Mesa's path.
2. 0x8B0C in stencil draws: the vendor's dependency on GL call order. The ICD keeps the register's value in its
   context (+0x157AC): `0xFFFFFFFF` at creation (0x69017DC3), the write mask put into bits [31:24] by its stencil
   derive (0x690778D0, called in the validation pass at 0x69097747), and `0xFF000000` written by the depth validation
   that follows (0x69070E74, at 0x69097757) when stencil is on and depth is not written (0x69070F4A-0x69070F7F). Eight
   capture scenes with different call orders (`zso_*`, 64 marks, both classes alike) settle when each step runs: the
   derive after every stencil call, `glEnable`/`glDisable(GL_STENCIL_TEST)` and `glPopAttrib`, redundant calls
   included, never after depth calls, `glPushAttrib` or `glClear`; the validation at every draw and `glClear`. The
   same captures give the 3D clear's words (bit 11 unless both are cleared, the GL mask for a stencil-only clear,
   `0x00FFFFFF` for depth only, no word for both), which round 3 had transcribed incompletely. CiukiOS keeps the same
   shadow (`sis315_zs_validate`; the Mesa glue wraps those GL entry points in the context's dispatch table because
   Mesa drops redundant calls). The scenes are written once (`tests/host/sis315_vendor/zs_orders.inc`) and run by
   the vendor harness and by Mesa 6.5.3 with the CiukiOS renderer: all 63 marks CiukiOS sends carry the vendor's
   words. The host model's reading of the word (0x8B04 bit 11 makes 0x8B0C [23:0] the depth write mask) is recorded
   with exact-chip item E10, which now also names the two questions the order dependence raises on the chip.

### Status

LANE COMPLETE on host evidence (round 5). Hardware items E1-E14 remain (E14 new).

## Round 22: the select-mode stencil draw and the ICD's pixel operations (fx-sis315 round 6, 2026-11-29)

Lead decisions of 2026-11-29 03:07 (directive fx-sis315, Round 6), under driver rules 1 and 2:

1. Select-mode corner: the vendor sends the stencil draw that follows a first stencil use in `GL_SELECT` in the
   32-bit layout. CiukiOS now sends the same words; the verifier admits the stencil-test bit on the binding's 32-bit
   depth surface in either layout (bounds, ownership and the depth control word unchanged; a 16-bit depth surface
   still refuses it). E14 records the first board check; the host model reads the stencil in bits [31:24] over the
   26-bit depth field, where the ICD's own CPU pixel path stores it in that layout.
2. Copying the vendor's word values, including those that look like vendor bugs: confirmed (the round 5 shadow).
3. The model's reading of 0x8B0C (bit 11 makes bits [23:0] the depth write mask) stands as the documented
   assumption under E10.

The probes the round asked for, in the vendor harness (`zs_orders.inc` scenes zpop, zpx, zpx_draw, zpx_copy,
zpx_bitmap; vendor-only zgpa and zpxdepth; both chip classes alike; `docs/design/sis315-3d-commands.md` 6.2):

- `glDrawPixels` and `glCopyPixels` run on the CPU (no command) and validate the ICD's state first, so they move
  the 0x8B0C shadow as a draw does. Stencil-index draws and copies replace bits [31:24] under the write mask and
  keep bits [23:0] in both layouts, without the stencil test; `glReadPixels` returns bits [31:24] in both
  layouts; a colour draw with the stencil test applies the stencil operation to bits [31:24]. Mesa 6.5.3 with the
  CiukiOS renderer stores the same 28 values (`zs_pix_expect`), after two CiukiOS changes: the stencil spans reach
  bits [31:24] before the switch too, and the depth spans no longer rewrite a word swrast writes back unchanged.
- `glBitmap` is a 3D draw in the ICD (a pre-transformed quad with an alpha texture); it validates and leaves the
  stencil derive pending. CiukiOS draws bitmaps on Mesa's path with the same shadow effect; the hardware bitmap is
  not implemented.
- `glStencilFuncSeparate`, `glStencilOpSeparate`, `glStencilMaskSeparate`, their ATI forms and
  `glActiveStencilFaceEXT` are not exported (`DrvGetProcAddress` returns NULL); there is nothing to copy. CiukiOS
  keeps Mesa's entry points (no feature gated) and has them re-derive the shadow.
- `glPopAttrib` restoring a stencil test first enabled in `GL_SELECT` does not switch the layout; Mesa's
  `glPopAttrib` does not either.
- Not copied, a decision for the lead: when the ICD's CPU pixel path writes depth, it writes the whole word as a
  32-bit unsigned depth (stencil byte included) in both layouts, and writes no depth at all in the 32-bit layout
  with the default unpack alignment; CiukiOS writes depth in the 3D engine's encodings.

### Status

LANE COMPLETE on host evidence (round 6). Hardware items E1-E14 remain.

## Round 23: the ICD's hardware glBitmap, the 3D clear's clip words, the other validation points (fx-sis315 round 7, 2026-11-29)

Lead decisions of 2026-11-29 03:37 (directive fx-sis315, Round 7): (1) the vendor's CPU pixel-path depth values are
not copied (driver rule 2 covers the hardware programming sequence, not software pixel data that contradicts GL);
(2) `glStencil*Separate` stay exported as Mesa has them. Done, with the specification
(`docs/design/sis315-3d-commands.md` 6.2, 7.2, 7.3, 9, 10):

1. Hardware `glBitmap` as `sisgl.dll` draws it. New vendor scene zbm (both classes): the ICD draws every bitmap with
   the 3D engine, a pre-transformed quad of seven-word vertices (window x, y, depth, 1/w, colour, s, t) with a
   16-bit texture of format `0x62` (`0xFFFF` per set bit) in a bitmap cache, the enable word with `0x1400` and bits 9
   and 11 clear, 0x8B04 bit 28, 0x8BAC/0x8BB0, then the end sequence and unit 0 restored (or `0xFFFFFFFF`).
   CiukiOS emits the same words (`sis315_emit_bitmap`), places the texels in the session's texture heap, and the
   verifier admits the block with the usual bounds and ownership checks (texels in the heap at the programmed
   pitch, the format only on unit 0 and only for the quad, the quad only with its enable word and bit 28, unit 1
   programmed when enabled, the invalidated unit unusable until written again). Not copied (decision 1's reasoning):
   the ICD ignores GL's unpack state for the texels; CiukiOS follows GL. Recorded and not copied: the ICD draws at an
   invalid raster position, and in class 0x400 sends a triangle after a bitmap in the same batch under the bitmap's
   vertex size. The raster colour's quantisation is the ICD's (pinned over 1021 values); its vertex colours use
   another rule, which CiukiOS does not copy yet (report decision item).
2. The whole-window 3D clear: round 3 refused it because the ICD names the clear's end, one column and one row past
   its last pixel, in the clip registers, and the verifier refused any clip maximum outside the drawable. The new
   zclip scene shows the rule for every clear (scissored ones too). CiukiOS now emits the vendor's words, and the
   verifier admits a maximum equal to the drawable's size on the clear quad only, when the at most one pitch and one
   word such a pixel could reach past the depth surface are the session's own texture heap (the planner puts it
   there); E5 records the board check.
3. `glReadPixels` validates the ICD's state (scenes zpx_read, zpx_readz, zpx_readc against the control zpx_none;
   its entry makes the same five calls as `glDrawPixels`). The probe also showed that `glRasterPos` and
   `glWindowPos*ARB` validate, and in `GL_SELECT` leave the stencil derive pending, which round 6's scenes had
   mixed into the pixel operations' rows: the shared scenes now set the raster position first, and CiukiOS
   validates at those entry points too (110 marks, all matched by Mesa with the CiukiOS renderer).

Host evidence: `tests/host/test_sis315.py` (the encoder's words against the vendor's, verifier refusals, model
pixels, three new mutation sweeps per class; the bitmap scenes of the Mesa test match Mesa's own bitmap pixel for
pixel, a gate), `tests/host/test_sis315_vendor.py` (`test_bitmap`, `test_clear_clip`, 110 zs rows).

### Status

LANE COMPLETE on host evidence (round 7). Hardware items E1-E15 remain.

## Round 24: the ICD's vertex colour packer and `glRasterPos` in `GL_FEEDBACK` (fx-sis315 round 8, 2026-11-29)

Lead decisions of 2026-11-29 04:28 (directive fx-sis315, Round 8): bitmap unpack state follows GL; the vendor's quad
words stay (E15); the behaviours recorded as not copied stay not copied. Done, with the specification
(`docs/design/sis315-3d-commands.md` 6.2, 7.3, 7.4, 9):

1. The vertex colour rule, copied into the colour words (register words, driver rule 2). The new vendor scene zvc
   (both classes) probes the steps n / 256, one ulp either side, n / 255, bands of 2^-j steps, out-of-range values
   and every entry path; the static disassembly locates the single packer behind them (`sisgl.dll` 0x6901B39C, its
   alpha-255 sibling 0x6901B300): each channel is v plus a constant (1.0 for red, green and blue, 1 - 17 * 2^-24
   for alpha) stored as a float, then 255 / 0 / bits 22..15 by unsigned comparison. Round 7's reading
   ("trunc(v * 256), alpha one lower at 0.25/0.5/0.75") was a sample of it. CiukiOS packs every vertex colour the
   same way (`sis315_vertex_colour`), including the ICD's 255 for a colour below -1, which GL would clamp to 0
   (report item). Lit vertices: the ICD lights on the chip and sends no colour; CiukiOS lights in Mesa and packs
   the result with the same rule.
2. `glRasterPos` in `GL_FEEDBACK`: it validates and leaves the stencil derive pending exactly as in `GL_SELECT`
   (zpx_rpos_fb, against the control zpx_fb_none); CiukiOS's raster-position wrappers do the same. The zs tables
   hold 116 marks, all matched by Mesa with the CiukiOS renderer.

Host evidence: `tests/host/test_sis315.py` (the packer at the 0.25/0.5/0.75 boundaries and out of range; a Mesa
scene whose 15 vertex colour words equal the vendor's; 116 zs marks), `tests/host/test_sis315_vendor.py`
(`test_vertex_colours` over every zvc mark, both classes; the round-7 `vc_points` assertion now uses the packer).

### Status

LANE COMPLETE on host evidence (round 8). Hardware items E1-E15 remain; no new item (the packer is fully
determined by the ICD; the chip only receives the words).

## Round 25: on-chip transform and lighting, the largest packet, clamped colours (fx-sis315 round 9, 2026-11-29)

Lead decisions of 2026-11-29 04:57 (directive fx-sis315, Round 9). Done, with the specification
(`docs/design/sis315-3d-commands.md` 4, 5, 5.1, 6.7, 7.4, 9, 10):

1. Colours are clamped to [0, 1] before the ICD's packer (decision 1); the packer is unchanged.
2. Flat shading keeps the GL provoking (last) vertex; for lit primitives that includes the normal (decision 2).
   The chip's provoking vertex is ledger item E17.
3. The verifier admits the largest packet the ICD sends, 32868 words (decision 3; measured on the vendor scenes
   zbig and zbig2, every layout and primitive, both classes). One copied stream now holds 34816 words (136 KiB,
   the owner record's staging copy, in pages allocated per 3D attempt). Bounds and ownership checks are unchanged.
4. On-chip lighting as `sisgl.dll` programs it (decision 4).
   - The verifier admits the transform-and-lighting words in the forms the ICD sends: 0x9400, 0x9A00, 0x9A04,
     the material blocks, the light-model ambient, and the slots (class 0x400: only the words the ICD writes).
     It also admits the lit layouts with 0x8AB4 and 0x8ADC = 1. A lit draw must match its words; the
     separate-specular bit only appears on lit draws.
   - The Mesa glue drives the engine from GL state with the ICD's arithmetic and its validation rule (Section 5.1).
   - Evidence: the shared lighting scenes give 234 marks per class. 227 match the ICD's lighting words and lit
     vertices by digest; 7 are recorded deviations (flat shading, and the model-view of an oblique-axis
     `glRotatef`).
   - The host model evaluates the lighting (E16). It matches Mesa's own lighting within 8/255 except at 19 of
     16384 pixels (a diagnostic, not a gate).
   - Found on the way: Mesa 6.5.3's immediate-mode per-vertex material arrays were broken upstream. The build copy
     takes upstream's later computation (PATCHES.md item 57); this affects every family that uses the core.

Host evidence:
- `tests/host/test_sis315.py`: the encoder and verifier lit layouts; the ICD's arithmetic against its own words;
  the refusal probes; the 32868-word packet accepted and one triangle more refused; a lit mutation sweep; the Mesa
  lighting digests and the lit pixel scene.
- `tests/host/test_sis315_vendor.py`: `test_lighting`, `test_lighting_words` and `test_largest_packet` over fresh
  captures; the coverage diagnostic now verifies the big marks one submission at a time.

### Status

LANE COMPLETE on host evidence (round 9). Hardware items: E1-E15, plus E16 (the chip's lighting) and E17 (its
provoking vertex).

## Round 26: display-list materials, the colour-material colour, the remaining validation triggers (fx-sis315 round 10, 2026-11-29)

Lead decisions of 2026-11-29 11:44 (directive fx-sis315, Round 10): R9-1 Mesa's matrix arithmetic stays; R9-4
the ICD's stale fog words and 0x8B00 bit 9 are not copied; R9-5 the shared Mesa fixes merge with this lane.

1. **Display-list materials (upstream backport).** Mesa 6.5.3's `vbo_bind_vertex_list` bound a list's attributes
   to the arrays of their source indices, so per-vertex materials never reached the lighting stage. The build
   copy applies upstream e04c58e06842 (2007-09-14, bug 10604), 8fc1a6808d88 (2007-09-20) and the save hunk of
   a2e6beade196 (2008-05-16) verbatim, with f0676cc4223f (2007-12-28), the display-list leak at context
   destruction the new host checks exposed (PATCHES.md item 60; a2e6beade196 is also the upstream form of item
   57). Two host gates fail without it: a list's per-point materials draw exactly as immediate mode, and lit
   triangles with per-vertex list materials are pixel-identical to immediate mode.
2. **Colour material for vertex arrays and display lists.** Probed in the vendor harness (scene zlitva, shared
   with the Mesa test). The ICD keeps one colour-material colour per batch:
   - a lighting validation takes the current colour;
   - `glColor*` outside `glBegin`/`glEnd` (immediate or replayed) and `glColorMaterial` set it;
   - colours inside `glBegin`/`glEnd` and colour arrays do not.
   So vertex arrays take the colour current at the draw, and display lists the colour their own outside `glColor`
   sets. The ICD neither splits a batch nor changes its words at a later `glBegin`. That contradicts round 9's
   per-primitive split, which only single-primitive marks had tested; the split is removed. CiukiOS hooks
   `glBegin`, `glColor*` and `glVertexAttrib*NV` (the form a Mesa display list replays `glColor` in) in vbo's
   vertex format, and `glColorMaterial` in the dispatch (PATCHES.md item 64; spec 5.1).
3. **The remaining validation triggers.** Scene zlitcm2: 198 probes over the GL 1.1 entry points that set state
   outside `glBegin`/`glEnd` and the state-setting extension entry points both the ICD and Mesa 6.5.3 provide,
   plus 50 same-value probes; vendor-only zlitcap for the states CiukiOS draws on Mesa's path. Static reads of
   `glEnable`, `glDisable`, `glHint`, `glColorMaterial` and the direct `or [ctx+0x38F4], 1` sites back them.
   - New triggers: about thirty capabilities and fifteen entry points. `GL_LINE_STIPPLE` triggers on class 0x400
     only.
   - Redundant calls count, except `glDisable` of a disabled light or clip plane and an unchanged `glViewport`.
   - The CiukiOS wrappers copy the list (spec 5.1).
4. **Shared-core sanitizer findings, by class** (PATCHES.md items 61-63). The new scenes reached core paths no
   family had exercised under the nonrecovering sanitizers:
   - `NULL + offset` for client arrays and indices (`glArrayElement`, `glDrawElements`, split and rebase);
   - the `glArrayElement` dispatch through generic function types;
   - signed shifts into the sign bit (polygon stipple, `glLoadMatrix`, the 8888 pack macros, the span clipper).
   Each was fixed for its whole class in the core. `tests/host/test_gpuhist.py` passes with them.
5. `GL_MULTISAMPLE` no longer sends a batch to Mesa's path. It has no effect without sample buffers, which Mesa
   6.5.3's visuals do not have, and the ICD draws with it on, its initial state.

Recorded deviations (`LIT_DEVIATES`, 15 of 773 marks per class):
- the seven of round 9;
- packets the ICD merges across Mesa pipeline runs (`glMultiDrawArraysEXT`, arrays then immediate primitives, a
  `glColor` that makes vbo extend its vertex, a list split by `glColor`);
- the byte-packed colour of a `GL_COMPILE_AND_EXECUTE` list (also when it is replayed later);
- the ICD drawing a list's per-vertex materials as one draw with the last material (GL and CiukiOS: per vertex).

Host evidence:
- `tests/host/test_sis315.py`: 758 marks per class match the ICD's lighting words and lit vertices, plus 15
  recorded deviations, and the two display-list gates.
- `tests/host/test_sis315_vendor.py`: `test_validation_triggers` and `test_colour_material_colour` over fresh
  captures; `test_lighting` over 773 marks.
- `tests/host/test_gpuhist.py`: the other families with the patched core.

### Status

LANE COMPLETE on host evidence (round 10). No new hardware item; E1-E17 unchanged.

## Round 27: packet boundaries, glAccum with an accumulation buffer (fx-sis315 round 11, 2026-11-29)

Lead decisions of 2026-11-29 12:38 (directive fx-sis315, Round 11): R10-1 the per-batch colour-material rule and
R10-3, R10-4 confirmed; R10-5 the shared-core fixes merge with this lane; R10-2 copy the vendor's merging of separate
draws into one packet.

1. **Packet boundaries.** Measured in the vendor harness with new shared scenes (`pkt_calls.inc`): zpkt and zpku
   put every probe of zlitcm and zlitcm2, 36 same-value or single-call probes and 31 drawing structures between
   two triangles; zpkc measures the colour-material colour after each kind of close. The ICD keeps one packet open
   across draws and calls; it closes it when the records before the next packet differ, at a fixed set of calls on
   both classes (matrices of the model-view and projection stacks, `glDepthRange`, `glPolygonStipple`, changed
   `glViewport`/`glPolygonOffset`/materials, every `glMateriali`, some `glEnable`/`glDisable` and `glPopAttrib`
   groups, the clears, pixel paths, `glAccum`, `glFlush`, `glFinish`) and, on class 0x800, also at every lighting
   validation and a few point-state calls. The colour-material batch spans packets and ends only at `glFlush`,
   `glFinish`, the CPU pixel paths, `glAccum`, a material change, `glPopAttrib` of the lighting group and
   `glEnable(GL_COLOR_MATERIAL)`. CiukiOS keeps the packet open across Mesa pipeline runs and copies those rules
   (PATCHES.md item 67; spec Section 4). The five round-10 deviations of merged packets now match.
2. **glAccum with an accumulation buffer.** Every pixel format of `sisgl.dll` has a 64-bit accumulation buffer, so
   round 10's vendor probe already had one; the Mesa test now runs zpka with one too. No operation validates the
   lighting words; each closes the packet and ends the batch, an accumulation clear only splits it.
3. **Entry points.** The `GL_ARB_vertex_program` entry points both drivers implement neither validate nor close
   the packet (zpkv). The state-setting entry points the ICD implements and Mesa 6.5.3 lacks
   (`GL_SGIS_multitexture`, `GL_KTX_buffer_region`, `GL_WIN_swap_hint`, `GL_ATI_vertex_array_object`,
   `GL_ATI_element_array`, `GL_NV_vertex_array_range`) do neither either (vendor-only zpkx); nothing to copy.
4. **Shared-core sanitizer findings, by class** (PATCHES.md items 65-66): the accumulation buffer's float-to-short
   conversions, and the zero-length `memcpy`/`memset`/`memcmp` wrappers (the ARB program grammar's empty array).
5. **Not copied:** the ICD dispatches a packet interrupted by `glBitmap` with its length word still 0 (zpkb); that
   stream is outside the grammar the verifier enforces. CiukiOS closes the packet with its length.

Recorded deviations (`LIT_DEVIATES`, 10 of 1555 marks per class): the seven of round 9 and three of round 10 (the
`GL_COMPILE_AND_EXECUTE` colour, its replay, a list's per-vertex materials).

Host evidence:
- `tests/host/test_sis315.py`: 1545 marks per class match the ICD's words and packets, plus 10 recorded
  deviations; the bitmap structure check; the display-list gates.
- `tests/host/test_sis315_vendor.py`: `test_packet_boundaries` (the close sets per class, the batch colours, zpka,
  zpkv, zpkx, zpkb) over fresh captures; `test_lighting` over 1555 marks.
- Mutations of the glue fail 661 (no joining), 570 (no closing call), 294 (no class 0x800 validation close) and
  30 (no batch end) marks.
- `tests/host/test_gpuhist.py`: the other families with the patched core.

### Status

LANE COMPLETE on host evidence (round 11). No new hardware item; E1-E17 unchanged. The packet capacity
(CiukiOS 3072 words, the ICD's vertex block about 32,700) is report item R11-3.

## Round 28: packet capacity, the vendor's extensions, copy-texture and pixel calls (fx-sis315 round 12, 2026-11-29)

Lead decisions of 2026-11-29 13:21 (directive fx-sis315, Round 12): R11-1 add the extension entry points
`sisgl.dll` advertises and Mesa 6.5.3 lacks (its extension list is the scope; software where the chip has no
path); R11-2 close an interrupted packet with its correct length (confirmed, unchanged); R11-3 fill packets to the
vendor's size with its per-layout capacity rule, accepting the larger render record and staging; probe and copy
`glCopyTexImage*`, the pixel calls in error cases and at an invalid raster position, and the colour matrix mode.

1. **Packet capacity** (spec Section 4, "Packet capacity"). The ICD's command buffer limit is its start plus
   `0x20000` bytes [D:0x69019CEC]; after each chunk of a draw and at the end of each draw it closes the packet and
   submits once the write position is past that limit [D:0x6901AEC6]. The chunk sizes were measured per primitive
   and path (36 input vertices for glBegin/glEnd and display lists [D:0x6901F824], 144/72/36 for vertex arrays
   [D:0x690201FB, 0x690202A3]) by varying the draws and the vertices already in the packet; the registry value
   `GL_Vertex_Block_Size` does not take part in this mode. CiukiOS copies the rule (PATCHES.md item 71): its
   position is its stream since the initialisation block plus the open packet, less the records it adds to the
   state block the ICD sends; the verifier admits packets up to the rule's bound (`SIS315_3D_MAX_PACKET` 37520, one
   copied stream 40960 words; E18 is the board check of packets longer than the captures show).
2. **The vendor's extensions** (spec 9.1; PATCHES.md item 72): `GL_SGIS_multitexture` (the ICD's earlier revision:
   0x835E/0x835F, measured behaviour and errors), `GL_KTX_buffer_region` (CPU copies through Mesa's renderbuffers
   after the pending stream) and `GL_WIN_swap_hint` (accepted). The stage now provides Mesa 6.5.3's required
   `Driver.GetString`, adding the three names; the WGL front-end resolves them for `wglGetProcAddress` when the
   module does and its string lists them. `GL_EXT_swap_control` is not added (no swap interval on this family).
3. **Copy-texture, pixel and colour-matrix calls** (zpkm): the four other copy-texture calls close the packet and
   end the batch at every call, failing ones included (item 73); the pixel calls in error cases and
   `glDrawPixels`/`glCopyPixels` at an invalid raster position do neither (CiukiOS already, Mesa returns before the
   driver hooks); the ICD has no `GL_ARB_imaging` (`glMatrixMode(GL_COLOR)` is `GL_INVALID_ENUM`), CiukiOS keeps
   Mesa's colour matrix (report item R12-7).
4. **Shared-core fixes found by the new scenes** (PATCHES.md items 68-70): the begin/end flags of a primitive
   continued after a vbo wrap (upstream commit d79595bf0230), a display list's wrapped triangle strip drawing a
   triangle twice (as current Mesa's shared `vbo_copy_vertices`), `glCopyPixels` with an invalid type (as Mesa
   7.11.2).
5. **Quad strips** are split as the ICD splits them (item 74).
6. **Not copied**: the ICD pads an incomplete primitive at `glEnd` with vertices from its buffer (R12-4); its fans and
   polygons from vertex arrays carry extra triangles, different from run to run in the four-word layout (R12-3);
   its KTX region reads ignore the unsent packet (R12-5).

Recorded deviations (`LIT_DEVIATES`, 20 of 1677 marks per class): the ten of rounds 9-10, four fan/polygon array
marks (R12-3), a draw after a `glClear` (R12-1: the ICD's clear opens its buffer with an 87-register state block),
a `glBitmap` at an invalid raster position (round 8, two marks) and three colour-matrix marks (R12-7).

Host evidence:
- `tests/host/test_sis315.py`: 1657 marks per class match the ICD's words and packets, plus 20 recorded deviations;
  108 packets per class closed at the full block; the vendor's extension list, KTX save and restore; the verifier
  admits the rule's largest packet and refuses one triangle more; the WGL module, session and PE module tests.
- `tests/host/test_sis315_vendor.py`: `test_packet_capacity` (every full packet past the block, one chunk earlier
  not), `test_extensions`, `test_copy_and_pixel_probes`, `test_lighting` over the new scenes.
- `tests/host/mesa_wgl_lookup_test.c`: the family entry points resolve by their extension only.
- Seven mutations of the capacity rule fail 104, 8, 8, 6, 6, 2 and 1 marks.
- `tests/host/test_gpuhist.py`: the other families with items 68-70.

### Status

LANE COMPLETE on host evidence (round 12). New exact-chip item E18.

## Round 29: the clear state block and light slots in unlit blocks (fx-sis315 round 13, 2026-11-29)

Lead decisions of 2026-11-29 14:43 (directive fx-sis315, Round 13): R12-1 copy the ICD's clear state block (the
87-register block) and so its per-record lengths (register programming, driver rule 2); R12-2 copy the light-slot
words the ICD sends in unlit blocks after lighting; R12-3 and R12-4 not copied; R12-5 confirmed; R12-6 a shared WGL
item after the GPU merge; R12-7 keep Mesa's `GL_ARB_imaging`.

1. **Evidence.** A new shared scene, zclb (`tests/host/sis315_vendor/cap_calls.inc`, 25 marks, both classes),
   ends every case with a long draw, so the digest of each mark (the length and words of every packet) shows the
   ICD's buffer position. A survey of all 438 vendor captures checked the rules below with no counterexample.
2. **R12-1** (spec Section 7.1). The ICD sends its state block before a `glClear`'s first fill while no draw has
   sent one since the buffer began, also at a second clear, once for colour and depth together, never after a
   draw (the changed registers then follow the fill). The block is exactly the one the next draw sends again. The
   fill's end sequence carries the validated enable and state words. CiukiOS copies all of it (PATCHES.md items 75,
   76). The new probes also showed that the ICD's block carries the alpha word with the alpha test and the blend
   words with blending, so the capacity position (round 12) now leaves those words in.
3. **R12-2** (spec Section 5.1). Unlit blocks after a lit draw carry the slots of that draw with the same words.
   Later `glLight*` and light enables made while unlit change nothing. CiukiOS keeps the last lit draw's slots
   (item 77).
4. **Found, not copied (report item R13-1).** The ICD sends only the changed registers before a packet it opens in
   the middle of a buffer (after a closing call, a bitmap or a clear after a draw); CiukiOS sends its complete block.
   This changes the position of a long draw that follows such a close (zclb b_mid, b_mid2, b_midst: recorded
   deviations).

### Host evidence

- `tests/host/test_sis315.py`: 1680 marks per class carry the ICD's words and packets (1657 in round 12), plus 22
  recorded deviations; zcap's c0_clr now matches; 18 clears per class sent the block in zclb; the light-slot and
  fill end words of the 25 zclb marks equal the ICD's.
- `tests/host/test_sis315_vendor.py` `test_clear_block_and_unlit_slots`: the rules above on the fresh captures.
- Mutations of the new rules (build/codex/sis315-report.md, Round 13).

### Status

LANE COMPLETE on host evidence (round 13). No new exact-chip item: the clear block and the slot words are register
writes the chip already takes in every draw block.
