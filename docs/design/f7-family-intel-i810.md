# Intel 810/815 3D backend (f7-21)

## Unified harness integration (f7-unify2, 2026-10-29)

Research recheck used the pinned local primary sources below, with matching
SHA-256 values: Mesa `i810state.c:48-77` masks the alpha reference to six
bits; `i810_3d_reg.h:596-604` lists indexed/555/565 destination formats;
Linux `i810_drv.h:175-214` defines the flush, report-head and LP/HP ring
protocol; X.Org `i810_memory.c:245-270` requires fence alignment and
`i810_dri.c:477-505` uses the AGP allocator rather than a raw GTT recipe.
The upstream [Mesa archive index](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
was accessible; online raw Linux and X.Org archive fetches failed, so their
content was checked in the lead's read-only cache. No register programming,
reservation policy or precision envelope changes in this integration.

The shared GL provider now owns the existing lossless immutable texture
conversion for both GDI and native GL. Its D24/S8, scanout and lease behavior
is preserved. Two generic capability flags retain the i810 encoder's
nearest-center and alpha-reference restrictions. The unified family table
selects an independent i810 packet engine through `GL_KERNEL_FAMILY_I810`;
the Savage model and its T23-only lease checks remain in their original
selection. Both ARGB8888 unqualified refusal and qualified RGB565 H1
fallback keep separate software frame oracles. The positive RGB565 scene
must still emit two GPU triangles, including lossless textured REPLACE.
The descriptor remains `R3D_UNQUALIFIED`; host fixtures do not qualify chips.

## Review round 1

This revision applies Lead amendment 1. It supersedes the initial partial
planner's unresolved RGB565 policy and read-only owner placeholder. The
family is now implemented but **unqualified** until its current-mode physical
boot probe passes. Host models are not silicon qualification. No performance
or Quake III hardware-acceleration claim follows from them.

Read the f7-12 attachment/admission contract at commit `e4d880f96`,
`docs/design/savage-default-formats.md:58-103`, in the supplied worktree
(SHA-256 `a14dc3f8c67164859e5749f819c6e5d78eaa842c80608efd892ff70905758d4c`).
Adopt its COLOR565/LINEAR565 wire values 6/7 and opaque canonical ARGB8888
shadows. Quantize the scalar attachment after every write, compare RGB in
5/6/5 units within ±1 LSB, depth within one D16 unit, and coverage/guards
exactly. Never compare RGB565 output against an unquantized ARGB8888 oracle
or widen its tolerance. D24/S8 integration remains with f7-12; no stencil
record or ABI size change is introduced here.

## Primary sources and reproducibility

No upstream executable code is imported. `M` means Mesa 7.11.2,
`src/mesa/drivers/dri/i810/`; `X` means X.Org intel 2.21.15,
`src/legacy/i810/`; `L` means Linux v6.1. The lead supplied read-only caches.
Extracted only the X i810 subtree and manual into this worktree's
`build/downloads/f7-sources/intel-2.21.15/`. Linux files in the new sparse
checkout match the earlier retrieved bytes exactly.

| Primary location | Archive SHA-256 |
| --- | --- |
| [Mesa archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2) | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` |
| [X.Org release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2) | `7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc` |
| [Linux v6.1 i810](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/i810) | Individual files below; no checkout-wide hash is claimed |

SHA-256 of every cited upstream file:

| File | SHA-256 |
| --- | --- |
| M/i810context.c | `8aba30b819e1b73a01191531d631e7d8334888569a7df373794d95b1621641db` |
| M/i810context.h | `abdffc0923e01466880cbb05358325579d0a46ad0b80af5523a3cc3600811002` |
| M/i810_3d_reg.h | `36837da62dd28c6acdfa2eede07f6db0b3362f96bad71a25d6d4aa866bf7f8e1` |
| M/i810state.c | `f2f0969ae054f2007b4a128efdb88e0c452999e8b7b15ea3901ed7e5e59f5397` |
| M/i810span.c | `8b99c8898e082297d73e461f3d3b466c48d12721c2f3509cf84d4bad28b21c5d` |
| M/i810texstate.c | `af29915303ec003aa3498120e6dee30394933c2f81646387a6a7897c322e634b` |
| M/i810tex.c | `225d4ee3d4832f5471cceca14d775eea599981fa92e4f3a89f5d1498a5899700` |
| M/server/i810_reg.h | `e8ccd7ab0df72de31db28cad4ef0f1c4fc2c5d27da71d8022b302f706c528d43` |
| X/i810_memory.c | `5af41a3a9e9ee95f915e7443f2bad5f6d342fd9a3ee86d912fd702b0e042c20f` |
| X/i810_dri.c | `7688e97edb645381979e488c03665f4002a1994ade0fe3aca5dda0a688539142` |
| X/i810_driver.c | `19e9e14db39e9fbb563a6c5edea4b8cb630732008259dcda8a3fee920820caf7` |
| X/i810_reg.h | `08cffa6b7430c46845a8e7149e3084289115dd1ed34ee2949c7fec7e83e81e3d` |
| L/drivers/gpu/drm/i810/i810_dma.c | `e66daad89a05fc8d3ad9b3c5da7ae7c180dd302b2d617a54ebb595141a94d0ce` |
| L/drivers/gpu/drm/i810/i810_drv.h | `dc444d39670488aeea11e280b2edfdcbb2c6bd43e8b0e4745ab33048da73aa83` |
| L/include/uapi/drm/i810_drm.h | `3b46b5c9e943420bcdf2683d65f6feec81555bc89a1a710d1bf6dc527edab3c2` |

The Resource Kit's local `wrkc24_3.htm:202-212` describes incremental display
acceleration and DIB fallback; `wrkc26_5.htm:12-27` describes disabling
incompatible acceleration. Neither supplies registers. File hashes are
`d4a5b4b5e4f72b906575879331b7fbae7c0a9e2ebb1c9d2e6cb7cd91abb5bf1d`
and `4e115ceba3762aeceefe86bd40b6a242f3be0d52e35f11c44020197244f04a64`.
The earlier vendor-pack inspection found no i810 GPU programming manual;
this revision imports no proprietary file. A public Intel PRM was not obtained.

## Chips and engine

The 2D driver's table is authoritative: vendor 8086, devices 7121 (810),
7123 (810-DC100), 7125 (810E), 1132 (815). No later Intel generation is inferred.
M/i810context.c:236-253 exposes two units and nominal 2048² textures, without
cube, rectangle or 3D textures; Ciuki's canonical resource limit is 1024.
CPU transform, lighting and clipping produce XYZW, packed ARGB diffuse and
up to two ST pairs. Screen XY uses the half-pixel bias and normalized D16
conversion from M/i810context.h:223-224 and M/i810state.c:675-689.

Destinations are indexed/555/565, not ARGB8888
(M/i810_3d_reg.h:596-604, M/i810state.c:30-44,
M/i810span.c:59-112). No destination alpha or hardware stencil is exposed.
All eight depth functions, independent depth write, ADD blending, alpha
comparison and flat/Gouraud shading have packet representations. Alpha
reference low bits are masked by hardware (M/i810state.c:48-77); unaligned
references are refused, never rounded. Fog is vertex fog; the native request
has no fog input, so GL fog remains software.

M/i810texstate.c:48-85 provides RGB565, 1555, 4444, AY88 and indexed maps,
not ARGB8888. The planner implements RGB565/ARGB4444/AY88 conversions and
constant-pitch, vertically stacked mips with at least 32-byte pitch
(M/i810texstate.c:102-139). Its syntax covers two-stage MODULATE, REPLACE,
ADD and DECAL. M/i810tex.c:97-150 distinguishes i815 true mip interpolation
from earlier mip dithering; the planner refuses i810 trilinear packets.
Runtime admission is narrower than this packet syntax.

## Packet and register provenance

| Operation | Exact pinned source |
| --- | --- |
| Dest/Z base and pitch | M/i810_3d_reg.h:551-590; L/i810_dma.c:524-556 |
| RGB565 and draw rectangle | M/i810_3d_reg.h:76-91,596-604 |
| Depth compare, shading, culling | M/i810_3d_reg.h:96-137 |
| Enables and write masks | M/i810_3d_reg.h:142-180; M/i810state.c:845-898 |
| Alpha reference/compare | M/i810_3d_reg.h:195-212 |
| Blend factors | M/i810_3d_reg.h:217-244 |
| RGB/alpha combiners and third termination stage | M/i810_3d_reg.h:256-345; M/i810texstate.c:697-742 |
| Texture maps, pitch, dimensions, base | M/i810_3d_reg.h:411-450; M/i810texstate.c:102-139 |
| LOD/filter/wrap | M/i810_3d_reg.h:358-409,454-490 |
| Vertex format | M/i810_3d_reg.h:494-530 |
| Triangle-list opcode and length | L/i810_drv.h:230; L/i810_drm.h:258-266; L/i810_dma.c:735-740 |
| Pixelization/scissor | M/i810_3d_reg.h:24-51; M/i810state.c:900-910 |
| AA/stipple disable | M/i810_3d_reg.h:606-626; M/i810state.c:913-931 |
| Owned physical hardware-status page | L/i810_dma.c:398-409; X/i810_reg.h:508 |
| Flush/map-cache flush/report head | L/i810_drv.h:175-182; L/i810_dma.c:837-853 |
| LP/HP ring registers, masks and 8-byte guard | L/i810_drv.h:190-214; M/server/i810_reg.h:429-459 |
| Ring disable/start/head/tail/length ordering | X/i810_driver.c:1018-1041 |
| X-major fence alignment/size/pitch | X/i810_memory.c:245-340; M/server/i810_reg.h:357-382 |
| Back/depth CPU aperture fences | X/i810_dri.c:689-696 |
| Fence save/restore | X/i810_driver.c:774-780,1011-1016 |
| Error register and status offsets | M/server/i810_reg.h:287-305,387-425; existing 2D registers.h |

The X ring-start mask is 26 bits (X/i810_reg.h:696), while Linux and Mesa's
old i810 header mask is 24 bits. Reserve the new LP ring **below 16 MiB**,
inside already mapped BIOS backing. Its start is a GTT offset, not a BAR
physical address. The existing HP ring and its private pages are untouched. REPORT_HEAD may
write the hardware-status page: borrow HWS_PGA only while both rings are
idle and HP is disabled, point it at physical reserved backing inside this
claim (Linux allocates one 4-KiB coherent page), then restore/read it back
before re-enabling HP. Never report into the firmware status page.

## Positive reservation and lifecycle

D-F3: X/i810_dri.c:477-552 delegates GART allocation and binding to AGP; it
is not a raw GTT programming recipe. This implementation therefore never
adds a PTE. The existing 2D owner positively reserves one contiguous BIOS
mapping after scanout, with reserved E820 backing, complete-table alias
checks, root/status/kernel/MMIO/scanout exclusion and registry claims for
both physical backing and the aperture mapping. Aperture capacity is not
available VRAM. No suitable mapping means software, before any 3D write.
The complete alias proof is linear in GTT entries plus region pages, rather
than rescanning all 16K entries for every page of a full-size reservation.

Reservation: 4-KiB guard + 64-KiB low ring + 4-KiB guard + 4-KiB hardware-status
page + 4-KiB guard, three guarded
native targets, then a 256-KiB immutable texture pool. Each native target
reserves twice its smallest fitting power-of-two X-major fence region plus
one guard page. Its payload is size-aligned within that reservation;
neither outer guard lies inside any fence. Pitches are 512/1024/2048 bytes.
Texture mips are linear. Canonical shadows remain packed and bounded by the
service RAM budget. Resource overflow, overlap, format, state, output aliases
and command capacity are checked before emission.

The common owner pins the current presenter mode and commits a device-keyed
`3d-i810` attempt marker outside drawing ownership. A retained marker cannot
be cleared or retried. Enter takes presenter ownership, verifies registry,
framebuffer generation and the full relevant GTT mapping, and proves both
rings idle. It disables HP, borrows disabled LP and fences, and submits only
complete qword-aligned plans with an 8-byte ring guard. UC aperture writes
are drained and the existing cache-publication boundary runs before tail.
Completion requires flush/report-head, matching head/tail, clean error
registers and the existing common-owner idle predicate. A whole-transaction 20-ms watchdog covers upload, submit and
readback; GPU polls and CPU accesses also have finite frozen-clock bounds.

D-F2 / contract B.4: the 2D driver never writes 3D state; this OS driver is
the sole writer. The shadowed baseline (no primitives or texture units; depth, alpha and
blend disabled; normal pixelization; current claimed offscreen target) is re-emitted on every safely completed path, including refusals after borrowing.
Then fences and LP registers are restored and read back, HP is restored,
and 2D idle is proved. A separate recovery deadline starts only after the
original GPU completion is proved; packet progress never renews a rendering
deadline. Unproved completion or restoration quarantines the common 2D
owner and retains all backing, mappings, state and marker. No reset or panic.
Mode loss closes admission before the 2D owner may release these claims.

Clear and color-to-linear copy are synchronous CPU operations through the
fenced aperture and canonical shadow; they are not counted as GPU triangles.
Texture upload and eviction use the generic fence-pinned LRU allocator.
The backend uploads from immutable canonical shadows and checks all guards
before a successful receipt. No partially executed draw is replayed.

## Qualification and admitted precision domain

The hook is the existing post-activation diagnostic hook; f7-13 is absent
from this base. The lead must adapt it to f7-13's background orchestration
when integrating. `3d=probe` is an exact token; ordinary boots stay unqualified.

The probe runs 84 minimum scenes at 64², then 84 scenes at the actual mode
size. Allocation, scalar work, marker persistence and logging are outside
presenter ownership; each scene is a bounded engine transaction. The matrix
covers full-target two-triangle coverage, flat/Gouraud, a sloped depth/color
plane, eight depth/alpha functions with independent below/equal/above cases, two distinct native textures, combiners,
all 36 legal blend-factor pairs, all three admitted native texture formats,
maximum 768-vertex packets, clear, copy and guards. Every transaction re-emits the shadowed
baseline and restores borrowed state, followed by the existing 2D pixel
self-check. Compare only against the typed independent scalar oracle.
Admission opens only after both scene sets and durable marker clearing pass.
Generation/mode loss closes it. The native and copied-wire capability
snapshots describe only this qualified mode and its RGB565/D16 attachment.

Q4 screen coordinates and nearest **constant-per-triangle** texture
coordinates at exact texel centers, with constant reciprocal W,
define the admitted texture domain. Formats are native RGB565, ARGB4444 and
AY88 (canonical A8); mips may be stored but nearest samples level zero.
Destination-alpha blend factors, nonconstant tested vertex alpha and alpha
references with nonzero low two bits are refused. Generic capability bits describe the nearest-center and
six-bit alpha-reference restrictions to the GL encoder without family names.
GDI selects a native texture format only when conversion is lossless and
preserves the declared alpha/combine semantics (opaque RGBA still cannot
become an RGB texture under REPLACE), once
at immutable upload; otherwise the whole GL context stays in software.

Varying/perspective texture sampling, bilinear/mip filtering, lossy ARGB8888
texture conversions, fog and stencil remain software. The sources describe
packet fields, not a measured bound on interpolation, filtering or LOD error
on these chips. The exploratory decoder exercises those packets, but cannot
supply a silicon precision envelope. No corresponding hardware capability
is advertised. Extending that domain requires an independent physical
precision probe and matching native/GL admission proof.

Quake III's ordinary base/lightmap stream needs varying projective sampling
and mip filters, so it must fall back for the whole GL context under this
qualification. H1 must report actual CPU/GPU counts and compare complete
RGB565 frames with a separate software context, as well as testing the
unqualified ARGB8888 path. A separate production GL triangle proves that the
qualified RGB565 path really reaches the packet backend.

Risks: scarce BIOS-only backing, reserved-memory aliasing, CPU aperture/fence
semantics, global cache-flush cost, full-mode upload/readback watchdog refusal,
write-only-state restoration and absent physical hardware. The fake engine
models the logical CPU aperture view; it does not emulate raw physical GTT
swizzling or establish throughput. Physical qualification remains mandatory.


## f7-bgqual: background qualification (2026-10-29)

This amendment supersedes earlier notes leaving the background-hook adaptation
pending. `i8103d_boot_diagnostic()` in `i810/i8103d_owner.c` captures the owner and mode and queues an
idle-priority kernel task; it performs no qualification in `record()`. The task
waits for the first desktop-frame notification and refuses a stale generation
before touching the engine. It uses the private shared
`render3d_probe_worker.h`/`render3d_qualify.h` mechanism, following f7-13.

Budgets are five seconds total and 1.5 seconds per gate, including scalar
reference work and scratch preparation. CPU slices yield outside presenter
ownership; hardware scenes retain the existing bounded transactions and
restore proofs. A restored overrun refuses admission, clears the fresh durable
marker with its own bounded background VFS request, and leaves a healthy engine
out of quarantine. An unresolved writer still retains its marker/resources.
The existing `3d=probe` gate, marker identity, formats and silicon restrictions
are preserved. Qualification scratch is page-backed and charged with backend
residency under the existing render3d RAM ceiling.

Intel 810/815 keeps **current-mode-only** qualification: it has no device/layout
raster-evidence cache, and its stop/generation/target-size checks revoke
admission after a mode change. It does not inherit Savage/VIA's cached Q2/Q3
results. A short Q1 recheck cannot establish an unmeasured full-size target.
The host owner fixtures cover deferred execution, stale queued work and
restored budget refusal; backend models remain host evidence, not silicon
qualification. See [research and validation](../validation/f7-bgqual.md).

The owner orchestration seam stubs a restored scene; the separate packet/runtime
models retain responsibility for actual LP-ring programming and restoration.

## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

The i810/i815 native/Mesa path already uses the live GTT/ring probe, guard checks and fault quarantine. Strict precision gates are host-fixture controls only; production comparisons are diagnostic. The unported overlay/pageflip portions remain incomplete.
