# ATI 6.14.6 compilation-stage adaptations

No upstream file is modified. The complete release archive and extracted
inventory are checked byte for byte by `tests/host/test_radeon_ddx.py`.
This is a source-compilation stage, **not a complete or admitted Radeon DDX**.
The current recipe compiles all 26 unconditional UMS sources plus the shared
server sources. The opt-in source-stage recipes also compile DRI1 and all
12 EXA units with RENDER enabled. KMS is retained but not yet compiled.
DRI1/EXA still have unresolved providers; no runtime admission follows.

1. `ciuki/config.h` selects the xddx 1.7.7 native vocabulary, XAA, ARGB
   cursors and no KMS. CIUKI_DDX_DRI1 enables XF86DRI/DAMAGE with the pinned
   DRI/SAREA declarations; CIUKI_DDX_EXA additionally enables USE_EXA/RENDER
   and supplies the missing shared math prototypes. DRI1 also supplies the
   original Bool R600LoadShaders(ScrnInfoPtr) declaration, which upstream
   hides under USE_EXA despite its DRI1-only call site. The default has no DRI. The ATOM interpreter uses the
   upstream Makefile's `DISABLE_EASF`, `ENABLE_ALL_SERVICE_FUNCTIONS`,
   `ATOM_BIOS`, `ATOM_BIOS_PARSER`, `DRIVER_PARSER` definitions. `LINUX`
   prevents CD_Common_Types.h from redefining the already supplied stdint
   types; it enables no Linux platform service. BO-domain constants 0x2/0x4
   are exactly `radeon_drm.h`'s GTT/VRAM values (arguments to the upstream
   UMS allocator, not a GEM implementation). Host I/O and libm declarations
   do not supply endpoints or make them available in the kernel.
2. The standard allocator names map to the one shared xddx allocation
   tracker, as in the tdfx port. The inventory source and host test undefine
   them before accessing platform records with a `free` member.
3. `ciuki/generate.py` applies checked, exact-match compilation views to
   references upstream left outside XF86DRI guards:
   - `radeon_accel.c`: guard the DRI-only RADEONDRMGetNumPipes definition;
     return zero command-buffer space when there is no X DRI command buffer.
     Move the unchanged CPU-only RADEONCopySwap definition out of the DRI-only
     block: upstream UMS textured-video code calls it with DRI disabled too.
   - `radeon_driver.c`: guard cp/dri frees; the no-DRI R600 shadow fallback
     condition is unconditional (pre-R500 baseline unaffected).
   - `radeon_crtc.c`: no-DRI R600 rotation refusal does not access the absent
     directRenderingEnabled field (pre-R500 baseline unaffected).
   - `radeon_pm.c`: PCIe lane adjustment needs the DRI cardType field and is
     guarded with XF86DRI. This stage does not claim PCIe PM qualification.
   - `radeon_textured_video.c`: guard the R600 Xv DMA branch; no-DRI uses
     upstream's CPU copy branch. Declare radeonGetPixmapOffset before its
     included C use (upstream's declaration is inside USE_EXA).
4. `radeon_atombios.c`: explicitly cast `&Record->sucI2cId` to its byte
   representation. Same address and byte read; fixes current Clang's
   incompatible-pointer diagnostic, without altering the ATOM data layout.
5. No register sequence, PLL calculation, chip table, mode/output/panel
   algorithm or cursor image format is replaced. XAA, common functions and
   textured-video included C files remain upstream code. Target relocatable
   linkage detects duplicate definitions before symbol localization; the
   source-stage object exposes only `radeon_ddx_card_info`, a source-inventory
   query based directly on upstream's generated RADEONCards table. This query
   is not runtime detection or evidence of hardware support.
6. `legacy_crtc.c`: both static PLLWriteUpdate helpers return Bool. Replace
   their unbounded indexed busy loops with `ciuki_radeon_wait_pll`; propagate
   failure from their two callers before writing the atomic update. The
   `ciuki/radeon_wait.c` platform helper uses the original RADEONINPLL routine,
   the shared 500 ms engine budget, and a million-iteration ceiling when the
   monotonic clock stops. It latches `pll_timeout` without a panic. All other
   PLL/CRTC register accesses remain upstream code. No lifecycle or quarantine
   admission follows from this source-stage bound.

Shared server header imports/vocabulary are documented in
`third_party/xorg-server-headers/PATCHES.md`. The unresolved-dependency audit
is `build/codex/radeon-ddx-dependencies.txt`. Do not add this stage's recipe to
`scripts/build_kernel.py` or replace the native owner until the full lifecycle,
DDC/EDID, acceleration, ownership, failure and KMS gates pass.

7. `atombios_crtc.c` and `atombios_output.c`: seven process-exit calls on
   unknown command-table versions latch FatalError and return immediately.
   Void helpers return void; digital_setup returns ATOM_FAILED. Mode-setting
   callers check the latched fault before continuing. RHDAtomBiosFunc refuses
   further ATOMBIOS_EXEC requests while faulted; teardown remains callable.
   The helper ciuki_radeon_faulted uses the same current-instance fault as the
   existing wait supervisor. No panic or process-exit replacement is added.
8. `ciuki/atombios.h` includes the pristine ATOM header and replaces only
   GetIndexIntoMasterTable with compiler offsetof divided by sizeof(USHORT).
   The record layout/table index is unchanged; upstream's member access and
   subtraction through null pointers triggers UBSan even for constant indices.
   This wrapper is internal DDX vocabulary, not an SDK header.

Round 3 also supplies real shared entity/loader/scratch-pixmap/FB-access,
selected CRTC and timer routines and complete multimedia I2C module views;
see the single server PATCHES.md. These resolve source dependencies but do
not replace the unresolved server/DRM services or admit the runtime owner.

## Round 4: custom EDID, integer options and Theatre modules

The recipe also builds all three multimedia implementations from src/Makefile.am:
theatre_detect.c, theatre.c and theatre200.c. Their loadable-module entry
records are replaced by the private static loader inventory and dispatcher
in ciuki/theatre_dispatch.c. Both complete algorithm modules export the same
15 function names upstream; generated prefixes xddx_rt100_/xddx_rt200_ isolate
them before compilation, including their header prototypes. The dispatcher
selects only the detected RT100/RT200 ID. It refuses calls while the existing
fault latch is set and marks initialization as failed. Unsupported IDs latch
a fault. This is module dispatch, not replacement register code.

All 16 generated C views are checked against exact source fragments by
ciuki/generate.py; no upstream file is modified. New adaptations:

- radeon_modes.c, legacy_output.c, radeon_output.c: the three sscanf calls use
  the shared private integer scanner, supporting exactly the consumed %d/%u
  and literal separators, with overflow refusal and host libc comparisons.
- radeon_output.c custom EDID: clone the immutable option before temporary
  token delimiters; free the clone on every exit. Check EDID allocation,
  exact 128-byte read, complete eight-byte header, base checksum and decode
  result before publishing custom_edid. Free bytes on every refusal. The
  digital/analog override remains upstream. Private file-open/read/close
  replace Unix calls. The Linux-only lid-file path uses the same private
  streams; a missing file provider supplies no invented /proc or lid state.
- theatre_detect.c: check allocation and GET_TYPE ioctl; initialize/terminate
  the type string. ID and revision accesses remain upstream.
- radeon_bios.c: snapshot the stack-backed hard-coded EDID before returning
  a parsed monitor. radeon_atombios.c: snapshot framebuffer/scratch EDID and
  reject fake panel records shorter than 128 bytes before parser reads.
  radeon_modes.c: transfer successfully parsed panel EDID through SetEDID
  (releasing the old record) and free its owned input on parse failure.
- radeon_output.c: custom monitor clones own independent raw bytes through
  shared xddx_edid_clone; refuse allocation failure. Free old custom records
  on replacement and destroy, and raw bytes plus records for rejected or
  ignored monitors. The shared xddx_edid_copy/clone helpers check allocation,
  preserve parsed metadata and bound complete extension copies. The pinned
  parser's borrowed-input semantics stay unchanged; the new owned snapshots
  prevent stack lifetime defects and shared-raw double frees at output teardown.
- theatre.c and theatre200.c: include shared math/stdio declarations and map
  usleep to the platform delay. Read helpers initialize their output; VIP
  read/write failure latches the existing fault and refuses further accesses.
  RT200 FIFO helpers also validate optional callbacks. Addresses, masks,
  clock/filter/scaler algorithms and transfer order stay upstream.
- Both Theatre modules: make RT_RegMap and RT_RegDef static; remove unused
  enum variable a. These accidental cross-module global collisions are
  checked by raw nm and actual linkage before localization. Tables are unchanged.
- theatre200.c: restore the DSP wait's commented-out 10,000-poll bound;
  stop on an existing fault, latch timeout and return zero (not DSP_OK)
  before consuming a reply that did not arrive. No synthetic completion.
- theatre200.c: use the shared private read-only stream and integer conversion
  names on host and target. Bound segment count to 64 and aggregate payload
  to 1 MiB; require nonzero payloads and ASCII four-byte word alignment.
  Zero each segment; link it into the cleanup list immediately after
  allocation and remove later duplicate linking. Header/data allocation/read
  failure reclaims every partial node. Unknown file types fail. The binary/
  ASCII decoding, DSP download/CRC protocol and transfer sequences stay upstream.

The optional shared file provider still needs runtime platform integration.
No firmware payload is added; fixtures use synthetic bytes. Tests cover
RT100/RT200 detection/dispatch/hue sequences, VIP failure, stopped DSP,
missing firmware, binary/ASCII parsing, binary truncation and allocation
refusal, sizes/alignment and cleanup. No real capture/tuner/firmware claim.

## Round 7: refused XvMC registration cleanup

`radeon_video.c` is now a checked compilation view. When xf86XvMCScreenInit
returns FALSE, destroy the just-created adaptor with the pinned server's
xf86XvMCDestroyAdaptorRec. This closes the caller's allocation leak on the
native server's absent-XvMC-provider path. Successful registration and every
hardware/video algorithm remain unchanged. No upstream file is modified.


## Round 8: DRI1 and full EXA source compositions

The default no-DRI composition remains separate. The DRI1 composition builds
radeon_dri.c and every unconditional unit with XF86DRI/DAMAGE. The EXA
composition adds all 12 Makefile.am EXA units, including all RENDER and
included-C definitions, plus the shared pinned EXA allocator/stride helpers.
Private native DRI screen registration refuses the absent full provider.
Version/record utilities alone do not advertise GLX or DRM availability.
The existing libdrm 2.4.134 declaration tree is reused unchanged; it is not a
kernel DRM provider. Raw nm duplicate audits run before localization, and real
six-port relocatable links check every composition's external coexistence.

Every new ATI compilation-view change is listed here:

- radeon_dri.c: check allocation in the legacy bus-ID formatting branch and
  check the result of either bus-ID path before drmOpen; check both bus-ID
  paths in RADEONDRIScreenInit and destroy/clear the info record on failure;
  destroy/clear the info record when SAREA sizing refuses; clear the Radeon
  pDRIInfo member after failed DRIScreenInit frees that record. The device
  private remains explicitly freed by that failure path. Register, CP, GART,
  IRQ, context, visual and page-flipping algorithms are retained.
- legacy_crtc.c: replace its raw Unix ioctl with the actual declared drmIoctl
  consumer function; the unused sys/ioctl.h include is replaced by a comment.
  This remains an unresolved native DRM service, never a host syscall.
- radeon_exa.c: a compilation view routes both included radeon_exa_funcs.c
  instances through the checked included-C view. No algorithm is replaced.
- radeon_exa_funcs.c: clear accel_state->exa immediately after freeing it on
  failed exaDriverInit, in both MMIO/CP instantiations. Repeated refused
  initialization no longer leaves a freed driver record for teardown.
- radeon_exa_shared.c: refuse failed CreatePixmap before migration or access
  to the new pixmap. The original solid-pixmap fill and failure cleanup remain.

There are now 21 checked ATI C views. Native fixtures test actual refused DRI1
initialization, early allocation failure/retry, visual generation, source EXA
eligibility, memory setup and failed EXA registration. Test-only hardware/DRM
aliases abort on any unexpected call; they are absent from the target recipe.
They are not functioning DRM/GLX/EXA backends. Source-stage dependencies are
recorded separately in radeon-{dri1,exa}-dependencies.txt under build/codex.
KMS, native EXA migration/render dispatch, full owner lifecycle and hardware
admission remain unfinished. Original CP retry loops require owner supervision
before their runtime use; the source-stage profile does not execute them.

## Continuation after xddx unification

No upstream file is modified. The native recipe now uses the ONE common
server source inventory and default RENDER/PANORAMIX configuration, compiled
without ATI include directories or feature macros. ATI still selects its
own DRI1/EXA features; these are host source compositions, not image variants.
ARGB cursor vocabulary comes from the common server configuration. The target
explicitly selects upstream's NDEBUG release profile; hosted fixtures keep
assertions. Read-only option conversions are named xddx_scan_integers so the
common server's existing decimal-float scanner is not interposed. Existing
checked source views are regenerated for that spelling only.

Theatre's module list is now registered in ciuki_radeon_hooks.driver_modules,
not a global xddx_driver_modules definition. Its qualified compiled media
names include fi1236/msp3430/tda9885/uda1380. Those hooks stay private in the
source-stage object; the production inventory export does not expose an
operational driver descriptor. Host nm checks reject strong duplicates before
localization, including included-C XAA/EXA families; link_ports checks a real
single-server link beside other native ports. An exported host-only DriverRec
size witness prevents section collection from hiding the actual driver graph.


## fx-r300 Round 13 continuation: native EXA and DRI2 storage

No upstream file is modified. The shared native server now wraps the
driver/mixed pixmap hooks, owns final driver-private destruction, balances
nested PrepareAccess/FinishAccess and uses the original upload/download
callbacks for system shadows. Exported BO identities survive CPU fallback;
software writes to a driver BO are uploaded at the last finish. Generic FB
and GC entry points balance those views on every return. CPU views block
GPU copies, VT leave, close and 3D borrowing. This is native server glue,
not a replacement Radeon encoder or a complete KMS display admission.

The server also supplies the pinned version-3 DRI2 storage registry and
copies the screen's strings/callback record. Buffer replacement is
transactional, retains drawable references and reuses matching buffers;
the port's real primary master/authentication callbacks guard new work.
The server does not supply ATI's version-4 frame/flip scheduler, so its two
handlers remain explicit unresolved services. The complete active native
KMS/DRI2 screen still requires the lifecycle noted in the lane report.

Additional exact generated adaptations:

- `radeon_dri2.c`: check both driver private and BO before the flink query;
  an empty private after failed allocation is a normal failure, not a NULL
  BO dereference. The original callback frees the failed buffer/pixmap.
- `libdrm_bo_gem.c` is generated from the single unchanged libdrm 2.4.110
  `radeon/radeon_bo_gem.c`, retaining its entire notice and source. Native
  kernel views retain placement-specific addresses, unlike Linux faultable
  process mmap; ttm_bo_vmap does not pin placement.
  Final `bo_unmap` therefore releases the view and clears `priv_ptr`.
  Refused unmap restores the nesting count and retains the pointer. Failed
  ioctl/mmap attempts reset the count; a failed BO wait balances the map.
  Count overflow and unmatched unmap return EINVAL. A forward declaration
  permits that cleanup call. Every replacement anchor is checked exactly
  once. Only the native KMS DDX selects this view; Gallium is unchanged.
- The private copy bridge checks primary master before migration, migrates
  native system shadows through EXA before copy validation, and refuses
  live CPU views. The original CopyRegion, previous-front BO wait and real
  CS submission remain unchanged.

Native libdrm now implements GET_MAGIC/AUTH_MAGIC through the actual ioctl
transport. No primary/render permission exception is introduced. The
actual-module fixture includes the generated EXA C unit once; raw nm audits
run against the module, shared DRM, native library and server before link.
Its unreachable UMS/modeset/later-ASIC branches are failing test traps,
never successful production services. It remains a component fixture with
manually constructed screen/engine state, not PreInit/ScreenInit evidence.

## fx-r300 Round 12 (2026-11-27): conditional KMS and DRI2 copy entry

No upstream file is modified. The KMS source composition compiles every
`RADEON_KMS_SRCS` entry with XF86DRM_MODE, RADEON_DRI2, XF86DRI and EXA.
`HAVE_XF86CRTCCLIPVIDEOHELPER` selects the helper declared by the pinned
server (avoiding the incompatible local static covering_crtc declaration).
Its still-missing implementation is an explicit link dependency. The
radeon_ddx_cs_start symbol is renamed at compile time to
ciuki_radeon_cs_start so it does not accidentally enter the port export ABI.

Three new exact-match generated views (ciuki/generate.py):

- radeon_dri2.c omits its unused sys/stat.h include, checks scratch GC and
  clip allocation/copy, and returns through FreeScratchGC if the original
  full-region FrontLeft radeon_bo_wait fails. The original throttle and
  GC CopyArea encoder path remain. FatalError records the existing server
  fault; it never panics.
- radeon_kms.c checks radeon_cs_emit before erasing the CS. A failed
  submission records a fault and retains the failed CS for stopped-owner
  teardown instead of reporting success.
- drmmode_display.c uses xstrdup and drmIoctl for its original GEM_FLINK,
  and explicitly includes the private sys/select wakeup-mask declarations.

ciuki/radeon_present.c includes the generated DRI2 unit once (the recipe
never also compiles it separately) to expose its static CopyRegion through
radeon_ddx_present_pixmaps. It checks the real KMS/VT/master, current
screen/EXA and nonaliased BO/pixmap geometry, holds temporary BO references,
invokes the pinned full-region FrontLeft copy and flushes the DDX CS.
Success means submitted, not displayed. The shared xddx_copy_gc_* slice is
private to this pixmap-only copy; no partial general screen GCOps is
installed. It clips, calls the DDX's real PrepareCopy/Copy/DoneCopy, and
never CPU-maps a BO or substitutes hardware encoding. config.h maps the
three scratch-GC calls to that slice only in the KMS composition.

The host fixture compiles the real DRI2, EXA encoder and libdrm BO/CS code;
only its DRM transport/device state is modeled. Forbidden UMS branches
abort in the fixture. Raw nm and relocatable links check included-C
collisions before localization. Mode/DRI2/EXA/DRM lifecycle imports remain
explicit source-stage dependencies, never a widened kernel allowlist.
This source composition is not a running KMS display provider yet.

### Continuation round 3: retained native back-buffer attachments

The same private `ciuki/radeon_present.c` now exposes acquire/submit/release
entries over the shared native DRI2 registry. Acquisition exports copied
token/name/pitch/format/geometry after validating actual KMS/VT/primary
master, EXA/CS/BO-manager identity, distinct front/back BOs and the back's
VRAM allocation domain. It lends no BO or pixmap pointer. Submission checks
the current screen pixmap and front BO again, validates the retained token,
executes the original DRI2 CopyRegion, and flushes the DDX CS. The original
previous-front wait remains intact. Cancellation drops the DDX attachment
references; separately imported GEM handles retain their own kernel lifetime.
This is platform glue, with no alteration to original DRI2 copy/create/destroy
algorithms, admission flags, public SDK ABI or upstream archived bytes.
Full native ownership/lifecycle and DRI2 scheduling remain prerequisites
for connecting this component to live Gallium PRESENT. Raw nm audits cover
the included DRI2 C unit against libdrm, the shared server and the module.

## fx-r300 Round 13 continuation

`ciuki/radeon_drm.c` implements the native libdrm OS bindings for an
explicitly leased KMS-provider generation: actual primary files, checked
bus lookup, version/master/command/PRIME ioctl wrappers, referenced BO
mapping and validated nonblocking event dispatch. PRIME keeps the kernel's
current refusal. Native activation/end refuse an absent provider or live
files/views. These bindings replace OS transport only; they grant no
authentication and emit no chip commands.
`drmGetLibVersion` retains xf86drm.c's interface version 1.3.0, which is
deliberately distinct from the 2.4.110 package version.

`ciuki/generate.py` adds two deterministic views over the single pinned
libdrm tree: the mode ioctl compilation view (all original ioctl bodies,
native sysfs/event replacements) and the complete core/Radeon symbol
namespace. `radeon_drm_platform.h` supplies allocation/logging/errno/mapping
and the native mutex/sort bindings listed in libdrm's PATCHES.md. Target
raw nm audits and actual one-server/sibling links still run before
localization. Original included-C source composition remains unchanged.

Native display handover, complete DRI2/EXA mixed-pixmap lifecycle and ATI
frame/flip scheduling callbacks remain prerequisites for live PRESENT.
The transport fixture uses actual kernel files, permissions, mode queries,
GEM storage and DRM event queues, with a manually constructed server
context; it is not DDX PreInit/ScreenInit or a physical scanout proof.

### Native event worker and aliased BO views

The generated drmmode view includes the shared `xddx_events.h` sparse-token
mask instead of POSIX select. Only its mask type and membership operation
change; the original drm_wakeup_handler still calls drmHandleEvent. The
drmmode_init registration now checks failure, removes the descriptor and
latches the existing recoverable server fault. The KMS-only descriptor
hooks use real primary authentication and upstream file readiness. No
version-4 frame/flip scheduler is advertised by these changes.
The intentional no-op block function has an exact timeout-callback type,
replacing upstream's incompatible NoopDDA pointer cast under native UBSan.

The generated native libdrm BO view adds a private mapping-lease token and
uses scoped native map/unmap callbacks. Destruction balances a still-mapped
lease; a refused release retains the BO reference and latches the server
fault rather than freeing live backing. The native transport checks the
file/handle/offset/size at map time and lease/address/size at release, so
several views may share an address safely. Final unmap still clears the
cached pointer; no placement pin or process-fault emulator is introduced.
The Gallium personality and all original release bytes are unchanged.

## Round 13 continuation: transient cursor views and legacy transport

Original release files remain unchanged. Exact-match generated adaptations:

- radeon_kms.c no longer keeps each cursor BO mapped from allocation to
  destruction. drmmode_display.c maps only during the serialized 64x64 ARGB
  upload, checks BO capacity/map failure, and unmaps before a KMS cursor pin
  or migration. Existing faults refuse uploads. Failure latches the existing
  recoverable server fault. This replaces a faultable Linux process mmap with
  a placement-limited native kernel view; it adds no permanent pins.
- The shared server's ARGB dispatch reports a new upload fault before calling
  ShowCursor, including host fixtures without physical_read.
- libdrm_legacy.c selects 23 complete ioctl/map/DMA/AGP routines from the one
  pinned libdrm 2.4.110 xf86drm.c. It preserves notices and original line
  references. DMA calls the private drmIoctl transport; drmMap uses native
  4096-byte pages, checks NULL/zero/wrapping lengths, and retains native GEM
  offset/handle authorisation. No host ioctl/mmap or second DRM owner exists.
  drmMapBufs checks count/multiplication, both result allocations and a growing
  second response; failed allocations release their own records. drmUnmapBufs
  retains its records on a refused unmap and marks successful releases for a
  safe retry. DMA/AGP/SG NULL output arguments are rejected. The KMS module
  supplies the actual legacy ioctl errors; no successful DRI1 substitute is
  introduced. Gallium's separate libdrm personality remains unchanged.

Raw nm duplicate-definition checks cover the included-C native fixtures, the
shared server, libdrm and actual Radeon module before localisation, as well
as the target DDX beside sibling ports. The cursor fixture invokes the
original static upload callback and real KMS SetCursor on every existing
family fixture. This is component evidence, not PreInit/ScreenInit or scanout.

Additional VT compatibility/error propagation: radeon_kms.c returns failed
SetMaster before vtSema or mode work. LeaveVT hides cursors before DropMaster
(Linux 6.1 MODE_CURSOR requires DRM_MASTER) and faults on failed release.
The former post-release hide is removed. drmmode cursor hide/show/move check
the real ioctl result. The shared server retains ACTIVE/vtSema after a
LeaveVT fault, including native transport fixtures without physical_read.
No replacement encoder or synthetic master is introduced.

The generated drmDMA request is also zero-initialised before its fields are
assigned, so native ioctl padding never carries uninitialised stack bytes.

The original DRM wakeup callback now checks drmHandleEvent's result and
latches a recoverable server fault on read/framing failure. The connected
fixture uses that original callback on the real queue/readiness/libdrm path;
it no longer substitutes its own native wakeup callback. This does not
provide the unfinished frame scheduler or claim an active-display lifecycle.

Nonblocking EAGAIN and interrupted EINTR reads remain transient: the next
worker turn can retry. A drained readiness hint is tested explicitly, so a
second observer cannot turn normal nonblocking behavior into a display fault.

## Continuation round 2: native modeset and shadow view lifetimes

No upstream file is modified. The generated drmmode_display.c view changes
only error propagation and temporary storage around the existing encoder:

- Initialize mode success to FALSE; convert failed drmModeSetCrtc to FALSE
  instead of returning a negative errno as a true Bool. Do not run output
  DPMS after failed SetCrtc. Gamma and connector DPMS errors latch the existing
  recoverable server fault; mode setup stops on that fault. Free the temporary
  output-ID vector at the common exit, preserving the existing CRTC rollback.
- Front-clear map/unmap failure latches a recoverable fault. Desired-mode
  setup checks it before modesetting; disabling an unused CRTC propagates the
  actual SetCrtc result. No successful dummy mode or new register write exists.
- Remove the persistent shadow-front BO mapping from initial allocation and
  resize. Initial front allocation failure returns FALSE before dereferencing
  it. The software framebuffer remains ordinary system memory. Shadow upload
  registers the native radeon_shadow.c access pair around the shared packed
  copy: real libdrm/TTM map before upload, real unmap afterwards, including a
  copy failure. Failed access retains damage for retry.
- Expose the original radeonShadowWindow as the private
  radeon_ddx_shadow_window for the native upload and its connected tests. Check
  mapped storage/row/offset/span and report only the bytes left in that row.
  The original addressing and packed-copy algorithms are retained.

radeon_shadow.[ch] is platform glue, not an upstream file. It adds no permanent
BO pin, second display owner, userspace/SDK ABI or host mmap call. Raw nm
checks before localisation cover this glue beside the included-C fixtures,
all native library/server objects and the actual Radeon module/shared DRM.

The model's released DDC GPIO lines now sample pulled-high pins (no monitor,
therefore NACK), using radeon_reg.h A/Y/EN masks and NXP UM10204 3.1.1/3.1.6.
This is host-model behavior only; it does not fabricate EDID or a connected
monitor. The existing synthetic ATOM ROMs still have no connector table.
The new connected component tests exercise original ATI modeset/VT callbacks,
real CRTC/gamma/DPMS ioctls, active-front EXA GPU copy and scoped shadow views.
They still construct server records manually; complete native ownership
transfer and PreInit/ScreenInit/CreateScreenResources are not claimed.

## fx-r300 Continuation 15 (2026-11-28): DRI2 version-3 event handlers

New private file `ciuki/radeon_dri2_events.c`, in the KMS composition only
(`radeon2d/ddx_build.py`). No upstream byte changes. With the pinned
xorg-server 1.7.7 (DRI2INFOREC_VERSION 3, no `include/list.h`),
`radeon_dri2.c` compiles its scheduler out (`USE_DRI2_SCHEDULING`, lines
503-1307), including `radeon_dri2_frame_event_handler` and
`radeon_dri2_flip_event_handler`. `drmmode_display.c` still references both
from its vblank/flip callbacks; the 1.7.7 loader leaves such references
unbound (RTLD_LAZY). The file defines both with the declarations of
`radeon_dri2.h`. Each calls the shared server's `xddx_unbound_symbol`
(logged, fault `unbound_symbol`) and never touches `event_data`.
`tests/host/test_radeon_ddx.py` proves that the composition requests no
vblank or flip event. Design: f7-family-radeon-r300.md 21.22.

## fx-r300 Continuation 16 (2026-11-28): the KMS activation worker and the server process's exit

New private files `ciuki/radeon_kms_activation.c` and
`ciuki/radeon_kms_activation.h`, in the KMS composition only
(`radeon2d/ddx_build.py`, `sources(kms=True)`). They are the X server's
InitOutput for one Radeon on the bound KMS module and the server's exit
(f7-family-radeon-r300.md 21.23):

- the driver record is `DriverRec RADEON` with its own libpciaccess probe;
- the shared-server hooks are FreeScreen at screen disposal
  (`xf86DeleteScreen`), the modules the driver loads, and the DRI2 master
  and authentication calls and the event descriptor of the libdrm
  transport;
- the mode check matches PreInit_KMS: the depths of `RADEONPreInitVisual`,
  and the 64-pixel linear pitch alignment of `drmmode_get_pitch_align`;
- teardown is CloseScreen, then the process exit, then FreeScreen.

No upstream source changes. `ciuki/radeon_drm.c` (the libdrm OS bindings)
now records the DRM files `drmOpen` returns and the views `mmap` and the
BO map create. The records are bounded like the module's own tables (8
and 128); a full table refuses before anything is opened or mapped. The
new `ciuki_radeon_drm_exit` releases them as Linux's process exit does:
`exit_mm` before `exit_files`, then the generation's lease. ATI never
closes its DRM file or unmaps its front BO itself.

## fx-r300 Continuation 18 (2026-11-28): RADEON.CKM's port and two display-owner helpers

No upstream source changes. The KMS composition is RADEON.CKM's DDX port
(`src/kernel/drivers/video/radeon2d/build.py`, exports `ciuki_radeon_kms_*`;
its libdrm transport imports resolve inside the module).

`ciuki/radeon_kms_activation.c` and `.h` (private glue) gain two entry
points for the display owner (f7-family-radeon-r300.md 21.29):

- `ciuki_radeon_kms_idle` performs upstream's CPU-access precondition:
  `radeon_cs_flush_indirect`, then `radeon_bo_wait` on the front, as
  `RADEONPrepareAccess_CS` (`radeon_exa.c:355-359`) does through libdrm's
  `bo_map`;
- `ciuki_radeon_kms_scanout` reads the DRM file, the framebuffer
  (`drmmode->fb_id`) and the first enabled CRTC scanning it
  (`drmmode_crtc->mode_crtc`), and the front's layout.

The header now includes `xddx_port.h` by its relative path, as
`r128_port.h` does, so that kernel glue can include it.

## fx-r300 continuation 20: the Render picture layer opt-in

`ciuki/radeon_kms_activation.c` (private glue) sets the new
`struct xddx_hooks driver_render` member of the KMS descriptor. Then
`fbPictureInit` (`radeon_kms.c` ScreenInit) creates the screen's Render
private on the shared server (`xddx/render.c`, design
f7-family-radeon-r300.md 21.31), and `exaComposite` reaches the
R300/R400 Composite hooks that `radeon_exa_funcs.c:849-868` installs while
RenderAccel is on. No upstream byte changes.

## fx-r300 continuation 20: `HAVE_FREE_SHADOW` (pixman step 4)

`ciuki/config.h` defines `HAVE_FREE_SHADOW`, the answer of upstream's
`configure.ac` 220-223 (`AC_CHECK_DECL(xf86RotateFreeShadow)` on the
server's `xf86Crtc.h`; 1.7.7 declares it at line 774). The shared server now
defines it (`xddx/rotate.c`, the xf86Rotate.c view, design
f7-family-radeon-r300.md 21.32). `RADEONLeaveVT_KMS` (radeon_kms.c
1205-1207) then frees the CRTC rotation shadows at VT leave, and the UMS
`RADEONLeaveVT` (radeon_driver.c 6399-6401) calls the server's helper instead
of its own equivalent loop. No upstream byte changes.

## fx-r300 continuation c21: production Gallium PRESENT endpoints

`ciuki/radeon_kms_activation.c` and `.h` (private glue) gain four entry
points for RADEON.CKM's worker (f7-family-radeon-r300.md 21.34), each one
turn of the active server:
- `ciuki_radeon_kms_authenticate`: `DRI2Authenticate` (ATI's
  `drmAuthMagic` on the master);
- `ciuki_radeon_kms_present_acquire`: `radeon_ddx_present_acquire`, the
  screen pixmap's retained VRAM back from `radeon_dri2_create_buffer`, its
  name and pitch;
- `ciuki_radeon_kms_present_submit`: `radeon_ddx_present_submit`, the
  unchanged `radeon_dri2_copy_region` with its previous-front throttle,
  then the CS flush;
- `ciuki_radeon_kms_present_release`.

No upstream byte changes.


## fx-r300 continuation c22: DRI2 of a GL window on the KMS provider

`ciuki/radeon_present.c` and `.h` (private glue) gain
`radeon_ddx_window_acquire`, `radeon_ddx_window_copy` and
`radeon_ddx_window_release` (f7-family-radeon-r300.md 21.36): a window's
back is the unchanged `radeon_dri2_create_buffer` (BackLeft) of the window's
size, called by the shared server's window record
(`xddx_dri2_window_acquire`); the copy is `radeon_dri2_copy_region`'s window
case written out for a server without a WindowRec: the screen pixmap (the
window's pixmap without Composite) as the destination, the window's visible
boxes as the scratch GC's clip, the previous-front throttle on a
whole-window swap, the SwapbuffersWait vsync setting, `CopyArea` at the
window's origin, then the CS flush. `ciuki/radeon_kms_activation.c` and
`.h` gain `ciuki_radeon_kms_window_acquire/submit/release`, one server turn
each, for RADEON.CKM's worker. No upstream byte changes.

## fx-r300 continuation c23: a full-screen game's mode on the CRTC

`ciuki/radeon_kms_activation.c` and `.h` (private glue) gain
`ciuki_radeon_kms_crtc_valid` and `ciuki_radeon_kms_crtc_set`
(f7-family-radeon-r300.md 21.38): X.Org 1.7.7 RandR 1.2 `RRSetCrtcConfig`'s
server path written out for a server without the X protocol: the compat
output's CRTC, the first probed mode of the requested size (as
`xf86RandR12SetConfig`'s lookup with rate 0; interlaced and double-scan
modes skipped), `xf86CrtcSetMode` (the shared server's
`xf86CrtcSetModeTransform`, which reaches the unchanged
`drmmode_set_mode_major` on the same framebuffer and saves the desired mode
for EnterVT). The screen and its front keep their size. No upstream byte
changes.

## fx-r300 continuation c24: a game mode larger than the screen (RRSetScreenConfig)

`ciuki/radeon_kms_activation.c` and `.h` (private glue) gain
`ciuki_radeon_kms_screen_valid` and `ciuki_radeon_kms_screen_set`
(f7-family-radeon-r300.md 21.44): X.Org 1.7.7 RandR 1.0
`ProcRRSetScreenConfig`'s server path (randr/rrscreen.c 914-947) written out
for a server without the X protocol: the CRTC off (`xf86RandR12CrtcSet` with
no mode: `crtc->enabled = FALSE`, `xf86DisableUnusedFunctions`),
`xf86RandR12ScreenSetSize` (xf86RandR12.c 680-745: `EnableDisableFBAccess`,
the driver's `config->funcs->resize`, i.e. the unchanged
`drmmode_xf86crtc_resize`, the screen and its pixmap take the size), then
the compat output's probed mode of that size on the CRTC (`xf86CrtcSetMode`).
No root window, panning or RandR event. A refused resize changes nothing; a
mode refused after the resize puts the old size and mode back. No upstream
byte changes.

## fx-r300 continuation c25: the KMS screen is the mode's width; the pitch alone is aligned

`ciuki/radeon_kms_activation.c` and `.h` (private glue,
f7-family-radeon-r300.md 21.45): the KMS port's server hooks set the shared
server's `virtual_from_mode`, so the screen has no Display `Virtual` line and
X.Org 1.7.7 `xf86InitialConfiguration` (xf86Crtc.c 2311-2460, the shared
server's `xddx/crtc.c`) sizes `virtualX/Y` from the mode; the unchanged
`RADEONPreInit_KMS` then computes `displayWidth = RADEON_ALIGN(virtualX, 64)`
(radeon_kms.c 803-805). `CIUKI_RADEON_KMS_PITCH(width)` names that
alignment, and `kms_mode_valid` requires the layout's pitch to equal it (it
previously admitted any 64-aligned pitch not below the width, which the
server then used as the screen width: an 800x600 mode became an 832x600
screen). No upstream byte changes.

## fx-gpumerge round 6: common server CopyArea and libdrm core

The former private copy-only scratch GC (`xddx/copy.c`, `xddx_copy.h`) and
its `config.h` aliases are removed. ATI uses the server's
`GetScratchGC`/`ValidateGC`/`FreeScratchGC` in `xddx/gc_copy.c`, the same
ordered EXA copy and CPU fallback as every other port. The present dump
remains a diagnostic of that path; command-wire and lifetime checks gate.

`ciuki/radeon_drm.c` is removed. `ciuki/radeon_drm_transport.c` implements
only the shared server's `xddx_drm_ops`, generation binding, transport-token
lookup and ready query. `radeon_kms_activation.c` installs these operations
in its service record before activation. All core `drm*`, event, mmap and
munmap calls resolve to `xddx/drm.c`. The generator namespaces only
libdrm_radeon's exports; the existing legacy selected functions and mode
view use that shared core. The generated BO view owns an opaque shared-core
mapping record (`native_view`); the transport retains the kernel lease,
address and size. Same-address aliases release independently; a refused
release retains the view and BO. Process exit releases mappings, files and
then the generation, stopping on refusal. The unchanged upstream BO cache
still applies to the separate Gallium client personality.

No upstream file is modified. The source-stage tests compile/link the
shared server and each ATI composition, check raw external definitions
with `nm` before localization, and link against the peer DDX libraries.

The scoped BO records are excluded from plain munmap address lookup, as
the former private native lease path excluded them. Shared-core exit
releases those records directly. Front/scanout host fixtures now keep
libdrm descriptors and raw transport tokens separate, including the native
fbdev fixture's master operations.

## fx-radeonops continuation: native nomination without native acceleration

No additional ATI source view or upstream patch is introduced. ATI 6.14.6
`upstream/src/radeon_probe.c` selects KMS when modesetting is available,
independently of radeonfb acceleration. Native platform nomination now
also handles read-only native layout refusal after all claims are released;
only the actual provider admits a rendering backend. The existing complete
drmmode/EXA/DRI2 composition runs on the added RV280 5965 and 38 frozen
R300/R4xx identities in the connected source fixtures. PCI capability and
BIOS fixture inputs are explicit; NEW_MEMMAP does not imply ATOM. Exact
sources, host results and remaining output-class/OEM gaps are recorded in
`docs/design/f7-family-radeon-r300.md` and the continuation report.

# fx-chromeops shared legacy libdrm integration

The legacy wrapper view is now generated and compiled only by xddx, from
the same pristine libdrm 2.4.110 source. Its existing allocation, DMA retry
and retained-unmap adaptations are preserved in that shared generator.
`ddx_build.py` and the real KMS fixture no longer compile the ATI copy;
the existing legacy-wrapper fixture calls the shared functions. The
uncollected-object symbol audit enforces this boundary. ATI device logic,
native DRM transport and source pins are unchanged.

The fx-chromeops canonical DRI continuation adds the complete libdrm 2.4.110
`drmModeRmFB` ioctl wrapper to the one shared core. Remove only that complete
wrapper definition from ATI's generated mode library, alongside its already
shared mode-support/event wrappers. ATI's callers now use the same original
wrapper in the shared core; no Radeon device algorithm changes. The shared
server's unchanged pre-collection collision oracle caught the duplicate.

The isolated KMS-present fixture also named its deliberately forbidden DMA
entry `drmDMA`, colliding with the now-complete shared legacy core. It now
uses the same linker-wrap mechanism as the fixture's other modeled libdrm
entries. DMA still aborts if reached; no missing feature returns success.

Final integration updates the isolated DRI1 refusal fixture by the same rule:
its legacy libdrm traps use linker wrappers instead of second definitions.
The source-stage import oracle removes only the exact legacy inventory now
implemented by xddx; unexpected missing or additional imports still fail
the unchanged equality check. This changes fixture composition only, with
no Radeon algorithm, production allowlist or successful refusal stub.
Its record oracle now checks the original X.Org 1.7.7 constructor's eight
default wrapper pointers instead of the superseded zero-record stub. The
same refusal fixture exposes and tests the common server's corrected native
null/index/output guards, preserving active-private ownership checks.
