# Nouveau DDX 1.0.1 on the unified server

The directive selects the complete 25-unit xf86-video-nouveau 1.0.1
`src/Makefile.am` composition, including every architecture, Xv, DRI2 and
KMS source. The source inventory and hashes remain those of the release.

Primary sources checked before implementation:

- [X.Org release archive](https://xorg.freedesktop.org/archive/individual/driver/xf86-video-nouveau-1.0.1.tar.bz2),
  SHA-256 `0b27a3bbbd97e71fb2248864b5c6c769f844d5e6bbb21351baa54f36a5f839f1`.
  The local pristine `configure.ac` requires xorg-server >= 1.8 and
  libdrm_nouveau >= 2.4.25. The DDX uses the 2.x API, retained by the
  existing libdrm 2.4.110 import. The old complete-module plan's suggestion
  to select an older DDX for the 0.6 API does not apply to this directive.
- [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt):
  Probe, PreInit, ScreenInit, SwitchMode, EnterVT, LeaveVT and CloseScreen
  stay in upstream. Exact server layouts follow the shared pinned headers;
  missing native services belong in xddx, not a second server in this port.
- [Linux nouveau DRM](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/nouveau?h=v6.1.100)
  and [DRM userspace interfaces](https://dri.freedesktop.org/docs/drm/gpu/drm-uapi.html):
  KMS and rendering use DRM files on the same bound device. A DDX master
  does not authorize a second resource owner. No successful stand-in for
  master, GEM, mmap, KMS, events or fences is acceptable.
- Local Windows 98 Resource Kit `wrkc24_3.htm`, Display Driver Overview:
  common software drawing and generic display recovery stay outside the
  chip driver. The text defines neither the nouveau ABI nor X server ABI.

The port must preserve the selected driver's own channel, BO allocation,
relocations, KMS CRTCs/connectors, EXA and DRI2 buffer lifecycle. All native
DRM transport borrows the existing display owner. Submission or fence
failure latches a fault, blocks further GPU work and retains resources
until that owner proves idle; there are no new panic paths.

`NOUVEAU61_LINK` remains a lead integration decision, conditional on actual
accelerated 2D host evidence. Compilation alone cannot satisfy it. K2's
NVIDIA loadable module must contain the driver sources and their private
libdrm instance, with the single shared xddx server supplied by integration;
all other libdrm/server globals must be private to prevent collisions.


## Round 1 prerequisite stage

All 25 DDX C files compile unchanged with the canonical kernel compiler
flags and with the host sanitizer profile. The source gate links them relocatably before any localization,
checks external-symbol uniqueness with nm and audits the disassembly for
FPU/SIMD. It deliberately preserves unresolved server/libdrm references;
it is not the completed target-module gate.

The shared server now admits resident EXA driver-owned pixmaps when the
DDX supplies CreatePixmap2, DestroyPixmap, PixmapIsOffscreen and both access
callbacks. This follows the pinned X server archive's `exa/exa_driver.c`
CreatePixmap2, header and last-reference destruction contracts. The server
keeps independent tracked DIX headers, checks returned pitches, reads the
current binding at destruction (buffer exchange can change it), and keeps
BOs/headers when away or faulted. It does not implement pixmap migration,
CPU mixed-pixmap fallback or Render dispatch. An unresolved source reference
never receives a successful placeholder implementation.

`tests/host/test_nouveau_ddx.py` checks source integrity, the full target
source inventory and the ASan/UBSan driver-owned pixmap fixture. The existing
EXA regression continues to exercise the framebuffer path. The NVIDIA
platform fixture now calls `registry_buffers_reserve()` before its manual
PCI discovery, matching the current production boot's dynamic registry
initialization; it previously stored into a null `pci` pointer.

## Round 1 gaps (superseded by the implementation below)

- A shared native DRM-file transport on the already-bound Linux nouveau
  device: open/close, master transitions, ioctls and nested pointer copies,
  mmap/unmap, bounded errors and events. The Gallium personality is an SDK
  client library, not a kernel xddx provider, and cannot be copied into the
  kernel with its process FD and libc assumptions.
- A controlled kernel-DDX buffer naming/export contract and client import
  authorization. `linuxdrm/device.c` currently refuses all GEM_FLINK;
  `linuxdrm_module.name_open` only admits names created by module-owned
  code, and nouveau currently has no such callback. Upstream DRI2 creates
  buffers through `nouveau_bo_name_get` (GEM_FLINK). Merely adding the DRI2
  header cannot make that work. Keep the existing isolation policy until
  the shared-layer owner reviews the DDX-master exception or a kernel-only
  export API.
- The shared DRI2 drawable/buffer/swap/event registration and GC CopyArea
  dispatch, plus the EXA access/Render path that those operations use.
  The current scratch GC slice has no complete CopyArea table. Nouveau's
  upstream WaitMarker is a no-op; the synchronous native request boundary
  must explicitly kick and wait for the relevant BO fences.
- The actual nouveau port descriptor/lifecycle glue, KMS mode-provider
  ownership and DOS suspend/resume, resource-failure unwind, and the K2
  NVIDIA module descriptor/source grouping once that integration is
  present. The current source recipe is not registered in build_kernel.

Until those interfaces and the requested full-driver model tests exist,
keep `NOUVEAU61_LINK` false. No screen-init, KMS, channel drawing, DRI2
exchange or whole-driver hang-containment qualification is claimed here.

## Round 2 implementation contract

The appended lead decision selects Linux DRI2 sharing: the trusted display
file exports GEM flink names; an authenticated client of that same DRM
master imports them. Follow upstream `drm_gem_flink_ioctl`,
`drm_gem_open_ioctl` and `drm_auth.c` in the pinned Linux source. Ordinary
client files still cannot create global names. The kernel-only display-open
entry admits one current master on a PROVIDER device; dropping master
revokes the sharing authority. Existing module-owned `name_open` policies
remain available for other families. No userspace ABI extension is needed.

The native X server transport uses opaque provider files, with bounded
ioctls, nested-pointer copies supplied by the trusted kernel caller, mapped
BO leases, and nonblocking event reads. It does not open an OS process FD.
The existing upstream libdrm KMS wrappers and libdrm_nouveau must use that
transport, with allocator/errno/mmap bindings local to their compilation.
The upstream no-op EXA WaitMarker is insufficient: the port's synchronous
boundary must kick its push buffer and wait on the destination BO before
reporting completion. Failures latch and retain the backing.

K2's `fx-kmod-k2.md` and `fx-kmod-k2-families.md` in the sibling kmod
worktree define NVIDIA.CKM and the single built-in server/DRM libraries.
The DDX recipe must export its port interface and keep its libdrm_nouveau
globals private; it must not embed another server in NVIDIA.CKM.

The first real sharing test found that `ldrm_set_pid` allocated a different
`struct pid` each time clients alternated. Linux `drm_auth.c` compares the
identity pointer in `drm_master_check_perm`, so SET/DROP_MASTER failed even
for the file's original process after a client ioctl. The layer now interns
live pid identities with weak registry links; file/current references own
their lifetime. The sharing fixture alternates clients before both master
transitions and checks that unbind/rebind does not accumulate allocations.

## Round 2 implementation

- `xddx/drm.c` owns native descriptors and mapping ledgers over opaque
  provider leases. It provides libdrm core version/command/master/auth/
  event entry points. Restartable ioctls are bounded by both time and count;
  failed unmap/close operations retain their entries. Event payload lengths
  are checked before dispatch. Host libc descriptors and errno are untouched.
- `nv2d/ddx/drm_linux.c` borrows an already bound device. Its files run
  upstream DRM ioctls, with trusted kernel nested-pointer copies. Persistent
  BO views use `nv61_cpu_reach` followed by `linuxdrm_bo_vmap`; the pin stays
  until unmap. Aliased native opens share one trusted display file. The
  provider performs neither a PCI bind nor a second resource acquisition.
  `nv61_bind_display` selects PROVIDER before probe; `nv61_bind` retains the
  existing OBJECTS policy for the old rendering-only path.
- Persistent mapping release uses `linuxdrm_bo_vunmap_checked` and
  `nv61_cpu_release_checked`. Their existing void callers remain supported.
  A failed unpin keeps its GEM reference; a failed unmap keeps its view.
  The provider latches a fault, retains the mapping/file and refuses a
  second release after a possibly partial callback. If acquiring a map
  fails and releasing its pin fails too, a provider-owned retained list
  keeps the otherwise unreturned lease and prevents file close. This
  follows the ordered unmap/delete lifetime in
  [upstream drm_client.c](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_client.c)
  and the reservation prerequisite of
  [TTM buffer management](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/ttm/ttm_bo.c).
  The native error boundary must preserve that lifetime when the Linux
  operation is unwound; returning success from a void release cannot prove it.
- All four libdrm_nouveau units and pristine `xf86drmMode.c` compile through
  local include wrappers. Library allocator, errno, mmap and serialized mutex
  bindings are private. Sysfs detection and the upstream unchecked event
  reader have private unused names; native detection uses GETRESOURCES and
  the common checked event reader. `drm_fourcc.h` comes from the same hashed
  release archive. The complete link is checked with nm before localization.
- `nouveau_port.c` supplies the port descriptor and exports. Probe, PreInit,
  ScreenInit, mode selection and VT operations stay upstream. Include wrappers
  add stopped-generation/CRTC/client disposal without replacing those entry
  points. A channel/fence fault retains the binding and its backing; native
  close preserves the fault instead of clearing it. Partial initialization
  requires an owner stop proof before teardown.
- Native EXA CopyArea and Render call the registered driver functions.
  Synchronous completion kicks the actual nouveau push buffer and waits on
  the destination BO. CPU access restores the original header binding;
  mixed pixmaps can retain FB storage and migrate into a new BO through the
  driver's CPU-access callbacks. This does not add a VRAM eviction policy.
- Native DRI2 copies registration strings and tracks authenticated-resource
  ownership, drawable references, buffers, pending swaps and completion counts.
  Pending operations prevent replacement/destruction. The native resources
  are pixmaps, so the upstream blit swap path applies; root-window page flips
  are not advertised. Registration is not an X wire-protocol endpoint.
- Native XVideo retains adaptor registrations, checks image/port/geometry/
  payload bounds, dispatches PutImage/attributes/StopVideo, and fences the
  destination. The planar-to-packed helper follows pinned `xf86xv.c`
  Y0-U-Y1-V ordering. WFB swizzling and rotated CRTC shadows are explicitly
  refused; the selected NV30/NV40/G7x paths use linear FB and RR_Rotate_0.
- One generated DDX source view adds an allocation-failure guard before
  `nouveau_dri2_create_buffer` dereferences a failed CreatePixmap result.
  Every original release byte remains intact; the recipe checks the exact
  insertion context before writing under `build/external/`.

Primary comparisons additionally used
[Linux DRM authentication](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_auth.c)
and the cached pristine xorg-server 1.7.7 `hw/xfree86/common/xf86xv.c`,
`render/matrix.c`, `exa/exa_driver.c` and `hw/xfree86/dri2/dri2.h`.
The latter has DRI2 interface version 3; the private consumed scheduling
record is the version-4 vocabulary required by this DDX, not an assertion of
external binary X server ABI compatibility.

## K2 integration boundary and acceptance

K2 already declares NVIDIA.CKM with `nouveau_drm` and optional `nouveau61`
prebuilt objects. Add this lane's recipe to that family's `recipes` list
when integrating K2, using `runtime_sources()`/`sources()` as with the other
DDXs; K2 strips the server sources and imports its single built-in server.
Do not link the standalone combined server into the module.
The recipe supplies K2's required `EXPORTS` field and an explicit import
allowlist. Its host gate also splits the port from the one server and runs
the common `link_ports` collision and namespace checks.

The production nv2d adapter/platform must select the DDX KMS path and wire
the native service leases, mode-provider scanout, DOS stop/restore and the
Gallium client access into that same binding. The existing rendering-only
platform is not changed into a working DDX platform by the new callable
port interface. This integration is still required before runtime admission.

The optional `test_nv30_port.py --ddx` executable links this complete DDX
beside the real nouveau model, with private libdrm symbols, and requests
Probe/ScreenInit/KMS/solid/copy/composite/DRI2/VT/teardown on NV34/NV40 and
G7x. Building that executable is separate from executing it. Its runtime
results are recorded separately from compilation. Round 3 adds real XVideo,
ROP/planemask and full-driver hang cases; production family integration
remains acceptance work. Keep NOUVEAU61_LINK false until the lead qualifies
the actual accelerated drawing evidence and its production owner path.

The Gallium transport also needs the lead-approved primary-file
authentication path: the current shared adapter opens render files
(`linuxdrm/adapter.c ld_open`, render argument 1), whereas flink-name imports
are primary-node DRI2 operations. The model client uses an actual primary
file and AUTH_MAGIC; it does not change the SDK into a DRI2 client. K2's
retained-pointer audit must include the new DRM ops/context, event callbacks
and DRI2 registrations before admitting the module for unload.

At the end of Round 2, the LP64 supplemental model executable reached the actual DDX ScreenInit
and KMS callbacks, then its first solid submission is rejected by the
existing nouveau verifier (`Permission denied`). The verifier's admitted
groups cover the Gallium nv30 stream and its transfer classes; the DDX also
creates ROP/pattern/rectangle/blit/context/software objects outside that
inventory (`verify.c group_of`, `nv_accel_common.c`). No verifier rule or
client isolation policy was weakened in this lane. Extending those rules
and models required a lead directive/review before treating the driver as
accelerated. Round 3 supplies that authorization below. The native provider latches non-retry PUSHBUF failures,
because libdrm's `nouveau_pushbuf_kick` ignores `pushbuf_flush`'s return;
successful return from kick alone cannot prove execution. This finding
blocks the owner's enable condition independently of sanitizer/H1 limits.
The observed first refusal is the binding of `NvContextBeta1` (`0x8000001b`,
class `NV01_BETA_CLASS`, `0x0012`), range 0 word 8 on subchannel 6, error
`-EACCES`. An allowlist entry for that class alone is insufficient: the
remaining DDX objects and their memory-affecting methods need the same
per-submission BO bounds, object ownership and state rollback proof as
the existing verifier. This is the historical Round 2 failure; the Round 3
inventory and model replace that limitation.

## Round 3 verifier/model extension

The final directive section approves extending the existing security contract.
The pinned `nv_accel_common.c`, `nv04_exa.c`, `nv30_exa.c`, `nv40_exa.c`,
`nv30_xv_tex.c`, `nv40_xv_tex.c` and their `hwdefs` are the inventory authority.
The primary [release index](https://xorg.freedesktop.org/archive/individual/driver/)
and [DRM UAPI](https://dri.freedesktop.org/docs/drm/gpu/drm-uapi.html) were
consulted online; release/source HTTP fetches unavailable through the research
tool are checked against the already pinned pristine files and their hashes.
The [X.Org design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
keeps drawing and lifecycle in the driver and shared server. The read-only
Resource Kit `wrkc24_3.htm` Display Driver Overview was also checked; it adds
no NVIDIA method definitions.

New methods require explicit class-specific tables and argument rules. Object
references resolve in the submitting channel. Every launch revalidates its
source and destination against that submission's BO list, including unchanged
surface state. Refusal preserves the existing transactional shadow/sync rule.
Freed object references are poisoned, and a group's replacement cannot inherit
untracked hardware state. The model executes admitted drawing independently
of the verifier and reports unsupported effects as errors. Compilation or a
method log alone cannot qualify acceleration.

The exact class/method/argument inventory and security decisions are in
[`nouveau-ddx-methods.md`](nouveau-ddx-methods.md). The checked generated
`nv04_exa.c` view (G2 in the donor's PATCHES.md) also fixes the upstream
planemask shift: the 32-bpp path retains its upstream CPU fallback, while
16-bpp ROP and pattern operations execute on the channel. The model client
uses DRI2's own resident allocation path on the small-VRAM models and
checks pixels after BO fences. Model counter assertions require actual
solid, copy, triangle and texture effects, with zero verifier refusals;
the stalled-PFIFO case requires retained files, maps and device ownership.

The private recipe continues to expose only `nouveau_ddx_*`, with a separate
port/server link gate before localization. K2 is not integrated into this
worktree's build table: its NVIDIA.CKM recipe and new retained-pointer rows
must be reconciled by the lead after merging the shared-server/DRM changes.
The production nv2d owner and SDK primary-file DRI2 path are still the
remaining integration items listed above; model admission does not wire them.

## Round 5 shared-layer reconciliation

The staging merge retains one weak registry of referenced PID identities.
Linux [drm_auth.c](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_auth.c)
compares `drm_file.pid` with `task_pid(current)` when a former master returns;
the [PID reference contract](https://github.com/torvalds/linux/blob/v6.1/include/linux/pid.h)
keeps an identity alive while referenced. Switching clients therefore reuses
the same live object, and the last reference removes it. Allocation failure
unwinds the operation with `-ENOMEM` before changing any current-task identity.
It neither borrows the preceding client's permissions nor quarantines hardware.

Linux [drm_client.c](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_client.c)
pairs GEM vmap/vunmap while retaining the GEM object. Both shared-layer release
entry points return errors and preserve the view on refusal, including
`-EBUSY` during i915's reversible device hold. The DDX event-read entry also
refuses the hold before entering module code. PRESENT propagates release
errors; NVIDIA retains its view and CPU pin and contains the owner if release
cannot complete. The DDX already retains failed mappings through its checked
release entry. No donor source or public userspace ABI changes are needed.

## Round 4 production integration

This section supersedes the production/K2 integration holds above.
`NOUVEAU61_LINK=True` selects the complete DDX recipe and the staged Linux
6.1.100 object in NVIDIA.CKM. The NV04–NV2x v3.3 port stays in that same
family module; neither port contributes another Linux DRM layer or X server.
The canonical module linker checks their combined symbols, imports, layouts,
relocations and module-band limits before packaging. Original donor files
and their hashes are unchanged.

The existing nv2d resource owner still validates the PCI function, register
window, framebuffer and reserved VRAM tail. After its idle/DM9 setup,
`nv2d_nv61_start` runs inside `fbdev_accel_probe`, lends the engines once,
binds `nv61_bind_display` (KMS PROVIDER), and calls the DDX's own Probe,
PreInit and ScreenInit through `nouveau_ddx_start`. The full GPU model calls
that same startup helper. DDX DRM files borrow that same device. fbdev receives
the pinned front BO's actual BAR1 address, CPU view and driver-selected pitch;
it keeps the original framebuffer claim as the mode-generation pin and
retains its original mapping. The independently claimed nouveau heap owns
the new BO's physical extent. No alias or GEM object is released while fbdev
uses it. Large X-server allocations use NORMAL pages instead of the small
kernel heap, with exact-size release.

One presenter/drawing claim covers the native idle/DM9 setup, DDX start,
front publication and clean-failure restart. A mode request waiting for the
presenter cannot commit while `accel_initializing` pins this generation;
its pending `changing` flag does not invalidate the borrowed view.
The DDX colour depth follows the framebuffer's channel sizes (RGB555 is
depth 15 with 16-bit storage). Upstream `nv_driver.c:NVPreInit` explicitly
refuses depth 15; that real refusal unwinds and selects the native 2D
adapter, without 3D admission. Its returned front depth is checked before
publication. The existing Gallium transport's 16-bit colour format is
RGB565; RGB555 GL leases are unsupported, so RGB565 pixels are never copied
into a differently packed scanout. The GPU model exercises the real depth-15
PreInit refusal and subsequent successful 24/32 startup.

The family returns DDX solid/copy/sync operations to the normal presenter.
Its cached CPU-access guard is cleared before entering a DDX request and
restored after the fence; console readers cannot race an in-flight writer.
Software drawing uses the same pinned front buffer after the DDX fence wait.
Gallium PRESENT also synchronizes that front before copying client pixels.
Unsupported primitives retain ordinary software dispatch. A real clean
startup failure permits the old 2D adapter to restart; a channel/fence or
teardown fault retains the DDX, mappings, claims and device with a rejecting
guard. No failure grants CPU access or a second owner.

For a mode change, DOS handoff or module unload, the existing owner stop
closes render clients, synchronizes the DDX, copies the desktop back to the
retained firmware view, withdraws the borrowed front, destroys the DDX and
unbinds nouveau. `dispnv04/disp.c:nv04_display_destroy` restores the saved
encoder/CRTC state. The ordinary firmware mode-provider transaction then
sets DOS/Win32 modes; the next desktop activation creates fresh DRM/DDX
objects and sets its KMS mode again. The DDX is the desktop KMS owner; this
change does not invent an additional DOS mode-provider implementation.
Upstream `NVLeaveVT` alone only drops master, so it is insufficient to
withdraw this owner's backing.

Research checked the [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[DRM primary/master/render-node rules](https://dri.freedesktop.org/docs/drm/gpu/drm-uapi.html),
[DRM authentication](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_auth.c)
and [GEM handle/name lifetime](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_gem.c).
The pinned [DDX 1.0.1 release](https://xorg.freedesktop.org/archive/individual/driver/xf86-video-nouveau-1.0.1.tar.bz2)
`nv_driver.c`, `nv_accel_common.c`, and the pinned [Linux v6.1.100 display source](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/nouveau/dispnv04/disp.c?h=v6.1.100)
were compared locally; direct online source fetches unavailable through the
research tool are not claimed as successful online reads. Resource Kit
`wrkc24_3.htm` (read-only extracted media, Display Driver Overview) confirms
common software drawing/fallback outside the minidriver; it supplies no
NVIDIA programming contract.

Host evidence and exact lead reruns are in `build/codex/ddxnouveau-report.md`.
LP64 GPU models supplement the kernel i686 compile/link gates; they do not
replace the i386 H1 adapter or hardware evidence. The existing primary-file
authenticated DRI2 model remains separate from the SDK's render-file
personality; this round makes no new userspace ABI.

## fx-nvops continuation: v3.3 display-file composition

The same complete 25-unit DDX and private libdrm 2.4.110 run against the
separate retained v3.3 device through `nv2d/ddx_vieux.c`. That adapter
aliases one private trusted display file, bounds descriptor/map lifetimes
and preserves errors discarded by upstream void callbacks. Original
v3.3 KMS/auth/GEM handlers, reference-counted master groups, native event
reads and checked GEM/pin/TTM views live in `mesa/display.c`. Ordinary
process controls keep their existing bounded user-copy policy.

`test_nouveau_port.py --ddx-vieux` links the whole original DDX/server/
libdrm composition beside the original DRM personality, preserving their
separate symbol namespaces. Twenty direct/synthetic-bridge chip models
exercise KMS, solid/copy pixels, authenticated DRI2 name imports and swaps,
VT return and clean teardown. The model adds the GDI rectangle effect and
keeps the original NV04 trapped software methods active. Host Clang's ELF
registration guard stays shared across executable TUs before localization;
sanitizer checks and ODR detection remain enabled.

The production native-provider front publication and its GL/DOS/retained
PM ownership are still separate integration work. The currently forced
GLXVBlank/PageFlip/HWCursor options, native WFB and rotated-CRTC services
remain outstanding whole-driver obligations. This section makes no
operational-family admission claim.

## fx-nvops continuation: native v3.3 production owner

The older native mode provider now starts this complete DDX on its retained
v3.3 device and publishes the DDX's own pinned root BO. The original CRTC
graph remains authoritative; native GL borrows that exact front. Persistent
TTM CPU views detach around registry front transfer and retained PCI PM,
retaining references/pins and requiring identical virtual addresses on
return. The fbdev delegation is a checked registry view with matching cache
type, revoked before the parent's generation changes. EXA fill/copy/sync
serve the native presenter; DOS and console return close DDX files before
original saved-display restoration. The disposable GL admission check now
requires the exact permanent channel identities, including the DDX channel.
Master/CRTC/framebuffer withdrawal waits for borrower release.

No additional upstream source is imported or patched. Linux v3.3
`drm_crtc.c:1806-1967,2228-2268,3143-3220`, `nv04_display.c:188-277` and
`nouveau_drv.c:169-380` remain the mode, handback and retained-PM authority.
The model composes the original DDX/libdrm/DRM/Mesa paths; native registry,
display/fbdev and presenter tests exercise the production glue separately.
This closes that production integration hold on the tested discrete models;
the forced GLXVBlank/PageFlip/HWCursor options and native WFB/rotated-shadow
obligations above remain. Whole-family admission is still incomplete.

## fx-nvops continuation: original KMS cursor

The HWCursor override is removed. Original nouveau 1.0.1
`drmmode_display.c:380-439,1242-1251` and both pinned dispnv04 backends
(Linux v3.3 `nv04_crtc.c:892-1007`; v6.1.100
`dispnv04/crtc.c:928-1040,1250-1251`) implement the cursor. Native
`accel_ops` now call its registered image/colour/move/show path through
the existing common CRTC cursor multiplexer. The private
`nv2d/ddx_cursor.h` converts native bitmap order and colours only.

Nouveau registers during ScreenInit before setting `vtSema`
(`nv_driver.c:1186-1215`); native server registration now validates the
CRTC graph without requiring that later runtime flag. Image/move/show
callbacks and reload still require the appropriate active-VT authority.
The original-driver models check actual programmed cursor positions before
and after retained cycles; native presenter fixtures check bitmap order,
colour conversion and the module wrapper calls. This supersedes only the
HWCursor hold above. GLXVBlank/PageFlip, WFB and rotated shadows remain.

Registration still executes the pinned initializer's hardware hide before
VT entry. A registration-scoped flag permits only that hide; image/move/
show and ordinary reload retain their runtime checks. The host regression
registers with vtSema false, observes the original hide, then confirms
that reload cannot upload, move or show before VT entry.

## fx-nvops reachability correction: WFB

The earlier generic WFB hold is not an NV04–NV40/G7x admission gap.
Pinned 1.0.1 `nv_driver.c:804-808` assigns wfb_enabled only when
Architecture >= NV_ARCH_50, and `nouveau_exa.c:157-165` similarly restricts
the wrapped tiled-pixmap path. Every chipset in this directive selects an
earlier architecture; the original WFB unit remains compiled unchanged.
The native server's WFB refusal therefore remains an NV50+ service boundary.
Rotated CRTC shadows, non-origin/different-front multihead publication and
the forced GLXVBlank/PageFlip options remain actual gaps for this lane.

## fx-nvops module composition

NVIDIA.CKM includes the complete common DDX and private libdrm for both
DRM personalities. With NOUVEAU61_LINK off, only the NV61-specific
`ddx/drm_linux.c` platform transport is excluded; `ddx_vieux.c` supplies
the retained v3.3 transport. The module recipe takes the actual selected
prebuilt backends, imports the one common server through versioned library
exports, and does not embed another server. The NV04-only real C-loader
fixture and the canonical dual-backend module link both pass. Common
DDX/libdrm notices and credits follow that composition; Linux v6.1.100
notices and its credit remain conditional. No image was built.

## fx-nvops continuation: rotated-view admission finding

An attempted common Render opt-in reaches the original nouveau 1.0.1
shadow/matrix/FB path, but the complete v3.3 model exposes a missing native
CPU-view lifetime. Original explicit GEM placement can move a mapped BO
between VRAM and GART; TTM_PL_FLAG_NO_EVICT is not immutable-address
ownership. Native raw CPU pointers cannot follow that move, and later
2D copy or retained-PM map reacquisition fails. The original strict map
check quarantines the device on uncertainty.

The attempted Render integration, matrix/RepeatNone changes and new host
compositions are withdrawn from the operational diff. The driver keeps
its previous Render configuration. A stable native virtual mapping of
movable BO backing is required before enabling the whole rotation path,
including original teardown, 2D reuse and retained PM. The failure evidence
and a reviewable investigation patch are in build/codex/nvops-report.md.
No whole-family admission claim is made.

## fx-nvops continuation: movable native views and rotation lifetime

The v3.3 display-file adapter now retains a native virtual reservation and
a GEM reference per mapping, rather than a permanent TTM kmap and extra
placement pin. Original Linux v3.3 `drm_gem.c:695-701` retains mmap by
reference; `ttm_bo_util.c:505-543` requires arbitrary-page vmap, and
`ttm_bo.c:354-436,1620-1639` invalidates mappings on relocation. The
native serialized return boundary rebinds owned page aliases to the BO's
current VRAM or TT backing. Original KMS/channel pins remain upstream.
Temporary original TTM maps hold the required BO reservation. Native
aliases detach for publication/sleep and preserve their VA when restored;
the physical VRAM offset may change through original retained PM.

`mesa_cpu_views.h` validates every pinned RAM page or live heap translation
and its cache bits before using `vmm_replace_frames`. The VMM preflights
the whole range and all alias types before changing PTEs; it adds no panic
path. Original placement, GPU copying, fences and mode programming remain
in the complete pinned drivers.

The common Render hook now reaches original nouveau 1.0.1 rotated shadow,
FB/modeset/redisplay/destruction callbacks and the complete server rotation
view. G3/G4 correct the original RepeatNone edge constants through checked
compile copies, preserving the original zero-border behavior and all
pristine donor hashes. The Rankine generator includes the complete 8x16
texture matrix stripe, retaining every draw-time memory check. Full host
DDX compositions include all 32 original pixman units and the production
Render bridge; `nm` checks external definitions before localization.

The combined regression includes 90/180/270/reflection, unchanged outside
pixels, retained same-size shadows, unrotation, ordinary 2D reuse, three
original retained-PM cycles, cursor/DRI2/VT and final cleanup. Celsius
textured quads have an explicit bounded test-model subset; the existing
Mesa triangle model is unchanged. This supersedes the earlier withdrawn
rotation implementation and contiguous-only vmap finding only where the
new host results pass. Native publication of different rotated/multihead
scanouts and vblank/MSC/event/page-flip scheduling remain open, as do NV61
movable native views and retained PM. Full admission is still incomplete.

## Integrated native mode replacement

The [X.Org DDX mode-switch contract](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
delegates the new mode to the active screen driver. The pinned nouveau
1.0.1 `nv_driver.c:302-307` likewise routes `NVSwitchMode` through
`xf86SetSingleMode`. The retained DDX has display-file GEM mappings;
`mesa/display.c` owns their pause/rebind transaction. The older private
scanout CPU API in `mesa/device.c` deliberately returns `-EBUSY` while
display files exist.

The integrated serialized mode-replacement wrapper must reclaim native
publication, mark it unpublished, then let `native_set_impl` acquire the
DDX mappings through `native_ddx_cpu` exactly once before destroying and
recreating the original DDX. Calling `nv_mesa_kms_cpu` in between crosses
the private scanout/display-file ownership boundary and can never acquire
the DDX's mappings. Preserve the existing consumer/binding exclusion and
failure propagation. The native lock fixture must enforce this private
API refusal and count the sole display-map acquisition on a published
mode change; successful standalone fixtures are not a substitute for it.

## fx-gpunv: GLXVBlank and PageFlip on the DDX's own defaults (2026-12-19)

`nouveau_ddx_start` passed `{"GLXVBlank","false"}` and `{"PageFlip","false"}`
to every native start. It now passes no options, so the DDX takes the
defaults an X server without an xorg.conf Device section gives
(xf86-video-nouveau 1.0.1 `nv_driver.c:816-842`):

- `GLXVBlank` stays `X_DEFAULT`: `pNv->glx_vblank` is only ever set by the
  option, so it is false and `can_sync_to_vblank` (`nouveau_dri2.c:203-212`)
  answers false; a DRI2 swap blits at once, as on Linux with that default.
- `PageFlip` follows `NOUVEAU_GETPARAM_HAS_PAGEFLIP`, which both kernels
  answer 1 (Linux v3.3 `nouveau_state.c:1232-1234`, v6.1.100
  `nouveau_abi16.c:233-235`), so `has_pageflip` is true. `can_exchange`
  (`nouveau_dri2.c:181-200`) also needs `DRI2CanFlip`, which the native server
  answers false for its pixmap-only resources (`xddx/dri2.c`), so no DRI2
  exchange or flip is scheduled.

No production path issues DRI2 swaps through the DDX: GL and Direct3D
clients talk to the kernel directly and pace their own swaps on the kernel's
vblank (f7-family-nvidia-nv04-nv20.md and f7-family-nvidia-nv30.md section
32). This supersedes the "forced GLXVBlank/PageFlip options" holds above.
Native publication of rotated, non-origin or multi-front scanouts stays open:
`ciuki_nv_display_target` publishes one front at origin (every lit CRTC on
the same BO), because the common presenter has one scanout and no CiukiOS
configuration surface asks for an extended, rotated or different-front
layout; it needs the common multi-head/rotation display contract. Lead
decision D10 (2026-12-20, fx-nvops directive "Round A6"): that publication
moves to a common display directive after the ISO; until then one front at
origin is the supported layout (f7-family-nvidia-nv30.md 34.4).

## fx-nvops round A6: the 6.1 DDX across Stand by (2026-12-20)

The nouveau61 owner keeps the DDX across Stand by as X.Org does with a
driver that registers no `PMEvent` (xorg-server `hw/xfree86/common/xf86PM.c`):
`nouveau_ddx_leave` (xf86-video-nouveau 1.0.1 `nv_driver.c:356-367`
`NVLeaveVT`: `drmDropMaster`) before nouveau's own suspend and
`nouveau_ddx_enter` with the same layout and mode after its resume
(`nv_driver.c:328-354` `NVEnterVT`: `drmSetMaster`, `xf86SetDesiredModes`).
`xddx_leave` forgets the resident rows, so the owner applies them again.
The DDX's kernel views stay: `drm_linux.c` counts them
(`struct nouveau_ddx_drm` `views`, incremented when `map_file` maps an
object, decremented after its `vunmap`) and the owner holds the layer
device with exactly that count (`linuxdrm_device_hold_views`). Each view's
object is pinned before its `vmap`, so TTM's eviction at suspend does not
move it and EnterVT finds the same front at the same offset (checked; any
difference is a fault). This replaces, for the 6.1 port, the "NV61 movable
native views" the previous section left open for retained PM: the views do
not move, and the contents of pinned objects are regenerated after the
resume (desktop repaint, fbdev's video-cache epoch, cursor image).
Details and deviations: f7-family-nvidia-nv30.md section 33.
