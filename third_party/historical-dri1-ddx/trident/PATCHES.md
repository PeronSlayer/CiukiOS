# Upstream preservation

No changes to any recovered upstream file. The snapshot covers the complete
original family directory, including Imakefile and manual. It is a locally
packed subset of the preserved CVS conversion, not a complete XFree86
distribution or an upstream release archive.

## Round 13 continuation: native file retirement and setup rollback

The checked native build view reserves DRIScreenPrivRec before drmOpen.
Private-allocation OOM therefore cannot strand an fd when a current request
scope refuses rollback. The four busid/map setup failures now use original
DRICloseScreen, retaining the attached private and its borrowed DRIInfoRec
when scope/idle/revoke refuses cleanup. The Trident DDX's failed ScreenInit
also uses original TRIDENTDRICloseScreen instead of unconditionally freeing
that borrowed info/devPrivate. Family preclose reads the pinned backend's
retained fd, including init failures before the family's output fd is set.
Original destructor bodies remain; upstream bytes/blobs/archives do not change.

The shared native backend retires its bound file transport before original
CloseScreen, drmClose rollback or whole-backend drain proceeds. No active
scope/copy/submission/resource destructor or provider reentry is permitted.
Idle/all-alias-revoke failure retains every file identity, authentication
tombstone and original family/native/DMA record for retry after generation
loss. Successful global proof retires files and detaches the pin without
allocations or repeated per-file reclaim; original DIX/tag destructors still
own their records. Global proof callbacks cannot reenter shared-server
cleanup. No force-unlock/reset, alternate core, new panic or runtime 3D
admission. The full original server/DDX and included-source nm checks remain.

The original native context destructor also clears matching myContextPriv
and dummyCtxPriv owner references before freeing its private. If a live DIX
client keeps drmClose busy after that safe partial teardown, a repeated
original CloseScreen cannot reuse an already freed server-context pointer.
Both original family gates cover this case with an actual XF86DRI client
context, normal FreeClientResources and an allocation-free close retry.

The shared-record host/target oracle includes the original headers. No old
DDX translation unit is yet selected by the production kernel. The existing
Trident 2D owner is preserved; the recovered old server's DRI services must
be adapted through xddx before runtime admission.

## Round 10 source recovery

The complete original `xc/programs/Xserver/GL/dri/` directory is included
at this same pin, byte for byte. Git blob checks verify the connector
response before any file is written. Both revisions have the same DRIInfo
record and callback signatures (their dri.h differs only in identification
and author email), not the newer X server 1.7.7 DRIInfo 5.4 layout. No
server success stub or replacement DRI core is added. These units are not
yet selected by the kernel; native DIX window/resource dispatch, GLX visual
ownership and authenticated shared DRM mapping services still need binding.

## Round 12 continuation: whole DRI server host view

`src/kernel/drivers/video/historical/dri_server.py` verifies all four original
Git blobs and generates complete compilation copies of dri.c, dri.h,
dristruct.h and sarea.h. No original definitions are removed; no section GC
is used in the complete-module link. Every DRI token is namespaced with
`gpuhist_`. OS includes are supplied by private dri_native.h and the one
native xddx server. Array-style old privates use separate legacyPrivates
slots, never the keyed DIX storage. DRIContextType is intptr_t for the 64-bit
host view (unchanged int width on i386); old libdrm type spellings alias the
existing 32-bit DRM tokens. Protocol 4.1.0 matches the retained original Mesa
xf86dristr.h. No newer DRIInfoRec is cast to the historical record.

The checked view adds screen/record extent preflight; closes fd after private
allocation OOM; frees private storage on all four original screen setup
transport failures; publishes fd only after success; destroys the hardware
context after context-private OOM; propagates native AddResource OOM through
the existing original destructors; checks resource-type and handler creation;
refuses repeated extension initialization; avoids indexing drawable slot -1
before first assignment; makes info destruction NULL-safe; uses a typed NULL
box in REGION_INIT; and removes unconditional debug printf/strerror dependency.
All changes are build-copy adaptations, listed here as CiukiOS additions.

The gate uses actual native resource, legacy-private and callback services,
with an explicit host DRM model and borrowed GLX visual table. The 47-export
module passes screen/context/drawable/clip/client-death and tested setup/OOM
paths, namespace collision checks and canonical i686/no-FPU compilation.
This is the entire dri.c unit; drimodule.c and xf86dri.c are still not built
or bound, so it is not the complete extension/loader/protocol provider.
It is not included in a production recipe. Actual GLX registration, original
DDX/DRM binding, generation reset, full error-retention/lock audit, SAREA and
display-owner/D5 execution remain open. No model operation grants a runtime
hardware lease and no successful DRM stub is added to the kernel.

## Round 12: complete protocol/loader native view

The generator additionally verifies and builds the entire original xf86dri.c
and drimodule.c units. Wire declarations are extracted from the original
SHA-256-checked Mesa archive. No original byte changes. The build copy uses
private dri_protocol.h for the existing native client/window/extension
vocabulary and namespaces the module's data and extension entry as well as
all original DRI names. Native loader services require a live generation-bound
provider and all 22 original DRM imports; name-only module success is absent.
Native client/window lookup retains client identity and lifetime generation,
rejects recycled-client windows and prevents context/window ID collisions.
The real native extension/GLX services are shared with every DDX port.

CiukiOS build-copy additions: initialize every protocol reply; swap version
fields as well as sequence/length; validate context namespace/new IDs and
drawable screens; reject non-query requests without an initialized DRI screen;
validate GLX generation and refuse duplicate contexts; return the existing
drawable token on repeated creation and bound its reference count; make
extension allocation/registration retryable and initialization idempotent;
unregister handlers in reset and refresh indexes on the next generation;
replace the original loader's process-global setupDone with native generation
state and validate all imports before publishing load success.

The original forced drawable-spin-lock takeover is replaced by bounded
compare/exchange (4096 attempts, at most 500 ms), never overwriting another
party's token. Failed acquire/unlock latches the native server fault and
preserves the lock reference; failed tree acquisition returns before lower
callbacks and post-validation never releases an unacquired lock. DRM lock
calls are checked directly instead of using libdrm macros that hide errors.
This does not fix original ignored DRM cleanup failures or supply GPU drain,
mapping revocation, pinned BO authority, quarantine or a 2D handback proof.

The no-section-GC host gate links all three original units plus native glue,
checks every strong symbol against every actual shared server object, and
compiles all four units for i686 with identical exports and the no-FPU audit.
It exercises two complete generations, real shared visual registration,
protocol and loader refusal/retry, client isolation/death and lock failure.
DRM is still an explicitly labelled host model; original DDX/runtime binding
and full D5 admission remain open. No historical provider is enabled by the
production build, and no snapshot/archive/notice/hash is changed.

## Round 12: actual native DRI1 server imports

`dri_server.py` additionally supports an explicit native backend build view.
It retains all three entire original units, namespaces their 22 DRM calls
to `gpuhist_drm*`, and resolves the unchanged loader import strings to the
actual adapter on the shared DRI1 DMA/SAREA device. It does not substitute
these imports into other ports or instantiate a DRM template. No original
byte, archive, manifest, notice or hash changes.

The native view refuses a kernel/server SAREA private-offset mismatch before
DRIScreenInit opens or allocates anything. This does not alias or convert
the two incompatible ViRGE private-record revisions.

Checked native-only additions: guard context/drawable/fullscreen resources
before DIX unlink/destruction; preflight screen close with idle/revoke;
check context-tag attachment and final DRM close; return failure for retained
context deletion; free hidden and partial context stores after close; clear
their failure-path pointers and the destroyed server-context pointer; scope
protocol allocations to the validated screen. These changes are required
for native resource retention and Trident's actual HIDE_X_CONTEXT path.
Every new function is CiukiOS platform/lifetime glue, not rendering code.

The native gate exercises all 22 real imports and the whole original module
for `s3v`/KERNEL_SWAP and `trident_dri`/HIDE_X_CONTEXT, with real native GLX,
protocol and process-versus-X-client identity, busy client/screen cleanup,
revocation retry, corrupt shared lock and three Trident setup OOM rollbacks.
The outer allocator/idle/auth/revoke/device services are a host fixture;
actual family MMIO/BO/registry binding and D5 admission are still pending.
The former fixture-only gate remains an independent regression gate.

## Round 12: complete original Trident DRI DDX build view

The generator now also verifies and compiles all of trident_dri.c and its
original trident_dri.h/trident_dripriv.h. Every definition and notice stays;
all three external family entry points are privately namespaced. No vendor
byte or manifest changes. Native trident_ddx.[ch] supplies a separate adapter
record for this unit's consumed fields, with explicit binding to the same
backend/generation/screen. It never casts the newer 1.4.0 TridentRec. The
adapter checks RGB565 geometry/storage extents and exact owner bus/register
identity; no production owner is installed by these host/target-object gates.

Every CiukiOS build-copy addition:

- Use native/server headers and original matching DRI vocabulary, private
  backend DRM functions and actual loader-resolved symbols. Preserve the
  original public import strings while namespacing DRI identifiers.
- Validate screen binding before init; refuse duplicate ScreenInit/Finish;
  track successful finish; permit an idempotent or invalid-record close.
- Check bus-string allocation; require a real DRM version result (including
  OOM); keep the original 1.0 compatibility test and exact 128 KiB AddMap.
- Track all three original visual arrays; check actual shared GLX staging
  success and release both shared copies and original arrays after drain.
- Preclose through shared idle/revoke before the original CloseScreen;
  retain DDX info, callbacks, arrays and adapter while cleanup refuses.
- Define the two declared-but-missing TRIDENTDRITransitionTo2d/3d callbacks
  as checked shared-device quiescence operations; latch a native fault if
  proof fails. These are CiukiOS glue, not full physical 2D hand-back.

The original CreateContext returns TRUE; DestroyContext and SwapContext
are empty; InitBuffers and MoveBuffers contain disabled rendering bodies;
fullscreen callbacks return TRUE. These remain exactly upstream behavior.
The new tests exercise this unit rather than fixture substitutes for these
callbacks; they do not claim the disabled bodies render anything.

Shared DRI additions: fail and unwind missing reserved-context private
storage instead of silently accepting its allocation failure, and remove
its redundant unchecked second context-tag attachment. Native module loading
stages the original ExtensionModule before ScreenInit; explicit startup after
screen setup checks the actual original generation/screen records. A staged
module alone enables no protocol requests. Fixture providers may use immediate
startup. This fixes the original DDX loader-order cycle without a name-only
symbol success path.

The shared backend implements GetVersion/FreeVersion as independently owned
copies of immutable owner metadata; copies survive fd close/revoke and pin
backend unbinding. Exact register AddMap returns the existing owner's token;
Map still refuses raw registers/VRAM. No second map/PCI/DMA/IRQ owner is made.
The whole original unit/server and all real shared server objects link without
section GC; nm rejects duplicate strong definitions. Native sanitizer and
canonical i686/no-FPU gates cover all fifteen original-DDX setup allocations,
version refusal, real GLX visuals/contexts, repeated init/finish/close,
register alias refusal, busy/revoke retention and exact allocation ledgers.

Production descriptor/BO/MMIO/auth/revoke/registry integration, full D5,
ViRGE DDX/SAREA synchronization, runtime transport and physical hand-back
remain required. This adapter is not a new rendering implementation or an
admitted module/image component.

The subsequent ViRGE continuation shares four additional actual DRM imports
(28 total) and native staging-buffer descriptor ownership with this server.
The Trident private record resolver now also checks its immutable family
name before interpreting a bound family record. It refuses a ViRGE record;
the original Trident DDX view and its rendering callbacks are unchanged.
See ../s3v/PATCHES.md for the complete ViRGE build-copy change list and
unchanged production admission requirements.

## Round 12: scoped ordinary resource deletion

The native-only whole-server build view now registers paired pre-unlink and
post-destructor guards for contexts, drawables and fullscreen resources. The
guard closes admission on the same shared DRI1 server/DMA device, proves idle
once and prepares the retiring context's lock using CAS. Its completion hook
ends only that scope; it neither closes the file nor reclaims its grants.
Original DDX callbacks/destructors retain their order. A destructor reuses the
scope's proof without a second fallible idle after DIX has unlinked its handle.
Nested resource deletion pairs independently and cannot reopen admission while
an outer destructor is active. Failed preflight preserves the native handle,
tag, private and reference count for retry, including after generation loss.

Additional checked native-view changes: DRIDestroyDrawable validates the
screen/resource/private and decrements refCount only for nonfinal references;
the final reference reports whether guarded resource deletion succeeded.
DRICloseFullScreen validates its screen and reports actual guarded deletion
rather than returning unconditional success. Raw DMA admission is also closed
for the scope. No original byte or manifest changes. The original unguarded
AddResource OOM path remains a separate creation-time lifetime requirement.
These changes supply no physical provider, full D5 or runtime admission.

Round 13 supersedes the creation-time and packaging holds above. Native-only
build-view changes in `historical/dri_server.py` reserve DIX entries before
context/drawable construction; commit is allocation-free. Context private
storage is allocated before drmCreateContext. A client context is registered
before its original driver callback; a failed callback uses guarded DIX
cleanup, retaining the registration if idle refuses. The private record tracks
whether the driver callback succeeded so cleanup never destroys a failed
construction twice. Server/dummy/context-tag/flag rollback failures remain on
an intrusive screen-private orphan list, unlinked only after successful DRM
context destruction; CloseScreen retries it after full idle/revoke. No
recovery allocation or panic is needed. Native tickets pin client/screen/
allocator teardown during creation. Original sources and manifests do not
change; the nonnative historical oracle keeps its original record layout.

`historical/module_build.py` packages the entire generated original Trident
DRI DDX plus its record adapter into TRIDENT.CKM, beside the private colour
verifier/submission units. The three complete original server units, frontend,
backend and shared DMA/server services are built once as the kernel's shared
X server library. Exact module imports use K2 versions. Original Mesa clients
remain host libraries. Native pointer position and fullscreen VT-switch
services are real shared-server services, not test definitions. Physical 3D
admission, full D5 and native/PE/WGL transport remain incomplete.

Round 13 continuation: `historical/dri_server.py` also corrects the original
32-bpp visual branch's `bufferSize` from its copied 16 to the actual bpp,
and sets `depthSize`/`stencilSize` from the existing depth/stencil loop.
These are CiukiOS generated-view additions; all eight original templates,
their callbacks and the byte-for-byte upstream source/archive are retained.
The native adapter accepts depth-24/32-bpp Trident screens and derives VRAM
requirements from cpp, alongside the existing depth-16/16-bpp path. The
shared GLX binding distinguishes alpha bits from X visual depth, following
the original shared server. This does not supply missing physical D5,
resource authority, XP flow control or client runtime admission.

Round 18 (2026-11-28, lead decision 4): `trident_dri.c` `TRIDENTDRIScreenInit` places the back buffer at
`videoRam*1024 - 2*B - 4096` and the depth buffer at `videoRam*1024 - B - 4096` (B = displayWidth * bpp/8 * virtualY).
The arithmetic keeps the last page free and never overlaps back with depth, but it does not check against the
front buffer: when 2*B + 4096 exceeds the memory that is left above the visible plane the back buffer overlaps it.
The upstream bytes are unchanged; `src/kernel/drivers/video/historical/trident_layout.c` evaluates the same
formulas on the live mode with 64-bit intermediates and refuses (no 3D context) where back < the visible bytes.
