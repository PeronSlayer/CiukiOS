# fx-nvvieux implementation research (2026-11-26)

The current directive supersedes the historical software-only policy below.
Admission must be automatic after a functional channel/fence/triangle check on
this machine; a tester or physical board is not an approval prerequisite.
An incomplete functional check must not be represented as completed admission.

The bound-PCI continuation supplies actual configuration access, capability
traversal, header/PCIe/PCI-X save and verified restore, decode/master control
and native D0/D3hot transitions. BARs precede command/decode on restore;
status W1C bits are never replayed as part of command writes. Peer handles
are read-only and scoped to the port lifetime. D3 and failed configuration
block register/VRAM I/O and work/IRQ dispatch. Research and exclusions are in
[the validation record](../validation/fx-nvvieux.md#round-10-continuation-bound-configuration-and-pm-services).
These services support the original retained-device suspend/resume
transaction. The monitoring continuation adds the complete
original external I2C drivers, device-bound attribute lifetimes and bounded
read-only copies of real sensor/PM/platform attributes. Platform ACPI/APM
power-source and backlight facts come from the existing kernel services
through versioned K2 exports. Original PM power notifications are delivered
synchronously under the retained device reservation; no NV40/NV50 backlight
backend or second firmware owner is selected. Retained-device sleep/resume
now invokes the original PCI callbacks, with checked native BO/CPU-map,
AGP, IRQ and exclusive resume-POST lifetimes. The native console retains
the device and publishes a fresh framebuffer generation after restore.
Complete implementation and host coverage are recorded in
[the retained PM continuation](../validation/fx-nvvieux.md#retained-pm-transaction-implementation).

**Lane status (2026-11-27, Round 10 completion).** The NV04-NV2x port is
whole: the original v3.3 units build in NVIDIA.CKM (91 compile units, 141
pinned original files), including the generic MXM unit and the two ACPI
services of the original LVDS detection (`nouveau_acpi_edid` over the
kernel's cached LCD `_DDC` copy, `acpi_lid_open` over the cached ACPI lid
fact; `nouveau_connector.c` alone builds with `CONFIG_ACPI`/`CONFIG_ACPI_BUTTON`).
Remaining Linux exclusions are design or chipset boundaries: Linux fbcon
(the native console owns that lifetime), NV30+/NV50+ engines and VM,
nouveau_acpi.c's hybrid-graphics `_DSM`/switcheroo/`_ROM` paths, the
NV40/NV50-only backlight backend, debugfs and 32-bit compat ioctls. Paragraphs
below that call the port incomplete describe earlier rounds. Evidence and
limits: [Round 10 completion](../validation/fx-nvvieux.md#round-10-completion-verification-mxm-and-lvds-acpi-services-2026-11-27).

Primary sources checked before implementation:

- [Linux v3.3 nouveau](https://github.com/torvalds/linux/tree/v3.3/drivers/gpu/drm/nouveau),
  read from the pinned local linux-3.3 tree (archive/hash in
  `third_party/linux-nouveau-3.3/UPSTREAM.json`; web file fetch unavailable).
  `nouveau_bios.c:6375-6503` parses ROM, determines whether the adapter is
  POSTed, and executes initialization tables only when required. The prior
  no-op BIOS and unknown-clock stubs omit this behavior. Port the original
  parser/interpreter and clock code rather than assume firmware initialization.
- [Mesa 7.11.2 release archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
  and [libdrm release archive](https://dri.freedesktop.org/libdrm/): retain the
  existing nouveau_vieux / libdrm 0.6 API pairing and shared Mesa core.
- [envytools DMA pusher](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html):
  GET/PUT, old jump and NV1A+ call/return, DMA_PUSHER fault semantics.
- [envytools puller](https://envytools.readthedocs.io/en/latest/hw/fifo/puller.html):
  software-object CACHE_ERROR is normal on these chips; it must continue to
  reach nouveau's software-method handlers, not be quarantined indiscriminately.
- Windows 98 Resource Kit, read-only `wrkc12_1.htm:22` and
  `wrkc30_3.htm:426-436`: applications use the adapter's functionality through
  the API; the OS owns AGP initialization and memory mapping. No RAM limit or
  GART ownership inference is changed here.

The existing host model counts draw methods but implements only M2MF and 2D
copies in the earlier evidence. Round 3 adds a bounded, explicit untextured
Gouraud triangle rasterizer and the private shared native/PE
`cm_nouveau_admission_triangle` component. The checker requires changed
interior pixels for two colours, unchanged exterior pixels, actual Mesa
submission and no SWRAST fallback; dropped draws must fail. Gouraud and
scissor checks exercise model interpolation and clipping independently.
Round 4 wires the client check into the shared native/PE device adapter: a
new device renders with a disposable nonshared GL context before an application
context is returned. Its failure is sticky on that device and WGL closes it
and selects software. Shared contexts reuse the device result. Small drawables
(1..15 pixels in either dimension) require two successive colours from a
covering triangle; larger drawables also require exterior preservation.
Round 5 removes the separate probe prerequisite. The existing DRM-specific
admission callback permits a provisional, lease/generation-bound first OPEN;
the native feature callback remains unqualified until the rendered result.
The private `CM_NOUVEAU_ADMISSION` record follows disposable-context/screen
cleanup. The kernel requires BO reads, submissions and exactly the original
kernel/server channels before accepting success; PRESENT stays blocked until
then. Failed results reject further controls and presentations; CLOSE remains
available. Initialization/check/marker failure disables attempts for the boot.
The existing `display_attempt_session` policy, key `3d-nvvieux`, runs in a
bounded background VFS scope before initialization and finishes only after
successful admission and clean teardown. An owner stop defers disk completion
to the desktop notification outside the presenter. The copy probe remains a
diagnostic and cannot qualify 3D. No public ABI or upstream source changes.
The private K2 hooks `nv2d_mesa_unload_ready` / `nv2d_mesa_fini` now refuse
live/attached/retained state and release the sub-owner MMIO cookie only after
proved clean teardown. Round 9 packages them in NVIDIA.CKM and makes the
complete idle proof a display-class stop veto before provider slots clear.
The implementation report records verification and the lead's remaining
integration and outside-sandbox coverage checks.

The next Round 10 continuation links original CH7006/SIL164 encoder drivers
and a device-scoped v3.3 I2C registry (driver ID match, probe/refusal, explicit
client ownership, detach/rebind and adapter removal). The v3.3 and v6.1
personalities retain separate typed records; no Linux object crosses that
boundary. Eight explicit source patches check KMS property/ID/gamma/cursor
allocation results and unwind failed output construction. Original vendored
bytes remain pinned; derived compile copies and every adaptation are listed
in `third_party/linux-nouveau-3.3/PATCHES.md`. The owner reservations and
original VGA BO also leave before TTM teardown after a failed load. This
adds no native modeset/console or PM-publication claim.

The native scanout continuation supplies a private owned mode transaction
in `mesa/scanout.c`: original connector mode probing and encoder/CRTC
routing, linear 16/32-bit framebuffer BOs, pinned double buffers, original
queued flips drained through checked original fences, and saved-register
restoration with scanout-address readback. Client rendering and native
scanout leases exclude each other. Failed restoration or uncertain flip
completion disables DMA and retains both old and candidate backing.
Explicit synthetic DCB3.0 connector/encoder tables exercise head-1 routing
on dual-head models, alongside the original pre-DCB fallback. All vendor
bytes remain pinned. A ninth patch checks adjusted-mode allocation; the
existing display patch also corrects flip-failure pin ownership. A forced
private ROM accessor header preserves x86 unaligned little-endian loads
without disabling sanitizer checks. The common recipe is now 80 units
(70 original and ten adapters).

The next continuation builds a private `display_mode_provider` with
prepare/begin/set/write/lfb/publish/end/complete and a separate quiesced
access grant. Its begin requires the exact previous fbdev generation to
be idle-proven and revoked, and the 2D engine stopped. BAR0 stays held;
the old framebuffer/tail claims leave before original BIOS init. A new
optional heap callback establishes tail/heap only after successful BIOS
initialization and whole-BAR1 return, before original PM/VRAM/TTM device
initialization. Separate low/upper registry guards cover all owner
reservations outside the heap up to the retained tail, through original
unload and heap retirement. The existing render path keeps its
live-framebuffer proof.

Publication detaches both temporary BO CPU maps after an original fence
drain, revokes the whole temporary heap alias, then atomically partitions
the idle-proven registry claim into retained left/front/right claims with
fresh generations. Only retained sides are remapped. An exact stopped
access offer passes the page-aligned front to fbdev; no unrelated BO
backing is freed. End accepts either an unconsumed offer or a fresh fbdev
generation already revoked by its admitted change, reacquires the exact
front, restores its VA and both original BO maps, then proves output
restoration before freeing BOs/heap/DMA backing. An active/uncertain fbdev
claim refuses reacquisition and retains backing. Destroy also refuses
while the external framebuffer lease owns the detached CPU mapping.

The provider is advertised in `nv2d_driver` after the shared native display/GL
lifetime and actual core/display.c + fbdev transaction fixtures were added.
The original KMS instance and server channel survive each GL client; a
borrow creates independent DRI2 names/buffers and a client file, names the
exact pinned front only in the server, and drains before releasing it.
Native creation defers drawable allocations so unused desktop-sized GL
buffers cannot exhaust a small card before its scanout is created. Rendered
admission remains client-bound and requires fresh submissions/readbacks for
each borrow. Set/flip/CPU-map reclaim/restore/destroy refuse a live borrow.
The native synchronous presenter supplies sync/stop and an idle-only CPU
ready proof while CPU 2D drawing uses fbdev. Stop closes the borrowed GL
client before fbdev revokes its alias; end then restores/unloads the device.
The allocation's DMA-pin generation remains independent of the framebuffer
and is used for unpin. The routed IRQ worker takes the owner reservation
and presenter even without a GL consumer; transient contention keeps the
line masked and retries after releasing the shared DRM reservation.
Native begin/end share that existing synchronous task-reentrant reservation
through a versioned module import, so detach cannot race entry to the
shared IRQ service. The fallback guard also stamps the current published
framebuffer generation when 2D activation is refused; this preserves IRQ
and CPU synchronization without granting rendered admission.

Delegated display leases consider the provider before the unchanged-layout
shortcut: firmware-to-KMS adoption and return are ownership changes even
with identical geometry. Ordinary desktop no-ops and delegated requests
without a provider keep the existing behavior. RGB555 inventory entries
refuse the current RGB565-only native 16-bit output.

The next Round 10 continuation adds ordinary-render console adoption before
OPEN, through display_render3d_adopt. It drains old metadata services after
framebuffer revocation and uses the same deferred pre-heap POST transaction.
Every published framebuffer, including a changed native pitch, has fresh
generation/claims; old drawable and present tokens cannot be retagged.
Failed software preflight leaves the old service/framebuffer intact. OPEN
always borrows the native device and cannot load under the firmware owner's
claims. The diagnostic uses a native borrow as well. Mode, DOS, sleep and
module hand-back retire the native console through checked original restore.
Packed DOS tuples opt into the existing native provider route with original
probed timings, bounded write/LFB and mode-switch/console lifetimes. Indexed
and legacy VGA modes retain firmware routing.

The earlier cold console suspend/recreate is superseded for this provider
by retained-device PCI PM. Suspend closes GL borrowers, revokes fbdev/CPU
aliases, stages bounded VRAM backups, runs original eviction and engine
save, drains routed IRQ, disables PCI DMA/decode, unbinds requester AGP
without freeing pages, and retires all BAR1 claims. Resume restores PCI,
runs original POST under exclusive whole-BAR1 authority, obtains fresh
heap/guard authority at the retained VA, restores VRAM/maps/AGP and original
engines/modes, rearms IRQ, then publishes a fresh console generation. An
early allocation refusal republishes the retained front with fresh grants;
late uncertainty disables DMA and retains the device/backing. Because
upstream saves its display graph after BIOS init, an initially unposted or
force-POSTed device requests mediated firmware restoration on clean return;
its post-POST graph cannot prove the previous firmware framebuffer.

Round 2 adds five unmodified PM units (`nouveau_pm`, `nouveau_volt`,
`nouveau_perf`, `nouveau_temp`, `nv04_pm`), including boot clock discovery and
original teardown. The monitoring continuation also builds the complete
W83L785TS, W83781D, ADT7475-family (ADT7473), F75375S-family (F75375) and
LM90-family (LM99) drivers plus VID helpers. Module requests resolve original
I2C ID aliases. Original detection precedes programming a candidate monitor;
original show callbacks publish millidegrees/voltage/fan units through a
private read-only attribute-copy seam. Failed reads preserve the prior cache
and return an error; partial groups, failed probe, unbind and device removal
retire all callbacks. This is not a Linux sysfs filesystem. The host CPU's
regulator is not inferred from a GPU sensor's VID inputs. The
private `nv_mesa_io.rom_copy` service accepts at most `NV_PROM_SIZE` bytes and
restores all ROM ownership in its platform callback. `bios_fb_map`/`unmap`
requires an exclusive full BAR1 lease before TTM/scanout ownership, including
all pages the unmodified interpreter can access. Missing leases fail
initialization even when the original interpreter swallowed a script error.
At Round 2 the VBE/nv2d owner did not implement these two platform services.
Round 10 supplies shared ROM/aperture borrowers, but native pre-scanout
ownership is still required before destructive POST. Host evidence covers
original PCI-ROM fallback and INIT_COMPUTE_MEM. `nv_mesa_unload_ready()` refuses
while a port instance or quarantined backing exists; K2 must combine that
answer with provider-entry draining and owner-lease release.

Round 6 compiles the original v3.3 TTM AGP backend through `agp_ttm.c`
and the shared `linuxdrm_agp` bridge in `agp.c` (55 kernel units, 103 pinned
source hashes). The owner supplies a complete requester-bound operation group
and CPU aperture map/unmap callbacks in the private `nv_mesa_io`; missing
services retain PCI GART fallback. Two listed wrappers fix per-bind allocation
overwrite and bound-record destruction. A failed unbind quarantines and keeps
real backing/bridge ownership while acknowledging TTM's logical transition to
avoid its upstream BUG_ON. Host tests exercise original NV18 AGP initialization,
TTM rebind/destroy/failure paths, mapping bounds and fault retention. Production
requester/aperture binding remains a shared-platform interface; no AGP hardware
or AGP-rendered triangle evidence is claimed.

Round 7 implements production requester binding in the existing shared AGP
adapter, independent of the v6.1 active-device singleton. The v3.3 owner
installs this group with freeable WC/UC aperture mappings; original Linux
selects AGP when its bridge initialization succeeds and PCI GART otherwise.
The singleton rejects another requester. Void free/release errors remain
sticky and cause DMA disable, quarantine and unload refusal; the TTM wrappers
stop before any subsequent allocation/destruction. Host evidence now includes
coherent MAP_SHARED aliases of GATT-bound pages, Mesa-rendered/read-back
triangles on ten chipsets, followed by hangs or bus faults with retained
bridge/backing. This is modeled AGP evidence; physical chipset/GATT/output
validation remains lead-owned. ROM/whole-BAR1, v3.3 KMS/output/IRQ/console/PM
services and NVIDIA.CKM integration remain incomplete.

Round 8 supplies `nv2d/rom.c`: the presenter's bound NVIDIA function borrows
its already assigned/measured expansion-ROM aperture exclusively, copies a
bounded complete PCIR image chain through a temporary UC mapping, restores
and reads back the exact decode register, then unmaps/quiesces/releases.
Command/status are untouched; live BAR sizing/relocation is forbidden.
Decode or ownership-cleanup uncertainty disables DMA, quarantines the port,
retains the claim/module and refuses further sources/admission for the boot.
The existing nv2d platform installs this callback. Unassigned ROM resources
and proven primary-shadow ownership still need the shared PCI owner; original
PRAMIN/PROM fallback remains available on clean refusals. Host coverage includes
the actual borrower on config/resource fixtures, presenter policy, and original
nouveau PCIROM-owner faults on ten chipsets. The whole-BAR1 BIOS lease, KMS/
output/IRQ/console/PM services and whole-family K2 packaging remain incomplete.


Round 9 (2026-11-27) integrates the K2 head. NVIDIA.CKM contains every
current v3.3 family source, the 55-unit original nouveau/TTM/DRM object,
ROM borrower and owner/platform glue. No v3.3 owner source remains built in.
The optional nv61 operations table is preserved; NOUVEAU61_LINK stays false.
The NV04-NV2x session leaf is declared as a 3D attempt in both provider and
manifest metadata. All v3.3 references are strong in freestanding builds.
The shared requester AGP bind/unbind imports are versioned kernel exports;
its acquired holder participates in the existing platform retained-pointer
scanner. A failed release remains counted and cannot be cleared by unbind.

K2 drains entries, stops the engines and detaches render3d/X clients before
calling the kernel-private provider operation `unbind_ready`. NV04-NV2x
uses `nv2d_mesa_unload_ready`: busy/pending/failed sessions, ROM uncertainty,
retained AGP/maps/pages/pins, Linux backing and attached clients veto the
stop and keep the binding quarantined. Only clean exit releases the cookie
and pinned 2D windows. The operation changes the generated module layout
version; public SDK and syscall ABI are unchanged.

This closes packaging and the v3.3 sub-owner lifetime boundary, not the
remaining shared ROM assignment/primary-shadow proof, exclusive whole-BAR1
BIOS lease, v3.3 KMS/output/console bridge, routed IRQ and PM publication.
The current shared KMS core uses v6.1.100 records and cannot accept a v3.3
drm_device by a cast. The full port remains incomplete; host chip models
are not physical-output evidence. See the Round 9 report and validation.


Round 10 KMS continuation (2026-11-27) builds the original NV04-NV2x
output/display units with their matching v3.3 KMS core/helpers. The combined
port is now 75 units (67 original plus eight adapters), with 126 pinned
upstream files. The private personality supplies connector generations,
reference-counted actual-IRQ vblank, mode timing and copy-checked events.
The output-query seam probes original connectors and copies their mode fields
into the existing shared platform record formats; it transfers no Linux object.
Narrow core adapters repair stale mode IDs at EDID teardown and the
no-event page-flip failure dereference while keeping upstream bytes unchanged;
the event destructor is called with its actual type. The production-object
fixture covers these lifetimes and failures; the existing ten GPU models run
with original CRTCs and display save/restore. This does not complete native
mode-provider/console ownership, the pre-scanout POST transaction or PM
publication. External I2C encoder drivers also remain absent. Exact changes,
sources and verification limits are in docs/validation/fx-nvvieux.md and the
Round 10 continuation report. No board/tester gate is introduced.

---

## Round 10: shared ROM, aperture and private IRQ services (2026-11-27)

The family ROM wrapper now imports `pci_rom_copy`/`pci_rom_idle`; the
transaction lives in the kernel shared PCI owner. Unassigned ROM BARs use a
hole inside all existing parent memory windows, excluding E820 regions,
other PCI resources, sibling bridge windows and live registry claims. The
owner temporarily enables parent MEMORY forwarding using 16-bit command
writes, restores the exact ROM BAR and bridge commands, and quarantines a
failed restoration. Closed/unassigned parent memory windows are refused;
this borrower does not relocate another device's resources. A complete PCI
census is required for allocation and unique-primary proofs.

The C0000h shadow fallback requires the bound function, matching boot
framebuffer BAR, one VGA IO decoder, VGA forwarding through each parent and
matching PCIR vendor/device in every image. It is a bounded owned mapping,
not a generic physical-memory fallback. The existing PRAMIN/PROM BIOS sources
and original source-selection policy remain unchanged.

`pci_bios_aperture_map`/`unmap` lend the complete measured BAR1 with every
page mapped before returning; overlap with firmware/live scanout, heap or
instance-tail claims refuses the borrow. Cleanup errors retain/quarantine
the lease and prevent module unload. The production BIOS callbacks use this
service, but nv2d still creates its scanout and tail before nouveau loads.
The KMS lifecycle must move destructive POST before those claims; the
shared service alone does not complete that integration.

`linuxdrm_kernel_irq_personality_bind` uses the existing DRI1 display route
and slot. The bounded hard half masks the device and defers the original
v3.3 handler to the presenter reservation. Poll/wait progress remains
available while that reservation is occupied. Removal masks the sources,
cancels queued work, synchronously detaches/drains and only then clears the
callbacks. Refused detach or failed service retains the callback/backing and
vetoes unload; the existing K2 linuxdrm scanner counts the private callbacks
and context. No v6.1 device pointer or mode object is cast into v3.3.

(Round 10 first pass; completed later, see the lane status above.)
The whole port remained incomplete: the original v3.3 display units, mode
objects/EDID/properties/vblank/page-flip/console bridge and PM/sensor/backlight
publication still have to be integrated. These are this lane's remaining
work; the former shared-service lanes have closed. NOUVEAU61_LINK and the
NV30+ DDX source lists are unchanged. Exact host evidence and limits are in
the Round 10 report and `docs/validation/fx-nvvieux.md`.

# F7 NVIDIA NV04–NV20: historical software-only admission (superseded)

Date: 2026-10-28. Applies to f7-26, all its lead notes, D-F1–D-F7 and the
owner's explicit software-only exception.

**Update 2026-11-20 (fx-gap61 G5, [fx-mesanv](../validation/fx-mesanv.md)):**
the client half of the complete port (Mesa 7.11.2 nouveau_vieux and libdrm
2.4.33 libdrm_nouveau on the shared Mesa core) exists and is proven on the
host against a Linux v3.3 nouveau DRM stand-in. The kernel nouveau DRM port
is not started, so the software-only admission below stays in force.

**Update 2026-11-20 05:00 (fx-mesanv stage 2):** by the owner's decision of
2026-11-20 01:32 the unchanged Linux v3.3 nouveau DRM units of the 3D path
(with TTM and the GEM core) now run on this owner, including the NV04
software methods and the NV04/NV1x context switches this record found
missing (they come with `nv04_graph.c`/`nv10_graph.c`); see
[fx-mesanv](../validation/fx-mesanv.md). The descriptor names a DRM-only
backend admitted only after a hardware probe; until a board passes it the
software-only admission below still holds in practice.

**Decision: software 3D only.** The descriptor is `R3D_SOFTWARE_ONLY`, with
no backend provider. A complete source-backed PIO 3D/context lifecycle on
the existing owner has not been established. This is an implementation
limit, not a claim that the chips lack 3D or that PIO is impossible. NV03
Riva 128 stays on its separate software path.

The incomplete initial draft's working encoder, fake-engine qualification,
precision measurements and positive boot probes were unsupported. This
record supersedes those assertions. Its speculative object constants,
transport-arming flags and weak activation hooks are removed.

## Primary sources

Read-only roots supplied by the lead:

- `L`: `/home/peronslayer/Desktop/CiukiOS/build/downloads/f7-sources/linux-6.1-drm/drivers/gpu/drm/nouveau/`.
  Linux v6.1, checkout `830b3c68c1fb1e9176028d02ef86f3cf76aa2476`.
  [Pinned upstream tree](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/nouveau).
- `M`: `/home/peronslayer/Desktop/CiukiOS/build/downloads/f7-sources/mesa-7.11.2/Mesa-7.11.2/src/mesa/drivers/dri/nouveau/`.
  Mesa 7.11.2 nouveau_vieux, from the
  [primary release archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2).
- `X`: the integrated X.Org port in `src/kernel/drivers/video/nv2d/`,
  pin `0b6619fec39fada995646fb95bb25e72d3c9a491`;
  [nv_hw.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_hw.c).
  `hardware.c:nv2d_setup`, `engine.c:nv2d_emit/nv2d_idle` and `pio_table.h`
  establish the existing 2D owner, not a 3D initialization recipe.

The Mesa release index was also checked online. The v6.1 raw GitHub fetch
was unavailable to the web tool; code evidence uses the pinned local tree.
No new downloads or unpinned envytools source are used; Mesa already contains
generated rnndb headers. The earlier draft's linux-6.1-nouveau and envytools
hashes are not relied on. Every cited source file is hashed below.

The vendor pack was inspected read-only, including the ForceWare 81.98
installer Readme: supported products, component inventory and installation
instructions, not a PFIFO/PGRAPH programming specification. It also contains
binary control-panel help. No vendor files are copied or redistributed.
Windows 98 Resource Kit `wrkc30_3.htm:426-436` describes OS-owned AGP/GART
setup and capability/heap publication, not ownership inferred from a mapped
aperture. No GART mapping, RAM reservation or memory limit changes here.

## Exact candidates in the 2D table

Vendor `10de`. These are literal IDs in `nv2d/matches.h`, not inclusive
ranges. None receives hardware 3D admission.

| Generation / candidate boards | PCI IDs | Mesa class selection source |
| --- | --- | --- |
| NV04/NV05 TNT, TNT2, M64, Vanta | 0020, 0028, 0029, 002a, 002c, 002d | `M/nv04_context.c:204-215` |
| NV10 GeForce 256 | 0100, 0101, 0103 | `M/nv10_context.c:459-469` |
| NV11 GeForce2 MX | 0110, 0111, 0112, 0113 | same |
| NV15 GeForce2 GTS/Pro/Ti/Ultra | 0150, 0151, 0152, 0153 | same; Mesa selects NV11 class by chipset comparison |
| NV17 GeForce4 MX | 0170, 0171, 0172, 0173, 0174, 0175, 0176, 0177, 0178, 0179, 017a, 017c, 017d | same, NV17 class |
| NV18 GeForce4 MX | 0181, 0182, 0183, 0185, 0186, 0187, 0188, 018a, 018b, 018c, 018d | same, NV17 class |
| NV20 GeForce3 | 0200, 0201, 0202, 0203 | `M/nv20_context.c:472-478` |
| NV25 GeForce4 Ti | 0250, 0251, 0253, 0258, 0259, 025b | same, NV25 class |
| NV28 GeForce4 Ti | 0280, 0281, 0282, 0286, 0288, 0289, 028c | same, NV25 class |

UMA IDs 00a0/01a0/01f0 and the broader table's NV3x/NV4x/bridge devices
retain their existing 2D rules and software 3D. The table has 168 IDs.
Family-wide potential metadata (4 units, 4096 texture size) covers that
broader table; it is never an application capability for these chips.

## Observed features versus exposed capabilities

These are source observations, not implemented hardware capabilities.

| Feature | NV04 | NV10–NV18 | NV20/NV25/NV28 |
| --- | --- | --- | --- |
| Triangle/vertices | CPU T&L, screen x/y/z, reciprocal W, packed diffuse/specular, two UV pairs; eight 40-byte slots (`M/nv04_3d.xml.h:681-719`, `M/nv04_render.c:120-165`) | Array/immediate vertices, ring BEGIN/END (`M/nv10_render.c:156-167`) | Array/immediate vertices, ring BEGIN/END (`M/nv20_render.c:179-216`) |
| Texture units | 2 (`M/nv04_driver.h:38`) | 2 (`M/nv10_driver.h:35`) | 4 (`M/nv20_driver.h:35`) |
| Texture formats | Packed RGB(A), including RGB565 and ARGB8888 (`M/nv04_3d.xml.h:393-401`) | Luminance/intensity, packed RGB(A), DXT (`M/nv10_3d.xml.h:862-878`) | Same plus rectangle/depth formats (`M/nv20_3d.xml.h:1238-1262`) |
| Maximum texture | 1024, 11 levels (`M/nv04_context.c:191`) | 2048, 12 levels (`M/nv10_context.c:445`) | No explicit MaxTextureLevels assignment at `M/nv20_context.c:458-464`; no maximum inferred from that file |
| Target/depth/stencil | RGB565 / ARGB8888 surfaces, packed depth/stencil controls (`M/nv04_3d.xml.h:95-112,619-670`) | RGB565 / ARGB8888, Z16 / Z24S8 (`M/nv10_3d.xml.h:127-137`) | RGB565 / ARGB8888, Z16 / Z24S8 (`M/nv20_3d.xml.h:129-139`) |
| Blend/alpha/depth/shade/fog | `M/nv04_state_raster.c:100-200,257-328` | `M/nv10_state_raster.c:35-178`; context defaults | `M/nv20_context.c:249-306,365-366`; defaults |
| Multitexture/mips | Two-stage filters/combiners (`M/nv04_3d.xml.h:422-447`) | Two-stage filters/register combiners (`M/nv10_3d.xml.h:921-941`) | Four-unit filters/combiners (`M/nv20_3d.xml.h:1318-1354,1979-1981`) |

**Exposed hardware features: none.** All formats, texture units, filtering,
blending, alpha, depth/stencil, fog and perspective use existing software
semantics. No new swizzle, IEEE conversion, depth packing or guessed combiner
encoding is retained in production.

## Transport/context evidence and the blocking gap

1. `M/nouveau_context.c:131-141` allocates a hardware channel and fails if
   allocation fails. Graphics objects are allocated on it in
   `nv04_context.c:204-215`, `nv10_context.c:459-469` and
   `nv20_context.c:472-478`. Initialization binds notifier, VRAM and GART
   objects (`nv04_context.c:118-135`, `nv10_context.c:205-214`,
   `nv20_context.c:104-117`). Even immediate vertices use the ring; they do
   not bypass this channel/object lifecycle.
2. Linux v6.1 FIFO class lists expose DMA channel constructors, not a PIO
   3D channel constructor: `L/nvkm/engine/fifo/nv04.c:380-392`,
   `nv10.c:42-54`, `nv17.c:79-92`. NV20/NV25 also select that FIFO
   (`L/nvkm/engine/device/base.c:271-310`).
   `L/nvkm/engine/fifo/dmanv04.c:165-225` requires a push buffer and sets
   RAMFC GET/PUT/fetch state; its object constructor installs RAMHT entries
   (`:47-69`). No equivalent complete PIO 3D constructor is established here.
3. NV04 requires software-emulated binding and surface clipping, not only
   object handles (`L/nvkm/engine/gr/nv04.c:399-445,523-556`). Its interrupt
   path processes trapped methods/context switches and restarts the graph
   FIFO (`:1272-1328`). Allocating the object (`:1043-1060`) alone does not
   supply this. CiukiOS's 2D owner has no equivalent implementation. Guessed
   prefilled instance words cannot replace it.
4. NV10 has hidden vertex-buffer state that Linux explicitly restores
   through FIFO injection because MMIO cannot restore it
   (`L/nvkm/engine/gr/nv10.c:814-906`), plus register/pipe save/restore
   (`:909-939`) and initialized channel pipe state (`:1001-1045`). NV17
   adds context. Rebinding subchannels and 2D pitch does not establish this.
5. NV20 allocates a 0x37f0-byte instance context and registers it in a
   PGRAPH channel table (`L/nvkm/engine/gr/nv20.c:17-26,75-100,220-237`).
   NV25 uses a distinct 0x3724-byte layout (`L/nvkm/engine/gr/nv25.c:21-42`).
   The X-derived 2D owner does not establish these context images. Mesa's
   user-state initialization presupposes the kernel context.

Compared with those sources, CiukiOS `nv2d_setup` installs only its 2D
objects/PIO state; `nv2d_emit/nv2d_idle` prove only bounded 2D transport.
The adapter has no 3D context owner or positive 3D heap reservation producer.
The inspected sources do not prove a complete 3D path and restoration on
that existing owner without the missing channel/context machinery. A boot
experiment cannot substitute for that prerequisite proof.

**DMA is not synonymous with bus mastering.** A DMA surface/texture object
can target local VRAM: `L/nvkm/engine/dma/usernv04.c:104-117` distinguishes
VRAM, PCI and PCI_NOSNOOP. A local-VRAM command ring also differs from
host-memory fetch. This research does not prove host DMA is inherently
required by the chips. It establishes the missing complete PIO/context and
restoration proof for this implementation. Per the owner's exception it
stays software-only; no bus-master bit, host DMA, new channel, GART or
interrupt handler is enabled.

## Resources, fences, watchdog and restoration

No NVIDIA 3D packets/registers are emitted, so there are no new programming
values to cite or decode. No 3D MMIO reads, VRAM writes, RAMHT/PRAMIN objects,
texture uploads/evictions, engine waits, physical fences or watchdog hooks
occur. The existing 2D lease, cursor, firmware state and stop path remain
intact. The generic software service retains owned RAM resources, immutable
texture shadows, bounded work, typed validation and software fences.
AUTO/SOFTWARE contexts stay software for their lifetime; HARDWARE_REQUIRED
returns `-EOPNOTSUPP`. Native hardware features/size/texture-heap and the
public snapshot's hardware fields are zero, so opengl32 selects software.
The wire snapshot retains its version and display-generation identity.
Potential metadata is not used for admission. No SDK or syscall ABI changes.

D-F1 does not apply: no hardware attachment, new RGB565 tolerance or
destination-alpha exception. D-F2 does not waive PGRAPH context/ownership:
no 3D shadow baseline was established and 2D does touch PGRAPH. Every 3D
path restores trivially because it never enters the engine. D-F3–D-F5
concern other families. Tests follow D-F6; hashes below follow D-F7.

## Boot qualification, precision, Quake III and risks

`3d=probe` is inert for this family. No minimum/full-size/precision probe or
background qualification worker is installed. No 3D marker is written or
cleared and no 3D attempt can quarantine working 2D. Safe mode, accel=0,
inactive/active 2D and newer matched devices all retain software 3D.

Quake III needs ordered clears/copies/presentation, full-size color/D16,
flat/Gouraud/textured triangles, all admitted depth/alpha/blend combinations,
two stages, mipmapped repeat/clamp and perspective. All remain software.
GPU counts must stay zero; CPU work must be reported as CPU work.

No hardware precision envelope, throughput or silicon compatibility is
asserted. The removed draft's encoding/tolerance claims were unproved: for
example NV20 encodes Z24S8 as 0x20, whereas NV10 encodes it as zero
(`M/nv20_3d.xml.h:129-130`, `M/nv10_3d.xml.h:127-128`). Future work must
establish depth semantics, coverage/sample convention, joint filter/LOD
witnesses and whole-context fallback before advertising caps. A fake model
cannot prove unknown context state or physical idle safety. Host scalar
fallback tests cannot establish hardware precision or performance.

## Owner hardware procedure and remaining acceptance gates

On a canonical image built by the lead:

1. Capture image SHA-256, PCI ID/revision, BARs, VRAM, mode, serial/disk logs.
   Check existing 2D qualification independently.
2. AUTO must render in software with zero hardware snapshots;
   HARDWARE_REQUIRED must fail. Repeat with 3d=probe and safe mode: no NVIDIA
   3D qualification-success log or 3D attempt marker should appear.
3. Run native scenes and Quake III; record CPU/GPU counts and normal
   presentation/mode restoration. This establishes software compatibility only.

Hardware 3D still needs a reviewed source-backed PIO/context lifecycle (or
separately authorized transport), explicit disjoint heap reservations,
restoration on every success/refusal/timeout/fault and post-probe 2D
self-check. Then implement validator/emitter, an independent packet model,
fuzz/security/differential coverage, minimum/full-size/precision gates on the
budgeted owner path, and an H1 replay with hardware/CPU counts. The existing
revision provides no executable hardware qualification procedure.

No owner decision is needed to retain this authorized software-only result.
Hardware acceleration remains unimplemented; its acceptance criteria remain
open and must not be marked qualified.

## SHA-256 inventory

Paths use `L` and `M` above. Hashes identify inspected bytes, not silicon evidence.

| Source file | SHA-256 |
| --- | --- |
| `L/nvkm/engine/device/base.c` | `3fb2a74ef79d82d43ed2a6130d01e0392569953cd282e56c56d63b288278c983` |
| `L/nvkm/engine/fifo/nv04.c` | `e324da04cf632dcdfcbccd0f13e0bb50ebdd2adfc8047f6d557910d047cf04d2` |
| `L/nvkm/engine/fifo/nv10.c` | `32953ff036f35ec39aeb766740085fa6323a1b0517e04429099c1d18356d8dda` |
| `L/nvkm/engine/fifo/nv17.c` | `aa84afbab259c8dca0975b165552b3d8f82c6a8b2c4c0ce25cae02ad1771b8ec` |
| `L/nvkm/engine/fifo/dmanv04.c` | `3cd01e8021cdf74d5db68950c21e97345667bef6b6893e5b5889b0f4f1d74deb` |
| `L/nvkm/engine/gr/nv04.c` | `1835bc4e6ff1471f075f33c2a355cd325c327a0cf9dab4ca4436b03dd8f4df10` |
| `L/nvkm/engine/gr/nv10.c` | `856791261765e1c9b21a1d2c81dde86daf625e7dfed5cfaa5eb63060cb544439` |
| `L/nvkm/engine/gr/nv20.c` | `173121ee67a08c775e95d52b7670fd45232b6df3f329cea86273b6c198f23f34` |
| `L/nvkm/engine/gr/nv25.c` | `3db16fcce45109bec99c82922078e115e315d27480bbe811dafbca14a0e76061` |
| `L/nvkm/engine/dma/usernv04.c` | `9a688dd7734062617fed3857545abe61b24661714604ba56ff0677d7329c067d` |
| `M/nouveau_context.c` | `109d028797e18a41866d19db4b68f4e7c875668ba782cb556beaba027346c158` |
| `M/nv04_context.c` | `e2d7bb1b5938bfebae25be1fad1b7b8ff74a0915434fb7d6a89cbc8829354a7b` |
| `M/nv10_context.c` | `3cdc3e4142b32e9db7c958887f92a46e8b103becafe377e1a83ec962238b239f` |
| `M/nv20_context.c` | `006c3ddd51bc851ce686abaf4ba72399fbe2188e0e3343786a7de288355c7faa` |
| `M/nv04_driver.h` | `5e168ec916488bf436b1af45fcb7de31ea444bd9c4012bbfc8c3a32c8e590ccb` |
| `M/nv10_driver.h` | `146666aa5a6266532fdbbbadedc5d04d7195d537117f66f848b694eb6f8dc72b` |
| `M/nv20_driver.h` | `d08ba1e0e7ccafb16b9dba259a7db054061b94eaeaf9b3862e2e2ff74281c6f0` |
| `M/nv04_render.c` | `289d390af257b45255f897ae7e13d278427a6c663321d840e785122bc30ad9e4` |
| `M/nv10_render.c` | `5692e6c6974ad5ad579ec21e5f32bb8850065ed9b566643c5103355aa57e6e67` |
| `M/nv20_render.c` | `51fb138df56e83f5ac2a7c6864ac7334288af9f060cb8f71fdc7c4c4c911a4cd` |
| `M/nv04_3d.xml.h` | `52bdf27ba7937277cf353fc1ed9edf544eedca6da12b8ec61eaaa8b4fd1a78ff` |
| `M/nv10_3d.xml.h` | `032f1427ae2a572ff958569c216af2ecb47cdc8f6fcafc387a47265aa07501b4` |
| `M/nv20_3d.xml.h` | `7be21f77261e554ee0dc435f819102dffdd00a93a82e2242a7d247549915ff35` |
| `M/nv04_state_raster.c` | `1ce816f5ab1cfccc75a99b715b0d37eab0b11afc504844141a4c1bedce27321a` |
| `M/nv10_state_raster.c` | `580332184fecb20ffae15e6e1ec1a4030697ad8a4227b70462353f156850e270` |
| `MesaLib-7.11.2.tar.bz2` | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` |
| `wrkc30_3.htm` | `51c1d5d87de5321d2ecb04ca0f994f4efc98836bdfc85c580c109c3e674f5a40` |
| `X/hardware.c` | `69d1a732b0f0d90a6972b3e041c8568a7c8f5fb8d2023a9f8d6a362d6bd16556` |
| `X/pio_table.h` | `f3b705a5df6f18cc9957983f6c107febe24b93415406211d99d418e65172ec60` |
| `X/README.md` | `90001afb69024937550a782549fbe5d72c18a2a238224b5f42f4a6c4c39203b9` |
| `X/matches.h` | `643870cd37fb987781bb65f9e7a1ab38b92468e94773fb94d99c3f70e47772b3` |
| `X/engine.c` | `287313ae5052edb1a883b64ea48442b32a6ec1eac3c049aa3ac5b0d0cb3cd5db` |
| Vendor installer `/Readme.txt` (read only, not reproduced) | `7b3769c07ff3ec371c51411b6bae2b2905aec105fd0c017775e7a07c9f9d683e` |


## f7-bgqual scheduling audit (2026-10-29)

The unified NVIDIA `nv2d` descriptor remains `R3D_SOFTWARE_ONLY`, with no
backend or 3D qualification in its record hook. RIVA128 remains
`R3D_NOT_IMPLEMENTED` with no backend. There is no synchronous 3D job or cached
mode evidence to move/recheck. The existing software-3D refusal test remains
regression evidence. See [the complete family audit](../validation/f7-bgqual.md).

## fx-nvops admission boundary

The current v3.3 port/PM completion at the top of this document supersedes
the historical software-only paragraphs. It does not complete the separate
requirement for the whole X.Org accelerated DDX as the operational 2D owner.
The present v3.3 native provider owns scanout and borrowed nouveau_vieux
rendering, while `nv2d/ddx/drm_linux.c` only transports nv61 devices/files.
Those versioned KMS records cannot be shared by casting. The missing v3.3
trusted display-file transport and DDX/front/DRI2/DOS/PM lifetime work, UMA
ownership, and recovery after a hang are explicit remaining implementation
obligations in [fx-nvops validation](../validation/fx-nvops.md).

## fx-nvops continuation: trusted display files

The original v3.3 authentication unit now builds whole alongside its KMS
core (93 compile units, 142 original source pins). A private typed
display-file transport runs the existing complete nouveau 1.0.1 DDX and
libdrm 2.4.110 ABI16 path without sharing any NV61 Linux record. Host
composition covers actual KMS, EXA solid/copy, authenticated DRI2 name
import/swap, VT transitions and balanced teardown on all ten older chips,
also under synthetic bridge identities. Checked mappings retain GEM/pin/
TTM backing, and live files block native modes, PM and unload. Source
patches fix GET_MAGIC allocation failure and SETCRTC temporary-mode
allocation/cleanup; original bytes remain pinned.

This does not replace the production native provider's CPU 2D: the DDX
front still needs reconciliation with its existing retained BO publication,
GL borrow, DOS and PM transactions. UMA and same-mode hang recovery remain
open. See the continuation in [the validation record](../validation/fx-nvops.md).

## fx-nvops continuation: operational DDX front and retained lifetime

The native provider now runs the same complete nouveau 1.0.1 DDX through
the retained v3.3 DRM device. `mesa_platform.c` selects the original DDX
Probe/PreInit/ScreenInit and EXA fill/copy/sync; it no longer constructs a
competing private scanout for this provider. `mesa/display.c` obtains the
front from the actual original KMS CRTC/framebuffer/BO graph, checks its
master/heap/pin ownership and hardware scanout address, and gives GL a
server-owned reference to that same BO. Window presents check the front's
actual byte extent. Admission compares the exact original channel set,
including the DDX channel, after the disposable GL context leaves.

Persistent DDX TTM views detach with GEM references and pins retained before
front publication or sleep. A registry view delegates only the new fbdev
front into the retained heap VA; it closes before parent claim retirement.
All DDX map addresses must be reproduced before callbacks resume. GL
borrowers exclude CRTC/framebuffer replacement, flips, master withdrawal,
sleep and teardown. The existing presenter/device reservation covers DDX,
GL, DOS mode-provider return, IRQ, retained PCI PM and module handback.
The original saved display is restored only after DDX files/maps have left.

Programming sources remain Linux v3.3 `drm_crtc.c`, `nouveau_display.c`,
`nv04_display.c`, `nouveau_drv.c` and the complete 1.0.1 DDX, with private
libdrm 2.4.110's ABI16 path and Mesa 7.11.2 nouveau_vieux. No donor byte,
source inventory or public ABI changes. Host composition exercises both
16/32-bit Mesa rendering and repeated PCI/AGP retained-PM cycles on all ten
discrete chip models. The actual native display/fbdev and concurrency
fixtures cover delegated front publication and DOS/console return using
modeled upstream callbacks; they are separate from the complete DRM/DDX
GPU composition. Exact results are in `build/codex/nvops-report.md`.

This supersedes the production CPU-2D/borrowed-GL/PM integration hold in the
previous section. UMA backing ownership, same-mode hang recovery, forced
DDX options/WFB/rotated shadows and NV61 platform-service reconciliation
remain whole-family admission obligations.

The subsequent cursor continuation removes HWCursor=false and exposes the
original DDX KMS image/colour/move/show path through native accel_ops. Native
bitmap/colour conversion is shared with the NV61 platform in the private
`nv2d/ddx_cursor.h`; original upload/programming stays in the full drivers.
Shared-server cursor registration supports the original ScreenInit ordering
before vtSema, while runtime callbacks retain VT checks. See the latest
cursor section of [nouveau-ddx-port.md](nouveau-ddx-port.md).

Startup boundary: the DDX is the active 2D owner after the native provider
is adopted. Ordinary boot acceleration still starts the classic adapter
until a native mode/console transaction selects that provider
(`adapter.c:start/desktop_presented`, `mesa_platform.c:prepare`). Automatic
DDX console adoption before any GL request is not wired for this older
personality and remains part of whole-family A1 admission.

## fx-nvops continuation: automatic boot console adoption

The first completed classic desktop frame now queues a bounded idle task
that runs the existing display console adoption transaction. It requires
the same bound module, native provider and framebuffer generation when it
executes, and holds the display binding while the existing global DRM
reservation serializes adoption. Notification itself never revokes fbdev.
A busy refusal may retry on a later frame; a real transaction result is
remembered for its resulting generation. Worker allocation refusal leaves
the classic desktop available. Module stop/unload refuses a live worker;
its finished task is reaped only after it becomes a zombie.

This supersedes only the unwired automatic-start boundary above. The
attempted DDX rotation integration exposed the movable-BO CPU-view gap
described in [nouveau-ddx-port.md](nouveau-ddx-port.md). UMA ownership, same-mode
hang recovery and the remaining native multihead/vblank/page-flip services
still prevent whole-family admission. No public SDK or syscall ABI changes.

## fx-nvops continuation: movable display mappings

Native display mappings now follow original GEM mmap lifetime: retained
references and stable virtual addresses, with original TTM placement and
eviction still active. The native owner maps arbitrary pinned RAM pages
and live VRAM heap pages with their existing cache attributes. The adapter
refreshes the mappings before returning from serialized driver operations,
and revokes/restores them for publication and retained PM. Extra native
placement pins are removed; original KMS/channel pins are preserved.
Temporary original TTM kmaps reserve the BO before touching its LRU state.

The complete original DDX/server/DRM composition exercises explicit
VRAM/GART moves on noncontiguous pages, stable shared CPU stores, rotation,
unrotation and subsequent retained PM/2D reuse. The front may repin at a
different physical VRAM offset; fresh native publication reads the actual
original CRTC/BO graph. Reference, cursor, DRI2, VT and teardown checks
remain mandatory. See the latest [DDX contract](nouveau-ddx-port.md) and
[validation](../validation/fx-nvops.md) for precise evidence and limits.
UMA ownership, same-mode recovery, native multiple/different scanout
publication and vblank/page-flip scheduling remain admission work.

## fx-gpunv: render minor on the v3.3 device (2026-12-19)

Lead decision of 2026-12-19 (fx-nvops directive, "Restart and lead
decisions", item 2): the nv2d backend gets the render-node client that
fx-drmrender (merge `658c955e5`) gave the Linux v6.1 families, so NV04-NV2x
open a capability (probe) screen and Direct3D (wined3d) finds a HAL on real
hardware. Before this, `nv_mesa_drm_driver` had no `open_render`, so drm.c
answered a render OPEN with `-EOPNOTSUPP` and the probe screen was refused.

Upstream behaviour followed (Linux v6.1.100, vendored in
`third_party/linux-drm-6.1.100` and `third_party/linux-nouveau-6.1.100`):

- `drm_file.c` `drm_open_helper` on a `DRM_MINOR_RENDER` minor: the file
  never becomes master and needs no authentication.
- `drm_ioctl.c` `drm_ioctl_permit` (531-553): `DRM_ROOT_ONLY` needs
  `CAP_SYS_ADMIN`; `DRM_AUTH` is waived for a render client; `DRM_MASTER`
  needs the current master (a render file never is); an entry without
  `DRM_RENDER_ALLOW` is refused with `-EACCES`.
- `nouveau_drm.c` `nouveau_ioctls[]` (1183-1198): every nouveau ioctl
  carries `DRM_RENDER_ALLOW` except `SETPARAM`; `drm_ioctl.c`
  `drm_ioctls[]` 650-652: `GEM_CLOSE` carries it, `GEM_FLINK` and
  `GEM_OPEN` do not.

Linux v3.3 predates render nodes (they arrived in v3.12), so the v3.3 port
takes the v6.1 flags:

| Piece | Kind | What it does |
| --- | --- | --- |
| `nv2d/mesa/patches/nouveau_channel.c.patch` | derived-copy patch (recorded in `third_party/linux-nouveau-3.3/PATCHES.md`) | adds `DRM_RENDER_ALLOW` to the v3.3 `nouveau_ioctls[]` entries that carry it in v6.1; the v3.3 flags stay, so the primary client keeps its v3.3 checks |
| `nv2d/mesa/include/ciuki_nouveau_drm.h` | glue header | `DRM_RENDER_ALLOW` = BIT(5) (v6.1.100 `drm_ioctl.h`), `DRM_MINOR_RENDER` = 3 |
| `nv2d/mesa/device.c` `run_ioctl` | glue | `drm_ioctl_permit` of v6.1.100 for a file of the render minor; the v3.3 check for every other file |
| `nv2d/mesa/device.c` `nv_mesa_render_open/close/wire/control_ref` | glue | a render file is `ciuki_nv_file_open` (v3.3 `drm_open_helper`: `drm_gem_open`, `nouveau_open`) on the render minor, never master, not authenticated; close proves its channels idle, then `ciuki_nv_file_close` (v3.3 `drm_release`: `nouveau_preclose` frees its channels, `drm_gem_release` its handles) |
| `nv2d/mesa_owner.c` `open_render` | glue | drm.h `open_render`: the request laid out as for QUERY (no lease object named), the file opened on the owner's retained device inside one presenter section |
| `nv2d/mesa_platform.c` `native_render_device` | glue | the published native device, under the same conditions as a borrow, without a drawable or the DDX sync |

Ownership rules:

- A render file opens beside the server's files, the display files and a
  borrowed (lease holder's) client. It never loads, borrows or hands over a
  device and owns only what it creates. It gets no DRI2 buffer, name, swap
  or present: the private `CM_NOUVEAU_SWAP` and `CM_NOUVEAU_ADMISSION`, and
  drm.c's present, upload, buffers, vblank and ages kinds, answer `-EACCES`.
- `BO_WRITE`/`BO_READ` reach the file's own handles only, as a render
  node's mmap of its own GEM offsets.
- Its channels and submissions are kept out of the borrowed client's
  admission evidence (`admission_channel_set`, `render_pushbufs`,
  `render_reads`), so a probe beside a game cannot satisfy or break the
  game's provisional check.
- `nv_mesa_destroy` and `nv_mesa_suspend` answer `-EBUSY` while a render
  file is open. The owner stop (`nv2d_mesa_owner_stop`) closes the render
  clients first through `drm_close_excluded`, before the native display
  pauses, switches mode or ends, so a DOS session, a mode change and the
  desktop stop close every probe as fx-drmrender does for nouveau61,
  vmwgfx and radeon.
- A render file whose channel does not idle at its close (a hang) answers
  `-EIO`: the file stays retained with the lost device and the service is
  quarantined, as for the lease holder's client.
- Process exit reaps the file through drm.c (`drm_reap`).

No ABI, syscall or message number changed: the render token
(`CIUKI_DRM_RENDER_TOKEN`) and drm.h `open_render` are fx-drmrender's.

**Isolation is at the API level only (review r1, Medium 2; upstream
behaviour, no CiukiOS mitigation).** The rules above hold for what a render
file can name: no present, mode set, scanout or master ioctl, no handle to
another file's buffer (`GEM_FLINK`/`GEM_OPEN` refused, `BO_READ`/`BO_WRITE`
on the file's own handles, a channel per file as v3.3
`nouveau_channel_get` checks `chan->file_priv`). They do not hold for what
the GPU can reach. NV04-NV2x have no per-channel address space: every
channel's VRAM ctxdma covers `[0, fb_available_size)`
(`third_party/linux-nouveau-3.3/drivers/gpu/drm/nouveau/nouveau_object.c:829-832`,
`nouveau_mem.c:436-442`: all of VRAM except RAMIN), so a render client's
push buffer (M2MF, 2D blits) can read and write the scanout and the lease
holder's buffers by offset. Linux v6.1.100 is the same: it grants
`DRM_RENDER_ALLOW` to the nouveau ioctls on pre-NV50 boards
(`nouveau_drm.c:1183-1198`) and builds the same ctxdma
(`nouveau_chan.c:414-418`, `NV_DMA_V0_TARGET_VRAM`, `[0, ram_user)`).
CiukiOS adds no mitigation: the only one possible would be command-stream
validation of every method that names an offset, which neither Linux nor
Windows 9x drivers of these boards do. A primary client could already do
this before the render minor; the render minor only lets a process without
the lease submit beside the lease holder. The statement that a render file
"owns only what it creates" is therefore an API-level statement. The same
holds for the 6.1 port's render minor on NV30/NV40
(f7-family-nvidia-nv30.md section 34). Accepted by the lead for the beta:
pending (review r1 report).

The ioctls the NV04-NV2x capability screen issues (Mesa 7.11.2
`nouveau_screen.c`/`nv04_context.c`/`nv10_context.c`/`nv20_context.c`/
`nv04_surface.c` on libdrm 2.4.33 `libdrm_nouveau`, vendored in
`third_party/libdrm-nouveau`), with their Linux v6.1.100 render-node flag:

| Ioctl | Issued by | v6.1.100 flag |
| --- | --- | --- |
| `VERSION` | `nouveau_device_open_existing` (`drmGetVersion`; answered by `sdk/mesa/dri_platform.c` from the device record) | `DRM_RENDER_ALLOW` (core table) |
| `NOUVEAU_GETPARAM` ×5 (VM_VRAM_BASE, FB_SIZE, AGP_SIZE, CHIPSET_ID, HAS_BO_USAGE) | `nouveau_device_open_existing` | `DRM_RENDER_ALLOW` |
| `NOUVEAU_CHANNEL_ALLOC` | `nouveau_channel_alloc` | `DRM_RENDER_ALLOW` |
| `NOUVEAU_GEM_INFO` (notifier BO) | `nouveau_bo_wrap` in `nouveau_channel_alloc` | `DRM_RENDER_ALLOW` |
| `NOUVEAU_GEM_CPU_PREP` / `CPU_FINI` | `nouveau_bo_map` (through `nouveau_bo_wait`) / `nouveau_bo_unmap` | `DRM_RENDER_ALLOW` |
| `NOUVEAU_GROBJ_ALLOC` (null object 0x0030; 3D, M2MF, SURF2D, ROP, pattern, GDI, swizzled surface, SIFM objects) | `nouveau_channel_alloc`, `nv04/nv10/nv20_context_create`, `nv04_surface_init` | `DRM_RENDER_ALLOW` |
| `NOUVEAU_NOTIFIEROBJ_ALLOC` | `nv04_surface_init` | `DRM_RENDER_ALLOW` |
| `NOUVEAU_GEM_NEW` (push buffers, then objects) | `nouveau_bo_kalloc` (from `nouveau_pushbuf_init` and `nouveau_bo_new`) | `DRM_RENDER_ALLOW` |
| `NOUVEAU_GEM_PUSHBUF` (nr_push 0, then submits) | `nouveau_pushbuf_init_call`, `nouveau_pushbuf_flush` | `DRM_RENDER_ALLOW` |
| `GEM_CLOSE` | `nouveau_bo_kfree` | `DRM_RENDER_ALLOW` (core table) |
| `NOUVEAU_GPUOBJ_FREE`, `NOUVEAU_CHANNEL_FREE` | context and channel destruction | `DRM_RENDER_ALLOW` |

Not issued by a capability screen: `NOUVEAU_SETPARAM` (no render flag),
`GEM_FLINK` and `GEM_OPEN` (`DRM_AUTH` only); a render file gets `-EACCES`
for all three, as on a Linux render node. Host evidence:
`tests/host/test_nv2d_render.py` (NV04 and NV20 models) in
[the validation record](../validation/fx-nvops.md).

## fx-gpunv: vblank, swap interval and UMA ownership (2026-12-19)

Primary sources: Linux v3.3 `drivers/gpu/drm/drm_irq.c` (SHA-256
`cad86d61dbab1b310ab3a04abbe6b454841610345b9078ca720ba1c73de4b4ac`,
https://raw.githubusercontent.com/torvalds/linux/v3.3/drivers/gpu/drm/drm_irq.c),
`drm_fops.c:441-447`, pinned `nouveau_display.c:320` (`drm_vblank_init`),
`nv04_display.c:182-183,252-262` (CRTC0/1 vblank ISRs on PMC bits 24/25),
`nouveau_mem.c:218-240`; Mesa 7.11.2 `src/mesa/drivers/dri/common/vblank.c:369-437`
(`driWaitForVBlank`); xorg-server 1.11.0 `hw/xfree86/dri2/dri2.c:845-887`
(`DRI2SwapBuffers`, SHA-256
`8ef14dcc01f99dfce6aa3dc2dd87dcc63aebbdd3cf72f490c819da245a74b200`,
https://gitlab.freedesktop.org/xorg/xserver/-/raw/xorg-server-1.11.0/hw/xfree86/dri2/dri2.c);
xf86-video-nouveau 1.0.1 `nouveau_dri2.c:203-212,408-480`, `nv_driver.c:816-842`;
xf86-video-nv 2.1.17 `nv_setup.c:290-320`; the `WGL_EXT_swap_control`
specification (default interval 1).

**Vblank core (A9).** The v3.3 port now carries upstream's vblank core
(`drm_vblank_init/cleanup`, `drm_vblank_count[_and_time]`, `drm_handle_vblank`
with its 1 ms redundant-interrupt filter, `drm_vblank_get/put`,
`drm_vblank_pre/post_modeset`, `DRM_IOCTL_MODESET_CTL`, `drm_queue_vblank_event`
and `DRM_IOCTL_WAIT_VBLANK`) in `nv2d/mesa/kms.c`, in the port's serialized
context. Recorded differences, none visible to a client: `drm_vblank_offdelay`
is 0 (Linux's `drm.vblankoffdelay=0`), timestamps are `do_gettimeofday` (v3.3
nouveau has no `get_vblank_timestamp`), and the arrays hold the two pre-NV50
CRTCs. A file's queued vblank events are released with their reference at
close (`drm_fops.c:441-447`). Display-file reads take one wait point first, so
an interrupt the line has not delivered yet completes its events before the
nonblocking read, as the interrupt would have.

**Waiting without holding the presenter.** `DRM_WAIT_ON` sleeps with the
interrupt enabled; the CiukiOS port runs under the presenter section, which
the desktop also needs. `nv_mesa_wait_vblank` therefore checks once per
section (poll 1: one wait step, then the internal `NV_MESA_VBLANK_PENDING`
with the request rewritten to the absolute target and
`_DRM_VBLANK_NEXTONMISS` cleared, as v6.1's `drm_wait_vblank_ioctl` restart
does); the owner (`mesa_owner.c` `wait_vblank`) leaves the section, sleeps
1 ms (`owner.pause`, `task_sleep_ms`) and retries, and a busy presenter is
retried the same way. The last attempt after 3 s is poll 2 and answers
v3.3's `-EBUSY` (`DRM_WAIT_ON` 3 * `DRM_HZ`) with the reply filled; that is
the only `-EBUSY`. Transient conditions answer `-EAGAIN` (review r1, Low 4):
the device asleep for Stand by, the borrowed client or device not there yet
(a DDX scan-out or display file without a borrow), and a presenter still
busy at the 3 s bound. Clients treat `-EAGAIN` as a failure of that frame
only (Gallium's `vblank_wait`, `dri_platform.c` `drmWaitVBlank`), and
`-EBUSY` as a broken interrupt that withdraws swap control for the context.
Render files get `-EACCES` (v6.1 `drm_ioctl_permit`: `WAIT_VBLANK` is not
`DRM_RENDER_ALLOW`); an owner without `pause` answers `-EOPNOTSUPP`; a hang
(`-EIO`) quarantines.

**Swap interval.** Upstream the DRI2 swap interval is the X server's: it
schedules at `last_swap_target + swap_interval`, re-based on the current MSC,
through the DDX's `drmWaitVBlank`. Here the kernel performs the DRI2 copy
(`CM_NOUVEAU_SWAP`), so `sdk/mesa/drivers/nouveau/nouveau.c` waits before it
with Mesa 7.11.2's own `driWaitForVBlank` arithmetic (deadline = last vblank +
interval) through `cm_dri_wait_swap`. `WGL_EXT_swap_control` is offered only
after a `RELATIVE 0` probe answers (cached `-1` on `ENOTSUP`, `EINVAL`, `ENODEV`,
`EBUSY`), so a board without the interrupt keeps unthrottled swaps instead of
failing them; a wait that times out presents the frame and withdraws the
extension. The default interval is the WGL specification's 1. On Linux the
same game under the 1.0.1 DDX's defaults would not be synchronised
(`GLXVBlank` defaults off); CiukiOS follows the WGL contract the games use.

**DDX options.** `nouveau_ddx_start` no longer overrides `GLXVBlank` and
`PageFlip` (see nouveau-ddx-port.md): the DDX takes the defaults of an X server
without an xorg.conf Device section.

**UMA ownership (A3, lead decision D4).** nForce (NV1A, `01a0`) and nForce2
(NV1F, `01f0`) now bind. Their memory size is read as Linux v3.3 and
xf86-video-nv read it: host bridge 0:0.1 dword `0x7c` bits 6-10 or `0x84`
bits 4-10, plus 1 MiB (`nouveau_mem.c:218-240`, `nv_setup.c:290-316`). Linux
reads only the size and relies on the firmware's reservation; CiukiOS requires
a proof (`nv2d/engine.c` `nv2d_uma_stolen`). The firmware gives the CPU the
lower part of the board's DRAM and the IGP the upper part ("The lower
(TOTALMEM-VIDEOMEM) MB will be given to the CPU, and the upper memory will be
available to the video hardware only", M. Steil, xbox-linux-devel,
2005-08-01, https://xbox-linux-devel.narkive.com/BKYFQ4zT/xbox-linux-xbox-nforce-shared-memory-video-base-address),
so the interval is `[top, top + size)`, `top` being the end of the highest
DRAM-backed E820 entry (RAM, ACPI, NVS) below 4 GiB. It must start on a MiB,
end at or below 4 GiB, meet no E820 entry but reserved ones, meet no PCI
memory BAR, and have no kernel mapping other than uncached
(`vmm_cache_alias_ok`). `pmm.c` hands out E820 RAM pages only and `vmm.c`'s
direct map covers RAM pages only, so CiukiOS never allocates or caches it;
the CPU reaches it only through BAR1, mapped as device memory by the
existing claims. Every case logs one record,
`[accel] driver=nv2d uma=owned|refused device= bytes= base= proof=`, and a
refusal declines the bind (`uma_stolen_unproved`). The Aladdin TNT2 (`00a0`)
has no size reading in either driver and stays declined
(`uma_ownership_unproved`). The 2D layout uses the bridge size, clamped to
256 MiB as `nv_setup.c:319-320`. The informal source above does not name the
host-bridge register that holds the base; no base register is read, and a map
that does not show the hole or reserved entry refuses the bind. This
supersedes "UMA ownership" in the open lists of the earlier continuations
above; same-mode recovery follows upstream (f7-family-nvidia-nv30.md 32.3)
and multiple/different scanout publication moves to a common display
directive after the ISO (lead decision D10, f7-family-nvidia-nv30.md 34.4).

The acceptance rule of this paragraph is superseded by section 34.1 of
f7-family-nvidia-nv30.md (review r1, High 1): nv2d keeps its own size
reading and derives only `top`, then asks the shared kernel answer
`display_stolen_memory` (`linuxdrm/stolen_kernel.c`, gpu-platform-complete.md
section 29), so the interval is also checked against the memory manager,
claimed in the resource registry for the boot and refused over a PCI BAR,
as every other family's stolen memory is. The record's `proof=` now carries
the shared rule's class or reason.
