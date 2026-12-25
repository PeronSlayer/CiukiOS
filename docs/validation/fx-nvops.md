# NVIDIA operational admission reconciliation (fx-nvops)

Status: partial implementation. The whole-family admission requested by
`docs/directives/fx-nvops.md` is not established by this change.

## Continuation: native movable buffer views

Research before implementation: the primary [DRM memory-management
contract](https://docs.kernel.org/6.1/gpu/drm-mm.html) assigns BO movement
and CPU mappings to TTM; the [DMA guide](https://docs.kernel.org/core-api/dma-api-howto.html)
distinguishes CPU virtual, physical and device bus addresses. The pinned
Linux v3.3 `ttm_bo_util.c:505-543` requires vmap of noncontiguous TT pages;
`ttm_bo.c:354-436,1620-1639` invalidates userspace mappings at placement
changes. Native DDX mappings are kernel aliases, so a raw permanent TTM
kmap cannot implement that mmap lifetime. `nouveau_bo.c:869-922` remains
the complete original mover; NO_EVICT does not exclude explicit placement.

Decision: retain a private virtual reservation per native display mapping,
retain its GEM lifetime, and refresh its page translations from the
original BO's current placement before returning from serialized driver
entry points. CPU and GPU data are shared aliases, never copied shadows.
Detach the aliases before publication or sleep and rebind the same virtual
reservation only after backing ownership returns. Real arbitrary-page vmap
also serves original temporary TTM maps. Native platform callbacks verify
every RAM page against the pinned DMA allocation or every VRAM page against
the live heap mapping, and preserve its actual cache type. Invalid/rebind
failures contain the device and retain leases. This is platform mapping
glue; it replaces no upstream placement, movement, fence or drawing logic.

The original `drm_gem.c:695-701` retains a mapping reference without a
placement pin. Native mappings must follow that contract too. The prior
extra `nouveau_bo_pin` was unnecessary for a movable view and corrupted
available-domain accounting when an explicitly moved mapped BO was later
unpinned in a different domain. Keep the original KMS/channel pins only;
native views retain GEM backing and are rebound under the existing owner
reservation. No available-memory limit is increased to mask this error.

## Continuation: restored original rotation lifecycle

The withdrawn experiment below is historical. With stable movable views,
the complete original X server/DDX Render path is restored: original
shadow allocation, DRM framebuffer replacement, transformed redisplay,
shadow reuse and destruction. The original software path includes all 32
pinned pixman units and the production Render bridge. The host fixtures
check 90/180/270-degree rotation and reflection, actual framebuffer identity,
252 interior/outside samples, then unrotation, borrowed Mesa drawing,
three retained power cycles, fresh 2D/DRI2 and teardown. Both sanitizer
configurations pass for the ten discrete v3.3 chip models and their ten
synthetic bridge identities. The NV30/NV40/G7x/PCX composition also checks
the original accelerated Render path. These are driver-model results;
native rotated/multiple-front publication is still incomplete.

The retained fixes are exact generated corrections for nonrepeating
NV10/NV30 Render border selection and the complete original NV30 texture
matrix inventory. They preserve the original emitters and drawing paths.
The model's Celsius quad decoder is test-only and rejects unsupported
state. The tests check external symbols with llvm-nm before localization.

The retained-PM oracle follows the actual resumed front placement. An
unchanged BO, virtual CPU address and geometry do not require an unchanged
physical VRAM offset; original suspend/resume can repin the same front at
a different offset. No scanout pointer or stale physical offset is used
as a substitute for the live original KMS front.

## Continuation: cached power-source query

Power-source follow-up research: Linux v6.1
[`power_supply_core.c:322-352`](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/power/supply/power_supply_core.c)
returns an online non-battery supply, assumes mains when no supply class
device exists, and preserves iteration errors. The pinned v6.1.100
`nvkm/subdev/clk/base.c:308-315` uses that result for the original AC/DC
performance policy. Replace the port's constant-true service with a typed
read of the existing kernel power-provider cache, including battery,
backup, missing-provider and error states. This connects the original clock
query; ACPI power-change notification and full NV61 retained PM remain
separate implementation obligations.

## Continuation: boot adoption and remaining service audit

Research checked before implementation with `date -Iseconds`:
2026-12-03T15:38:43+01:00. Rechecked the primary
[X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[DRM ownership contract](https://docs.kernel.org/6.1/gpu/drm-uapi.html), and
[envytools PFB register database](https://raw.githubusercontent.com/envytools/envytools/master/rnndb/memory/nv10_pfb.xml).
The requested online Linux framebuffer files were inaccessible; the pinned
v6.1.100 originals remain the version-specific reference. `ramnv4e.c:26-33`
supplies a size from PFB, not a physical stolen-memory base. The pinned
xf86-video-nv 2.1.17 `nv_setup.c:286-318` also supplies sizes only, including
the older host-bridge configuration paths. No backing address can be derived
from these size fields or from BAR1 alone. The read-only Resource Kit
`wrkc30_3.htm:426-436` assigns mapping/GART management to the OS.

Boot adoption must run the existing original-DDX console transaction after
the first completed desktop frame, without waiting for a GL OPEN. The
`desktop_presented` callback is notification-only; it must queue work rather
than revoke a framebuffer inside that callback. The worker must revalidate
the binding and generation, use the existing global DRM reservation, and
leave before module release. A transient busy refusal can retry on a later
frame; an actual failed transaction must not repeat on every frame. Fresh
framebuffer authority continues to come from the existing display service.

The original v6.1.100 FIFO tables for NV04/NV10/NV17/NV40 have no
`recover_chan` callback; `fifo/base.c:37-43` refuses that missing operation.
Its DMA-pusher interrupt repair is a different path from recovery after an
unproved fence timeout. Neither clearing the port's loss latch nor calling
that absent callback establishes engine/TTM/scanout recovery. The explicit
same-mode recovery obligation remains implementation work.

LVDS comparison: v6.1.100 `nouveau_connector.c:665-733` calls the original
ACPI EDID/lid services; `nouveau_acpi.c:367-392` copies the LCD's base EDID
block. Unlike the older personality, NV61 still compiled those calls out.
Use the existing kernel-owned cached LCD EDID and lid facts through private
typed owner callbacks. Listed change 5 replaces only the connector ACPI
include with the private typed owner declaration. CONFIG_ACPI stays
uniformly disabled, preserving nouveau_drm layout across every unit;
CONFIG_ACPI_BUTTON enables only the original lid condition.
The [Linux ACPI namespace/physical-device contract](https://docs.kernel.org/6.1/firmware-guide/acpi/namespace.html)
was checked online before this change. This introduces no AML interpreter,
hybrid-graphics owner, replacement modesetting code or native backlight
algorithm. Unknown lid state preserves the original negative-error result;
absent/short EDID and allocation refusal return no panel EDID.

### Historical rotation investigation: withdrawn before the movable-view fix

The following comparisons and experiments exposed the native movable-BO
view lifetime fixed by the continuation above. They describe the earlier
withdrawal; the corrected original rotation composition is now restored.
The retained failure evidence and investigation patch are referenced in
the report. Native output publication remains a separate obligation.

Rotation comparison: the common server already carries the complete pinned
X server 1.7.7 `xf86Rotate.c` view and Render dispatch. Nouveau 1.0.1
`drmmode_display.c:295-360,443-522` supplies the original shadow allocation,
mapping, framebuffer, modeset and destruction callbacks. Its `NVScreenInit`
calls `fbPictureInit`, but this port omitted the server's Render opt-in,
so `xf86CrtcRotate` could never obtain a picture screen. The experiment
connected that service and tested the original DDX shadow/modeset/redisplay
lifecycle on both DRM personalities, including actual scanout/framebuffer
and pixel checks.
The private native front publication still requires reconciliation for
multiple/different scanouts; enabling Render does not close that obligation.

The first full NV34 Render rotation run exposed an inventory omission:
the verifier rejected TEX_MATRIX at 0x06c0. Pinned nouveau 1.0.1
`nv30_exa.c:295-317` emits the sixteen matrix coefficients for transformed
Render pictures; its `hwdefs/nv30-40_3d.xml.h:542-544` supplies the exact
two-dimensional addressing. The generator handled only one-dimensional
arrays. The online [upstream rnndb](https://raw.githubusercontent.com/envytools/envytools/master/rnndb/graph/nv30-40_3d.xml)
also identifies the texture-matrix stripe. The experiment generated the
complete bounded coefficient inventory from that definition. Coefficients change coordinates,
not DMA ownership: all texture/target/vertex/notifier bounds at draw launch
remain mandatory. Experimental tests covered every coefficient and class,
foreign objects and transaction rollback; the independent GPU model
already executes the matrix.

After the inventory correction, actual rotated NV34 pixels exposed the
original DDX's `nv30_exa.c:266` RepeatNone setting: it uses value 3, which
its own class header `nv30-40_3d.xml.h:1737-1738,1753-1754` identifies as
CLAMP_TO_EDGE rather than CLAMP_TO_BORDER. The source supplies a zero border
at `:294`, but the edge setting repeats the final source row outside the
rotated root. The NV40 path already selects the border setting. The experiment applied one
exact-context generated correction to the NV30 RepeatNone constant (4),
leaving the pristine release bytes and all other original drawing logic
unchanged. The full-driver rotation test checks both interior and outside
pixels so it detects the original defect independently of the generator.

The older complete-driver model initially left its rotation shadow black:
unlike the kernel's shared server library, that fixture linked only the X
half of Render and omitted its weak pixman compositor. Original NV04 EXA
has no accelerated transformed composite, so it needs the original software
path. Following the existing `test_xddx_render.py` composition and
[upstream pixman](https://www.pixman.org/), the experiment included all 32
pinned pixman 0.46.4 library units plus the existing Render bridge in the
host DDX composition. Existing library sanitizer exceptions and all test
checks were preserved. The host configuration's SIZEOF_LONG must describe the actual
compiler ABI for LP64; the production i686 profile is unchanged. Check nm
before private-symbol localization, including cross-library collisions.

The older model's original Gouraud subset also does not execute NV1x/NV2x
DDX textured quads. Pinned nouveau 1.0.1 `nv10_exa.c:377-450,540-625`
emits a Celsius-compatible class, rectangle texture, optional 4x4 texture
matrix, nearest sampling and a four-vertex PictOpSrc quad for rotation.
The [upstream NV10 class definition](https://raw.githubusercontent.com/envytools/envytools/master/rnndb/graph/nv10_3d.xml)
and the pinned header define these methods. The experiment added that
explicit bounded quad subset only to the full-DDX model composition, decoding actual DMA,
surface, texture, wrap, matrix and vertex state. Unsupported state must
raise a model error; no expected framebuffer pixels enter the model.
The existing untextured Mesa model and production driver are unchanged.

The same RepeatNone comparison applies to the Celsius path:
`nv10_exa.c:389-390` always selects CLAMP_TO_EDGE, while its pinned class
header distinguishes edge and border at `nv10_3d.xml.h:904-913`.
Experimental G4 made nonrepeating pictures select the zero border; the original
1x1 repeating-picture case keeps edge clamping. This preserves the
original emitter, matrix and quad path, with no new repeat capability or
native rendering implementation. The full-driver outside-pixel oracle
must cover this correction as well as G3.

Rotation-to-PM lifetime audit: the full v3.3 run passes rotated pixels
but refuses CPU-map reacquisition after retained PM. The initial hypothesis
was the scratch-header cache (`drmmode_display.c:117-135,513`; X server
1.7.7 `dix/pixmap.c:76-89`). Retiring that cache entry did not fix the
failure; that speculative wrapper change is withdrawn. Diagnostics show
an existing mapped 768-page BO in TTM_PL_TT before suspend and after resume,
with its original persistent CPU pointer. Its native remap returns -ENOMEM
because the private v3.3 vmap supports contiguous page views only. More
generally, original `nouveau_gem_set_domain`/`nouveau_bo_placement_set`
allow explicit placement validation to move a NO_EVICT BO: that flag is an
eviction policy, not immutable CPU-address authority. A stable native view
for movable VRAM/GART BOs remains required; changing the pointer check or
clearing quarantine would not supply it. Production diagnostics and the
speculative wrapper edit were removed after the investigation.

The subsequent rotation-only fixture also failed ordinary 2D copy after
unrotation. The attempted Render opt-in, matrix-generator and border-mode
changes, Celsius model and software-Render host composition were therefore
withdrawn. The ordinary original DDX/Mesa/server composition is retained.
The experimental rotation command switches are absent from the final test
runner; saved logs and the investigation patch in the report describe their
source state. Neither separate rotated-pixel success nor an ordinary PM
pass proves this unresolved combined lifetime. No GPU feature is newly
disabled, and no original driver path receives a successful stand-in.

### Retained implementation and final host evidence

Checked after `date -Iseconds`: 2026-12-03T17:04:22+01:00. The retained
continuation implements automatic v3.3 boot DDX adoption, binding/task
lifetime checks and NV61 cached LCD EDID/lid services. Listed change 5
changes only the connector ACPI include; all units retain the same
CONFIG_ACPI-dependent DRM record layout. Source/hash/nm/module checks
pass in the final NV30 family run; ASan/UBSan DDX models pass on both DRM
personalities. The separate platform/core tests cover queued-worker OOM,
changed binding/generation, busy retry, real-transaction failure and
reaping only a noncurrent zombie.

The shared owner regression, 27 selected kmod groups, ABI section (5,225
target/native contract checks; sandbox -m32 SIGSYS fallback), API
generation/check, ledger generation/check and 16 ledger tests pass.
The new boot-adoption record requires log-schema regeneration; its task
name is added to hwreport's existing kernel-task table. All four hwreport
and 14 log-filter tests pass after that correction. Exact commands,
source-state-specific failures, logs and outside-sandbox LSan/i386/H1
reruns are in `build/codex/nvops-report.md`. A fresh full kmod or broad
render3d pass is not claimed. No image, QEMU or hardware evidence is added;
the family ledger stays partial.

## Continuation: retained DDX front and power ownership

Research checked on 2026-12-03T13:31:37+01:00, before implementation.
Rechecked [X.Org's DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [DRM primary/master ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html)
online. Version-specific raw Linux requests were inaccessible; the pinned
Linux v3.3 and v6.1.100 originals remain the programming authority.
The retained v3.3 `drm_mode_setcrtc` installs the actual framebuffer on
the CRTC; `nouveau_pci_suspend/resume` preserves that graph. A DDX front
must be taken from this graph, with its own GEM reference, rather than
creating a second native CRTC owner. TTM mapping leases must retain their
GEM references and pins while CPU views are detached for publication or
sleep. Remapping must reproduce the retained CPU addresses before any
DDX callback runs. A partial failure must retain the entire lease set.

The GL admission oracle must compare the exact retained channel identities,
including the DDX's original channels. A larger permissible channel count
would also admit an undisposed temporary GL channel and is insufficient.
Native and DDX modes, files, mappings, GL borrowers and retained PM must
share one serialized device lifetime. These are platform adaptations;
original DDX/DRM programming remains in the pinned complete drivers.

Lease audit checked at 2026-12-03T13:54:04+01:00. Original v3.3
`drm_crtc.c:1806-1967,2228-2268,3143-3220` lets a master replace a CRTC's
framebuffer, destroy a framebuffer or queue a flip. These operations must
wait until the native GL borrower returns its front; DROP_MASTER and master
file close must wait too. The native transport checks this lease before
calling those original handlers. Queries, allocation and ordinary DDX
drawing retain their original paths. This preserves the front's identity
and authority for the whole borrow, rather than relying on a synchronous
ioctl lock to protect the interval between calls.

Cursor comparison before implementation: nouveau 1.0.1
`drmmode_display.c:380-439,1242-1251` registers the shared server's CRTC
cursor multiplexer and submits original DRM cursor BO/move requests.
Linux v3.3 `nv04_crtc.c:892-1007` converts ARGB to the older hardware's
format and programs the original cursor backend; v6.1.100 dispnv04 has
the corresponding complete backend. The existing pinned-server
`xddx/cursors.c` retains uploads and reloads them during original modesets.
Use those paths and remove the forced HWCursor option. The native adapter
only converts the platform's 32x32 MSB-first source/mask to X bitmap order
and normalizes packed framebuffer colours; it programs no cursor register.

The first original-driver cursor run exposed an initialization-order defect
in the native server: cursor registration required `vtSema`, but nouveau
sets it only after registering the cursor (`nv_driver.c:1186-1215`). The
original `xf86_cursors_init` registers from the CRTC graph independently of
that flag. Separate graph validation from runtime VT validation in the
shared service; image/move/show/reload retain the active-VT check. Do not
fabricate a VT grant in the DDX or skip the driver's registration.

The final cursor audit also follows the original void
`drmmode_set_cursor_position/load_cursor_argb/hide_cursor/show_cursor`
callbacks: their discarded DRM result cannot become a native success.
Both typed transports retain non-retry MODE_CURSOR errors, as they do
PUSHBUF errors; the port wrappers propagate a latched server fault even
when the shared nonphysical cursor callback returns zero. Focused provider
fixtures cover EINTR/EAGAIN separately from ENOMEM/EINVAL/EIO/ETIMEDOUT.

Reachability correction: the pinned DDX `nv_driver.c:804-808` enables WFB
only for Architecture >= NV_ARCH_50; `nouveau_exa.c:157-165` likewise
restricts wrapped tiled pixmaps. WFB source still builds whole, but its
native refusal is outside the NV04–NV40/G7x chipset scope. Earlier generic
WFB holds must not be presented as a missing reachable family feature.
Rotation/multihead publication and vblank/page-flip scheduling remain open.

## Continuation: v3.3 trusted display transport research

Date checked before writing: 2026-12-03T11:49:16+01:00.
Rechecked the [X.Org driver lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
and [DRM primary/master authentication](https://docs.kernel.org/6.1/gpu/drm-uapi.html)
online. The version-specific raw v3.3 authentication/master requests were
unavailable; the retained Linux v3.3 archive supplies the original code.
`drm_auth.c:49-201` implements magic issuance/consumption; `drm_stub.c:138-268`
defines reference-counted master lifetime and drop/set; `drm_drv.c:147-181`
dispatches KMS to the original CRTC handlers. libdrm 2.4.110
`nouveau/abi16.c:37-65,130-156` still drives the old channel/object ABI.
The DDX need not change releases or share Linux records with NV61.

Decision before implementation: add a private display-file seam to the
existing v3.3 device, compile the complete original authentication unit,
and dispatch KMS through the existing complete v3.3 CRTC core. A native
mapping owns a GEM reference, a VRAM pin and a TTM CPU view until checked
release. Display files block native scanout/PM/destruction until retired.
Trusted kernel nested pointers are enabled only inside this private seam;
the existing process wire retains its bounded copy rules. The read-only
Resource Kit `wrkc30_3.htm:426-436` retains OS-owned device/GART mappings;
it provides no additional NVIDIA programming contract.

Older bridge comparison: xf86-video-nv 2.1.17
`upstream/src/nv_driver.c:712-758,895-923` resolves 00f/02e aliases through
BAR0+0x1800 and then checks its full supported-chip table; it has no NV30
lower bound. The existing bound function remains the PCI/AGP requester.
Use the resolved identity for architecture selection only, retain the real
PCI identity in the v3.3 configuration, and recheck the alias at native
entry. This is the same owner transaction for both direct and bridged
devices; it does not invent an unlisted PCI alias or bypass UMA ownership.

The first whole-DDX teardown exposed two outstanding temporary allocations
from v3.3 `drm_mode_setcrtc:1859-1938`: its created mode is neither checked
for allocation failure nor destroyed after `set_config`. The retained
v6.1.100 `drm_crtc.c:776-781,900-901` checks and destroys that temporary;
the helper copies its mode into the CRTC and does not take ownership.
Apply the same lifetime correction as an explicit derived-source patch,
then test successful DDX teardown and refused allocation. The new auth
path also exposed the existing host-only `hash_long` overflow: match
v3.3 `include/linux/hash.h:60-67`'s 32-bit multiplication before shifting.
Canonical i686 behavior is unchanged.

Bridge-model follow-up: the original v3.3 `nouveau_drv.h:1641-1680`
uses `drm_device.pci_device` for physical display architecture/PLL quirks,
whereas its `nouveau_getparam:1207` exposes that field as the PCI identity.
An NV10 model behind 00f1 consequently acquired a second head incorrectly.
Keep the real ID in `pci_dev.device` and config, and supply the owner's
independently resolved GPU programming ID to the private DRM device field.
Verify that split against the actual 0x1800 alias before loading; patch
only GETPARAM's PCI_DEVICE return to use the real PCI function. The pinned
newer `dispnv04/disp.h:130-145` also uses the PCI ID in its display helpers;
it therefore supplies no missing older-bridge identity reconciliation.
Both identities remain explicit; neither PCI configuration nor
the requester-bound AGP owner is synthesized.

## Source comparison and decisions

Online research checked the [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
[DRM primary/master authentication](https://docs.kernel.org/6.1/gpu/drm-uapi.html),
[PCI support API](https://docs.kernel.org/driver-api/pci/pci.html),
[PCI power management](https://docs.kernel.org/power/pci.html),
[NV4 DMA pusher](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html),
[X.Org release index](https://xorg.freedesktop.org/archive/individual/driver/),
[Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and [libdrm release index](https://dri.freedesktop.org/libdrm/).
Raw version-specific Linux source fetches were unavailable through the web
tool. Exact version-specific comparisons use the existing pinned original
release files, whose hashes are checked by the family suites.

| Source | Behavior retained |
| --- | --- |
| Linux v6.1.100 `nvkm/engine/device/base.c:427-470` | NV35/NV36 choose NV04 instance memory and MMU, NV17 FIFO and original NV35 graphics; bridge PCI identity does not select NV40 storage. |
| Linux v6.1.100 `nvkm/subdev/instmem/nv40.c:240-257` | NV40 instance memory uses BAR2 or BAR3. The native platform needs this extra mapping only for the corresponding resolved GPU architecture. |
| Linux v6.1.100 `nvkm/engine/device/pci.c:835-847` | PCX 5300/5900/5750 identities are 00fc/00fb/00fa; retain them in config and the DDX PCI bus identity. |
| xf86-video-nouveau 1.0.1 `src/nv_driver.c:208-275,665-691` | Probe/PreInit select the chip architecture from the DRM-reported chipset. The original driver runs whole on the shared server. |
| Mesa 21.3.9 `src/gallium/drivers/nouveau/nv30/nv30_screen.c:43-48,548-571` | NV34 uses RANKINE 0697; NV35/NV36 use RANKINE 0497 regardless of bridge identity. |
| Linux v6.1.100 `nvkm/engine/gr/nv35.c:110-130` | Original class inventory for the NV35/NV36 Mesa fixture. |
| Linux v6.1.100 `nvkm/subdev/fb/ramnv1a.c:27-58`, `ramnv4e.c:27-32`, `ramnv44.c:27-32` | Integrated memory size comes from host-bridge config or PFB. These units do not prove the host physical backing reservation. |
| Linux v3.3 `nouveau_fence.c:232-267`; v6.1.100 `nouveau_fence.c:298-335` | Original bounded fence waits do not constitute a complete retained-device recovery transaction. |

Read-only Windows 98 Resource Kit `wrkc30_3.htm:426-436` assigns AGP/GART
setup and mapping to the OS. It supplies neither NVIDIA stolen-memory
backing addresses nor a reset/idle proof. No memory limit is changed.

Additional PCI capability audit before implementation: the pinned Linux
v3.3 archive's `drivers/pci/pci.c:161-180` masks the reserved low two bits
of every capability pointer before reading its header, including the first
pointer. NV61's native `config_of` masked only subsequent pointers. Match
the upstream normalization for the initial pointer too, preserving the
existing 48-step bound and actual AGP/PCIe classification. The traversal
also stops at an `0xff` capability header, as upstream does, so a later
apparent PCIe header cannot revive an inaccessible list. The online raw
PCI source requests were unavailable; the read-only pinned archive supplied
the exact comparison. This changes native PCI glue, not either donor tree.


Exact release references: [Linux v3.3 nouveau](https://github.com/torvalds/linux/tree/v3.3/drivers/gpu/drm/nouveau), [Linux v6.1.100 nouveau](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/nouveau?h=v6.1.100), [xf86-video-nouveau 1.0.1 archive](https://xorg.freedesktop.org/archive/individual/driver/xf86-video-nouveau-1.0.1.tar.bz2), and [Mesa 21.3.9 release notes/checksum](https://docs.mesa3d.org/relnotes/21.3.9.html). The Mesa checksum was verified online as `91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c`. The Linux source browsers/raw requests were unavailable; the hash-checked retained original trees supplied the cited source lines. No failed fetch is counted as a successful online source read.

## Implementation

`nv2d/nouveau61_platform.c` reads back PCI Command after its word write.
Possible DMA ownership survives a failed enable or disable. Teardown
propagates failure to disable bus mastering and quarantines the claims,
retaining the heap and uncertain backing. It cannot grant an idle proof
by clearing a software flag. PCI Status W1C bits are never replayed. An
inaccessible bound function retains possible DMA ownership even before a
write can be attempted.
Disable remains available after memory decode is withdrawn. Both DDX and
rendering-only handback refuse while possible bus-master ownership remains.

The extra RAMIN BAR now follows only the already resolved architecture;
the former 00f-series override was redundant for the production adapter,
which resolves bridge IDs before creating its engine. This is a platform
invariant clarification plus new functional coverage, not a new chipset
implementation or a claim that the earlier bridge path always failed.

The platform fixture covers NV34 PCX without a RAMIN BAR and NV40 behind
a bridge with it, actual PCI identity/capability retention, clean handback,
dropped enable/disable writes, inaccessible command reads, lost disable readback, disabled memory decode,
preserved W1C status,
verified retry, and retained claims/heap after teardown refusal. The full
DDX model adds PCX NV34/NV35/NV36/NV40 and reverse AGP-HSI NV43 through
original Linux and DDX units:
KMS, solid/copy/composite, Xv, DRI2 import/swap, VT transitions and teardown.
The Mesa fixture independently checks the three bridge IDs with the
original NV34/NV35 shader-class selection and full driver command stream.
LP64 models supplement the canonical i686 compile/link gates; they do not
replace i386/H1 execution or hardware evidence.

Round 1 changed no donor bytes, compile units, public SDK records or syscall ABI.
The source provenance update is in the existing Linux nouveau 6.1.100
`PATCHES.md`/`UPSTREAM.json`. NVIDIA.CKM continues to import one shared
server and DRM layer. The host gates check its symbol namespaces and
cross-library collisions. Sanitizer defaults retain leak detection; the
NV30 runner now honors an explicitly supplied ASAN_OPTIONS like the
v3.3 family runner does.

## Remaining admission obligations

1. NV04–NV2x still needs the production accelerated DDX lifecycle on its
   v3.3 device. The continuation supplies typed trusted display files,
   original KMS/auth/GEM handlers, mappings/events and native descriptor
   aliases. The complete DDX host composition covers EXA, DRI2, VT and
   teardown. Front publication, GL borrowing, DOS/retained-PM/IRQ/unload
   reconciliation with the existing native provider are still missing.
   That publisher retires its whole heap alias before splitting the front
   claim to fbdev; persistent DDX front views/pixmap headers must join the
   exact transfer/reacquisition rather than survive over revoked memory.
2. UMA needs chip-specific host backing address/size discovery and proof
   that the complete backing is excluded from PMM and overlaps no other
   owner, followed by registry/POST/DMA/restore lifetimes. BAR1 and a PFB
   size are not that proof. Existing integrated-device refusals remain.
3. Recovery after a hang without a mode change is absent. Current faults
   retain resources and quarantine for the boot. Clearing lost/fault flags
   or rebinding against unproved writers would violate the ownership
   contract; no such shortcut is introduced.
4. The complete-DDX requirement also remains broader than the currently
   selected linear, unrotated desktop path: native WFB/swizzled access and
   rotated CRTC shadows are refused, and production `nouveau_ddx_start`
   supplies false for GLXVBlank, PageFlip and HWCursor. This change does
   not enable or qualify those paths. The original source composition is
   complete; that fact alone does not close these runtime obligations.
5. NV61's owner-kept platform services must be reconciled individually
   against the whole-module requirement: `excluded_drm.c:101-113` still
   supplies successful hwmon/fbcon initialization no-ops and owner VGA
   hooks, with six original units excluded by `DISPLAY_OWNER`. Native
   console/VGA replacements have existing ownership contracts; complete
   NV30/NV40 monitoring/backlight/ACPI/PM publication is not demonstrated
   by the DDX models here. NV50+/DisplayPort exclusions remain chipset
   boundaries rather than a request to enable unrelated hardware.
6. Bridge resolution now admits the whole known chip table. Native entry
   rechecks the alias, while v3.3 config/requester/GETPARAM retain the real
   PCI identity and the original programming helpers use a separately
   verified GPU identity. Ten synthetic older bridge DDX models cover the
   original device's KMS/EXA/DRI2/VT/teardown paths and malformed aliases.
   The production native bridge front/GL/PM transaction still needs item 1.

The exact command/result table, exhaustive source-line statement inventory
and required outside-sandbox leak/H1/i386 reruns are in
`build/codex/nvops-report.md`. These missing implementations are independent
of sandbox restrictions. No whole-family admission or physical evidence is
claimed.

## Shared host fixture reconciliation

The broad ASan/UBSan render3d suite exposed duplicate private-global
COMDAT signatures in its two separately owned hardware fixtures.
`llvm-readelf --section-groups build/host/render3d/owner_mode_0.o` showed
`.group [g_boot]` owning `.bss.g_boot` and ASan metadata. `objcopy` localized
the symbol after compilation, but the linker still selected by the original
COMDAT signature and discarded that fixture's storage. Renaming only the
boot record exposed the same problem on `g_current`. The bridge now retains
all its ASan-instrumented globals with Clang's documented
`-fno-sanitize-address-globals-dead-stripping` before localization. This
changes linker garbage collection, preserving the independent fixture state
and all sanitizer checks. Production globals and ABI are unchanged. The
[LLVM COMDAT contract](https://llvm.org/docs/LangRef.html#comdats) and
[Clang option reference](https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-clang-fsanitize-address-globals-dead-stripping)
were checked before the corresponding corrections. Failed and corrected
runs are recorded separately in the implementation report.

With linkage corrected, ASan found a real fixture overread: the CDS bridge
copied the current eight-word `dd_lease` from a seven-word temporary. Both
bridge ends now use the existing typed `struct dd_lease`, including its
RGB565 format. No public header changes. The focused ASan/UBSan owner test
then passes all 92 owner variants and 24 allocation-failure cases.

## Host verification and ledger

The final K2 run passes all 73 groups with H1 omitted, including all nine
NV2D tests with the latest capability and DMA-fault cases. The full shared
render run has 39 passing tests and the fixture-link error above; the
corrected owner test passes separately. ABI checks pass 5,225 target/native
contracts, 126 devctl commands and 130 desk opcodes. Schema, hwreport, API
reference generation/check, ledger generation/check and all 16 ledger tests
pass. LeakSanitizer and i386/H1 execution retain the authorized sandbox
exclusions and exact lead reruns in the implementation report.

The generated ledger keeps NV04 and NV1x/NV2x OpenGL partial because UMA
ownership and accelerated DDX admission remain incomplete. The bridge
descriptor records only the modeled architectures above. All eight field
evidence records and the empty unknown-device list retain their pre-change
digests; hardware qualification is unchanged.

## Continuation host verification

The continuation's full v3.3 port/Mesa suite passes with 142 original
source pins and 93 i686 compile units. The new whole-DDX composition
passes ten direct and ten synthetic older-bridge models, with the normal
ASan/UBSan runner and an independent UBSan run. Original KMS/EXA/DRI2/VT
paths, trusted native descriptor aliases, allocation refusals and retained
mapping faults are covered. The existing nouveau DDX, kernel WGL, Mesa,
NV30 DDX/Gallium, shared xddx/presenter, focused render3d owner and DRM
suites pass. This remains host evidence for selected display paths.

The full module suite passes all 73 groups with H1 omitted. Standalone
NV2D and nouveau lock reruns pass all nine and two tests respectively
after correcting a misplaced layout assignment and a fixture result
marker. ABI checks pass the same 5,225 target/native contracts, 126 devctl
commands and 130 desk opcodes; API reference generation/check passes.

The first log-schema check correctly rejects the stale generated file.
Regeneration adds exactly the three code literals `ddx_vieux.h`,
`display_unpin` and `display_map_cleanup`; no literals are removed and
the tag/pattern/key/enum counts stay unchanged. The regenerated check,
all four hwreport tests and all 14 log-filter tests pass. Canonical DRM
and combined DDX object namespace inspection finds no duplicate external
symbols. Ledger generation/check and all 16 ledger tests pass, preserving
the exact eight field-evidence records and empty unknown-device list.

The continuation command/result table and exact outside-sandbox LSan,
H1 and i386 reruns are in `build/codex/nvops-report.md`. Sanitizer defaults
are unchanged. Production DDX front/GL/DOS/PM ownership, UMA backing,
same-mode hang recovery and the remaining DDX/platform services remain
open; the generated hardware ledger retains partial admission.

The full K2 run found the NV61-off packaging boundary: the v3.3 provider
now needs the common DDX too. NVIDIA.CKM includes that recipe for both
profiles; only `ddx/drm_linux.c`, which depends on nv61, is omitted when
the optional backend is absent. `ddx_vieux.c` supplies the old-device
transport. The production linker receives the actual prebuilt-backend
selection, and the NV04 fixture composes that same common port with the
one imported server and real versioned library exports. Its real C loader
accepts the module and refuses metadata mutations. DDX/private-libdrm
credits and four notices are common; Linux v6.1.100 credits/notices remain
conditional. The canonical NOUVEAU61_LINK setting is unchanged.

## Final native-owner continuation verification

Verification time checked with `date -Iseconds` before this record:
2026-12-03T15:26:07+01:00. This section supersedes earlier continuation
status and generated-schema counts where the source state differs.

The adopted native v3.3 path now composes the original DDX front, EXA,
borrowed Mesa GL, delegated framebuffer views, DOS return and retained
PCI/AGP power management. Both native providers expose the original KMS
cursor. Twelve DDX tests pass, including the two typed-transport cursor
error fixtures. Final original-driver runs pass for direct/synthetic
older bridges and NV30/NV40/PCX/reverse-HSI models under the normal
ASan/UBSan and independent UBSan configurations. Direct-register and VGA
callbacks abort in the complete KMS DDX fixtures; no such fallback was
needed. These GPU compositions and the production presenter/registry
fixtures remain separate host evidence, not a running-image claim.

The latest full K2 invocation completed 73 groups: 72 passed and the
NV04-only module link failed at the packaging boundary described above.
After correction, that focused script group passes (five tests, one
optional canonical comparison skipped). The fresh canonical NVIDIA.CKM
compile/link also passes with both DRM generations and the complete DDX.
No fresh zero-failure full K2 invocation is claimed for this source state.
The previous all-green full K2 records above describe earlier source states.

ABI checks pass 5,225 target/native contracts, 126 distinct DEVCTL
commands and 130 desk opcodes; API generation/check passes without a
public ABI or SDK change. The final schema generation/check passes:
15,506 to 15,509 literals, adding exactly `ddx_cursor.h`,
`display_cpu_reclaim` and `display_restore`, with no removed literals or
tag/pattern/key/enum-count changes. Four hwreport, fourteen tester-log
and sixteen ledger tests pass. Eight field-evidence records and the empty
unknown-device list preserve their exact pre-change digests. Canonical
i686 v3.3 nouveau, NV61, shared DRM and common DDX objects have no duplicate
external definitions, within or between libraries.

Automatic older-chip DDX adoption before the first GL/native-mode request,
UMA physical backing ownership, same-mode hang recovery, rotated/multihead
publication, vblank/page-flip scheduling and the six NV61 DISPLAY_OWNER
service units remain unimplemented admission items. WFB is an NV50+
boundary, as the reachability audit above records. No family tier is
promoted. Exact commands/results, primary-source lines, numbered obligation
inventory and outside-sandbox LeakSanitizer/H1/i386 reruns are in
`build/codex/nvops-report.md`. No owner decision is needed for those reruns.

The direct shared CRTC fixture also exercises pre-VT registration with a
shown cursor. Original X server 1.7.7 `xf86Cursors.c:258-280,546-587`
only programs a hide for that state; the first direct fixture incorrectly
expected a hide with the default false state. After correcting that setup,
the one-test PCI/CRTC service run passes under ASan/UBSan, including the
original initialization hide and refusal of runtime operations before VT.
The registration-scoped runtime glue was unchanged by this fixture fix.

The existing 64x64 mono/ARGB cursor fixture now follows that same
registration rule while verifying show/upload/position/reload cannot reach
hardware before VT entry and finalization returns all allocations. Its
corrected final run and the transform fixture both pass (two tests):
1,184 image matrices, 8,126,464 byte checks and 20,174 independent points.
The report records the obsolete expectation's failed run separately.


## Movable-view continuation: final host verification

Checked after `date -Iseconds`: 2026-12-03T18:27:44+01:00.
All 36 selected final checks pass, including the complete original v3.3
DDX/DRM/Mesa rotation/retained-PM composition under both sanitizer tiers,
NV30/NV40/G7x/PCX original Render, kernel-owner/frame-mapping tests,
window present/WGL, shared server/presenter/modes/DRM and 27 affected
module groups (zero failures, H1 omitted). The final window-present compile
caught a fixture host-mmap/native-ABI include-order collision; reordering
those fixture includes fixes it without modifying ABI definitions or
warning policy. Its focused rerun passes. WGL builds its dependency
without implicitly replaying the full port baseline; its rendering,
share-group, single-buffer and software-fallback assertions still pass.

The ABI oracle passes 5225 target/native layout checks with its recorded
fixed-width fallback for the sandbox-blocked i386 runtime. API-reference,
log-schema and generated-ledger checks pass; the 16 ledger tests pass.
All eight field-evidence records and the unknown-device list preserve
exact digests. The generated schema adds the `display_view_rebind` and
`mesa_cpu_views.h` code literals and removes obsolete `display_unpin`;
record/enumeration inventories stay unchanged. Actual changed kernel units
compile with the canonical freestanding i686 flags. No public SDK/ABI
record changed and no new panic path was added.

Exact commands, results, primary-source comparisons, corrected failures
and outside-sandbox LSan/H1/i386 commands are in
`build/codex/nvops-report.md`, final continuation. UMA ownership, retained
same-mode recovery, native multiple/different/rotated publication and
vblank/page-flip scheduling, plus the remaining NV61 owner services and
retained-PM/movable-view/I2C lifetimes remain incomplete. No whole-family
admission or image/hardware qualification is claimed.

## Resume: integrated owner, PCI and external encoder lifetimes

The resumed merge preserves the lane's DDX/cursor/native-front work and
the integration's serialized mode replacement, resident rows, uploads and
flip support. All eight conflict files have their source markers resolved;
the generated log schema is regenerated, and the lead retains index/merge
ownership. The report's Resume section records each decision and all
failed and corrected test commands.

The original NV61 CH7006/SiI164 encoder modules now link whole. Shared
I2C services implement explicit client/driver binding with actual callbacks,
managed-action rollback, device references, address ownership, late binding,
detach/rebind and adapter cleanup. Registered/active callbacks and retained
client platform data join the module scanner; pending registrations block
clean teardown. The v3.3 typed personality is separate. Source comparison,
version pins and exact error-unwind patches are recorded in shared-contract
section 23 and its NVIDIA continuation, the NV30 family section 30 and both
donor PATCHES/UPSTREAM records. No pristine donor byte changed.

The independent original-encoder register fixture exercises CH7006 TV modes
and SiI164 single/dual-link programming, DPMS and save/restore, silicon-ID
probe refusal/rebind, repeated clean cycles, and allocation injections at
all initializer and resource/mode allocations. These supplement the complete
original DDX/GPU composition; they do not establish physical TV/DVI output
or an external-encoder DCB end-to-end hardware result. The failed-initializer
slave fields and optional CH7006 allocations are checked through exact
compile-copy patches, without replacing successful programming paths.

NV61 PCI service fixtures cover the saved lane's conventional config,
peer, save/restore and native D-state adapters. The production retained
NV61 console PM transaction, monitor/backlight/ACPI/VGA publication and
movable NV61 CPU views remain incomplete. UMA backing ownership, same-mode
hang recovery, native multiple/different/rotated scanout publication and
original vblank/MSC/event/page-flip scheduling remain admission obligations.
No whole-family operational admission or hardware result is claimed.

The final Nouveau lock gate found an integrated mode-replacement defect:
the serialized published-mode wrapper still called the private scanout CPU
API, which production refuses while DDX display files exist. The wrapper
now reclaims publication and lets the retained DDX acquire its mappings
once through `native_set_impl`/`native_ddx_cpu`. The existing six published
mode/GL/IRQ cases exercise this boundary; the fixture now also enforces
the private-API refusal, counts the single acquisition and detects a
mutation restoring the obsolete call. The source comparison and decision
are recorded in `nouveau-ddx-port.md` under Integrated native mode replacement.

## Final round 2026-12-19: original hwmon and VGA units (host evidence)

This supersedes item 5 of the platform-service list above for hwmon and
VGA switching only. `nouveau_hwmon.c` and `nouveau_vga.c` (Linux v6.1.100)
are linked unchanged. Their former `excluded_drm.c` no-ops are gone. The
module's hwmon class core is `nouveau61/hwmon.c`, a reproduction of
`drivers/hwmon/hwmon.c`'s registration. fbcon, backlight and ACPI stay
owner-kept, for the reasons in
[the family design, section 31](../design/f7-family-nvidia-nv30.md).

Host evidence, on the worktree state of 2026-12-19, each run under
`nice -n 19`, 15-minute timeout, `NV30_JOBS=2`:

| Command | Result |
| --- | --- |
| `tests/host/test_nv30_port.py` | rc 0, 94 s |
| `tests/host/test_nv30_port.py --ubsan` | rc 0, 32 s |
| `tests/host/test_nv30_port.py --ddx-lp64` | rc 0, 101 s |
| `tests/host/test_nv30_port.py --ubsan --ddx-lp64` | rc 0, 40 s |
| `tests/host/test_nv2d.py` | rc 0, 40 s |
| `scripts/test/host_kmod_tests.sh` with 12 groups (nv2d, display names/model, `kmod-build-*`, shared-kcc, linuxdrm and kernel-compile unbind, links) | all PASS; the links group skipped its build-output case (no `build/f0` in the worktree) |

What `test_nv30_port.py` now checks on every bound model:

- NV40, NV4x, PCX-NV40 and HSI-NV43: `nouveau_hwmon_init` registers one
  hwmon device through the original `hwmon_device_register_with_info`.
  The enumeration returns `name` ("nouveau") and `update_interval`
  ("1000"), read through the original show callbacks. Short buffers,
  unknown ids and a failed page allocation are refused.
- Every allocation of the registration is failed in turn (7 points; 24 on
  NV4B/NV46). Each returns upstream's -ENOMEM, leaves no device or file
  and leaks nothing. The refusal counters match.
- NV4B and NV46 get a VBIOS thermal table in the model (BIT 'P' version 1,
  sensor calibration entries 0x01/0x10-0x13). For them `temp1_input`
  reads the calibrated 42 °C as "42000". `temp1_crit` reads "105000" (the
  `therm/temp.c` default). The extra group's `temp1_auto_point1_temp`
  reads "90000", which checks the hwmon device's driver data.
- NV3x boards skip the registration, as upstream does: their chip tables
  have no therm, volt or iccsense.
- After `nv61_unbind`, no device or file remains, no bad unregister
  happened and attributes are refused (-ENODEV).
- `DISPLAY_REPLACES` keeps the old hwmon and VGA stubs from returning, and
  `DISPLAY_SEAMS` records the `nvkm_iccsense_read_all` refusal.

`nv2d_nv61_platform_test.c` checks the bind's diagnostics. Inside the
bind's section it logs only the temperature, fan and voltage inputs and
`pwm1`; a failed read is logged with its error, then one summary line.

Not shown by these host fixtures:

- a physical sensor reading on NV4x hardware;
- the behaviour of the VGA-decode callback (not registered:
  CONFIG_VGA_ARB off);
- any backlight or ACPI service, which remain decisions.

## Final round 2026-12-19: render minor on NV04-NV2x (host evidence)

Lead decision 2 of 2026-12-19 17:29: the nv2d backend implements drm.h
`open_render` as fx-drmrender (merge `658c955e5`) did for the Linux v6.1
families, so NV04-NV2x get a capability (probe) screen and a Direct3D HAL.
Design and upstream sources:
[the family design, "fx-gpunv: render minor on the v3.3 device"](../design/f7-family-nvidia-nv04-nv20.md).
This worktree carries fx-drmrender's files byte-identical to `658c955e5`
(review r1 fixes included), so the lane builds on the integrated render
token, drm.c client table and SDK probe path.

`tests/host/test_nv2d_render.py` builds `tests/host/nv2d_render_client_test.c`
with the production `sdk/mesa/device.c`, Mesa 7.11.2 `nouveau_vieux`,
`drm/drm.c`, `nv2d/mesa_owner.c` and the Linux v3.3 nouveau port on the NV04
(RIVA TNT) and NV20 (GeForce3) register models of `nouveau_gpu_model.h`,
under ASan/UBSan/LSan (and `--ubsan`). It checks, per chip:

- a capability screen on a render client alone: Mesa reports "Mesa DRI
  nv04"/"nv20" with its own limits (NV04: max texture 1024, 2 units; NV20:
  Mesa's default 16384 because upstream `nv20_context.c` sets no
  `MaxTextureLevels`, 4 units), with no refusal, name, swap or present;
  nothing is loaded, borrowed or handed over and the close frees the file's
  channels and objects;
- the render-file permission: GETPARAM, GEM_NEW and GEM_INFO admitted;
  SETPARAM, GEM_FLINK, GEM_OPEN of the lease holder's name, the private SWAP
  and ADMISSION refused with `-EACCES`; another file's handles are absent;
  present, upload, buffers, vblank and ages answer `-EACCES`;
- a lease holder beside two render clients: the render channels and
  submissions stay out of its admission evidence (a premature check is still
  refused), its bootstrap is admitted with a render channel open, and its
  swap and present work;
- release at CLOSE, at process exit (`drm_reap`) and at the service close;
  `nv_mesa_destroy` waits for the render files;
- without a retained device `-ENODEV`, without a render node (no
  `render_device`) `-EOPNOTSUPP`, and the capability screen stays refused;
- `--hang <chip>`: a render file whose channel does not idle at its close
  answers `-EIO`; the file and the device are retained and the service is
  quarantined.

Two fixtures with the production `mesa_platform.c` cover the owner side:

- `tests/host/nvvieux_display_test.c` (in `test_nv2d.py`, the full display/fbdev
  composition): a render client opens beside the lease holder on the
  published native device, gets no lease object, reaches its file and is
  refused a present; the power suspend and the fbdev stop close it with the
  service before the port is suspended or destroyed.
- `tests/host/nv2d_mesa_lock_test.c` scenario `native_render` (in
  `test_mesa_lock.py Nouveau`): `-ENODEV` without a published device and
  nothing left reserved; render files opened in the presenter section with
  no drawable, borrow, load or provisional session; process exit closes only
  the exited process's file; the owner stop closes the last one. The mutant
  "a render file opens on an unpublished native device" fails it.

Host results of this section are in the lane report
(`build/codex/gpunv-report.md`, "Restart round"). Not shown by host
fixtures: a probe on a physical NV04-NV2x board and wined3d's HAL choice
from that probe.

## Round after the restart 2026-12-19: vblank, swap interval, UMA (host evidence)

Design: f7-family-nvidia-nv04-nv20.md ("fx-gpunv: vblank, swap interval and
UMA ownership"), f7-family-nvidia-nv30.md section 32, nouveau-ddx-port.md
("fx-gpunv: GLXVBlank and PageFlip on the DDX's own defaults").

Host evidence (all under `nice -n 19`, 900 s cap, one at a time):

- `tests/host/test_nouveau_port.py`: the v3.3 vblank core on the PCRTC model
  (`nouveau_gpu_model.h`: CRTC0/1 vblank latch, W1C, PMC bits 24/25):
  refusals (no IRQ line, bad types, the `HIGH_CRTC` field), `RELATIVE 0`,
  poll `-EAGAIN` with the absolute rewrite and `NEXTONMISS` cleared, poll 2
  `-EBUSY`, a blocking wait, the 3 s bound, the second CRTC, events (delivery,
  read, immediate, `NEXTONMISS`, release at close, `-EBUSY` space, `-ENOMEM`),
  `MODESET_CTL`, the redundant-interrupt filter, the counter wrap, cleanup
  with a leftover event.
- `tests/host/test_mesa_nouveau_wgl_kernel.py`: WGL end to end on the v3.3
  port's interrupt: interval 1 gives 4 swaps over 4 CRTC0 vblanks, interval 2
  over 8; interval 0 makes no kernel wait; the presenter busy 5 times at each
  wait is retried outside it; a stopped interrupt answers after 3 s, the frame
  is presented and `WGL_EXT_swap_control` is withdrawn.
- `tests/host/test_gallium_nv30.py`: "NV34 swap control" (no control without
  the kernel wait; the `RELATIVE 0` probe kept; interval 0 without a wait;
  interval 1 and 2 targets; a late frame and the re-based target;
  `cm_wait_swap`; an `EIO` wait reported with the frame presented; an `EBUSY`
  wait presents and withdraws control).
- `tests/host/test_linuxdrm.py`: the restart semantics on the unchanged v6.1
  `drm_wait_vblank_ioctl` (interrupt and polled modes, the absolute rewrite,
  restart 2 `-EBUSY`, `SIGNAL` `-EINVAL`), the adapter's refusals (no host
  clock `-EOPNOTSUPP`, a render file without a display server `-EACCES`,
  another process `-EACCES`) and the render-client routing on a
  `DRIVER_RENDER` module (own file `-EACCES`, the DDX master's answer, then
  the in-kernel client's, held `-EBUSY`, `EVENT` `-EINVAL` as `abi.h`
  specifies, restart 3 `-EINVAL`, `-EACCES` again after the server's close).
- `tests/host/test_nv2d.py`: the UMA size readings and the E820 proof
  (`nv2d_test.c` `uma_proof`: hole, reserved entry, reserved plus hole,
  unusable/other entries, unaligned top, past 4 GiB, RAM above 4 GiB ignored,
  no map, wrapped entry, invalid size) and the bind on an E820 model
  (`nv2d_adapter_test.c` `uma` for 01a0, 01f0, 0240, 03d0, 0531: binds on the
  hole and on a reserved entry with one `uma=owned` record; refuses with one
  `uma=refused` record for an absent or unreadable bridge, a zero PFB size,
  an E820 conflict, an unaligned top, no map, a PCI BAR in the interval and a
  cached alias; an I/O BAR does not conflict). 00a0 stays declined.

What the lead must verify on hardware (QEMU has no NVIDIA board; the boot
smoke and `acc-t23` run as usual):

1. NV04-NV2x and NV30/NV40 boards: a GL game at the default interval runs at
   the refresh rate with no tearing (Quake III Arena: `r_swapInterval 1`,
   `cg_drawFPS 1`), `r_swapInterval 0` is uncapped; no `WAIT_VBLANK` refusal
   in the log; dragging a desktop window beside a windowed GL program keeps
   both responsive (busy-presenter retries).
2. nForce/nForce2 (GeForce2/4 MX IGP) and C51/C61/C67/C68 (GeForce 6100-7150
   IGP) boards: the boot log has one `[accel] driver=nv2d uma=owned ...
   proof=top_of_memory` or `proof=e820_reserved` record whose base equals the
   end of the boot log's highest E820 RAM/ACPI entry; the 2D desktop works,
  and GL too except on NV68, which Mesa 21.3.9's `nv30_screen.c` gives no 3D
  class.
   A `uma=refused` record names the failed proof; attach the E820 map.

Ledger: `scripts/hwledger.py` texts for `display.nvidia.nv04`,
`display.nvidia.nv1x-nv2x`, `display.nvidia.nv3x-nv4x` and
`display.nvidia.nforce-igp-nv4x` (2D now `partial`, owned only with the E820
proof; GL and Direct3D stay `absent`, no IGP 3D path host-tested) and
`config/hardware-support.json` regenerated; `hwledger.py check` and
`tests/host/test_hwledger.py` pass. The vmwgfx owner fixture
(`tests/host/vmwgfx_owner_test.c`) links the shared `linuxdrm/adapter.c`
without the layer and got the new `linuxdrm_wait_vblank` seam as a
must-not-be-called stub.

## Round A6 2026-12-20: retained Stand by of the 6.1 port (host evidence)

Design: f7-family-nvidia-nv30.md section 33, nouveau-ddx-port.md ("fx-nvops
round A6: the 6.1 DDX across Stand by").

Host evidence (all under `nice -n 19`, 900 s cap, one at a time; commands
and exit codes in the lane report):

- `tests/host/test_nv30_port.py` (the unchanged 6.1.100 module on the GPU
  model; the model now has a PCI PM capability, decodes nothing in D3hot and
  resets at D3hot -> D0): `test_power` on NV40, NV34, NV46 (the NV44 PCIE
  GART of the IGPs), the C61 IGP identity (`nv4c_chipset`; its VBIOS from
  the platform shadow, since `shadowrom.c:51` skips PROM on chipsets 0x4c
  and later), PCX-NV36, HSI-NV43, NV49 and NV4A: the hold
  (a wrong view count refused, client mappings revoked), `nv61_suspend` to
  D3hot through `power_ready` (asked once, the device held, bus mastering
  off), every module entry refused in sleep, Stand by taking VRAM, instance
  memory, engine registers and CRTC timing, `nv61_resume` (D0, the command
  register restored, the dispatch resumed), the kernel fence and a 3D clear
  after resume, a client's VRAM object evicted at suspend and back intact;
  a refused proof (nouveau resumed in D0, `-EBUSY`, nothing lost); a
  function without a PM capability (D0 kept, `power_ready` asked without a
  PMCSR write). `test_power_fault` (own process): the function stuck in
  D3hot after the D0 write, `nv61_resume` `-EIO`, every entry `-EIO`, the
  owner's quarantine, no BAR access in D3hot, backing retained. Seven
  `PM_MUTANTS` (dispatch not resumed, a refused proof taken for a sleep, no
  D0-sleep path without a PM capability, engine work in sleep, resume
  without D0, D3hot without the proof, a failed resume left in service)
  each fail on their named check.
- `test_nv30_port.py --ddx`, `--ddx-lp64` (and `--ubsan` variants):
  `ddx_power_chip` on NV40, NV34, PCX-NV36, HSI-NV43, NV4A through the whole
  xf86-video-nouveau 1.0.1 DDX: LeaveVT, the hold with the DDX's own view
  count, Stand by with the context lost, nouveau's resume forcing the CRTC
  mode (CR01/CR28 checked), EnterVT on the same pinned front at the same
  offset, `PCRTC_START` on it, a full repaint and the cursor; then a mode
  change to 800x600x16 and a second cycle.
- `tests/host/test_nv2d.py`: `nv2d_nv61_platform_test.c` `NV61_DDX_POWER`
  (`cycle`: not this owner's cycle, client/flipped refusals, the module's
  refusal undone, Suspend and Stand by cycles with hold retries, a cycle
  after a mode change; `resume_fail`; `restore_fail`; `moved`) and 15
  `NV61_POWER_MUTANTS`. `nv2d_adapter_test.c` `power_op`: the display
  driver's power op asks the 6.1 module only when the 6.1 port is the
  board's port, and falls back to the firmware's video state only on its
  positive "not this module" answer; `0`, `-EBUSY` and `-EIO` stand.
- `tests/host/test_display_modes.py` (`display_test.c`): fbdev's power
  transaction withdraws and republishes the accelerator's front, a
  publication outside it is refused, and every power resume advances the
  video-cache epoch (a failed resume too).
- `tests/host/test_linuxdrm.py` (`linuxdrm_round3_test.c`): the dispatch
  suspend: a line raised while suspended is not handled, interrupts flow
  after the resume; a queued threaded handler refuses the suspend.
- `tests/host/test_nv30_port.py` `nv61_pci_test.c`: the PCI core's D3hot
  preconditions before the proof, a PMCSR write fault after it.

What the lead must verify on hardware (QEMU has no NVIDIA board): on an
NV34/NV43 desktop and a C51/C61 board, Start > Shut Down > Stand by with
the desktop showing, resume: the desktop comes back in the same mode
without a mode set (no flicker through text mode), the log has
`[3d] nouveau61 power phase=suspend result=0` and `phase=resume result=0`;
with a GL program open the log shows `power refused=-16 reason=client`
and the stop path (the program's device is lost); after resume a GL game
starts and renders.
