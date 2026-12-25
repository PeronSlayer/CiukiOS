# Intel DDX port contract (fx-ddxintel)

The selected source is the complete [xf86-video-intel 2.21.15 release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
SHA-256 `7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc`.
The archive, pristine extracted tree, license, file inventory and adaptation
ledger live in `third_party/xf86-video-intel-2.21.15/`.

## Source decisions before implementation

`src/legacy/i810/Makefile.am` selects the i810/i815 mode, cursor, ring,
memory, watermark, video, XAA and DGA sources. `lg_i810_init` installs the
actual driver's lifecycle callbacks. Its driver-private pointer must start
with the low bit set, as the upstream `intel_module.c` does, for
`I810GetRec` to allocate it. i810 requires AGP allocation and binding even
for 2D; a framebuffer mapping alone cannot satisfy `I810PreInit`.

`src/uxa/Makefile.am`, `intel_driver.c`, `intel_display.c` and
`configure.ac` select a different path for gen2/gen3: UXA, libdrm >= 2.4.20,
libdrm-intel >= 2.4.29, GEM buffer management and DRM KMS. The 2.21.15 UXA
driver has no gen2 UMS mode-setting replacement. Do not silently select
2.9.1, reuse the native donor engine, invent GGTT publication, or translate
KMS calls into guessed register writes. fx-i915 owns GEM/GGTT/KMS and the
single DRM device; the DDX must borrow its authenticated display context.

The [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
defines Probe, PreInit, ScreenInit, EnterVT, LeaveVT and CloseScreen. Exact
server signatures follow the shared pinned 1.7.7 headers, not the online
1.9.3 document. Missing server services belong in `xddx` once. The native profile now offers opt-in VBE DDC through the firmware broker;
Intel is its first native consumer. It does not offer firmware modesetting
to native drivers. Production still needs the typed AGP and broker wiring.
The local Windows 98 Resource Kit, `wrkc24_3.htm`, “Display Driver
Overview” (lines 202–212), describes shared DIB drawing services and generic
VGA fallback after display-driver initialization failure. This supports
shared software drawing/recovery outside each chip port; it supplies no
Intel register or X.Org ABI specification.

## Ownership and admission

There is one display owner. The DDX runs only with the platform's existing
PCI, VGA, MMIO, aperture and AGP/DRM leases. No second AGP allocator may
publish a GTT beside the kernel provider. AGP allocation, bind/unbind,
acquire/release and information queries must be serviced by that provider,
with partial acquisition unwound on failure. UXA BOs, relocations, fences,
KMS CRTCs/connectors, cursor BOs and DPMS use the same DRM context as the
family's Mesa owner. An unavailable service refuses admission; it never
reports successful acceleration, invents memory, or panics.

The driver's LeaveVT restores its saved hardware state before firmware/DOS
borrows the device; EnterVT rebinds and restores the graphics state before
drawing resumes. The 3D handback synchronizes outstanding 2D work and
restores the driver's ring/engine state. Failure is bounded and returns to
the existing VESA/software policy. Native donor ownership is replaced only
when the whole selected source path and its platform dependencies pass the
host gates, so an incomplete port cannot displace a working fallback.

## Evidence required

Host tests must check pristine archive/file hashes, source composition,
upstream register sequences in a fake PCI/MMIO/AGP model, supported chip
IDs, modes, XAA/UXA drawing, cursor, DPMS, VT cycles, failed allocations and
mapping/bind failures. Compile under canonical kernel flags, audit no FPU
and allowed undefined symbols, use nm and a combined relocatable link with
the existing DDX ports. Keep all X and included-C globals private.
LSan and i386 H1 remain lead reruns outside the sandbox. QEMU has no
emulated i810/gen2/gen3 board: runtime Intel evidence needs real boards or
tester logs; generic QEMU VGA cannot qualify this family.

## Implemented host candidate and shared services

The legacy candidate compiles all eight non-X-DRI i386/XAA/DGA C sources,
plus original chipset tables/detection from intel_module.c, on the native
xddx profile. It exports only `intel_ddx_*`. Its private header is not an SDK
or syscall ABI. The source views and their complete change list are in
`third_party/xf86-video-intel-2.21.15/PATCHES.md`.

The shared optional AGP callbacks expose information, acquire/release,
typed allocation/free and bind/unbind through the one `xddx_services`
record. All callbacks are required together. A per-screen 16-entry ledger
tracks key zero correctly, rejects unaligned/out-of-aperture operations,
keeps failed binds allocated for eventual cleanup, and never frees bound
objects. Failed unbind/free/release retains its ledger and owner;
`xddx_destroy` (the lane's `xddx_try_destroy`, checked for every port since fx-xddxinteg) returns an error and retains the instance/backing for
retry. `intel_ddx_destroy` uses this checked interface. Old ports have no
AGP ledger entries and keep their existing void destruction interface.

The host bridge is a separate read-only callback for domain 0, bus 0,
device 0, function 0. The shared adapter checks the PCI host-bridge class
and transports aligned configuration reads; a missing bridge or failed
SMRAM_MISCC read refuses Intel PreInit. No PCI configuration write or GTT
publication workaround is added.

Two server dispatch corrections were checked against the cached primary
xorg-server 1.7.7 source, not against a new chip recipe:

- `xaaCpyArea.c`, XAADoBitBlt/XAAScreenToScreenBitBlt: independent horizontal
  and vertical directions for overlapping drawables. The new shared
  `xddx_copy_area` exposes its single-rectangle four-direction dispatch to
  Intel. The existing ports retain their DGA helper dispatch and golden
  sequences. Intel's DGA helper selected forward x for a downward diagonal
  copy, which, with its upstream eight-pixel narrow-blit workaround,
  corrupted the independently modelled overlapping image.
- `xaaBitmap.c`: reload `ScanlineColorExpandBuffers[bufferNo]` each row,
  after the previous SubsequentColorExpandScanline callback. Intel rotates
  buffer[0]; caching that pointer in the shared loop wrote later rows into
  stale staging storage. Drivers with fixed staging buffers keep their
  original behavior.

The i810 clock's logarithm uses the pristine fdlibm implementation from the
[newlib 4.5.0.20241231 release](https://sourceware.org/newlib/download.html),
archive SHA-256 `33f12605e0054965996c25c1382b3e463b0af91799001f5bb8c0630f2ec8c852`.
Since fx-xddxinteg it is `newlib/libm/math/e_log.c` of the one shared newlib
import, `third_party/newlib-xddx-math/` (archive, notices, provenance), compiled
with the shared math configuration and the private `xddx/math/log.c` entry. The existing shared soft-float runtime supplies
binary64 arithmetic on i386; there is no replacement PLL algorithm.
The [newlib upstream logarithm history](https://sourceware.org/legacy-ml/newlib/2018/msg00448.html)
distinguishes its newer implementation from the explicitly selected
`__OBSOLETE_MATH` fdlibm path.

The lane is **not admitted**. The integrated i915 port now supplies GEM/GT
through the shared Linux DRM layer; its module has no DRIVER_MODESET/KMS
provider or authenticated DDX display-context transport yet. The existing
kernel AGP seam has untyped normal allocations and does not expose the
physical address needed for legacy type-2 cursor allocation. Native VBE
DDC is host-tested through the shared broker seam; production wiring remains.
Kernel resource glue, Mesa handback, UXA/pixmap/DRM
services and their host/hardware gates remain required before replacing
`i810/driver.c` or `intel2d/driver.c`. The recipe is tested directly and is
not added to the canonical image build or display registry prematurely.

Optional cursor allocation/bind failure follows I810UseHWCursor's refusal:
the native cursor registration is removed, and image requests return
EOPNOTSUPP without modifying the visible framebuffer. The host model covers
both optional failures and all mandatory map/bind/acquire failures. AGP
release refuses bound allocations, and binding rejects overlap with another
live bound allocation before reaching the provider.

## Continuation contracts

Allocation failure is recoverable at every legacy host allocation ordinal,
including allocations the X server called xnfalloc/xnfcalloc (which normally
terminate a process). Compilation views must check these results before use
and return the upstream initialization failure; the server unwinds the failed
generation and its AGP ledger. A host sweep must fail each allocation in an
initial enter, then prove cleanup and a fresh open/enter/destroy succeed.
Optional cursor/XVideo/DGA allocation failure may keep the screen usable.
No allocation failure may leave the saved firmware state replaced after the
instance is destroyed.

Native VBE DDC is an opt-in shared server capability, separate from native
mode programming. The Intel legacy driver uses the pinned server's actual
VBEInit/vbeDoEDID/vbeFree sequence, through the existing firmware broker
callbacks and checked low-memory allocations. No BIOS is executed without
that complete capability; no firmware mode switch is offered implicitly.
The pinned EDID parser is shared, with header/checksum validation before
parsing, and base-block ownership held by the X allocation ledger. Display
mode/timing policy remains the platform monitor service's decision.

An expired/synthetic engine wait is never teardown authority. After any
engine timeout the Intel port refuses VT leave, close, layout replacement
and destruction until the platform's optional gpu_quiesce callback proves
that all GPU/3D users of these mappings and AGP objects have stopped. This
callback belongs to the single kernel display/DRM owner and must complete
within its bounded stop budget; absence/refusal retains the whole instance,
mappings and AGP ledger. It must not revoke them before returning. The
server must not call the driver's unbind/restore/free callbacks on refusal.
No second owner or reset recipe is implemented by the DDX.

The native DDC views select `vbe.c` from its beginning through the complete
`vbeDoEDID`, ending before `GET_UNALIGNED2`; the rest remains the firmware
profile's service. `interpret_edid.c` is imported byte for byte from the
same verified 1.7.7 archive. The generated parser renames its unchecked
entry to `xddx_parse_edid`; `xf86InterpretEDID` checks the base block first.
Its original floats remain floats; the shared runtime adds binary32
conversion/arithmetic, checked differentially against the host. The native
monitor service records the original physical dimensions and passes the
validated 128-byte block synchronously to `monitor_edid`. Optional
`mode_allowed` and `timing_allowed` veto default modes before hardware use.
Round 3 adds the pinned server's full base-block modeline catalogue below;
extension transport and mobile gen2/gen3 output discovery remain in the
upstream UXA/KMS path.

### Cross-lane interfaces still required

The [Linux 6.1 i915 documentation](https://docs.kernel.org/6.1/gpu/i915.html)
describes shared display/GEM driver infrastructure and symmetric ownership
of hardware access. The exact calls below are read from the pinned Intel
2.21.15 `src/uxa/{intel_driver,intel_display,intel_memory,intel_batchbuffer}.c`,
not inferred from another chipset's API. The integrated fx-i915/gpuplat
GEM/GT implementation and shared KMS core are present. An agreed native
libdrm-intel display transport and the i915 module's KMS provider remain.

| Owner | Required contract |
| --- | --- |
| Kernel AGP / fx-legacydrm | Implement the existing `xddx_services.agp_*` callbacks against the same kernel AGP context as Mesa i810. Types 0 normal, 1 local dcache (optional), 2 physical contiguous cursor; exact key/size/physical address and bind/unbind accounting. `ciuki_agp_drm_alloc(bytes, handle)` currently exposes only normal memory and cannot supply type 2. Keep pins on failed cleanup. |
| Display owner / fx-gpuplat | Supply existing leased map/port/config/clock services, `host_config_read`, firmware broker real-page callbacks and `monitor_edid`/mode/timing policy. `gpu_quiesce(ctx)` returns 0 only after all 2D/3D GPU access stopped and keeps backing/leases through saved-state restore. A timeout or lease revocation returns an error with every object retained. Serialize Mesa stop, DDX leave, firmware/DOS, DDX enter and Mesa resume under that owner. |
| fx-i915 | One authenticated native display DRM context, shared by UXA and Mesa, with generation and lifetime references. Provide ioctl, CPU/GTT mmap/unmap and event/poll transport for compatible complete libdrm-intel (>=2.4.29) and libdrm (>=2.4.20). The DDX borrows it instead of opening a second card/master. Errors must remain negative errno; no success stubs. |
| fx-i915 GEM | Actual BO create/close, pwrite/pread/mmap/GTT mapping, domains/cache publication, tiling/swizzle, busy/wait, relocation/aperture validation, execbuffer and throttle. Intel batch submission uses `drm_intel_bo_mrb_exec`; i865 restricts its batch to one 4 KiB page in upstream `bo_alloc`. Preserve this code. |
| fx-i915 KMS | GETRESOURCES/CRTC/CONNECTOR/ENCODER/PROPERTY/BLOB/FB, SETCRTC, ADDFB/RMFB, cursor/move, gamma, connector properties/DPMS, pageflip and DRM event delivery, master borrow/release, original console state restore. `intel_mode_init` uses KMS even on gen2; a legacy MMIO fill engine cannot supply it. |
| Shared xddx server ABI | The unified server has pinned CRTC/RandR headers, native CRTC/output bookkeeping, CPU pixmap/private lifetimes, regions and the XVideo clip helper. This continuation supplies the shared FB bit engines and native color-key fill. Still required: complete Screen/GC/window CPU dispatch, Render picture/glyph/transform/composite, Damage/DRI2, UXA's RandR property and event paths. `uxa.c`, `uxa-accel.c`, `uxa-render.c`, `uxa-glyphs.c`, `uxa-unaccel.c` remain uncompiled; GEM BO access also needs the native display transport. No per-card substitute server is added. |

The next dependent implementation step is the shared UXA server vocabulary
and complete libdrm-intel transport, then compilation of **all** C files of
`src/uxa/Makefile.am` with the selected features (not only the i830/i915
render emitters), followed by actual upstream model sequences and native
owner wiring. Until that exists the candidate refuses gen2/gen3 before any
register/AGP operation. This is an integration dependency record, not a
request to change the upstream pin or to weaken the lane's acceptance gate.

### Round 3 independent completion contract

The primary pinned X server sources `hw/xfree86/modes/xf86EdidModes.c`,
`xf86Modes.c`, `xf86cvt.c`, `xf86gtf.c` and `common/xf86Mode.c` define the
native monitor catalogue: established/DMT, standard GTF/CVT, detailed
and descriptor timings, deduplication, preferred modes and monitor ranges.
Use that code in the shared native server, with checked allocation returns,
rather than restricting Intel to the default mode table. The original
`ddc/ddcProperty.c:xf86SetDDCproperties` calls `xf86EdidMonitorSet` before
installing X properties; the native profile needs that catalogue call and
has no X clients/root-window properties. Keep the existing monitor service's
veto and reject malformed/unsupported modes before any register programming.
The full base-block catalogue is independent of GEM/KMS; extension-block
transport and mobile UXA output discovery remain dependencies.

Sources: [X.Org server release index](https://www.x.org/releases/individual/xserver/),
[pinned 1.7.7 archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
[X.Org lifecycle/mode validation](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The cgit source browser was unavailable; inspect byte-verified files from the
cached primary archive, not a newer server. Preserve the GTF algorithm's
round-to-nearest calls through the same newlib fdlibm release as the PLL
logarithm, and check the freestanding result for FPU and symbol collisions.
Host evidence must exercise actual non-default modelines, duplicate/default
selection, monitor-range/policy refusal, malformed descriptors and every
allocation ordinal, then rerun the existing DDX ports.

The native 2D/3D handoff uses the upstream legacy driver's
`I810DRISwapContext` DRI_3D_SYNC action: `I810RefreshRing` reads the shared
head/tail and recalculates software ring space. The native display owner
serializes `intel_ddx_handoff_3d` and `intel_ddx_handback_2d` with Mesa. The
first flushes 2D and suspends DDX entry points; the second requires the
existing `gpu_quiesce` stop proof, refreshes the ring with the original
routine and flushes before enabling 2D again. No new ring, GTT or DRM device
is created. Failed proof leaves 3D ownership and all backing retained.
Close while handed off also requires this proof before the upstream saved
state restore. A provider without the stop callback cannot hand off.
This closes the host-side ownership seam only: shared real ring/backing,
DRI1 DMA/SAREA/IRQ/pageflip and Mesa integration still belong to the agreed
legacy DRM context and must be completed before production admission.

The pinned monitor helpers also need bounded decoder corrections before
use with arbitrary EDID: descriptor standard timings contain six records,
not the base block's eight, while the pinned ABI stores only five; established-III must include bit zero and bound
its reserved tail bits to the actual DMT table; CVT descriptor codes start
at byte 6, use a four-bit height shift and aspect bits 3:2. These are
byte-layout/array-bound corrections, with unchanged timing generation.
They are checked against the primary Linux v6.1
[`drm_edid.c`, drm_cvt_modes/do_established_modes](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_edid.c)
and its [EDID layout](https://raw.githubusercontent.com/torvalds/linux/v6.1/include/drm/drm_edid.h),
then enumerated in the generated-view ledger and host-tested, including
last-slot descriptors and reserved timing bits. A base-only raw block never
authorizes scanning advertised but unread extension bytes.

### Round 4 shared object lifetime contract

The next independent UXA prerequisite is real CPU pixmap and DIX private
storage, shared by all native DDX ports. Import the pinned 1.7.7
`dix/privates.c`, the generic callback-manager section of `dix/dixutils.c`,
`dix/pixmap.c`, the create/destroy section of `fb/fbpixmap.c` and
`miModifyPixmapHeader` from `mi/miscrinit.c`. Keep pristine source bytes and
notices in the existing X server inventory, with deterministic compilation
views and an exhaustive adaptation ledger. These routines establish real
reference counts, per-object private ownership, scratch-header reuse and
pixel storage; they do not provide Render, GC drawing or GEM/KMS.

Use the pinned DrawableRec/PixmapRec fields and 32-bit scanline padding.
Reject negative/oversized geometry, unsupported depths/bpp and arithmetic
overflow before allocating or modifying a header. The screen pixmap still
borrows the provider's framebuffer and must never free it. Heap pixmaps own
their inline pixels; replacing their CPU pointer never transfers ownership
of external pixels. A scratch header borrows pixels and is detached before
being cached. Shared generation cleanup releases scratch headers and object
privates before the heap ledger releases a screen configuration.

Use the actual 1.7.7 int-pointer DevPrivateKey API (the Intel compatibility
header selects it), including requested zeroed storage, init/delete callbacks,
growth and reset. Unknown/invalid keys and resource types fail recoverably;
unsupported object offset types report -1, with no invented window/GC ABI.
Allocation failures preserve old tables/slots and permit retry. Callback
deletion during dispatch follows upstream deferred deletion, without invoking
callbacks already deleted by an earlier callback. Global descriptors and
callback-list tracking belong to the one driver instance rather than an
evictable screen allocation owner. Reset descriptors only after freeing all
object privates; clear descriptor sizes/callbacks before key reuse.

Sources: the [pinned primary archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
listed in the [official release index](https://www.x.org/releases/individual/xserver/),
and the [X.Org lifecycle design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
Exact code/layouts use 1.7.7; the online design describes 1.9.3. Intel's
pristine `src/uxa/{uxa,intel_uxa}.c` and `src/compat-api.h` establish this
dependency independently of DRM. Host gates must exercise real pixels,
refcounts, scratch reuse/failure, callback mutation, key/table growth,
every allocation failure, reset/reopen and generation teardown. UXA remains
unadmitted until its remaining server and DRM dependencies are implemented.

The changed object/stack layout exposed a shared XVideo enumeration defect
under the Mach64 regression: `xf86XVListGenericAdaptors` returned zero without
initializing its output. The pinned `hw/xfree86/common/xf86xv.c` initializes
`*adaptors = NULL` before enumeration. The native no-client implementation
must do that too; a caller may free the returned empty list. Test this
output contract directly and keep all existing Mach64 register goldens.

### Round 5 shared clipping contract

UXA uses full y-x-banded regions, not an extent-only clip. Replace shared
shallow copies/no-op release/empty-as-one-box macros with the pinned X server
1.7.7 `regionstr.h` and `mi/miregion.c` routines. Import the pristine files
into the existing source inventory and generate separate compilation views.
The pinned server delegates boolean region operations to pixman; reuse the
repository's exact pixman 0.46.4 `pixman-region.c` integer algorithm with
16-bit coordinates, 32-bit overflow intermediates and the pinned region
record layout. Keep its source bytes/notices unchanged. Generate the integer
view from that source, excluding only floating entry points, bitmap-image
conversion and diagnostic printing, which these server routines do not use.
Do not create another per-card clipping algorithm or another pixman library.

The source decisions follow the [X server 1.7.7 archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
Intel's pristine `src/uxa/{uxa-accel,uxa-render,uxa-unaccel}.c`, the
[pixman primary release index](https://www.cairographics.org/releases/)
and the existing `third_party/pixman/README.md` pin and source hashes.
The internet indices were checked; exact server routine inspection uses the
hash-verified primary archive. This is the same CPU-service separation as
Windows 98 Resource Kit Display Driver Overview, `wrkc24_3.htm:202–212`.
GEM/KMS/Mesa sharing still requires the single fx-i915 context described
above; regions cannot substitute for that transport.

Empty and broken regions need distinct static sentinels. Allocation failure
returns the upstream broken-region signal, retains valid sources, and must
never lead to a panic or an unbounded retry. Use the existing tracked heap
so generation eviction releases driver-private region storage. Bound native
rectangle counts and allocation growth before arithmetic, retain signed
16-bit translation clipping, and test deep copies, aliased boolean operations,
append/validate overlap, unsorted/degenerate boxes, spans, independent pixel
membership, coordinate boundaries and each allocation failure. Run all earlier
native DDX goldens and combined nm/FPU checks. This supplies clipping only;
Screen/GC/Render/Damage/DRI2/CRTC/DRM and production admission remain required.

The first allocation sweep exposes a pinned `miRegionValidate` double-free:
`ri[0].reg` takes the input storage but `badreg` keeps the same pointer and
frees it again on `bail`. Match the already-vendored pixman 0.46.4 validator:
empty the original immediately after transferring it to the work list,
and enter cleanup after a failed union round. This preserves its original
band/overlap algorithm while correcting temporary ownership on OOM.
The same failure sweep also finds lost temporary storage in pinned
`miRegionOp`: it returns directly after an allocation failure and ignores
append/overlap callback errors. Follow pixman's common `bail` path for all
these cases, free the detached old destination there, and mark the result
broken before any coalescing can access failed storage. Keep this correction
in the deterministic view, with every upstream change in PATCHES.md.

The newly usable region intersection also permits the original pinned
`xf86XVClipVideoHelper` in `hw/xfree86/common/xf86xv.c` to replace the native
unconditional-success placeholder. Use the original source/destination
16.16 scaling, source-limit rounding and in-place region intersection.
Reject empty/broken regions, nonpositive dimensions, disjoint destination
or source bounds and unrepresentable 16.16 source spans before arithmetic.
Replace signed source shifts with multiplication and use a wide delta to
avoid overflow; return failure if region intersection fails. Preserve holes
in the original clipping region and verify scaling, negative source clipping,
empty/refused inputs and intersection OOM. Color-key painting still needs the
shared GC renderer; supplying clipping does not claim that renderer exists.
A YXBANDED rectangle list with zero-sized entries can leave just one valid
box. Normalize it to the compact one-box representation before returning,
as pixman's init_rects does, rather than leaving a noncanonical allocated
one-box region. Cover that case and append-to-self/overlap validation.

## Continuation on the unified server

The shared server remains the only owner of CPU drawing services. Import
the pinned 1.7.7 FB bit operations (solid, blit, tile and stipple, including
packed 24 bpp) there once, with their original raster-operation tables and
bit-order macros. The native target is little endian with 32-bit bitmap
padding. Do not replace these algorithms with per-card drawing code or a
system libpixman dependency. Keep each original source in the existing
hash inventory, and enumerate compilation-view changes in PATCHES.md.

The callable native boundary validates pixmap storage, pitches, bit depths,
rectangle bounds and clip regions before invoking the FB routines. It must
handle overlapping copies with the upstream reverse/upsidedown ordering,
all 16 GX operations and plane masks. Clip regions keep their holes. Bad
inputs return negative errno without touching memory. The XVideo color-key
helper can use this shared solid-pixmap operation for the native screen;
it must require active VT ownership and never draw after a lease/fault or
while Mesa borrows the device. This supplies bitmap primitives only; full
GC/window dispatch, Render, Damage and DRI2 remain explicit services.

Evidence: independent per-pixel truth-table and snapshot-copy oracles for
1/8/16/24/32 bpp, pitch padding and guards, clipping holes, every GX/plane
mask and overlap direction; source inventory and deterministic generation;
all previous Intel/shared/other-DDX host gates; one-server link, undefined
symbols and no-FPU checks. Measure the Intel driver's own target sections
separately from its shared-server dependency and the combined reachable
object. Do not admit an incomplete UXA port based on these primitives.

Current i915 integration is no longer absent: `intel2d/i915/i915_port.h`
and `linuxdrm/linuxdrm.h` provide GEM/GT device/files/ioctl services. Its
probe explicitly selects the GEM/GT subset, rather than the full display
initialization and KMS ioctl contract required by `intel_display.c`.
Use that existing owner for the eventual display-context transport;
never add another device, master or GTT publisher in the DDX.

### Round 6: shared GC rectangle and span dispatch

The next independent CPU service is the pinned FB rectangle/span clipping
dispatch, used by `uxa-unaccel.c`. Import `include/gcstruct.h`,
`fb/fbfillrect.c` and `fb/fbfillsp.c` from the same retained 1.7.7 archive.
Replace the abbreviated native GC/GCOps vocabulary with the complete pinned
records, checked against their original declarations at both pointer widths.
Keep these records private to xddx; this changes no SDK or kernel syscall ABI.

The native checked boundary borrows a GC synchronously and accepts pixmaps
only. Its composite clip is already in drawable coordinates; intersect a
temporary copy with the pixmap bounds, leaving caller state untouched.
Validate the complete batch, GC, storage and pattern before drawing. Retain
the pinned rectangle/span clipping loops and dispatch their clipped boxes
to the existing shared bitmap engines. Propagate each engine/access error
immediately. Do not publish a partial GCOps table as a complete renderer.
The normal void FB entry points may latch a server fault on an error; the
native entry points return the actual errno. No panic or silent successful
fallback is appropriate. Empty batches and clips perform no drawing.

Patterns use the existing GX/plane-mask, origin, alias and ownership rules.
Solid tiles (`tileIsPixel`) use the tile pixel. Span coordinates are already
translated, as in the original FB API; rectangle coordinates are drawable
relative. Bound counts and span arithmetic before entering the original
loops. Allocation failure during clip intersection must leave pixels and
the caller's region/GC unchanged. A later lease/sync failure may stop a
partially executed batch and must never execute subsequent boxes.

Sources: the [original X server 1.7.7 release](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
(exact local archive checked against its inventory), Intel's pinned
`src/uxa/uxa-unaccel.c`, the [official release index](https://www.x.org/releases/individual/xserver/)
and [DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The latter documents server 1.9.3, so the pinned records remain authoritative.
The owner's read-only Resource Kit `wrkc24_3.htm`, Display Driver Overview,
supports shared CPU drawing services; it supplies no X.Org layout authority.
The [Linux 6.1 i915 contract](https://docs.kernel.org/6.1/gpu/i915.html)
still requires the single GEM/display owner; these CPU services do not
resolve KMS, authenticated BO transport, GC/window lifetime, other GC
operations, Render, Damage or DRI2. Whole UXA remains uncompiled and outside
production admission until those services exist.

### Round 7: shared native scratch GC and client clips

Before implementing the next UXA prerequisite, compare the pinned
`mi/migc.c` pixmap composite-clip branch and region destruction routines
with the shared server. The server currently has borrowed GC fills, but no
owned scratch GC or client-clip lifecycle. Import the original file and
compile its pixmap composite branch once, with checked allocation and
intersection returns. Keep the original clipping/origin algorithm and
copyright; do not fabricate the absent Window subtree.

Add a private checked native scratch-GC API: allocate and track per screen,
clone borrowed region/rectangle client clips, copy clips independently,
recompute composite clips before every checked fill, and free GC regions
and DIX privates before screen pixmaps at generation teardown. Preserve the
old clip on failed replacement and the old composite on failed validation;
the failed draw must return before pixels change. NULL client clip means
unclipped; an empty region means draw nothing. Clip origins remain signed
16-bit X coordinates, with the original local-pixmap branch leaving the
client region unchanged. Patterns/fonts/dashes are borrowed; these scratch
objects install no partial GCOps/GCFuncs table and do not claim complete
protocol GC/Window or UXA support. Existing synchronous borrowed GCs remain
supported, without retaining or rewriting them.

Use independent pixel tests for clipping holes/origins and distinct empty
clips, plus every allocation failure ordinal, retry, deep-copy isolation,
DIX private callbacks and generation cleanup. Continue the existing access,
VT/lease and damage gates. This is shared server glue, with no public ABI
change and no second DDX server. Primary sources: the
[original X server release](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
[original Intel release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2)
and [i915 documentation](https://docs.kernel.org/6.1/gpu/i915.html).
The owner's read-only Resource Kit Display Driver Overview again supports
the common CPU drawing boundary; it supplies no X record specification.

### Round 8: bitmap client clips through the shared FB converter

Research of the retained original 1.7.7 `fb/fbpixmap.c` and `mi/migc.c`
shows that MI converts bitmap client clips to regions immediately. The
shared server already imports that entire original FB file but only builds
its pixmap allocation/destruction routines. Compile its bitmap scan/run and
vertical band coalescing algorithm once as a separate generated unit.
Retain the original bit-order macros and copyright. Check the broken-region
allocation sentinel and every ADDRECT growth failure before writing boxes;
release the temporary region on failure. Omit debug-only fatal assertions.
The native wrapper validates depth/bpp 1, aligned padded storage, local
coordinates and shared framebuffer-access rules before reading any bits.
Its errno-returning API publishes an output region only on success.

A managed scratch GC can borrow a bitmap synchronously, convert it, then
replace its old client region only after success. NULL clears the clip;
an all-zero bitmap installs an empty region, preserving the existing
empty-versus-unclipped distinction. Never retain, modify or destroy the
borrowed pixmap; later bitmap changes cannot alter the installed region.
Expose the original fbPixmapToRegion name and Screen.BitmapToRegion hook
for server users, with NULL on error. This is not a protocol ChangeClip
implementation: DIX resource/refcount ownership remains a separate task.

Verify bit transitions at word boundaries, final-word padding, extra pitch,
vertical coalescing, empty/full masks, independent pixel membership and GC
origin/fill behavior. Sweep every converter allocation failure, retaining
old client/composite regions and source bytes, then retry and tear down.
Reject wrong depth/screen/storage and stale or revoked framebuffer aliases.
Keep the single server, no new public ABI/panic path, and existing gates.
Primary sources: [original X server release](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2)
and [release index](https://www.x.org/releases/individual/xserver/),
[pinned Intel release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
(the online text describes 1.9.3, not the pinned records), and
[Linux 6.1 i915](https://docs.kernel.org/6.1/gpu/i915.html).
The actual i915 device still selects GEM/RENDER, without MODESET; bitmap
clipping supplies no KMS/BO transport or production-owner integration.
The read-only Resource Kit `wrkc24_3.htm` describes common in-memory DIB
services and initialization-failure VGA recovery; it is not an X ABI source.

## fx-intelops audit and typed AGP transport (2026-12-03)

The statements above that i915 has no KMS provider describe the earlier
integration state. They are superseded by `f7-family-intel-gen2-gen3.md`
sections 22–25 and `gpu-platform-complete.md` section 25 and its shared
native-services amendment. The current module's `device.c` declares
`DRIVER_GEM | DRIVER_RENDER | DRIVER_MODESET | DRIVER_ATOMIC`; `probe.c`
removes MODESET/ATOMIC only when the owner does not lend the display.
The persistent owner already lends the display and owns the console's
publication, firmware hold and upstream suspend/resume. Do not create a
second i915 device, GTT allocator or modesetting implementation for UXA.

Research before the new glue used the pinned original Intel 2.21.15
`src/legacy/i810/i810_memory.c` (normal memory, optional local dcache and
one/four-page physical cursor allocations), `src/uxa/Makefile.am`,
`intel_driver.c`, `intel_display.c` and `intel_batchbuffer.c`. Gen2/gen3
use UXA over libdrm-intel GEM and KMS; i865 keeps the upstream single-page
batch restriction. i810/i815 use the separate legacy i810 DDX and DRM,
not i915's KMS path. The exact upstream sources remain the retained
[Intel release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[Linux 6.1.100 agpgart/DRM sources](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp?h=v6.1.100)
and [libdrm release](https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2).
Online exact-file fetches failed; the published
[DRM ownership documentation](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[i915 documentation](https://docs.kernel.org/6.1/gpu/i915.html), libdrm index
and retained pinned source files supplied the cross-check. The read-only
Resource Kit `wrkc24_3.htm:202–214` supplies the common drawing/fallback
policy only.

`ciuki_agp_drm_alloc_typed` now forwards the caller's memory type through
the existing `drm_legacy_agp_alloc` and returns its real handle and physical
address only after success. `ciuki_agp_drm_alloc` remains the normal-memory
wrapper. The same bridge, bind/unbind accounting, GTT range and page pins
serve both APIs. Invalid or wrapping allocation sizes fail before upstream.
No framebuffer, aperture or memory budget is enlarged.

`xddx_kernel_agp_services` installs all seven existing shared callbacks
atomically over that provider. It does not initialize/acquire AGP or replace
an installed callback. The display owner must already have brought up the
matching provider under its device/GTT lease. `ciuki_agp_gart_info` is a
read-only, live `agp_copy_info` snapshot, as the AGPIOC_INFO frontend uses;
this avoids acquiring another owner's bridge for X's pre-acquire queries
and reports current allocations rather than DRM's cached load-time count.
The field mapping follows Linux `frontend.c:agpioc_info_wrap` (the retained
6.1 archive was checked) and X server 1.7.7 `lnx_agp.c:xf86GetAGPInfo`:
vendor/device bridge ID, max/system/used pages, with the shared native
service's existing byte-sized aperture. Partial installations and errors
leave the service record and the owner's context unchanged.

This adapter is a separate kernel glue unit, `xddx/agp_kernel.c`, built
beside the shared kernel services. It is not part of any DDX/server recipe:
those objects import only the callbacks and must retain their existing
undefined-symbol boundary. The combined standalone-port regression rejects
direct kernel AGP imports, so moving these callbacks into `services.c`
(also included by firmware-profile ports) is not appropriate.

The new physical-cursor allocation failure sweep exposed a Linux 6.1.100
leak: `alloc_agpphysmem_i8xx` allocates its physical run before
`agp_create_memory`; failure of the latter loses the run. One listed
`CIUKI_AGP_PORT` hunk releases it using the same single/four-page paths as
`intel_i810_free_by_type`. The local-dcache test exposed a platform bug:
that upstream allocator frees its temporary page array because local
memory has no system pages. `pin_memory` must skip AGP_DCACHE_MEMORY before
dereferencing that array. The RAM-only read/write helpers likewise refuse
local memory before reading the array; the display's aperture remains its
CPU view. Local memory's readiness proof needs no PMM pins. Neither correction changes the upstream allocation
or register algorithms. Provenance: `third_party/linux-agpgart/PATCHES.md`
and `UPSTREAM.json`.

This closes the typed kernel allocation seam, not production admission.
The current i81x AGP range excludes the inherited scanout; the original
legacy DDX binds its own front allocation at zero. Replacing the native
owner still requires the complete GTT/display handover and restoration,
DDX services/broker wiring, shared Mesa ring/SAREA/DMA and pageflip.
The gen2/gen3 DDX still lacks the complete UXA server vocabulary and native
libdrm-intel display transport. A direct compile of pristine `uxa.c`
currently stops at missing `dix.h`; there is no compiled UXA path to admit.
The report contains the per-obligation inventory and exact verification.

Native CPU BO mapping is also an unresolved implementation dependency:
libdrm-intel 2.4.33 `intel_bufmgr_gem.c:1124–1160` uses legacy GEM_MMAP.
The upstream 6.1.100 `gem/i915_gem_mman.c:86–101` returns ENXIO for an object
without `base.filp`; this port's `region.c:119` creates private objects
without that file. The classic SDK personality intercepts this request,
but it is not the native XDDX transport. A direct ioctl binding alone
therefore cannot provide the complete original CPU-map path. Supply the
upstream file/shmem mapping and real memory/VM service with reference and
revocation tests; never return a fabricated successful mapping.

## fx-intelops Round 2: upstream reset and native error notification

The lead's Round 2 decision selects Linux's per-generation behavior. The
retained Linux 6.1.100 `gt/intel_reset.c:681–701` selects `i915_do_reset`
for gen3 and no reset for gen2. Its `intel_gt_reset_global:1287–1313`
already brackets the reset with `intel_display_prepare_reset` and
`intel_display_finish_reset`. Both original display functions are compiled
by the existing module recipe (`display/intel_display.c:873–996`): they
duplicate and disable the current atomic state, then initialize the display
and commit that same state. The earlier report's decision question is
resolved; no new register reset or replacement mode selection is needed.
For gen2 the bracket does not disable CRTCs (`gpu_reset_clobbers_display`
also requires a reset function), and `intel_gt_reset:1142–1148,1204–1206`
wedges submissions through the upstream `__intel_gt_set_wedged`.

Primary online references checked before the glue change:
[Linux 6.1 i915](https://docs.kernel.org/6.1/gpu/i915.html),
[DRM memory management](https://docs.kernel.org/6.1/gpu/drm-mm.html), and the
[pinned reset source](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/i915/gt/intel_reset.c?h=v6.1.100).
The source browser refused retrieval; exact function/line inspection uses
the retained hash-verified 6.1.100 files, with no newer-source substitution.

The port must transport upstream's I915_ERROR/I915_RESET uevents instead
of discarding them, record counters independently of permanent lease
quarantine, and notify the native owner through an optional callback.
The owner records GPU faults with the shared hang diagnostic service.
An explicit owner error entry calls the original `intel_gt_handle_error`
inside the existing DRM operation boundary; automatic heartbeat recovery
uses the same path. Neither an error event nor a software wedge is an idle
proof or authority to free backing. Host models must verify the original
reset bracket, current-mode restoration, subsequent submissions, gen2's
no-reset/wedged state, display services after wedging, and failure retention.
This does not close P4e, the missing full UXA/native BO transport, or i810
ownership admission; those remain the directive's dependencies.

### Round 2 continuation: reset failure and retained display backing

The production-owner fixture must exercise the callback and console
publication, in addition to the module-only reset tests. Successful gen3
reset and gen2 wedging preserve the framebuffer, mode and generation;
the native diagnostic runs while CPU console drawing is excluded. Gen2
wedging still permits software drawing and DPMS, and never proves idle.

The pinned `gt/intel_reset.c:1151–1160` disables display interrupts before
`do_reset`, but its failure jumps to `taint` without enabling them again.
`intel_display_finish_reset` still commits the saved state. A 945GM model
with both pipes active then reports missing flip completions and warnings
from `i915_irq.c:561,584`; later display operations time out. The same
ordering is visible in the
[upstream reset source](https://code.googlesource.com/linux/torvalds/linux/+/24a0b5e196cf70ccff97bc0add6fa7178ad50cc4/drivers/gpu/drm/i915/gt/intel_reset.c),
cross-checked against the retained 6.1.100 file. This is an unresolved
failed-reset display-recovery path, not evidence that successful reset
requires another mode selection. No replacement reset or interrupt
sequence is introduced. Platform teardown must refuse a display whose
upstream interrupt service remains disabled, retaining the framebuffer,
module and outstanding display state even after the render engine retires.
The owner may continue CPU access to the retained console. Qualification
of other display services after this failed gen3 reset remains open.

The continuation also corrects the native diagnostic's kernel string call
and its staged import audit. The overlay's scalar buffer access proves
membership in a retained aperture view or module RAM run without calling
`virt_to_page` speculatively on ROM pointers. The original ROM/VBT reads
therefore no longer emit page-service warnings. These are platform glue
changes; the upstream reset and display algorithms remain unchanged.

### Round 2 overlay and interrupt transport

The module now compiles the complete Linux **6.1.100**
`drivers/gpu/drm/i915/display/intel_overlay.c` from the pinned release
(SHA-256 `86d8e6405b71f30517736b0537c135df33337d2dc23e054346f147f4f358c141`).
The retained file is pristine; compilation applies listed patch 0004 to
promote source-plane extent arithmetic before its BO-size comparison.
The existing module owns setup, attributes, scale/filter registers, flips,
off/reset and cleanup through that original unit. Glue supplies scalar
access to its retained register BO and the original 830M bridge clock-gate
workaround under the display lease. The host model executes packed and
planar frames, exact-end and invalid extents, attributes and cleanup on
all ten gen2/gen3 display IDs. This closes the module overlay path only;
the complete 2.21.15 UXA/XVideo caller and physical cursor objects remain
dependencies, the latter needing the original shmem conversion path.

The owner's PCI INTx line reaches the existing shared interrupt service.
Only a successful attachment proven by that service permits upstream IER
enables. Without a route, IER stays clear and the same upstream handler is
polled. The 915G fixture covers both cases, GPU submission, firmware
suspend/resume and balanced detach. This is a platform transport test;
it provides no physical IRQ or other-board qualification claim. No second
interrupt handler or register recipe is introduced.

Provenance and compilation changes are recorded in the existing
`third_party/linux-i915-6.1.100/{UPSTREAM.json,PATCHES.md,SHA256SUMS}` and
the module's `build.py`. The whole-unit source is the
[pinned Linux stable release](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/i915/display/intel_overlay.c?h=v6.1.100),
checked locally against the retained inventory when the browser endpoint
was unavailable. The upstream Intel caller remains the
[2.21.15 release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2).

## fx-intelops Round 3: failed reset and resident GEM backing

The lead's Round 3 decision resolves the failed-reset question without an
upstream sequence change. Linux 6.1.100 `gt/intel_reset.c:1151–1160`
disables interrupts, calls `do_reset`, and on failure jumps to `taint`;
`1204–1206` wedges the GT and runs `reset_finish`. The enclosing
`1287–1313` still calls `intel_display_finish_reset`. Its original body
(`display/intel_display.c:943–996`) reinitializes display hardware, clocks
and hotplug and commits the saved state; it does not enable interrupts.
Consequently this failure keeps the CPU console and all backing retained;
no extra interrupt-enable or reset sequence is authorized or added.

Before continuing the interrupted resident-file implementation, the pinned
[Linux shmem source](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/mm/shmem.c),
[GEM documentation](https://docs.kernel.org/6.1/gpu/drm-mm.html) and
[i915 documentation](https://docs.kernel.org/6.1/gpu/i915.html) were checked.
The full pinned `gem/i915_gem_shmem.c` and `gem/i915_gemfs.c` replace
`region.c`'s private system objects. The shared platform service supplies
resident pagecache references, zeroed pages from the existing budgeted page
allocator, address-space write operations and truncation. It has no swap
device and refuses writeback by retaining/redirtying pages, as Linux shmem
does with no swap. No GTT or graphics algorithm belongs in this service.
The driver's hugepage mount is unused upstream on gen2/gen3 without an
IOMMU; unavailable mount services must fail explicitly. The source lists,
hash inventories and adaptation ledger must cover both complete new units.
Physical-cursor conversion and native CPU mapping require independent
lifetime/failure fixtures before they can be claimed complete. This work
alone does not admit UXA or the legacy i810 DDX as the production owner.

Cursor inspection also exposed a shared DMA contract gap. Linux's
[DMA guide](https://docs.kernel.org/6.1/core-api/dma-api-howto.html#using-consistent-dma-mappings)
guarantees order-aligned coherent allocations. The original physical-cursor
allocator relies on that guarantee; the platform previously requested
unaligned PMM runs. Use the existing PMM aligned-run search for normal RAM
as well as ISA RAM and request order alignment at the shared DMA boundary.
Keep the same zones, budget, pins and release path; test an occupied leading
page so an accidentally aligned first allocation cannot conceal the defect.

Round 3 host evidence exercises the original cursor ioctls on all ten chip
models: physical conversion on 830M/855GM and gen3, GGTT on 845G/865G,
image bytes, signed positions, disable, permission refusal, writes/reads and
replacement failure. The original routines exposed two OOM ownership bugs:
shmem SG population lost pins when allocation failed within its first
contiguous segment, and physical conversion lost the SG allocation on a
page-read error. Listed patches 0005/0006 fix those error exits only.
Shared tests cover cache identity, zeroing, dirty/write operations, partial
and whole-page truncation, references surviving final fput and allocation
failures with cleanup/retry. The model's unfenced aperture views now alias
the physical-memory memfds even across scattered pages; CPU and GPU writes
are checked through the same console mapping. Fenced-view fixtures keep
their existing tiling/swizzle transport.

The legacy GEM_MMAP ioctl now reaches `vm_mmap` because its real shmem file
exists. That platform operation still returns `-ENODEV`; no kernel pointer
is exposed to a user process. MMAP_OFFSET CPU and GTT mappings retain their
real fault, lifetime and revocation path. Thus the shmem prerequisite and
module cursor path are implemented; the native libdrm-intel transport,
complete UXA, production i810 handover/DRI1 and DDX/master composition remain
unfinished. The ledger records host evidence with all Intel tiers partial.

The resident service also follows
[`mm/shmem.c:1362–1367`](https://github.com/gregkh/linux/blob/v6.1.100/mm/shmem.c#L1362-L1367):
both no-swap writeback cases redirty the page; reclaim returns activation
with the page locked, while ordinary writeback unlocks it and returns zero.
Shared tests exercise both outcomes without discarding the cached bytes.

## fx-intelops Round 3 continuation: whole-aperture handover and file VMAs

The legacy front buffer in Intel **2.21.15**
`src/legacy/i810/i810_memory.c:87–108` binds its system allocation at zero.
Linux **6.1.100** `drivers/char/agp/intel-gtt.c` performs the scratch clear
and insert/remove programming. The earlier preserved-scanout range cannot
serve this layout. A whole-display borrower now uses
`ciuki_agp_i81x_handover_begin/end` in the same provider, with the private
`drivers/agp/i81x_owner.h` contract. The caller retains the display
transaction and PCI/MMIO/aperture leases, excludes CPU presentation and
firmware, and supplies live access and bounded GPU-stop proofs. Begin runs
these proofs before saving all 16,384 firmware PTEs and lending the range
to the upstream allocator. The enabled firmware table/root stays in place;
there is no second allocator or publication algorithm.

End requires another stop/access proof and the original DDX's complete
AGP cleanup. It refuses live DRM or user allocations. It restores every
saved PTE bit, flushes and reads back the complete table and unchanged root
before shutting the provider down. Failed proof/readback retains the
snapshot, scratch/backing and leases for retry. Unchecked shutdown cannot
bypass this obligation. Four chip models cover repeated 32/64 MiB
sessions, front-at-zero and the last cursor page, and inject failed stop,
access, allocation, map and restore readback. A combined fixture executes
the original eight-source DDX on the real agpgart provider: its aperture
aliases the provider's physical pages, and fill/copy/DPMS/LeaveVT precede
full firmware-translation restoration. This proves the handover and the
non-DRI DDX composition on the host. It does not supply the uncompiled
`i810_dri.c`, real DRI1 ring/SAREA/DMA ages/pageflip or production registry
replacement. The incumbent's real display transaction remains the caller's
integration responsibility.

The shared DRM layer also implements implicit file VMAs for the unchanged
`gem/i915_gem_mman.c:61–138` GEM_MMAP ioctl used by libdrm-intel **2.4.33**
`intel_bufmgr_gem.c:1124–1160`. `linuxdrm_ioctl_mapped` lends an explicit
caller VM transport to that invocation; ordinary ioctls still refuse this
operation instead of returning a kernel pointer. The resident file installs
its real pagecache fault service. Mappings use the existing VMA list,
file references, page collector, cache types, device-hold gates and
address-space revocation. A copied mapper record owns each distinct CPU
alias; failed release retains it and prevents close. Final unmap removes
the record before the last file put can truncate/revoke its pagecache.
The native mmap lock/lookup operations run under the existing serialized
DRM reservation, including upstream's post-mmap WC protection change.
Before a native fault converts a resident page from WB to WC/UC, the
shared service revokes older aliases of that file page. Their next fault
uses the run's applied type, even if the older VMA requested WB. This
preserves the existing one-type-per-page contract; changing only the
direct map would leave an installed WB alias. The transport's revoke
callback cannot re-enter DRM or release a VMA. Linux's
[PAT driver API](https://docs.kernel.org/6.1/x86/pat.html#advanced-apis-for-drivers)
requires changing RAM's type before exporting it and avoiding conflicting
aliases; the platform retains its existing cache-control implementation.

The `native-mmap` model invokes the original ioctl, faults real shared
physical-page aliases, and tests subranges, zeroed backing, CPU/PREAD/
PWRITE visibility, separate views, map/release failure, hold/revoke/refault,
WB/WC and no-PAT refusal, handle-close lifetime and balanced final cleanup.
It also tests WB and WC aliases of the same page, with revocation before
the new cache type and shared bytes after both refault. The optional
`test_i915_port.py --native-bufmgr` caller gate compiles all five original
`libdrm_intel_la_SOURCES` from 2.4.33 (`intel_bufmgr.c`,
`intel_bufmgr_fake.c`, `intel_bufmgr_gem.c`, `intel_decode.c`, `mm.c`),
without the SDK CPU shadow. Its host transport reaches the original
GEM/file mapping and request stack; this does not install a production
kernel mapping callback or the shared XDDX master/file transport.
All ten gen2/gen3 models pass the original library's old 32-byte mmap
record (zero-extended by the unchanged DRM core), map failure/retry,
nested/cached maps, shared bytes, reloc/exec/wait drawing into the mapping,
hold/revoke/refault and complete VMA/file cleanup. All five units link;
raw `nm -g --defined-only` finds no duplicate strong external definition
against the provider/layer or the other linked objects. The fixture
forbids physical PCI discovery and GTT mmap; it selects the GEM CPU-file
route. It also runs with the existing `--mesa` family gate.
This closes the shared implicit file/VMA operation. Production native
libdrm-intel still needs its kernel VM callbacks and full file/master/
event binding through the one `xddx/drm.c`; no operational UXA admission
is inferred from the model. The remaining full UXA/cursor/overlay,
DMI/OpRegion, WGL/presentation and DOS-session composition obligations
continue to apply in directive order. No support tier is promoted.

Primary sources checked against the pinned bytes:
[Intel release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[agpgart 6.1.100](https://github.com/gregkh/linux/blob/v6.1.100/drivers/char/agp/intel-gtt.c),
[libdrm release](https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2),
[shmem_fault/shmem_mmap](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/mm/shmem.c)
(1954–2013, 2151–2165),
[DRM memory](https://docs.kernel.org/6.1/gpu/drm-mm.html) and
[master ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication).
The source/archive browser endpoints for the pinned GPU files refused
retrieval; exact driver inspection uses the retained hash-verified files.
The read-only Resource Kit `wrkc24_3.htm:202–214` supports common drawing
and initialization-failure fallback policy, not Intel register sequences.
The source pins, upstream file bytes and existing build-time patches stay
unchanged. This continuation changes platform glue and host fixtures only;
its adaptation records are in the existing Linux/DDX inventories.

## Round 3 continuation: native primary files on the persistent provider

The shared native file personality now connects `xddx/drm.c` to the
already bound Linux DRM provider through `linuxdrm/native_ddx.c`.
`intel_i915_ddx_services` installs it only on the persistent i915 owner,
with the current binding generation and complete caller VM callbacks.
It neither probes PCI nor binds another device. The native first file
uses `linuxdrm_open_display`; additional primary files use upstream's
master/magic authentication. Drop/set master, GEM ioctls, complete-event
reads and actual poll readiness remain the original DRM operations.
The existing owner excludes and republishes its console at those calls.
Native shutdown refuses outstanding files and mappings before removing
the module or unregistering its console provider. Binding identity is
independent of a later scanout generation.

The original libdrm-intel 2.4.33 CPU map operation returns the address from
GEM_MMAP directly; it does not call mmap on an offset afterwards
(`intel_bufmgr_gem.c:1124–1160`, unmap at 913–917/1001–1006).
The unified server therefore reserves an implicit mapping record before
ioctl dispatch. A returned alias remains recorded even if a later ioctl
step fails. An error with an alias is never retried. Checked unmap and
close failures retain their records; generation teardown releases maps
before files. Binding contexts, files and mappings have monotonic opaque
identities; neither recycled heap storage nor a reused owner record can
make an old service open a new binding. Explicit GTT
mappings use the same file/VMA alias service through
`linuxdrm_map_mapped`, preserving 64-bit byte offsets on i686 until the
layer validates/converts them to page offsets. There is no BO shadow or address substitution.
The added records and hooks are private; no ABI/SDK number or header
changes. No original driver algorithm or source pin changes.

The provider's outer operation hook can report console publication or
retirement failure after its DRM operation has consumed the Linux object.
The native transport propagates that owner result. Failed open retains
its cleanup token in the shared server, while failed close/unmap keeps a
token marked as already released. A retry removes that token without
releasing a Linux file or VMA twice. A refused shutdown, including an
unrelated render file, preserves the installed native service for re-entry.

Primary references rechecked before this glue:
[Linux 6.1 primary files/master](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[GEM memory](https://docs.kernel.org/6.1/gpu/drm-mm.html),
[PAT aliases](https://docs.kernel.org/6.1/x86/pat.html#advanced-apis-for-drivers),
[original libdrm 2.4.33](https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2),
[original Intel 2.21.15](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[Linux 6.1.100 shmem](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/mm/shmem.c).
Exact master/event code is the retained 6.1.100
`drm_auth.c:165–348`, `drm_file.c:563–660`; the unchanged Intel
GEM_MMAP implementation is `gem/i915_gem_mman.c:61–138`.
The official DRM VMA-offset documentation and retained
`drm_vma_manager.h:31–42` distinguish a 64-bit byte offset from an
unsigned-long page offset. The explicit native entry preserves that
distinction; the ten-chip model checks a GTT byte offset above 4 GiB.
The archive/file endpoints which refused retrieval were checked against
retained hash inventories. The local Resource Kit Display Driver Overview
was reread for the common drawing/fallback boundary; it is not an Intel
register or X.Org ABI source.

Host coverage composes the actual unified xddx libdrm core, the production
native file transport and all five original libdrm-intel units on all ten
chip models: master authentication,
wrong driver/bus ID and stale-generation refusal, CPU and explicit GTT
VMAs, real vblank event/poll delivery, allocation/map/unmap failure and
retry, close after handle removal, reloc/exec/wait drawing through shared
pages, hold/revoke/refault and balanced per-session teardown. The retained
model's known gen2 no-transmitter DVO state allocation is accounted for
separately, as in its pre-existing display tests. No sanitizer suppression
is added. The production-owner fixture independently covers one device,
console/master exclusion, CPU-file mappings, drop/set publication,
shutdown retention and teardown. Injected owner publication errors check
the consumed-file/VMA cleanup retries and retained failed-open token.
The stage gate checks the new exported
owner entry and its real CKM imports, target flags and absence of FPU.

This completes the native file/master/ioctl/event transport and its
persistent-owner installation seam with a host VM model. It does not
supply the missing kernel lazy-VM callbacks: `core/vmm.c` currently offers
eager `vmm_vmap`/device mappings; its kernel exception path has no
recoverable native DDX page-fault scope. Supplying an eager BO copy or
letting an allocation/refault failure enter the kernel exception path
would not meet the directive. No such adapter or new panic path is added.
The production i810 display transaction and full DRI1/DMA/SAREA/pageflip,
the kernel native VM adapter and freestanding original BO library,
complete UXA/cursor/overlay dispatch, DMI/OpRegion and final DDX/Mesa/WGL
admission remain required, in that dependency order. This is a partial
implementation record; no operational DDX owner is admitted.

## Round 3 continuation: i810 display aperture transaction

`intelddx/owner.c` connects the existing original eight-source legacy DDX
candidate to the production fbdev aperture transaction. It is platform glue,
kept separate from the DDX/server recipe. It is not yet a registered display
owner or an input of INTEL.CKM: the complete DRI1 composition, native-front
publication, firmware DDC/monitor wiring and admission below are still missing.
No support tier changes on the strength of this transaction alone.

Research follows the pinned Intel **2.21.15**
`src/legacy/i810/i810_memory.c:75–108` (normal front allocation bound at zero),
`i810_driver.c:643–694` (MMIO/framebuffer mapping), `1851–1920`
(EnterVT/LeaveVT) and `1922–1960` (CloseScreen). LeaveVT synchronizes, restores
the saved mode and unbinds; CloseScreen releases the original maps. The
existing Linux **6.1.100** `drivers/char/agp/intel-gtt.c` and
`ciuki_agp_i81x_handover_begin/end` supply all GTT allocation/programming and
whole-table restoration. The selected releases and original bytes are unchanged.
Online [Intel release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2)
and [Linux i810 source](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/gpu/drm/i810/i810_dma.c)
retrieval failed; exact inspection uses the retained primary files and their
hash inventories. The accessible [DRM ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[GEM](https://docs.kernel.org/6.1/gpu/drm-mm.html) and
[PAT](https://docs.kernel.org/6.1/x86/pat.html#advanced-apis-for-drivers)
documentation supports retaining references and avoiding conflicting aliases.
The read-only Resource Kit `wrkc24_3.htm:202–214` was reread for shared CPU
drawing and initialization-failure fallback only.

Begin uses `fbdev_change_begin` to stop the incumbent and revoke CPU
presentation, then takes and activates the containing aperture with
`fbdev_change_take_aperture`. Register, firmware-GTT backing, VGA font and
monochrome/color port claims stay with the same transaction. Read-only PCI
identity/BAR/decode and every live lease are checked before DDX entry and
before each MMIO/port/AGP operation. The original DDX's framebuffer subrange
borrows the containing WC aperture mapping; no second AGP allocator exists.
Only the existing provider may change PTEs.

End first checks device authority before entering any upstream callback:
I810CloseScreen can touch the mapped ring before its first MMIO read.
Original DDX synchronization and the incumbent's bounded engine-status proof
precede unbind/free. A lost lease or unproved writer retains the DDX, pages
and entire transaction. After successful DDX destruction, the AGP provider
restores and reads back every saved firmware PTE/root. Only then are aliases
revoked and resource claims released. Checked aperture quiesce/restore
republishes the retained firmware framebuffer and completes the change.
Retryable stop/restore errors retain the token; failed publication stays contained.
An initial claim/map failure unwinds through the same checked end.

The composed fixture runs the original DDX and original agpgart against
shared physical-page aliases on 7121/7123/7125/1132 (32/64 MiB). It checks fill/copy/DPMS,
exclusive transactions, lost-device and engine-status refusal before free,
every six claim/four mapping/32 server-allocation failure ordinals, complete
firmware PTE restoration, checked stop/restore retry and a fresh session.
The target gate compiles the owner with canonical flags, audits no FPU and
raw external symbols, and links it with the original DDX relocatably.

Still required in directive order: complete original i810 DRI1 LP ring,
SAREA, AGP DMA batches/status ages/pageflip and production native-front/DDC/
monitor/DOS/Mesa composition; recoverable kernel lazy CPU/GTT mappings and
the freestanding original BO library; complete UXA/cursor/overlay; DMI and
OpRegion; operational DDX/Mesa/WGL admission. A stopped exclusive transaction
does not provide the desktop publication or any of those missing services.

The final owner fixture also covers a real DDX wait timeout: no backing is
released while the ring is busy; after independently observed retirement,
the original checked close may clean up despite its latched timeout. This
does not reset the GPU or reopen drawing admission. Disabled rings may have
stale head/tail metadata; retirement still requires INSTDONE, while pointer
equality applies to enabled rings. Intel 2.21.15 `i810_driver.c:1018–1041`
itself disables the ring before clearing those pointers and setting its
saved configuration; the platform adds no such programming sequence.

The first end attempt closes further port borrowing, even if retirement or
authority refuses cleanup. Retry may release the retained transaction; it
does not authorize fresh drawing. The owner fixture checks this transition.

A failed platform-authority check also latches drawing refusal for this
transaction. Later successful PCI/lease reads do not re-admit a port borrow.
Cleanup separately rechecks current authority and may retry once retirement
is proved; the fixture covers loss before the first end attempt as well.

## Round 3 continuation: retained i810 native front

The next platform boundary is the existing `fbdev_native_publish/attach`
service, over the original DDX's normal AGP front allocation. Intel 2.21.15
`i810_memory.c:75–108` binds that allocation at zero;
`i810_driver.c:1446–1535` divides it into front/cache, ring and scratch.
Only the visible rows belong in the published descriptor. The original
`I810Sync` must precede CPU access. A retained scanout reference in the one
XDDX server prevents mode/VT/close/3D ownership changes until withdrawal,
while ordinary 2D and cursor requests remain available. Scoped provider
callbacks additionally exclude reentry while pixels are borrowed.

The owner supplies a temporary aperture alias through `vmm_ioremap`, with
its actual applied UC/WC type, and drops it on every callback exit. fbdev
retains its own matching alias only while attached. On return, begin a
stopped change, withdraw publication, release the DDX scanout reference,
then run the existing original close/GTT restoration transaction. Failed
withdrawal retains the reference, original AGP pages and all leases.

Primary sources rechecked before implementation:
[Intel 2.21.15](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[Linux 6.1 DRM ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[PAT alias rules](https://docs.kernel.org/6.1/x86/pat.html#advanced-apis-for-drivers).
The archive and raw i810 Linux endpoints were unavailable in the browser;
exact driver code is the retained, hash-verified release. This boundary
adds no allocator, register algorithm or DRM device. Complete DRI1, kernel
lazy VM, UXA, DMI/OpRegion and operational registry admission remain required.

The provider uses all original legacy framebuffer formats: RGB332 indexed
8-bit, RGB555/RGB565 and packed 24-bit. fbdev's existing layout and pixel
converters already support each; native publication now accepts those same
validated layouts. For indexed desktop drawing the owner loads the existing
`ciuki_indexed_palette` RGB332 policy through the original DDX palette API
and `I810LoadPalette24`, which serves 8-bit screens too. Its six-bit table
is converted to that API's eight-bit RGB convention. The original DDX
saved-state restore owns firmware palette restoration. No color algorithm,
palette register recipe, or format conversion is added to the driver.

`intel_ddx_owner_publish` retains the actual front, publishes it and attaches
it with the original synchronous fill/copy/pattern/cursor/DPMS callbacks.
It closes unrestricted port borrowing before publication. A failed attach
can retry on its retained publication; a failed publish or withdrawal can
finish through checked end. `scanout_owner` is included in the unified
server's module-reference scanner. Attached stop closes further drawing,
drains GPU access, and leaves original VT/GTT teardown until after fbdev has
revoked its own alias and withdrawn the retained publication. A timeout,
lost lease or failed withdrawal retains every dependent object for retry.

This is the host-tested native-front transaction, still outside operational
registration and INTEL.CKM. The missing full DRI1 server/DRM/Mesa lifetime,
firmware DDC/monitor callbacks and repeated real firmware/DOS composition
must be supplied before installation. It is not production admission.

## Round 3 continuation: complete Linux DMI driver services

The earlier no-DMI statements are superseded for the i915 module. The
shared Linux DRM layer now compiles the Linux **6.1.100** BIOS scanner,
complete firmware decoder, device/OEM/memory catalogue, date helpers and
system match routines from `drivers/firmware/dmi_scan.c`. Its exact source
and the original `include/linux/{dmi,mod_devicetable}.h` declarations are
retained with Git blob and SHA-256 identities in the shared import. The
deterministic views and every adaptation are recorded in
`third_party/linux-drm-6.1.100/PATCHES.md` and `UPSTREAM.json`.

Primary research: [pinned DMI source](https://github.com/gregkh/linux/blob/v6.1.100/drivers/firmware/dmi_scan.c),
[pinned declarations](https://github.com/gregkh/linux/blob/v6.1.100/include/linux/mod_devicetable.h#L539),
[DRM ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
and the retained Intel **2.21.15** legacy/UXA sources. The GitHub primary
connector returned exact pinned bytes where raw browser endpoints failed.
The original `display/intel_lvds.c` DMI quirk tables and callbacks remain
unchanged. This is system firmware transport, rather than a replacement
Intel quirk algorithm. Resource Kit `wrkc24_3.htm:202–214` supplies shared
drawing/fallback policy only.

The kernel copies BIOS/SMBIOS bytes through existing direct mappings or a
checked reserved-memory read-only window, revoked after the copy. The
original scanner selects SMBIOS3 before SMBIOS2/legacy DMI. All system,
board, chassis, UUID and BIOS fields and exact OEM strings are available;
there is no truncated ThinkPad-only identity. A binding owns the decoded
snapshot through module removal, pending callbacks and quarantine. Any
snapshot allocation failure refuses probe before a partial identity can
select quirks; safe unbind or failed-probe cleanup frees the snapshot.
No public ABI, SDK or GPU register sequence changes.

Host evidence includes all fields, original substring/exact/OEM match and
callback stopping, SMBIOS2/3 precedence/checksums, old/new UUID byte order,
malformed records, onboard/slot/IPMI/DIMM data and all bind allocation
ordinals with retry. The i915 fixture executes the original AOpen no-LVDS
quirk and a nonmatching board with an otherwise connected 915GM panel,
including suspend/resume and repeated binding. The same allocation sweep
found an existing `drm_minor_alloc` error pointer reaching managed device
release; listed patch 0002 clears that failed result before cleanup.

Full i810 DRI1, recoverable kernel BO mappings, complete UXA and operational
DDX/Mesa/WGL composition remain required. OpRegion-only VBT and its original
mailbox/firmware services are still missing; DMI transport does not provide
them. No functional admission or ledger tier is promoted by this work.

## Round 3 continuation: native kernel BO virtual memory

The native mapper must reserve an empty supervisor alias in the existing
kernel vmap arena. Each access resolves the original DRM VMA through
`linuxdrm_map_pages`, including the applied RAM cache type and the leased
aperture frame. Revoke removes installed PTEs synchronously, including global
TLB entries, before GEM changes a fence, a GGTT binding or a page's cache
attributes. Checked release only frees the CPU alias; GEM/VMA/file ownership
stays in the existing shared transport. No eager alias or CPU shadow supplies
the native BO view.

Source decisions were checked against [Linux 6.1 GEM memory management](https://docs.kernel.org/6.1/gpu/drm-mm.html),
[i915 memory management](https://docs.kernel.org/6.1/gpu/i915.html), the retained
6.1.100 `gem/i915_gem_mman.c` CPU/GTT fault and revoke paths, and the
[kernel exception-fixup contract](https://docs.kernel.org/6.1/x86/exception-tables.html).
Online exact-file mirrors refused retrieval; pinned
code and the accessible primary documentation remain authoritative. The
existing VMM's INVLPG and one-type-per-frame rules apply to these aliases.

A native display callback needs an explicit execution scope under the DRM
service reservation. Only a supervisor data page fault in a live alias of
that scope may resolve a BO page. A failed fault returns through the existing
DRM unwind/quarantine boundary, retaining backing; IRQ, user, instruction,
reserved-bit and unrelated kernel faults are outside that authority. A
protection violation in an owned alias is contained too. An inner ioctl
unwinds its own frame; an outer callback cannot skip its bookkeeping. This supplies platform VM
services, not DRI1, UXA drawing, OpRegion mailboxes or operational admission.

`linuxdrm/native_vm_kernel.c` supplies this mapper and scope once for the
unified server. `intel_i915_ddx_services(services, NULL)` chooses it for the
existing persistent device; `intel_i915_ddx_call` executes the native DDX
callback under that same reservation. Explicit caller VM transports remain
available for other personalities and host fixtures. Failure revokes every
native alias of that owner before its retained driver unwinds. Nested scopes
belong to the same task and owner and retain it through the completion hook;
checked fini refuses even before a callback opens its first file.
No file, master or GTT is created by the
VM service. Every mapper cleanup refusal retains the existing file/VMA token.

The host VM fixture executes the actual CPU/GTT VMA handlers and native
scope on ten chip models, including coherent shared pages, lazy reservation,
hold/revoke/refault, denied cleanup, nested and inner-ioctl fault containment.
Its PTE transport uses host mmap. The independent `kernel_pde_test.c` uses
the production VMM and synthetic page tables for permission/cache types,
global TLB invalidation, guard, exhaustion and release/reuse. The persistent
owner fixture also exercises default-mapper installation and the guarded
master/lastclose callback. These are host evidence, not execution of an i386
IRET fault on a board. Full original libdrm-intel freestanding composition,
DRI1, all selected UXA/DRI2 and OpRegion services remain required.

## Round 3 continuation: freestanding Intel BO library

The next dependency is all five `libdrm_intel_la_SOURCES` of the retained
**libdrm 2.4.33** `intel/Makefile.am`, including the fake buffer manager,
allocator and command decoder. They must use the unified server's heap,
DRM files and CPU/GTT mappings, not the SDK's CPU shadow or host POSIX
services. Keep the original units intact and describe every compilation
adaptation in the existing libdrm import records.

Research before implementation: [original libdrm release](https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2),
[Intel 2.21.15 release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[DRM primary/master ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
and [i915 driver services](https://docs.kernel.org/6.1/gpu/i915.html).
The documentation was accessible; archive retrieval was refused by the
browser. Exact source inspection uses the retained hash-verified files:
`intel_bufmgr_gem.c:1110–1187,2640–2860`, `intel_bufmgr_fake.c:245–409`
and `intel_decode.c:3720–3882`. Resource Kit `wrkc24_3.htm:202–214` was
reread for shared drawing/fallback policy; it defines no Intel operation.

The common runtime must transport writable diagnostic/AUB streams and
environment options explicitly, preserve failed unmap/close tokens, use
the platform monotonic clock, and preserve the original mutex boundaries
under the server's serialized native execution scope. A fatal library
invariant must unwind that same retained DRM execution scope; it must not
panic or resume the failed operation. This dependency alone supplies no
DRI1, UXA, OpRegion or operational display-owner admission.

The native recipe now compiles the complete **2.4.33** library:
`intel/intel_bufmgr.c`, `intel/intel_bufmgr_fake.c`,
`intel/intel_bufmgr_gem.c`, `intel/intel_decode.c` and `intel/mm.c`.
`intelddx/bufmgr.h` preserves its original public declarations with the
native server stream type; it is a private kernel interface, not an SDK.
Required aperture-query failure or a missing chip ID must unwind native
construction, including failure of the shared ioctl bookkeeping allocation;
the native profile cannot adopt the original guessed 128 MiB capacity.
Optional queries retain upstream fallbacks. LLC detection needs the returned
parameter value, not ioctl success: pinned Linux 6.1.100
`i915_getparam.c:57–59` returns `HAS_LLC` through that value. Backport the exact
`has_llc = *gp.value` expression from the already retained original
libdrm **2.4.110**, `intel_bufmgr_gem.c:3642–3651`, preserving 2.4.33's
complete original unsynchronized-map algorithm. On gen2/gen3 it must select
the original synchronized GTT path. Primary source endpoints
[libdrm 2.4.110](https://cgit.freedesktop.org/mesa/drm/tree/intel/intel_bufmgr_gem.c?h=libdrm-2.4.110)
and [Linux 6.1.100 getparam](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/i915/i915_getparam.c)
refused browser access; exact comparison uses both retained hash-verified
sources. No source pin, memory budget or mapping algorithm changes.
Exact whole-unit compilation views contain only the stack, allocation and
AUB-lifetime/capability corrections enumerated in `libdrm-intel/PATCHES.md`.
The original AUB disable path closed then immediately reopened its file;
replacement and final destruction also leaked streams. Those lifetimes are
now balanced, without removing capture or changing its packets. Its local
ring array contains precisely the two serialized words instead of an unused
4094-word tail, so it fits the canonical 4 KiB frame limit.

All native C services are shared in `xddx/libdrm_runtime.c` and `xddx/io.c`.
An internal mutex retains its original lock/unlock boundaries and verifies
the owning server instance under the existing outer display reservation.
Assertions/abort and unchecked validation-array realloc failure stop through
the retained Linux DRM execution scope. Failed unmap/close still retains
the original server token. Writable streams preserve short/error counts,
flush and consuming close errors; options borrow immutable platform strings.
The platform clock ages the original BO cache. Missing required clock/fatal
transport refuses library construction. There is no host libc personality,
CPU shadow, new master or GTT allocator in this profile.

The same retained **Newlib 4.5.0.20241231** archive now provides full numeric
conversion through `newlib/libc/stdlib/{strtod.c,dtoa.c,mprec.c,
gdtoa-gethex.c,gdtoa-hexnan.c,mprec.h,gdtoa.h}`. Original C-locale hexadecimal/
decimal parsing and nearest/even digit algorithms serve the device-ID option
and decoder `%f` diagnostics. The [Newlib library manual](https://sourceware.org/newlib/libc.html#strtod)
and [primary release index](https://sourceware.org/pub/newlib/) were checked.
Only includes, namespace and reentrancy/heap transport are adapted, plus one
explicit call to the existing shared soft-float int64 conversion where Clang
cannot lower the original no-x87 cast. Per-call failure unwinds and frees
all temporary allocations. Algorithms, constants and source pin stay intact;
the exhaustive ledger is `newlib-xddx-math/PATCHES.md`.

The native VM fixture composes all five BO units, the actual unified server,
persistent native primary file, original Linux CPU/GTT VMA handlers and the
default kernel lazy mapper inside `linuxdrm_native_kernel_call`. All ten
chip models exercise coherent aliases, original relocation/exec/wait drawing,
AUB packets and balanced lifetime. The CPU PTE transport remains a host
model, not i386 IRET execution. A fatal library invariant independently
unwinds the same retained execution, closes further admission and keeps its
device/file backing. The separate runtime fixture checks the original fake
manager/decoder, constructor/relocation/scratch OOM, numeric differential and
allocation sweeps, short/error streams and mutex misuse containment.
Target gates compile every unit with canonical flags, audit raw nm before
localization and check allowed imports, 4 KiB frames and no FPU/SIMD.

This closes the native BO-library dependency as a host-tested freestanding
composition. Its production UXA caller/owner installation is still missing.
Full i810 DRI1 and its real AGP DMA/SAREA/pageflip lifetime, all selected UXA
units and server dispatch, full OpRegion/ACPI mailboxes, and complete DDX/
Mesa/WGL/DOS-session admission remain required. Intel ledger tiers remain
partial; their basis is regenerated through `hwledger.py`, recording only
this host-model evidence. No physical-board or operational-DDX claim follows.


## Round 3 continuation: shared legacy DRM client services

The next DRI1 dependency is the original libdrm core's legacy context,
lock, SAREA, map, DMA-buffer and AGP interface. The retained libdrm
**2.4.110** `xf86drm.c` is already the unified server's core version;
ATI currently compiles its legacy wrappers inside its driver recipe.
Move those complete routines to the shared server, add the missing original
context and buffer-query routines there, and remove the private composition.
Keep the pristine source, copyright and hash identity unchanged. Native
allocation, errno, mmap and checked release use the existing server services.
Two-pass lists must reject negative, overflowing or growing counts; allocation
failure must release temporaries. Hardware-lock failure must return the
bounded native ioctl error rather than repeating an unsuccessful operation
forever. These are native lifetime/error adaptations, not a graphics algorithm.

Primary references rechecked before implementation: [DRM primary files and
master authentication](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[i915 services](https://docs.kernel.org/6.1/gpu/i915.html),
[DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and the [Intel 2.21.15 release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2).
The archive endpoint refused browser retrieval; exact i810 DRI1 and UXA
sequences use retained hash-verified files. The read-only Resource Kit
`wrkc24_3.htm:202–214` supplies shared drawing/fallback policy only.
This service work cannot admit a DRI1 screen: the original server screen,
GLX, DMA/SAREA/pageflip and production-owner lifetime still require their
own complete composition and tests. Full UXA/DRI2 and OpRegion remain open.

## Resume 2026-12-14: merged platform and legacy client transport

The integration's optional `phys_wc_add`/`phys_wc_del` services coexist with
this lane's `dmi_read` service in `linuxdrm_platform`; the shared fixture
installs both. Neither addition substitutes for the other. The generated
hardware-report log schema is regenerated from the merged sources.

The unfinished shared legacy-libdrm continuation now has its deterministic
compilation view. Its complete-function selection comes from the unchanged
**libdrm 2.4.110 `xf86drm.c`**, matching the server's existing core, and is
listed in `third_party/libdrm-2.4.110/UPSTREAM.json.xddx_legacy`. The old
private ATI legacy composition is superseded by this single shared service.
The buffer/context queries preserve the original wire records and successful
results. The native adaptation rejects invalid or growing two-pass counts,
checks every allocation, fixes the original reserved-context failure-label
cleanup, preserves failed-unmap tokens and propagates bounded native lock
errors. Original routines continue to decide the context, SAREA, drawable,
DMA and AGP requests; no graphics programming is reimplemented.

Research before the continuation rechecked the primary
[DRM file/master contract](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[i915 services](https://docs.kernel.org/6.1/gpu/i915.html),
[X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and the pinned [libdrm source](https://cgit.freedesktop.org/mesa/drm/tree/xf86drm.c?h=libdrm-2.4.110).
The source browser and Intel/libdrm archive endpoints refused retrieval;
exact code inspection uses retained, hash-verified original releases.
Relevant whole routines are `xf86drm.c:1554-2148,2380-2569,2712-2730,2785-2850`.
The owner's read-only Resource Kit `wrkc24_3.htm:202-214` was inspected for
shared CPU drawing and display-init fallback, without copying its text.
All compilation-view changes are enumerated in the libdrm PATCHES record;
upstream bytes, pins and hashes are unchanged. No syscall/SDK record or
constant, GPU reset sequence, memory limit or panic path changes.

`test_xddx_drm_legacy.py` exercises the original routines with an independent
ioctl fixture: context/flags/lock and query wire fields, malformed and changing
two-pass counts, every query allocation failure, checked map-size rounding,
failed unmap retention and partial-release retry. Complete Intel BO/server
and unified DDX target compositions check raw `nm` definitions before
localization, including the new included-C view. This is a DRI1 dependency,
not an initialized DRI1 screen or operational Intel DDX. Full original i810
DRI1/DRM/Mesa lifetime, complete UXA and its server dispatch, OpRegion/ACPI
and final production admission remain required. Support tiers stay partial.

Resume integration checks also found a dead local `covered` left in
`vmm_ioremap` by the write-combining merge. Its unused read-only framebuffer
query is removed; `io_alias_cache` and `ioremap_wc_effective` retain all
mapping and applied-type decisions. This follows the existing alias contract
and [Linux PAT/MTRR documentation](https://docs.kernel.org/6.1/x86/pat.html#advanced-apis-for-drivers),
without a cache-policy or memory-limit change. The Riva host helper now
recognizes the shared recipe's Newlib numeric source inventory, retaining
the existing upstream warning/sanitizer policy for those generated units
and strict diagnostics for handwritten glue.

The merged full-screen Intel adapter also used the fixture's old heap-only
RAM allocation. It now calls that fixture's `model_memory_alloc/free`, like
the normal owner test, so its physical-page and unfenced GGTT views share
the same memfd backing. This corrects the host adapter's setup/cleanup only;
production ownership and GPU operations are unchanged. The standard full-screen
lifecycle method is rerun with a rebuilt Intel model and the unchanged other
model/client binaries from the full presenter run.

## fx-intelops final round (2026-12-19): OpRegion/ACPI closed; what stays open

The OpRegion/ACPI item listed as open in the continuations above is
implemented: Linux v6.1.100 `display/intel_opregion.c` and
`display/intel_acpi.c` are compiled whole with `CONFIG_ACPI`, on the shared
layer's firmware memremap, ACPI notifier chain and backlight-type
autodetection, with the kernel's ACPI video worker forwarding video-bus and
output notifications. Sources, call sites, configuration-write admissions
(LBPC admitted, SWSCI refused with the reason), host evidence, hardware
checks and the decisions it leaves are recorded in
[the family contract's final-round section](f7-family-intel-gen2-gen3.md)
and in `third_party/linux-i915-6.1.100/PATCHES.md` /
`third_party/linux-drm-6.1.100/PATCHES.md`.

Still open after this round, unchanged in scope: complete UXA (and its
DRI2 path) compiled and dispatched by the unified server for gen2/gen3; the
i810/i815 DRI1 server side with GLX and the Linux i810 DRM DMA engine;
operational composition of DDX, DRM, Mesa and WGL in INTEL.CKM and the
family's admission as the operational 2D owner (support tiers stay partial).

### Round 3 continuation (2026-12-19 23:40): the UXA server gap closed

The 1.7.7 fb/mi GC layer that UXA calls is now in the server
(`third_party/xorg-server-headers/ciuki/fbmi/`, `xddx/build.py` `FBMI`,
deviations G1-G12 in `third_party/xorg-server-headers/PATCHES.md`;
[xddx.md](xddx.md), "The 1.7.7 fb/mi GC layer"). The UXA composition
(`intelddx/uxa_build.composition_sources()`) links with an empty
`SERVER_GAP`. `tests/host/test_intel_uxa.py` runs the layer through
`fbScreenInit`. The Linux 6.1.100 i810 DRM is ported whole
([i810-drm-complete.md](i810-drm-complete.md)). Still open: the UXA
activation on the i915 module and its owner in INTEL.CKM, real `WindowRec`
records for DRI2 windows on UXA GC paths, scratch GCs through
`screen->CreateGC` on UXA screens, the i810 DRI1 screen with GLX, the
Mesa/WGL composition and admission.

### fx-intelops round 4 (2026-12-20): UXA on the i915 owner, Mesa/WGL through it

- **The X server on the persistent provider (item 1).** `intel_i915_bind`
  starts xf86-video-intel 2.21.15 UXA through the native DDX scope
  (`intel2d/i915_uxa.inc`: PciProbe, PreInit, ScreenInit, EnterVT). The
  driver is the DRM master with its X-tiled front on the CRTCs, the owner
  publishes that front as fbdev's framebuffer, and intel2d's fills and copies
  go to UXA through the engine's delegate. Mode sets, the console's query
  and the firmware's entry run with the server away (LeaveVT/EnterVT), and
  the stop is CloseScreen and FreeScreen. DRI2 windows are real `WindowRec`
  records (`xddx/dri2.c`), and the scratch GCs of a UXA screen come from
  `screen->CreateGC` (`xddx/gc_copy.c`). INTEL.CKM stages `i915`,
  `intel_uxa` and `i810_drm` (`scripts/build_kernel.py`). The server
  changes this needed are R4-1..R4-4 in
  `third_party/xorg-server-headers/PATCHES.md`, the driver's U6/U7 in
  `third_party/xf86-video-intel-2.21.15/PATCHES.md`, the libdrm-intel 2.4.41
  fence-count backport in `third_party/libdrm-intel/PATCHES.md`, and the
  module glue (the server's scan-line admission, the flink handle kept until
  the copy) in `third_party/linux-i915-6.1.100/PATCHES.md`. Host evidence:
  `tests/host/test_intel_uxa.py` `test_owner_on_i915` (945GM and 855GM).
- **Mesa/WGL on that owner (item 2, gen2).** `test_mesa_wgl_on_uxa` runs a
  Win32 GL process (the production opengl32, `sdk/mesa/device.c`, classic
  Mesa 7.11.2 i915 with libdrm 2.4.33 through the i915 wire) against the
  bound owner on the 855GM model. Every full-screen swap, window swap and
  single-buffer flush is the X server's DRI2 copy (`I830DRI2CopyRegion` with
  its scan-line wait), and the test checks each on the scanned-out X-tiled
  front. In CiukiOS the server and Mesa live in different address spaces
  (INTEL.CKM and the process). The harness links the X side as one object
  that exports only the owner's imports, because Mesa's libdrm 2.4.33
  defines 78 of the same names. Gen3 (Gallium i915, family 14) on the owner
  is open: the X side is ILP32 and the host Gallium build is x86-64, so the
  composition needs an i686 host Gallium profile.

### fx-intelops round 6 (2026-12-20): INTEL.CKM in the module stage

- **INTEL.CKM links.** `python3 -B scripts/build_kernel.py --out
  build/i686check/kbuild --modules-only` (a private host build, not the
  canonical image) links all 18 modules; INTEL.CKM is 2,096,020 bytes with
  1010 imports (i915, `intel_uxa`, `i810_drm`, intel2d, i740, i810 native).
  The full private build links VMM.ELF, passes the FPU/SIMD audit and
  verifies the 18-module manifest.
- **What the link needed.** The module stage refused four mutable data
  exports of the `xserver` library that `intel_uxa.o` imports since rounds
  3-5: `WindowTable`, `clientErrorValue`, `miZeroLineScreenKey` and
  `xf86configptr` (xorg-server 1.7.7 server globals read or written by the
  fb/mi layer and `intel_module.c` `get_accel_method`). They are now on
  `scripts/kmod_exports.py` `LIBRARY_REVIEWED_DATA` with their sources
  (`docs/design/kernel-modules.md`, KM4). VMM.ELF also failed to link since
  round 2: `registry_probe.c` re-includes `core/registry.c` with every
  global renamed, and round 2's `pci_bridge_secondary` was not renamed
  (`ld.lld: duplicate symbol`); it is now `fixture_pci_bridge_secondary`
  in the probe's copy.
- **Not an INTEL.CKM input yet.** The legacy i810 DDX (`intelddx/build.py`,
  now with `i810_dri.c`) and its owner (`intelddx/owner.c`) are host-composed
  only. INTEL.CKM's i810/i815 display owner is still the native
  `i810/driver.c` with the i8103d OpenGL path; the i810 DRM module, its
  `ci810_platform` (`i810/drm_owner.c`) and `i810/mesa_module.c` are linked
  but nothing in the module creates the owner
  (`docs/design/i810-drm-complete.md` section 11).

## Round 7: operational legacy owner and refusal ordering (2026-12-20)

Lead decision R6-D3 installs `intelddx/driver.c`, `owner.c` and the
existing whole legacy-DDX recipe in INTEL.CKM instead of i810/driver.c.
The module keeps one shared X server, one agpgart provider and one Linux
i810 DRM device. The native i8103d objects remain the Mesa transport's
compatibility closure; the display descriptor is the DDX's. A live
published DRI1 master selects the module transport. This does not add
window presentation to that transport: its existing module-present
refusal remains an outstanding operational admission item.

The display core lends its activation task an internal synchronous
native-start transaction. Foreign tasks remain excluded. Automatic
handback runs outside the presenter, after scanout withdrawal, under
the same display change; it closes rendering clients before destroying
the X master and restores the original aperture translations before
firmware presentation. Refused idle/close retains the transaction.
Failed admission returns through the existing software/firmware policy
only after successful rollback; an unproved DMA writer remains contained.

The owner wires read-only VBE/DDC through the existing BIOSVM broker
with its four exact VGA/font/register resource generations. The adapter
marshals 4F00 info (normalized/scrubbed) and 4F15 capability/base-EDID
queries into its allocated low-memory page. It grants no mode-setting
or guest endpoint. Real-memory views are limited to currently allocated
pages; freed pages and unrelated firmware addresses are refused. EDID is
copied into the owner's monitor catalogue;
the shared decoder and timing limits veto unsupported modes. The
original server still parses EDID and chooses modes. Firmware 32-bpp
startup uses I810PreInit's 16-bit default because this DDX has no 32-bit
scanout; explicit 8/15/16/24-bit requests retain their depth.

For i915, stop refuses unrelated open files/executions before destroying
the UXA server. Closing X explicitly checks/restores the upstream fbdev
console when another file postponed lastclose. ENOMEM/EACCES/EAGAIN/
EBUSY are retryable and retain the delegate/front; EIO/EFAULT or a latched
provider fault quarantines and invokes the existing KMS containment.
Containment never treats a firmware mode set as a DMA retirement proof.
Flink, copy and flink_put share the UXA operation scope. Engine readers
acquire-load one delegate snapshot; publishers release-store it.

The owner regression also compiles four terminal fault cases: EIO and
EFAULT on both 855GM and 945GM. They require delegate withdrawal, retained
DMA-visible storage, blocked CPU/firmware access and no subsequent GPU
work or storage release from draw/poll/blank/stop. Their execution remains
an outside-sandbox gate. These are containment tests, not evidence of
successful console/firmware fallback: `kms_contain` revokes the lease and
abandons the module, and there is no later retirement/restore service for
that retained binding. The directive's fault-to-firmware recovery remains
open; neither a successful VBE call nor an idle model is such a service.

GDI ranks the current drawable at the physical-mode-clamped extent,
queried before taking GDI's lock. The 64-bit USER lock-order fixture's
engine pthread therefore now makes a real display syscall; its records
must be below 4 GiB, just like the main fixture's ucontext stack. It uses
a page-aligned MAP_32BIT stack with explicit guard pages and frees it
after joining. This is a host boundary correction, not a bypass of the
display query. [pthread_attr_setstack](https://man7.org/linux/man-pages/man3/pthread_attr_setstack.3.html)
specifies the caller-owned mapping and guard responsibility.

Sources: [Intel 2.21.15](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[DRM KMS helpers](https://docs.kernel.org/6.1/gpu/drm-kms-helpers.html),
[xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
and the pinned source lines in the Round 7 implementer report. Resource
Kit display fallback supports the shared DIB/firmware policy; it is not
an Intel register specification.

## Round 8: private Mesa frontend and retained-fault retirement

The complete original Mesa i810 provider remains in the Win32 process. Its
native GLX connection uses the already authenticated DRM file personality;
only fixed-width copied configuration values, opaque IDs and generation
numbers cross it. There are no process callbacks or process addresses in the
kernel. The private resource command and records live under the i810 driver's
internal headers, not abi.h or an installed public SDK header.

HELLO negotiates the original native DRI screen and returns its server epoch
and connection serial. CONFIG supplies every original Mesa InitScreen config
when the DDX staged none. Context/drawable PREPARE creates real original DRI
resources and returns their hardware indices; COMMIT acknowledges successful
original Mesa creation. Failed creation destroys the pending records. Native
BIND, UNBIND and SWAP acknowledge the original Mesa methods; pending objects
cannot bind. Context/drawable destroy and client EXIT retire through the
original DRI destructors. Empty connections pin the screen too. Rebound detects
a replaced connection and reinstalls the DRI records for surviving Mesa objects.
The common GLX record scanner and native DIX window identities retain their
existing ownership/generation checks. This is a private direct-rendering
transport, not the socket GLX byte stream or an in-kernel renderer.

A genuine UXA EIO/EFAULT now first quarantines/withdraws its delegate and blocks
CPU/firmware access while keeping the leases needed to retire it. A serialized
poll excludes native render clients, refuses an operation/file still at work,
and obtains i915_port_stop_ready's original-module idle/IRQ/file proof before
closing X. Native intel_uxa_retire closes an AWAY generation without submitting
an unpublished CPU batch; original I830CloseScreen/LeaveVT/batch teardown still
perform cleanup. The original fbdev console is checked/restored and published
through the existing KMS path. The retired generation rejects new 3D/UXA work;
its delegate permits CPU fallback on that console. If retirement cannot be
proved, the existing revoke/abandon containment keeps all unproved storage.
No Linux device quarantine is cleared, no new GPU reset sequence is invented,
and a firmware mode set is never treated as retirement.

Primary references consulted before changes: [GLX 1.4](https://registry.khronos.org/OpenGL/specs/gl/glx1.4.pdf)
(separate direct-rendering address spaces and object lifetimes),
[Linux 6.1 KMS helpers](https://docs.kernel.org/6.1/gpu/drm-kms-helpers.html)
(fbdev restoration), and the pinned xf86-video-intel 2.21.15 intel_driver.c
1104-1120,1150-1212 and intel_batchbuffer.c (LeaveVT, CloseScreen, teardown).
The [release archive](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2)
and [X server source browser](https://cgit.freedesktop.org/xorg/xserver/tree/glx/glxdri.c?h=xorg-server-1.7.7)
were not accessible through the browser; the retained pinned source was used
for exact implementation comparisons. The read-only Windows 98 Resource Kit
wrkc24_3.htm 202-212 was consulted for the common drawing/fallback policy;
its private text is not copied into tracked documentation.

The private CONFIG request preserves accumulation sizes, slow-visual rating
and transparency as returned by the real Mesa InitScreen. Before publishing
a server-global table it validates all eight unique configurations of the
pinned i810 provider (RGB565, depth16, stencil0/8, single/double, RGB
accumulation0/16); accumulation alpha stays zero. HELLO connections retain
the screen even before CONFIG, so teardown cannot partly close that server.
Connection serials and server generations allow surviving Mesa objects to
recreate their DRI records after a native client reconnects.

## Round 9: review-r2 ownership, isolation and retirement corrections

This section supersedes the Round 8 retirement and per-client texture RAM
implementation details. Scope is the seventeen findings in the lead's review
r2, starting from cee4ea96a. No public SDK or syscall record changes.

Source decisions: X server 1.7.7 dix/resource.c:438-463 transfers a value to
AddResource, including invoking its destructor on allocation failure. L10/L12
therefore only refuse creation; they never invoke a second destructor. Native
valid typed registrations also consume on duplicate/dead-client refusal.
Request dispatch excludes resource draining/guard callbacks without a new
panic path. Server-client window lookups resolve the actual owning generation,
including closing clients, and retain ambiguity/recycled-ID refusals.

GLX connections retain at most 32 contexts and 64 drawables, including pending
creates. The context limit leaves part of the shared 64-context DRM table for
other connections. EXIT resolves kernel identity and refuses a different
screen without releasing the original connection or its objects. Private
wire epoch/connection are HELLO outputs: the actual Mesa
frontend compares them before lifecycle requests. HELLO hardware means that
CONFIG is needed. No-DRI is ENODEV; transport absent alone is EOPNOTSUPP.
The i810 configuration table now belongs to its family descriptor. Native
visual setup preserves root bitsPerRGBValue/ColormapEntries, assigns server
visual XIDs and copies provider masks; it restores original visuals on close.
This differs explicitly from glxscreens.c pickFBConfig/AddScreenVisuals and is
recorded as native platform glue, not an upstream algorithm copy.

Both i810 submission personalities share destination, DR rectangle, clip and
enabled-texture admission in mesa_state.h. Scoped targets must name allocations
owned by the file, and saved target fields restore unconditionally after a
yield, even when access has been revoked. Mesa 7.11.2 i810state.c:641-667 emits
DR3 maxima of width/height, one past the last pixel on an inclusive hardware
maximum (Round 10 correction); those values remain accepted.
The other plane bounds and origin are checked before any dispatch. A full
extra private AGP heap cannot coexist with the master's reserved heap on
32-MiB apertures, so module clients share the master's original texture heap
as DRI1 clients do, and the kernel keeps no texel copy (no per-client RAM
image, no lazy chunks). The heap has one owner. Another client's texture
access, or VERTEX with an enabled texel unit, claims it under the QUIESCENT
lock, empties it and answers -ESTALE; sdk/mesa/device.c replays every granule
the process uploaded from its RAM image and retries, at most four times
(docs/design/i810-drm-complete.md, Round 9). Owner-switch latency (one heap
clear and one replay) remains a performance qualification item.

Failed i810 opens use bounded close retry and retain an owner-held orphan
record when close/storage cleanup refuses. Stop reaps them before counting
files. A lost module can retire only after the independent authority,
INSTDONE, LP/HP head-tail-or-disabled and PGTBL_ER proof. Retirement keeps
submission lost and skips ring reclaim/quiescence while closing CPU records
and native storage. Original lastclose ends the lost state; native handback
runs original DDX cleanup and restores firmware aperture/mode publication.
Without that proof the same unsafe rejecting guard remains. Deferred driver
record work retries native handback outside the presenter.

For i915, stopping no longer blocks the X server's own retirement calls.
A separate retiring scope silences console hooks without rejecting DRM access;
retirement takes the framebuffer guard before destructive cleanup. The
original idle, held-device, lease and display-IRQ proof remains, while the
foreign-file count used for module unbind does not veto display retirement.
The rejecting UXA delegate stays installed until the separately owned retired
console is published. Pending paths refuse console/firmware and presents,
and new render requests return EAGAIN. Only the UXA fault sites can retain;
unrelated native/module faults always use the existing revoke/abandon path.
Ordinary stops run preflight under the caller's fbdev changing flag before
CloseScreen, with server destroy-readiness checks and transient registration
restoration. Successful destruction clears retirement bookkeeping; a failed
retire restores X state. CPU-ready is granted only after successful sync or
retired-console publication. A refusal after CloseScreen (module destroy, or
a file that appeared) abandons the device, so no live port is left without
its server and the poll starts nothing. The retirement publishes the console
under its own fbdev guard with `retiring` silencing its nested layer calls
(kms_console_publish); the earlier direct kms_console_leave re-entered
fbdev_kms_begin under that guard and never completed (lead gate g2).

Primary sources researched online and checked against pinned local bytes:
[X server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
[resource.c](https://cgit.freedesktop.org/xorg/xserver/tree/dix/resource.c?h=xorg-server-1.7.7),
[Intel DDX 2.21.15](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
[Linux 6.1.100 i810](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/i810/i810_dma.c?h=v6.1.100),
[GLX 1.4](https://registry.khronos.org/OpenGL/specs/gl/glx1.4.pdf),
[Linux KMS helpers](https://docs.kernel.org/6.1/gpu/drm-kms-helpers.html), and
[X server lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The versioned source browsers were inaccessible; retained 1.7.7 resource.c,
Linux i810 sources and pinned Mesa/DDX bytes supply version-specific authority.
The read-only Resource Kit wrkc24_3.htm:202-214 was consulted for common DIB
and firmware fallback policy; no private text is reproduced here.

Tests and results are in build/codex/gpuintel-report.md Round 9; they ran
outside the Codex sandbox with leak detection on and the i386/H1 fixtures
executed. Host composition is not hardware qualification.

## Round 10: review-r3 containment, handback and isolation corrections

This section supersedes, where they differ, Round 9's statements that every
refusal after CloseScreen abandons the device and that GLX connections keep at
most 32 contexts. Scope: the ten findings of review r3
(build/codex/evidence/gpuintel-review-r3.md).

i915 KMS owner (intel2d/i915_kms.inc, i915_uxa.inc, intelddx/uxa_port.c):

- An abandon always runs the layer quarantine (abandon_fn's BUG in a layer
  call). Inside fbdev's change the console hook cannot take fbdev's guard;
  `platform.abandoning` lets that call proceed without it, and its leave then
  ends nothing (finding 1). The abandon also makes the UXA delegate refuse CPU
  drawing, so fbdev never continues with `cpu_ready` true (finding 6).
- The stop contains a non-transient preflight refusal (an unwound idle proof
  or a quarantined device: -EIO, -ENODEV) and a lease lost before the stop,
  instead of answering busy (finding 6 and its class).
- After CloseScreen, a transient refusal (-EBUSY, -EAGAIN, -ETIMEDOUT) of the
  module's destroy, or a DDX file that appeared, keeps a refusing delegate and
  the X front's aperture view and answers -EBUSY. The next poll publishes the
  module's console (CPU drawable, no GPU work); the next stop, fbdev's retry
  of its change, destroys the module. A poll cannot destroy it: fbdev's
  published view would then point into a released module. Any other error
  abandons (finding 4).
- Under a stop, the destroy installs the refusing delegate rather than none
  and restores the previous one on a refusal; the X front's view is unmapped
  only once fbdev maps another view (poll, stop, start and the next desktop
  frame release it), never while fbdev still references it (finding 7).
- The retirement's retry of the server's cleanup clears and restores a
  latched fault exactly as the first attempt does (finding 8).
- A refused CloseScreen does not re-register an away server's front (LeaveVT
  cleared its scan-out permissions; the failed re-registration abandoned a
  healthy device). The delegate is restored as it was: while away it is UXA's
  own, installed by the console republish of the leave, and refuses GPU work
  (uxa_usable); a NULL delegate on the handed engine would answer -EIO
  (engine.c, the engine stopped at handover) (finding 9a).
- A fault latched outside an operation, which makes destroy_ready refuse,
  quarantines the server and schedules its retirement (finding 9b).

i810/i815 owner (intelddx/driver.c, owner.c):

- record() runs on every drawing thread; it only asks for the handback. One
  kernel worker task ("i810-handback") runs intel_ddx_owner_end, serialized;
  a refused handback is asked again by a later record, at most every 100 ms;
  unbind and module release wait for the worker (finding 3).
- intel_ddx_owner_end refuses re-entry (-EBUSY) except the automatic
  handback that fbdev_change_begin runs on the same task, which completes the
  teardown for the outer call. The attached teardown runs the module's
  retirement proof and the clients' stop before fbdev_change_begin, so a
  refused handback never holds fbdev's change.

i810 module clients (i810/mesa_module.c; PATCHES.md Round 10):

- Mesa's DR3 (width/height, one past the last pixel) stays accepted; each
  client's storage has one guard scanline after its depth plane, which holds
  the depth row the inclusive hardware maximum reaches (finding 2).
- The texture heap's scrub on a claim is a CiukiOS isolation addition; a
  kernel bitmap of written 64-KiB granules limits it to the previous owners'
  uploads, with one whole-heap clear when no client is open. A request still
  -ESTALE after four replays is dropped by Mesa's ignored VERTEX result
  (sdk/mesa/device.c) (finding 5).
- A GLX connection keeps at most 16 DRM contexts, a quarter of the module's
  64, so one process cannot take them from the others (finding 10).

Primary sources checked: the pinned Mesa 7.11.2 i810 driver (i810state.c
655-667: DR3 = (y1 + 1) << 16 | (x1 + 1) after clamping to width - 1 and
height - 1; i810ioctl.c 400-409 and 450-456: nbox 0 for one cliprect and the
unchecked VERTEX result), the pinned xf86-video-intel 2.21.15 UXA emitters of
the same command (uxa/i830_render.c 607-608, uxa/i915_render.c 906-907:
width - 1, height - 1), and Intel's G45 PRM Volume 2, section 7.3.5.1
3DSTATE_DRAWING_RECTANGLE, page 212 ("Specifies Xmax value of (inclusive)
intersection ... Pixels with coordinates greater than Xmax will be clipped
out"; the same for Ymax), a later generation of the drawing-rectangle command:
[G45 PRM Vol. 2](https://cdrdv2-public.intel.com/691012/g45_vol_2_3dmedia.pdf),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[xf86-video-intel 2.21.15](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2).
The BYT command reference on xorg.freedesktop.org answered 403.

Tests and results are in build/codex/gpuintel-report.md Round 10. Host
composition is not hardware qualification.

## Round 11: review-r4 handback, preflight and export corrections

This section supersedes, where they differ, Round 10's statement that the
attached teardown runs "the module's retirement proof and the clients' stop"
before fbdev_change_begin (it now runs native_stop's whole preflight), and
Round 10's report claim (R10.8) that the export scanner reads only
src/kernel/include. Scope: the six findings of review r4
(build/codex/evidence/gpuintel-review-r4.md) and the lead's export decision.

i810/i815 owner (intelddx/owner.c, driver.c; i810/drm_owner.c, mesa_module.c,
mesa_drm.c):

- native_stop refuses with -EBUSY while another task is ending the owner
  (`o->ending` set and not the current task). The worker's own teardown
  yields (orphan closes, engine polls) with the owner half torn down; a stop
  from fbdev's fallback guard or a batch recovery on another task waits for
  it. The nested stop that fbdev_change_begin runs inside that teardown is on
  the same task and stays admitted (finding 1).
- i810_drm_owner_reap is single-entry: -EBUSY while another reap runs, the
  flag cleared on every return. It takes the orphan list whole, so an orphan
  parked during a yielding close is not lost behind a stale link, and an
  orphan whose close fails is parked again. Linux serializes a legacy
  driver's opens and releases under drm_global_mutex (Linux 6.1.100
  drivers/gpu/drm/drm_file.c 52-61 drm_dev_needs_global_mutex, true for
  DRIVER_LEGACY; drm_open 405-445 and drm_release 479-496 take it; the i810
  driver is DRIVER_LEGACY, i810_drv.c 60); the reap releases the orphaned
  files, so one reap at a time is the same rule (finding 1).
- The attached teardown's preflight runs in native_stop's order:
  ci810_retire_ready, before_stop (the render3d service's render_stop: an
  idle DRM client is closed, one in use refuses with -EBUSY and nothing
  held), clients_stopped. An idle GL program no longer keeps a quarantine's
  handback refused until it exits (finding 2).
- Handback retries: a worker allocation failure sets the retry time as a
  refusal does (at most one attempt per 100 ms); a refusal or deferral is
  logged only when its error differs from the last one logged; the restore
  record reports the attempts refused meanwhile:
  `[i810] DDX handback: firmware desktop restored refused=N` (finding 4).
- i810_mesa_module_discard closes a module client and, when that close is
  refused (an i8103d borrow, a busy engine), parks it on the owner's orphan
  list; the next reap closes it, and the orphan keeps the owner alive.
  mesa_drm.c's module_open uses it where it refuses a format (-EOPNOTSUPP)
  or cannot allocate its client (-ENOMEM) (finding 6).

i915 owner (intel2d/i915_platform.c, i915_uxa.inc, driver.c):

- intel_i915_unbind_ready is the `unbind_ready` of both intel2d providers
  (gen2 and gen3), the last gate of fbdev's unbind ladder. It refuses while
  the probe worker runs (and reaps it once finished, since it runs module
  code), and releases the stopped X server's front view through
  uxa_view_release once fbdev no longer maps it (-EBUSY while it does).
  Without it, an unbind after a stop with no later desktop frame left that
  aperture mapping (finding 3).
- In the retirement, a transient refusal (-EBUSY, -EAGAIN, -ETIMEDOUT) after
  CloseScreen completed defers through uxa_closed_defer, Round 10's
  mechanism for the stop: the X server is gone, its front view stays mapped
  behind a refusing delegate, the stop is refused, and the next poll
  publishes the module's console. The server is cleared while the
  retirement's guard and `retiring` are still held, because outside them the
  nested layer call's operation hooks would publish the console inside the
  refusal. Before CloseScreen, -ETIMEDOUT now also counts as transient (the
  poll retries). Other errors still abandon (finding 5).

Exports (lead decision 1 of report R10.8):

- `fbdev_change_begin`, `fbdev_change_commit`, `fbdev_change_end`
  (`ciuki/fbdev.h`) and `i810_gtt_region` (`i810/driver.h`) are plain
  CKM_EXPORTs; `ciuki_agp_i81x_handover_end` as well.
- `ciuki_agp_i81x_handover_begin` (`agp/i81x_owner.h`) stores the owner's
  context and its access/quiesce callbacks, so KM10.7 requires a RETAINS
  export: `CKM_EXPORT_RETAINS(ciuki_agp_i81x, ciuki_agp_i81x_handover_end)`
  with the scanner `ciuki_agp_i81x_references` (`agp/linux_port.c`), which
  fbdev's display slot scan sums (kernel-modules.md 13.2 table).
- No header moved: scripts/kmod_exports.py discover_headers reads every
  marked header under src/kernel. The export table version is computed from
  the table (no constant to change).
- scripts/build_kernel.py I915_EXPORTS gains `intel_i915_unbind_ready`.

Tests and results are in build/codex/gpuintel-report.md Round 11. Host
composition is not hardware qualification.
