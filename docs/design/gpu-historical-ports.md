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
| NV03 Riva 128 | Rounds 14-15: whole Utah-GLX driver, Mesa 3.2 core and server GLX layer as one module built for the host, the native SDK and PE (pinned X11 client headers, committed generated decoder); capture transport, D5 verifier/executor and the retained 3D session (depth 15, copied streams, durable marker, VRAM claim, revoke, idle proof, 2D hand-back through the upstream `RivaResetGraphics`) in RIVA128.CKM on the production owner; chip model to a rendered triangle on the owner's own VRAM partition (see "Round 15") | image packaging of `ciukigl-riva128.dll` (built and host-verified in round 17, not staged), exact-chip evidence (Round 16 records the frontend, Round 17 the opengl32 registration) |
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

## Round 17: Trident CyberBlade i1 scene renderer (fx-tridentxp, 2026-11-28)

Research clock: `date -Is` → `2026-11-28T10:25:43+01:00`. Directive `docs/directives/fx-tridentxp.md`; owner
decisions 2026-11-26 (renderer completed inside Mesa 6.5.3 where no complete source exists, CiukiOS additions listed
as changes to upstream) and the driver rules 2 and 3.

### Source search (wider than Round 9/10)

| Source | Result |
| --- | --- |
| [DRI Trident status](https://dri.freedesktop.org/wiki/Trident/) | Alan Hourihane's unfinished 3D driver; Mesa component in CVS, DRM and DDX on the `trident-0-0-2` branch; complete i1 specifications (2D, 3D, overlay, MC/IDCT, capture, dual head) were published through a VIA download page. No Blade3D/Ai1/XP document is named. |
| Mesa 6.5.3 `drivers/dri/trident` (pinned, [archive](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz)) | The five-unit experiment of Round 9/10. |
| [Mesa 7.5.2](https://archive.mesa3d.org/older-versions/7.x/7.5.2/MesaLib-7.5.2.tar.gz) (SHA-256 `4130f9b6209d81133dc04ce84d4bbcb9ad01a72ef3cd84adf1218237c342fbbc`), the last release before the October 2009 "Kill off trident" removal | `trident_tris.c`, `trident_dri.h`, `trident_lock.h` are byte-identical to 6.5.3; the other four units differ only in include paths/`inline` spelling and the later `_mesa_reference_framebuffer` API. **No later code fills the empty `trident_draw_triangle`**; the earlier finding stands and is now checked against the final upstream state. |
| [X.Org trident(4)](https://xorg.freedesktop.org/archive/current/doc/man/man4/trident.4.xhtml), XFree86 4.2/4.3 man pages | The DDX is 2D only: "XP series ... not hardware accelerated due to the specifications of the chip not being released". Blade3D/i1/Ai1 accel is 2D (XAA/EXA). `xp_xaa.c`, `xp4_xaa.c`, `blade_xaa.c` carry no 3D register definitions. |
| Linux [tridentfb](https://docs.kernel.org/6.1/fb/tridentfb.html), cyblafb (`whycyblafb`) | 2D only; the kernel notes say documentation for most of these devices is not available. |
| [Trident Blade 3D product brief](https://vgamuseum.info/images/doc/trident/blade3d_specs.pdf) (Nov. 2001, SHA-256 `1ed131d04badc91a5935a5a5c7f095237179f10b024af7177a7208c38025ec44`) | Feature list only (Gouraud/flat, bilinear/trilinear, mipmaps, perspective correction, 16-bit Z, fog, colour key, DXT); no registers. Used to bound what the family does, not how it is programmed. |
| DirectFB, BSD trackers, Utah-GLX (no Trident hardware directory in any snapshot), Debian/NetBSD/OpenBSD DDX copies, web searches for the XP/XP4/Blade3D manuals and for `initRegData`/`Init3D` | No open renderer, no manual. |
| **[VIA VT8601A (Apollo PLE133) rev. 1.82](https://web.archive.org/web/2020/https://www.bitsavers.org/components/viaTechnologies/VT8601A_Apollo_PLE133_North_Bridge_200110.pdf)**, bitsavers PDF through the Internet Archive (SHA-256 `fc68d3f44f8703db377111df6c8e166f00a7beeca9e68fe3e4878edb0bc36976`, 143 pages; the direct bitsavers and device.report endpoints answered HTTP 403 today) | The one complete public programming reference of a Trident 3D engine: pp.105-133 document the setup/rasterization/pixel/texture/memory-interface registers of the CyberBlade i1 (1023:8500). |

**Conclusion.** There is no complete open GL renderer for any Blade. For the XP the only public register material is the
recovered Mesa experiment (colour quad plus Z vertex word). For the **i1** the register grammar is documented in full, so the
renderer is completed inside Mesa 6.5.3 from that grammar (rule 3, 2026-11-26 decision). Blade3D (9880), the Ai1 (8600/8620)
and the XP family (9910, 8820, 2100, 2200) have no documented 3D command grammar and stay as before (XP: the recovered colour
grammar; the others: Mesa's software path); the VT8601A is not evidence for them.

### What the manual defines and what CiukiOS builds on it

pp.105-110 (loading mechanism, vertex order **RGBA, specular, W, U, V, Z, X, Y**, triangle size/delta limits: below 64x128 or
128x64, deltas of RGBAUVZ below 128), pp.116-117 (setup attribute 0x2130 bits 31-26 and 6, type 0x213c), pp.126-133 (drawing
command 0x2144 with Z/alpha-test/texture/blend enables, Z function 0x214c, texture function 0x2150, alpha 0x217c and alpha
function 0x2180 with the source/destination factor tables, texture control/colour/boundary 0x21a0/a4/ac, destination 0x21b8,
Z depth and base 0x21d8, texture base levels 0x21dc..0x21fc). The grammar is encoded as **variable-length command records**:
destination, clip, command word, optional Z block (2 pairs), optional alpha block (2), optional texture block (3 + 1 + one per
level), attribute, type, then three vertices of 2..7 words. The legacy 15-pair colour record is the smallest record, unchanged.
Specular, fog, dither, line style, culling, partial vertices, tiling, palettes, compressed and system-memory textures, texture
windows, Z bias and every other environment register are refused.

| Part | File | Content |
| --- | --- | --- |
| Builder | `sdk/mesa-historical/trident_render.c` `gpuhist_trident_i1_scene_packet` | One stateless record per triangle; checks the setup limits (the caller falls back to Mesa's software path with `-EOPNOTSUPP`), the surfaces, the texture extent, scales W into (0,1] per triangle. |
| Verifier | `src/kernel/drivers/video/historical/trident_verify.c` | Independent decoder, no FP: strict order and value masks per block, vertex ranges (finite, bounded, fixed-point U/V deltas), the binding's colour/back/Z/texture surfaces (owner, generation, offsets in the 8 MiB base range, disjoint, cursor page reserved, texture level extents with 64-bit scanline alignment). `gpuhist_trident_record_pairs` gives the record boundary the executor uses. A stream is verified whole; any invalid suffix refuses everything. |
| Executor | `historical/trident_submit.c`; `trident/i1_3d.c` | Record by record: drain, then per word the VT8601A p.113 buffer-full/PCI-write-buffer poll, never the setup-engine busy bit inside a vertex stream. |
| Mesa glue | `trident_span.c`, `trident_probe.c` (build copy, PATCHES.md "Round 17") | GL state to scene state (Z test/write/function, alpha test, blending with the manual's two factor tables, texture unit 0 2D REPLACE/MODULATE, nearest/linear, wrap/clamp/mirror), texture residency, upload and invalidation hooks. |
| Chip model | `tests/host/gpuhist_trident_i1model.h` | Independent model of the documented pipeline (interior samples only). |

**Texture residency.** The owner grants a texture heap (framebuffer offset and size, `gpuhist_trident_cpu_access`). Level 0 of
the bound 2D object is converted to ARGB8888 through Mesa's `FetchTexelc` and stored through the owner's CPU access (`begin`
proves every earlier command complete first, so recycling heap space cannot race the engine). Residency is keyed by Mesa object
identity plus a version bumped by `TexImage2D/TexSubImage2D/CopyTexImage2D/CopyTexSubImage2D/DeleteTexture`; a full heap is
flushed whole. Mipmap minification filters, `GL_DECAL`/`BLEND`/`ADD`/`COMBINE`, `GL_CLAMP` (border), borders, compressed,
non-power-of-two or >256 textures, multitexture, fog, stencil, colour masks, logic ops, scissor, stipple, culling and lines/points
stay on Mesa's complete software path (diagnostic-compared, never a gate).

### Kernel side

`trident/i1_3d.c` is the retained session of the TRIDENT provider (the Riva 128 `nv3_3d_owner` pattern): `tri1_plan` partitions
the VRAM (front where the DDX put it, back, Z24 or Z16 if the heap still fits, 256 KiB minimum texture heap, all plane bases
below the engine's 8 MiB base range, last page reserved for the cursor), `tri1_open` builds the binding from the owner's numbers
only (never a client record), `tri1_submit` copies once, verifies whole, executes, proves idle; `tri1_transfer` bounds plane
copies; `tri1_revoke`/`tri1_restore2d`/`tri1_close` stop admission, prove idle, re-arm the 2D engine and release. A failure
after the first write quarantines. `trident/driver.c` wires it (`trident_3d_*`): the DRI register whitelist now admits exactly the
scene registers, the I/O guards, idle sampling and the upstream `trident_port_restore2d` re-arm are shared with the DRI
transaction, a VRAM claim and the kernel's own view of the leased VRAM exist only while a session is open, and every 2D entry
(`trident_dri_close`) ends the session first. `trident/i1_3d_drm.c` is the DRM frontend on the shared transport (render3d
backend, private DRM id **17**, QUERY/OPEN/SUBMIT/IDLE/UPLOAD/READ/CLOSE) as `nv3_3d_drm.c` is for the Riva 128.

### Exact-chip items (hardware-support ledger)

The manual defines registers, not these semantics; each is recorded in `config/hardware-support.json` (generated from
`scripts/hwledger.py`) as unverified on silicon: units of the setup engine's U/V/W words; Z normalisation by attribute bit 6;
the texture cache through boundary bit 6; destination alpha of a 565 target; U/V delta limit in texel units; mip LOD selection
(verified, never emitted); ARGB8888 texture residency; and, for the kernel entries, the write-combined or uncached alias of the
leased VRAM. Documents only the owner could provide: the Trident CyberBladeXP/XP4/Blade3D programming manuals, and a silicon
trace of a textured, Z-buffered triangle on a 1023:8500.

### Status

Done and host-tested: builder, verifier, executor record walk, chip model, Mesa glue, owner session, kernel wiring and DRM
frontend (compiled with the kernel flags), ledger. Open: the client library that speaks the DRM exchange from the Mesa module
and the `cm_driver` registration in opengl32/WGL for private DRM id 17; the durable 3D attempt marker (the session uses the 2D
owner's existing fault record); exact-chip evidence on a 1023:8500; XP/Blade3D/Ai1 grammars (no public source).

## Round 17b: Blade-engine and XP grammars from Trident's own ICDs (fx-tridentxp round 2, 2026-11-28)

Owner decision 2026-11-28 (directive `fx-tridentxp`, Round 2): families without a public 3D grammar take it from the
vendor's Windows OpenGL driver for interoperability (EU Directive 2009/24/EC art. 6, Italian Law 633/1941 art. 64-quater).
The specification, every item with its capture or disassembly evidence, the input hashes and the method are in
`trident-blade-3d-commands.md`; the harness is `tests/host/trident_vendor/` and the evidence test `test_trident_vendor.py`.

### Decision 1: one Blade engine

Trident's Blade 3D package (miniport IDs 9880, 8400, 8500) has one ICD with one grammar, and the captured grammar is the
VT8601A register set. CiukiOS admits the Round 17 records for every chip X.Org drives through the Blade engine: 9880,
8400/8420, 8500/8520, 8600/8620 (`gpuhist_trident_blade_engine`, `gpuhist_trident_blade_device`). The kernel binding
carries the PCI device; the owner session (`tri1_layout.device`), the DRI register whitelist, the executor's per-word poll
and the DRM entries are gated on the engine, not on 8500. Idle for the non-i1 chips is the vendor's test
(`0x2120 & 0xf8800000`); the i1 keeps its stricter VT8601A test.

### Decision 2: the vendor encodings replace the manual's where they differ

Polygon opcode 0101 (the manual's 1110 is X.Org's blit opcode), sub-pixel on and Z normalisation off with Z in buffer
units, the Z-write mode of 0x214c bits 6-5 (the manual's bit-5 polarity is the opposite of the shipped driver's), the blend
unit with alpha testing, the alpha reference precision, the texture U/V ranges, map shift and cache bits. The builder's
records equal the vendor's field by field for every vendor triangle within the setup limits (11 records). The vendor exceeds
the manual's colour-delta setup limit (17 records); CiukiOS keeps the limit (software path) until a decision or a trace.

### Decision 3: the XP engine gets its own grammar and executor

BladeXP 9910 and XPAi1 8820 draw only through a command DMA engine. CiukiOS has the builder
(`sdk/mesa-historical/trident_xp.c`), an independent kernel verifier (`historical/trident_xp_verify.c`) and the executor with
the vendor's padding, kick and idle sequences (`historical/trident_xp_dma.c`), both in TRIDENT.CKM, and an independent
chip model (`tests/host/gpuhist_trident_xpmodel.h`): first triangle, feature scene (Z always/less, blending, alpha test,
565/8888 x Z16/Z32), executor faults, 2698 refused / 1398 accepted single-bit mutants with no write outside the owned
surfaces. All 40 vendor XP triangle records of the colour, Z, alpha, blend and scissor scenes are reproduced word for word.
The old 23-pair MMIO record of Round 10/11 is unchanged. XP4/XP5 (2100/2200) have no 3D evidence and are not admitted.

### Status

Done and host-tested: Blade-engine admission with the vendor encodings (builder, verifier, chip model, owner, driver gates;
the whole Mesa 6.5.3 GL comparison still shows 0 differing pixels), the XP grammar, verifier, executor and chip model, the
evidence harness and test, ledger. Open (after the fx-gpuhist round 18 merge, one Trident owner): wiring the XP executor to
a live owner (bus-master buffer, revision-derived length shift), the Trident client library and DRM frontend for every
Trident 3D chip, the `cm_*` module, the opengl32 family number and image staging; the XP Mesa glue (word transport);
exact-chip evidence.

## Round 17: the Riva 128 module in opengl32, and the ViRGE/Trident runtime audit (2026-11-28)

Lead decisions of round 17: (1) the Utah module enters opengl32 as a separate module like the Gallium
`ciukigl-<family>.dll` ones and implements the whole `cm_*` boundary, selected by the display driver's family
as the others are; (2) CiukiOS has no X11 GLX clients, so the XFree86 3.3 records are a module-private
emulation for WGL (no xddx GLX bridge); (3) i740, SiS 315/330 and Trident XP leave this lane (fx-i740,
fx-sis315, fx-tridentxp); this lane keeps the Riva 128 WGL registration and the ViRGE/Trident runtime
integration; (4) the VRAM view alias type and the post-upload barrier stay hardware items.

### Sources read

Microsoft, [Loading an OpenGL Installable Client Driver](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/loading-an-opengl-installable-client-driver)
(opengl32 loads the ICD DLL the display driver names and calls it through a table of entry points; `module.c`
adapts it: the kernel's DRM QUERY/OPEN reply names the family, the family names the DLL); the Utah-GLX 0.0 cvs
sources of the pinned Debian snapshot (`glxmesa.c` `GlxExtensionInit`, `glxcmds.c` `GLSwapBuffers`,
`glxvisual.c` `GLFinalizeVisuals`, `xsmesa1.c`/`xsmesa2.c`, `hwglx/nv/riva_glx.c`, `riva_ctx.c`); Mesa 3.2's
`context.c`/`api1.c` (`gl_get_current_context`, `gl_error`, the C entry points); `sdk/win32/opengl32/{mesa,module,
present}.c`, `sdk/mesa/device.c` and `sdk/voodoo/mesa/frontend.c` (the precedent of a second GL core behind the
same boundary); the Gallium modules' link recipe (`sdk/gallium/profiles.py link_pe`).

### The module (`sdk/utah-historical`)

| Unit | Role |
| --- | --- |
| `riva_gl.{h,c}` | the module-private XFree86 3.3 server emulation (records, services, four GC operations), the original `GlxExtensionInit` selection per session, context/visual/buffer lifecycle, swap (`GLSwapBuffers`: flush the vertex buffer, `RivaSwapBuffers`, flush the stream), finish, error |
| `riva_module.c` | the 26 `cm_*` functions plus the optional `cm_flipped`, over `riva_gl.c` and the round-16 DRM client (`riva_wire.c`, `riva_client.c`); `CgDllMain` for the PE link |
| `riva_procs.c` (generated by `build.py`) | the sorted table behind `cm_get_proc`: every `gl[A-Z]*` function the Mesa 3.2 core defines (465 entries). Against opengl32's dispatch: 372 of its 379 core names resolve; the seven `glCompressedTex*ARB`/`glGetCompressedTexImageARB` have no Mesa 3.2 counterpart and raise `GL_INVALID_OPERATION` as for any missing entry |

`target.py --profile pe` links `ciukigl-riva128.dll` with the Gallium modules' own `link_pe` (lld in MinGW mode, base
0x6A000000, `msvcrt.dll` only; no `kernel32` import at all): 27 exports (26 required `cm_*` + `cm_flipped`),
1.18 MB. The native ELF library keeps every `cm_*` inside the `gpuhist_riva128_` namespace (a program linking it beside
the classic Mesa must not meet two `cm_create`).

Behaviour of the boundary, each point tested in `tests/host/riva_module_test.c` (the cm_* level) and
`riva_wgl_test.c` (the production WGL front end):

- **Device.** `cm_device_open` requires the one mode of the session (16 bit colour, 16 bit depth, at most 1600x1200),
  opens the DRM client (`ciuki_riva_drm_open`: QUERY-checked layout, OPEN with the lease tuple, RAM shadow, first heap
  read) and then the Utah session. One per process (the glue is a singleton). `cm_device_probe` is a QUERY only; a
  capability context gets the same driver on a client library whose transport accepts no stream (the card reads as
  zeros, nothing is accepted, the engine is always idle), so it does no hardware work, as `sdk/mesa/device.c` does for its
  probe devices. A capability context and a rendering device exclude each other (one Utah session).
- **Contexts.** Visual, nv context and window buffer as the server's `GLFinalizeVisuals` creates them
  (`ximage_flag` true: the XImage back buffer that `RivaCreateImage` serves from the leased plane), RGB, no alpha
  buffer (`nvInitVisuals`: "No alpha buffer": a context asking for one is refused and gets the software provider),
  software stencil up to 8 bits (`nvInitVisuals`: "faked in SW"), sharing at creation only (Mesa 3.2 has no
  share-after-the-fact: `cm_share` answers 0, `cm_device_context(share)` shares). A software fallback (stencil test,
  stippling) draws through `GetPixel/PutPixel` into the back plane and through the emulated server's GC operations
  into the front plane, both on the checked `ciuki_riva_pixel`; the client library now completes CPU-written planes and
  texels at `idle` (round 17 change), so a frame that ends without another stream (front-buffer fallback plus
  `glFinish`) is complete on the card. Measured on the chip model: the stencil fallback covers the same 41002 pixels
  as the hardware path's 41010 and the analytic 41000.
- **Swap.** `RivaSwapBuffers`: `SetSurfaces2D(front, back)` and a screen-to-screen copy through the window clip, on
  the card. The kernel presents nothing for this family, so `cm_flipped` answers 1 and opengl32 asks for no PRESENT;
  `cm_device_present(FRONT)` is a no-op, BACK and windowed presents are `-EOPNOTSUPP`. A single-buffered context
  finishes instead of swapping (no blit of stale back-buffer content).
- **Lease.** `cm_device_follow` keeps the lease the device was opened on (1 for the same tuple, -1 otherwise);
  `cm_device_can_follow` is 0. The kernel ends the session at a revoke, and a texture replay is not part of the
  original driver, so the context is lost until recreated (the same limit as every family without a `rebound` hook).
  Tested: a stream refused with -EACCES surfaces as the error of `cm_finish`/`cm_swap` and in `cm_get_cost`.
- **Cost.** `submissions` and `upload_bytes` from the client library, `command_bytes` (8 per FIFO pair) and `draws`
  (triangle triggers: FogAndIndex with draw bits) from the glue, `software_spans` is the count of CPU pixel accesses.

### What had to change in opengl32 (three findings)

1. **The 5:5:5 admission.** `present.c gl_mesa_lease` refuses a 16-bit lease whose format is XRGB1555 for every family
   (`q3gl16`: the 16-bit DRM colour buffers of the classic families are RGB565, so scanning them out on a 5:5:5 mode
   shows wrong colours). The Riva 128 runs at depth 15 only (round 15, decision 3), so its 16-bit lease is always
   XRGB1555 and the refusal would have kept it on the software provider for good. `mesa.c gl_mesa_lease_555_family`
   asks the kernel with one QUERY (token 0, no side effect) which family the display has and `module.c
   gl_module_family_555` lifts the refusal for family 16 only; another family, a refused QUERY or a plain host
   model without the adapter keeps `"format"`. Tests: `other-family` (QUERY names a classic family: the refusal
   stands, nothing opened, software provider), `fullscreen`.
2. **Optional `cm_flipped`.** `mesa.c` called the classic `cm_flipped` on the selected module's context, which is
   a type confusion for every module whose context is not the classic one (the Gallium families read
   `c->driver->flipped` through a `cg_family` pointer). It is now an optional export (`gl_module_flipped`: the
   module's own, 0 when the module has none, not part of the all-or-nothing resolution). This corrects the
   Gallium path as well. Tests: `riva128`, `no-flipped` (`gallium_module_select_test.c`), and both orders in
   `riva_wgl_test.c` (with it no present is asked, without it the module's present is).
3. **`GL_MODULE_FAMILY_RIVA128` = 16** (`module.h`), `gl_module_dll(16)` = `ciukigl-riva128.dll`; the kernel's
   private DRM driver id 16 (`nv3_3d_drm.h`). No syscall, message or ABI-header number is used.

### Evidence

`tests/host/test_riva_module.py` (ASan + UBSan, i386): `riva_module_test.c` (scenarios `proc`, `probe`, `render`,
`stencil`, then all in one process: refusals before any kernel request, one session, the analytic triangle at 41010
covered pixels, the feature scene, a shared second context, destroy and close, a new session on a new generation,
a refused stream, shutdown with the context still open, the capability context), the generated table against the
dispatch names, `gallium_module_select_test.c` (family 16, the optional export) and `riva_wgl_test.c` (production
`sdk/win32/opengl32` with the real module: the 5:5:5 admission, the classic adapter's open-and-close of family 16, the
module's open, a hardware frame on the leased front plane, `cm_flipped` both ways, a shared context, a single-buffered
context, the capability context). The closure is built with `-fno-sanitize=pointer-overflow`: `RivaCreateImage` leaves
`GLXImage.data` NULL and `get_buffer_size` (`xsmesa2.c:204`) offsets it without ever dereferencing it. The kernel side
of the records is the model's own reading of `nv3_3d_drm.c` (the production driver keeps its 64-bit adapter test).

### ViRGE and Trident runtime integration: what exists and what the owner still lacks

Audited, no code change (the missing providers cannot be written from the sources in the tree):

- Present and tested: the original DDX and the original DRM DMA module on the shared DRI1 core in S3.CKM / TRIDENT.CKM,
  the retained owner transaction (`dri_owner.c`: pool, DMA platform record, family DMA device, shared server, copied
  transport, close order), the physical entries `s3virge_dri_open_native(config, layout)` / `trident_dri_open_native(config)`
  with the named close, the boot-statics fix, the colour-only D5 verifier (`s3v_verify.c`, `trident_verify.c`), the
  Mesa 6.5.3 clients for the native and PE targets, and the copied client transport.
- Absent: no production caller of either `*_dri_open_native` exists (`git grep` over `src/`); the drivers keep
  `render3d` NULL. A caller has to supply, for the owner's `gpuhist_dri_owner_config`, the providers the header says
  have no default: `hardware.verify` and `hardware.revoke`, `pin_resources`/`unpin_resources` over the owner's real
  VRAM partition (for ViRGE `struct gpuhist_s3v_layout{back, depth, texture, texture_bytes}`, no planner computes it:
  the original DDX's layout rules, `s3v_driver.c` and `trident_dri.c`, are only checked, never run), a measured pool
  budget, the DRM frontend (a `render3d_backend` with `struct drm_driver` open/close/control/transfer as
  `nv3_3d_drm.c` is for NV03), and the process side (SAREA, DMA buffers and framebuffer as client aliases whose
  revocation `revoke` proves).
- The verifier grammar is the blocker that cannot be settled here: the ViRGE state registers `0xb4d4..0xb500`
  (`z_base, dest_base, clip, strides, tex_base, tex_bdr_clr, fog_clr, color0/1, cmd_set`) are checked for a colour-only
  command (`0x83000007`, Z off, no texture); depth and texture need the command-word fields of `s3v_regs.h`
  (texture format bits 5-7, mip level 8-11, filter 12-14, blend 15-16, fog 17, alpha 18-19, Z compare 20-22, Z update 23,
  Z mode 24-25, wrap 26, command 27-30) bound to pinned Z and texture extents, and the question what the chip reads
  for a texture coordinate outside the texture with wrap off (needs DB019-B, whose PDF could not be read in earlier
  rounds). Writing that grammar from the register header alone would invent hardware behaviour.
- No planner exists, and the original arithmetic cannot be ported as it stands. `s3v_driver.c:1630-1688` places the
  cursor at `videoRambytes - 1024`, then textures, depth and back below it as
  `(previous - size + S3V_BUFFER_ALIGN) & ~S3V_BUFFER_ALIGN` with `S3V_BUFFER_ALIGN` 0xfff (`s3v.h:111`), which
  rounds **up**. On the 4 MiB default (`texSize` 640 KiB, `bufferSize` 800*600*2 = 960000) the texture heap becomes
  0x360000-0x400000 (its last 1024 bytes are the cursor) and depth/back overlap the buffer above them by 0x600 bytes
  (back 0x18c000, depth 0x276000, texture 0x360000); the source itself says `FIXME: alignment`. The owner's
  `layout_valid` (round 13) refuses such a layout, so a CiukiOS planner has to round down and keep the heap below the
  cursor page, and the defaults exist only for 2 MiB (248 KiB textures, 512*400*2 buffers) and 4 MiB boards at 16 bit:
  a mode policy decision for the lead, not a transcription.
- Trident: the same shape (`trident_verify.c` colour surfaces, XP unspecified: fx-tridentxp).

## Round 18: image staging, the ViRGE/Trident owner, Riva 128 lease rebinding (2026-11-28)

Lead decisions of round 18 applied: (1) stage every GL module the display driver model selects; (2)-(3) the 5:5:5
admission by QUERY and `cm_flipped` as an optional export stand; (4) the ViRGE/Trident layout planner rounds down, and the
Z/texture verifier grammar is read from DB019-B; (5) the `riva_*` exemption stands; (6) `GlxExtensionInit`'s
`signal(SIGSEGV)` handler and the `/etc/glx.conf` message are patched out. Status: partial; see "Not done" below.

### Image staging of the GL modules (decision 1)

`scripts/win32/glmodules.py` (built by `make apps`, staged by `build_image.py win32_payloads`, the same path as the 3dfx
modules of `scripts/win32/voodoo.py`) builds and stages five DLLs into `C:\WINDOWS\SYSTEM`: `CIUKIGL-SOFTPIPE.DLL`
(softpipe, the selectable software provider, family 0x8001), `-SVGA` (13), `-I915` (14), `-NV30` (12) from
`sdk/gallium` (`build_profile(..., 'pe', family)`: Mesa 21.3.9 Gallium core + libdrm 2.4.110) and `-RIVA128` (16) from
`sdk/utah-historical/target.py`. None of the Gallium modules was staged before this round: every Gallium family fell
back to the software provider. Measured on the build host: 8.6-9.0 MB per Gallium module, 1.18 MB for the Riva 128 one
(about 36 MB of image payload), each importing only `msvcrt.dll` and `kernel32.dll` (the Utah module `msvcrt.dll` only),
every name in Wine 10.0's export list or the reviewed kernel32 list. **Still falling back to software: family 11 (ATI
R300)**: `sdk/gallium/profiles.py` `MODULE_FAMILIES` has no r300 module (the fx-r300 lane owns it); `FALLBACK` in the recipe
records it and `tests/host/test_glmodules_image.py` fails when opengl32's family table gains a family with neither a staged
module nor a recorded fallback (the host check asked for: every family `gl_module_dll` names, every `CG_FAMILY_*` and the
kernel's Riva 128 driver id). The System File Checker baseline covers `/windows/system/`; `release-sources.json` flips
`mesa-21.3.9`, `utah-glx-historical` and `xorg-client-headers` to shipped binaries with their notices installed under
`/system/licenses`, `cd-components.json` lists the five paths and puts the three trees in the source archive (python-mako
stays a build-time generator), `docs/credits.md` / the About list gain the Mesa 21.3.9 row and the Utah rows become `image`.
No QEMU, no image build was run: the staging is proved by the recipe's own build, the manifest/stage tests and the
inventories, not by a booted guest.

### Utah patches (decision 6)

Two more counted build-copy edits (now seven, listed in `third_party/utah-glx-historical/PATCHES.md`): `glxInitLogs` no
longer calls `signal(SIGSEGV, ...)` and `glx_readconf` no longer prints the missing `/etc/glx.conf`. `signal` left the allowed
externals, so every host, native and PE build refuses a later reference.

### Research: S3 ViRGE databook DB019-B (decision 4)

`DB019-B ViRGE Integrated 3D Accelerator`, S3 Incorporated, August 1996 (384 pages), from the bitsavers mirror
`https://archive.decromancer.ca/bitsavers.org/components/s3/DB019-B_ViRGE_Integrated_3D_Accelerator_Aug1996.pdf`
(bitsavers.org itself refused the host with 403), SHA-256
`d9caf3430ced5db7b7985b5ef3bc4a283c457c75f78026887e06e47d151cd602`, read as text (`pdftotext -layout`; not vendored: it is
not redistributable source). What the grammar takes from it: 15.4.6 Z-buffering (16 bits per pixel at Z_BASE, compare in
CMD_SET bits 22-20, update bit 23, MUX buffering needs z in the colour words); 15.4.8.1-3 texturing (texture at TEX_BASE,
quadword aligned; level 0 is 2^s square with s in bits 11-8, s <= 9; filters M1TPP..M8TPP mipmapped, 1TPP/4TPP one level;
"if texture wrapping is disabled and the texture map is smaller than the area to be textured, the texel color is taken from
the Texture Border Color register": the answer to the open question of round 17, no read outside the texture); 19.4 register
descriptions (Z_BASE, DEST_BASE, clip registers, DEST_SRC_STR with the SOURCE STRIDE in bits 11-0 and the destination stride
in 27-16, Z_STRIDE, TEX_BASE, TEX_BDR_CLR, FOG_CLR, COLOR0/1, CMD_SET fields, "fogging is not available for Gouraud shaded
triangles or if source alpha is used"). The databook does **not** give the mipmap chain layout; the verifier bounds it
conservatively (see the ledger item). Mesa 6.5.3's `s3v_texstate.c` stacks the levels at one pitch (power of two >= 32
bytes) and always programs TEX_BASE, the border colour, Z_BASE (`depthOffset`, also with Z off) and a 12-register state block
before every primitive switch (`s3v_render.c`/`s3v_tris.c`), plus `3DTRI_BASEV` 31-register textured and `3DTRI_GBX`
17-register plain triangle packets (`s3v_tritmp.h`).

### Layout planners (decision 4)

`historical/s3v_layout.c`: front [0, visible), back, depth, texture heap below the last page that holds no cursor byte; each
buffer is the plane rounded UP to a page and each offset is the previous one minus a size, all exact page multiples (the
original rounds every offset up: on 4 MiB at 800x600x16 it gives back 0x18c000, depth 0x276000, texture 0x360000: depth/back
overlap by 0x600 bytes and the heap covers the cursor; `PATCHES.md` of `historical-dri1-ddx/s3v`). Defaults 248 KiB (2 MiB)
and 640 KiB (4 MiB) shrink to what fits (minimum 64 KiB), an explicit size that does not fit is refused, 3D only at 16 bpp, at
most 1024 wide, 2 or 4 MiB. The host sweep (22 025 planned, 27 815 refused modes) checks a page-ownership oracle and counts
4 107 default-heap modes in which the original arithmetic overlaps. `historical/trident_layout.c` evaluates the original
Trident formulas on 64-bit values and refuses a mode whose back buffer would overlap the front buffer or take the last
page (5 751 planned, 12 729 refused).

### Verifier grammar (ViRGE)

`s3v_verify.c` keeps the colour-only grammar for a binding without grants (all earlier tests unchanged) and, when the owner
pinned a depth buffer and/or texture heap (`gpuhist_s3v_binding.depth_*`, `texture_*`), admits Gouraud, unlit/lit textured and
perspective textured triangles (commands 0, 1, 2, 5, 6) with normal Z (mode 0) or none (mode 3), the 12-register state
block repeated anywhere in the stream and `3DTRI_BASEV` textured packets: Z_BASE equals the pinned depth offset (zero without a
grant), DEST_BASE the pinned colour surface, the clip the whole surface, Z_STRIDE and the destination stride the pitch,
TEX_BASE zero or a quadword inside the heap and, whenever a textured command is live, the whole chain
(`2^(s+1)` rows of the SOURCE STRIDE for mip filters, `2^s` for flat ones, plus the format's row bytes) inside the heap;
texel formats ARGB8888/4444/1555, filters except V2TPP/reserved, `s <= 9`; border/fog/colour registers carry 24-bit colours
only; the grants must be disjoint and inside VRAM below the cursor page. Refused: MUX buffering, lines, video textures,
NOP, 2D commands, fog with Gouraud or source alpha. `tests/host/gpuhist_s3v_3d_test.c`: positive streams, dozens of targeted
refusals, and a 200 000-mutation sweep (112 508 accepted, 87 492 refused) whose oracle re-checks every accepted stream's
effects independently; of 22 hand mutants of the verifier seven first survived, six were then killed by added cases (grants that alias the colour surface or each other with a matching stream, a missing TEX_BASE, a depth grant that runs into the cursor page, bad geometry inside a textured packet, a textured packet without a texture grant) and the seventh (`s > 9`) is equivalent: s = 10..15 already fails the heap bound.

### The owner, its providers and the production caller

`historical/s3v_3d_owner.c` / `trident_3d_owner.c`: one record per session under the display reservation, no allocation.
ViRGE: `pin_resources` selects the colour surface from the stream's DEST_BASE among the two surfaces it owns (front or back),
builds the binding from the partition and the authenticated owner and generation (the SAREA and the rest of the copy select
nothing), keeps the pin on every failure (core contract), `verify` runs the grammar on exactly that binding, `unpin` returns
the slot; all pins are one transaction at a time. Trident: `gpuhist_trident_3d_binding` builds the kernel-owned binding for
`gpuhist_trident_dma_submit`; the platform pin/unpin are a token ledger and `verify` refuses (the pair stream is verified by
the submission itself). `dri_alias.c`: the alias ledger behind `revoke` (the copied transport creates none; a frontend that
maps pages registers them and supplies the teardown; revoke succeeds only on an empty ledger, also after generation loss).
Pool budget: `gpuhist_dma_pool_charge` (the allocator's own arithmetic, now an inline in `dma_pool.h`) summed over the
core's SAREA map, buffers + 1 DMA runs, one staging copy per buffer, the family record and the one in-flight copy:
ViRGE 16 x 64 KiB buffers = 3 287 829 bytes measured (x86-64 host, module record 152 bytes; 3 287 109 on i686; the budget
adds a 256-byte bound for the record, 3 287 933 / 3 287 213), checked against the real core and the original module's
allocation ledger in `gpuhist_dma_test.c`; Trident 4 x 4 KiB = 49 723 bytes (49 523 on i686), asserted equal to the real pool's
charge in `gpuhist_dri_owner_test.c`. `s3virge/dri_session.c` and `trident/dri_session.c` are the production callers of
`*_dri_open_native` (`s3virge_3d_session_open/close`, `trident_3d_session_open/close`: describe, plan, build the configuration,
open; a failed open leaves nothing or a retained owner that keeps its session record until the close is proved), exercised in
`gpuhist_physical_owner_test.c` for both families (captured configuration, refusals, retry, retained close). The Trident
session opens the i1 engine (8500) only.

### Riva 128: lease rebinding

`cm_device_follow` now follows the classic device's contract (1 same lease, 0 lost, 2 moved, -1 refused) and
`cm_device_can_follow` answers yes. After a revoke the kernel ends the session; the module marks itself lost at the first
refused request (-EACCES), discards later requests (the program keeps running) and, when the next lease of the same layout
arrives, opens its session (`ciuki_riva_drm_rebind`), replays the whole texture heap from the client library's RAM shadow and
the CPU-written plane rows (`ciuki_riva_client_rebind`), and makes the driver reload its cached 3D state
(`ciuki_utah_session_rebind`: `rivaContext.bufRender`, `rivaReload3D`, `rivaSyncPix`, every context's `NewState`). The planes
are the new session's (the program redraws). Host test (`riva_module_test.c`, scenario `rebind`, `kernel_revoke` wipes the
session's video memory with 0xa5): a textured scene drawn, the session revoked twice (once noticed by a refused request, once
followed before any request), the scene redrawn without specifying the texture again gives the identical picture and the
module reports 4 636 672 bytes replayed; three hand mutants (no texture replay, no `bufRender` reset, no `NewState` loop)
are killed, the fourth (`rivaReload3D = rivaSyncPix = 1`) survives because `RivaUpdateState03` sets the same flag. The kernel
side is unchanged: the production adapter test (`riva128_adapter_test.c`) covers CLOSE then OPEN with a new lease, no test links
the real kernel adapter with the module's follow.

### Not done (state of this round)

- ViRGE/Trident frontend: the `render3d_backend` + `drm_driver` of the two families, the client library that runs the Mesa
  6.5.3 clients over a CiukiOS DRM transport (the SDK's `s3v_transport.c` is RAM staging, not a wire), the cm_* module and
  its opengl32 family number, and the creation of contexts/drawables without an X11 client (the kernel server's drawables
  carry no clip list: the owner's policy is full screen). Nothing calls `s3virge_3d_session_open` yet. 3D lines/points for
  ViRGE are refused (the Mesa client emits them as 3D lines: it needs a line grammar from DB019-B 15.4.5.1/19.4, not read).
- Riva 128 windowed contexts: the kernel has no windowed present for this family (a session that owns the display has no
  desktop clip or window copy); `cm_device_present_window` stays unsupported.
- Exact-chip evidence for everything in the ledger rows of `display.s3.virge` and `display.nvidia.riva128`.

## Round 19: window clip authority, ViRGE lines and points, the shared alias ledger, the Riva 128 windowed session (2026-11-28)

Lead decisions of round 19 applied: (1) windowed hardware 3D takes its clip list from the desktop through the display owner and the
verifier enforces it (ViRGE, Trident, Riva 128); (2) the ViRGE line/point grammar is read from DB019-B and admitted; (3) private DRM ids
Riva 128 16, Trident 17, SiS 315 18, i740 19, ViRGE 20 (no code in this round uses 17-20: the ViRGE frontend is not written); (4) the
conservative mipmap chain bound stands; (6) `dri_alias.c` moves into the shared kernel core. Status: partial; see "Not done" below.
No ABI change (`abi.h`, public SDK headers untouched): no syscall, message or constant number was allocated.

### The clip authority (decision 1)

Source model: a DRI1 client got the window's cliprects from the X server through the SAREA's drawable records
(`XF86DRIGetDrawableInfo`, `DRIInfoRec`); here the window manager is the desktop, which already publishes each window's visible boxes
to the kernel (`W32_DISPLAY_DRAWABLE`, `core/display_drawable.c`, `struct render3d_window`: screen pixels, clipped to the screen, at
most 32). What was missing was the family-side authority:

- `historical/dri_clip.h` (header only, no link dependency between modules): `struct gpuhist_clip_set` (up to 32 boxes, `active`),
  `gpuhist_clip_load` (every box non-empty and inside the screen, otherwise -22 and the old boxes stay) and `gpuhist_clip_contains`
  (a rectangle inside ONE box, because DRI1 clients repeat a command per box).
- `render3d_backend.drm_window_clip` (new optional member at the end of the backend; `struct drm_driver` is untouched because the
  families initialise it positionally) with `drm_window_clip_wanted` / `drm_window_clip` in `drm/drm.c` (the client checks of
  `drm_present_window`) and `render3d_service.window_open` (true during the OPEN of a window drawable's client, not the lease's or the
  desktop's). `display_drawable_drm_control` hands the boxes of that moment to the family and runs the CONTROL under the drawable
  lock, so the desktop cannot move or cover the window between the verification and the hardware write (DRI1 held the hardware lock
  for the same reason). Other request kinds run unlocked and carry no boxes (they write the client's own heap).
- ViRGE: `gpuhist_s3v_binding.clip`. On the screen plane (colour surface offset 0) a state block's DEST_BASE is the byte address of the
  window's corner pixel, the clip registers are relative to it (DB019-B 19.4) and the screen rectangle they select has to be inside one
  box; geometry is then bounded by the surface minus the corner. On the client's own back buffer the clip is any rectangle of the plane
  (Mesa programs the window's size) and the boxes are not read: the kernel's copy into the boxes is the swap. The owner
  (`gpuhist_s3v_3d_set_window` / `set_fullscreen`) keeps the boxes, refuses to change them under a pin and selects the screen plane for
  any DEST_BASE inside the visible rows of a windowed client.
- Trident: `gpuhist_trident_binding.clip`; the i1 clip registers 0x2154/0x2158 (inclusive corners) of a screen-plane operation must be
  inside one box; the XP grammar has no clip registers and refuses a windowed screen-plane client (fx-tridentxp). Owner entries as ViRGE.
- Riva 128: `nv3_3d_binding.clip`; a triangle's bounding box clipped by the hardware clip, rounded outwards to whole pixels, and a
  blit's destination rectangle clipped by it must be inside one box when the target is the front surface; the clip is re-judged at every
  draw, so a clip programmed before the window moved cannot outlive its boxes.

### ViRGE lines and points (decision 2)

DB019-B (SHA-256 `d9caf343...d602`, bitsavers mirror as in round 18) 15.4.3 (autoexecute fires on the highest register of the
command type), 15.4.5.1 (3D line), Table 19-1 and 19.4 (3dGdY_dBdY 0xb144, 3dAdY_dRdY 0xb148, 3GS_BS 0xb14c, 3AS_RS 0xb150, 3dZ 0xb158,
3ZSTART 0xb15c, 3XEND0_END1 0xb16c, 3dX 0xb170, 3XSTART 0xb174, 3YSTART 0xb178, 3YCNT 0xb17c; CMD_SET 3D COMMAND 1000). What Mesa 6.5.3
really emits (`s3v_render.c` `s3vStartPrimitive`, `s3v_tritmp.h` `SET_LINE_*`, `SEND_LINE_*`): the 12-register state block at 0xb0d4
(the 3D-line alias of the triangle block) and the 15-register packet from 0xb144. `s3v_verify.c` admits both under a live 3D LINE
command and refuses a line packet under a triangle command and the reverse (DB019-B: a command type is selected by its register
block; a mismatched pair is not described). Rules: colour/Z deltas are data; the colour and Z starts have S = 0; 0xb154, 0xb160,
0xb164 and 0xb168 are zero; Y START is exact and is the largest y, Y COUNT scanlines (bit 31 the direction) stay at or above row 0;
each scanline's X = XSTART + XDELTA * row in S11.20 and the end pixels in 3XEND0_END1 stay within two pixels of the surface (the
half-pixel extension of an X-major line, `SET_LINE_DIR`) because the clip registers are what the chip applies to every pixel. The
databook has no point primitive and Mesa's `s3v_point` is empty: a point is a line of one scanline. Mesa's own swap
(`s3vSwapBuffers`, a 15-register BitBLT through the DMA stream that ignores the cliprects, `FIXME` upstream) is a 2D command the
verifier still refuses: a ViRGE client module must present through the kernel (decision 1's per-box copy), which is part of the
frontend that does not exist yet.

### `dri_alias.c` in the shared core (decision 6)

`historical/module_build.py` `shared_sources` now carries it; S3.CKM and TRIDENT.CKM no longer list it and import
`gpuhist_dri_alias_*` through the one versioned library (K2 export table). `tests/host/test_gpuhist.py` (K2 packaging with the
no-duplicate `nm` check) and `test_kmod_build.py` pass.

### Riva 128 windowed session (kernel side)

`RIVA128_DRM_OPEN_WINDOWED` (`resource` of a window drawable's OPEN) selects it; without the request the OPEN stays refused
(EOPNOTSUPP), so the module of rounds 16-18 keeps the software provider for windows. A windowed session: the desktop's boxes reach
the verifier through the backend hook before every CONTROL; `present_window` is composed by the kernel (ROP copy, 2D objects
screen/back, then per box the clip and the blit at the box's own screen position; the back plane is screen-sized with the window at
its screen position, as Utah lays it out; FRONT, the desktop's repaint, names the same plane); every windowed request ends with
`nv3_3d_owner_handback2d` (the 2D objects and the upstream re-arm, the verifier's picture of the hardware reset, so a later stream
sets its objects and clip again); the CPU view refuses the FRONT region (those pixels are the desktop's and other windows'); and the
desktop's own 2D operations no longer end the session (`gl3d_yield_2d`), the owner's stop still does. `nv3_3d_owner_submit_kernel`
is the verified path for streams the kernel composes. The same real-adapter test links the module's lease follow
(`ciuki_riva_drm_rebind`, the client library's rebind) with the production adapter, owner, verifier and transport: the lease ends
(`drm_reap`), the next request marks the session lost, the next lease opens generation 2 and the shadow replays the whole heap.

### Evidence (host)

`gpuhist_s3v_line_test.c` (line grammar, point, command pairing, windowed state checks, 200 000-mutation sweeps with an independent
effects oracle for the line streams and for the window clip), `gpuhist_s3v_3d_owner_test.c` (windowed pins), `gpuhist_trident_verify_test.c`
(windowed i1 clips with the real client packet encoder), `gpuhist_trident_3d_owner_test.c`, `nv3_3d_verify_test.c` (window sweep: 2 944
single-bit mutants, no write outside the boxes), `nv3_3d_owner_test.c` (kernel present, hand-back, refusals),
`riva128_adapter_test.c` (windowed OPEN/CONTROL/PRESENT_WINDOW/transfers/2D coexistence/stop and the rebind against the real adapter),
`drm_framework_test.c` and `display_drawable_test.c` (the hand-over and the lock). Hand mutants of the verifiers: 11 ViRGE (10 killed, one
equivalent: the box-against-surface bound of a clip set that `gpuhist_clip_load` already confined to the screen) and 5 Riva (draw
check off and blit check off killed at once; rounding the box outwards and clipping the blit's rows survived until two cases were
added, then killed; one no-op rewrite equivalent).

### Not done (state of this round)

- The ViRGE frontend (decision 3): the `render3d_backend` + `drm_driver` with id 20, the client library, the `ciukigl-s3v` cm_*
  module, the opengl32 family number and the image staging. What exists for it: the owner (`s3virge_3d_session_open`), the verified
  copied submission `gpuhist_s3v_dma_submit` (client record with context, buffer index, bytes, dirty, vertex_prim and the SAREA fields,
  copied through the transport scope) and `gpuhist_dri_transport_upload` (the copy into a granted staging buffer). Still missing:
  the OPEN choreography on the transport (file, authentication, context, DMA begin, two buffers), the kernel's CPU view of the VRAM
  heap for texture and plane transfers (Mesa 6.5.3 writes textures through the framebuffer map), an X-less DRI loader for the 6.5.3
  client (screen, drawable with the boxes, SAREA, lock) in the module, and a swap through the kernel's copy.
- Riva 128: the module's windowed contexts (`cm_device_window_present`, `cm_device_present_window` over `PRESENT_WINDOW`, double
  buffered only because the FRONT region is not transferable, the OPEN request) and the engine-sharing exact-chip items of the ledger.
- Trident: the frontend (fx-tridentxp); the owner's `set_window` and the verifier clip are ready for it.
- Everything exact-chip: the line registers and the alias block, the box rule and the per-request 2D hand-back were never run on silicon.

## Round 20: the ViRGE frontend, client library and module; opengl32 family 20; Riva 128 windowed contexts (2026-11-28)

Round 20 decisions (the lead, 2026-11-28 12:45): windowed CONTROL under the drawable lock, the clip hook on `render3d_backend`, a
primitive straddling several boxes drawn once per box, the ViRGE line margin from DB019-B, windowed Riva sessions sharing the
engine with the desktop 2D accelerator (silicon item), the ViRGE swap through the kernel, and the proposed ViRGE frontend protocol.

### The protocol (private DRM driver 20; `s3v_3d_drm.h` kernel, `sdk/mesa-historical/s3v_wire.h` client, compared by `test_gpuhist_s3v_module.py`)

- OPEN is the DRI1 choreography of the X server in one transaction: file open and magic (trusted server scope), `dri1_server_auth`,
  context create, DMA begin and two staging-buffer grants in the client scope (indices in `aperture_pitch`); QUERY plans only.
  A window drawable's client says so with `resource = S3V_DRM_OPEN_WINDOWED` (a kernel-private value; the module sends a plain OPEN first
  and the windowed one when the kernel refuses it, because the request does not say whether its token is a lease's or a drawable's).
- UPLOAD to `S3V_DRM_REGION_STAGING + i` puts the words of one DMA stream into the granted staging buffer through the transport's copied
  scope (`gpuhist_dri_transport_upload`); UPLOAD/READ of the texture, front, back and depth regions move bounded copies through the
  kernel's own write-combined (or uniformly uncached) alias of the BAR (`s3virge_3d_view_begin`: its own claim, refused otherwise, ledger
  item 7). The client has no mapping of video memory at all.
- CONTROL `SUBMIT` carries the buffer index, byte count and the untrusted SAREA fields; the kernel builds the submission record itself
  (its own context, never the client's) and `gpuhist_s3v_dma_submit` dispatches only the verified staged copy; `IDLE` drains; `SWAP` is the
  kernel's own BitBLT of the back plane onto the screen (decision 6 of round 19: Mesa's `s3vSwapBuffers` is a 2D BitBLT without cliprects, an
  upstream FIXME, and the 3D grammar refuses 2D commands). A window's swap is `PRESENT_WINDOW`: one verified BitBLT per visible box, the
  source rows being the back plane's at the window origin, then the 2D accelerator is handed back.
- Windowed requests run under the drawable lock with the desktop's boxes already in the verifier (`render3d_backend.drm_window_clip`,
  round 19/20), and every windowed request ends with `s3virge_3d_handback2d` (idle, the upstream 2D state restore). The desktop's own
  2D operations no longer end a windowed session (`yield_3d`), they still end a full-screen one.

### The client (`sdk/mesa-historical`)

`s3v_session.c` (the DRM client library: shadow of the leased planes and texture heap, page-hash diff of the heap, dirty row ranges of the
planes the original span routines touch, refresh of planes the engine wrote, rebinding after a revoke by replaying the whole heap),
`s3v_gl.c` (the X-less DRI loader: `__DRIinterfaceMethods`, the screen record the DDX would fill, the SAREA, one drawable rectangle),
`s3v_module.c` (the cm_* boundary of opengl32; one device and one context per process, RGB 5:5:5, 16 bit depth or none, no alpha, no
stencil), over the unchanged original Mesa 6.5.3 s3v driver and its matching core. The upstream deviations are items 36-39 of
`third_party/mesa-6.5.3-historical/PATCHES.md`: the driver's own software clear branch (the hardware clear is a 2D fill the verifier refuses),
one plane pitch for the engine, the CPU spans and the kernel's planes, the CPU-pixel hooks, and the PE build. Defect found and fixed on the
way: the hand-made GL modes did not set `haveDepthBuffer` (the rule of `driFillInModes`), so `glClear` skipped the depth buffer.

### opengl32, packaging, image (decision 3)

`GL_MODULE_FAMILY_S3V` = 20, `gl_module_dll(20)` = `ciukigl-s3v.dll`, `gl_module_family_555(20)` (the ViRGE's session is the XRGB1555 screen,
as the Riva 128's). `scripts/win32/glmodules.py` builds it with `sdk/mesa-historical/target.py build_module` (six DLLs now), stages it as
`/WINDOWS/SYSTEM/CIUKIGL-S3V.DLL` beside the others; notices (Mesa 6.5.3 historical, Expat 2.9.0), release inventories, credits, the Setup CD
component and the host checks follow (`test_glmodules_image.py`: every family opengl32 selects has its staged module, the exports are
opengl32's list plus `cm_flipped`, the imports are msvcrt only).

### Riva 128 windowed contexts

See `docs/validation/gpuhist-riva-windowed.md`: the module serves window drawables (windowed OPEN, one box equal to the drawable, double-buffered
contexts only, the kernel composes the picture per box with the window origin, state replay at the head of every stream after the 2D hand-back).

### Not done, recorded

- Windowed hardware 3D is reached by opengl32 only on a 32-bit desktop (`gl_mesa_lease`'s window branch); the ViRGE and the Riva 128 desktops
  are 15/16 bit, so on them a window context stays on the software provider until the lead changes that condition (decision needed).
- A process whose first context is a window never reaches a historical module (the classic adapter's plain OPEN of a family it has no driver for
  is refused by the kernel for want of the window request, so no reply names the family).
- The real `s3v_3d_drm.c` runs on the host in `tests/host/s3v_adapter_test.c` over the real transport (`drm.c`, `render3d.c`) and the real ViRGE
  3D owner, but the retained DRI1 owner (file, auth, context, DMA grants, dispatch) and the driver's platform entries (presenter section,
  VRAM view, 2D hand-back) are recorded models there; the end-to-end module test (`s3v_module_test.c`) uses a separate hand-written model of
  the frontend. No test runs the frontend over the real retained owner with a chip model (a physical-owner fixture scenario would).
- Exact-chip items: ledger `display.s3.virge` items 1-7.

## Round 21: windowed 3D on a 15/16-bit desktop, window-first, the WGL-level ViRGE test, the hardware clear (2026-11-28)

Lead decisions of 2026-11-28 16:40 (follow Windows 98): (1) windowed hardware 3D on a 15/16-bit desktop for every family whose hardware renders at
the desktop depth; (2) a process whose first context is a window reaches the historical module; (3) the missing tests; (4) hardware clear through the
DB019-B 2D rectangle-fill grammar admitted by the verifier for the client's own surfaces; (5) Expat entropy from the system random source; (6) ledger
tier text accepted; (7) Trident stays with fx-tridentxp.

### Decision 1: the window branch on a 15/16-bit desktop (`sdk/win32/opengl32` `present.c`, `mesa.c`)

`gl_mesa_lease`'s window branch (a window's GPU region authorises the DRM client, fx-glwindow) took only 32-bit contexts. It now also takes a
16-bit context when the display's family renders at the desktop's own depth and format: `gl_mesa_window_16bit_family` asks the kernel one metadata QUERY
at the desktop's size (USER's `w32_user_display_mode`, `gl_screen_mode`) and accepts the family when `gl_module_family_555` says so (Riva 128, ViRGE:
their kernel sessions admit no 16-bit mode but the desktop's 5:5:5 framebuffer, `nv3_mode_supported`, `s3virge_3d_query`). The answer of a definitive
QUERY is kept per desktop size (a hardware context asks again at every present); a transient refusal is not. The window request names the context's format
(16), where it named 32. The Windows 98 model: its ViRGE and Riva 128 display drivers drew OpenGL windows at the desktop's colour depth through the ICD
(Microsoft, "Loading an OpenGL Installable Client Driver", <https://learn.microsoft.com/en-us/windows-hardware/drivers/display/loading-an-opengl-installable-client-driver>;
`gl-window-regions.md` for the window region and the Windows 98 Resource Kit text it cites). A family that does not say so (a classic family whose 16-bit
buffers are RGB565: the QUERY names family 1) keeps the software provider and is never asked for a region (`window-other-family`); USER reporting no desktop
mode is the same (`window-no-mode`). The render3d provider's window path (`gpu_window_swap`) is unchanged: it refuses RGB565 contexts.

Kernel side (no ABI change, no new number): `nv3_3d_drm.c` and `s3v_3d_drm.c` accept a QUERY that names the windowed session (`resource` = the family's
windowed request, 1) for a window's size (at most the screen's); a plain QUERY keeps the whole-screen rule of a lease. The Riva 128 module's
`cm_device_open` takes a 16-bit request as the lease's or the window's (the request does not say which) and, as the ViRGE module already did, repeats a refused
plain OPEN as the windowed one. A window context the module refuses (single buffered: the front plane of a windowed session is the screen) now gives its
region back to USER (`gl_mesa_window_refused`; it did not before).

### Decision 2: window-first

A process whose first context is a window drawable: the classic adapter's plain OPEN of the window is refused by the kernel for want of the family's windowed
request (ViRGE, Riva 128), so no reply named the family and `reselect()` found no module. `open_device` now asks the same metadata QUERY a lease-first
process answers its selection with (at the desktop's size and depth) when the classic open failed without a reply and the context is a window; the reply names the
family, the module is selected and the OPEN is repeated through it, which asks for the windowed session itself. No ABI change. (The alternative, a generic
"windowed" value in `ciuki_w32_render3d_args`, would have changed the public record for a case the QUERY already answers.)

### Decision 3: tests

`tests/host/s3v_wgl_test.c` (new): opengl32's own sources (mesa.c, module.c, present.c, the generated dispatch, gdi32) on the real ViRGE module over the
original Mesa 6.5.3 client, with the kernel model of `tests/host/s3v_kernel_model.h` (factored out of `s3v_module_test.c`: the real owner, planner, D5
verifier and swap composer; the chip a VRAM array plus the 2D fill of decision 4). Scenarios: fullscreen, no-flipped, other-family, capability, window
(capability context first), window-first, window-other-family, window-no-mode; the window ones check the desktop's boxes pixel by pixel, a moved window, a
single-buffered context kept off the hardware with its region given back. It found a defect the module test had not: opengl32 makes the context current before
every GL call, Mesa 6.5.3's `_mesa_make_current` always runs `_mesa_resizebuffers` and raises `GL_INVALID_OPERATION` inside `glBegin`/`glEnd`, so every
Begin/End block through opengl32 failed; `gpuhist_s3v_gl_make_current` now keeps the bound context bound (PATCHES.md item 41; a regression check in
`s3v_module_test.c`). `riva_wgl_test.c` gains `window` (16-bit), `window-first`, `window32` (the module-level format-32 request of round 20),
`window-other-family`, `window-no-mode`.
The Riva 128 frontend over the real retained owner with the chip model already exists: `tests/host/riva128_adapter_test.c` includes the production `driver.c` and
`nv3_3d_drm.c` over `riva_ddx_model.h`'s chip and runs the real transport (`gl3d_drm`, `gl3d_window_drm`, `gl3d_utah_window`: OPEN, copied streams through the real
verifier and executor, boxes, PRESENT_WINDOW, hand-back, revoke); this round adds the windowed QUERY there. The ViRGE one is not written (see the end).

### Decision 4: the hardware clear

DB019-B 15.4.4.2 (Rectangle Fill: pattern foreground colour at MMA4F4, width-1 and height at MMA504, destination at MMA50C, command set at MMA500 with the ROP,
bit 8 mono pattern and the clip enable; "the pattern value is forced to a 1") and 19.4 (CMD_SET fields). `s3v_verify.c s3v_fill`: the 16-word packet
0xa4d4..0xa50c Mesa's `s3vDDClear` emits, admitted only for the colour plane the binding draws to (never a windowed client's screen plane, which is the desktop's)
or its depth plane; SRC_BASE and the source XY zero, the hardware clip bit set and the clip rectangle inside the plane, both strides the pitch, reserved bits clear,
CMD_SET exactly `AE|HC|16bpp|DE|MP|ROP 0xF0|XP|YP|2D COMMAND 0010`; the pin (`s3v_3d_owner.c`) names the surface of a fill-only stream by its first colour fill's
DEST_BASE. The driver's hardware branch is selected again with the corrections of PATCHES.md item 40 (colour only when named, scissor and colour mask and the front
buffer stay on the CPU, the float clear colour converted, the depth fill's bounds). Host evidence: `gpuhist_s3v_fill_test.c` (positive and targeted cases, a
400000-mutation sweep with an independent effects model: every accepted packet writes inside the plane its DEST_BASE names), the module test (both planes painted by the
model's fill, the CPU read sees them, scissor/colour-mask/depth-only cases, a window clears its own planes only).

### Decision 5: Expat entropy

`sdk/mesa-historical/target.py` no longer defines `XML_POOR_ENTROPY`: Expat's own `getentropy` provider (`HAVE_GETENTROPY`, `lib/random_getentropy.c`, unmodified) is
compiled and `pe_runtime.c` answers it over msvcrt's `rand_s` (Wine 10.0 `rand_s` -> `RtlGenRandom` -> advapi32 `SystemFunction036` -> `CIUKI_SYS_GETENTROPY`, the source the
CryptoAPI provider and the HTTPS stack use; `sdk/win32/advapi32/security.c`). Tested as an i386 unit (`pe_getentropy_test.c`: order, chunking, 256-byte limit, errors; 7 mutants killed).
Found on the way: lld's `/opt:ref` drops the whole of Expat from the image (the s3v driver calls no `driParse*` function); `manifest.json` records `expat_in_image` (false).
The release inventory still lists Expat as shipped in the DLL (conservative); see the report.

### Not done, recorded

- (Closed in round 22: `tests/host/s3v_retained_test.c`, see "Round 22".) No test ran the ViRGE frontend (`s3v_3d_drm.c`) over the real retained DRI1 owner with a register-level chip model.
- Exact-chip: ledger `display.s3.virge` items 1-9, `display.nvidia.riva128` items 1-9.

## Round 22 (2026-11-28 18:50, lead decisions of 17:50)

Decisions: (1) the ViRGE frontend over the real retained owner with a register-level, DMA-executing chip model; (2) drop Expat from the ViRGE module build, inventory and
staged notice; (3) the 15/16-bit window branch for Savage and the Gallium families where the colour format shows the hardware renders at the desktop depth; (4) the
front-buffer clear of the ViRGE driver; then the Riva windowed repaint flicker and front-buffer drawing in a window context.

### Decision 1: `tests/host/s3v_retained_test.c` (+ `s3v_chip_model.h`, `s3v_retained_screen.c`, `test_gpuhist_s3v_retained.py`)

What is real: the frontend (`s3v_3d_drm.c`), the session glue that builds the owner configuration (`dri_session.c`), the shared transport (`drm/drm.c`, `render3d.c`), the
ViRGE 3D owner with the D5 verifier and the swap composer, the retained DRI1 owner (`dri_owner.c`: pool, server, transport, DMA core), the ORIGINAL `s3v_dma.c` module and,
behind it, the original native X.Org DRI module and ViRGE DDX (the same objects `test_gpuhist.py test_native_dri_device_binding` builds). Modelled: what `driver.c` owns in
production (the physical snapshot, the owner's hardware services, the presenter section, the kernel's view of VRAM, the 2D hand-back, mirrored from `driver.c` line for
line), the page allocator behind the owner's pool (its runs are the bus addresses the chip fetches from) and the chip.

The chip model (`s3v_chip_model.h`) is written from DB019-B (15.4.3, 15.4.4.1, 15.4.4.2, 15.4.5.2, 15.6, 19.4) and from the registers `s3v_dma.c` touches: 0x8504 status (free
FIFO slots, engine idle), 0x850C (reset pulse, FIFO-empty bit), 0x8590 base | size code 2, 0x8594 write pointer with the UPDATE bit, 0x8598 read pointer, 0x859C enable, VGA
CR66. A transfer is fetched from system memory when the engine gets to it (after `latency` polls, 0 and 5 are run), not when the pointer is written, so a buffer the kernel
recycled early shows as wrong pixels. Command DMA is decoded as Mesa's `DMAOUT_CHECK` writes it (register dword index in bits 29-16, count in bits 15-0, successive registers);
the 2D Rectangle Fill and BitBLT run at 0xa50c, the Gouraud colour triangle at 0xb57c and the 3D line at 0xb17c, 16 bits per pixel; every write must land inside VRAM and the
first protocol violation is kept; Z-buffered, textured and other commands only count (`unmodelled`, zero in every scenario). It reads no verifier table. Its assumptions (edge
rule: integer interior, left inclusive, right exclusive, as `gpuhist_s3v_model.h`; fetch timing; FIFO depth; the idle status bits) are exact-chip items (ledger item 10).

Scenarios: a lease frame at two latencies (clear + depth clear by fills, a triangle, the kernel's swap, a partial fill, four refused streams that never reach the engine, close),
a single-buffered lease (the screen plane cleared by the fill, whole plane, the upstream h-1 variant leaves the last row), a window session (the back plane drawn, one BitBLT per
visible box with the origin, nothing outside the boxes, the exposure repaint), a first fill that names no surface of the session (the pin stage), a stuck engine. Staging buffers
alternate as Mesa's `_bufNum` does.

**What it found in the production frontend (all fixed here; each is killed by a mutant, see the report):**

| # | Defect (round 20/21, against the real owner) | Fix |
| --- | --- | --- |
| F1 | SUBMIT was refused `-EACCES` before the verifier: the core admits a copied submission only for the context that holds the server's kernel lock (`dri1_server_context_locked`) and the native DRI module leaves the server's own context locked; the frontend never took the lock | `dispatch()` releases the server's context, locks the client's, dispatches, unlocks and gives the server its context back (the retained-owner backend fixture does the same dance) |
| F2 | with the lock taken, `dri1_server_lock` refused `-EINVAL`: the installed DRI swap handler (`DRISwapContext`) needs a DRI-module tag the kernel-made context lacks | new `dri1_server_context_create_kernel` (shared core: a `kernel` flag; such a context is lockable without a tag and never passed to the swap handler). **Decision needed**, see the report |
| F3 | a sent buffer stayed `pending` for good (the original module clears it in a timer task, `s3v_dma_check`; the platform has no timer queue), so the next UPLOAD of that buffer was `-EINVAL` | `gpuhist_s3v_dma_settle` (full idle proof, then what `s3v_dma_check` does: pending, this/next buffer, `_check`, the gfx semaphore) in `stream_idle` |
| F4 | the core keeps a dispatched buffer's resource pin until slot reuse; the session's swap mode, clip and origin change only with none outstanding, so the first SWAP after a SUBMIT (and every windowed request after the first) was `-EBUSY` | new `dri1_dma_unpin` (full idle proof, then the owner's pins are released), called by `stream_idle` |
| F5 | the frontend never destroyed its server context, so the real server's close (`dri1_server_close`: no live context) was `-EBUSY` and a session that opened a client could not be closed (retained for the boot) | `end_client` destroys the context after the file close |
| F6 | an engine that never drains returned `-ETIMEDOUT`, which the frontend did not treat as the engine's error: no fault, the device stayed qualified | `-ETIMEDOUT` of the idle proof is `-EIO` (device lost for the boot), as for any failure that leaves the engine in an unknown state |

Also recorded, not changed: a refusal at the owner's pin stage (a first fill that names an address that is no surface of the session) leaves a pin token attached, and the
shared core's contract (`dri1_dma.c prepare_owned`) then quarantines the device: that one request is `-EINVAL`, every later one fails closed. A client's bad first stream costs
the 3D for the boot (`pin_refusal` in the test shows it). The Riva 128's frontend over the real owner and the chip model is `riva128_adapter_test.c` (rounds 16-21), which has none
of these paths (no DRI1 server).

### Decision 2: Expat is not in the ViRGE module

`sdk/mesa-historical/target.py` no longer compiles or links Expat (and `pe_runtime.c` no longer has its `getentropy`; `pe_getentropy_test.c` is gone). The whole s3v archive is
linked, and `xmlconfig.o` names `XML_*`; `link_pe(dead_undefined=('XML_',))` repeats a link whose only undefined symbols are those with `/force:unresolved`, and `build_module`
refuses the build unless the link map shows no live reference to the option parser (PATCHES.md item 39). The image SHA-256 is unchanged
(`091277f873a3452b9df1fbf125d9da3642d23dce9a03f6f5394e5c2ddea92a13` before the Mesa patch of decision 4; see the report for the new one). `release-sources.json` lists Expat only
for NetSurf, `glmodules.py` stages no `expat-2.9.0-NOTICE.txt` (the file is deleted) and the module's inputs keep only the pin of the declarations.

### Decision 3: the 15/16-bit window branch per family

`gl_module_window16(family)` (opengl32 `module.h`) replaces the 555-only test of the window branch: the answer of a metadata QUERY names the family that owns the display, and that
family's own display driver sets the desktop's 16-bit format, so the family is the evidence. Table (source of each fact):

| Family | 16-bit format of its buffers and of its desktop mode | Kernel window present | Branch |
| --- | --- | --- | --- |
| Riva 128 (16) | X1R5G5B5; the kernel session admits no other 16-bit mode (`nv3_3d_owner.c nv3_3d_plan`: bpp 15) | yes (`nv3_3d_drm.c`) | yes (round 21) |
| ViRGE (20) | X1R5G5B5; `s3virge_3d_query` admits bpp 15/16 as the 5:5:5 mode, Mesa's `S3VIRGEPACKCOLOR555` | yes (`s3v_3d_drm.c`) | yes (round 21) |
| Savage (1) | R5G6B5: `s3savage/platform.c:230` programs every 16 bpp mode as red 5@11, green 6@5, blue 5@0; Mesa 7.11.2 `savage_xmesa.c` has no 5:5:5 visual (`redBits` 5, `greenBits` 6); the kernel's scanout (`savage3d.c scanout_valid`) refuses a 2-byte source on any other framebuffer layout; the windowed copy is bpp-generic (`scanout_window_checked`: `fb->bpp`, `pixel_bytes`) | yes (`savage3d_owner.c mesa_present_window`, `cm_savage_driver.window_present = 1`) | **yes (round 22)** |
| R300 (11), NV30 (12), SVGA (13), i915 (14) | not asked: none of them has a kernel window present (`cm_driver.window_present` 0 for the i915, no flag for the others; the kernel refuses a window drawable's OPEN for a backend without `present_window`, `drm.c drm_window_open_refused`), so a 16-bit window context could not reach them whatever their buffer format | no | no |
| softpipe (0x8001) | software provider, no hardware window | no | no |
| Trident (17), SiS 315 (18), i740 (19) | other lanes (fx-tridentxp, fx-sis315, fx-i740) | their lanes | not listed |

Two more changes make the branch correct (a defect of round 21 found while writing this): opengl32's `gl_screen_mode` read `w32_user_display_mode`, which is only the full-screen mode THIS
process set with ChangeDisplaySettings (user32 answers 0 for an ordinary window process), so on a real desktop the round 21 branch never opened; it now asks `w32_user_display_caps` (the
physical desktop's width, height and bits per pixel, what GetDeviceCaps answers) first. And a context's depth must be the desktop's: a 32-bit context on a 16 bpp desktop keeps the
software provider (its XRGB8888 plane cannot be copied onto a 16 bpp screen, the kernel refuses that swap), and a 16-bit one on a 32 bpp desktop already did. Host evidence:
`mesa_wgl_test.c` (`savage_window16`: a 16-bit window context on a 16 bpp desktop is hardware, both other pairings stay software, the table), killed mutants: Savage not in the table, the
32-bit pairing allowed, the caps query ignored.

### Decision 4: the front-buffer clear (PATCHES.md item 42)

The front branch of `s3vUpdateClipping` programmed a rectangle of `h - 1` lines (`ScissorWH = (x1 << 16) | y1`, absolute coordinates) and started it at the screen corner; it now programs
`((w - 1) << 16) | h` and the window's corner (DB019-B 15.4.4.2: W-1, H), and `s3vHardwareClearBits` names the buffer the context draws to, so a single-buffered lease context's glClear is the
engine's fill of the screen plane, which the verifier admits for a lease's own screen plane and never for a windowed client's. Evidence: `s3v_module_test.c front` (killed by the h-1 mutant)
and, with the real owner and chip, `s3v_retained_test.c front_frame`.

### Riva 128 windowed contexts: the exposure repaint and the front buffer

**Repaint.** The desktop's exposure repaint (`display_drawable_repaint`) copies the last completed frame, and this family has one picture per window, the back plane, which holds a frame the
client has started once it draws again, so a repaint could show a partly drawn frame. The repaint now carries its own flag (`R3D_WINDOW_REPAINT`, set by `display_drawable_repaint` and by nothing
else: the client's swap is plane FRONT too, as opengl32 names it); the Riva 128 and ViRGE frontends keep `frame_dirty` (a stream ran, or the CPU wrote the back plane, since the client's last swap)
and refuse the repaint with `-EAGAIN` while it is set; the client's own swap shows the next frame whole and clears it. This is the render3d path's old rule ("a frame the client already started to
overwrite has no completed-copy receipt and is skipped; its own swap follows") and the DRI1 model's (the client redraws after Expose). A private front plane (a copy at every swap) would also remove the
hole, but a fourth screen-sized plane does not fit the 4 MiB boards at 800x600 and above; not built. Evidence: `riva128_adapter_test.c` (a clean frame is repainted, a begun one is not, the swap
completes it, CPU writes to the back plane count, depth writes and reads do not; three mutants killed), `s3v_retained_test.c window_frame` (BitBLTs counted, the screen keeps the last frame,
one mutant killed), `display_drawable_test.c` (the repaint carries the flag, the client's swap does not).

**Front-buffer drawing.** A window's front plane is the screen, which the client may neither draw on (those pixels are the desktop's) nor read; round 20 therefore refused single-buffered window
contexts and a `glDrawBuffer(GL_FRONT)` stream was refused whole by the kernel. The module's layout of a windowed session now names the back plane for the FRONT plane too (`riva_wire.c layout_of`;
`riva_client.c` keeps one shadow and one set of dirty rows for the two names), so a front-buffer draw, read or software fallback works on the picture that the next present shows, and opengl32's own
rule presents a front-buffer flush through the same PRESENT_WINDOW (`gl_mesa_dispatch` after glFlush/glFinish with GL_FRONT, `gl_mesa_present`). Single-buffered window contexts are served
(`riva_module.c`, `riva_gl.c`). The kernel is unchanged: the colour surface is the client's own back plane. What this is not: a double-buffered window that draws the front buffer after a swap draws onto
the plane its next frame will clear (a real front buffer would survive until the next swap); and a Windows 98 ICD drew the window's real front buffer directly, with the cliprects, which needs the
client to know the window's screen position, which round 20 decision 1 keeps from it. Evidence: `riva_module_test.c` (window scenario: glDrawBuffer(GL_FRONT) accepted, nothing on the screen before
the present, the picture in the boxes after it; a single-buffered context; the software fallback on the front buffer asks no screen-plane transfer; two mutants killed), `riva_wgl_test.c window*`
(a single-buffered window context through opengl32: glFlush is the frame).

## Round 23 (2026-11-29, lead decisions of 00:35)

### Decision 1: `dri1_server_context_create_kernel` in the shared DRI1 core

Accepted on the condition that every fx-legacydrm host suite and every family on the DRI1 core stay green with the same counts. The change itself (round 22) touches `dri1_server.c`/`.h` only: a context
made by the kernel's own frontend (`.kernel = true`) is lockable without a DRI-module tag and never reaches the module's `DRISwapContext`. What links `dri1_server.c` and `dri1_dma.c` is the historical
ViRGE/Trident module set alone (`test_gpuhist.py`, `test_gpuhist_s3v_retained.py`); the fx-legacydrm families (MGA, Mach64, Rage 128, Radeon, i740/i810, nouveau classic) link `dri1_irq.c`/`dri1_irq_kernel.c`,
which this lane never changed (`git diff HEAD -- src/kernel/drivers/video/drm/dri1_irq*.c` is empty). Both groups were run on the tree with the round 23 change; the counts (lines ending in ` PASS`, or the
unittest summary where there is one) against the round 22 logs `build/codex/gpuhist-r22c-v-*.log` where those exist:

| Suite | Round 22 | Round 23 |
| --- | --- | --- |
| `test_mesa_{i810,mach64,mga,nouveau,nouveau_wgl_kernel,r128,radeon,sis,tdfx,unichrome}_wgl.py` (PASS lines) | 3, 5, 2, 4+17, 6, 10, 2, 5, 2 | identical |
| `test_mesa_i915_wgl_kernel.py` | 3 then failed (decision 2) | 4, exit 0 |
| `test_dri1_irq.py`, `test_linuxdrm_kernel.py`, `test_mesa_mga.py`, `test_mesa_mach64.py`, `test_mesa_r128.py`, `test_mesa_radeon.py`, `test_mesa_lock.py`, `test_i740_ddx.py` | not in the round 22 table | 3, 12, 43, 13, 21, 40, 5 tests, 8 tests: all exit 0 |
| `test_mesa_ref_wire.py` | not in the round 22 table | 4 tests, exit 0 (after decision 2; 3 failed before it for the same reason) |
| `test_radeon_ddx.py` | not in the round 22 table | 20 tests, exit 0 after a test-side fix (below); 3 failed before it |
| `test_linuxdrm.py --no-personality` | not in the round 22 table | 86 PASS lines, exit 0 |
| `test_linuxdrm.py` (i386 personality tier) | not run | **exit 1**, `gallium_libdrm_test.c:113 drmSetClientCap(...) == -1 && errno == EOPNOTSUPP (errno 13)`; none of the files that tier compiles (linuxdrm layer, `drm.c`, `adapter.c`, `sdk/gallium/libdrm.c`, the test) is touched by this lane's tree changes: the failure is not from this lane (owner: fx-gpuplat / the linuxdrm layer) |

`test_radeon_ddx.py` found a stale expectation caused by this lane's own round 12 work: `xddx/glx.c` defines the real `GlxSetVisualConfigs` in the unified server, so `radeon_dri1_test.c`'s second definition
was a link error and the "missing imports" set listed a symbol that resolves. The test now captures the DDX's call with `-Wl,--wrap=GlxSetVisualConfigs` and the set no longer lists it.

### Decision 2: `mesa_i915_wgl_kernel` and the Voodoo board probe: the root cause

opengl32 asks for a 3D add-in board at every context (`mesa.c board_bind` → `gl_board_query`, `voodoo_board.c`): an inline `CIUKI_DRM_CONTROL` under `CIUKI_DRM_VOODOO_TOKEN`. In the production transport that
request never reaches the display service: `w32_render3d_call` hands it to `display_addin_route` first (`drivers/video/addin.c`), which answers `ENODEV` while no board module is bound ("Tokens stay
recognized while the optional module is absent: clients get ENODEV rather than sending a private protocol to the primary display"). The WGL host models share `tests/host/drm_transport_model.h`, a copy of
the production transport (`direct_control` and friends), which had no such route: the probe went into `drm_dispatch` (refused `-EACCES`, a token that is nobody's lease) and was counted in `drm_model.controls`,
the counter that `mesa_i915_wgl_kernel_test.c`, `mesa_radeon_wgl_test.c`, `mesa_unichrome_wgl_test.c`, `mesa_nouveau_wgl_kernel_test.c` and `mesa_r128_wgl_test.c` use to assert that on a 32-bit build every
data transfer goes by reference (`CIUKI_DRM_CONTROL_REF`) and none is copied through an inline CONTROL. So it was neither a probe defect nor a window-first QUERY: the model lacked a production step. Fixed where it
belongs, the model: a request under an add-in token answers `ENODEV` as `display_addin_route` does and is counted apart (`drm_model.addin_probes`); `controls` still counts the family's own CONTROL copies, so
what the tests protect is untouched, and `mesa_i915_wgl_kernel_test.c` now also asserts that the probe is exercised (`addin_probes != 0`). The same fix turned `test_mesa_ref_wire.py` (nouveau, radeon, unichrome) green.

### Decision 3: windowed 3D on a 16-bit desktop, per family

Owned by this lane (opengl32 `gl_module_window16`, `module.c`): Riva 128 and ViRGE (X1R5G5B5, rounds 21-22) and Savage (R5G6B5, round 22); their tests are unchanged and green (`riva_wgl_test.c window*`,
`s3v_wgl_test.c window*`, `mesa_wgl_test.c savage_window16`). **Trident (17), the owner as merged:** the i1 owner already plans a 16 bpp desktop (`gpuhist_trident_3d_plan`, `bpp` 16 or 32, planner extents
for both) and the verifier admits `cpp` 2 and 4 for the i1 engine; the colour format is R5G6B5 (Mesa 6.5.3 `trident_state.c tridentPackColor`: `case 2: TRIDENTPACKCOLOR565`), which is also what a 16-bit
desktop is. New host evidence ties the two together (`gpuhist_trident_verify_test.c owner_window16`, compiled against the real owner): the binding the owner builds for a 16 bpp desktop with the desktop's boxes is
the authority for the clip the client's packets program (inside one box accepted; straddling, outside, one pixel past any edge, whole screen, empty box set refused), and the client's own back plane keeps the
whole-surface rule; one mutant (the owner dropping the boxes from its binding) is killed. What Trident still lacks is the consumer, which the lead gave to fx-tridentxp (round 19 decision 3): the kernel DRM
frontend with a window present, the client library and the `cm_*` module; when they land, `GL_MODULE_FAMILY_TRIDENT` joins `gl_module_window16` (one line, plus a `savage_window16`-style case).
**Found while doing this (for that lane):** the owner's platform `verify` provider returns `-EOPNOTSUPP` ("the pair stream is verified by the submission itself"), but `gpuhist_trident_dma_submit` goes through
`dri1_dma_prepare`, which calls that provider for every submission; with the production providers every Trident submission would be refused. The host tests of the submission use a modelled provider that accepts,
so this was invisible. The frontend must either install a provider that decides the pair copy against the submission's binding, or the core needs a "the caller verifies" mode; not changed here.

The other families, with what each needs to get the same window branch (all 16-bit colour formats below are R5G6B5; the evidence is each module's own configuration table):

| Family | 16-bit evidence | What is missing |
| --- | --- | --- |
| R300 (11), NV30 (12), SVGA (13), i915 (14) (Gallium modules) | `sdk/gallium/frontend.c:137` (`visual_of`: 16-bit colour is `PIPE_FORMAT_B5G6R5_UNORM` for every Gallium family, NV30 included), `svga.c:183`, `i915.c:282`, `r300.c:248` ("16 is RGB565") | one kernel window present in the shared linuxdrm adapter: `linuxdrm_ciuki_driver.present_window` is NULL (`linuxdrm/adapter.c`), so the kernel refuses a window drawable's OPEN for all four (`drm.c drm_window_open_refused`). A present that copies the client's BO plane through the clip boxes onto a scanout of the same format (the model is Savage's `scanout_window_checked`, bpp-generic) serves the four at once; then `cm_driver.window_present = 1` in each module (the i915 module says 0) and the family in `gl_module_window16`. fx-gpuplat owns the adapter |
| Savage (1) | done (round 22) | - |
| MGA (2), SiS 300 (3), i810 (4), Unichrome (5), Rage 128 (6), Radeon R100/R200 (7), Mach64 (8), 3dfx Voodoo3-5 (9), nouveau classic (10) | `sdk/mesa/drivers/{radeon,nouveau,i810,i915}`'s configuration tables list RGB565 with Z16; the others by their Mesa classic driver's visual table (to be checked per family by its lane) | each family's kernel owner has `present_window = NULL` (`mach64`, `radeon2d`, `rage128`, `nv2d`, `sis`, `tdfx`, `unichrome` `mesa_owner.c`; `matrox` and `i810` omit the member in their designated initialiser): the copy through the clip of the client's colour plane onto the scanout, with the family's own engine or the CPU through its leased view, plus the module flag and the table entry. Per-family owners (fx-legacydrm families) |
| Voodoo Graphics/Voodoo2 board (22; 15 until round 25, lead decision 4) | board renders RGB565 whatever the desktop (`voodoo_board.c gl_board_format`) | full screen through the VGA pass-through relay by design (Windows 9x model); a windowed context stays on the primary adapter unless the user sets the board's window mode. Nothing to add |
| softpipe (0x8001) | software | none |

### Decision 4: a refused stream must not quarantine the device (shared core, every family)

**Before.** `dri1_dma.c prepare_owned` pins the stream's resources, verifies it, then publishes. A pin provider that refuses with its token attached (the provider contract keeps the token so cleanup can still release it)
set `d->quarantined`: `-EINVAL` for that request, then `dri1_dma_live` answered `-EIO` to everything and the frontend ended the device for the boot (`s3v_3d_drm.c settle`). The ViRGE test of round 22 recorded exactly
that ("a bad client costs the 3D until reboot"). A verifier refusal did not quarantine but left its pin attached, so the session could not change its swap mode, clip or origin, and the next stream on the other buffer got `-EBUSY`
from the provider while one was outstanding.

**Now.** A refusal is the class `-EINVAL, -EPERM, -ERANGE, -EOVERFLOW, -ENOSPC, -EOPNOTSUPP` (the codes a family's verifier or pin provider answers for a stream that breaks its grammar or names something the client does not
own: `s3v_verify.c` and `trident_verify.c` return only `-EINVAL` and `-EOPNOTSUPP`, the ViRGE pin provider `-EINVAL` for a first fill outside the session's surfaces). The lifecycle codes (`-EACCES` for an
owner or generation that is not the session's, `-EBUSY`, `-ENOMEM`) are not in the class: they keep the earlier behaviour. A refused stream was never published, so nothing of it reached the hardware: the core makes the idle proof every unpin carries
(`unpin_resources` asserts it in the host models), releases the pins of that buffer and returns the refusal to the client; the device keeps its state and the next request is served. Quarantine stays where it was for real faults:
an unknown error code or a positive one from the pin provider (token attached), a failing idle proof or unpin during the release (those *are* faults and quarantine as `idle_callback`/`unpin` always did), authority lost while the refusal
is handled (the loss is reported), and everything after publication (hang, timeout, bus/DMA error, `dri1_dma_fault`). A non-refusal verifier error (`-EIO`, ...) keeps its pin as before. Linux reference: `drm_ioctl` returns the driver's
error to the caller and leaves the device and the file as they were (v6.1 `drivers/gpu/drm/drm_ioctl.c`; a failed command-stream submission is an ordinary ioctl failure, a hung engine is a reset or a wedged device).
The Riva 128 owner needed nothing (`nv3_3d_owner.h`: `-EINVAL` refused whole, state untouched; engine stalls are the quarantining `-EBUSY`/`-EIO`).

**Evidence.** `gpuhist_resource_pins_test.c refused()` (the core with modelled providers): every refusal code at the pin stage and at the verifier stage leaves no quarantine, no error, no pending buffer, the other file's pin untouched,
exactly one extra idle proof, and the next request of the same file is served and published; `-EIO` and positive codes at the pin stage quarantine; a non-refusal verifier error keeps the pin; a failing idle proof and a failing unpin
during the release quarantine; authority lost during the refusal keeps the pin. `s3v_retained_test.c pin_refusal` (the real frontend, owner, core, original module and chip model) repeats a refused first stream three times (the first
fill names the texture heap), then draws a valid frame: `-EINVAL` each time, `qualified` stays true, no fault, the chip is untouched until the valid stream, whose pixels are read back. Two older assertions of the shared tests
encoded the old behaviour and were rewritten (`gpuhist_dma_test.c reserved_cursor_submission`, `gpuhist_trident_submit_test.c reserved_resources`: after the refusal the pin is gone and the stream that follows is served; the
retention checks that followed now run on that second stream's pin). Six mutants of the core are killed (`build/codex/gpuhist-r23-mut-core.txt`: the class empty, `-EIO` in the class, no idle proof in the release, the verifier-stage
release off, the pin-stage release off, a failing release not reported).

### Decision 5: the i386 PE module under the Wine strict gate

Not run. `build/lead-scratch/w32gate-run.sh` is bound to the integration tree (`../CiukiOS-wt-beta-img53L`, which is not on this host), starts its steps in `systemd-run` scopes (not allowed for this lane) and builds the
Wine upper tree into `build/win32/upper` under a 4 GiB cap. What the gate runs is the 31 units of comctl32, comdlg32 and riched20 (`tests/host/win32/wine/test_w32a_controls.py`, `UNITS`): it does not load a GL module, so it
could not execute `ciukigl-s3v.dll` or `ciukigl-riva128.dll` even where it runs. The i386 PE builds of the modules stay link-level evidence (`sdk/mesa-historical/target.py --profile module`, imports `msvcrt.dll` only).

## Round 24 (2026-11-29, lead decisions of 01:13)

### Decision 2: `drmSetClientCap` in the i386 personality tier

The layer was already Linux's answer; the test was stale. Since fx-r300 round 9 (`ac68ab24d`) the adapter opens every client of a
`DRIVER_RENDER` module on the render minor (`linuxdrm/adapter.c ld_open`, `linuxdrm_open(..., 1, ...)`), and Linux v6.1
`drivers/gpu/drm/drm_ioctl.c` declares `DRM_IOCTL_DEF(DRM_IOCTL_SET_CLIENT_CAP, drm_setclientcap, 0)`: no `DRM_RENDER_ALLOW`, so
`drm_ioctl_permit` answers `-EACCES` to a render client before `drm_setclientcap` runs (confirmed in gdb: the unmodified
`drm_ioctl` returned -13, `drm_setclientcap` was never entered). The personality tier (`gallium_libdrm_test.c`) still expected the
primary-node answer (`-EOPNOTSUPP`, a non-modeset driver) and a master client; it was skipped in the sandbox, so it was never
updated. No layer change (changing the answer would diverge from Linux). The tests now cover every cap with Linux's error:

| File | Node / driver | Answer for each cap (STEREO_3D, UNIVERSAL_PLANES, ATOMIC, ASPECT_RATIO, WRITEBACK_CONNECTORS, unknown) |
| --- | --- | --- |
| `gallium_libdrm_test.c` (i386 personality) | render minor | `-EACCES` (drm_ioctl_permit); the client is a render client, not master, not authenticated; DRM_MASTER ioctls `-EACCES` |
| `linuxdrm_test.c` | primary files of a non-modeset driver, values 0-3 | `-EOPNOTSUPP` (the first test of drm_setclientcap); render minor `-EACCES` |
| `linuxdrm_kms_test.c` | primary file of a MODESET + ATOMIC driver | value > 1 `-EINVAL` (ATOMIC > 2), 0/1 accepted, WRITEBACK `-EINVAL` before ATOMIC and accepted after, unknown cap `-EINVAL` |
| `linuxdrm_kms_test.c` | primary file of a MODESET driver without ATOMIC | ATOMIC `-EOPNOTSUPP`, UNIVERSAL_PLANES accepted, WRITEBACK `-EINVAL` |

### Decision 3: `test_window_present_families`

The kernel set now holds the CiukiOS dispatcher tables only: `intel2d` (`ciuki_i915_drm_driver`) and `vmwaresvga`
(`vmw_placeholder_driver`) are Linux `struct drm_driver` tables of whole Linux modules (they name `driver_features`, `name`,
`fops`), not `V/drm/drm.h` tables, and are skipped. The 13 tables (`i810, mach64, matrox, nv2d, radeon2d, rage128, s3savage, sis,
tdfx, unichrome, riva128, s3virge, linuxdrm`) must all have `present_window`, and each must be exercised: its copy in a host test
(`test_gpuhist_window_present.py` for the nine classic owners, the Savage/Riva/ViRGE window tests, `linuxdrm_adapter_test.c`) and
its WGL test on the acceptance case (`window_model_request`, `window_model_lease`, the header's `window_model_accepted`). Every Mesa
adapter (positional or designated initialiser) reports `window_present`.

### Decision 4: a window present for every family

Shared pieces (`drm.h`/`drm.c`): `drm_window_boxes_check` (every box non-empty, inside the screen and inside the window's client area
of the plane's size; at most `R3D_WINDOW_BOXES`; no box admitted) and `drm_window_rects` ({source x, y in the plane, destination
x, y, width, height}); `drm_window_format_refused` with the backend flag `render3d_backend.drm_window_x1r5g5b5` (Riva 128 and ViRGE):
user32 reports a 5:5:5 desktop as 16 bpp and the copies do not convert, so a 16-bit window OPEN on a desktop of the other green
width is refused at the drawable (`display_drawable_drm_control`, like a family without a window present) and opengl32 keeps the
software provider. Each classic owner's present follows its upstream DRI1 swap (one engine copy per cliprect); the client plane has the
window's size, so the source is the box minus the window origin, where upstream copied back to front at equal coordinates. The
whole-surface present became the one-rectangle case of the same routine. A refusal before the copy (`-EINVAL`, `-EACCES`,
`-EOPNOTSUPP`) fails that request alone (round 23 decision 4); engine faults quarantine as `present` does. Count 0 is the idle proof.

| Family | Copy | Upstream followed | 16-bit window |
| --- | --- | --- | --- |
| Mach64 (8) | `engine.c m64_present_rects`, one GUI blit per box | Linux `mach64_state.c mach64_dma_dispatch_swap`, xf86-video-mach64 `atimach64exa.c Mach64Copy` | yes (R5G6B5) |
| MGA (2) | `matrox3d.c matrox3d_mesa_present_rects`, one BITBLT per box | Linux `mga_state.c mga_dma_dispatch_swap` | yes |
| Rage 128 (6) | `rage128/mesa_drm.c r128_mesa_present_rects`, CCE `CNTL_BITBLT_MULTI` per box | Linux `r128_state.c r128_cce_dispatch_swap` | yes |
| Radeon R100/R200 (7) | `radeon2d/mesa/verifier.c radeon_mesa_present_rects`, CP 2D copy per box | Linux v4.4 `radeon_state.c radeon_cp_dispatch_swap` | yes |
| i810 (4) | `i810/mesa_drm.c`, `0x50c00004` blit per box | Linux `i810_dma.c i810_dma_dispatch_swap` | RGB565 desktop only (the client is always 565) |
| SiS 300 (3) | `sis3d.c sis3d_mesa_present_rects` | Mesa 7.11.2 `sis_screen.c sisCopyBuffer`, xf86-video-sis `sis300_accel.h` | no: the 3D owner qualifies on 32 bpp only (decision needed) |
| Unichrome (5) | `unichrome3d_backend.c uc3d_mesa_present_rects` | Mesa 7.11.2 `via_ioctl.c viaDoSwapBuffers`, openchrome `via_exa_h2.c viaExaCopy_H2` | no: same as SiS |
| 3dfx (9) | `tdfx/mesa_owner.c blit_rects`, packet-4 2D group per box (FRONT linear, BACK Glide-tiled) | Glide 3 `gglide.c grDRIBufferSwap`, xf86-video-tdfx `TDFXSubsequentScreenToScreenCopy` | yes |
| nouveau classic (10) | `nv2d/mesa/device.c nv_mesa_present_window`, IMAGE_BLIT per box (14 per push window), `GEM_CPU_PREP` fence wait | xf86-video-nouveau `nouveau_dri2.c nouveau_dri2_copy_region`, `nv04_exa.c NV04EXACopy` | yes; 5:5:5 desktops refused |
| R300, NV30, SVGA, i915 (11-14) | one `linuxdrm_ciuki_driver.present_window`: a window client's `CIUKI_DRM_IOCTL_PRESENT` records its buffer object as the window's picture; PRESENT_WINDOW copies it per box through the owner's new `present_window_bo` hook (SVGA `vmw_port_present_rects` BLIT_GMRFB_TO_SCREEN per box; i915 `i915_port_present_blt_rects` XY_SRC_COPY_BLT per box; R300 and NV30 the CPU copy their `present_bo` already used) | xserver Present `present_execute_copy`/`present_copy_region`, vmwgfx `vmw_sou_bo_clip`, xf86-video-intel `I830DRI2CopyRegion` | yes (B5G6R5 visuals, `frontend.c visual_of`) |

opengl32 `gl_module_window16` names every family above that renders a 16-bit window (not SiS 300 and Unichrome). Evidence:
`test_gpuhist_window_present.py` (nine classic families, register level or the family's chip model, every screen pixel of two boxes of a
window at 100,50 on 1024x768 compared, refusals before any hardware access, count 0, faults), the WGL acceptance case of every
family, the Gallium tests listed in the report; mutants per family in `build/codex/gpuhist-r24-*mut*`.

Not done here (decisions for the lead): the Gallium adapter keeps the client's handle, not a GEM reference, between the record and the
copy (repaints are refused with `-EAGAIN` after any later ioctl or MAP of the client); SiS 300 and Unichrome 3D owners at 16 bpp; the
classic i915 adapter's driver id 15 equals `GL_MODULE_FAMILY_VOODOO`, so its 16-bit windows are not named in `gl_module_window16`.

## Round 17c: one Trident owner, the XP DMA on the DRI1 core, the Trident frontend and GL module (fx-tridentxp round 3, 2026-11-28)

Clock: `date -Is` → `2026-11-28T21:05:13+01:00`. Directive `docs/directives/fx-tridentxp.md` "Round 3" (lead decisions
1-4) and the lead's note of 20:42 on the DRM ids. The branch now carries fx-gpuhist rounds 18-21 (merged by the lead;
the conflict markers were resolved here, keeping both lanes' code: gpuhist's owner, windowed clip and records, this
lane's Blade/XP grammar, verifier and chip models).

**Numbers.** Private DRM driver id and opengl32 module family **21**. The round-19 plan gave Trident 17, but the
in-flight lanes took 17 (SiS 315, `wt/sis315` `SIS315_DRM_DRIVER_ID`) and 19 (i740, `wt/i740`); main's highest is 15
(Voodoo), this branch has 16 (Riva 128) and 20 (ViRGE). 21 is the first number free above all of them. The lead
resolves any clash at merge.

**Lead decision 1 (setup limits).** The VT8601A p.110 limits (64x128 extent, colour and U/V deltas below 128) are no
longer a gate in the builder (`sdk/mesa-historical/trident_render.c`) or the kernel verifier
(`historical/trident_verify.c`); the coordinates must still lie inside the surface. The vendor test now compares every
captured Blade triangle (none left to Mesa). A real fault is a stalled idle proof: the DRI1 core quarantines and the
frontend reports the device lost (rule 1). Decisions 2 and 3 confirm round 2 (vendor Z-write polarity and opcode for
every Blade-engine chip; DSTN and Ai1 parts on the Blade grammar). Decision 4: the duplicated PE/DirectDraw harness
stays until both merges.

**One owner.** The round-1 i1 session (`trident/i1_3d.c`, `i1_3d_drm.c`, `gl3d.h`) is retired; the retained DRI1 owner
of fx-gpuhist round 18 serves every Trident 3D chip:
- `historical/trident_3d_owner.c`: the planner admits the Blade engine and the XP engine (XP4/XP5 refused). Both engines
  address surfaces below 8 MiB (VT8601A destination base; the XP ICD's base range), so the DDX formulas
  (`trident_dri.c TRIDENTDRIScreenInit`) are evaluated on min(VRAM, 8 MiB) (a CiukiOS change to the DDX arithmetic);
  bases must be 8-byte (Blade) or 16-byte (XP) aligned; the Blade pitch is whole eight-pixel groups, the XP pitch 16-byte
  units up to 8192 bytes and 2047 x 2047. `trident_layout.c` adds the Blade texture heap (CiukiOS addition): the whole
  pages between the front buffer and the back buffer, 256 KiB to 4 MiB. The binding names front, back, depth and the
  texture heap. The verify provider is now the full grammar over the core's immutable copy (round 18's provider
  refused every copy, so `gpuhist_trident_dma_submit` could never pass `dri1_dma_prepare`).
- `historical/trident_submit.c`: `gpuhist_trident_xp_dma_submit` runs an XP stream from the granted DRI1 buffer: the
  core snapshots the client's staging into the DMA storage only the kernel writes, the provider and the submission
  verify that copy against the kernel binding, the vendor padding is written in place, the extent is published
  (`publish` hook added to `trident_xp_dma.c`) and the vendor kick runs on the buffer's bus address with the length
  shift from the PCI revision (13 below 0x10, else 10: `tridxp.dll` D:0x86510 reads device-extension +0x130, taken to be
  the revision) and 0x2368 bit 0 clear (PCI memory, not an AGP aperture). A failure after the kick quarantines the core.
- `trident/driver.c`: the XP register whitelist is the vendor kick/idle registers (plus the 9910's recovered MMIO
  record), the XP idle is the vendor sequence, the XP engine is made a PCI bus master through the shared service
  (`ciuki_agp_pci_master`, as the ViRGE owner does) after the session opened; `gpuhist_dri_physical` carries the PCI
  revision. The frontend's platform entries: the kernel's CPU view of texture heap, back and depth (one claim, one
  write-combined or uncached alias), bounded transfers, the swap (a bounded CPU copy of the back plane into the screen
  or each visible box with the window's origin: the DDX's ScreenToScreenCopy cannot address the DDX back offset, which
  is not a whole number of rows), the windowed 2D hand-back (idle, `trident_port_restore2d`, idle), the fault, and the
  durable 3D attempt marker (SETTINGS `accel-3d-trident-1023-<device>.cfg`, declared in `attempt_files` with the
  3D-only bit `attempt_3d_mask = 1u<<2` like the other 3D families' keyed markers, written before the first open outside the presenter, cleared
  after close, owed to `attempt_retire` when a stop closed the session; a marker of an earlier boot blocks 3D for the
  boot), the round-1 carry-over, as the Riva 128's.
- `trident/trident_3d_drm.c` (new): the frontend, structured as the ViRGE's (fx-gpuhist round 20): OPEN is the DRI1
  choreography (file, magic, authentication, context, DMA begin, two 64 KiB grants); UPLOAD to staging or a plane;
  CONTROL SUBMIT (`struct trident_drm_submit` {index, bytes}: Blade bytes/12 pairs, XP bytes/4 words), IDLE, SWAP;
  READ; windowed OPEN, `drm_window_clip` and PRESENT_WINDOW.

**Client and WGL.** `sdk/mesa-historical/trident_wire.h` (numbers), `trident_client.[ch]` (client library: RAM shadow of
`[0, vram_end)`, two staging buffers, CPU access by 4 KiB page hashes: the planes a stream wrote are read back at the
driver's CPU lock and the changed pages uploaded at its unlock), `trident_gl.[ch]` (X-less DRI loader: the TRIDENTDRIRec
from the OPEN answer, `drmMap` of the regs handle is the copied sink, the Blade pairs or XP words flushed into staging,
the kernel's swap) and `trident_module.c` (the cm_* boundary). The XP Mesa glue now uses the new builder
(`trident_xp.c` linked into the archive; `gpuhist_trident_xp_scene_state` in `trident_span.c` and the pipeline selector
admit Z, blending and alpha test when the sink carries command-DMA words). Windowed drawables are one rectangle at the
origin of the planes; their records keep the back plane's whole clip. opengl32: `GL_MODULE_FAMILY_TRIDENT 21` →
`ciukigl-trident.dll`; `scripts/win32/glmodules.py` builds and stages it (imports msvcrt.dll only;
`sdk/mesa-historical/target.py build_module(out, 'trident')`); `config/cd-components.json`, `config/release-sources.json`
list it.

**Evidence (host only).** `tests/host/gpuhist_trident_unified_test.c` (real owner, real DRI1 core, XP chip model:
planner for 9 IDs, XP stream padded and kicked from the granted buffer, 613/347 refused/accepted single-bit mutants with
no write outside the owned planes, stall quarantines; Blade records through the provider), `tests/host/
trident_adapter_test.c` (the real frontend on the real transport: four chips, OPEN failing at every step, marker,
window), `tests/host/trident_module_test.c` (the module with the whole Mesa 6.5.3 client against a kernel model of the
real owner and the Blade/XP chip models: hardware triangle, Z test and blending checked on front-plane pixels after the
kernel swap, for 8500/16, 9880/32, 9910/32, 8820/16 and a 160x120 window). Not modelled: the real engines' timing,
the CPU-copy swap's cost on a real bus, the XP texture unit.

**Admitted grammar (resumed session, 2026-11-29).** From the vendor ICDs' own sequences (driver rules 1 and 2), each
in builder, kernel verifier, chip model and Mesa glue, compared with the captures (`docs/design/
trident-blade-3d-commands.md` "Round 3 admissions"): XP one-pixel lines and points (upstream's empty point/line slots),
XP per-vertex fog (0x2c0c colour, 0x2c10 start, 0x2c14 1/(end - start), factor in the fog dword; the upstream
`_TRIDENT_NEW_VERTEX` lacked `_NEW_FOG`, PATCHES.md), Blade fog as the vendor's CPU blend of vertex colours (untextured),
Blade `GL_DECAL` (colour function 3) and minify bilinear without mipmaps. The 3D attempt marker is now the keyed
`accel-3d-trident-1023-%04x.cfg` declared with `attempt_3d_mask = 1u<<2` (the display-driver model test requires every
marker a driver reads to be declared; the other 3D families use the same form). Evidence: `test_trident_vendor.py`
(29 Blade records incl. DECAL, 47 XP records incl. lines, points and fog, 12 Blade CPU-fog colours), the XP scene test's
new sweep (3170 refused / 1246 accepted and replayed inside the owned planes), the i1 DECAL pixel, and
`test_trident_module.py` "prims" scenarios on 8500/16, 9880/32, 9910/32, 8820/16 (points, lines and linear fog
through the whole Mesa 6.5.3 client, the real owner's verifier and the chip models, front-plane pixels after the
swap). Not admitted: Blade lines/points (rasterization-engine records not decoded) and specular, stipple on both
engines, the XP texture unit, strip continuation words, packed 24-bit Z.

## Round 17d: Blade lines and points, stipple, strips and glClear from the vendor ICDs (fx-tridentxp round 4, 2026-11-29)

Specification and evidence: `docs/design/trident-blade-3d-commands.md` "Round 4 admissions" (new capture scenes of
Trident's Blade 3D and Blade XP ICDs; the VIA VT8601A rev. 1.82 pp.117-128 field definitions). Upstream changes:
`third_party/mesa-6.5.3-historical/PATCHES.md` "Round 17d". Decisions taken from the lead's round-4 directive: placement
conventions from the ICDs' own code and new captures (non-integer positions are truncated by both ICDs; ledger items only
for what neither shows).

- **Blade RE lines and points** (`trident_render.c gpuhist_trident_i1_prim_packet`, `trident_verify.c i1_re_data`,
  chip model `gpuhist_trident_i1model.h i1m_re`): Bresenham edge (p.120), colour and Z parameters (p.121), the RE type
  (p.119), style (p.128), wide lines as the vendors draw them (one record per minor offset). The Mesa glue routes
  untextured lines and points there; textured lines stay on Mesa's software path.
- **Stipple**: Blade style lines (0x216c written only where GL restarts the pattern; the vendor rewrites it for every
  strip segment); XP line stipple (0x2c8c, draw bit 20) and polygon stipple (table 3, loaded once per submission).
- **Strips and fans**: continuation records on both engines in the builders, verifiers and chip models (a strip record
  draws exactly the independent triangles, pixel for pixel, in the host tests). The Mesa glue still sends Mesa's
  strips as independent triangles (the render stage decomposes them).
- **glClear**: the Blade fill and the XP 2D fill (the vendor's sequence, which upstream's `tridentDDClear` also uses) for
  the colour planes and a 16-bit Z; the XP fill only for planes below 4 MiB (the 2D destination's base/pitch fields).
- **Command order** (finding): the Blade drawing command now follows the state blocks it latches (p.126), as every
  vendor record does; the verifier accepts only that order.
- **Kernel**: the Blade register whitelist of `trident/driver.c` gains the fill corners 0x2108/0x210c; no other kernel
  interface changed.
- **Depth formats**: both ICDs invert a 24-bit Z (1 - z) and the XP ICD clears a 32-bit Z to z x 0xffffffff; CiukiOS
  keeps its Mesa visual's 24-bit encoding pending a lead decision (report).

## Round 17e: 24-bit Z encodings, XP texture unit, XP 2D range and strips (fx-tridentxp round 5, 2026-11-29)

Lead decisions of round 5 (directive `fx-tridentxp`, "Round 5"); evidence in `docs/design/trident-blade-3d-commands.md`
"Round 5 admissions"; upstream edits in `third_party/mesa-6.5.3-historical/PATCHES.md` "Round 17e".
- **Depth (decision 1)**: the Blade 24-bit Z in a 32-bit slot follows the vendor's 24-bit pixel format (1 - z, compare
  codes unchanged); the XP 32-bit Z (0x2c28 bit 17) holds z x 0xffffffff. Mesa keeps its 24-bit depth visual; the span
  glue stores it in the engines' encodings, and the hardware glClear covers 16-bit and 24-bit Z on both engines. The
  XP "packed 24-bit Z" is not admitted: the captures show the 16-bit Z unit at a 3 x width pitch (decision requested).
- **XP 2D range (decision 2)**: fills at any base below the card's 16 MiB; 3D register bases stay below 8 MiB.
- **XP texture unit**: admitted from the ICD's records (both texture blocks reproduced word for word for 35 captured
  records), residency in the owner's heap (`trident_3d_owner.c` now grants the heap to the XP too), kernel verifier of
  the texture blocks against the heap, XP chip model with a texture unit.
- **Strips**: the render-stage hook sends Mesa's strips and fans as the engines' strip records.
- **Fix**: the XP builder and verifier refused triangles touching the window's top row (upstream's viewport puts it at
  height + 1/8), so those fell back to Mesa's software path silently; both now admit y up to height + 1/8, as the
  Blade grammar already did.

## Round 17f: XP texture load once, placement, BLEND, GL_CLAMP; Blade textured lines/points, wide points; indexed strips (fx-tridentxp round 6, 2026-11-29)

Lead decisions of round 6 (directive `fx-tridentxp`, "Round 6"); evidence in `docs/design/trident-blade-3d-commands.md`
"Round 6 admissions"; upstream edits in `third_party/mesa-6.5.3-historical/PATCHES.md` "Round 17f".
- **XP packed 24-bit Z (decision 1)**: not admitted, as accepted.
- **Blade 24-bit Z (decision 2)**: each pixel format uses the vendor's own path: the 24-bit visual CiukiOS exposes the
  -z=24 path (round 5), a 32-bit visual the -z=32 path (builder `target.depth_bits = 32`: z x 0xffffff / 2, clear
  z x 0x7fffff80; no such visual is exposed today); the compare rule is an exact-chip item.
- **XP texture load (decision 3)**: the blocks once per texture state and submission, as the ICD sends them; the kernel
  verifier admits a block-less textured record only after a verified load in the same stream.
- **XP placement (decision 4)**: triangles at GL - 0.5 (y also - 2^-11), as the ICD; the XP chip model samples at
  integer positions.
- **Also**: XP GL_BLEND (RGBA, RGB, LUMINANCE) with the environment colour and GL_CLAMP, both programmed by the ICD;
  Blade textured RE lines and points and points up to 8 pixels from the ICD's records; textured Blade strips and
  glDrawElements strips/fans through the render-stage hook on both engines.

## Round 17g: XP textured lines/points, wide points and lines, BLEND on A/LA/I; the gpuhist round-24 merge (fx-tridentxp round 7, 2026-11-29)

Directive `docs/directives/fx-tridentxp.md` "Round 7" (lead decisions 1-4 and the remaining items). Grammar evidence:
`docs/design/trident-blade-3d-commands.md` "Round 7 admissions"; Mesa changes: `PATCHES.md` "Round 17g".

- **Merge (wt/gpuhist round 24, 34097bc51)**: the conflict markers in `config/release-sources.json`,
  `scripts/win32/glmodules.py`, `sdk/mesa-historical/target.py`, this file and `PATCHES.md` resolved keeping both sides.
  `ciukigl-trident.dll` now links no Expat code, as gpuhist round 22 made `ciukigl-s3v.dll` (the trident driver calls no
  `driParse*` function either; the same link-map proof runs for both modules; `release-sources.json` lists Expat for
  NetSurf only). `test_gpuhist.py test_trident_kernel_verifier` (gpuhist round 23) now links `trident_xp_verify.c`, which
  the unified owner's production verify provider calls.
- **Decision 1 (32-bit Z on the Blade)**: the vendor's Windows 2000 display driver `trid3d.dll` supplies the Blade ICD's
  pixel formats and offers 16-bit Z only (16 and 32 bpp): no 32-bit Z Blade visual. CiukiOS's 24-bit Z visual at 32 bpp
  uses the ICD's own `-z=24` path but is not in that driver's list (report §4).
- **Decisions 2-4**: no change (the module test's narrow pointer-overflow exemption stays; Blade wide points and XP
  GL_CLAMP with linear filtering stay as the vendor sends them; ledger items 30 and 28).
- **Admitted from the XP ICD's own records**: textured lines (stippled, wide, fogged, with Z and perspective W) and
  points; points up to 8 pixels as its grid of one-pixel points; BLEND on ALPHA as its MODULATE A8 record and on
  LUMINANCE_ALPHA/INTENSITY with its words where the alpha result is unobservable.
- **Corrected**: XP wide lines used the Blade ICD's offsets; they now follow the XP ICD's (x-major -(w >> 1), y-major
  -((w + 1) >> 1)).
- **Not programmed by either ICD (GL_INVALID_ENUM)**: GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT, GL_SEPARATE_SPECULAR_COLOR;
  Mesa's software path draws them.
- Kernel: `trident_xp_verify.c` admits texture on lines and points, the point grid (up to 64 points, the record's own
  format word) and the A8L8/I8 BLEND pairs. Ledger items 32-35.

## Round 17h: Trident on opengl32's 16-bit window list; the XP's second texture unit (fx-tridentxp round 8, 2026-11-29)

Directive `docs/directives/fx-tridentxp.md` "Round 8". Grammar evidence: `docs/design/trident-blade-3d-commands.md`
"Round 8 admissions"; Mesa changes: `PATCHES.md` "Round 17h".

- **Decision 1 (16-bit windows)**: `gl_module_window16` (`sdk/win32/opengl32/module.c`) names family 21. The Trident
  owner presents windows (`trident_3d_drm.c tri_present_window`) and its 16-bit buffers are R5G6B5 (upstream's
  `trident_dri.c` and `trident_context.c`). Until fx-gpuhist round 25's 5:6:5 -> 5:5:5 conversion is merged, the
  Trident `drm_open` refuses a 5:5:5 desktop for the lease and the window alike, QUERY included, before any marker,
  section or session: `trident_3d_query` now carries the desktop's green bits (`trident_dri_green_bits`, the native
  `fb_device.green_size`). `module.h`'s stale "Trident (17)" comment now says 21. Host evidence:
  `trident_adapter_test.c desktop_555_refused` (8500 and 9910, lease and window) and `mesa_q3gl16.inc` (family 21 on
  the list, 17-19 still off).
- **Decision 2 (GL_ARB_multitexture on the XP)**: the XP ICD's second texture unit, decoded from its own records
  (`mexts`, `texdef:`, `mtri`, `mprim:` captures): both units' blocks in one load, unit 1's combiner/format/filter/
  wrap/slot fields, the shared level slots, the second U/V pair (format bits 9-8, draw word bit 4), on triangles,
  strips, fans, lines (stippled, wide), points and the point grid. Builder `trident_xp.c`
  (`gpuhist_trident_xp_texture_blocks`, `gpuhist_trident_xp_unit_slots`), kernel verifier `trident_xp_verify.c`
  (the enables name exactly the units the stream's verified load set up), chip model (two GL stages), glue (two units on
  the XP only, both textures resident in the owner's heap). Mesa draws: unit 1 alone, units 2-7, DECAL on A/L/LA/I,
  REPLACE/BLEND on A8, unit 1 BLEND with a colour other than unit 0's (the ICD writes only unit 0's), and unit 1's
  GL_NEAREST-minify / GL_LINEAR-magnify pair (the ICD then sets minify-linear in both units). The Blade engine keeps one
  unit (its ICD offers no multitexture).
- **Correction**: the XP environment-colour encoding rounds ties to even as the ICD does (round 6 rounded them up).
- Ledger items 36-38.

## fx-gpuhist round 25: the Gallium adapter holds the window's frame object (lead decision 2)
**Upstream followed** (Linux v6.1.100, vendored under `third_party/linux-drm-6.1.100`):
`drivers/gpu/drm/drm_gem_framebuffer_helper.c` `drm_gem_fb_init_with_funcs` looks each handle up once at framebuffer creation
(`drm_gem_object_lookup`, which takes a reference; an unknown handle is `-ENOENT`, "Failed to lookup GEM object"), refuses an object
smaller than `(height - 1) * pitch + width * cpp + offset` with `-EINVAL`, and stores the objects in `fb->obj[]`; `drm_gem_fb_destroy`
drops them with `drm_gem_object_put`. A later `DRM_IOCTL_GEM_CLOSE` of the handle only removes the handle (`drm_gem.c`
`drm_gem_handle_delete`), so the object lives until the framebuffer goes. The X server's Present copy reads the pixmap it holds
(`present/present_execute.c` `present_execute_copy` -> `present/present.c` `present_copy_region`). The per-family copies follow the
family's own lookup, with the object taken directly: vmwgfx `vmw_user_bo_ref` (`vmwgfx_drv.h:1576`, the reference
`vmw_user_bo_lookup` would return), nouveau `nouveau_gem_ioctl_cpu_prep`'s body (`nouveau_gem.c:949-979`: `dma_resv_wait_timeout`
of the write fences for 30 s, `nouveau_bo_sync_for_cpu`) before the existing CPU access rule, i915 `i915_gem_object_get(to_intel_bo())`
where `i915_gem_object_lookup` stood, radeon `drm_gem_object_get` where `drm_gem_object_lookup` stood.

**Layer** (`linuxdrm/linuxdrm.h`, `map.c`; minimal, documented in the seam): `linuxdrm_bo_hold(file, handle, &obj)`
(`drm_gem_object_lookup` as one layer operation; `-ENOENT`, `-EIO` for a quarantined device or a lost owner),
`linuxdrm_bo_put(file, obj)` (`drm_gem_object_put` as one operation of the file's device, before the file's release; on a quarantined
device nothing is entered and the reference stays with the retained module, like every object of a quarantined module),
`linuxdrm_bo_size(obj)` and `linuxdrm_bo_vmap_object(file, obj, view)` (the kernel view of a held object, its own reference, released by
`linuxdrm_bo_vunmap`). The pointer is the Linux side's `struct drm_gem_object` (incomplete on the CiukiOS side, as `struct drm_file`
already is). `linuxdrm_stats.bo_holds_ciuki` (appended) counts the references held.

**Adapter.** PRESENT of a window client: shape and drawable checks as before, then `linuxdrm_bo_hold` and the `min_size` check of
`drm_gem_fb_init_with_funcs` (rows beyond the object: `-EINVAL`, the reference dropped); a refused record keeps the previous picture.
An accepted record drops the previous reference (`frame_drop`). The client's close (`ld_close`: CLOSE, the revoke's reap, the service's
teardown and the accelerator stop all reach it) drops the last reference right before `linuxdrm_close`; `frame_drop` forgets the
pointer first, so an unwound close that keeps the client cannot put it twice. `present_window_bo` gained a `struct drm_gem_object
*frame` argument (the record's handle is never resolved again); the reference stays the adapter's.

**The `-EAGAIN` repaint rule.** The desktop's exposure repaint (`R3D_WINDOW_REPAINT`) copies the last completed frame from the held
object. The X server never repaints from a client's buffer (an exposure gets the window's own pixels or an Expose event), so that
repaint is valid only while the object still holds the swapped frame. Kept: any request of the module after the record other than
`DRM_IOCTL_GEM_CLOSE` refuses the repaint until the next record (a GPU write into the object always needs a request: CS, execbuffer,
pwrite). Dropped: `DRM_IOCTL_GEM_CLOSE` (the object is held; the handle is no longer used) and MAP (a mapping changes nothing by
itself, and CPU writes through any mapping, new or old, are the client's own rendering into its frame, which Linux's Present copy also
shows as it finds it; the object cannot go away). Residual: a repaint may show CPU stores the client made after its swap without any
request (an unsynchronized map), limited to the client's own window.

**Ports** (object-based copy; the full-screen `present_bo` paths are unchanged):

| Family | `present_window_bo` | Object path |
| --- | --- | --- |
| i915 gen3 | `intel2d/i915_platform.c` | `i915_port_present_blt_rects(file, frame, ...)` (`present.c` `open_fn` opens the held object in the present client); GTT fallback `i915_port_present_gtt_object` (`device.c` `present_fn`) |
| NV30 | `nv2d/nouveau61_platform.c` | `reach_frame`: `nv61_cpu_reach_object` (GEM_CPU_PREP's wait and the pin on the object), `linuxdrm_bo_vmap_object`, rows checked against the view |
| R300 | `radeon2d/kms_owner.c` | `radeon_kms_present_rects(file, frame, ...)` (`radeon_kms/device.c` `present_call`) |
| SVGA | `vmwaresvga/vmwgfx_owner.c` | `vmw_port_present_rects(file, frame, ...)` (`vmwgfx/device.c` `do_present`) |

Each object-based entry refuses a NULL object with `-EINVAL`.

**Evidence** (host; measured in build/codex/r25/C-result.md): `linuxdrm_adapter_test.c` (real layer and test module behind `drm.c`: unknown handle `-ENOENT`, short object
`-EINVAL`, neither recorded; after GEM_CLOSE of the handle PRESENT_WINDOW and the repaint get the held object, a record through the
closed handle is refused and keeps it; a second frame frees the first; window close, revoke reap and a close with the handle open
each drop the reference exactly once, `bo_holds_ciuki` 0 and every object freed); `gallium_map_test.c` (the Gallium wire end to end:
the client unmaps and closes its handle after the swap, the repaint and PRESENT_WINDOW still copy its pixels, every screen pixel
compared, the second frame destroys the first); per port: `i915_port_test.c` (blitter copy from a held object whose handle was closed,
every byte compared), `gallium_i915_port_kernel.c` (GTT path of a held object), `vmwgfx_port_test.c` (BLIT_GMRFB_TO_SCREEN from the
held object after GEM_CLOSE, every pixel compared), `radeon_kms_cp_test.c` (CPU copy from the held object after GEM_CLOSE),
`nv2d_nv61_platform_test.c` and `vmwgfx_owner_test.c` (the owners pass the held object; references counted).

**Reference accounting (checked in round 25).** One reference is taken per accepted PRESENT (`linuxdrm_bo_hold`, the lookup's
reference, `bo_holds_ciuki` +1) and dropped once, by `frame_drop`, on the next accepted record or in `ld_close` (the close, the
revoke's reap, the service teardown). A record refused after the lookup (rows beyond the object) drops its own reference at once.
`linuxdrm_bo_put` on a quarantined device enters nothing, as for every object of a quarantined module. Each port takes its own
reference for the duration of a copy (i915 `i915_gem_object_get`, NV30 `drm_gem_object_get` inside `reach`, radeon
`drm_gem_object_get`, vmwgfx `vmw_user_bo_ref`) and releases it with the path it already had for the lookup's reference. The
X server's Present pixmap reference (xserver `present/present.c`) is not vendored; the Linux citations above are.

## fx-gpuhist round 25: the other lead decisions

**Decision 3 (SiS 300 and Unichrome on 16 bpp desktops).** Both 3D owners now qualify on R5G6B5 desktops as well as
XRGB8888, as Mesa 7.11.2 builds 16-bit visuals for them (`sis/sis_screen.c` `sisFillInModes(psp, bytesPerPixel * 8)`,
`unichrome/via_screen.c` `viaFillInModes`), and openchrome `via_dri.c` builds GLX visuals for 16 and 32 bpp only, so a
5:5:5 desktop stays refused. SiS colour pitch `ALIGNMENT(w * cpp, 4)` (`sis_alloc.c`), Unichrome colour pitch 32-byte
aligned (Mesa `via_context.c` `buffer_align`); `sis3d_mesa_transfer` maps row by row onto the padded pitch. opengl32
`gl_module_window16` lists families 3 and 5. Evidence and citations: `build/codex/r25/B-result.md` of the lane.

**Decision 4 (driver id 15).** The classic Mesa 7.11.2 i915 driver keeps `CM_I915_DRIVER_ID` 15 (fx-i915 round 2, the
older); the Voodoo Graphics/Voodoo2 board is family 22 (`voodoo_wire.h` `CM_VOODOO_FAMILY`, `sdk/voodoo/mesa/frontend.c`
`CMV_FAMILY`, opengl32 `GL_MODULE_FAMILY_VOODOO`), and opengl32 names the classic i915 `GL_MODULE_FAMILY_I915_CLASSIC`
15, which presents windows through the shared linuxdrm adapter (`gl_module_window16`).

**Decision 5 (5:6:5 frames on 5:5:5 desktops and back).** The kernel converts after the family's own present, in the
shared `drm.c` (`drm_present_convert`), with pixman 0.42.2's channel rule (`pixman-access.c` `convert_pixel`/
`convert_channel`); the round 24 window refusal at OPEN is gone (`docs/validation/fx-gpuhist-r25-16bit-convert.md`).
opengl32 no longer refuses a 5:5:5 full-screen lease for a 5:6:5 family (`present.c` `gl_mesa_lease`, the "format"
refusal of q3gl16 and its round 17 exception `gl_mesa_lease_555_family` removed): the family's DRM OPEN decides
whether its owner serves the mode, and the frame is converted after its present.

**Decision 7 (Unichrome pitch).** The refusal of a pitch that is not a multiple of 8 stays: openchrome 0.6.0
`via_exa_h2.c` `viaExaPrepareCopy_H2`/`viaExaPrepareSolid_H2` refuse `exaGetPixmapPitch() & 7`, and openchrome's screen
pitch is `ALIGN_TO(width * cpp, 16)` (`via_memmgr.c`, `via_driver.c`), so it never meets one; it is now checked at
qualification too (`uc3d_framebuffer_format`).

**Decision 8 (WineD3D on 16 bpp desktops).** opengl32's private `gl_caps_window` (WineD3D's
`WINED3DCAPS2_CANRENDERWINDOWED`) answers 1 on a 16 bpp DC for a family whose hardware renders windows at the desktop's
depth (`gl_mesa_window_16bit_family`, the same answer the window branch of `gl_mesa_lease` gives a windowed context),
as the Windows 98 drivers of these chips reported windowed rendering at 16 bpp.

**Addendum 2 (Mesa 6.5.3 null-base pointer arithmetic).** `main/api_validate.c:89` and `tnl/t_draw.c:289` of the
shared core are patched in the build copy as later Mesa does (Mesa 7.11.2 `api_validate.c:236-242`; Mesa 21.3.9
`main/draw.c:1174-1176` and `:1758-1764`); `third_party/mesa-6.5.3-historical/PATCHES.md` item 43.

**Found while testing addendum 2: the ViRGE state at the head of a stream.** The original s3v client writes its 3D
state block only when the primitive kind changes and flushes full DMA buffers and `glFlush`/`glFinish` without
re-emitting it, relying on the chip's 3D registers keeping their values; the kernel verifier judges each stream on its
own and refused every stream that began with a primitive (a second draw after a flush, any run longer than one 64 KiB
buffer, `glDrawElements` after a draw). The transport glue (`sdk/mesa-historical/s3v_transport.c`) now repeats the last
state block and the command record written after it in front of the first primitive of such a stream: the values the
chip holds, so rendering is unchanged and the verifier stays stateless (PATCHES.md item 44).

## Round 26 (2026-11-29, lead decisions of 10:51)

### Decision 1: the ViRGE edge rule follows what upstream sends and relies on

Mesa 6.5.3's s3v client places every vertex at `x = win.x * 2^20` and `y = drawable height - win.y` (integer,
truncated): `s3v_tritmp.h` `SET_VERT` for triangles and `SET_LINE_VERT` for lines. A primitive that reaches the right
edge of the drawable therefore has an edge at `x = width`, and one that reaches its bottom a Y START of `height`, one
column and one row past the surface. The client always sets `HW_CLIP_ON` in its command word (`s3v_context.c`,
`vmesa->CMD`) and binds CLIP_L_R/CLIP_T_B to the drawable, `0..w-1` by `0..h-1` (`s3v_state.c` `s3vUpdateClipping`,
written in every state block by `s3v_render.c`/`s3v_tris.c`). The X.Org DDX relies on the same registers
(xf86-video-s3virge 1.10.4 `s3v_accel.c`: whole-screen CLIP_L_R/CLIP_T_B, and `LEFT_EDGE_CLIPPING` of CPU-to-screen
transfers through `CLIP_L_R = (x + skipleft) << 16 | 0xffff`). DB019-B 19.4: CLIP_L_R bits 10-0 are the "pixel
position of the last pixel to be drawn", CLIP_T_B bits 10-0 the "line position of the last line to be drawn", effective
when CMD_SET bit 1 (HC) is set; 15.4.5.2: rendering starts "at the first scan line at or above the starting (bottom)
vertex". So upstream relies on the hardware clip, and `s3v_verify.c` now admits exactly that one column and row past
the surface for every triangle, textured triangle and line of a verified stream (every admitted stream has HC set and a
state block whose clip registers the verifier bound to the surface, the window's box inside the desktop's boxes, or a
rectangle of the client's own plane); anything further is refused as before. The standalone packet check without a
state block (`gpuhist_s3v_verify_triangle`) keeps the strict bound. Driver rule 1: the hardware is trusted, a real
fault is still contained by the owner. Exact-chip item: ledger note (11) of `display.s3.virge`
(`scripts/hwledger.py`). Tests: `gpuhist_s3v_3d_test.c` and `gpuhist_s3v_line_test.c` (one past admitted, two past
refused, for Y START, the major edge and the line ends).

### Decision 2 (ViRGE part): the conversion is the swap itself

The ViRGE renders ZRGB1555 only (DB019-B 19.4 3D DEST FORMAT 001) and its BitBLT moves 16-bit pixels unchanged (the 2D
CMD_SET has one DEST FORMAT for source and destination, 001 = "16 bits/pixel (RGB1555 or RGB565)"), so on a 5:6:5
screen the engine cannot convert. `s3v_3d_drm.c swap()` asks `drm_frame_conversion(fb, true)`; when a conversion is
needed it takes the rectangles from the kernel's own canonical swap packets (`gpuhist_s3v_3d_swap_stream`:
RWIDTH_HEIGHT, RSRC_XY, RDEST_XY, so the boxes, the window origin and the plane bound are exactly the BitBLT's), waits
for the engine (`stream_idle`, the bounded idle proof whose timeout ends the device), reads each row of the back plane
once through the kernel's CPU view (`s3virge_3d_transfer`, region BACK) and writes it converted to the screen
(`drm_convert_copy`, pixman's rule); the BitBLT is not issued and the screen is never read. This covers the leased
CONTROL swap (the screen from `fbdev_get`), PRESENT_PLANE and PRESENT_WINDOW (repaints included). Front-buffer 3D
drawing on a 5:6:5 screen is not converted (the 3D engine writes ZRGB1555 only): recorded in the ledger note.

### The kernel PRESENT_PLANE of the ViRGE (WineD3D D3D7)

DirectDraw's Flip reaches the module as `cm_device_present_plane`; it now sends `CIUKI_DRM_PRESENT_PLANE`
(`s3v_session.c gpuhist_s3v_wire_present_plane`) and the kernel driver has a `present_plane`: BACK is the kernel's swap
(the same request as `S3V_DRM_CMD_SWAP`, Mesa's `s3vSwapBuffers`), FRONT is the leased scanout and copies nothing; a
window's present stays PRESENT_WINDOW (`-EOPNOTSUPP`). Tests: `s3v_retained_test.c convert_frames` (the real frontend
over the real retained owner and the DMA-executing chip model), `s3v_module_test.c render/window` (the module through
the kernel model), and the WineD3D harness boundary `mesa_s3v_boundary.c` (`present_s3v`).

### The command record repeated after a flush

`s3v_module_test.c elements` now reaches the case round 25's `no_command` mutant survived: `glDepthFunc` changes the
command word through `s3vUpdateZMode` and `s3vDDUpdateHWState` writes it as a command record (CMDCHANGE) without
clearing `restore_primitive`, so after `cm_finish` the next triangle starts a stream with nothing in front of it; the
kernel model tracks the chip's command register (a state block's last word or a command record sets it, a primitive
reads it, the value persists across DMA buffers) and the test requires the command in effect at that triangle to be
the one after the record, not the state block's.

## fx-gpuhist round 26 (helper C): the conversion inside the Gallium and Riva 128 copies (lead decision 2)

Round 25 converted the screen in place after a family's copy; the lead moved the conversion into the copy
(`drm.h drm_frame_conversion` / `drm_convert_copy`): when the frame's 16-bit layout is not the desktop's the family waits
for its engine to finish the frame (the CPU read is not ordered like the engine copy was), reads the frame once through a
CPU view and writes the screen once; the screen is never read and no unconverted pixel reaches it. Upstream precedent: the
X server composites into the screen from a pixmap it first made idle for CPU access (xorg-server `exa/exa.c`
`ExaDoPrepareAccess` -> `exaWaitSync` -> the driver's `WaitMarker`, as `miext/shadow` and XAA's `Sync` before framebuffer
access), and Linux's own GEM CPU access waits first (`i915_gem_object_wait` in `i915_gem_gtt_pread`, `i915_gem.c`;
`nouveau_gem_ioctl_cpu_prep` -> `dma_resv_wait_timeout`, `nouveau_gem.c` l.949-979; `radeon_gem_wait_idle_ioctl` ->
`radeon_bo_wait`, `radeon_gem.c`; `vmw_user_bo_synccpu_grab` -> `ttm_bo_wait`, `vmwgfx_bo.c` l.544-577, all Linux v6.1.100
under `third_party/`).

**The adapter (one place for the four Gallium owners).** `adapter.h present_window_convert` (optional owner hook) is called
by `ld_present_window` instead of `present_window_bo` when `drm_frame_conversion(fb, false)` is not `DRM_CONVERT_NONE`
(the Gallium clients render R5G6B5); an owner without the hook refuses the present with `-EOPNOTSUPP` (nothing reaches the
screen). `linuxdrm_ciuki_convert_frame` is the shared body: the record's rectangles checked against its plane, the held
object's view (`linuxdrm_bo_vmap_object`, or the handle's `linuxdrm_bo_vmap` for a lease's PRESENT), the rows checked
against the object, `drm_convert_copy`, the view released. An owner's `present_bo` (the lease's PRESENT) converts the same
way from the screen's origin. Equal layouts keep `present_window_bo`/`present_bo` unchanged.

| Family | Wait before the CPU read (port's own) | CPU view of the frame | Screen write |
| --- | --- | --- | --- |
| NV30-NV4x (`nouveau61_platform.c`) | `GEM_CPU_PREP` (writers) + `nv61_cpu_reach_object` pin (already in `reach_frame`) | `linuxdrm_bo_vmap_object` | `drm_convert_copy` inside the presenter section |
| Radeon R3xx KMS (`kms_owner.c`) | new `radeon_kms_frame_prep`: `present_call`'s admission (linear, not the scanout, CPU-visible) and `writers_wait` with the lockup reset policy | `linuxdrm_ciuki_convert_frame` (`drm_gem_ttm_vmap`) | `h_enter` + `radeon_engine_idle`, then `drm_convert_copy` |
| SVGA II / vmwgfx (`vmwgfx_owner.c`) | new `vmw_port_frame_prep`: rows inside the object, then `ttm_bo_reserve` + `ttm_bo_wait` as `vmw_user_bo_synccpu_grab` | `linuxdrm_ciuki_convert_frame` (`drm_gem_ttm_vmap`) | `drm_convert_copy`, then new `vmw_port_update`: one `SVGA_CMD_UPDATE` per destination box (`vmwgfx_ldu.c vmw_kms_ldu_do_bo_dirty`), fenced and waited |
| i915 gen3 (`i915_platform.c`) | n/a | n/a | no hook: see below |

**i915 never has a mismatch.** The gen3 Gallium client renders R5G6B5 and the intel2d owner's 2D engine admits a 16 bpp
mode only as R5G6B5 (`engine.c intel_mode_valid`: red 5 at 11, green 6, blue 5), so `drm_frame_conversion` is
`DRM_CONVERT_NONE` for every desktop it presents on; its GEM objects have no `.vmap` either
(`i915_gem_object_funcs`, `gem/i915_gem_object.c` l.798). The owner registers no conversion hook and the adapter refuses a
mismatched window present rather than let the blitter copy it; `gallium_i915_port_kernel.c platform_open` asserts both
facts.

**Riva 128** (`nv3_3d_drm.c riva_present_window`, `driver.c riva128_3d_present_convert`): the frames are x1r5g5b5, so a
5:6:5 desktop converts 1555 -> 0565 (`drm_frame_conversion(fb, true)`). The engine is proved idle with the same barrier as
the client's glFinish (`gl3d_idle`: `engine.ops.sync`), the CPU reads the back plane once through the kernel's own view of
the leased VRAM (`gl3d_view`, as `riva128_3d_transfer`), the boxes' rectangles are `{box - origin, box}` exactly as the
engine blit's, and `drm_convert_copy` writes the screen; the verifier's boxes still apply (`riva128_3d_window_clip` runs
first) and the 2D objects are still given back. The lease client's swap is its own verified blit stream in the client's
module (no CPU copy of the kernel's), see the round 26 report.

**Residual cost, stated honestly.** The source plane is read by the CPU: from VRAM for a VRAM back buffer (NV30/Radeon/Riva
objects in VRAM, write-combined or uncached reads) and from guest memory for SVGA II; the screen is never read. A 2D engine
that converts layouts in a blit would avoid the source read; none of these chips' databooks/DDXs does for 16-bit formats,
and no new engine program was written.

## fx-gpuhist round 26: conversion inside the family's copy (helper A1: i810, Matrox, mach64, Rage 128, classic Radeon)

Lead decision 2. On a 5:5:5 desktop (`drm_frame_conversion(fb, false)` not `DRM_CONVERT_NONE`) the five families no longer
blit the RGB565 frame and no longer rely on a pass over the screen: PRESENT, PRESENT_PLANE and PRESENT_WINDOW (repaints and the
ASYNC flag included; no box stays the idle proof alone) wait for the engine, read the source plane once through the family's
CPU view and write the screen once through `drm_convert_copy`, with the rectangles the engine copy would have used and no
engine command. Waits and CPU views, per family: i810 `wait_low()` + `video_sync` and the aperture window
(`i8103d_owner.c convert_rects`); Matrox `matrox_engine_sync` and the owner's `memory.read` accessor staged by rows
(`matrox3d.c convert_rects`); mach64 `ops.sync` and `platform.linear` (`mesa_platform.c convert`); Rage 128 and the classic
Radeon the section's idle proof then `transport.memory` (whose platform implementation waits for the CP before every access),
staged by rows (`mesa_owner.c convert_rects`). Follows the X server's `ExaDoPrepareAccess -> exaWaitSync` before CPU access
(xorg-server 1.7.7 exa.c:338) and each DDX's WaitMarker. Equal layouts keep the engine copy unchanged. Sources, residual cost
(the plane is read by the CPU, the screen never) and open hardware items: `docs/validation/fx-gpuhist-r26-A1.md`.

## Round 27 (2026-11-29, lead decisions of 12:55)

**1. ViRGE scissored clears.** Upstream Mesa 6.5.3 `s3vDDClear` (`s3v_state.c`) clears through the 2D engine: its
`#if 1 /* soft (0)/hw (1)*/` branch is a Rectangle Fill per buffer (BitBLT packet 0xa4d4, ROP 0xF0, DB019-B 15.4.4.2), and it
computes the draw buffer's box `cx, cy, cw, ch` (the core's `_Xmin.._Ymax`, which include the GL scissor) without using it
("XXX FIX ME"). So a scissored clear is the verified fill too: the box becomes the fills' hardware clip (CLIP_L_R/CLIP_T_B,
19.4, inclusive), in the engine's top-down rows; the depth fill's rectangle is the box. The kernel verifier already bounds a
fill by its clip inside the client's own surface (`s3v_verify.c s3v_fill`), so nothing changes in the kernel. A colour-masked
clear stays on the CPU (the 2D fill has no write mask), and the harness keeps forbidding CPU clears. PATCHES.md item 47; test
`s3v_module_test.c render/front` (the exact box painted by the engine, no software span, an empty box writes nothing).

**The draw buffer.** WineD3D's D3D7 frames after a DirectDraw Flip are drawn on GL_FRONT. Upstream `s3vDDSetDrawBuffer`
stores the plane in `drawOffset`, which nothing reads; the engine's destination follows `EnabledFlags`, fixed at creation.
The engine now follows the draw buffer Mesa resolved, sending the pending stream first (upstream's commented-out
`FLUSH_BATCH`), because the verifier binds one surface per stream. PATCHES.md item 48; test `s3v_module_test.c contexts`.

**Round 26 addendum.** `s3v_gl.c` collects the drawable with its context (fx-tridentxp round 10's change in
`trident_gl.c`); `s3v_module_test.c contexts` (double, single, double, double after GL_FRONT) fails on the old loader (the
single-buffered context drew on GL_BACK). Riva's loader has no shared drawable: `riva_gl.c ciuki_utah_context_create`
makes a visual, context and window buffer per context.

**Failed presentations.** A refused PRESENT_PLANE/PRESENT_WINDOW fails that request only (`s3v_session.c presented`), as
`sdk/mesa/device.c` returns the exchange's error without recording a device error; the sticky error made every later GL
call (glGetError included) raise GL_INVALID_OPERATION and WineD3D's error drain never ended.

**2. Riva 128 under WineD3D, option A.** `sdk/utah-historical/riva_bufobj.c` gives the Mesa 3.2.1 core
GL_ARB_vertex_buffer_object in client memory, following Mesa 6.5.3's core (`bufferobj.c`, `varray.c update_array`,
`api_validate.c`) and Mesa 7.11.2's CheckArrayBounds; the pixel pack/unpack targets work too (Mesa 6.5.3 accepts them
whatever the extension flags) but GL_ARB/EXT_pixel_buffer_object are not advertised, since Mesa 3.2's `gl_GetTexImage`
rejects the GL 1.2 packed types WineD3D's `test_pbo_functionality` reads back (WineD3D would turn PBOs off after a GL error).
The context offers one texture unit (`ctx->Const.MaxTextureUnits = 1`, as Mesa 6.5.3's s3v and G200 mga contexts do; the nv
driver programs `Unit[0]` only). DirectDraw's Flip reaches `cm_device_present_plane`: BACK is the original swap
(RivaSwapBuffers) of the current context, FRONT nothing. Result in the WineD3D harness (i386 mode, overlay of round 26 with
`build/codex/r27/module_family_present_plane.patch`): D3D7, D3D8 and D3D9 PASS, no refusal, no violation.

**3. Rage 128.** The converting PRESENT writes `R128_LAST_FRAME_REG` after the copy, the two ring words that end the
original `r128_cce_dispatch_swap` (Linux v6.1 `r128_state.c` 519-530), with the value the BLIT path writes
(`rage128/mesa_drm.c r128_mesa_present_frame`). Test: `r128_window_present_test.c`.

**5. Depth 15 per upstream DDX.** xf86-video-sis 0.12.0 refuses depth 15 on SIS_300_VGA and SIS_315_VGA (`sis_driver.c`
4015-4037) and xf86-video-tdfx 1.5.0 accepts depths 8, 16 and 24 only (`tdfx_driver.c` 891-904): those two keep 5:6:5.
xf86-video-savage 2.3.9 offers depth 15 at 16 bpp (`savage_driver.c` 1121-1144; `SavageModeInit` CR67 0x20/0x30; XAA plane
mask 0x7FFF): `s3savage/platform.c platform_tuple` accepts the 32K-colour modes, publishes them as X1R5G5B5 and runs the DDX
at depth 15 (`ddx.c` `storage_bits`, `set_format`). Tests: `savage_ddx_test.c` (CR67 per depth, depth 15 included),
`savage_platform_test.c` (mode 0x131). The Savage 3D families' conversion paths (round 26) now run on a real desktop mode;
the colours and timing on a board are a ledger item.

## Round 28 (2026-11-29, lead decisions of 14:32)

**a. ViRGE D3D7: C, then A (B has no databook basis).** C: a SUBMIT the kernel refuses with -EINVAL (the verifier, before any
hardware write) fails that request only on the client side too, as the shared DRI1 core does on the kernel side since round
23 (Linux DRM's -EINVAL to the ioctl). `s3v_transport.c gpuhist_s3v_flush` drops the stream, refills the same staging buffer
and restates the 3D state at the head of the next stream; `s3v_session.c` counts it (`refused`) without making it the
session's sticky error, so glGetError, glFinish and the swap answer as before. A real fault (-EIO and the rest) still ends the
session. B: DB019-B 15.4.5.2 (p. 15-23) defines the triangle's horizontal direction only by "the location of the 02 side"
("rendering must be done from left to right ... must be specified as from right to left") and says nothing about a span whose
end precedes its start, so the verifier keeps refusing such a row. A: the client drops a triangle whose setup crosses its
edges (`s3v_tritmp.h` after `SET_XY(); SET_DIR();`, the same action as upstream's `if (dy02 == 0) return;` / `goto second`),
with `gpuhist_s3v_edges_cross`, the verifier's per-row rule on the same register integers (linear in the row, so the first
and last row of each part decide). It happens when SET_DIR's integer `dy01` hides the sub-scanline height between vertices 0
and 1: a sliver narrower than the setup's rounding. Because upstream's `s3vStartPrimitive` writes the state block before the
triangle function, a flush can now end a stream with a state block and no primitive: the verifier admits it (checked in full;
it draws nothing, since every verified CMD_SET has autoexecute on, DB019-B 15.4.3). PATCHES.md item 49; ledger note (13).
Tests: `s3v_module_test.c crossed` (the round 27 words refused by the real verifier and flagged by the client check, the same
words with L/R flipped accepted by both; a GL sliver dropped with no refusal and no GL error; a refused stream inside a frame
and inside a swap fails alone, the next stream draws), `gpuhist_s3v_line_test.c` (state-only streams admitted, truncated or
autoexecute-off state blocks refused).

**b. Riva 128 pixel buffer objects enabled.** Mesa 3.2's `gl_GetTexImage` checked its type with `gl_sizeof_type`, which knows
no GL 1.2 packed type; it now uses `gl_sizeof_packed_type` as later Mesa's `_mesa_GetTexImage`/`getteximage_error_check` do,
and refuses a packed type with a format of another component count with GL_INVALID_OPERATION as Mesa 3.2's own `readpix.c`
does. The pack path (`gl_pack_rgba_span`) already packed every packed type. GL_ARB_pixel_buffer_object and
GL_EXT_pixel_buffer_object are advertised (Mesa 7.11.2 `_mesa_enable_sw_extensions`). Test: `riva_module_test.c bufobj` 7b
replays WineD3D's `test_pbo_functionality` call for call (BGRA/8_8_8_8_REV upload from an unpack buffer, read back exact into
client memory and into a pack buffer).

**Sanitized WineD3D tier.** Run for both families (`--sanitize`). What it found, all fixed:
- Shared Mesa 6.5.3 core: `m_matrix.c` `mask |= (1<<31)` and the `ZERO`/`ONE` class macros, `imports.h` `DIFFERENT_SIGNS`
  (signed shifts into the sign bit; unsigned constants, Mesa 21.3.9's `signbit` form). PATCHES.md item 50.
- ViRGE: `SET_UVWD` shifting a base of -1 (item 51), and `s3vUploadTexLevel` reading Mesa's packed storage of WineD3D's sized
  formats as GLubyte components (ASan heap-buffer-overflow; `s3vChooseTextureFormat` returns the formats the upload reads, as
  r128 and mga do; item 52). Test `s3v_module_test.c texformats`.
- Utah/Mesa 3.2: `matrix.c` the same mask shift; `riva_tex.c RivaLoadTexels` reading the second texel of an even pair in a
  level one texel wide (WineD3D's 1x1 dummy texture; ASan heap-buffer-overflow). Utah PATCHES.md round 28; ledger Riva note
  (10). Test `riva_module_test.c bufobj` 7c.
- Harness (overlay patch `build/codex/r28/sanitized_i386_link.patch`, for after fx-i740's harness): this host's clang ships no
  i386 `libclang_rt.asan` `.syms` list, so the driver links i386 ASan programs with `--export-dynamic`, which kept Wine's unused
  `DllMain` entries alive; `-Wl,--no-export-dynamic` on that link. Wine's `LIST_FOR_EACH_ENTRY` forms the container of the list
  head, misaligned on i386 under Wine's MSVC 8-byte alignment of 64-bit types: `-fno-sanitize=alignment` for the Wine objects
  of the i386 tier only (opengl32, gdi32, the module and the kernel units keep the check).

## Round 17i: Trident on 5:5:5 desktops, unit 1's filter pair and unit 1 alone (fx-tridentxp round 9, 2026-11-29)

Directive `docs/directives/fx-tridentxp.md` "Round 9". The branch carries fx-gpuhist round 25 (5872aace1, merged by the
lead; the conflicts in this file, `PATCHES.md`, `sdk/win32/opengl32/module.[ch]` and `tests/host/mesa_q3gl16.inc` were
resolved keeping both sides: gpuhist's families 3, 5 and 15 and the Voodoo's renumbering to 22, and the Trident's 21).
Grammar evidence: `docs/design/trident-blade-3d-commands.md` "Round 9 admissions"; Mesa changes: `PATCHES.md` "Round 17i".

- **Decision 1 (5:5:5 desktops)**: round 8's refusal in `trident_3d_drm.c drm_open` is gone (a 16-bit layout other
  than 5:6:5 or 5:5:5 is still refused; the Trident DDX sets no other). The 3D planes stay R5G6B5 (upstream
  `trident_dri.c`, `trident_context.c`). The kernel converts what it copies onto the screen with fx-gpuhist round
  25's shared rule (`drm.c drm_present_convert`, pixman 0.42.2 `convert_pixel`): a window's PRESENT_WINDOW through
  drm.c (`drm_present_window`, the boxes after `tri_present_window`), and the lease's CONTROL SWAP (which drm.c does not
  see) in the Trident frontend's `swap()` right after the back-plane copy, refused with -EOPNOTSUPP if the desktop is
  no longer the 5:5:5 mode the session opened on. The QUERY/OPEN reply sets `TRIDENT_DRM_INFO_FRONT_X1R5G5B5`
  (aperture_pitch bit 16, above the two staging indices; `trident_3d_drm.h`, client `trident_wire.h`), so the client
  knows its screen plane holds 5:5:5 pixels: `trident_span.c` stores and loads the front plane as X1R5G5B5 with the
  same channel rule, front-buffer draws (`glDrawBuffer(GL_FRONT)`, single-buffered lease contexts) go to Mesa's
  software path, the engines' clear leaves the front plane to `_swrast_Clear`, and the CPU swap converts as the kernel
  does. The engine never writes the 5:5:5 plane. opengl32 already admits the lease (fx-gpuhist round 25 removed
  `gl_mesa_lease`'s "format" refusal) and `gl_module_window16` keeps family 21. Host evidence:
  `trident_adapter_test.c desktop_555` (8500, 9910: QUERY/OPEN flag; the lease swap converts every pixel of a 640x480
  pattern exactly as pixman, the 5:6:5 lease copies only, a layout change under the lease is refused; a window's two
  boxes at odd x and width are converted through `drm_present_window` and nothing outside them),
  `trident_module_test.c` `x555-blade`, `x555-xp`, `x555-xp9910`, `x555-window-blade`, `x555-window-xp` (the Mesa
  client end to end at 15 bpp: hardware frames, a 6-bit green that keeps its top five bits, GL_FRONT draws and clears
  with no stream, glReadPixels of the front, a single-buffered context, the window present).
- **Decision 2 (unit 1's GL_NEAREST/GL_LINEAR pair)**: sent with the vendor's words (minify-linear in both units),
  exact-chip item 28 / ledger 37. Module test: the pair now loads both units' blocks (`r8-xp32`, `r8-xp16`).
- **Decision 3 (unit 1 alone)**: the XP ICD's first stage with unit 1's texture, coordinates and own environment
  colour (new captures, 17 loads and 15 records identical to the builder). Upstream's `tridentChooseVertexState`
  emitted no coordinates for it; the build copy follows Mesa 6.5.3's mga driver (TEX0 slot, `tmu_source[0] = 1`).
  Module test: unit 1 alone MODULATE (quad) and BLEND with a colour other than unit 0's (strip) on the hardware,
  0x2c04 bits 10-8 = 0x5.
- **Decision 4 (sanitizer exemption)**: `test_trident_module.py` builds the shared core with the full sanitizers;
  gpuhist's `PATCHES.md` item 43 removed the NULL + offset arithmetic that round 6 had exempted.
- Ledger items 39 and 40; design record exact-chip items 30 and 31.
- Found while testing (not changed): the X-less loader keeps one DRI drawable per device, and Mesa 6.5.3 keeps the
  draw-buffer mask in the framebuffer, so a context made current after another context on the same device inherits
  that context's last `glDrawBuffer` (a single-buffered context after a double-buffered one draws into the back plane).

## Round 17j: successive contexts on one Trident device, and the front buffer of a window (fx-tridentxp round 10, 2026-11-29)

Directive `docs/directives/fx-tridentxp.md` "Round 10". Decision 1 (conversion timing) keeps the shared
`drm_present_convert` (no change). Mesa changes: `PATCHES.md` "Round 17j" (CiukiOS loader code only, no upstream edit).

- **The loader's drawable (decision 2).** Round 9's finding, verified in the sources: Mesa 6.5.3 keeps the visual and
  the draw/read buffer state (`ColorDrawBuffer`, `_ColorDrawBufferMask`, `ColorReadBuffer`) in the framebuffer
  (`main/buffers.c set_color_output`, `_mesa_ReadBuffer`), which the driver's `CreateBuffer` makes with the modes of the
  first context bound to the drawable (`drivers/dri/common/dri_util.c DoBindContext`), and `main/context.c
  _mesa_make_current` re-applies neither on a later bind. The X-less loader (`trident_gl.c`) has one drawable per
  device that outlived its context, so: (a) a context made current after another on the same device drew where the
  earlier one had left `glDrawBuffer` (a single-buffered context after a double-buffered one drew into the back plane;
  a double-buffered one after a `glDrawBuffer(GL_FRONT)` drew on the front); (b) a double-buffered context after a
  single-buffered one met a single-buffered framebuffer, which `check_compatible` refuses (`_mesa_make_current`
  returns with a warning and no context current). Mesa 7 fixed (a) in the core (Mesa 7.11.2 `main/context.c:1458-1465`
  calls `_mesa_update_draw_buffers`, in this tree under `third_party/mesa-7.11.2`), which leaves (b). The fix follows
  the X model instead, which settles both: a GL window has one visual, and a new window is a new drawable. The loader's
  `windowExists` answers no while the device's context is destroyed, so upstream's own collection of destroyed
  windows' drawables (`driDestroyContext` -> `__driGarbageCollectDrawables` -> `driDestroyDrawable` ->
  `tridentDestroyBuffer`) frees the drawable with its context, and the next context's first bind creates it with that
  context's modes (`DoBindContext` -> `driCreateNewDrawable`). One context per device exists at a time
  (`gpuhist_trident_gl_create`), so a re-bind of the same context finds its own state. Host evidence:
  `trident_module_test.c` `ctx-{blade,xp}{15,16,32}` (double, single, double and double buffered contexts on one
  device: the single-buffered picture on the front plane without a swap, `GL_DRAW_BUFFER`/`GL_READ_BUFFER` GL_FRONT;
  the double-buffered one after it bound and swapping; the last one on GL_BACK after one that left GL_FRONT). Before the
  change every one of them failed at the single-buffered context. Round 9's 5:5:5 single-buffered case no longer needs
  a device of its own (`x555-*`).
- **Front-buffer drawing in a window (lead request).** As the Riva 128 (gpuhist round 22, "Riva 128 windowed contexts"):
  a window's front plane is the screen, which the client may neither draw on nor read, and the session has one picture
  per window, its back plane, which `tri_present_window` copies into the desktop's boxes. The loader now gives the
  driver the back plane's offset as its front offset in a windowed session (`trident_gl.c`, `TRIDENTDRIRec.frontOffset`),
  so a single-buffered window context, `glDrawBuffer(GL_FRONT)` and `glReadBuffer(GL_FRONT)` work on the picture the
  next present shows, on the engine; opengl32 presents a front-buffer `glFlush`/`glFinish` and a single-buffered
  SwapBuffers through the same PRESENT_WINDOW (`mesa.c gl_mesa_dispatch`, `gl_mesa_present`; unchanged). The
  single-buffered window refusal of `gpuhist_trident_gl_create` is gone, and on a 5:5:5 desktop the window's front buffer
  is the R5G6B5 back plane, so round 9's X1R5G5B5 front rule applies to a lease only (the present converts the window's
  boxes as it converts every frame). The kernel is unchanged: the colour surface is the client's own back plane, which
  the verifier already admits, and the client library still never transfers the screen plane of a window. What this is
  not (as for the Riva 128): a double-buffered window that draws the front buffer after a swap draws onto the plane its
  next frame will clear, and a Windows 98 ICD drew the window's real front buffer with the cliprects, which needs the
  window's screen position that round 20 decision 1 keeps from the client. Host evidence: `trident_module_test.c`
  `ctxw-{blade,xp}{15,16,32}` (in a window: nothing on the screen before the present, the front picture in the box after
  it, `glReadPixels` of the front reads it, the engine draws it at 15 bpp too, nothing outside the box) and `window`,
  `x555-window-*` (single-buffered window contexts served); `trident_wgl_test.c` (new, opengl32's own sources over the
  module and the kernel model, now shared as `tests/host/trident_kernel_model.h`): `window-blade16`, `window-xp15`,
  `window-xp32` (a double-buffered window's `glDrawBuffer(GL_FRONT)` + `glFlush` shown in the box by PRESENT_WINDOW; at
  16 and 15 bpp a single-buffered window context on the hardware, its `glFlush` and SwapBuffers shown).
- **Found while testing (not changed).** gdi32's system pixel formats (`sdk/win32/gdi32/pixelformat.c`) offer single
  buffering with a 16-bit Z only, and `gpuhist_trident_gl_create` refuses a Z depth other than the layout's (24 at
  32 bpp), so a 32-bit single-buffered WGL context (and a 32-bit format 1, Z16) stays on the software provider; the
  module-level 32-bit cases pass the layout's depth. The ViRGE loader (`s3v_gl.c`, fx-gpuhist) has the same one
  drawable per device as the Trident's had before this round.

## Round 17k: 32 bpp WGL requests with a 16-bit depth buffer (fx-tridentxp round 11, 2026-11-29)

Directive `docs/directives/fx-tridentxp.md` "Round 11". Decision 1 (the ViRGE loader's one-drawable pattern) goes to
fx-gpuhist; `s3v_gl.c` is untouched. Mesa changes: `PATCHES.md` "Round 17k" (CiukiOS loader code only).

- **Decision 2.** gdi32's system pixel formats (`sdk/win32/gdi32/pixelformat.c`) pair XRGB8888 with Z16 in format 1
  (double buffered) and format 3 (single buffered, the only 32-bit single-buffered format); the Trident 32 bpp layout
  has a 24-bit depth buffer (`trident_3d_drm.c`: depth bits follow the colour depth), and `gpuhist_trident_gl_create`
  refused any other depth, so such contexts went to the software provider (round 17j, "Found while testing"). In the
  Trident module only, a 16-bit depth request on a 32 bpp layout now gets the 24-bit buffer: the Mesa visual says 24
  (`GL_DEPTH_BITS` 24, the driver's 24-bit path), at least the precision asked. GLX treats a depth size as a minimum
  (GLX 1.3 specification, sec. 3.3.3, Table 3.4, `GLX_DEPTH_SIZE` "Minimum"), and gdi32's `ChoosePixelFormat` already
  ranks sufficient precision first. The pixel format still describes Z16 (`DescribePixelFormat`), and opengl32's
  shared code is unchanged: `w32_gl_caps_format` (Wine's capability query) still compares the format's depth with the
  kernel's and so does not report format 1/3 as accelerated at 32 bpp (a shared opengl32 decision, not taken here).
  For reference, the vendor's own Blade formats at 32 bpp name Z16 (`trid3d.dll DrvDescribePixelFormat`, the "Round 7
  admissions" table in `trident-blade-3d-commands.md`); CiukiOS's layout has no 16-bit Z plane at 32 bpp, so the 24-bit path is the
  one the hardware session offers. A 24-bit request on a 16 bpp layout and a 32-bit request on a 32 bpp layout stay
  refused. Host evidence: `trident_module_test.c` `z16-{blade,xp}32` (lease) and `z16w-{blade,xp}32` (window): on the
  device's own Z16 request (`cm_device_context`) double then single buffered, and on a display naming Z16
  (`cm_create`) single then double buffered, each with `GL_DEPTH_BITS` 24 and a Z test whose nearer triangle wins in
  both drawing orders, on the engine; `trident_wgl_test.c` `window-xp32` and the new `window-blade32`: through
  opengl32's own sources a double-buffered format-1 window context and the single-buffered format-3 one are served by
  the hardware (no software provider, no module refusal), with `GL_DEPTH_BITS` 24 and the Z test shown in the window's
  box. Two mutants of the change (mapping removed; Z16 accepted with a 16-bit visual) are killed by these scenarios.

<!-- fx-gpumerge round 4 (2026-11-30): the sections below, from "Round 17: Intel i740" to "Round 25", are the
fx-i740 lane's (rounds 1-9), appended after the gpuhist and Trident sections; their round numbers are the i740
lane's own sequence and do not refer to the gpuhist rounds of the same number above. -->

## Round 17: Intel i740 (2026-11-28)

Directive `fx-i740`: research the i740 again, wider; port a complete renderer if one exists, otherwise complete it in
Mesa 6.5.3 from the documented command grammar. Result: **no public source or document defines the i740 3D
instruction encoding, so no renderer, verifier or owner was written.** The renderer is not substituted by the i810's
(the encodings are shown to differ below) and no command word is invented; a guessed word on a bus-mastering chip
with a DMA instruction FIFO is not an "exact-chip item", it is an unverifiable write to hardware.

### Sources read (new in this round are marked *)

| Source | Identity | What it defines |
| --- | --- | --- |
| *Intel740 Software Developer's Manual, order 290617-001, February 1998 ([pldworld copy](http://www.pldworld.com/_hdl/1/erc.msstate.edu/www/~reese/EE4993/data_sheets/intel740_pgmrman.pdf)) | 124 pages, SHA-256 `215d67c86850af74d1b1ab7f3ee3cd1be73969d6c11dd489c9c3e0235e1382d9` | Readable now (the earlier rounds could not fetch -003). It is an API/performance manual: chapter 2 hardware capabilities, chapter 3 OpenGL MCD/Direct3D/DirectDraw capability tables and the `ExtEscape` interface, chapter 4 performance. No register, instruction or vertex word appears (searched for opcode/dword/instruction/MMIO/ring/batch). Encoding-adjacent facts: textures only from AGP memory, 16-bit Z or 5-bit destination alpha in the Z buffer, 15/16-bit render buffer, "24 DWords/triangle (96 bytes)" as a planning figure |
| Intel740 Datasheet 290618-002, April 1998 ([vgamuseum](https://www.vgamuseum.info/images/doc/intel/i740.pdf)) | 94 pages, `27320ef5...4c7c` | Section 3: "the register/instruction interface is transparent at the API level and thus, beyond the scope of this document". Section 4.1: 3D/2D instruction processing, HP/LP/DMA instruction FIFOs, batch buffers in AGP memory chained by a batch-buffer instruction, 3D state and 3D draw instructions - names, not words |
| *Hardware Specification Update 290622-002, July 1998 ([mirror](https://shot.org/mirrors/misc/mindcandydvd.com/pub/drivers/Intel/i740/29062202.pdf)) | 20 pages, `4f2784ab...ad1a` | Errata (video capture, flip completion polled through a "Front Buffer Info Packet command", monochrome BLT lock-up); no encodings |
| *Software Specification Update, September 1998 ([mirror](https://shot.org/mirrors/misc/mindcandydvd.com/pub/drivers/Intel/i740/swsu.pdf)) | 26 pages, `26104735...4a543a` | Driver-level errata; no encodings |
| xf86-video-i740 1.3.6, vendored (`third_party/xf86-video-i740-1.3.6`) and [X.Org 7.5 manual](https://xorg.freedesktop.org/archive/X11R7.5/doc/i740.html) | tag 1.3.6, commit `4ec050e2...` | `i740_reg.h` defines `LP_FIFO 0x1000`, `HP_FIFO 0x2000`, `COMPARS 0x3038` (3D/2D/state/palette-stipple disable bits), the interrupt bits (`INST_PARSER_ERROR`, `THREE_D_PIPE_FLUSHED`), the 2D BLT registers, and exactly one instruction client: `CLIENT_2D 0x60000000` with a 12-dword packet (`0x6000000A` header, `i740_accel.c`). No DRI module, no 3D symbol. The man page documents 2D acceleration only |
| *[Linux v6.12 `drivers/video/fbdev/i740fb.c`](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/video/fbdev/i740fb.c) | 33839 bytes | Mode setting only; no instruction FIFO use |
| *[DRI Intel status](https://dri.freedesktop.org/wiki/Intel/) and the [xorg list thread of 2004-07-13](https://lists.freedesktop.org/archives/xorg/2004-July/001636.html) | read in full | "i740 ... Software Developer's Manual (290617) ... is not posted anywhere"; the 740 "appears to be the i810 minus multitexturing"; "the register locations aren't the same ... I strongly suspect a 740 DRI driver could be done from the public 810 docs" - speculation, with no source behind it |
| Mesa 6.5.3 original archive (vendored) and Mesa 7.11.2 (vendored) | archive identity checked by `test_gpuhist` | No `drivers/dri/i740`; `i810_reg.h` line 32 credits only "the i740 driver", i.e. the 2D DDX |
| Utah-GLX Debian 2001 snapshot (vendored) | | `servGL/hwglx` has common, i810, mach64, mga, nv, s3savage, s3virge, sis6326; no i740 |
| [86Box `src/video`](https://api.github.com/repos/86Box/86Box/contents/src/video) listing | read | No i740 3D model; emulators were also searched for a 3D path |
| [vgamuseum](https://www.vgamuseum.info/), [datasheetarchive](https://www.datasheetarchive.com/Intel740-datasheet.html), [archive.org search](https://archive.org/advancedsearch.php?q=i740+OR+intel740&rows=50&output=json), [bitsavers `Intel740/`](https://bitsavers.org/components/intel/Intel740/) (HTTP 403), [x.org/docs/intel](https://www.x.org/docs/intel/) | read or probed | Only the four Intel documents above and driver CD images; no programmer's reference. The Intel BYT/gen volumes on x.org are later generations |

### Why the i810 grammar is not the i740 grammar

`i740_accel.c` programs the 2D engine with a 12-dword packet whose header is `0x6000000A` (client 3 in bits
31:29, count 10). The i810 (Mesa `i810_reg.h`, Linux `i810_accel.c`) uses client 2 packets of 4-7 dwords for
2D (`COLOR_BLT_CMD = (2<<29)|(0x40<<22)|3`) and client 3 for 3D state (`STATE3D_*`). The i740's client 3 is
its 2D client, so the two instruction sets use different client numbers and different packet layouts, which is
what the cited posts mean by "register locations aren't the same". Whether the i740's 3D client is client 2,
whether its state/vertex words resemble the i810's, how the batch chain terminates and how the front/back
buffer is declared are all unknown. `tests/host/test_i740_3d_sources.py` pins these observations on the
vendored bytes and fails if a vendored source ever defines an i740 3D instruction, which would reopen the lane.

### Decisions and status

1. The i740 stays on its native 2D path (`i740/driver.c`, LP_FIFO) and on the software GL; `R3D_NOT_IMPLEMENTED`
   remains the truthful descriptor. No Mesa driver, kernel grammar, owner, WGL registration or chip model was
   added: each would be fiction without the encoding.
2. The hardware-support ledger entry `display.intel.i740` now records the gap and the documents the owner would
   have to supply (below).
3. Options that need the owner (this is why the lane is **not** `LANE COMPLETE`):
   (a) a copy of an Intel740 programmer's/instruction-set reference (not the 290617 API manual; Intel never
   posted it, order number unknown); (b) authorisation to derive the grammar from Intel's publicly distributed
   i740 Windows drivers (the `pv3_2w.exe` family on the mirror above) by disassembly - a reverse-engineering
   decision with a large effort, after which the work becomes the Mesa 6.5.3 renderer described in the
   directive; (c) a physical i740 board and permission for probing under a unique-owner session (risky: an
   unverified instruction can hang the chip, and the bus-mastering DMA FIFO is a system-memory hazard).
4. If a grammar arrives, the shape to follow is the Riva 128 one (Round 14-16): verifier of the owned ranges
   and complete records, executor with the idle proof, retained session with revoke and 2D hand-back through the
   existing `i740` 2D owner (the LP_FIFO owner already proves idle with the indexed PIO status), a DRM-style
   frontend for private driver id 17 (next free), and the chip model beside the existing
   `tests/host/i740_ddx_model.h`. The manual's capability tables (chapter 3) already fix the state set the Mesa
   driver must expose: single texture unit, perspective-correct bilinear/mipmapped textures from AGP memory,
   fog, specular, alpha blend/test, stipple, Z buffer, back-face culling.

Full SHA-256 of the four retrieved Intel documents (not vendored: Intel copyright, retrieval pins only):

```
215d67c86850af74d1b1ab7f3ee3cd1be73969d6c11dd489c9c3e0235e1382d9  290617-001 Software Developer's Manual (124 p.)
27320ef524ec02c874a782c60d6eaf8f5cf048021427d3b6ba0e06c784144c7c  290618-002 Datasheet (94 p.)
4f2784abf3ebe44e31b6ce0595fe8179b2ba54a43ccd34d9f65e8f432100ad1a  290622-002 Hardware Specification Update (20 p.)
26104735bf897d6b1cea1c295ad889b492811582bf6f40d7de7771f094aa543a  Software Specification Update, September 1998 (26 p.)
```

## Round 18: Intel i740 grammar from the vendor driver (fx-i740 round 2, 2026-11-28)

Owner decision 2026-11-28 (lead option (b)): derive the Intel740 3D grammar from Intel's public Windows
98 driver for interoperability (EU Directive 2009/24/EC art. 6; Italian Law 633/1941 art. 64-quater).
The specification, its evidence and the exact-chip items are in `docs/design/i740-3d-commands.md`;
this section records the decisions.

1. **Input.** Intel740 PV4.0 for Windows 95/98 (`PV40_9x.exe`, 1999-06-14, SHA-256
   `e11e14f7...a3b22`) from the shot.org mirror of Intel's driver archive, kept only in the ignored
   `build/downloads/i740-vendor/`; PV3.2 and PV2.1 were retrieved for cross-checks. The owner's driver
   pack has no i740 driver. The OpenGL ICD (`gfxglicd.dll`) delegates every instruction to the raster
   layer `gfxgldev.dll`, which receives DMA buffers from the DirectDraw HAL (`gfxdd32.dll`) through
   eight `__glDrv*` exports.
2. **Method.** A host i386 PE loader (`tests/host/i740_vendor/`) runs the ICD and raster layer with
   Windows 98 shims and a recorder in place of `gfxdd32.dll`, then drives GL scenes through the ICD
   dispatch table; static disassembly of all three DLLs confirms the transport (batch chaining, LP FIFO
   kick, fence store) and the field encodings. Notable shim facts: the raster layer takes the Win16 lock
   through KERNEL32 ordinals 93/97/98, the ICD reads CR0/CR4 for MMX/SSE detection, generates vertex
   code into heap memory, sizes its drawable only after its window hook sees `WM_WINDOWPOSCHANGED`, and
   needs working DIB sections for the first resize.
3. **Result.** Instruction clients 0 (triangle/line lists of D3DTLVERTEX vertices), 1 (39 state
   registers with D3D-numbered values, records 80 texture, 81 colour buffer, 83 Z buffer, 84 fog
   colour), 2 (stipple, palette), 3 (the XFree86 2D packet, used for clears), 4 (flush, store, batch)
   and 5 (no-op). Textures are tiled in 8-byte column strips with a 32-row minimum and tall images
   transposed. **Every buffer the vendor driver produced for 26 scenes passes the CiukiOS verifier**
   (`tests/host/test_i740_3d.py`, skipped when the archive is absent).
4. **Kernel side** (`src/kernel/drivers/video/i740/`): `i740_3d_verify` (owned surfaces only, the
   colour/Z records must equal the owner's, texture levels inside the granted AGP range, register
   values limited to the observed sets, no client parser instructions except the flush, 2D packets
   limited to surface fills and the back-to-front copy), `i740_3d_exec` (LP_FIFO with the XFree86
   `WAIT_LP_FIFO` rule, deadline, idle proof), `i740_3d_owner` (plan, generation, default-state
   prologue before the first stream, revoke, 2D hand-back, close). Not yet registered in the Intel
   module nor wired into `owner.c`.
5. **Host evidence.** Chip model `tests/host/i740_3d_model.h` renders the first triangle and a feature
   scene (clear, Z, blend, ARGB4444 texture, fog, stipple, line, swap); a 5959-mutant sweep finds no
   accepted mutant that touches memory outside the owned surfaces or the texture range.
6. **Not done in this round:** the Mesa 6.5.3 renderer (only its encoder, `sdk/mesa-historical/i740/
   i740_hw.h`), the owner wiring and DRM frontend (private driver id 19), the WGL registration. The
   ledger keeps OpenGL `absent`.

## Round 19: Intel i740 execution, owner wiring, DRM id 19 and WGL (fx-i740 round 3, 2026-11-28)

Lead decisions of round 3 (driver rule 2: copy the working sequence): (1) 3D commands reach the chip
from kernel-built batch buffers as Intel's driver sends them; (2) textures in AGP memory taken from
agpgart, and on PCI boards whatever Intel's driver does; (3) the probe-only sanitizer exceptions for
three unmodified Mesa 6.5.3 units are accepted; (4) the vendor archives stay ignored.

1. **Where Intel's driver puts its batch buffers.** `gfxdd32.dll` takes 128 KiB blocks from GFX.vxd
   (`DeviceIoControl` 0x0A) and carves 8 KiB buffers from them; GFX.vxd's only contiguous allocation
   is `_PageAllocate(PG_SYS, PAGEZEROINIT|PAGEUSEALIGN|PAGECONTIG|PAGEFIXED, maxPhys 4 GiB)`: fixed
   contiguous system pages fetched by physical address, not AGP memory. CiukiOS does the same:
   one 128 KiB run of pinned contiguous pages plus a fence page (evidence and addresses:
   `docs/design/i740-3d-commands.md`, "Transport").
2. **PCI boards.** Every Intel package (PV1.5 to PV4.0, NT 4.0, Windows 2000) binds only 8086:7800;
   the 00d1 boards relied on their vendor's PCI-to-AGP bridge with on-card texture memory (MPR
   1998-02-16; vintage3d). agpgart has no driver for that bridge and no public document describes it:
   a 00d1 session gets no texture range and textured state falls back to software (decision listed
   in the report; ledger exact-chip item 2).
3. **Kernel** (`INTEL.CKM`): `i740_3d_exec` builds the vendor's chain (tail: NOP to an odd count, NOP,
   `0x80020000|(q-1)`, next address; last buffer: flush, store-dword fence, pad), publishes it with
   `wbinvd`, kicks it through `LP_FIFO`, waits for the fence and the DDX idle proof; the verifier caps
   one instruction at 2044 dwords. `owner.c` wires the session as Riva 128's `driver.c`: durable
   marker `i740-3d` (`display_attempt_marker`), presenter section, planes above
   `i740_port_offscreen_end` (new shared `xddx_fbman_end`), batch pages, AGP range (bring-up with the
   i740 as requester, AGP 1x, `display3d.cfg` agp switch), MMIO through the platform's lease-checked
   register transport, 2D yield in fill/copy/pattern/sync, stop, `attempt_retire`, module release
   guard, `render3d_family` `R3D_UNQUALIFIED` with its backend. `i740_3d_drm.c` is the DRM frontend
   (private driver id 19): QUERY/OPEN, CONTROL SUBMIT/IDLE, UPLOAD/READ of the planes (packed rows)
   and of `CIUKI_DRM_AGP_TEXTURE`, PRESENT and PRESENT_PLANE, CLOSE, stop.
4. **Renderer binding** (`sdk/mesa-historical/i740`): `i740_dri.c` (cm_driver 19 on
   `sdk/mesa/device.c`, transport, CPU spans over the device's RAM aperture), `i740_module.c` (the
   `cm_*` boundary over Mesa 6.5.3), `build_pe` producing `ciukigl-i740.dll` with the Gallium PE
   profile (imports msvcrt/kernel32 only, exports the 26 boundary functions).
5. **WGL and image.** `sdk/win32/opengl32/module.{h,c}`: `GL_MODULE_FAMILY_I740` 19 names
   `ciukigl-i740.dll` (selected like a Gallium family through `reselect()`); `scripts/win32/i740.py`
   builds it in `make apps` and `scripts/build_image.py` stages `C:\WINDOWS\SYSTEM\CIUKIGL-I740.DLL`;
   the release inventory lists the DLL under Mesa 6.5.3 (its notices were already staged).
   (fx-gpumerge round 4: `scripts/win32/glmodules.py` builds and stages it with every other family's GL module;
   `scripts/win32/i740.py` was folded into it.)
6. **Host evidence.** `tests/host/i740_3d_test.c` (batch chains checked by a fake chip: lengths,
   alignment, tails, fence; worst-case packing; the 5959-mutant sweep); `test_i740_ddx.py`
   `test_owner_3d` (the production owner on the real XFree86 DDX register model with the real
   drm.c/render3d.c: QUERY/OPEN, AGP upload, a stream through prologue, batch chain and the 3D chip
   model with the expected pixels, refusal, IDLE, packed-row transfers, PRESENT_PLANE, the 2D yield,
   CLOSE, stop, a hung fence quarantining the device); `i740_mesa_probe` loader phase (GL through
   cm_* -> cm_driver 19 -> device.c -> the DRM wire, textures through the AGP region, CPU spans through
   READ/UPLOAD); `test_i740_3d.py` (wire numbers of kernel/client/opengl32, the PE module and its
   staging). No QEMU, no hardware.

## Round 20: Intel i740 AGP choices copied from Intel's driver (fx-i740 round 4, 2026-11-28)

Lead decisions of 2026-11-28 19:35 (driver rule 2): batch memory in contiguous fixed system pages and
textureless PCI i740 boards are accepted; `display3d.cfg` `agp=auto|0|1` gets a per-family default as
the R300 design's D27 proposes; the AGP mode and texture range follow Intel's AGP helper.

1. **Switch.** `system_agp_family(family_default)` (`system_settings.h`): `1` on and `0` off for
   every family, `auto` (the default) the family's own default. The i740 passes `true` (Intel's driver
   textures only from AGP memory); the Savage keeps `system_agp_switch()` (default off); the R300/R4xx
   module already treats `auto` as on (`kms_host.c`).
2. **AGP command.** Intel's `vgartd.vxd` (PV4.0, SHA-256 `a6d8293d...7d57`) programs the highest rate
   both functions report among 1x/2x (`Force1XRate` registry override, default 0), SBA where both
   report it, the smaller `RQ`, no fast writes; it never writes `APSIZE`. `i740_agp_mode` computes the
   same command from the bridge status and the i740's status, which the agp seam now reports
   (`ciuki_agp_info.device_mode`, read as `agp_collect_device_status` does; CiukiOS addition to the
   `drm_agp_info` translation in `linux_port.c`), and upstream `agp_generic_enable` programs it.
3. **Texture range.** `gfxdd32.dll` admits AGP texture allocations up to `dwTotalPhys` rounded up to
   a MiB less 12 MiB, at most the aperture size GFX.vxd reads from `APSIZE`, at least 2 MiB, with pages
   committed per allocation. `i740_agp_texture_budget` gives the session's range that size (also within
   agpgart's `memory_allowed`, the aperture and 256 MiB, rounded down to 1 MiB); the owner reserves the
   window at open and binds 1 MiB pieces at their place on the first write into each, freeing them
   after the idle proof. Evidence with addresses: `docs/design/i740-3d-commands.md` "AGP mode and
   texture budget".
4. **Host evidence.** `i740_3d_test.c` (mode and budget cases, the family switch), `agp_test.c`
   scenario `440bx-i740` (device status in `drm_agp_info`, the 2x/SBA command programmed by upstream
   `agp_generic_enable` onto both functions, pieces bound in place), `test_i740_ddx.py`
   `test_owner_3d` (no pages at open, one piece per first write, a write across a piece boundary,
   zero reads of untouched pieces, the end of the range, everything freed by the 2D yield and stop).

## Round 21: Intel i740 rate override, texture memory, LOD and specular from Intel's driver (fx-i740 round 5, 2026-11-28)

Lead decisions of 2026-11-28 20:10: `memory_allowed` stays upstream agpgart's; Intel's
`Force1XRate` becomes a setting; the client's AGP image becomes sparse; a texture that cannot be
committed is handled as Intel's driver handles it; the remaining gaps are closed from the vendor
driver where it defines them.

1. **`agp_rate=auto|1x`** in `display3d.cfg` (`system_settings.h` grammar and accessor
   `system_agp_force_1x`, `system_settings.c`, `ciuki-update display3d`, the terminal `DISPLAY3D`,
   which also keeps `agp=auto` now instead of rewriting it as `agp=0`); the Savage and R300/R4xx
   fallbacks that rewrite the file keep the key. `owner.c` passes it to `i740_agp_mode`.
2. **Sparse AGP image** (`sdk/mesa/device.c`, opt-in `cm_driver.agp_sparse`): the heap's address
   space reserved at open, a 64 KiB granule backed at its first upload (PE modules: `VirtualAlloc`
   reserve/commit; native: a geometrically grown `mprotect` prefix, because native extents never
   merge and a process has at most 256), the family's bytes copied in for the replay. Families
   without the flag (Savage and every other) keep the whole `calloc` image; `test_mesa_savage.py`
   passes unchanged.
3. **Texture memory** as `gfxdd32.dll`/`gfxgldev.dll` manage it (`docs/design/i740-3d-commands.md`
   "Texture memory management"): one manager per device, page-rounded first fit, eviction by GL
   priority then creation order (Intel's list is not LRU), a victim still referenced by an
   unsubmitted stream flushed first, one flush/idle and retry, then software; agpgart's -ENOMEM
   retried inside pages already written.
4. **Rasterisation, LOD, specular** from the HAL's D3DPRIMCAPS and render-state handlers
   (`docs/design/i740-3d-commands.md` "Rasterisation and texture LOD"): Direct3D pixel centres and
   top-left rule in the host model; register 13 is a signed 7-bit LOD bias in 1/16 level; register
   08 is specular enable, now used for OpenGL's colour sum on the chip (the verifier admits 0/1).
5. **Not changed**: opengl32's classic-then-module double open (shared front-end code of every
   module family; options for the lead in the fx-i740 report).


## Round 22: Intel i740 extensions, LOD bias range, Windows-like module selection, native module (fx-i740 round 6, 2026-11-29)

Lead decisions of 2026-11-28 20:55 (follow Windows 98 and the vendor where they are unambiguous):

1. **Module selection as Windows 98's opengl32** (fx-gpuplat D1 amended, `docs/design/
   gpu-platform-complete.md` 13.3.5): `sdk/win32/opengl32/mesa.c` `preselect` sends one read-only
   DRM `QUERY` for the process's first device, selects the module of the family its reply names
   and then sends the one `OPEN`; the classic module no longer opens and closes a module family.
   Every family's WGL test checks the exact wire up to the first current context
   (`tests/host/mesa_open_sequence.h`); `tests/host/test_wgl_module_open.py` checks the production
   opengl32 with fake modules (module family, capability context, classic family, refused QUERY).
   The MGA, SiS and Unichrome WGL mocks now answer a `QUERY` as their kernel owners do (no private
   device: `matrox/sis/unichrome mesa_owner.c`); before, `drm.c` turned their planning open into
   -EIO, which no test exercised.
2. **Extensions** (`docs/design/i740-3d-commands.md` "Extensions, paletted textures and the LOD
   bias range"): GL_EXT_paletted_texture as Intel's ICD sends it (captured: 5-6-5 / 4-4-4-4
   entries, formats 028B/0293, CI4 stored as 8-bit indices, the palette before every texture
   record), GL_EXT_cull_vertex (in Intel's string; Mesa 6.5.3's own stage, as its i915 driver),
   and the implemented GL_EXT_secondary_color, GL_EXT_fog_coord, GL_EXT_texture_lod_bias.
3. **WineD3D identity and blend caps** (`third_party/wine9-d3d/ciuki-platform.patch`): the
   renderer "Intel740" is card 8086:7800 "Intel740 Win9x PV4.0" (gfx.inf's device description),
   driver `gfxdrv.drv` 4.11.01.2719 (its VERSIONINFO), 8 MiB; `legacy_i740` clears DESTALPHA,
   INVDESTALPHA and SRCALPHASAT from the blend caps and ValidateDevice, as Intel's HAL reports
   (SrcBlendCaps = DestBlendCaps = 0x1B3F).
4. **Register 13**: the HAL's whole -64..63 range from OpenGL's unit and object LOD bias; the
   verifier admits the 7-bit and the HAL's sign-extended forms.
5. **Native module** `ciuki-i740.o` (`sdk/mesa-historical/i740/build.py --native`): links into a
   native program with the SDK's ciuki-cc; `device.c`'s native sparse AGP path is tested against
   the production `proc/uaddr.c` (`tests/host/proc/agp_sparse_native_test.c`: a 32 MiB heap is
   one PROT_NONE extent without commit, 8 doubling growths and 8 extents when full, a refused
   commit or extent record gives -12 with nothing committed).

Not run: WineD3D over the module (the WineD3D host harness needs the prepared Wine 9 tree, absent
here, and has no module-family path).

## Round 23: WineD3D over GL module families, the i740 first (fx-i740 round 7, 2026-11-29)

Lead decisions of 2026-11-29 01:56:

1. **The Wine 9 rebuild and the `config/wine9-d3d.json` requalification stay the lead's.** This
   round neither rebuilt the four PEs nor touched the record. For host evidence it prepared a
   private Wine 9 tree in the lane's ignored `build/win32/d3d9` from the pinned archive (hash
   `7cfd090a...a6ee`, the record's) with `scripts/win32/wine9_d3d.py prepare` (the current
   `ciuki-platform.patch` applies with `--fuzz=0`), configured it with `build()`'s flags and
   generated only the headers and vkd3d parsers the host harness compiles.
2. **`agp_sparse_native_test.c` in `scripts/test/host_kernel_tests.sh`**, beside `ua_device_test`.
3. **A WineD3D harness path for families whose GL is a module DLL** (`tests/host/win32/d3d9/
   module_family.py`, `module_loader.inc`; DRM families Riva 128 16, SiS 315 17,
   i740 19, ViRGE 20, Trident 21). The runner links the family's own host build of its module
   (the recipe's `build_host_module`: one relocatable object whose only globals are the cm_*
   boundary), renamed `<family>_host_cm_*` beside the classic core that opengl32 always contains,
   and the production opengl32 selects and loads it through its loader hooks after the QUERY names
   the family, as on CiukiOS. A family adds its recipe, `mesa_<family>_boundary.c` and its
   `gl_module_dll` entry; the others raise an error naming their lane until they do. The i740
   boundary (`mesa_i740_boundary.c`) does what the kernel frontend and `owner.c` do on the
   production session core (plan, AGP budget, verifier, batch buffers and fence) over the chip
   model's batch and 3D engines; Wine's Direct3D 7, 8 and 9 pass the harness's whole default
   acceptance on it: zero GL errors, fallbacks and software spans, every stream verified and
   executed (D3D7: 29 streams, 84 triangles, 9 back-plane presents by the kernel's own copy).
   One-unit rules (the i740, no GL_ARB_multitexture, one Direct3D stage as Intel's HAL): caps of
   one stage and texture, the alpha frame on one stage, the multitexture frame and the
   CURRENT-only stage before a sampled second stage refused by ValidateDevice
   (D3DERR_TOOMANYOPERATIONS); `legacy_i740`'s blend caps (0x1B3F) and refusals checked, and
   round 22's card entry (D3D8/9 `GetAdapterIdentifier`: 8086:7800, "Intel740 Win9x PV4.0",
   `gfxdrv.drv`).
   Findings: Wine 9 needs buffer objects, so the renderer exports GL_ARB_vertex_buffer_object
   (`i740-3d-commands.md` "Buffer objects"); three pre-existing harness defects were fixed on the
   way (the capability guard asked a GL without GL_ARB_draw_elements_base_vertex for its entry
   point, failing SiS 300; Matrox's runner lacked fx-legacydrm's `dri1_irq.c`; `formats.inc`
   asserted D3D8 CANRENDERWINDOWED on every family).
4. **`test_presenter_display`'s window-family map** is fx-gpuhist round 24's; not touched.


## Round 24: the shared leaks of the sanitized Direct3D tier (fx-i740 round 8, 2026-11-29)

Lead decision of 2026-11-29 02:59: fix the leaks the `--sanitize` tier of
`tests/host/win32/d3d9/build.py` reported identically for the i740 and SiS 300 (round 23), so
that tier passes with LeakSanitizer on for every family. The three shared leaks were in upstream
Wine 9.0 and are still in Wine master (`6a4bd25bb98d`, Release 11.23), so they are fixed in the
zero-fuzz `third_party/wine9-d3d/ciuki-platform.patch` (README section "fx-i740 round 8"). With
them gone, a fourth, Unichrome-only leak showed (last row):

| Leak (per run: D3D7 / D3D8 / D3D9) | Cause | Fix |
| --- | --- | --- |
| `wined3d_depth_stencil_state_create`, `wined3d_rasterizer_state_create` (14 / 6 / 8 objects) | `state_unbind_resources` drops the context's blend-state reference but never the rasterizer and depth/stencil ones; the device caches drop only their own | released there as the blend state |
| `d3d9_device_get_swapchains` (D3D9: 4 arrays) | `d3d9_device_reset` fetches the swapchain array before and after `wined3d_device_reset`, overwriting the first without freeing it | the helper replaces and frees the previous array |
| `d3d8/d3d9_surface_create` (D3D8: 2, D3D9: 3 surfaces) | Reset wraps each back buffer (and the auto depth/stencil) in a new surface; with an unchanged mode wined3d keeps the texture, so the old surface is no longer its parent and nothing frees it | `surface_create` frees an unreferenced previous parent; `surface_Release` frees a referenced one (D3D9Ex ResetEx) at its last reference |
| Unichrome only: `_mesa_store_teximage3d` (7 / 3 / 4 images, 4 B each) | Mesa 7.11.2 `unichrome/via_tex.c` `viaFreeTextureImageData` frees only the driver's `texMem` and nulls `Data`, so an image the core stored (WineD3D's 1x1x1 dummy 3D texture) leaks | an image without `texMem` is freed by the core's `_mesa_free_texture_image_data` (in place, listed in `docs/validation/fx-mesaunichrome.md`; the driver has no later upstream release) |

Regression `r8_reset_surfaces` in `backport.c` (`--backport`, D3D8/D3D9, including a back
buffer held across ResetEx). Each Wine fix reverted alone brings its leak back; the Unichrome
leak shows on the unchanged driver and is gone with the change. No module, kernel, SDK header or
ABI change.


## Round 25: Mesa 6.5.3's bind_array_obj bound from upstream (fx-i740 round 9, 2026-11-29)

Lead decision of 2026-11-29 03:48: backport Mesa 7.7's bound for the `vbo_exec_array.c:115`
loop to Mesa 6.5.3 as a listed change for every family on 6.5.3, then pass the sanitized
`--backport` D3D9 tier on the i740 (round 24's remaining gap).

Source: Mesa commit [`8da09e6924ca`](https://gitlab.freedesktop.org/mesa/mesa/-/commit/8da09e6924ca22ba7951d5a7673dfab2a711a997)
(Brian Paul, 2009-05-21, "vbo: fix incorrect loop limit in bind_array_obj()": "The
generic_array[] is 16 elements in size, but the loop was doing 32 iterations"), found by the
GitLab blame of `src/mesa/vbo/vbo_exec_array.c` at tag `mesa_7_7` (lines 329-332: the bound
from `8da09e69`, the loop limit re-expressed as `Elements(arrayObj->VertexAttrib)` by
[`8e3f6c0f96eb`](https://gitlab.freedesktop.org/mesa/mesa/-/commit/8e3f6c0f96eb22198ec436990acc85d44aca7d8e)
once 7.x sized `VertexAttrib` by `MAX_VERTEX_ATTRIBS`). Mesa 6.5.3 sizes `VertexAttrib` by
`VERT_ATTRIB_MAX` (32, `main/mtypes.h`) and the mirror `generic_array[16]` (`vbo/vbo_exec.h`),
so 7.7's literal limit would still be 32 there; the 8da09e69 hunk (`MAX_VERTEX_ATTRIBS`, 16 in
6.5.3 `main/config.h`, plus its two asserts) applies verbatim and is the one used.

Change: `sdk/mesa-historical/build.py` `patch_vbo_bind_array_obj` (build copy only; the archive
and exposed files are unchanged), listed as item 28 of
`third_party/mesa-6.5.3-historical/PATCHES.md` and item 20 of `sdk/mesa-historical/i740/PATCHES.md`.
ViRGE and Trident already bounded the loop (the round 6 section's `sizeof` form in `patch_failure_paths`);
they now take the upstream hunk through the same function. The Intel740 recipe built from the
unpatched extract; its `extract` now applies the function for the PE, native, host/WineD3D and
probe builds. Riva 128 is on Utah-GLX/Mesa 3.2, not 6.5.3. The harness's host-module cache also
depends on the shared recipe (`module_family.py` `inputs`).

Evidence: `tests/host/test_i740_3d.py` `test_mesa653_bind_array_obj_bound` checks both build
paths produce the hunk, a drifted source is refused, and runs `bind_array_obj` of the patched
unit under nonrecovering `-fsanitize=bounds` (the same fixture on the pristine unit stops with
"index 16 out of bounds for type 'const struct gl_client_array *[16]'" at line 115).
`tests/host/win32/d3d9/build.py --driver i740 --sanitize --backport` passes D3D7, D3D8 and D3D9
with no sanitizer report.

<!-- fx-gpumerge round 5 (2026-11-30): the sections below, from "Round 17: SiS 315/330 re-search" to "Round 29",
are the fx-sis315 lane's (rounds 1-13), appended after the gpuhist, Trident and i740 sections; their round numbers
are the SiS lane's own sequence and do not refer to the gpuhist or i740 rounds of the same number above. The
merge's integration is the section "fx-gpumerge round 5: the SiS 315/330 lane on the merged line" after them. -->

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

## fx-gpumerge round 5: the SiS 315/330 lane on the merged line (2026-11-30)

The fx-sis315 lane (rounds 1-13, a853ae0b4) branched from gpuhist round 16, as fx-i740 did, so it met the later gpuhist,
Trident, R300 and i740 work only at this merge. The SiS 315 command grammar derived from the vendor ICD stays unchanged
(owner decision 2026-11-28). Integration:

1. One staging recipe for every family's GL module (driver rule 3). The lane's `scripts/win32/sis315.py` duplicated
   `scripts/win32/glmodules.py` (cache key, manifest, import audit, `stage()`), as `scripts/win32/i740.py` did before
   fx-gpumerge round 4. `glmodules.py MODULES` gains `'CIUKIGL-SIS315.DLL': ('sis315', 17, 'ciukigl-sis315.dll')`, built
   by the lane's own `sdk/mesa-historical/sis315_module.py build_pe`; the lane recipe and its `build_image.py`/
   `build_apps.py` hooks are gone. Every input of the old recipe is already in `glmodules.inputs()` (`sdk/mesa-historical`,
   `sdk/gallium`, `sdk/mesa`, the kernel's `ciuki/*.h`, the Mesa 6.5.3 tree). The Setup CD component lists
   `/WINDOWS/SYSTEM/CIUKIGL-SIS315.DLL`; the release inventory names the module under `mesa-6.5.3-historical` with the
   other Mesa 6.5.3 modules' "host-model evidence only, no silicon run" claim.
2. Selection. Family 17 joins opengl32's table beside 19 (i740) and 22 (Voodoo, gpuhist round 25's number; the lane's 15
   was the pre-round-25 value and is dropped). The kernel's `sis315_3d_gl.c` answers QUERY/OPEN with
   `ciuki_drm_info.driver = SIS315_DRM_DRIVER_ID` (17), so the merged line's `preselect` (fx-i740 round 6) selects
   `ciukigl-sis315.dll` from the first QUERY; `reselect` remains for a refused QUERY. `test_glmodules_image` checks the
   kernel number against the staged module.
3. One fix per Mesa 6.5.3 core defect. Both lanes patch the shared build copy (`sdk/mesa-historical/build.py
   patch_build_copy`, used by every 6.5.3 family's module). gpuhist round 28 (PATCHES.md item 50) and fx-sis315 (items 38
   and 63) fixed the same signed shifts into the sign bit: `DIFFERENT_SIGNS` and `math/m_matrix.c`'s `mask |= (1<<31)` and
   `ONE(x)`. Both applied, the second fix's anchor no longer matched and the build copy failed
   (`ValueError: Mesa DIFFERENT_SIGNS source changed`). Item 50's form stays (Mesa 21.3.9 `main/macros.h`
   `signbit(x) != signbit(y)`, unsigned matrix constants); `patch_sis315_core` now checks that it ran first instead of
   applying a second form. The lane's other core fixes (items 57, 60-62, the rest of 63, 65, 66, 68-70) touch other lines
   and apply on top of gpuhist's. Item 61's NULL-guarded `ADD_POINTERS` and item 43(b)'s `bind_indices` change both stay:
   43(b) is upstream's form for that call, and item 61 covers the macro's other null-base callers.
4. Open: the SiS 315/330 kernel DRM table has no `present_window`, like the i740's (gpuhist round 24 made window presents
   a requirement of every family; the lane predates it), so `test_presenter_display test_window_present_families` stays
   strict and red for both families until the window-present lanes land.

## fx-i740win: the Intel740 window present (2026-11-30)

Directive `docs/directives/fx-i740win.md`: the i740 port (fx-i740 round 9) predated round 24's rule that every family's
kernel driver presents GL windows, so on the merged line `test_presenter_display.test_window_present_families` failed and
windowed GL on the i740 stayed on the software provider. The i740 now presents windows on the same contract as the other
families; the detail and the sources are in `docs/design/i740-3d-commands.md` "Windowed session".

| Piece | Where | Source followed |
| --- | --- | --- |
| windowed session: private front/back/depth of the window's size after the scanout and the DDX's reservation | `i740_3d_owner.c` `i740_3d_plan_window`, `owner.c` `gl3d_plan`, `i740_3d_drm.c` `drm_open` (drm.c `window_open`; a QUERY of a size other than the screen's plans it) | Intel's ICD renders windows into window-sized offscreen back and Z surfaces (the fx-i740 captures) |
| verifier bounds for the client's windowed requests | the binding is the session's planes: every record, fill, copy and vertex of a client stream stays in them; READ/UPLOAD of FRONT is the private front; PRESENT/PRESENT_PLANE refused | round 24 (the classic owners' private planes) |
| the copy into the window | `i740_3d_window_blits` (one packet per box), `i740_3d_verify_window` (decodes every field against the boxes), `i740_3d_owner_present_window` (batch buffers, fence, idle proof), `owner.c` `i740_3d_present_window` (the session's scanout), `i740_3d_drm.c` `window_present` (`drm_window_boxes_check` first) | xf86-video-i740 1.3.6 (commit `4ec050e2`) `src/i740_accel.c` `I740SetupForScreenToScreenCopy` / `I740SubsequentScreenToScreenCopy`, `src/i740_reg.h` `SRC_DST_PITCH` and `BLT_DST_H_W`; the 2D packet inside the 3D stream as Intel's driver sends it (`i740-3d-commands.md` "2D packet in the 3D stream", "Transport") |
| the desktop keeps drawing | `owner.c` `gl3d_yield_2d`, `gl3d_cpu_ready`: 2D fill/copy/pattern/sync and CPU drawing do not end a windowed session; the owner's stop does | round 19 (Riva 128, ViRGE windowed sessions) |
| the client's windowed request path | `sdk/mesa-historical/i740/i740_dri.c` `cm_driver.window_present = 1`; `sdk/win32/opengl32/module.c` `gl_module_window16` names family 19 (R5G6B5 planes on the R5G6B5 desktop its session requires) | round 22/24 (opengl32's 16-bit window branch) |

Shared code reused unchanged: `drm.c` (`drm_present_window`, `drm_window_boxes_check`, `drm_present_conversion`), the
i740 verifier/executor/owner core, `render3d.c`. No exemption in the families check: the i740 is in its family set with
a `present_window`, its copy runs in `tests/host/test_gpuhist_window_present.py` (`i740`: the production owner on the
XFree86 DDX register model), and, as for the other module families (Riva 128, ViRGE, Trident, whose WGL paths are
modules), the check now requires each module family's WGL window scenario (`test_i740_3d.py` `I740WindowWgl`: the
production opengl32 over the real `ciukigl-i740.dll` host build and the real frontend). No public ABI, syscall or SDK
header changed.

Not done: exact-chip evidence (`i740-3d-commands.md` exact-chip item 9); the WineD3D harness
(`tests/host/win32/d3d9 --driver i740`) was not run here (no prepared Wine 9 tree in this worktree): with
`window_present` the i740 now reports windowed rendering on its 16 bpp desktop (round 25 decision 8), which its D3D8
`CANRENDERWINDOWED` expectation (`mesa_common.inc` `d3d_native_window_rendering`, 32 bpp only) does not yet know.

## fx-sis315win: the SiS 315/330 window present (2026-11-30)

Directive `docs/directives/fx-sis315win.md` (from wt/gpumerge 9445c8d36). Since gpuhist round 24 every family's kernel
DRM table presents GL windows in hardware; the SiS 315 lane predated the rule, so its windows fell back to the software
provider and `test_presenter_display test_window_present_families` was red for it (fx-gpumerge round 5, item 4). The
SiS 315/330 now follows the same contract (Round 24, decision 4): the windowed session, the verifier bounds of a
window's requests, the copy of the picture into the window's visible boxes with the SiS 315 2D engine, and the
client's windowed request path. Only SiS glue was written (driver rule 3): the shared presenter, DRM transport
(`drm_present_window`, `drm_window_boxes_check`, `drm_window_rects`, `drm_frame_conversion`, `drm_convert_copy`) and
xddx server are used unchanged, and the families check keeps no exemption.

### Sources (file and version for each sequence)

| Sequence | Upstream | What CiukiOS takes |
| --- | --- | --- |
| The 2D copy of one surface to another, per rectangle | xf86-video-sis 0.12.0 (retained pristine, archive SHA-256 `119d3f17...333a5b`) `src/sis310_accel.c` `SiSPrepareCopy` (lines 1754-1801: `SiSSetupDSTColorDepth((bpp >> 4) << 16)`, `SiSSetupSRCPitchDSTRect(src pitch, dst pitch, DEV_HEIGHT)`, `SiSSetupROP(SiSGetCopyROP(alu))`, `SiSSetupSRCDSTBase(srcbase, dstbase)`, `SiSSyncWP`) and `SiSCopy` (lines 1803-1812: `SiSSetupSRCDSTXY`, `SiSSetRectDoCMD`) | `third_party/xf86-video-sis-0.12.0/ciuki/sis_port.c sis_port_copy3d` issues exactly these macros, once and per rectangle, with GXcopy (`sis_dac.c SiSGetCopyROP`: 0xCC) and the full planemask |
| The macros' queue words | same release, `src/sis310_accel.h` (SISVRAMQ, enabled in `sis.h:220`): `SIS_SPKC_HEADER` 0x16800000 and `SIS_NIL_CMD` 0x168F0000 (179, 184), `SiSSyncWP` (232), `SiSUpdateQueue` (261), `SiSSetupSRCDSTBase` (298), `SiSSetupSRCDSTXY` (310), `SiSSetupSRCPitchDSTRect` (334), `SiSSetupDSTColorDepth` (412), `SiSSetRectDoCMD` (557), `SiSSetupROP` (570) | unchanged; the DDX's own shared write pointer (`cmdQ_SharedWritePort`) as `sis_port_queue3d` (fx-sis315) |
| The queue's setup | same release, `src/sis_driver.c SiSEnableTurboQueue` (SIS_315_VGA, SISVRAMQ, lines 10255-10282: SR27 = 0x1F, CR55 queue flipping off, SR26 = 0x01 reset, Q_WRITE_PTR 0x85C4 = 0, SR26 = 0x40 \| size \| 0x01 then bit 0 cleared, the shared write pointer = Q_READ_PTR 0x85C8, Q_BASE_ADDR 0x85C0 = `cmdQueueOffset`) with the queue at the top of video memory (`sis_driver.c:4581` `cmdQueueOffset = videoRam * 1024 - cmdQueueSize`) | unchanged: the running DDX set the queue up; the copy only appends records. Checked against Linux sisfb, v6.12 `drivers/video/fbdev/sis/sis_main.c sisfb_engine_init` (fetched 2026-11-30 from `https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/video/fbdev/sis/sis_main.c`, SHA-256 `d6c389ee2bf3b31b58f34b6ac7568044ca018b23437ebb2f37d21d457baf4d9d`; `sis.h` `16145a8d...ca1e5`; kernel.org's plain view answered 403): its VRAM-queue sequence (the XGI_40 path, `SiS_SetReg(SISSR, IND_SIS_CMDQUEUE_THRESHOLD 0x27, COMMAND_QUEUE_THRESHOLD 0x1F)`, `IND_SIS_CMDQUEUE_SET 0x26 = SIS_CMD_QUEUE_RESET 0x01`, `Q_WRITE_PTR = 0`, SR26 = size code \| `SIS_VRAM_CMDQUEUE_ENABLE 0x40`, `Q_WRITE_PTR = Q_READ_PTR`, `Q_BASE_ADDR = video_size - cmdQueueSize`, then records `0x16800000 + reg`, value, `0x168F0000`, `0x168F0000` and `Q_WRITE_PTR += 16`) agrees with the DDX's on every register, size code (`SIS_CMD_QUEUE_SIZE_512k`..`4M` 0x00/0x04/0x08/0x0C) and the 128-bit record framing. sisfb itself then runs the 315 in MMIO queue mode (`SIS_MMIO_CMD_ENABLE 0x20 \| SIS_CMD_AUTO_CORR 0x02`, "we use MMIO only"); the DDX that owns the CiukiOS display runs VRAM mode, so its sequence is the one in force |
| The window contract | CiukiOS `drm.h` (Round 24 decision 4); the DRI1 swap per cliprect of the classic families (Linux v6.1 `mga_state.c mga_dma_dispatch_swap` and the others listed there); the one-picture windowed session of the Mesa 6.5.3 families (Riva 128 "Round 19"/"Riva 128 windowed contexts", Trident "Round 17j") | the same admission, translation, repaint and conversion rules |

### Decisions

1. **The windowed session.** A window drawable's OPEN (`render3d_service.window_open`, `core/display_drawable.c`) and a
   QUERY of another size than the screen's are a windowed session of the window's size (64x64 up to the screen; the
   planner's engine minimum), at the desktop's depth (the 2D copy does not convert depths). The classic families take a
   window's OPEN the same way (`sis/mesa_owner.c open_client`); no OPEN_WINDOWED flag is needed because the SiS 315
   module is new and its client is the shared copied device. `sis315_3d_plan_window` gives the window one private
   picture (FRONT and BACK name the same plane: `front == back` in the layout, as the Riva 128 and Trident sessions), pitch
   `width * bpp/8` rounded up to 64 bytes (the planner's depth-pitch rule), then the depth plane and the texture heap, all
   from the free region below the DDX's queue and cursor and disjoint from the scanout. The lease keeps the whole-screen
   layout and the window's present (`present_window`) refuses a lease client, the lease's `PRESENT` a window client.
2. **The verifier bounds of a window's requests.** Every address a stream can name is a binding surface (0x8B28 a colour
   surface, 0x8B14 the depth surface, the 2D fill's destination one of them, texture levels inside the heap; spec 6.2,
   6.4, 7). A windowed binding (`sis315_3d_binding.windowed`) has one colour surface (`colour[0] == colour[1]`, the window's
   plane) and carries the scanout range; `sis315_3d_binding_valid` refuses it when the plane, the depth surface with its
   one-past tail (spec 7.2) or the texture heap touches the scanout. The window's width and height bound the clip
   registers and the fill, so a client that took the screen's clip for its window is refused (test). No clip list is
   needed (no `drm_window_clip`): the client never addresses the screen.
3. **The copy.** `sis315_3d_owner_present` admits every rectangle first (inside the plane and the destination, at most 32,
   destination disjoint from the plane), then `ops.blit` (`sis315_3d_gl.c q_blit` -> `sis_engine.ddx_copy3d` ->
   `sis_port_copy3d`, the upstream EXA copy above) and the idle proof. `present_window` admits and translates the boxes
   with `drm_window_boxes_check`/`drm_window_rects` (source = box minus the window origin), checks that the screen is the
   session's (generation, depth, scanout offset) and copies onto the scanout. Count 0 is the idle proof. A 16-bit desktop
   of the other green width gets the CPU's converted copy of the idle plane (`drm_convert_copy`, round 26); the SiS
   provider never sets one (`engine.c sis_mode_supported`: R5G6B5 only), so this closes the class.
4. **The lease's swap is the one-rectangle case** of the same copy (decision 4 of Round 24). Round 3's swap used the DDX's
   screen-to-screen copy with the back buffer as rows below the screen; the shared server refuses a rectangle outside the
   screen (`xddx/server.c engine()`: "XAA clips every primitive to the screen"), so that copy never ran and every lease
   swap took the CPU copy. A copy refused before the queue still falls back to the CPU copy.
5. **Damage.** The session has one picture, so the desktop's exposure repaint (`R3D_WINDOW_REPAINT`) is skipped (-EAGAIN)
   while the client has begun its next frame (a stream ran or the CPU wrote FRONT/BACK since its last present), the Riva
   128's rule; the client's own present shows the frame and clears it.
6. **Fault containment.** A copy refused before the queue (-EINVAL, -EOPNOTSUPP, -EBUSY: the DDX lent, busy or absent)
   fails that request alone (round 23 decision 4). A copy that faults after its first queue write, or an idle proof that
   fails after it, quarantines the provider (`sis315_3d_present_failed`, the shared queue is in an unknown state) and the
   device is lost (`settle`). The first-use functional test (spec 11) now also runs the present's copy on pixels it just
   drew (the fill quarter onto the triangle quarter through a second base); a copy that moves nothing or is refused loses
   the 3D path only, one that never completes quarantines.
7. **Desktop 2D between windowed requests.** The 2D registers the 3D fill packet and the copy program (0x8200-0x823C) are
   all rewritten by every DDX 2D operation before it fires (each XAA `SetupFor*` of `sis310_accel.c` starts with
   `SiSSetupDSTColorDepth` and programs its pitches, bases and command), and `sis_port_copy3d` restores the DDX's
   `CommandReg` shadow; so the 2D owner needs no hand-back between a window's requests. The session's end keeps its
   hand-back (`sis315_3d_owner_restore2d`).
8. **The client** (`sdk/mesa-historical/sis315_dri.c`): a device whose layout has `front == back` is a window's; its front
   renderbuffer is the picture (one RAM image for both names, so CPU spans on the front buffer survive the device's
   FRONT-then-BACK write-back), so single-buffered contexts, `glDrawBuffer(GL_FRONT)` and `glReadBuffer(GL_FRONT)` work on
   the picture the next present shows; `cm_driver.window_present = 1`. opengl32's `gl_module_window16` names family 17
   (16-bit windows are R5G6B5, the provider's only 16 bpp mode).

### Evidence (host)

- `tests/host/sis315_window_present_test.c` (new, in `test_gpuhist_window_present.py` FAMILIES as `sis315` and run by
  `test_sis315.py test_window_present`): both chip classes; the windowed session, the window planner's refusals, the
  verifier bounds (colour address, fill and clip of the screen refused, the binding check), a bounded single-word mutation
  sweep of a window's stream (2080/2100 mutants, every accepted one executed by the chip model with a containment
  oracle: 0 writes outside the window's planes), two- and three-box presents of a partly covered window (every screen
  pixel), FRONT and BACK, windows across each screen edge, the exposure repaint, refusals before any access, count 0,
  copy refusal, copy fault and copy hang (quarantine, device lost), a busy presenter, R5G6B5 16 bpp (odd window width)
  and the X1R5G5B5 conversion path (no blit; a hung engine writes nothing).
- `tests/host/sis_ddx_test.c` `plane_copy` on the release DDX and its register model: the consumed queue writes are
  exactly `SiSPrepareCopy`'s and `SiSCopy`'s (0x8204 source pitch, 0x8214 `DEV_HEIGHT << 16 | dst pitch`, 0x8200, 0x8210,
  then per rectangle 0x8208, 0x820C, 0x8218 and 0x823C `depth | 0xCC00`) for 325, 330 and 6330 at 16 and 32 bpp, every
  screen pixel, refusals before any queue write (overlap, depth, pitch, video memory, DEV_HEIGHT, count), the DDX's fill
  afterwards, a hang latched by the idle proof; a 300-series DDX refuses (-95).
- `tests/host/sis315_session_test.c` (its fake kernel moved to `sis315_session_fixture.h`, shared): the self-test's copy,
  the lease's swap through the copy, its CPU fallback and fault.
- `tests/host/sis315_wgl_test.c`: the module's window device per class (double-buffered swap then PRESENT_WINDOW of FRONT,
  `glDrawBuffer(GL_FRONT)`, software spans on the front buffer, a single-buffered context, nothing outside the box).
- `tests/host/test_presenter_display.py test_window_present_families`: the SiS 315 table is its own family (keyed by the
  folder alone it had hidden the SiS 300's table in `sis/`); with it every kernel table but the i740's has
  `present_window` (the i740 is the sibling lane fx-i740win's; the test stays red for it alone until that merges).
- Hand mutants: 16, all killed by behaviour except one equivalent (`drm_present`'s windowed refusal, repeated in
  `present_back`); `build/codex/sis315win-report.md`.

### Status

Host evidence only. One new exact-chip item, spec Section 10 E19: the 2D engine's copy between two distinct bases
through the VRAM queue, interleaved with the 3D engine's records in the same queue, on class 0x400 and 0x800 silicon
(E8 already holds the shared queue's idle and reset). The first-use test checks that copy on every session, so a chip
that executes it differently loses only its 3D path. `config/hardware-support.json` (generated by
`scripts/hwledger.py`) was not changed here: the lead regenerates the ledger at the merge.

## fx-gpumerge Round 7: both window-present lanes

The merged module and strict presenter family gate include both Intel740 (19) and SiS 315/330 (17), alongside all
previous families. SiS 300 and SiS 315 remain separate entries even though their driver tables share a directory.
Each family keeps its kernel window copy and its module's WGL window scenario; there is no presenter exemption.

The retained upstream sequences were checked again: [xf86-video-i740 1.3.6](https://cgit.freedesktop.org/xorg/driver/xf86-video-i740/tree/src/i740_accel.c?h=xf86-video-i740-1.3.6)
`I740SetupForScreenToScreenCopy` / `I740SubsequentScreenToScreenCopy` (vendored `i740_accel.c:251-318`) and
[xf86-video-sis 0.12.0](https://www.x.org/releases/individual/driver/xf86-video-sis-0.12.0.tar.bz2)
`SiSPrepareCopy` / `SiSCopy` (vendored `sis310_accel.c:1754-1812`). The source browser/archive endpoints could not
be retrieved during this round; the pinned pristine sources were inspected locally. Intel's
[290618-002 datasheet](https://www.vgamuseum.info/images/doc/intel/i740.pdf), Sections 4.1 and 4.4.1, confirms shared
2D/3D instruction transport and local-memory BitBLTs, but does not replace the upstream packet definitions.
Decision: retain both existing implementations and take the union of their module admission, behavioural tests
and documentation. No command encoding, shared presenter contract or public ABI changes in this round.

The post-merge native-layout assessment adds 13 explicit `reference`/`SYSTEM` occurrences and replaces two stale
hardware-ledger fingerprints. All 15 lines describe graphics commands, display desktops or GPU capability evidence;
none opens, allocates or names an installed folder. Existing folder policy and relocation decisions are unchanged.
