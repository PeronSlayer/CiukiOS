# OpenChrome 0.6.0 DDX platform contract

## Final integration: resident storage and shared ownership

The final integration combines the resident-primary display interface with
the canonical DDX/master binding. Compare the retained 0.6.0
`via_driver.c:287–300` (`VIAAdjustFrame`) and
`via_display.c:1339–1394` (`viaIGA1SetFBStartingAddress`) with the
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
Keep the complete upstream viewport callbacks behind the existing shared
`xddx_adjust_frame` service. The native owner admits only registry-owned
resident rows, checks both source and destination against the visible or
resident band, and revokes that admission before releasing storage. Never
draw through the gap containing DDX BOs or let a void home callback conceal
a failed restore. Shared retrace polling retains its existing bounded wait.

The original [0.6.0 EXA registration](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_exa.c#L826-L854)
sets maxY to 2047 and publishes the measured memorySize. The shared resident
service enforces those registered bounds; the historical native engine's
4096-row coordinate range is not its allocation limit. Project the actual
linear EXA row/memory bounds through private chrome_info into the native
heap planner before selecting or claiming a span. Otherwise a larger VRAM
aperture produces an unusable reservation beyond the registered EXA range.
Keep the original EXA values, and test actual registry span selection through
the complete DDX, including disjoint claims and last-row copies. This is
platform allocation geometry, with no new public ABI or device programming.

The master is bound once, before DDX PreInit; the old post-activation bind
must not overwrite its live platform. Preserve integration's cursor
registration-before-VT service and both imports' provenance records. The
log schema is regenerated from the combined sources. These changes do not
qualify the remaining secure XvMC application frontend, rotation, positive
H6 transport or whole hung-device recovery. The online lifecycle was available.
Individual web endpoints failed; the GitHub connector rechecked pinned EXA
registration and empty rotation hooks against authenticated 0.6.0 source.

## Round 2 continuation: native DRI screen transaction

Final integration's ATI refusal fixture also audits the common native entry
boundary against pinned [1.7.7 dri.c](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c).
Its complete constructor installs the original eight default wrapper pointers;
the former zero-record fixture expectation is obsolete. Native close, finish
and device-info calls must check null/out-of-range screens before the upstream
private/accessor macros. Device-info refusal leaves every output unchanged.
Optional lock/unlock/close on an absent private retain the upstream no-op;
an existing private still requires the live owner and lock/quarantine checks.
These are platform preconditions, not replacement DRI algorithms or missing
hardware-service success. Keep strict sanitizer and foreign-owner fixtures.

The retained X.Org 1.7.7 `hw/xfree86/dri/dri.c` and `dristruct.h`
define the screen/entity, SAREA, context and nested-lock lifetime. Compare
them with the [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and the [Linux primary-file contract](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication).
The latter is an ownership contract, not permission to open another master.
The shared native implementation must borrow the existing master's context
and maps, preserve its live SAREA, and propagate failed locking/retirement.
The native VIA ioctl path already preserves client register images and the
2D baseline synchronously. Its DDX uses the upstream kernel-swap personality
instead of requesting a Linux SIGIO context switch that this module never
emits. Retain the complete upstream screen and resource functions; native
authorization and checked allocation/cleanup belong at their boundaries.
The Resource Kit files at the supplied read-only path were checked:
`wrkc24_3.htm` contains the **Display Driver Overview** subsection
(lines 202–212) under Configuring Device Settings; it describes common DIB
drawing and generic VGA fallback on failed driver initialization.
`wrkc26_5.htm` describes graphics compatibility settings. Neither specifies
a VIA reset or CRTC rotation algorithm. Evidence below must distinguish the DRI screen
transaction from the decoder frontend and real board qualification.

## Round 8 EXA ownership and pending teardown

Checked the [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and the pinned server's `include/exa.h:547–576`: MarkSync is optional,
WaitMarker is required, and a marker denotes completion of earlier rendering,
not necessarily whole-engine idle. The online 1.7.7 EXA source fetch failed;
the authenticated cached 1.7.7 archive (exa.c:1037–1087) and local headers
control actual behavior/signatures. Its exaDriverFini is a no-op; the native
server deliberately adds a final pending wait. Keep the original
OpenChrome marker and full-idle predicates; no new register sequence.

Extend the single shared server handoff for EXA with an optional per-port
`idle_2d(ScrnInfoPtr)` hook. EXA handoff requires this checked, bounded,
chip-specific whole-engine idle postcondition in addition to MarkSync/
WaitMarker, supported_3d and the existing GPU-owner stop/resume capability.
The default refuses. Run it while ACTIVE, after marker completion, before
publishing BORROWED_3D. Any error, transport fault or timeout retains ACTIVE.
Existing XAA admission remains unchanged. A private VIA adapter provides
its already checked release idle predicate for future boundary wiring; this
does not supply the missing generation-checked VIA owner or enable admission.

Shared EXA marker publication/wait/finish must refuse foreign VT/3D access.
A failed MarkSync or WaitMarker keeps pending state and quarantines that
screen's EXA record across fault clearing. Fini cannot detach a record whose
wait failed. Only a proven owner recovery/new generation may retire it.
Callbacks' void return is not completion proof. This is platform failure
propagation, not a change to the pinned EXA record or public SDK ABI.

The release's viaExitAccel frees the sync BO before calling exaDriverFini;
the native server's added pending wait makes that ordering unsafe. Drain and
finish EXA while command/VQ/marker storage is still live, before releasing
any engine resource. On a pending wait failure
retain every resource and latch the private acceleration quarantine; do not
let a later whole-engine idle answer hide that failure. Preserve successful
release order after this precondition. Read-only Resource Kit wrkc24_3.htm,
Display Driver Overview, supports generic initialization fallback; it does
not establish a VIA stop/reset sequence. Production admission remains refused.

## Round 7 checked EXA completion

The authenticated [OpenChrome 0.6.0 release](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2)
`via_exa.c:478–528` returns from a void engine sync after MAXLOOP and reads
the AGP marker through a non-volatile, unbounded loop. Preserve the original
chipset-specific queue-then-idle predicates and unsigned marker wrap test.
Bound each sync transaction by the shared engine deadline and an independent
iteration limit; check the shared transport fault after every status read.
An answer synthesized to unwind an upstream loop cannot establish idle.
Require the checked transport and clock, refuse foreign VT/3D ownership, and
retain acceleration resources on failed sync/exit. A private acceleration
quarantine survives clearing the server fault; only the future owner recovery
provider can authorize reuse. Screen/video operations must respect it too.

Marker polling requires a live, mapped, aligned sync BO and reloads its word
with volatile semantics. The completion comparison stays exactly the release's
unsigned subtraction against `1 << 24`, including rollover. Missing storage,
stalled progress, missing clock and elapsed/iteration exhaustion fail closed.
Marker completion is a fence observation, not a full GPU idle/DRM stop proof.
Do not enable native AGP/DRI or EXA 3D handoff merely because this wait is now
bounded. Those still need shared providers and generation-checked ownership.

Apply the same checked engine predicates (excluding the 3D busy bits as in
the release) before PCI command writes. Validate the complete CPU packet
stream first: header-1 address/value pairs, header-2 selector/payload and the
release's vertex-data exception. Reject truncated or unknown packets before
any write, and stop immediately on checked access failure. Preserve selector,
payload and register-write order for valid packets. Discard the failed CPU
batch while retaining its storage and GPU BOs; fault/quarantine prevents
resubmission. This parser is for the DDX's private generated batches, not an
untrusted DRM command verifier or admission of the missing AGP provider.

Native CloseScreen must recheck screen/fault/quarantine state after video
exit, acceleration exit and VT restore, before proceeding to the next release
stage. The upstream void callbacks cannot communicate failed stop by return
value. In particular a failed EXA exit must retain the front BO and maps as
well as VQ/sync/command resources. Screen-resource operations and close
refuse away/3D state before any access. These local stop guards do not supply
the missing production owner recovery or qualify the complete VT lifecycle.

The source audit also finds that release `viaAccelMarkSync_H6` programs
`VIA_REG_DSTBASE_M1` from `curMarker >> 3`, whereas H2 uses `markerOffset >> 3`.
Keep this release code unchanged and unadmitted pending upstream-source and
DRM-owner qualification of the H6 destination address. Host marker-wait tests
write the modeled BO directly and do not establish that either engine really
executes its AGP marker blit, raises an IRQ or stops DMA.

The [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
provides generation/VT requirements (the publication is 1.9.3; the pinned
1.7.7 source controls signatures). Read-only Resource Kit `wrkc24_3.htm`,
Display Driver Overview, supports common software drawing and generic display
fallback after initialization failure, but supplies no VIA stop/reset proof.
No new hardware register sequence or successful missing service is introduced.

## Round 6 checked overlay transport

The authenticated release's `via_xv_overlay.c` waits directly on volatile
BAR1 pointers, continues after several exhausted 50,000-read loops, and has
unbounded VBI/HQV-idle loops. `via_xv.c` also accesses the video register
struct directly and returns success after an overlay update fails. Compare
the [release archive](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2)
with the [X.Org lifecycle and Xv contract](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The latter publication describes 1.9.3; pinned 1.7.7 controls signatures.
The Resource Kit `wrkc24_3.htm` Display Driver Overview supports software
drawing/fallback, and supplies no VIA register recovery sequence.

Route video register accesses through shared checked 32-bit MMIO. Preserve
the release's offsets, masks, ordered writes, secondary-HQV choice and
retry writes. Bound each overlay wait by its original attempt limit (50,000
where specified), plus the shared engine time budget; bound previously
unbounded loops too. A retry write must not restart the time budget. Refuse
an absent clock/checked transport, away VT or 3D borrow. Inspect the fault
latch after every access: a supervisor's synthetic loop-ending value never
proves completion. An exhausted wait latches timeout and retains live SW/HQV
BOs for owner recovery. Never report a successful flip/update or free their
backing after a failed stop. Keep generic rendering fallback available.

Make the CPU register buffer fallible and generation-owned, validate its
cursor before any indexing and stop flushing on the first access failure.
Successful hide must drain its command-fire bits and require the release's
HQV-idle/flip-clear predicates before surface destruction; these local
predicates are not a DRM/DMA stop proof. Adaptor registration and
full DMA/DRI/owner recovery still require shared providers and full lifecycle
qualification before admission. Do not add a private server or successful
placeholder for those providers.

Native video save/restore uses the original 256-byte register image and
ordered per-field restores through checked MMIO; partial saves are invalid.
Adaptor pointers belong to each VIARec, port/DevUnion/list allocation failures
unwind unpublished records, and successful exit clears every pointer and the
CPU register buffer. PutImage validates inputs and propagates actual flip or
update refusal. Surface replacement stops the old video first. Compare
allocation geometry against `dwV1OriWidth/Height`, since the release mutates
SWDevice source dimensions while clipping. Merely allocating a surface must
not set VIDEO_SWOV_ON. A failed stop retains BOs and adaptor records even
after the server fault is cleared; only owner recovery may resolve that state.
The host fixture calls the real copy/flip/update paths for six formats, but
the common Xv service's lack of client dispatch still blocks runtime use.

Owner integration must also close a shared handoff gap: `xddx_sync` already
dispatches EXA, but `xddx_handoff_3d` still requires an XAA Sync callback.
The shared owner lane must admit an EXA-only screen through its real
MarkSync/WaitMarker path, with a checked idle postcondition and fault refusal,
before setting BORROWED_3D. OpenChrome's void `viaAccelSync` has a MAXLOOP exit
and its AGP marker path waits on mapped memory; neither return nor marker
storage alone proves idle. Keep the current missing-capability refusal until
the generation-checked VIA stop/resume provider and these original EXA/DRI
wait semantics are qualified. No false supported_3d hook is introduced here.

## Round 5 native screen-resource transaction

The pinned release's `via_xf86crtc_resize` frees the replacement front BO on
failure without restoring the root pixmap or any CRTC already programmed to
that BO. Its shadow branch also frees the old pixels before success. The
[X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
requires mode/VT restoration and per-generation ownership; the native server
has no Shadow/Damage provider (`shadowSetup` refuses). Refuse a requested
shadow screen before allocating or programming anything, rather than silently
dropping the requested shadow path. DRI/KMS resize remains upstream and
unadmitted until the shared provider exists.

For native UMS resize, validate the screen, dimensions and callbacks before
allocation. Keep the old BO, root header, dimensions and pitch until a new BO
is allocated/mapped and the header accepted. Drain the actual EXA engine
before changing a live front buffer, and verify the original chipset-specific
idle predicate after the void sync routine returns: exhausting its MAXLOOP
bound is not proof of idle. A still
busy status latches timeout before any header or scanout change. Resize is
permitted only in the active 2D state, never during a 3D borrow.
Use the driver's original CRTC callbacks through the shared mode service. On
failure restore the old software header
and retry the old modes; free the replacement only when every attempted CRTC
has restored successfully. A transport/restore failure retains both BOs and
latches a fault. No subsequent resize or CloseScreen may release the retained
BO: generation-checked owner stop/restore recovery is still required before
runtime admission. No fabricated idle or successful restore is acceptable.

Front-buffer pitch must describe complete pixels as well as the driver's
16-byte row alignment. In particular RGB888 needs a multiple of 48 bytes;
rounding to 16 alone and truncating `pitch / 3` loses bytes on every row.
ScreenInit and resize use the actual BO pitch. Root resource creation always
reinstalls its wrapper after the chained callback, including a failure, and
rejects absent front/shadow storage before publishing a pixel pointer.

The release notes explicitly list early-chip hardware cursor support as
unimplemented. Upstream subsequently tried mono support in commit
`9dec320b2868a42765bc9467970b8372a3fd2897` and reverted it in
`0f5de30afc448aa6b0c231d1104f3fc4baeb307c` on the same day
([author's patch announcement](https://mail-archive.com/openchrome-devel%40lists.freedesktop.org/msg03326.html),
[revert announcement](https://mail-archive.com/openchrome-devel%40lists.freedesktop.org/msg03327.html)).
These sources do not qualify that path; retain explicit software fallback.
The Resource Kit Display Driver Overview (`wrkc24_3.htm`, read-only) supports
common software drawing and fallback after failed initialization. It does not
provide a VIA-specific recovery implementation.

The same BO audit covers Xv's `CreateSurface`/`AddHQVSurface` allocation
transaction. Keep upstream FOURCC pitches, plane offsets, HQV address registers
and buffer counts. Reject unknown formats, zero/odd planar dimensions and
overflow before allocation; refuse XvMC without DRI. Check maps before fills.
`ViaYUVFillBlack` must treat its length as bytes, fill exactly the allocated
surface BO, and never write the release's two bytes per one-byte count. A
failed second BO allocation/map unwinds both unpublished BOs and metadata.
Do not replace an existing live surface implicitly; the caller must stop and
destroy it first. Destruction clears BO pointers and is idempotent. An access
failure while publishing HQV addresses retains both BOs and marks the private
surface quarantined; native screen operations and surface destruction refuse
release pending owner stop/restore recovery. This qualifies allocation and
retention, not the Xv dispatch, DMA, overlay waits or the unavailable XvMC
provider, which still block admission.

## Round 4 BO and cursor lifetime contract

The [pinned release](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2)
controls allocation and register sequences. Its `umsCreate` puts the linear
interval after the framebuffer area, leaving no bytes for the subsequent
front-buffer BO in the non-DRI path. In CiukiOS's native EXA profile there
are no independently allocated X pixmaps: initialize the shared nonmoving
linear manager over the measured `[FBFreeStart, FBFreeEnd)` interval instead.
The front buffer is allocated first; VQ, sync and cursor BOs then occupy
disjoint allocations. Validate bpp, aperture and interval before division.
The original DRI heap split remains untouched and unadmitted.

Keep upstream BO formats and pitch alignment, but reject unknown formats,
zero dimensions, non-power-of-two alignment and overflowing pitch/size before
allocation. Check allocation and map failures before dereferencing. Native
BO mappings must fit the measured VRAM aperture; do not manufacture a memory
size. Honor requested byte alignment through the pixel-based fbman service.
Remove the duplicated sync BO allocation in `umsAccelInit`; null freed BO
and marker fields so failed initialization can be cleaned up and retried.
EXA record/command-buffer initialization must also roll back either
allocation and a refused shared registration before returning failure.
Faulted engines still require the owner's stop proof before production frees.

Cursor setup uses a small private lifetime helper around the release's real
IGA callbacks and shared cursor registration. Allocate and validate every BO
before registration; any failure frees all cursor BOs and keeps software
cursor fallback. The 0.6.0 CLE266/KM400 path allocates a 256-byte mono BO but
registers only ARGB loaders. Explicitly refuse that inconsistent hardware
cursor setup until an upstream mono implementation is provided; do not invent
register programming or relabel it complete. Later chips use the release's
64x64 ARGB geometry and register sequences. Bound uploads to that image size,
check maps, and never copy page-rounded BO padding from a smaller image.

Audit fallible record/panel/clock allocation in generated views and document
every change. Tests use actual release functions, allocation cuts, measured
intervals, guard bytes and original register writes. This follows the
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and the Resource Kit Display Driver Overview's drawing/fallback model
(`wrkc24_3.htm`, read-only research). It supplies neither DRI nor admission.
Correction to the previous report: `VIACloseScreen` does not unmap persistent
PreInit mappings; `viaUnmapMMIO` is called on PreInit failure. Repeated screen
generations still need BO/pointer reset and complete lifecycle qualification.

## Continuation on the unified server

All server services in this continuation belong to the single xddx server.
The source-only audit must compile `server_sources()` with `server_flags()`
and `server_includes()`, separately from OpenChrome's driver configuration.
It must inspect the uncollected objects with nm, including duplicate external
definitions, before collection can hide unreachable code. Report driver-only
and shared-server sizes separately; neither is an admitted kernel-size delta.

The existing read-only `pci_at`/`pci_read` catalogue is sufficient for VIA UMA
discovery. Implement exact-slot lookup with stable generation-owned records,
bounded enumeration and explicit NULL on absence. Discover a PCI-to-PCI parent
from its actual secondary/subordinate bus registers, never by assuming that
the host bridge parents every GPU. Unknown functions, domains other than zero,
failed configuration reads and ambiguous topology must refuse discovery.
The native catalogue currently represents domain zero only. Configuration
read failures must zero the result even when a failing provider wrote it.
Reference: libpciaccess's upstream
[iterator source](https://chromium.googlesource.com/chromiumos/third_party/libpciaccess/+/refs/heads/master/src/common_iterator.c),
and the pinned server/DDX sources. This reuses the established platform seam;
it neither invents PCI records nor authorizes configuration writes.

Complete the shared CRTC cursor multiplexer against the pinned server's
`hw/xfree86/modes/xf86Cursors.c`: validate callback availability before
registration, retain cursor format/image/colors/position, convert realized
source/mask bits to ARGB for an ARGB-only CRTC, restore them after mode/VT
changes, and release registration and backing exactly once. Support native
32/64-pixel identity cursors; reject rotation before programming. Inactive
CRTCs and away VTs receive no cursor traffic. Allocation failure must leave
the old registration intact. A CRTC lacking a required callback must use the
existing software-cursor refusal, never dereference a NULL callback. This is
the native presenter service, not an X pointer-device or RandR protocol port.
Allocate the ARGB working image only for a CRTC that needs conversion or for
explicit ARGB support. A mono-only family keeps its original arena budget;
the Rage 128 model must still admit both acceleration and its hardware cursor.

The [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
is the lifecycle reference (its published version is 1.9.3; pinned 1.7.7 code
controls exact signatures). The Resource Kit's `wrkc24_3.htm`, Display Driver
Overview, supports retaining the common software fallback on failed device
initialization. The complete DRI/KMS/XvMC path and serialized VIA DRM handback
remain mandatory before runtime admission; neither symbol closure nor a
cursor/UMA fixture grants ownership to the source-only port.

The no-DRI release has two unconditional references into `via_kms.c`, even
though its Makefile excludes that unit without DRI. Build its common window
selection function in the UMS profile; enclose only its DRM modesetting part
in HAVE_DRI and explicitly refuse KMSCrtcInit without that facility. This
does not substitute a KMS implementation. Correct the common function's
reversed largest-area assignment, retaining the first CRTC on equal overlap.
Test disjoint, disabled and competing CRTC rectangles through the actual
release function. The 1.7.7 native server also supplies fallible option-record
creation and driver-default collection; explicit platform options take
precedence. File-backed mmap has no native provider and must fail with ENOSYS,
as shadowSetup does, rather than accept an unimplemented DRM mapping.

Qualify the release's actual `umsPreInit` UMA switch and `viaMapMMIO` resource
transaction through the shared catalogue/multi-aperture services. A missing
required host or memory-controller function must fail before its unchecked
upstream dereference, with no substitute memory size. Keep the original UMA
bit decoding and 256 MiB aperture clamp. Exercise each of the three mapping
failure cuts (register, BLT, VRAM) and require balanced unmaps. The host model
can prove these sequences and refusal; it cannot measure a physical board's
UMA reservation or qualify its BIOS handoff.

The private xddx PCI input must carry the bound function's actual BDF/domain
into libpciaccess. Existing callers default to domain/BDF zero; the VIA owner
must populate the trailing identity fields before using parent discovery.
Only domain zero is served by the present catalogue. Primary-init bookkeeping
belongs to each server run's entity, rather than an unreset process-global
flag that could leak between families on the unified server.

OpenChrome polls status in BAR1, whereas earlier ports' wait tables are
relative to BAR0. Add an optional per-port `physical_wait(address, width)`
hook to the shared server before its existing BAR0 table fallback. Only
validated mapped accesses reach it. It returns the port's stable wait record;
the existing 500 ms supervisor, fault latch and write exclusion still control
timeouts. Exercise the original `viaAccelSync` for H2/H5 with BAR0 deliberately
different from BAR1; a timeout must unwind without granting an idle proof.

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

## Operational dependency continuation (fx-chromeops)

The recorded service gaps above describe successive source states. The current
unified server already provides multi-aperture and retained PreInit mappings,
I2C/DDC, EXA pixmaps, framebuffer allocation, Render, Shadow/Damage and CRTC
rotation. Their availability alone does not provide a VIA owner. Admission
continues to require the complete owner/DRI/VT and recovery transaction.

Primary sources were checked online at the [X.Org release index](https://xorg.freedesktop.org/archive/individual/driver/),
[server release index](https://www.x.org/releases/individual/xserver/),
[DDX lifecycle design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[Mesa 7.11.2 archive index](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and [Linux 6.1 DRM internals](https://docs.kernel.org/6.1/gpu/drm-internals.html).
The source-browser/archive endpoints for individual files were unavailable;
the exact implementations were compared with the retained, hash-checked
release files. The lifecycle publication describes 1.9.3; 1.7.7 determines
the function signatures and sequences here. Read-only Resource Kit
`wrkc24_3.htm` (Display Driver Overview) and `wrkc26_5.htm` (graphics
compatibility options) support common drawing/fallback and attempting
available acceleration. Neither supplies a VIA reset algorithm.

Two operational dependencies are changed in this continuation:

| Source/version | Complete upstream path and adaptation | Host evidence |
| --- | --- | --- |
| xorg-server 1.7.7 `hw/xfree86/modes/xf86Crtc.c:2487–2621` | Whole `xf86PrepareOutputs`, `xf86PrepareCrtcs`, `xf86SetDesiredModes`; generated C6–C8 view, native callback/record/fault checks. Replace the single-mode `(0,0)` desired-mode placeholder. Restore each enabled CRTC's desired mode/origin/rotation/transform; retain closest-mode fallback when its desired mode is absent. Transform storage uses the pinned fallible `RRTransformCopy` and allocation-free rollback around the existing checked native mode transaction. | `xddx_desired_modes_test.c`: distinct CRTC modes/origins, disabled CRTC, absent saved mode, callback failure, DPMS fault, allocation cuts, transform deep-copy/release/rollback. This is shared-service evidence, not a VIA VT trace. |
| OpenChrome 0.6.0 `configure.ac:168–171`, `src/via_i2c.c`, `src/via_vgahw.c`; xorg-server 1.7.7 `hw/xfree86/i2c/xf86i2c.c` | Restore the release's unconditional `X_NEED_I2CSTART` configuration define. The custom GPIO bus otherwise has no Start hook and is refused by the server. Keep all release pin/byte callbacks. Shared I7/I8 view checks reject transport faults, a 3D borrow and an absent default delay; byte callbacks returning TRUE after a failed pin read cannot establish success. | `openchrome_i2c_test.c`: actual SR26/SR31/custom SR2C/P4M800PRO SR2C functions, literal byte waveforms/ACK/NACK, bounded stretch with frozen clock, checked-fault refusal, missing delay, allocation cuts and generation cleanup. Existing shared DDC fixtures supply valid/malformed EDID and retry evidence. |

The source pins remain unchanged; `PATCHES.md` and `UPSTREAM.json` in both
imports record these paths. No public SDK/ABI record or hardware register
sequence is added. No source-only capability is promoted to runtime ownership.

I2C preserves the native server's owned EnterVT ordering: `server.c` calls
the driver's EnterVT while still AWAY and publishes ACTIVE afterwards.
The upstream encoder/panel callbacks must be able to transact during that
owned call. Generic I2C therefore refuses a 3D borrow and checked/held
faults; the checked pin provider retains lease authority. The register
fixture also exercises these owned AWAY transactions. This does not grant
an operational VIA owner or qualify its complete VT path.

Specific outstanding paths are not supplied by these changes:

- `unichrome/build.py` still has no `chrome_port_*` owner boundary and
  refuses admission; the canonical module continues to use the native owner.
- The DDX's `HAVE_DRI` VT path is separate from the already operational
  DRM master in `unichrome/via_drm/ddx.c`. Its DRI lock, `ctxOwner`
  invalidation, offscreen save/restore and EXA/DRM generation handoff still
  need one tested owner transaction. The new shared desired-mode path does
  not establish that transaction.
- The pinned DDX `via_display.c:3918–3932,4324–4338` has empty rotation
  shadow callbacks. The shared rotation service cannot make those allocate
  or program a scanout. A complete upstream implementation is still needed.
- The source-only native ShadowFB guard, missing early-chip mono cursor,
  XvMC frontend, actual H6 AGP marker destination qualification and
  quarantined-resource recovery remain open as recorded above.
- The existing native recovery entry requires a prior proven stop and
  activation; it is not the requested DDX/DRM GPU-hang recovery without a
  mode change. Linux's ring STOP/reset alone is not proof of such recovery.

`build/codex/chromeops-report.md` contains the numbered obligation audit,
exact host commands/results and lead reruns. This continuation does not
claim lane completion or hardware qualification.

## Operational Round 2: source qualification and checked native lifecycle

The Round 2 directive authorizes additional upstream pins for absent paths;
it does not authorize replacing an absent device implementation locally.
The [OpenChrome release index](https://xorg.freedesktop.org/releases/individual/driver/)
still lists 0.6.0 as its newest release. The upstream author's
[0.6.403 change announcement](https://mail-archive.com/openchrome-devel%40lists.freedesktop.org/msg03322.html)
records deletion of the empty CRTC shadow hooks in commit
`b2479a3833e87beb2c4bb6f98dbe09c3ddda2294`, rather than their implementation.
The original git history was inspected through the X11Libre mirror at exact
upstream revisions (the freedesktop raw endpoints were inaccessible):

| Candidate | Immutable revision / source | SHA-256 / qualification |
| --- | --- | --- |
| OpenChrome 0.6.403 | `9721ba4664902dc3a5f3cc0f142195dbab57b925`, `src/via_display.c` | `65950d9c5b420703af1e04bca9b4f31b7ef6cec3c2c42529034e4c705215b059`; no CRTC shadow allocation/create/destroy implementation or mono loader. |
| OpenChrome 0.2.906 | `bcc53ba404187b5a026af35a19e50b1faa60150b`, tag `release_0_2_906`, `src/via_cursor.c` | `dfe864722b20c8ec6a7c5b579204a3d633a0ff1f6d3617e694df53f3a369d214`; explicitly sets `hwcursor = FALSE` for CLE266/KM400 with a broken-mono comment. Not qualified as working mono support. |
| OpenChrome 0.2.904 | `57d0cb04a6042b4b1710fbb37fc22935ade2fa47`, tag `release_0_2_904`, `src/via_shadow.c` | `fce56decc5f9d718f8395c0951dd684d063712520dcb6e580f8ec776c4361fdd`; complete legacy software refresh/pointer paths, not a CRTC scanout BO implementation for 0.6.0. Not substituted for the missing hooks. |
| OpenChrome 0.2.903 | `5063876175292aa25b2fda2b38b494fe28a0ad32`, tag `release_0_2_903`, `src/via_cursor.c` | `4e6fa757745d4684037806a079814f023683d540ff2f953f0dd4f2ae02395508`; complete earlier 32-pixel mono path using registers 0x2d0–0x2e0, with image save/restore and panel-scaled position. Identified, not ported/qualified on the 0.6.0 record/lifecycle. |

These are research candidates, not new runtime imports. Their immutable file
URLs are recorded in `UPSTREAM.json`. Current upstream H6 still emits the
marker value as its destination; no corrected upstream marker implementation
was established. Linux 6.1.100 `via_dri1.c:3529` implements ring STOP followed
by `via_wait_idle`, not a complete hung-engine reset/display/client restore.
The [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and read-only Resource Kit `wrkc24_3.htm` / `wrkc26_5.htm` were rechecked.
Neither supplies these absent VIA device algorithms. No new source or
sequence is admitted on the strength of a candidate containing a function name.
The 0.2.903 cursor predates the broken ARGB-era mono path. Its corresponding
`via_driver.c` stores it after video save and restores it before video restore.
It requires a real BO-owned 4 KiB save extent, the old panel scale/resolution
metadata mapped to the 0.6.0 per-output records, checked I/O/allocation failure
retention, registration/lifetime and actual VT fixtures. Those adaptations
are still missing; finding this source does not establish hardware support.

The private `chrome_port.{c,h}` boundary registers the actual release VIA
DriverRec on the shared server, classifies BAR0 as framebuffer and BAR1/BLT
as registers, enables the qualified shared I2C/DDC paths and supplies the
BAR1 status wait. Every operation checks the captured display-lease generation;
a stale lease retains the instance. Release requires the existing owner's
`gpu_quiesce` proof and refuses private quarantine. Checked provider callbacks
must enforce that generation independently. The boundary creates no DRM master
and is still excluded from the canonical kernel recipe. Failed ScreenInit
abort/recovery, owner nomination and complete DRI1/XvMC binding remain open.

The pinned 0.6.0 ShadowFB path now uses the existing 1.7.7 packed Shadow/Damage
provider instead of its obsolete early guard. Allocate the same pitch/extent
as the front BO (including RGB888 padding), return failure on allocation or
registration refusal, and preserve the requested setting. Checked shadow
windows validate rows/offsets and expose only the remaining bank bytes. Paired
access checks refuse away/borrowed/quarantined ownership before CPU copies;
damage is retained after refusal. Keep shadow storage until the original VT
restore succeeds. This qualifies packed ShadowFB, not the absent CRTC rotation
scanout or shadow-resize transaction.

The complete original `VIAEnterVT_internal` body is compiled as a generated
core inside a scoped native ownership wrapper. The server calls EnterVT while
AWAY, so permit video/engine access only inside that actual owned callback,
and clear the scope on every return. Reject a 3D borrow and existing faults.
After every save/restore callback, stop on a checked fault; a failed LeaveVT
save must not clear `vtSema` or continue restoring other resources. No DRI
success is inferred from this UMS lifecycle evidence. Original IGA save/restore
register functions and whole shared mode/Shadow implementations stay upstream;
the changes are lifetime, bounds and failure propagation only.
An unsuccessful owned VT callback also latches private quarantine, surviving
transport-fault clearing. Screen, video, acceleration and resource retirement
all refuse it until a future owner recovery implementation supplies proof.

## Round 2 continuation: whole upstream mono cursor

The immutable OpenChrome `release_0_2_903` revision
[`5063876175292aa25b2fda2b38b494fe28a0ad32/src/via_cursor.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/5063876175292aa25b2fda2b38b494fe28a0ad32/src/via_cursor.c)
was retrieved through the GitHub connector (shell DNS and web raw endpoints
were unavailable). SHA-256 is
`4e6fa757745d4684037806a079814f023683d540ff2f953f0dd4f2ae02395508`.
Its complete mono registration, upload, colour, position, hide/show and
image store/restore functions are the source for CLE266/KM400. Keep pristine
bytes separately from the 0.6.0 archive and generate checked views. Namespace
the old exports, replace the old top-of-VRAM reservation with one 4 KiB BO,
and hold its saved image until a successful restore. Preserve all original
register offsets, values and ordering. The old panel scale metadata belongs
to the actual 0.6.0 flat-panel output, not the unrelated BIOS-info record;
adapt that record at the output callback boundary. Check allocations, mapped
extent, current ownership and I/O faults before proceeding. Failed save,
restore or upload retains the BO and latches the existing VT quarantine.

The same upstream revision's `via_driver.c` calls `ViaCursorStore` after
`viaSaveVideo` on LeaveVT and `ViaCursorRestore` before `viaRestoreVideo` on
EnterVT. Preserve that order in the complete 0.6.0 callbacks. Test real
registration, negative offsets, scaled positions, repeated generations,
allocation cuts, upload guard bytes, VT image/colour/mode restoration and
failed-save/restore retention. This does not qualify missing DRI/XvMC,
rotation scanout, H6 AGP destination or hang reset; those continue to block
kernel nomination.

H6 destination qualification now invokes the release's actual
`viaAccelMarkSync_H2/H6` functions at counters 0, 7, `0x7ffffffe` and
`0x7fffffff`, rather than having the fixture clock update markerBuf. The
literal header-1 register stream proves H2 emits `markerOffset >> 3` and
H6 emits `curMarker >> 3`; none of those counters names the disjoint BO at
`0x180000`. The pinned original H6 sequence therefore remains unqualified.
Only unsigned-shift UB is corrected in the compilation view; no local
destination correction or actual AGP execution/IRQ proof is claimed.

Additional immutable upstream sources were retrieved through the connector:

| Source / revision | SHA-256 | Finding |
| --- | --- | --- |
| [0.6.403 `via_exa_h6.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/9721ba4664902dc3a5f3cc0f142195dbab57b925/src/via_exa_h6.c) | `ff7e12cbef43af9d6becbd6eb26b6ee4ef5fc5d58c85755244928bef8dcd203b` | Still programs the counter as DSTBASE. No corrected upstream implementation in this candidate. |
| [0.6.403 `via_ums.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/9721ba4664902dc3a5f3cc0f142195dbab57b925/src/via_ums.c) | `c29c23917d4b4062dc716c32e9870fc66c6b9a2b5e4c4b0afa239d0aff2f6f07` | `viaInitialize2DEngine` zeros engine registers and initializes transport/VQ during initialization; no complete hang/DMA/client/display recovery transaction. |
| [0.2.904 `via_shadow.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/57d0cb04a6042b4b1710fbb37fc22935ade2fa47/src/via_shadow.c) | `fce56decc5f9d718f8395c0951dd684d063712520dcb6e580f8ec776c4361fdd` | Complete legacy software refresh/pointer path; the 24-bpp rotating implementation is disabled by upstream. This does not fill the 0.6.0 CRTC BO/scanout callbacks. |

The 0.6.403 `via_display.c` candidate already pinned above has no shadow
callbacks after their deletion. Linux v6.1.100 `via_cmdbuf_reset` still only
emits STOP and waits idle. These findings do not establish that no possible
upstream implementation exists; they identify exactly which checked candidates
cannot supply the required paths. No reset algorithm is inferred from a
function name. The read-only Resource Kit sections cited above were rechecked;
they do not provide VIA device recovery. Native DRI1 remains blocked at
`xddx/dri.c:DRIScreenInit` and `xddx/xvmc.c:xf86XvMCScreenInit`, which refuse
because no screen/client resource provider is installed. Actual HAVE_DRI
EnterVT/LeaveVT/CloseScreen must be tested with a real provider and the existing
master, never by replacing those refusals with successful fixture callbacks.

Host evidence for this continuation: the OpenChrome suite passes all 16
tests; its final source/target/BO subset passes after the last changes.
The actual mono fixtures also cover invalid mapped extent, a duplicate
retained snapshot and invalid active-panel height before register traffic.
The unified target audit finds no unapproved undefined/duplicate symbols
or FPU/SIMD instructions, and the isolated port links with five existing
ports. Native VIA DRM/Mesa/WGL and shared xddx regression pass. The report
records exact sequential commands, sandbox LSan/H1 exclusions, the unchanged
parallel SiS presenter failure and the outstanding owner/DRI/rotation/H6/
recovery obligations. The canonical OpenChrome admission guard stays false.

## Round 2 continuation: destination correction and owner lifecycle

The implementer's continuation explicitly requests correction of the reproduced
H6 destination defect. In the complete generated 0.6.0 H6 function, change
only DSTBASE_M1's operand to `markerOffset >> 3`. This supersedes the earlier
keep-unchanged note for that operand; admission stays refused. The pinned H2 marker uses
the sync BO offset and H6 Copy uses the same eight-byte address encoding.
The marker counter remains the fixed pattern colour. Both pristine files
and their release hashes remain intact. This is a local defect correction
authorized by that request, not a purported upstream fix. Upstream
[`4e4592d992a38778855f11e0f5f75f8211920873/src/via_exa_h6.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/4e4592d992a38778855f11e0f5f75f8211920873/src/via_exa_h6.c)
was checked through the GitHub connector and still contains the bad operand.
The actual emitted stream now executes a modeled one-pixel marker write,
with independent literal register offsets and guarded storage across counter
wrap. No register-model clock writes the BO. DRM ring/IRQ evidence remains
a separate requirement.

The [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
was checked online; the retained 1.7.7 code controls exact call signatures.
Owner admission still needs failed ScreenInit rollback and repeated complete
generations, the actual HAVE_DRI SAREA/lock/ring/offscreen/XvMC transaction,
upstream rotation scanout and full recovery. Their absence cannot be hidden
by nominating this source-only boundary or setting a ledger tier to complete.

The checked current H6 file above has SHA-256
`b501a1b5b6da57e7065f392acabcfc52f3fc26ceefddaa56f89146be8db8f151`
(raw bytes retrieved with the connector's base64 encoding). It is a research
candidate, not a runtime import. The local operand correction is explicit
in the exact-match generator and PATCHES record.

Complete UMS generation evidence exposed three server dependencies that the
earlier isolated fixtures did not exercise together:

| Source | Complete path / platform adaptation | Evidence |
| --- | --- | --- |
| Pinned 1.7.7 `xf86Crtc.c:1382–1752`, `xf86Modes.c:338–450,531–537,601–678`, `parser/Monitor.c:858–870` | Whole output probe, default timing/range policy, sorting, preferred modes, Flags/Size/Clocks/ReducedBlanking validators and configuration-mode construction. Import the whole pristine parser file (SHA-256 `ba4e8a6643fe053d028d557f7dc4194857dfe040d5a039e62038febc7ef2b203`); generate its whole lookup definition. Shared native name comparison, callback/fault/range guards and allocation-failure reporting are the only adaptations. OpenChrome opts in; other qualified ports retain their policy. | Non-DDC analog defaults, filtering, preferred-mode deduplication, reprobe/disconnect, transport faults and all default-mode allocation cuts; actual VIA PreInit now completes with no EDID slave. |
| Shared framebuffer/EXA services | Validate the actual retained framebuffer mapping before a root pixmap exists. The linear manager checks the bound framebuffer BAR and exact byte extent; EXA checks its actual memoryBase. Keep the existing validated legacy slot supported too. Neither a register window, unrelated BAR, short extent nor ambiguous mapping proves BO backing. | Negative/positive multiple-aperture EXA/linear fixtures; full VIA BO manager/EXA initialization. |
| Pinned 1.7.7 `xf86Cursors.c:xf86_cursors_init` | Registration precedes EnterVT in the release. Separate shared cursor-record validation from the vtSema requirement for hardware dispatch. No cursor register sequence changes. | Full VIA ScreenInit registers the real ARGB cursor; away-VT cursor dispatch remains refused by existing fixtures. |

The 0.6.0 generated VT body records completion of **all** original firmware
save callbacks before mode programming. A native failed-start adapter requires
the existing owner's stop proof, uses that snapshot flag rather than an early
vtSema assignment, and invokes the complete original VIACloseScreen body.
Before fbScreenInit there is no lower screen to close; after it, the actual
chained callback runs. Checked fault/private quarantine still prevents abort
or resource release. No callback fabricates successful DRM/DRI recovery.

`openchrome_port_test.c` now runs actual Probe/PreInit/ScreenInit on the K8M800
1106:3108 model, active IGA mode/VT callbacks, EXA Copy/Sync, ARGB registration, LeaveVT/EnterVT and
CloseScreen for three complete generations. Twelve early ScreenInit
allocation cuts test stop-refusal retention, proven-stop abort and a new
successful generation on the same boundary. Mapping and arena allocations
balance. This is UMS register-model evidence, not kernel nomination, DRI1,
hardware DMA or physical-board evidence.

Additional upstream history was checked through the connector:
[`01206115e5689395a8f07cfc92b4c965594776e2`](https://github.com/X11Libre/xf86-video-openchrome/commit/01206115e5689395a8f07cfc92b4c965594776e2)
removes the legacy rotating ShadowFB module in favour of Shadow/RandR, while
[`750496298599ea4156e5c64520f35f69244ac260`](https://github.com/X11Libre/xf86-video-openchrome/commit/750496298599ea4156e5c64520f35f69244ac260)
explicitly calls hardware RandR rotation unimplemented. Neither implements
the later VIA CRTC BO/scanout hooks. The checked
[`b46ecae0f365716ad98618effad793b2802d49f1`](https://github.com/X11Libre/xf86-video-openchrome/commit/b46ecae0f365716ad98618effad793b2802d49f1)
reinitializes 3D after a mode switch, with an explicit idle/lock FIXME;
it is not complete no-mode-change hung-engine recovery. The retained Linux
6.1.100 STOP/idle path and the Resource Kit sections cited above supply no
missing device algorithm. These checked candidates cannot close the open
rotation/recovery obligations; absence from them is not a claim about all
possible upstream sources.

## Kernel nomination continuation

The continuation directive requires kernel nomination first. Follow the
existing Rage128 `driver.c:setup` / `r128_ddx_start`, MGA
`driver.c:activate` / `matrox_ddx_start` and Savage
`savage_engine_ddx_start` path: the bound display driver retains presenter,
resource and generation authority; its accel_ops dispatch the actual DDX.
Link the port into UNICHROM.CKM using the ordinary native-server recipe.
This changes operational 2D ownership, not the qualification of the separate
DRI1/XvMC, rotation or hang-recovery obligations.

Research: the [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [Linux 6.1 aperture ownership](https://docs.kernel.org/6.1/gpu/drm-internals.html#managing-ownership-of-the-framebuffer-aperture)
require serialized hardware access and restoration before resources retire.
Compare the retained OpenChrome 0.6.0 `via_memmgr.c`, `via_ums.c`,
`via_driver.c` and 1.7.7 server lifecycle against those references. The
read-only Resource Kit Display Driver Overview and graphics compatibility
options support software drawing after a contained refusal.

Provide checked kernel maps for MMIO, BLT, VRAM and VGA, actual read-only
PCI enumeration, VGA port leases, NORMAL-page allocation and bounded delay.
Every BO allocation must obtain its exact VRAM lease before publication;
the front BO borrows the active framebuffer lease. The existing 3D planner
already excludes registry reservations, so EXA/VQ/cursor/video storage and
the 3D heap remain disjoint, including later video allocations. Failed
acquisition unwinds unpublished records. Failed stop/restore retains maps,
BOs and the boundary. Never authorize retirement from a void callback alone.
Validate the actual front offset, pitch and dimensions before publishing
acceleration, and exercise the real kernel nomination adapter with the real
DDX in a host register model. No local device algorithm is introduced.

The actual kernel adapter fixture executes H2 Copy commands into guarded
framebuffer storage, including the saved-pixel activation probe. It exercises
three complete kernel/DDX generations, VGA and BO claims, a conflicting live
3D heap, allocation cuts, stale generation and a busy stop retaining every
alias/claim. The canonical module importer compiles this port separately
from the one server and links it with the existing whole VIA DRM/master;
its pre-collection nm audit checks all external definitions. The host model
uses K8M800 1106:3108; no board qualification follows from it. The hardware
ledger retains `partial` tiers for the family's full obligations.
The final mapping fixture also exposed repeated vgaHW font-window requests.
The kernel retains that alias until stop, so repeated requests now borrow
the same exact live VGA lease instead of trying to claim it again. Required
BLT/VRAM mapping failures unwind; the original optional VGA-save fallback
and explicit font-window capability are tested separately.

The remaining paths were examined next, in the directive's order:

1. DRI1/XvMC: pinned 1.7.7 `dri.c:314–639,2192–2245` needs the actual
   primary file/SAREA/context/lock and screen-wrapper transaction.
   `xf86xvmc.c:158–218` needs the Xv screen private and extension resource
   provider before calling the DDX's context/surface/subpicture callbacks.
   The native `dri.c` and `xvmc.c` still refuse these missing providers.
   The historical DRI backend binds a different server/device contract;
   it is not the VIA 6.1 module's actual master file. No successful callback
   or second master is substituted. Complete HAVE_DRI compilation and VT,
   offscreen, ctxOwner and client-resource lifecycle remain unimplemented.
2. Rotation: 0.6.0 `via_display.c:3918–3932,4324–4338` still has empty
   shadow hooks. The already recorded 0.6.403 deletion and 0.2.904 software
   refresh candidates do not provide the required later CRTC BO/scanout
   implementation. The shared `xf86Rotate` service requires those hooks
   and a Render-enabled screen. No unsupported rotate is reported working.
3. Hang recovery: retained Linux 6.1.100 `via_dri1.c:3334–3346,3529–3533`
   performs bounded queue/engine idle polling and STOP followed by idle.
   It does not reset a stuck device, restore retained clients/display/BOs
   or prove safe reuse. The kernel fixture qualifies busy-stop retention,
   not recovery; successful later stop does not re-admit a quarantined owner.
4. Same-owner WGL/DOS: native-owner WGL, full/window presentation and
   DRM/Mesa replay regressions are separate from a complete replacement-DDX
   DRI/DOS transaction. Kernel 2D start/stop now reaches the original
   firmware restore through real DDX CloseScreen, but full WGL and the DOS
   broker still lack a combined fixture with this replacement owner.

Online research rechecked the X.Org lifecycle, OpenChrome/server release
indexes, Mesa 7.11.2 archive index and Linux 6.1 DRM ownership documentation.
Individual source/archive/history endpoints failed to open; exact functions
above were checked in authenticated retained sources. No new upstream source
version is claimed or invented. The report retains the numbered obligation
audit, current statuses, exact tests and default-setting lead reruns.

## Round 2 continuation: checked DRI offscreen transfers

Research compares the retained OpenChrome 0.6.0 `via_dri.c:866–962` with
the complete Linux 6.1.100 VIA DMA-blit module and the
[DRM ownership rules](https://docs.kernel.org/6.1/gpu/drm-internals.html#managing-ownership-of-the-framebuffer-aperture).
The [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
requires saving/restoring driver state across VT transitions. The release
saves to `ALIGN_TO(driOffScreenSave, 16)` but restores from the unaligned
allocation base; its DMA retry loops are unbounded, and a failed asynchronous
transfer can still own the memory used by its CPU fallback. Neither the
read-only Resource Kit Display Driver Overview nor its graphics compatibility
options supplies a device stop proof.

Keep the complete upstream transfer/save/restore functions as generated
views. Correct only the restore address, record the saved BO/extent, validate
maps and allocation arithmetic, and bound retry transactions by both elapsed
time and an independent iteration count. A submitted DMA transfer must finish
before CPU copying or freeing its backing. An uncertain transfer retains its
snapshot/BO and latches the existing VT quarantine; clearing a transport
fault does not authorize reuse. A failed allocation/map must stop the actual
VT callback before firmware restoration or ring restart. These are lifetime
and failure-propagation adaptations, not a local replacement for DRI1 screen
registration, rotation or device recovery. The report distinguishes this
path's evidence from complete HAVE_DRI VT admission.

Check the deadline before and after each DMA command, including a successful
answer. The fixture injects a late successful submission as well as EAGAIN;
neither may turn an expired transaction into a completed VT save.

The source search also examined OpenChrome 0.3.3, immutable upstream revision
[`0c17f81ad43d42958ab3871c9b5c5e9cea402256/src/via_display.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/0c17f81ad43d42958ab3871c9b5c5e9cea402256/src/via_display.c).
SHA-256: `a2b085f74e98ff8cf786d1aaa659ec4395b58f87301be26c151869110a5915fc`.
Both IGA shadow allocation/create functions return NULL and both destroy
functions are empty. This additional retained research pin is not a runtime
import and cannot supply the required CRTC BO/scanout rotation. It joins the
earlier checked 0.6.0/0.6.403 and legacy software-refresh candidates; it does
not establish absence from every possible upstream source.

## Round 2 continuation: DMA snapshot backing and close ordering

The retained 0.6.0 `via_dri.c:905–962` allocates the offscreen snapshot
with malloc, then passes its aligned interior to the whole Linux VIA DMA
blit path. The kernel's DDX allocator uses kpages; the VIA platform's
`virt_to_bus`/pin resolver recognizes only its own pinned runs. Connect
these services explicitly rather than interpreting arbitrary kernel RAM as
DMA backing. DMA snapshots require paired platform allocation/release
callbacks; older CPU-copy snapshots keep their original allocator. Record
the allocation kind and exact extent, retain it on refused release, and
never silently change a requested DMA transfer into an ordinary-heap copy.
The existing VIA platform owns these runs under its captured display
generation. Outstanding pins, lost hardware, stale ownership and a refused
unpin prevent release and master retirement.

Research: [OpenChrome 0.6.0](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2),
the retained Linux v6.1.100 VIA module, and the
[DRM aperture ownership contract](https://docs.kernel.org/6.1/gpu/drm-internals.html#managing-ownership-of-the-framebuffer-aperture)
were compared before this change. The [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
requires VT restoration before screen resources retire. The release's
CloseScreen frees acceleration before its DRI LeaveVT uses the engine,
and the generated HAVE_DRI close currently omits the native fault guards.
Keep the whole original callbacks and their register sequences, but run
the DRI VT stop/save before acceleration retirement and check every fallible
teardown stage. A failed stage retains all subsequent storage. These are
platform lifetime adaptations, not DRI screen-provider or hang-reset
implementations. Neither the Resource Kit display overview nor its graphics
compatibility options supplies those missing device algorithms.

The single shared libdrm core also needs its retained 2.4.110 legacy map,
AGP, IRQ and context ioctl wrappers before a HAVE_DRI DDX lifecycle can
link. Generate complete upstream functions from the already pinned
`xf86drm.c` (SHA-256
`8d670706f4387b54604e6dc9902f5320b1c7ed563b6f013a071f63a90be48bd4`).
Bind mmap/munmap and errno to the existing native core. Validate arguments,
bound its otherwise infinite hardware-lock retry using the core's bounded
ioctl operation, and retain refused mappings. These wrappers do not provide
a successful missing kernel ioctl or DRI screen registration. The upstream
[libdrm release](https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz)
and source-browser endpoints were attempted online; authenticated retained
release bytes control the exact functions.

Conditional-source checks also compile the complete 0.6.0 `via_xvmc.c` and
`via_kms.c` with the kernel flags. The latter's strdup binds to the same
native server-owned string allocator. The former needs the complete pinned
1.7.7 `xf86xvpriv.h`; its unused dristruct.h include is omitted from the
generated view. The two missing protocol flags use
[videoproto 2.3.2 XvMC.h](https://github.com/freedesktop-unofficial-mirror/xorg__proto__videoproto/blob/videoproto-2.3.2/XvMC.h),
SHA-256 `aa0c708ce394aedb18f72f6382ff7bd08734e25eace1a52f778cec5cf6aa5420`.
No decoder/client resource provider is installed by these declarations.

The upstream frontend `src/xvmc/viaXvMC.c:457–487` maps the full register
and framebuffer apertures as well as SAREA. CiukiOS's authenticated client
mapper intentionally exposes only its own SAREA allocation. A complete
frontend port therefore still needs the actual native resource/context and
copied-command boundary; handing clients the raw MMIO map would violate the
existing owner/security contract. This is a remaining implementation item,
not an authorization question and not a working XvMC path.

The unified-server symbol audit found that ATI's KMS composition still
compiled its old legacy libdrm view. Move that whole remaining wrapper set
into the shared core too (30 functions in the union), preserving its
already-qualified DMA-buffer allocation/rollback and scatter/gather
adaptations. Remove the ATI compiled/generated duplicate and make its
existing legacy fixture call the shared functions. The actual Radeon
transport, device logic and library versions do not change; the original
collision audit remains mandatory before collection.

## Round 2 continuation: upstream XvMC server resources

Research checked the pinned [1.7.7 XvMC server](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/Xext/xvmc.c)
and [DDX bridge](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/common/xf86xvmc.c)
online against the authenticated retained server archive. Port complete
functions through the shared generator; keep context/child reference counts,
adaptor matching and callback order upstream. The existing native DIX
resource database and copied extension dispatcher supply client identity,
resource ownership and bounded replies. Reserve resource storage before
calling a DDX allocation, publish replies only after registration, and
retain screen/port backing while children remain. Reject absent callbacks,
invalid IDs and stale/foreign owners before GPU work. A refused screen
initialization must restore its private and CloseScreen chain completely.

Protocol records come from complete, unmodified videoproto 2.3.2 headers;
the new import records their URL and hashes. Native XVideo adaptor/port
records borrow the existing registered DDX adaptor data; they grant no
hardware lease. XvMC native dispatch requires an explicit owner authorization
callback, checked for every request and resource retirement. The complete
VIA DRI and secure decoder frontend remain independent requirements: a
working common resource service does not authorize raw client MMIO maps.

The full kmod matrix also compiles strict legacy port compositions. Preserve
the pinned videoproto input/output mask definitions by replacing the earlier
native aliases inside a guarded wrapper; do not suppress macro warnings or
change their bit values. The pinned 1.7.7
[`xf86Crtc.c`](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/modes/xf86Crtc.c)
detailed-monitor loop starts at zero and iterates a fixed array extent.
Generated C12 compares that index as unsigned, preserving its bound/body
while satisfying strict sign-compare checking. Pristine sources stay intact.

## Round 2 continuation: existing-master libdrm boundary

The actual shared libdrm core can now borrow the existing VIA module/master
through `uc_via_master_drm_ops`. Its generation-authorized binding pins the
master before a descriptor is opened; each SAREA view pins its descriptor.
Closing/unbinding while views/files remain or after generation loss retains
all backing. Multiple server descriptors share the same actual module file,
SAREA, ring and IRQ service; no second master or device is created. Only the
existing exact SAREA may be mapped. Hardware/framebuffer/AGP tokens and
unimplemented context/core requests return errors. The transport does not
install a DRI1 screen or enable the client decoder/frontend.

Native driver ioctls are validated against the compiled Linux v6.1.100
`via_ioctls[]` table, including their native record size and required input
direction. Preserve OpenChrome's original CommandWrite on IOWR setup and
WriteRead on IOW DMA_BLIT: the in-kernel caller needs the actual asynchronous
sync handle, while the copied client ABI keeps Linux IOC_OUT semantics.
Metadata comes from the actual upstream drm_driver; the native VERSION and
GET_UNIQUE copies follow the already pinned 6.1.100 `drm_ioctl.c` contracts.
This is the kernel/libdrm platform boundary, with no new register sequence.

Primary sources were checked online through the GitHub connector, against
the retained sources:

| Source / immutable pin | SHA-256 / finding |
| --- | --- |
| [X.Org 1.7.7 DRI screen](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c) | `056cd4b3afa28638c7887588f58476ec1630b4d567c6559ffab7da514e3b66c7`; DRIScreenInit needs a real entity/SAREA/context/lock and DRIFinishScreenInit wraps the screen. The native server still refuses this missing transaction. |
| [Linux v6.1.100 DRM core ioctl](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_ioctl.c) | `c3a364783bb600fd3a5da71bf1f303ebd38be072cffd8876ecf7b653c0a61038`; native metadata lengths/copies and ioctl dispatch compared with the shared libdrm boundary. |
| [Linux v6.1.100 VIA module](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c) | `a771a2993492494c09bf611a286711efd4df5111d9b1d1096202f4f7f78271c1` for the upstream original; via_wait_idle and via_cmdbuf_reset poll/STOP/idle, with no full hung-device/display/client restore. |
| [OpenChrome git e3b0eb8c41e6aefd7cde2d9fa726e2ead433a2fc via_display.c](https://github.com/X11Libre/xf86-video-openchrome/blob/e3b0eb8c41e6aefd7cde2d9fa726e2ead433a2fc/src/via_display.c) | `6337c68b8b835bfb95702f7cd440d869347cd86d956d6721e43167a79b820c44`; no CRTC shadow allocation/create/destroy or rotation scanout implementation. Research only. |
| [OpenChrome release_0_2_903 via_shadow.c](https://github.com/X11Libre/xf86-video-openchrome/blob/5063876175292aa25b2fda2b38b494fe28a0ad32/src/via_shadow.c) | `55b221103fb90c5da1c4506e33c68f9481ecc8fc3e03e115dcc175dcf760ccee`; legacy software refresh, 24-bpp rotating implementation under `#if 0`, no later CRTC BO/scanout hooks. Research only. |

The [DRM primary-file contract](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
and [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
were also checked online. The read-only Resource Kit display overview and
graphics compatibility sections provide no missing VIA device algorithm.
These additional candidates do not qualify rotation or full hang recovery;
no local replacement is substituted for them.

`openchrome_master_transport_test.c` uses actual shared libdrm wrappers,
the actual existing master and complete module, and the independent
regulator/IRQ/DMA model. It exercises three generations, native ring
query/STOP/restart, IRQ uninstall/install, vblank, guarded DMA readback,
metadata truncation, malformed ioctl refusal, SAREA-only views, descriptor
and binding retention after generation loss, and allocation cuts. This
qualifies ordinary ring stop/restart, not recovery of a hung GPU. Complete
positive DRI1 VT/screen registration, VIA XvMC callbacks/secure frontend and
the combined replacement-DDX WGL/DOS fixture remain unimplemented.

## Round 2 continuation: positive DRI1 screen and VT callbacks

The shared server now executes the complete pinned X.Org 1.7.7 `dri.c`
screen/entity/context/wrapper functions, using pristine `dristruct.h` from
the same retained archive (SHA-256
`62d5a452c8a74a88e2f3ea3b52e6bd92f965576f0624b47b0ba69b18c1ca9440`).
See [the upstream DRI source](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c)
and the shared import's DRI-N1 record. Explicit native authority lends the
existing module context and SAREA; failed locks/retirement retain backing.

The complete 0.6.0 `via_dri.c` screen/finish functions and actual generated
`VIAEnterVT_internal`, `VIALeaveVT` and `VIACloseScreen` run against the
original master in the host model. Its checked attachment borrows actual
AGP/map/ring/IRQ results. Original IGA2 saves and real module DMA restore the
offscreen image. Three generations close cleanly; a refused IRQ uninstall
retains info/file/SAREA and cannot be bypassed by clearing the generic fault.
The borrowed IRQ is preserved at finish and released before closing its fd.

This supersedes the missing-screen-only callback evidence above, within the
fixture's scope. The model disables IGA2 for mode selection and allocates its
front from the master's modeled heap. It does not prove canonical visible
scanout ownership. The canonical `uc_ddx_start`/UMS recipe, complete secure
Mesa/XvMC client composition, upstream rotation, whole hung-device recovery
and combined replacement-DDX WGL/DOS validation remain incomplete.

## Round 2 continuation: canonical DRI binding contract

The canonical adapter must lend the same VIA master to the complete DDX
before PreInit. Its framebuffer BO borrows the exact active fbdev extent;
the DRM offscreen allocator starts after that extent. Every other DDX VRAM
BO obtains its own registry claim before publication, so the existing Mesa
heap planner excludes it. The complete upstream DRI screen and VT callbacks
then use the existing SAREA, IRQ and command ring. A DDX attachment keeps the
master alive after the last Mesa client closes. Closing the display first
closes the DDX, returns its borrowed descriptors, and only then stops the
master and releases the platform mappings. Live client files must refuse
DDX retirement before any video/VT/resource teardown, without poisoning an
otherwise usable screen. Stale generations and uncertain hardware retain
all backing.

Sources: [OpenChrome 0.6.0 release](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2)
`via_driver.c`, `via_memmgr.c`, `via_dri.c`; the retained Linux v6.1.100 VIA
module; [DRM primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication);
and the [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The latter two were checked online; individual source endpoints failed and
the retained authenticated sources determine the actual sequences. Read-only
Resource Kit `wrkc24_3.htm:202–212` and `wrkc26_5.htm:12–27` were rechecked.
They supply no VIA rotation or hung-device recovery algorithm. The native
adaptations are ownership, allocation and failure boundaries, not new device
register programming. Complete secure XvMC client binding remains a separate
requirement; raw client MMIO/whole-framebuffer maps stay unauthorized.


The combined fixture uses the canonical kernel adapter and complete DDX
with the actual module/master and a separately bound complete Mesa library.
It models a 640x480x32 display with 8 MiB VRAM and a 64x64 Mesa client;
full-size WGL client layouts still need the combined owner fixture.
The platform models backing, physical transport and leases. It runs three
generations with offset-zero visible scanout, disjoint Mesa command extents,
busy-close retention, live-client VT/ring/SAREA preservation and reverse
teardown. Initial request return and later operations use the complete
upstream DRI block/wakeup functions through shared native helpers. This
keeps the server lock reference count consistent with the lock word while
the client renders; it does not steal a lock or replace context-swap logic.
BO free injects both allocator and registry-release refusal: retain both
leases/storage on the former, and remember completed allocator release on
the latter so a retry never frees the handle twice. A retained freed record
cannot be mapped. Forced fixture disposal is explicitly separate from a
production recovery path.

The kernel/server and userspace Mesa libdrm personalities remain separate
images in production. The combined host fixture localizes the complete Mesa
library behind its client boundary and checks strong external symbols with
nm before collection; ASan's common ELF registration guard stays common.
The regulator model executes the actual H2 marker packets into their
encoded destination rather than changing the sync BO from a clock callback.
This is H2 register-model evidence; H6 AGP/IRQ execution remains separate.

Online research also retrieved the actual
[X.Org 1.7.7 DRI source](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c)
and [Linux v6.1.100 VIA module](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c)
through the GitHub connector, superseding the failed web fetch for those
files. The current immutable upstream
[XvMC client](https://github.com/X11Libre/xf86-video-openchrome/blob/4e4592d992a38778855f11e0f5f75f8211920873/src/xvmc/viaXvMC.c)
still maps MMIO, the complete framebuffer and SAREA at lines 457/470/482,
matching the retained 0.6.0 client contract. That source does not supply a
secure native decoder request transport. The canonical host fixture records
the real XvMC registration refusal and does not advertise a decoder client.

## Continuation: actual XvMC resource callback audit

Research rechecked the complete pinned 0.6.0 `via_xvmc.c` against
[the current upstream server callbacks](https://github.com/X11Libre/xf86-video-openchrome/blob/4e4592d992a38778855f11e0f5f75f8211920873/src/via_xvmc.c)
and the complete [X.Org 1.7.7 extension](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/Xext/xvmc.c).
The upstream client still needs direct MMIO/whole-framebuffer mappings;
its secure native decoder transport remains required. A resource-only host
binding may exercise the actual DDX context/surface/subpicture callbacks,
but cannot establish a working decoder client or enable canonical XvMC.

The actual callbacks need fallible initialization/map rollback, atomic
per-adaptor wrapper installation, checked MPEG MMIO and bounded original
compose waits. Preserve the complete functions, register predicates and
SAREA layout. Port-number assignment must commit with a successful context,
and closing the screen must return the shared resource binding before its
arena can retire. Failure after GPU publication still needs retained
resource/client recovery; no successful destructor or raw hardware map may
stand in for that missing implementation. The Resource Kit display overview
and graphics compatibility sections were rechecked at the supplied read-only
path and supply no VIA decoder, rotation or hang-recovery algorithm.

The resource fixture now calls the whole VIA callbacks through the actual
copied XvMC protocol and shared X.Org resource service, on the canonical
DDX/master binding. It tests context/surface/subpicture creation, YUV black
fill, multi-port interceptor initialization and both allocation cuts, absent
surface backing, allocator refusal, foreign clients and child-resource close
retention. Raw client MMIO and framebuffer maps still fail. Three generations
return their bindings and allocations. A compose timeout retains the actual
BO/private record and latches native VT quarantine across generic fault clear;
fixture disposal explicitly follows an independent module quiesce. This is
not a production recovery path. The original void destructor can retire the
DIX child while its failed device allocation remains quarantined: a complete
secure frontend still needs a transactional retained-resource/client cleanup
boundary as well as decoder submission/readback and client memory views.

The current immutable upstream
[`4e4592d992a38778855f11e0f5f75f8211920873/src/via_display.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/4e4592d992a38778855f11e0f5f75f8211920873/src/via_display.c)
and [`via_ums.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/4e4592d992a38778855f11e0f5f75f8211920873/src/via_ums.c)
were also rechecked online. The former contains no rotation shadow hooks;
the latter initializes engine registers and VQ during initialization.
The original [Linux v6.1.100 VIA module](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c)
`via_cmdbuf_reset:3464–3468` performs STOP followed by idle polling.
None of these checked paths supplies complete no-mode-change hung-device,
client and display restoration. They are research evidence, not new runtime
pins, a reset implementation or a statement about every possible source.
Rotation, complete secure XvMC and combined replacement-DDX WGL/DOS remain
unimplemented; standalone WGL/native-owner tests do not close those items.

The full shared-server composition audit also found ATI's generated libdrm
mode library still defining `drmModeRmFB` after the canonical HAVE_DRI
composition moved that complete 2.4.110 wrapper to xddx. Omit only the duplicate
whole definition through ATI's generator, as its mode-support/event wrappers
already do; its original callers use the shared original wrapper. Nouveau's
included mode library keeps its unused copy private. The unchanged collision
oracle remains authoritative; no duplicate is hidden by the final linker.

## Continuation: transactional XvMC retirement

The pinned [X.Org 1.7.7 extension](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/Xext/xvmc.c)
destroys driver backing through void callbacks, then drops the child and
context references. The native VIA callbacks can refuse a compose wait or
BO release. Preserve the whole upstream bridge and extension functions,
but execute their original device destructors inside the existing native
resource guard, before DIX unlinks anything. Reserve per-resource retirement
bookkeeping before GPU allocation. Failed destruction retains the DIX ID,
client identity, context reference, screen and driver backing. Remember a
completed child destructor if the final context destructor subsequently
fails; retry only unfinished stages. Do not retry a completed destructor or
interpret clearing a transport fault as owner recovery. Original reference
decrements and record frees run only after this checked transaction succeeds.

The shared guard cannot mutate/reenter the resource database. Driver teardown
may release its own allocations under the captured owner. The resource-client
drain keeps its existing closing identity until all guarded resources retire.
Tests must cover explicit destroy, client disconnect, a deleted context name
with a final child, allocation failure before publication, and actual VIA
compose/BO-release refusal. This is native lifetime glue, not a decoder,
rotation or hung-device recovery implementation. The read-only Resource Kit
display overview and graphics compatibility sections supply no such device
algorithm.

Full-size evidence in this continuation uses the canonical K8M800 adapter,
the actual borrowed master/module and complete Mesa 7.11.2 at 640x480 in
RGB565/Z16 and XRGB8888/Z24. It calls actual drawing and swap, retains a
live client across upstream VT callbacks and runs three complete generations
at each depth. The texture extent is the production remaining-heap plan
after DDX leases, including its final guard page. It supersedes the earlier
64x64-only evidence limit, while combined WGL/DOS remains untested here.

For combined WGL evidence, keep the production frontend/Mesa library in its
separate client namespace and route its copied requests through the actual
kernel DRM dispatcher, unichrome_mesa_drm_driver and native presenter on the
canonical DDX/master. The host supplies only display authority, memory and
register transport. Check fullscreen and clipped window presentation, native
2D coexistence, live-client VT and busy-close retention. Client-produced
commands must reach the actual module. Model presentation pixels from known
private-plane backing; do not infer 3D rasterization from stream acceptance.
Preserve symbol-collision checking before combining/localizing either image.
DOS broker integration and device-hang recovery remain separate evidence.

`openchrome_wgl_kernel_test.c` now composes that entire path at 640x480 in
16/32 bpp, over three DDX generations. It executes the production native HC
baseline encoder/restoration and checked one-pixel restoration probe, WGL
commands through the actual module, fullscreen and two-box window presents,
pixel-checked native DDX Copy, live-client VT and busy-close retention.
The host provides prequalified-device state and physical/lease services;
this does not run or replace hardware bring-up or qualify triangle pixels.
The presentation oracle seeds a known pattern in the requested private
plane, then checks every visible/clipped screen pixel after the real kernel
presenter. Client and kernel images remain separate namespaces, audited
with nm before collection; TinyGL already owns renderer.c, so the client
recipe must not compile a duplicate copy. The fixture explicitly restores
assertions after TinyGL's NDEBUG header so setup/verification calls execute.
The same-owner WGL portion is host-tested; the actual DOS display/BIOS broker
transaction is still missing from this composition.

## Continuation: DOS broker composition and H6 source boundary

Research rechecks the [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [DRM primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
against the actual `display.c`, `fbdev.c`, `biosvm.c` and OpenChrome stop
transaction. The DOS broker must run only after the actual DDX returns its
VGA leases; an ordinary LeaveVT is not that proof. Compose the production
broker/VESA callbacks with the canonical WGL/DDX fixture using one real
resource registry. Test live-owner refusal before firmware, reverse teardown,
exclusive firmware VGA ownership, mode readback and subsequent DDX/WGL use.
The host still supplies physical BIOS execution and scheduler services.
This must not be reported as execution of a physical option ROM or as the
complete display-service admission transaction unless that service is linked.

The composed fixture now links that actual `display.c` / `fbdev.c`
transaction as well as `biosvm.c` and the existing VESA DDX. Only the reused
display harness's BIOS and registry fakes are redirected to the actual
broker and registry. OpenChrome's original accel_ops stop is called by
fbdev, not by an alternate test handback state machine. Live WGL clients
refuse DOS entry before any firmware call or new VGA claim. After clients
close, DOS mode 13h uses the broker's real screen/VT callbacks and exclusive
VGA claims. Native restart while those claims are live is refused. Return
checks the actual firmware tuple, commits a fresh framebuffer generation,
and the next iteration starts the DDX and actual WGL anew. Three cycles at
16/32 bpp preserve all pre-existing system resource reservations.

This is the closed-client DOS path. Retaining a live WGL context through
DOS entry is still refused, and physical BIOS execution/triangle raster,
full chipset coverage and hardware qualification are not established.
The backend, client, broker/VESA and included display objects are inspected
with nm before final collection. Independent harness CPU/scheduler mocks
use private namespaces; both participants call the same production registry.
No production register sequence, missing-service success or public ABI is
added. The complete secure XvMC client, upstream rotation/recovery and H6
module qualification remain open.

The retained Linux v6.1.100 `drm_pciids.h:771–781` table and
`via_initialize` were compared online with [the pinned table](https://github.com/gregkh/linux/blob/v6.1.100/include/drm/drm_pciids.h#L771)
and module. The DDX selects H6 only for VX800/VX855/VX900; none of those
PCI IDs is in that module table. VIA_DX9_0 (3230) explicitly refuses AGP DMA.
Do not use a K8M800 identity with an H6 packet model as device qualification.
An H6 AGP/IRQ claim needs an upstream module supporting the actual H6 chip
and its command grammar. The existing corrected marker register fixture
alone cannot supply it. The [current H6 source](https://github.com/X11Libre/xf86-video-openchrome/blob/4e4592d992a38778855f11e0f5f75f8211920873/src/via_exa_h6.c)
still uses the counter as destination; the recorded local operand correction
is retained. Resource Kit display overview/compatibility sections were
rechecked and supply no missing device algorithm.

## Continuation: authenticated XvMC surface copies

Before binding the complete decoder client, supply its missing owned-storage
boundary on the existing server resources. The pinned 0.6.0
`via_xvmc.c:164–181,515–680` owns each surface/subpicture BO and defines its
logical layout; `src/xvmc/viaXvMC.c:457–487` instead requests full hardware
maps. Compare those functions with the [primary-file ownership contract](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
and the whole [X.Org 1.7.7 XvMC resource implementation](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/Xext/xvmc.c).
The native boundary must resolve an active client's actual typed DIX ID,
reject retiring resources, and obtain the bound owner's idle proof before
CPU access. Its trusted callback operates while resource mutation/reentry is
excluded. It copies only an explicit interval within the original logical
surface extent, never page padding, another BO, SAREA or registers. Input
and output buffers are kernel-owned transport staging, not user pointers.
No device address or persistent mapping crosses this interface.

Keep the original allocation/layout functions whole and use them directly
from the VIA callback. Preserve BO/map lifetime on missing backing, stale
generation, owner refusal, VT loss or private quarantine. Test both copy
directions and bounds with the actual canonical DDX/master resource fixture,
plus generic resource identity/reentry/failure tests. This is native storage
glue toward the client binding, not a decoder implementation or runtime XvMC
admission. Rotation, full hang recovery and positive H6 remain mandatory.

Ring quiescence does not establish decoder/HQV completion. Generate the whole
`viaMpegGetStatus`, `viaMpegIsBusy`, `syncMpeg` and both libraries' active
`syncVideo` functions from pinned OpenChrome 0.6.0. Preserve all original
status/error masks, control flow and normal/Pro HQV register selection. The
private record projects the fields these functions use; no Xlib record or
ABI crosses the boundary. Replace wall-clock sleeps with synchronous checked
MMIO/monotonic polling, retaining the release's 50 ms deadlines and adding
an independent 50,000-iteration bound. A final deadline/fault check also
refuses late idle or a synthetic loop-ending status. Any failure retains the
BO/DIX/client and latches the existing private VT quarantine before a copy.
Only ordinary CPU copying follows a successful complete wait transaction.
The framebuffer alias can be write-combined (`vmm_replace_framebuffer`).
An explicit full CPU memory barrier completes each copy before subsequent
device access, following [Linux's WC ordering rule](https://docs.kernel.org/6.1/driver-api/device-io.html#ioremap-wc)
and the [compiler's full-barrier contract](https://gcc.gnu.org/onlinedocs/gcc/_005f_005fsync-Builtins.html).
The i686 target audit checks this platform glue introduces no FPU/SIMD
instruction or unresolved helper; host memory is not physical WC evidence.

The upstream tag `xf86-video-openchrome-0.6.0` resolves to commit
`5e158c76eb3a0fb0db207229697139f8da2faaae`. Online bytes retrieved from that
tag match the retained release exactly (the files use Latin-1):

| Complete source | SHA-256 | Native view |
| --- | --- | --- |
| [`src/xvmc/viaLowLevel.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevel.c) | `c10859c7d25e02aeff42d957e834c57b0b0936c7f35eda3b900bd5790e1ea3d0` | Whole MPEG status/busy/wait and normal HQV wait functions; checked transport/clock only. |
| [`src/xvmc/viaLowLevelPro.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevelPro.c) | `c7b1760014dea1b78667147d630976e5c8c16ac436a7316f9c44940fa493a937` | Whole active Pro HQV wait; original `REG_HQV1_INDEX = 0x1000`. MPEG functions are byte-identical to the normal library. |
| [`src/xvmc/viaLowLevel.h`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevel.h) | `d0c87529b1c71e20c5ea252a1f9a57f2c4259bf3901c3d79d0eafd3774e4ddf9` | Original decoder masks, idle values and error/mode flags. |

The same continuation checked the immutable older upstream
[`drm-openchrome` tree d4911867a1f9374d49619d0910b21c28969d0d96](https://github.com/freedesktop-unofficial-mirror/openchrome__drm-openchrome/tree/d4911867a1f9374d49619d0910b21c28969d0d96/drivers/gpu/drm/via).
Its driver/display files mention H6 identities, but its source inventory
contains `via_h1_cmdbuf.c`/`via_h1_dma.c`, with no qualified H6 command
submission implementation. Its `via_cmdbuf_reset` still sends STOP then
waits idle. Those observations cannot establish positive H6 or hung-device
recovery; no runtime source is imported from this candidate. The current
DDX display/UMS candidates cited above were fetched again and still supply
no rotation shadow callbacks or complete hang/client/display restore.
The newer upstream `drm-next-6.9` source endpoints were inaccessible; the
maintainer's branch announcements are not command-execution evidence.
Resource Kit display overview/compatibility sections were re-read and
supply no missing device algorithm. The report retains the exact remaining
client frontend, rotation, recovery and H6 requirements.

## Continuation: whole XvMC MPEG packet encoders

Continue with the complete normal and Pro MPEG packet functions in the pinned
0.6.0 `src/xvmc/viaLowLevel.c` / `viaLowLevelPro.c`, and the default matrix
function in `viaXvMC.c`. Generate each complete definition and the Pro header
framing macros; preserve the different header-1 and header-5/6 grammars,
reset order, reference addresses, quantizers and slice padding. A private
packet library supplies allocation and a synchronous copied-batch callback.
It grants no hardware access: the eventual decoder frontend must resolve all
reference surfaces, hold the presenter and authenticate the same master before
supplying that callback. Packet acceptance is not decoded-pixel evidence.

Use the upstream 8192-word buffer, flush at its original boundaries and stop
permanently after a refused batch. Never retain a client buffer pointer in a
submission. Read slice words as little-endian bytes, including only the actual
tail length; upstream's unaligned full-word tail read can overread the caller's
allocation. Widen quantizer shifts to unsigned. Validate arithmetic and packet
field representation before changing a buffer. These are storage, integer and
transport adaptations, without a substitute MPEG register algorithm.

Research retrieved the previously inaccessible `drm-next-6.9` source through
the [readable mirror](https://github.com/rtd1250/drm-openchrome/tree/ac5e7e1ca4d4e000d8ab468816a26fc2f7480ae0/drivers/gpu/drm/via).
Its complete `via_drv.c` lists H6 IDs but maps PCICMD, CMDBUFFER, DMA_INIT,
WAIT_IRQ and the other legacy commands to `drm_invalid_op`. Its Makefile
has no command-submission engine; `via_pm.c` resumes with
`drm_mode_config_helper_resume`, explicitly performing modeset restoration.
This candidate supplies neither positive H6 command execution nor the required
no-mode-change hung-device/client restoration. Atomic CRTC/plane reset helpers
reset software objects; they are not a device-hang reset. Record exact hashes
and immutable URLs in UPSTREAM, and keep this candidate research-only.

The continuation also ports complete 0.6.0 `viaXvMC.c` definitions
`XvMCBeginSurface`, `XvMCPutSlice`, `XvMCPutSlice2`, `XvMCFlushSurface`,
`XvMCSyncSurface` and their three plane-offset helpers. A private native frame
call resolves target/past/future resources together, requires one original
parent and current client/owner, and holds presenter/resource exclusion through
the complete synchronous frame. Original Xlib CPU locks borrow that enclosing
native exclusion; the decoder cannot be held across native requests. Original
default matrices and whole MPEG encoders supply the device sequences. This is
not a port of the remaining Xlib frontend, drawable/XVideo protocol operations
or the two complete low-level libraries.

The native callback submits copied original batches through shared libdrm and
the same actual master/module. The original context-creation `useAGP` result is
retained on its private context, so K8M800 uses the original PCI choice and
PM800 uses Pro AGP. Original pending MPEG-idle flags are respected: a split
slice must receive its remaining batches while the decoder is busy. Native
AGP fences use the original EXA MarkSync/WaitMarker on the existing sync BO,
after preceding decoder batches have been flushed; the original MPEG/HQV waits
still establish decoder completion separately. Refusal, generation loss or a
500 ms/50,000-retry deadline retains DIX/BO/client backing and VT quarantine.
Only copied CPU packet storage can retire after the synchronous module copy.

PM800 composition exposed an absent `DRM_IOCTL_IRQ_BUSID` provider: the original
DDX passed the failed query result to installation. Follow Linux v6.1.100
[`drm_pci.c:drm_legacy_pci_irq_by_busid`](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_pci.c)
and [`drm_irq.c:drm_legacy_irq_install`](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_irq.c).
Match domain/BDF against the existing master's authorized bus ID, return its
existing routed/polled service token, and refuse malformed identities and
negative IRQ installation before the platform callback. No new master, PCI
discovery or interrupt route is created.

Additional source discovery found
[`rxrbln/via-chrome9` f27a5925a27d3420b7ffac73e6ec3d6c28ba1543](https://github.com/rxrbln/via-chrome9/tree/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543).
It targets VX900 1106:7122 with a separate kernel/Gallium/UAPI contract
(Linux 7.2 and Mesa 26.2.2 in its README), rather than the pinned VIA DRI1
transport. This is a new H6 source candidate, not an absence finding or runtime
import. Its KMS code rejects nonidentity rotation (`chrome9_kms.c:602,873`).
Its opt-in `chrome9_recover_2d_engine` pulses SR4E at initialization; its live
engine teardown retains wedged/quarantined mappings for reboot
(`chrome9_engine.c:14550–14590`). Those paths do not supply the required
whole-client no-mode-change recovery. Its H6 command/fence implementation still
needs complete source qualification, whole-module/Gallium porting, ownership
integration and actual-ID host evidence. No part is spliced into the legacy
module under another identity, and no positive H6 tier is claimed.

Final focused native evidence covers actual IDs K8M800 1106:3108 (normal
PCI decoder) and PM800 1106:3118 (Pro AGP decoder, reader register 0x40c),
three canonical generations at both 16/32-bpp desktop depths, actual complete
Mesa drawing/VT and native frame resource lifetime. The independent regulator
model now recognizes original counted video header-5/6 data and register
writes; header-looking slice words stay data. It does not decode MPEG pixels.
PM800 also exposed completed DMA pins awaiting the upstream cleanup work after
BLIT_SYNC. The existing-master retirement preflight runs the existing bounded
poll/work service before deciding whether pins still prevent close. This
releases completed work only; pending/stale/lost hardware remains retained.
Failure-fixture disposal clears private model quarantine only after an
independent module stop, and supplies no production recovery implementation.

Native frame validation also checks the actual coded macroblock height against
the original plane layout. A progressive 48-row context would emit 64 Y rows
over its V plane despite allocator padding; it refuses before reset, while
the same layout's nonprogressive 48-row request passes. P/B pictures require
their corresponding owned references. For an I picture's unused slots, the
whole generated BeginSurface function binds the already validated target's
planes in place of its original framebuffer-zero operands. This is native
footprint isolation, not a new MPEG sequence or a decoded-pixel claim. The
complete application frontend still needs codec/data-path qualification.

## Part 2: native subpicture composition

Research rechecks the complete pinned
[`viaXvMC.c:1327–1464`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L1327-L1464)
against the owned-storage boundary above. Port the whole `findOverlap` and
`XvMCCompositeSubpicture` definitions; use the existing typed DIX guard,
original BO geometry and complete decoder/HQV waits. A temporary private
client record may borrow only that child's mapped BO while the guard is held.
It must never expose the complete framebuffer or keep a mapping after return.
Validate the staged image's format, pitch, offset and complete readable extent
before device access. Finish CPU writes with the existing WC barrier.

The upstream clipping test converts negative destination coordinates to
unsigned before comparing them to the dimensions, so its following negative
coordinate branches are unreachable. Preserve the clipping algorithm, but
check nonnegative coordinates before the unsigned comparison. Widen its
coordinate temporaries to int so clipping cannot wrap a protocol short.
This is a bounds correction in the generated whole function, not a local
compositing algorithm. Mutex operations borrow the enclosing native resource
and presenter exclusion; decoder synchronization uses the existing real wait.

The [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [DRM primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
were checked online. The pinned empty rotation hooks and newer DRM candidate's
`drm_invalid_op` legacy command table were rechecked through the GitHub
connector. Those candidates still provide no complete VIA rotation or legacy
H6 submission path. Resource Kit `wrkc24_3.htm:202–212` and
`wrkc26_5.htm:12–27` were re-read; their generic fallback guidance supplies
no VIA decoder, rotation or reset sequence. Complete frontend, recovery,
positive H6 and live-context DOS preservation remain independent obligations.

For `XvMCClearSubpicture`, port its complete frontend and both libraries'
complete `viaBlit` encoders from the same pin. Keep original packet/register
order; the native boundary validates the clipped destination against the
resolved BO and synchronously completes its original marker/decoder waits.
Import every referenced register/mask from the original source. Widen the
ROP shift to unsigned and initialize clipping-only dummy coordinates before
the original negative-coordinate adjustment reads them. No CPU-fill substitute
or raw client device address is introduced. Online `viaLowLevel.c:876–965`
was compared with the authenticated release before implementing this path.

## Part 3: native palette, blend and status

Research retrieved the whole pinned [client palette and blend paths](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L1280-L1601)
and the complete [normal](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevel.c#L858-L874)
and [Pro](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevelPro.c#L1298-L1323)
subpicture functions online through the GitHub connector. They match the
retained 0.6.0 source and the hashes in UPSTREAM.json/PATCHES 41. Preserve
the whole client/encoder definitions, original palette words, secondary-HQV
selection, header grammar, YV12/NV12 copies and synchronization order. Correct
only signed palette shifts and the source-against-itself height comparison
in BlendSubpicture2. No new source release is claimed.

The private native binding resolves all typed children together under the
original common parent and DIX/presenter exclusion. BO operands use the
existing backing/lease/logical-extent checks. Palette input is exactly 48
staged bytes. Its complete original immediate-update branch uses the actual
master/module, original fences and real MPEG/HQV waits. The Pro syncDMA edge
uses the same checked owner idle callback; it does not fabricate completion.
The normal library's dedicated palette buffer retains its original PCICMD
choice even for an AGP decoder context; copied-batch metadata carries that
choice separately from original wait flags.
Palette storage commits only after completion. Blend2 completes original
plane copies; Blend1 records the original deferred association. Store that
association as a DIX name, clearing it during successful original child
retirement before name reuse. No borrowed temporary pointer survives a call.
Status uses the actual SAREA and returns output only after the outer owner
check. Synchronous native decode leaves no pending client rendering list.

The [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [DRM primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
were rechecked online. Resource Kit `wrkc24_3.htm:202–212` and
`wrkc26_5.htm:12–27` were read at the supplied read-only path. Their common
drawing/fallback guidance supplies no missing VIA device algorithm. The
pinned rotation hooks still return NULL, Linux via_cmdbuf_reset still sends
STOP then polls idle, and the newer drm-openchrome legacy table still uses
drm_invalid_op. Those sources cannot qualify rotation, whole hung-device
recovery or actual H6 submission. All remain independent obligations, along
with complete application/drawable/PutSurface binding, MPEG decoded-pixel
qualification and preservation of live contexts through DOS handback.

Native subpicture retirement reuses the whole pinned
[normal disable](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevel.c#L844-L856)
and [Pro disable](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevelPro.c#L1280-L1297),
checked online against the retained release. The latter uses secondary HQV,
whereas the DDX destructor clears only the primary bank. Drain original waits,
resolve the actual selected BO through original control/address constants,
run the complete matching encoder and require disable readback before the
original SAREA/BO/name retirement. Unselected BO retirement leaves another
child's video intact. The original XVideo port handoff uses the same global
disable before SAREA changes, including port zero with checked bounds.
Failure retains DIX/client/BO/private quarantine before the shared void
destructor guard may accept completion. The native reader and idle/submit
callbacks all exclude packet reentry and use checked owner services.
PATCHES 41 records the exact adaptation. This closes the new native palette
retirement boundary; the complete frontend and admission gaps above remain.

## Part 4: original native presentation and context attributes

Compare the complete pinned [client overlay/presentation functions](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L737-L945)
and [hide/context attributes](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L1774-L1945)
with the existing owned-resource and shared XVideo services. Port the whole
definitions through the exact generator, using the original normal/Pro
flip encoders and whole Pro HQV shadow helpers. UPSTREAM and PATCHES 42
record every source/version/function/hash. Keep all original register/packet
ordering. Unsigned HQV shifts correct source UB without changing bit values;
the original global HQV shadow belongs to each native encoder.

The private native seam resolves a surface and its actual deferred subpicture
under one typed common-parent DIX guard, with existing BO/extent/lease and
real decoder/HQV waits. It accepts a kernel-owned tracked screen pixmap and
bounded clip, held by the native presenter. Original Xlib image/GC/cache
operations borrow per-call native records over the actual XVideo provider;
no pointer survives. A fresh clip has no reusable Xlib drawable stamp, so
the whole original path requests an overlay update every call. Recheck
authority at each lookup and apply the existing 500 ms transaction deadline
plus an independent 50,000-lookup bound. Original CPU/hardware locks borrow
the enclosing guard. Preserve native quarantine and backing after failure.

Context attributes, source/destination regions and last-display scalar state
live with the actual original context. Initialize attributes from the actual
server reply and descriptors from the registered adaptor/atoms. Shared typed
context access uses the same client/screen/VT/owner/retirement guard, excludes
mutation/reentry and checks generation/client/fault after callbacks. Stage
query/get outputs until those checks pass. Attribute commands reuse the
context's real image dimensions, preserving VIA's even-image normalization.
Check image/GC construction failures and propagate all five original DDX
attribute callback errors before later overlay work. An absent subpicture
cannot name a valid resource-zero operand. Commit BeginSurface's original
progressive flag only after its synchronous native frame succeeds.

The canonical existing-master fixture exercises actual XVideo overlay/hide,
normal PCI K8M800 and Pro AGP PM800 at 16/32 bpp over three generations,
SAREA display/subpicture state, original plane words, attribute persistence,
OOM/stale/foreign/type/clip refusal and retained submission failure. The
separate literal packet oracle covers every field/progressive combination,
HQV control/plane words, reentry and idle/submit failure. The physical model
supplies HQV idle/completed-flip status 0x9; this is neither overlay raster
nor decoded-MPEG evidence. Pre-collection nm and no-FPU gates remain.

The [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
were checked online. The pinned NULL rotation hooks, Linux STOP/idle reset,
absent H6 PCI IDs and newer drm-openchrome invalid legacy ioctl handlers
were rechecked through the GitHub connector. They supply none of the required
missing device algorithms. Read-only Resource Kit `wrkc24_3.htm:202–212` and
`wrkc26_5.htm:12–27` were re-read; generic fallback guidance does not close
these obligations. The complete callable application/Xlib/DRI/drawable bridge,
remaining low-level services and MPEG data-path qualification remain open,
as do VIA rotation/shadow resize, whole no-mode-change hung-device recovery,
positive H6 module/client/ownership qualification and preservation of live
contexts across DOS. These are implementation gaps, not accepted deferrals.

Preserve the original ATTRIBUTES reply 1 when another context owns the
overlay: the whole client defers its changed values until it next displays.
The shared XVideo dispatch optionally exposes that actual DDX reply alongside
its unchanged native result. Only this real protocol reply with valid
owner/fault state takes the original deferred branch; transport failure
still quarantines and retains backing. The two-context native fixture
checks the deferred values and the next complete original display/update.

The X.Org XVideo lifecycle requires temporary hiding when a window is clipped,
without retiring its offscreen storage (DESIGN.txt, StopVideo). A native
empty visible clip therefore executes the complete original XvMCHideSurface
transaction after the same typed-resource/bounds checks; it never submits a
new display or retires the decoder BO. Match attribute descriptors at the
first matching atom, as the original setupAttribDesc does. Canonical fixtures
cover empty-clip hide/restore and duplicate-descriptor first-match behavior.

The continuation also imports complete original `setupAttribDesc` and
`releaseAttribDesc` (`viaXvMC.c:156–195`) from that same pinned client.
Replace the local descriptor-selection loop with these whole functions.
Copy the actual registered adaptor's descriptors at the native XVideo
query edge; use the existing atom table and fallible server-owned names.
Release all per-call names through the original helper on success and
every failure. Query/name/reply allocation cuts preserve output sentinels,
context state and BO claims, without device work or quarantine. This closes
that native helper gap; application transport and the other admission
obligations above remain incomplete.

Both native packet personalities now use the complete original
[`XvMCLoadQMatrix`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L1127-L1172)
to copy their private context's four matrices and reset original loaded
flags. This replaces the earlier local copy macros. The packet entry
already excludes mutation/reentry, so its original CPU mutex borrows that
exclusion; no device work occurs during copying. Independent normal/Pro
oracles check every individual selector, literal words and unchanged/reused
matrix uploads. A persistent application context/matrix transport remains
part of the missing full frontend.

## Part 5: persistent native quantizer state

The pinned [VLD contract](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/vldXvMC.h#L124-L155)
requires selective matrix loads to survive until later BeginSurface calls and
decoder context switches. Compare it with the complete original
[`defaultQMatrices` and `XvMCLoadQMatrix`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L1127-L1172).
The current native frame allocates a fresh encoder, losing an earlier frame's
loaded matrices. Keep the four matrices with the actual owned DDX context,
initialize them through the whole original default function, and apply each
selective update through the whole original load function. Rehydrate each
temporary encoder from that context before its original reset/begin sequence;
its luma loaded flags must be invalid after relinquishing the decoder.
Chroma matrices remain retained data, as the original VLD contract specifies;
this hardware uses only the luma intra/non-intra tables.

Native explicit matrix loads stage CPU state under typed context exclusion.
The shared resource service must recheck client, active VT and generation
before a separate infallible CPU-only commit, retaining resource exclusion
through that commit. No device callback or borrowed pointer may escape it.
Inline frame updates commit only after the complete synchronous frame succeeds.
Allocation, transport or wait refusal must preserve the prior context matrices.
The existing original normal/Pro packet functions remain the device algorithm.
This closes a persistent-state prerequisite; process/application transport,
creation/destruction, drawable lifetime, MPEG pixels and the independent
rotation/recovery/H6/live-context DOS obligations remain implementation work.

## Part 6: frontend metadata publication contract

Compare the complete pinned [0.6.0 client palette/blend/presentation and
attribute functions](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c)
with the actual shared native resource postcheck. Their native adapters still
publish palette, deferred child association, attribute and last-display CPU
state inside the device callback, before the final client/VT/owner check.
Part 5's matrix transaction does not protect those other frontend paths.
Apply the same two-stage publication contract to every retained CPU field:
stage the original functions' results, finish their real waits, recheck the
outer resource authority, then copy only scalar/inline metadata while the
resource guard remains held. No temporary pixmap, clip, encoder or descriptor
pointer may survive. Mixed surface/subpicture updates use their original
common parent and the same typed exclusion as decoding. CPU publication must
also refuse an active VT lost during the final authorization callback.

The [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [Linux primary-file ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
were checked online before this change. Browser fetches of individual GitHub
source endpoints failed; the connector then rechecked the pinned original
palette, Blend/Blend2 and attribute/hide excerpts against the hash-qualified
retained release, without a new source pin. Read-only Resource Kit
`wrkc24_3.htm:202–212` and `wrkc26_5.htm:12–30` supply drawing/fallback policy,
not the missing VIA device algorithms. This corrects a frontend lifetime
prerequisite; application transport and the other admission obligations
remain required.

## Part 7: copied application and DRM-file boundary

The copied native application channel binds the existing authenticated DRM
client to a private DIX ClientRec and nonreused file-local object names.
MPEG, matrix and image payloads are copied once. The existing typed guards
and complete original decoder, video and attribute functions supply the
work. Discovery and resource creation/destruction run the complete pinned
X.Org 1.7.7 XvMC protocol handlers and OpenChrome callbacks. Private creation
replies, BO offsets and hardware tokens stay kernel-owned. Failed retirement
retains the namespace, client identity, BOs and port lifetime. Even an empty
live application session blocks display stop before resident/VGA changes.

OPEN with resource CIUKI_DRM_IOCTL_XVMC and levels zero is a media-only
client, with no Mesa planes or private texture heap. The transient shared
media_open hint lets this family's reserve callback leave that unneeded
heap unclaimed. Media requests hold the actual generation-checked fbdev
presenter independently of a Mesa heap mapping. Ordinary Mesa layouts and
reservations remain the same. No fixed video reservation, fabricated memory
size, additional master or client device mapping is introduced.
The DIX/application session is initialized lazily at the first copied
request; an earlier media OPEN has only its ordinary transport descriptor.
Once created, the session pins its server generation even after its last
decoder resource retires, until logical-file close succeeds.

The actual shared drawable lock supplies each window request's copied
screen boxes. A fullscreen lease is captured when its file opens. No user
clip or raw drawable pointer is accepted. Presentation borrows the current
tracked root pixmap, uses shared regions and the complete original PutSurface
path, and retains no pointer after return. Native libciuki helpers expose
the existing /dev/dri/card0 DEVCTL/CONTROL_REF channel, preserving the
channel after a refused close. Public records/constants have ABI oracles.

Application use exposed two allocator/lifetime edges. Pinned
[via_memmgr.c](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_memmgr.c)
rounds only the returned DRI1 offset, but Linux's record has no alignment
argument. After overlay fragmentation that logical interval can overlap a
neighbor. The generated whole allocator reserves the leading alignment gap
as well as the aligned logical size, with checked arithmetic; the registry
claims the logical device-accessible interval. UMS/DRI2 keep their paths.
The last media session also returns its overlay cache through the complete
original StopVideo(TRUE)/ViaSwovSurfaceDestroy, after its decoder resources
retire. Otherwise a later Mesa heap claim collides with that cache. Preserve
each refused BO, and null each successfully freed BO before attempting the
next, including native DRI1. Fault clearing never authorizes reuse.

Research rechecked the pinned
[client lifecycle](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c),
[X.Org lifetime/protocol](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/Xext/xvmc.c),
[DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [DRM primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication).
Individual source web fetches failed; the GitHub connector successfully
retrieved pinned constructor/retirement and allocator ranges. Exact hashes
and adaptations are in UPSTREAM.json/PATCHES 45; pristine bytes are unchanged.
Read-only Resource Kit wrkc24_3.htm:202–212 and wrkc26_5.htm:12–30 were
re-read; generic drawing/fallback policy provides no VIA reset or rotation.

This supplies a native copied application bridge. The original complete
libchromeXvMC/libchromeXvMCPro Xlib connection lifecycle and remaining
low-level services still require their whole-source port. MPEG decoded
pixels remain unqualified. Those requirements, rotation/shadow resize,
whole hung-device recovery, actual-ID H6 qualification and live-context
DOS handback remain mandatory. No hardware tier is promoted.

## Part 8: original client connection and rotation source finding

Part 8 starts at 0de80b746 and assigns this lane only the original
application frontend and rotation source review. H6, no-mode-change recovery
and live-context DOS are owned by the other two lanes. The following
supersedes the Part 7 missing-client statement, within host evidence.

The two private normal/Pro compositions retain the complete original
0.6.0 viaXvMC.c, driDrawable.c, xf86dri.c and viaLowLevel.c/viaLowLevelPro.c,
with original viaXvMCPriv.h, viaLowLevel.h, driDrawable.h, xf86dri.h,
xf86dristr.h and vldXvMC.h records/protocol headers. Every source URL/hash is recorded
in UPSTREAM chromefin_part8_original_client; PATCHES 46 records all views.
Whole original XvMCCreateContext/releaseContextResources and surface/
subpicture constructors/destructors now serve the copied application
channel. Original Xlib DRI wrappers serialize real private request/reply
bytes, including actual context/subpicture reply geometry and child metadata.
Their native endpoint borrows the actual existing authenticated
DDX/master/context, exact live kernel aliases and complete DDX BO allocator.
It grants neither a second master nor application MMIO/VRAM mapping.
The original low-level timestamp and Pro scale buffers have actual registry
claims and checked release. Private map/fd/connection reference stages are
paired. The native operation adapters keep their previously qualified whole
original functions and final guarded CPU publication.

Original DIX parent/child reference lifetime owns the private client objects.
Deleting a context name keeps its library alive until the original last child
retires. Device destruction runs inside the existing pre-unlink guard;
completed CPU stages are remembered before a fallible BO release. Failed
low-level BO cleanup retains context, aliases, claims and private poison.
Retirement retry requires the actual existing owner quiescence proof; it
does not re-admit operations or establish device-hang recovery.

The original drawable hash owns front/back clip arrays. Its source is the
actual held native screen/window snapshot; private stamp invalidation forces
the original refresh loop to obtain new clips. All client lock operations
borrow the enclosing presenter/resource exclusion, including LIGHT_LOCK.
Empty clips, stale indices, OOM, hash insertion, snapshot refresh and retained
parent teardown preserve ownership. Complete libdrm 2.4.110 xf86drmHash.c,
xf86drmHash.h, xf86drmRandom.c and xf86drmRandom.h sources come from the
already pinned archive, with private symbols,
allocation-failure propagation and iterator boundary corrections: bucket zero
is visited once, and the final bucket is fully drained before termination. Both library
objects and all included sources are audited with nm before
collection/localization.

The XVideo PutImage destination is signed-short in the pinned server and
DDX. Accept representable partially offscreen destinations under the actual
screen clip, and let the complete original DDX clip helper calculate its
source/overlay rectangle. The native service still rejects foreign clips,
overflow and invalid source extents. It does not invent a clipping or device
algorithm. K8M800/PM800 application fixtures cover negative destinations,
actual original context/child creation, decode/video operations, all observed
constructor allocation cuts, parent-name deletion, retained close failures
and independent-stop fixture disposal at both desktop depths.

Research checked the pinned
[client lifecycle](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L195-L255),
[DRI drawable replies](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/xf86dri.c#L429-L558),
[original Pro allocation/retirement](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaLowLevelPro.c#L1450-L1600),
[DRM primary ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
and [DDX lifecycle/XVideo contract](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt).
The GitHub connector supplied pinned source bytes where web raw endpoints
failed. The release archive and retained hashes control exact code; the
online DDX publication describes 1.9.3, while the port uses 1.7.7 signatures.
The [Mesa archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and [Linux VIA source](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L3464-L3472)
remain unchanged. The Resource Kit display overview/compatibility sections
at the supplied read-only path were rechecked; they supply no VIA rotation
or hardware-reset algorithm.

### Rotation: closed source-review obligation for this lane

No qualified complete upstream CRTC rotation/scanout/shadow-resize path was
found. Per the Part 8 instruction, record that finding and write no local
device implementation. This closes the lane's rotation work; it does not
claim runtime rotation or decide the owner's beta policy.

| Version/revision | File and original lines | Finding |
| --- | --- | --- |
| Pinned 0.6.0 / 5e158c76 | src/via_display.c:3918–3932,4324–4338; registrations 4032–4034,4443–4445 | Both IGA shadow allocate/create callbacks return NULL; destroy callbacks are empty. |
| 0.6.0 / 5e158c76 | src/via_driver.c:771–912 | Ordinary packed ShadowFB resize exists, but is distinct from the absent rotated CRTC BO/scanout transaction; its old-shadow release-before-success is already documented above. Do not claim that all shadow resize is absent upstream. |
| b2479a3833e87beb2c4bb6f98dbe09c3ddda2294 (0.6.403 history) | src/via_display.c, parent 02e83db:3403–3418,3584–3599; registration removals 3567/3609 hunks | [Upstream deletes all six empty hooks](https://github.com/X11Libre/xf86-video-openchrome/commit/b2479a3833e87beb2c4bb6f98dbe09c3ddda2294), rather than implementing them. |
| 0.6.403 / 9721ba4664902dc3a5f3cc0f142195dbab57b925 | src/via_display.c, SHA-256 65950d9c5b420703af1e04bca9b4f31b7ef6cec3c2c42529034e4c705215b059 | Recorded immutable source has no shadow hooks. |
| 0.2.904 / 57d0cb04a6042b4b1710fbb37fc22935ade2fa47 | src/via_shadow.c:39–135 and subsequent software refresh functions; SHA-256 fce56decc5f9d718f8395c0951dd684d063712520dcb6e580f8ec776c4361fdd | [Legacy CPU refresh](https://github.com/X11Libre/xf86-video-openchrome/blob/57d0cb04a6042b4b1710fbb37fc22935ade2fa47/src/via_shadow.c#L30-L135) is a different screen model, not the later CRTC path. |
| 750496298599ea4156e5c64520f35f69244ac260 | src/openchrome.man:158–176 and src/via_driver.c:1102 onward in the commit diff | [Original change](https://github.com/X11Libre/xf86-video-openchrome/commit/750496298599ea4156e5c64520f35f69244ac260) explicitly marks accelerated HWRandR unimplemented and selects software rotation. |

These are precise checked candidates, not an assertion about every possible
repository. The original source-only rotation limitation remains visible.
MPEG decoded pixels, physical overlay raster and board qualification are
outside the register model. Other Part 8 lanes retain their H6/recovery/DOS
obligations; no admission tier is promoted by this client-source closure.

## Part 9: review r1 corrections (2026-12-21)

Part 9 starts at bdb4bd129 and fixes the ten findings of
`build/codex/evidence/chromefin-review-r1.md`. PATCHES items 46a and 47 and
UPSTREAM `chromefin_part9_review` record every source change and source.

**XF86DRI server side.** Each XF86DRI request of the whole original client
reaches the compiled X.Org 1.7.7 `dri.c` function that its
`hw/xfree86/dri/xf86dri.c` handler calls: `DRIQueryDirectRenderingCapable`,
`DRIOpenConnection`, `DRIAuthConnection`, `DRICloseConnection`,
`DRIGetClientDriverName`, `DRICreateContext` (after
`DRIExtensionInit` once per generation), `DRIDestroyContext` and
`DRIGetDeviceInfo`. QueryVersion replies the 1.7.7 server's 4.1.20040604. The
connection opens its own DRM file, gets its magic (`drmGetMagic`), and is
authenticated by the server's master (`drmAuthMagic`). `DRICreateContext`
receives a new DRM context from `ADD_CTX`. The three drawable requests stay
local: 1.7.7 serves only `DRAWABLE_WINDOW` (its pixmap paths are `NOT_DONE`),
and this platform has no native X window. The handlers themselves are not
imported; PATCHES item 46a has one row per request. A context destroyed
inside the DIX pre-unlink guard completes when the guarded request returns
(`release_dri`), because the resource database refuses frees inside the
guard. The 1.7.7 `DRICreateContext` freed a context twice when
`AddResource` failed; the native view now reserves the name first
(xorg-server PATCHES, Part 9 note).

**Transport.** The VIA master transport follows Linux v6.1.100:
`drm_master_open`/`drm_new_set_master` (first opener is master and
authenticated), `drm_getmagic` (lowest free magic, kept until close),
`drm_authmagic` (master only, a magic authenticates once), and
`drm_ioctl_permit` with the `drm_ioctls[]` flags (`ADD_CTX`
`DRM_AUTH|DRM_ROOT_ONLY`, `RM_CTX` `DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY`,
`AUTH_MAGIC` `DRM_MASTER`). Contexts after the owner's use
`uc_via_context_add`/`remove` and are tagged to their file;
`drm_file_free` removes them before the file closes
(`drm_legacy_ctxbitmap_flush`). Mappings need an authenticated file
(`drm_vm.c`). See `docs/design/via-drm-complete.md` Part 9.

**Timeouts.** Decoder and overlay waits end on upstream's 50 ms
(`VIA_XVMC_DECODERTIMEOUT`, `VIA_SYNCWAITTIMEOUT`); an idle seen after the
budget is success, as upstream. Two independent fault bounds remain:
50,000 polls without any clock progress (the count restarts whenever the
clock advances), and the server's 500 ms engine bound. The EAGAIN
resubmission `CX_retry` and the shared DRI1 drawable lock follow the same
rule (lock: 500 ms or 256 attempts without clock progress, then a fault
instead of upstream's 10 s and lock steal).

**Mode change and lease revoke with an open session.** The owner's stop
(`fbdev` change → `uc3d_owner_stop` → `render3d_close` →
`close_device`) closes an open XvMC session. `close_device` accepts the
media exclusion's `-EBUSY` only from the task that runs the change
(`fbdev_change_stopping`), and holds the exclusion itself otherwise. Any
other XvMC request during the change still gets `-EBUSY`.

**Windowed clip.** Only an XvMC `CONTROL_REF` request asks the drawable
module for a window clip (`drm_window_clip_wanted`). Ordinary Mesa requests
no longer take the drawable lock. The clip belongs to one request: the
VIA backend consumes it on entry, before any refusal, so a refused request
cannot leave it for a later one.

**Lifetimes.** The low-level close reports whether it retained `xl`; a
failed first flush no longer frees it twice. A connection left unattached
by a refused DIX retirement stays on the application's orphan list until
the application closes. Client FREEMEM retention uses the actual release
count. A nested `CX_DESTROY` faults. A refused DMA_BLIT keeps upstream's
software backup copy; only an uncertain completion retains the storage.

**Host evidence.** The tests now drive the production paths. The windowed
client runs through the real `core/display_drawable.c` with a fake
compositor (no lease, `drm_dispatch` with `window_open`): placement,
presentable state, a hidden window's empty clip and the drawable-owner
check. Every request goes through `drm_model_dispatch`, with user
read/write faults. The real `uc3d_media_enter`/`leave` run with counting
`fbdev_render3d_enter`/`leave`. A composition links the real
`via_platform.c` with the module, master and transport. Refusal tables cover
a foreign pid and file, PRESENT/COPY/STATUS/CLEAR argument errors, byte
counts, `R3D_RAM_LIMIT`, a missing data address, the missing clip, reap and
close under `uc_engine_quarantine`. Baselines check claims, host
allocations, DIX slots, files, contexts and `HQVMem`. The drawable-cache
cuts are measured first, and each cut must either be refused or retried.
The PCI flush-timeout fixture reproduces finding 1 (ASan heap use after
free with the previous view) and passes with LeakSanitizer.

**Rotation.** The owner decided on 2026-12-21 that VIA keeps no rotation,
as upstream 0.6.0 and Windows 98 (Part 8 source finding above).
Hang recovery, H6 and the live-context DOS handback remain with the
`wt/chromerec` and `wt/chromeh6` lanes.

## Part 10: review r2 lifetime and stop authority

This supersedes Part 9's mode-change coverage and its pending scope
decisions. The lead accepts the context/connection glue over compiled
1.7.7 `dri.c`; the three drawable requests remain local (PATCHES 46a).
The original [0.6.0 teardown](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L199-L247)
falls through its release stages. The native view now records completion
of every stage through `context_driConnection`, and returns without
advancing when DRI destroy or file close retains its reference. Its
context-count decrement and completed unmaps never repeat. The transport
reserves `chrome_dri_release` before the actual context constructor;
deferred destruction only links that record, with no fallible allocation.
PATCHES 47 and UPSTREAM record the unchanged pin and each adaptation.

`fbdev_stop_task` is a marked kernel-module export, discovered by the
ordinary export generator. It identifies the task whose presenter-owned
accelerator stop is in progress, including normal/recovery admission,
power shutdown and batch recovery. Media close accepts `-EBUSY` only on
that task; another task still retains the session. `mode_stop` and
`fbdev_change_stopping` keep their narrower ordinary-mode meaning, so
Savage LeaveVT policy is unchanged. This supplies recovery-admission,
orphaned-revoke and kmod hand-back stop authority without changing the
parallel lane's device recovery or live-context hand-back algorithms.

A kept windowed CONTROL/CONTROL_REF needing a clip returns `-EAGAIN`
before DRM dispatch, so its next request obtains the drawable module's
current snapshot. No refusal-only clip clearing is added. A kept render
node or a request that does not need a clip retains its existing route.

The original [1.7.7 DRIExtensionInit](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c#L786-L799)
registers DRI block/wakeup callbacks. After successful lazy initialization,
native glue removes those callbacks: `xddx_dri1_resume`/`pause` already
own the lock points, and the select loop is unused. The frozen-clock
`DRISpinLockTimeout` rule stays by lead decision: at most 256 attempts
of up to 2^20 spins, about 0.3–1 s on an i686 (estimate, not board timing).
No native X window reaches that drawable-lock path on this server.
(fx-vialand: the lock-point pair is now `xddx_dri1_lent_resume`/`pause`;
the old name collided with the kernel's Savage `xddx_dri1_resume`.)

Host evidence includes the complete normal/Pro teardown failing once at
each DRI release/file close and succeeding on its second destruction,
zero owned counters/balanced resources, absence of DRI event handlers,
recovery/power/batch media stop authority and kept clip-request refusal.
The DRM request transport in the WGL composition is a model; the drawable
module, media exclusion and VIA platform seam are production code. The
read-only Resource Kit display overview/compatibility sections were checked;
their fallback policy supplies no missing VIA device algorithm. The
[DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
was checked online; exact interfaces remain pinned to 1.7.7. Part 10's
report lists sandbox tests and the lead's LSan/i386/H1 reruns separately.

## Part 11: presenter-owned batch, shutdown and quarantine stops

Review r3 supersedes Part 10's batch-stop coverage claim: stop-task identity
alone did not prevent the batch stop from re-locking its own presenter.
Batch recovery now sets `changing` around `accel_stop`, so production
`fbdev_render3d_enter` returns `-EBUSY` before acquiring the presenter.
The already-marked stop task reaches XvMC through `close_device`, just
as Mesa retirement handles that refusal. Review r4 found that both still
refused a quarantined engine; Part 12 below supplies the stop-scoped idle
gate and tests the actual quarantined state. The shutdown-settle stop uses
the same guard and restores the previous `changing` value afterwards.
Quarantine recovery already stopped submissions; it now also sets and
clears `mode_stop_task` around its stop. All three leave `mode_stop` false
and clear task authority on stop success and refusal.

This is platform exclusion/retirement glue, consistent with the
[X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
(VT/CloseScreen ownership and teardown) and
[Linux 6.1 primary-file ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication).
The online lifecycle describes 1.9.3; exact source interfaces remain pinned
to 1.7.7. The read-only Windows 98 Resource Kit `wrkc24_3.htm:202-212`
and `wrkc26_5.htm:12-30` cover fallback policy, not presenter locking or
VIA device algorithms. Upstream pins, device recovery, and DOS handback
are unchanged.

The production fbdev fixture's `fake_stop` checks `changing`, a real
`fbdev_render3d_enter` refusal and exactly one presenter hold during batch
recovery and shutdown settle. Its mutex fixture detects a second acquire.
Settle tests cover both prior `changing` values, stop success/refusal,
marker retention and authority clearing. A separate production fbdev
quarantine-recovery case checks the marked stop, refusal-before-lock and
clear-on-success/refusal. The WGL media-close composition retains its batch
case and adds quarantine recovery and shutdown settle, checking another
task's refusal followed by stop-task retirement and the resource baseline
on an active engine. Part 12 adds the missing quarantined-engine cases.
Part 11's report records the reverted-fix regression check and sandbox
verification separately from the lead's LSan/i386/H1 reruns.

## Part 12: idle-proven retirement on a quarantined engine

Review r4 corrects Part 11's retirement claim: production batch recovery
quarantines the engine before stopping it, and quarantine recovery starts
with the same inactive engine. Presenter exclusion alone did not admit
either XvMC close or Mesa retirement. The Part 12 lead decision admits
only the presenter's own stop task after its sync proves `cpu_safe`, while
preserving framebuffer, generation, I/O and memory validity checks.
Another task's close remains refused. This authority permits teardown;
it does not restore drawing admission or clear quarantine.

Research before implementation compared the pinned original
[Linux v6.1.100 via_reclaim_buffers_locked](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L2739-L2773),
which waits through `via_driver_dma_quiescent` before releasing buffers,
and [OpenChrome 0.6.0 releaseContextResources](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L199-L247),
which releases the original low-level, DRI and connection resources.
Both exact source files were fetched for this check. The accepted change
is CiukiOS platform admission glue around that original teardown.
The [DRM primary ownership rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
and [DDX teardown lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
retain one display owner; no upstream driver algorithm changes.
The read-only Resource Kit display overview/compatibility sections cited
in Part 11 were rechecked; they specify fallback policy, not these gates.

Terminal power stop also needs a persistent `power_stopped` latch: batch
recovery restores `changing` to its entry value OR that latch, including
when power stop runs at a yield inside the recovery stop. The Part 12
host tests and reverted-fix results are recorded in its report.

Review r5 qualifies the Part 12 retirement claim: its WGL fixture's DRI
authority had no quarantine clause and its recovery callback never ran the
DDX stop, while production `via_platform.c` refused the DRI1 authority and
transport on the quarantined engine. Part 13 closes it.

## Part 13: the whole stop chain on a quarantined engine

Research checked 2026-12-21. Primary sources, each fetched and hashed
(SHA-256 in UPSTREAM `chromefin_part13_review`):
[Linux v6.1.100 via_reclaim_buffers_locked, 2739-2771](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L2739-L2771)
waits for DMA quiescence before releasing a file's buffers and has no
fault-state gate;
[OpenChrome 0.6.0 releaseContextResources, 199-247](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c#L199-L247)
keeps its staged destruction;
[VIALeaveVT, 350-380](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L350-L380)
syncs the engine, cleans the ring and calls
[viaDRIOffscreenSave, 907-937](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_dri.c#L907-L937),
which allocates a snapshot and copies the DRI offscreen area into it by
DMA_BLIT before the screen closes. The
[DRM primary ownership rules](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication)
and the [DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
keep one master and callback teardown. Resource Kit wrkc24_3.htm:202-212 and
wrkc26_5.htm:12-30 (read-only) give fallback policy only.

Audit. From the batch-recovery and quarantine-recovery stop to the end of
the XvMC close, the Mesa retire, the DRI1 authority/retire/transport and
`uc_ddx_stop`, the checks that refuse a quarantined engine are (lines as
of Part 13):

| Check | Rule after Part 13 |
| --- | --- |
| `ddx.c` `uc_ddx_xvmc_close` (`!s->active \|\| s->quarantined`) | Part 12: stop task with `cpu_safe` admitted |
| `unichrome3d_backend.c` retire entry, retire drain, retire guards (`valid(d)` requires `!quarantined`) | Part 12: `stop_retire_valid` (stop task, `cpu_safe`, no loss, generations, I/O, memory) |
| `mesa_owner.c` XvMC presenter entry (`-EBUSY`) | Part 11: stop task only |
| `via_platform.c` `ddx_generation` (authority, every transport request, file close, ddx retire, transport unbind) | Part 13: `stop_idle()` = stop task and `kp.engine->cpu_safe` |
| `via_platform.c` `uc_via_kernel_dma_alloc` / `uc_via_kernel_dma_free` (LeaveVT snapshot) | Part 13: `stop_idle()`; loss, pins and staging still refuse |
| `ddx.c` `sync` -> `chrome_port_sync` -> `work_begin` -> `xddx_dri1_resume` (needs the authority, hence `cpu_safe`, before `result()` can set it) | Part 13: the stop task's sync takes its idle proof first through the lease-checked `quiesce` (`uc_engine_quiesce`) |

Checks kept as they are: the command paths in `ddx.c` (fill/copy/flip,
resident rows, XvMC admission) and `engine.c` refuse a quarantined engine;
`unichrome3d_owner.c`'s refused-close requalification requires an
unquarantined engine (a fault policy, not teardown); the private X faults
(`accel_quarantined`, `xv_surface_quarantined`, `native_vt_failed`,
`dri1_quarantined`) refuse release as actual faults; `chrome_port.c`
`live` and `ddx.c` `lease` check the lease and generation only. The AGP
ring cleanup and the IRQ-line paths go through the same transport gate;
`via_platform.c` has no other quarantine predicate.

Every exception requires `fbdev_stop_task()` (`mode_stop_task == g_current`,
set only around `accel_stop`) and that engine's fresh `cpu_safe`; another
task, or the stop task without the idle proof, is still refused. Nothing
clears the quarantine or re-admits drawing.

Terminal power stop (review r5 finding 2): fbdev releases `changing` as
`changing = power_stopped` at every clear site, `fbdev_change_end` returns
after that release when the latch is set (no recovery, no activation
scheduled), and `change_admit` refuses after its lock when a power stop
ran while it waited.

Tests: `test_openchrome_ddx.py` `test_production_quarantine_teardown`
composes the real fbdev batch recovery, quarantine recovery and mode
change with production `via_platform.c`, `dri1_irq.c`, the VIA master and
transport, `unichrome3d_owner.c`, `mesa_owner.c` and `uc_ddx_stop` (the
original CloseScreen and LeaveVT with its DMA snapshot); the test's stop
callback runs the `stop_adapter` order (sync, 3D owner stop, DDX stop). For
a live Mesa client and an open XvMC session, at 16 and 32 bpp, another
task's close and a stop without idle proof are refused, the stop
completes, the fence leaves RECOVERING for STOPPED/CPU_SAFE and a software
fill succeeds. The baselines checked after the stop are the measured list
of Part 14 below (review r6 corrected "every lifetime baseline": Part 13
did not link `driver.c`, so the resident claim was not observed). The Mesa
client is the kernel client of the WGL loader's DRM OPEN; since Part 14 the
application whose client a stop retired loses and reopens its device
(below) instead of ending at its next flush. The host composition uses the
PCI/polled transport; `openchrome_platform_test.c` covers the authority,
transport, snapshot and unbind refusals and admissions with AGP up.
`display_commands_test.c` p3 and p3b cover the terminal latch; fixtures
that model a new boot after a power stop (`fbdev_revokebusy_test.c`,
`savage2d_test.c`) reset the latch with `changing`. Each gate above has
a reverted check recorded in the Part 13 report.

## Part 14: resident release, attach latch and the lost-device path

Research checked 2026-12-22. Sources: Linux v6.1.100
[drm_vm.c drm_vm_shm_fault and drm_vm_shm_close, 199-283](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_vm.c#L199-L283)
(SHA-256 2d47b769f28b63a0fda526c6988aecc715c54d45fe6a9a84fdd4da69b8f9529b)
keep a `_DRM_SHM` map's pages while a vma maps them and free the map after
the last vma; [ttm_bo_vm.c ttm_bo_vm_dummy_page and ttm_bo_vm_fault,
289-338](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/ttm/ttm_bo_vm.c#L289-L338)
(SHA-256 5e5e6e5dd95664533689ef3bd86be30464eb21767e857b9e9ecf078508b09566)
map a zeroed page into a buffer object's vma once the device is unplugged
(`drm_dev_enter` fails), so the process does not fault. The vendored Mesa
7.11.2 UniChrome driver evicts textures with `viaMoveTexBuffers` to
`VIA_MEM_SYSTEM` (`via_tex.c:215-283`, the object `VIA_MEM_MIXED` in
`viaSwapOutWork`, `:352-421`) and swaps them back with a new allocation
(`viaSwapInTexObject`, `:308-321`; `via_fb.c:115-178`); the vendored Linux
VIA DRM allocates texture memory per file (`via_dri1.c:2725-2843`) and frees
it at the file's close (`via_reclaim_buffers_locked`, `:2844`; `:2821` before the Part 16 hunk).

Resident release (review r6 finding 1; rewritten by fx-recland Part 2,
review r1 finding 6). `ddx.c` `stop_home` is the stop-task predicate of
`uc_ddx_xvmc_close` and `via_platform.c` `stop_idle`: the owner engine,
quarantined, `fbdev_stop_task()` and its own fresh `cpu_safe`. On a
quarantined engine it admits only the home-only part of `driver.c`
`resident_release` (`driver.c:272-282`): `flip(0)` with its retrace wait and
`uc_ddx_resident_rows(0,0)`. A flip into the band, new resident rows and
every other task stay refused. Three facts since the landing:

- Routing. `uc_ddx_stop` sends every quarantined or away engine to
  `stopped_lifetime` (`ddx.c:539`), which runs the release under
  `stop_home(s)` for a lifetime that is not away (`ddx.c:660`). The
  ordinary stop below it (`ddx.c:553`) releases only for an active engine;
  its former `stop_home(s)` arm could never be true there and is gone.
- Failed lifetime. A quarantined engine whose server fault is latched (a
  failed recovery certificate, fx-chromerec; `stop_failed_home`,
  `ddx.c:355-356`) has no AdjustFrame, DDX retrace wait or resident rows:
  the faulted server refuses them. Its home-only release takes the
  register-only path (`failed_home`, `ddx.c:358-363`, writing
  `home_registers`, `ddx.c:417-427`, the registers of the panic path's
  `home`) and waits for retrace on the CPU through the native engine
  (`engine.c:278-288` `uc_engine_retrace`, bounded by `UC_POLL_LIMIT` and
  80 ms, -EIO on 0xff). Its `sync` answers the recorded idle proof
  (`ddx.c:325-327`: the stop task's quiesce and DDX sync are skipped for a
  faulted server), so a refused DDX call never clears `cpu_safe` and the
  contained presenter keeps drawing on the CPU. Upstream: OpenChrome 0.6.0
  `VIAAdjustFrame` (`upstream/src/via_driver.c:287-300`) programs the start
  address through `viaIGA1SetFBStartingAddress` (`via_display.c:1339-1393`:
  CR0D, CR0C, CR48 bits 4:0 except on CLE266 AX, CR34 with the fire bits
  last) and `viaIGA2SetFBStartingAddress` (`via_display.c:2731-2777`: CR62
  bit 0 kept, CR63, CR64, CRA3); `CLE266_REV_IS_AX` is `via_regs.h:86`
  (`early_cle266`); the retrace wait reads Input Status 1 as vgaHW's
  `mmioReadST01` (xorg-server `vgaHW.c:419-422`, `IOBase+VGA_IN_STAT_1_OFFSET`)
  with OpenChrome's MMIO base (`via_ums.c:267`
  `vgaHWSetMmioFuncs(hwp, MapBase, 0x8000)`: 0x8000+0x3da).
- Cases. The end-to-end run stops eight times
  (`openchrome_recovery_test.h:264` `production_stops==8`): the batch
  recovery, the quarantine recovery, the quarantined mode change and the
  failed certificate, each for Mesa and for XvMC. After the failed
  certificate's stop `chrome_recovery_cpu_present` proves a CPU present
  reaches the frame and aborts otherwise
  (`openchrome_recovery_fbdev.c`, review r1 finding 4).

`driver.c` `start` is split: `activate` holds
the register claim, the DDX start, the pixel probe, the resident heap and the
ops, unchanged, after the eligibility, marker and UMA checks.

The end-to-end test links `driver.c` (`openchrome_recovery_driver.c`):
`ops.offscreen`, `ops.resident_release` and `ops.stop` (`stop_adapter`:
sync, 3D owner stop, `uc_ddx_stop`, `release_resources`) are the production
ones. At 32 bpp the presenter's band is claimed in all eight cases (the Mesa
cases before the 3D heap, the XvMC cases after their surface BOs, which
then scan out from the band). At 16 bpp the production heap finds no
interval: the DDX's EXA row limit (`resident_max_rows` 2047, so 2047 x 1280
= 0x27fb00) lies inside the DDX's 2 MiB BO at 0xde070-0x2de070, and the
test asserts that measured refusal. Measured baselines after the stop: the
VIA DRM client and file and the XvMC session or Mesa client retired, no WGL
host block, the fbdev window neither entered, mapped nor held, no DMA
snapshot page or pin, no DIX client, the "unichrome-resident" claim
released with its mapping, scanout at row 0; after the module exit the
active claims are the pre-start baseline plus the fbdev frame, with no MMIO
alias and no reserved window, and the 800x600, 1024x768 and 1280x1024 frame
claims are admitted. Seams: a foreign task and the stop task without
`cpu_safe` get `-EOPNOTSUPP` for `flip(0)`, `uc_ddx_resident_rows(0,0)` and
`wait_vblank`; the idle-proven stop task gets it for a non-zero row.

Attach after a terminal power stop (review r6 finding 3). `fbdev.c`
`fbdev_native_attach` refuses with `-EBUSY` once `power_stopped` is set, for
every family that attaches a native scanout there (today the Radeon KMS
worker): nothing re-arms the display until the reset.
`display_kms_scanout_test.c` runs the power stop inside the hand-over,
between publication and attach.

Lost-device path (lead decision on the Part 13 report; owner beta gate
2026-12-03). The common layer already used by Savage and i810: opengl32
`mesa.c` follow and `sdk/mesa/device.c` `cm_device_follow`. A refused
request (EACCES) marks a device with a `rebound` hook lost, its operations
are discarded, and the next present follows the lease. Two changes:

- `cm_device_follow` reopens a lost device on its own lease: the kernel
  retired its client while the lease stayed (an accelerator recovery stop
  closes every client, `drm_close_excluded`). It closes the old handle
  (EACCES when already gone), opens the lease again, replays and calls
  `rebound`. This applies to every family with `rebound`: before, such a
  device stayed lost until the lease changed.
- UniChrome gets `rebound` (`sdk/mesa/drivers/unichrome/unichrome.c`).
  The new kernel client's allocator knows none of the old client's
  ALLOCMEM ranges. So every card buffer becomes a system copy of the texels
  Mesa wrote (upstream's eviction, object `VIA_MEM_MIXED`), without a
  FREEMEM to the new client; buffers waiting for a breadcrumb are dropped;
  the loader's allocation records go. The next use swaps each texture in
  through a new ALLOCMEM, and the loader uploads it.

Kernel: `drm/shared_map.c`. A client retired while its process lives keeps
its SAREA view: close revokes the intact view (`ua_revoke_shared`) and the
view faults zeroed pages allocated at MAP. TTM maps one page over the whole
vma; here each SAREA page has its own, so the lock word and the driver area
do not alias. The record is freed by the view's last reference. The
process's UNMAP through a later record of the same service removes exactly
that dead view. An alias still keeps close busy, as before. The kernel
takes its own lock for each call (`via_drm/module.c` `lock_hw`).

Lock word (fx-recland, landing fx-chromerec Part 7 on Parts 14-17; changed
by fx-recland Part 2, Part 18 below): a context with a mapped SAREA takes
the hardware lock through the module's LOCK and UNLOCK (`dri_platform.c`
`drmGetLock`, `kernel_lock`). The device answers 0 for a request it set
aside or discarded (`device.c` `exchange`: paused or lost; since Part 2 a
contended LOCK's EAGAIN is returned as it is). That 0 is not taken as the
grant: the loader reads the word through its view and takes it by the rule
`drm_lock_take` applies, only when nobody holds it (a held word is never
taken on such an answer, also when it shows the context's own number: the
contexts of one area share it). Through a live view that is the module's
word, and another holder is waited for. Through a revoked view the write
lands in the zero page. After a reopen the context's kernel context
belonged to the retired client, so `unichrome_reopened` switches every
context of the device to the local word for good (`kernel_lock` 0) and
retires every area (`view_retired`, cached kernel context cleared).

Tests: `mesa_unichrome_wgl_test.c` `lost_device` runs a recovery stop, a
mode change (a new generation of the same layout) and a lease revoke under
a running full-screen context. The kernel's texture memory is wiped for
each. The program does not exit and reopens within two presents. A kept
texture and one created after the reopen are then sampled from disjoint
allocations holding their own texels, and deleting them is refused by
nothing. `drm_shared_map_test.c` covers the revocation, the dead view's
UNMAP and exit, and an alias that keeps close busy. Each removed piece fails
its test (reverted checks in the Part 14 report).

## Part 15: lead decisions on the Part 14 report (2026-12-22)

Shared reopen (decision 1, accepted). The same-lease reopen of
`sdk/mesa/device.c` `cm_device_follow` is the common path for every family
with `cm_driver.rebound`, as the owner's beta-gate directive puts
session-lifecycle fixes in the common layer. Each family proves it on its own
host model: a live full-screen context with a kept texture, an accelerator
recovery stop that closes every DRM client while the program keeps its lease
(the same token and generation), the kernel's texture memory wiped, the
device lost on the next refused request (EACCES) and reopened within two
presents (the old handle closed, the same lease opened, the touched granules
written back, the family's `rebound`), then frames shown again with the kept
texture's texels and a texture created after the reopen:

| Family | Test | Model |
| --- | --- | --- |
| Savage | `tests/host/mesa_q3vid.inc` `q3vid_recovery` (`test_mesa_wgl.py`) | production opengl32 and Mesa 7.11.2 `savage` over the real `drm.c` and `s3savage/mesa_drm.c` |
| i810 | `tests/host/mesa_i810_wgl_test.c` `recovery_case` (`test_mesa_i810_wgl.py`) | production opengl32 and Mesa 7.11.2 `i810` over the real `drm.c`, `i810/mesa_drm.c` and the transport's copies |
| SiS 315 | `tests/host/sis315_wgl_test.c` `run_recovery`, classes 0x400 and 0x800 (`test_sis315.py` `test_wgl_module_path`) | `ciukigl-sis315.dll`'s units (`sis315_dri.c`, `sis315_module.c`, `device.c`) over the fake kernel of the real owner, verifier, executor and chip model; the follow, swap and present in opengl32 `mesa.c`'s order; a retired client answers EACCES as `drm.c` does |
| i740 | `tests/host/i740_wgl_test.c` scenario `recovery` (`test_i740_3d.py` `I740WindowWgl.test_recovery`) | production opengl32 and `ciukigl-i740.dll` over the real `drm.c`, `render3d.c`, `i740_3d_drm.c` and session core; the frame after the reopen equals the frame before the stop pixel for pixel |

Each test fails with the reopen reverted (`cm_device_follow` back to
`return d->lost?0:1` for the device's own tuple). The i740 WGL harness did
not link since fx-radeonops round 2 added `cm_resize` to opengl32
`module.c`'s classic table: its classic stubs (written on the parallel
fx-i740win branch) lacked that name. The test now stubs it (never called: no
classic context is created there).

SAREA views of retired clients (decision 2, accepted). When the kernel
retires a client whose process lives (a recovery or mode stop,
`drm_close_excluded`), `drm/shared_map.c` keeps the process's SAREA view
mapped to zeroed pages allocated at MAP: one page per SAREA page, 8 KiB per
map. The record and its pages live until the view's last reference: the
process's UNMAP through a later record of the same service, or its exit. A
process whose device stays lost (no later lease) keeps those 8 KiB until it
exits. This is what Linux v6.1.100 does: `ttm_bo_vm_dummy_page` answers a
vma with a zeroed page once the device is gone (`ttm_bo_vm.c:289-338`), and
`drm_vm_shm_close` frees a `_DRM_SHM` map only after its last vma
(`drm_vm.c:230-283`).

Test placement (decision 3, accepted): the attach-after-power-stop test stays
in `display_kms_scanout_test.c` with the native-attach fixtures.

Open items outside this lane (decisions 4 and 5): the 16 bpp resident band
and XvMC `CREATE_SURFACE` after a band claim are pre-existing behaviours of
the resident heap; their causes are recorded in the Part 15 report, and
nothing changes here.

## Part 16: review r7 (2026-12-22)

Two hooks (finding 1). `cm_driver.rebound` used to run both when a paused
lease resumed on the client it kept (`sdk/mesa/device.c` `resume`) and after
a reopen on a new kernel client (`cm_device_follow`). The UniChrome eviction
belongs only to the second: on a resume the client's ALLOCMEM ranges stay
valid, and evicting them leaked each block (no FREEMEM) and allocated it
again at the next validation. `cm_driver.reopened` (last field, optional) now
runs only after a reopen, before `rebound`; `rebound` runs on both. Audit:

| Family | `reopened` (a new kernel client) | `rebound` (resume and reopen) |
| --- | --- | --- |
| UniChrome | the eviction (card textures to system copies as upstream `viaSwapOutWork`), then the queued SAREA UNMAPs | nothing to drop; non-NULL is the capability flag |
| Savage | `lastSwap=0`: the new client's event counter restarts (`s3savage/mesa_drm.c`), Mesa 7.11.2 `savageSwapBuffers` would wait for an event the new client never issued | `cost.error=0`, `ctxOwner=0`, lock word 0 (the state goes again) |
| i740 | `i740_session_lost`: the old session's pending stream is dropped | `i740_context_lost`: registers and buffers go again with the next stream |
| i810, SiS 315 | none: everything `rebound` does holds on a resume as on a reopen | unchanged |

Each family's test gains a pause case: the kernel answers EAGAIN to one
lease-bound request (the display composing), the covered texture memory is
wiped, and the device resumes on its own client three times with no OPEN and
no rebound record, its kept texture written back by the replay and not
allocated or uploaded again. UniChrome draws a frame with no texture before
the kept one, so the texture is validated again: with the eviction it swaps
in through a new ALLOCMEM. Savage asserts that the swap after the resume
waits for the event emitted before the pause. i740 resumes inside a frame
whose clear and first quad are pending in the stream: the resumed frame
equals the same frame drawn again. i810 and SiS 315 have no `reopened`, so
their pause cases guard the resume path but cannot fail with the split
reverted.

A replay after a reopen (finding 2). `cm_device_follow` counts `rebinds` and
calls the hooks only after the replay. A replay the kernel refuses (its CPU
transfer deadline, an engine fault, a dropped qualification) or that finds
the client retired again leaves the device lost. Nothing reaches the
half-restored client, and the next present closes it, opens again and calls
the hooks once (UniChrome and i810 tests, each of the three errors).
Kernel side: `via_mem_free` frees only a block on the caller's own owner list
(`third_party/linux-dri1-drm/via/PATCHES.md`). Linux records the owner but
never checks it (v6.1.100 `via_dri1.c`, v5.19 and v2.6.39 `via_mm.c`). The
check is a CiukiOS security-model addition (kernel-enforced isolation
between clients, lead decision 2026-12-22); Linux via_mm.c has none
(v2.6.39, v5.19, v6.1.100). Through the whole module, a file's FREEMEM of
another file's block answers EINVAL (`via_drm_module_test.c`). The PIO port's
`uc_mesa_destroy` now passes its own file. Client ALLOCMEM/FREEMEM go to each
client's private manager (`mesa_drm.c`, through `via_drm/module.c`
`pio_wire`), so a client's stale index after a reopen could only name its
own new blocks, not the DDX's: review r7's shared-id premise does not hold
for production. The device's manager, which holds the DDX's BOs, is reached
only through the master file (`via_drm/ddx.c`, `uc_via_native_ioctl`); the
check guards that boundary for any other file.

A refused layout on the device's own tuple (finding 3). After the reopen
answered another layout once, the tuple is recorded as refused and every
later present answers -1 with no kernel request, as for another lease.

The SAREA view of a context destroyed while lost (finding 4). Its UNMAP
cannot travel while the device discards requests. The loader keeps it in a
process-wide queue. The queue is flushed through the next device's client
(the next context's creation, since opengl32 closes the device with its last
context), a reopen, or a device's final close while its client lives
(`cm_driver.retire`); the dead-view branch of `drm_shared_map_control`
accepts it. The UniChrome test now runs the production `drm/shared_map.c`
(`tests/host/drm_shared_map_host.c` maps memfd pages at 32-bit host
addresses) through the lost-device cycle: the lock word through the view,
the revocation to zero pages, the lost and reopened loader's writes kept off
the module's SAREA, the queued UNMAP, and records and views back to baseline
(a record's zero pages are freed with it; LeakSanitizer is on). A view whose
device stays lost and whose process never opens another client is freed at
exit, as before.

## Part 17: review r8 (2026-12-22)

A kept SAREA UNMAP and a reused address (finding 1). The kernel can run an
UNMAP and still answer EACCES: `display_present_drm_control` dispatches the
request (for UniChrome `drm_shared_map_control` -> `ua_munmap`) and then
checks the lease again (`display_present.c:2177`; another task can end the
lease while `remove_range` yields every 128 extent visits). The device takes
that answer as "not delivered" and the loader keeps the address, but the view
is gone, and `uaddr.c` `first_fit` gives the address to the next view of the
process: the next context's SAREA. Sending the kept UNMAP then would match
the new record's own view (`shared_map.c`, first branch) and remove it. The
loader now drops a kept entry whose address a live area of the process maps
(`sdk/mesa/drivers/unichrome/unichrome.c` `sarea_mapped`), without a request.
The host model places views first fit in one reserved 32-bit window
(`tests/host/drm_shared_map_host_mem.c`), as `uaddr.c` does; the UniChrome
test's case C runs the race through the production `shared_map.c`.

FREEMEMs set aside (finding 2). While a lease composes, or after a
lease-bound request answered EAGAIN/EBUSY, `sdk/mesa/device.c` `exchange`
answers 0 without reaching the kernel, and Mesa forgets the block
(`via_fb.c` `via_do_free_texture`). On a resume the device keeps its client,
whose private manager still holds the block: before this part it leaked until
the client closed (each delete in a pause, and every texture `viaSwapOutWork`
evicted in a composed period, which then allocated it again). The loader now
keeps each such FREEMEM per area (`struct cm_sarea` `deferred`) and sends it
again at Mesa's next entry into the loader once the device serves
(`uc_deferred_flush`, from `cm_uc_memory` and from `unichrome_command` for
PCICMD, CMDBUFFER and FLUSH: never inside `exchange`, so never nested in a
resume). The list is dropped on a reopen (the indices were the old client's,
whose blocks went with it in `via_reclaim_buffers_locked`) and when the area
goes with its device (the device's CLOSE reclaims the client's blocks).
Tests: a texture deleted while its FREEMEM answers EAGAIN (the client holds
its pre-texture blocks again after the resume, the FREEMEM served once), a
composed period in which three textures are evicted (one block per texture in
use afterwards, the kept texture's index unchanged), and a FREEMEM set aside
before a recovery stop (nothing sent to the new client for the old index).

Upstream use-after-free (finding 3). Mesa 7.11.2 `viaSwapOutWork` read
`s->size` after `viaMoveTexBuffers` had freed `s`. The size is now saved
before the move (`via_tex.c:388`, `:397`), recorded in
`docs/validation/fx-mesaunichrome.md` and
`third_party/mesa-7.11.2/UNICHROME-PATCHES.md` as a memory-safety fix of
upstream code: the driver left Mesa after 7.11, so no upstream fix exists.

Lead decisions on the Part 16 report (2026-12-22), recorded:

1. The `via_mem_free` owner check stays: a CiukiOS security-model addition
   (kernel-enforced isolation between clients); Linux via_mm.c has none
   (v2.6.39, v5.19, v6.1.100). Records: `via/PATCHES.md`,
   `third_party/linux-dri1-drm/UPSTREAM.json`, `via-drm-complete.md`, the
   comment in `via_dri1.c`.
2. Review r7's shared-id premise: recorded, no change. Review r8 ("Checks
   that passed", item 2) verified that every caller passes its own file
   (client ALLOCMEM/FREEMEM through each client's PIO manager, the device
   manager only through the master file), so the check refuses no
   legitimate free.
3. i810 and SiS 315 have no `reopened` (review r8 records it as lead
   decision 3); their pause cases guard the resume path.
4. `via_reclaim_buffers_locked` keeps upstream's stale `object_idr` entries
   (kept as upstream; `via/PATCHES.md`).

## Part 18: fx-recland Part 2, review r1 (2026-12-23)

Sources checked 2026-12-23: Linux v6.1.100
[drm_lock.c](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_lock.c)
(SHA-256 b826f1a7cf4ce801e9627affc9ada2d1f38c18ad41197ac8cbe27c1ceaff9278):
`drm_lock_take` (58-94) publishes `_DRM_LOCK_CONT` on a held word with a
compare-and-swap loop (66-76) and takes only an unheld one; a context that
already holds the word is not granted again (79-87), so a nested LOCK of
the holder sleeps for ever; `drm_legacy_lock` sleeps in `schedule()` (209)
until the word is free and never answers EAGAIN; `drm_legacy_lock_free`
(123-151) stores the bare context (138-142). Mesa 7.11.2 UniChrome
(`third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome`):
`LOCK_HARDWARE` (`via_context.h:352-359`) is `DRM_CAS(word, hHWContext,
HELD|hHWContext)` and calls `viaGetLock`/`drmGetLock` only when that fails;
`UNLOCK_HARDWARE` (`:364-365`, libdrm `xf86drm.h:545-550` `DRM_UNLOCK`) is
the reverse `DRM_CAS` from exactly `HELD|hHWContext`, `drmUnlock` only when
that fails (a waiter set CONT). Every `LOCK_HARDWARE` site (`via_context.c:693`, `via_ioctl.c:267`,
`:399`, `:456`, `:468`, `:618`, `:653`, `:915`, `:950`, `via_span.c:158`)
pairs with an `UNLOCK_HARDWARE` in the same function; `:913-915` unlocks,
yields and locks again inside a held section. The one textual nesting,
`viaWaitIdleLocked` (`via_ioctl.c:476-502`) reaching `viaEmitBreadcrumb`'s
`LOCK_HARDWARE` through `viaSwapOutWork`, is unreachable: its only caller
(`via_ioctl.c:723`) runs it after `abort()` on the failing branch. So Mesa
never asks for the lock while it holds it.

Second context during a pause or a loss (review r1 finding 1). opengl32
has one shared device per process (`sdk/win32/opengl32/mesa.c:69`;
`:878-908`: every context after the first runs `cm_device_context` on it),
and its `follow` returns 1 for a paused device and 0 for a lost one whose
reopen is still refused, so a second `wglMakeCurrent` creates a loader
context on a device that sets every request aside. The kernel gives one
context per file and ADD_CTX returns it (`via_drm/module.c:913`,
`:1014-1016`), so `struct cm_sarea` caches the area's ADD_CTX answer
(`kernel_context`): asked once while the device serves requests, given to
every context of the area, cleared when a reopen retires the area. Two
other set-aside answers at creation are not taken as the kernel's: a
`VIA_DMA_INITIALIZED` answered 0 is turned into a refusal (Mesa would
choose the AGP ring, `via_fb.c:88-91`, and abort at its first
`DRM_VIA_CMDBUF_SIZE` on a client without one, `via_ioctl.c:691-702`;
PCICMD works with or without the ring), and a `WAIT_VBLANK` answered 0
gives the interrupt answer another context of the area had (0 without
one). A fresh area still cannot be created while the device is paused: it
needs the kernel's MAP and ADD_CTX. opengl32 never needs one: an area lives
while one of its contexts lives, the device while one context lives
(`mesa.c:948` closes it with the last), so before a reopen a context
created during a pause always finds its device's area; after a reopen,
contexts created while the device is still paused or lost join the retired
area (they lock through its view, as chromefin did).

Lock holder (review r1 finding 3). Upstream every Mesa context has its own
hardware context, so the word names its holder. Here the contexts of one
area share the kernel context, so `struct cm_sarea` carries a holder
record (`dri_platform.h` `struct cm_dri_lock_holder`): the loader context
that took the word through `drmGetLock`. The rules (`dri_platform.c`
beside `lock_word_take`):

- the record counts only while the word shows the shared context held (a
  hold Mesa released on its `DRM_CAS` fast path leaves it stale);
- `drmGetLock` waits, without a request, while the record names another
  loader context of the area;
- a set-aside answer takes only an unheld word, a granted one is checked
  as the kernel's `HELD|context`;
- `drmUnlock` frees the word only on a set-aside release and only when it
  shows `HELD|context`; it clears the record only when the record names the
  caller. Releases are never gated by the record: Mesa calls `drmUnlock`
  only while it holds the word, and a stale record must not strand it.

A context never waits on itself: Mesa never nests (above), its own stale
record counts as its own, and a nested `drmGetLock` would deadlock on
Linux too (`drm_lock.c:79-87`).

Contended LOCK (review r1 finding 2). The kernel answers EAGAIN both for a
lease that refuses requests (`display_present.c` admission: transfer,
composing, blacked; `drm.c` `service_pause_error`) and for the module's lock
rule (`uc_via_native_lock`: a non-master never sleeps there). They are told
apart by where the answer comes from: the module publishes
`_DRM_LOCK_CONT` on the held word before it refuses (as `drm_lock_take`),
while the lease layer refuses before the dispatch and never writes the
word. The family names the word its client sees (`driver.h`
`cm_driver.lock_word`, UniChrome only) and `device.c` `control` marks the
DRM core LOCK/UNLOCK while the family's wire sends it; `exchange` then
returns a LOCK's EAGAIN/EBUSY unconverted when the word is held and
contended after it (the loader's `lock_ioctl` waits 1 ms and asks again, as
Linux's blocking LOCK sleeps), and an UNLOCK's always (the holder's release
is admitted by identity ahead of the lease, `render3d_transport.c:1056`
`drm_holder_unlock`, so its EAGAIN/EBUSY is a racing CONT publication or
`drm_use` exclusion, never the lease). Every other EAGAIN/EBUSY keeps the
pause, EACCES the loss. A family with a NULL `lock_word` behaves as before.
The module's own `__atomic_fetch_or` of CONT can, in a rare race with the
holder's release, leave CONT on an unheld word (`drm_lock_take` uses a
compare-and-swap); that answer then pauses the device once, the previous
behaviour.

Areas after a reopen (review r1 finding 5). A share peer
(`gl_mesa_share_peer`) can name a context on any area: texture lists are per
area (an ALLOCMEM is recorded on the area of the context that sent it and
uploaded by that area's commands), so a share peer's context joins the
peer's area, also a retired one, and `share` refuses contexts of two areas
(wglShareLists answers FALSE). Any other context skips a retired area: it
maps the live SAREA and asks the new client's ADD_CTX, so it arbitrates
with the module's word; a retired area is joined only while the device
serves no request. A reopen retires every area of the device, not only the
last one seen.

Tests (`mesa_unichrome_wgl_test.c`; the module model publishes CONT by
compare-and-swap and refuses any held word, as `uc_via_native_lock`; the
holder's UNLOCK passes a composing lease, as `drm_holder_unlock`): case D'
(a contended LOCK: no AGES, no replayed upload, one kernel grant), case F
paused and lost (steps 1-5 of the review, the post-reopen context's ADD_CTX
and kernel LOCK, the share peer on the retired area, a second reopen with
two areas), and case G (two contexts of one device on two threads: B waits
while A holds, recorded or by `DRM_CAS`, live and covered; the review's
probe; the holder's UNLOCK through a covered lease; the frees; repeated
sequences with stale records; frames alternating on both contexts). Each
fix has its revert row in the fx-recland report.
