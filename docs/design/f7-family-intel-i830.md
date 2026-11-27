# Intel gen2 3D backend — Review round 1

> **Superseded for 3D (fx-i915, 2026-11-25 01:45).** The backend this document
> describes (`intel2d/intel3d*.c`) is retired; gen2/gen3 hardware 3D is the complete
> Mesa 7.11.2 classic i915 / Mesa 21.3.9 Gallium i915 client over the Linux v6.1.100
> i915 module port: [f7-family-intel-gen2-gen3.md](f7-family-intel-gen2-gen3.md).
> The GTT, publication and ownership findings below remain the reference the port's
> hand-over follows; the sections on the retired backend are history.

Date checked with `date -Is`: 2026-10-26T22:18:11+01:00. Implements **Lead amendment 1** of
[f7-22](../directives/f7-22-intel-i830.md), including D-F2/D-F3/D-F6/D-F7.
This document supersedes the earlier partial source-availability assessment.
Host models and target compilation are not silicon qualification.

## Admission and covered devices

The gen2 descriptor is `R3D_UNQUALIFIED`. Ordinary boot does not reserve a 3D
heap or grant hardware capabilities. The explicit `3d=probe` path may attach
only after the actual device passes guarded minimum/full-mode comparisons,
shadow-baseline restoration, real 2D checks and durable marker completion.
No production path grants a precision token. **All application texturing stays
software-only**, including nearest affine; the independent seam witnesses
below disprove unconditional equivalence. Unsupported state uses the existing
whole-context GL migration and remains pinned in software.

The existing 2D table remains authoritative:

| PCI vendor:device | Chip | Prerequisite |
| --- | --- | --- |
| 8086:3577 | 830M | Existing chipset-publication refusal retained |
| 8086:2562 | 845G | Qualified shared 2D owner, BIOS GTT and CLFLUSH support |
| 8086:3582 | 852GM/855GM | Qualified shared 2D owner, BIOS GTT and CLFLUSH support |
| 8086:2572 | 865G | Existing chipset-publication refusal retained |
| 8086:2582 | 915G | Gen3, excluded; separate NOT_IMPLEMENTED descriptor |

Mesa `i830_context.h:115`, `i830_context.c:84-97` describes four hardware
texture units, 2048-side textures (12 levels) and twofold anisotropy. Triangle
setup accepts XYZ/XYZW, BGRA diffuse and coordinate sets; hardware has fixed
combiners, alpha/blend, fog, D16 and D24S8 (`i830_reg.h:65-83,106-252,350-372,
442-488,528-650`). These are research limits, not advertised capabilities.

The source-backed candidate implements ARGB8888/D16, flat/Gouraud triangles,
eight depth/alpha comparisons, legal blend factors, two texture stages,
MODULATE/REPLACE/ADD/DECAL, nearest/bilinear/mip/trilinear, clamp/repeat,
shared reciprocal W and canonical ARGB/RGBA8888, RGB565, ARGB4444, L8/A8 inputs.
Its maximum candidate texture side is 256, maximum target side 1024. Minimum
native admission is 64 square; full-size admission is mode-bound. Without
precision qualification, client depth must be constant per triangle and
alpha-tested Gouraud alpha must be constant. The existing 32768 D16 span
bound remains for candidate precision experiments. Stencil, fog, polygon
offset and state outside the native contract remain software-only.

Quake III needs varying depth, texture sampling and commonly two stages, so
its complete state set currently migrates to software. Synthetic H1 fixtures
can exercise every source-backed packet under explicitly synthetic precision
flags; those flags never become production qualification.

## Primary source decisions

The missing GMCH delegate was retrieved through the read-only GitHub connector
at the pinned **Linux v6.1** tag. Earlier shell DNS and browser failures are
not a remaining source blocker. Sources are stored under ignored
`build/downloads/f7-sources/linux-v6.1-gmch/`. The worktree's former shared
`build/downloads` symlink was replaced by a local directory of links to the
same shared entries, with a local f7-sources overlay for these four files;
no shared source was written or copied wholesale.

* [Linux v6.1 intel-gtt.c](https://github.com/torvalds/linux/blob/v6.1/drivers/char/agp/intel-gtt.c):
  `733-742` encodes gen2 GPU-uncached PTEs as physical address plus VALID;
  `844-880` writes entries, reads them back, then flushes the chipset;
  `708-731` uses WBINVD plus HIC and documents proof specifically for
  855GM/845G. `789-803` locates the existing gen2 GTT window; `1191-1202`
  selects these routines for gen2. `intel-agp.h:61,64` supplies PTE_BASE and
  VALID. No new GTT control/base, global scratch replacement or chipset
  enable is imported. Unknown/valid foreign entries refuse.
* [Linux v6.1 i915_gem_domain.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/i915/gem/i915_gem_domain.c):
  `31-45,49-87,464-493` requires CPU write publication and waiting for GPU
  completion before invalidating the CPU domain.
  [i915_gem_clflush.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/i915/gem/i915_gem_clflush.c):21-27
  flushes backing pages. Ciuki keeps its single WB direct-map view, uses the
  existing gen2 WBINVD/HIC publication before TAIL, and CLFLUSH after GPU idle
  before CPU readback. No incompatible UC alias of normal RAM is introduced.
* [Linux v6.1 gen2_engine_cs.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/i915/gt/gen2_engine_cs.c):17-43
  confirms the twelve store/flush workaround already used by the 2D transport;
  `intel_ring_submission.c:877,908,991,1145,1180` confirms invalidation and
  gen2's gen3 breadcrumb selection. The supplied `intel_ggtt_gmch.c:20-50,
  92-130` and `intel_ggtt.c:1143-1190` were checked against the delegate.
* [X.Org Intel 2.21.15](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
  `src/uxa/i830_render.c:567-650,859-878`, re-emits invariant and complete
  render setup. Its `intel_memory.c:211-260` delegates allocation to libdrm;
  this release does not contain the historical `i830_memory.c` allocator.
* [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2)
  remains the authoritative packet/state source below. `i830_vtbl.c:300-365`
  explicitly emits invariant stream/transform/W state. Newer-generation PRMs
  are not gen2 evidence; no suitable public gen2 PRM was obtained.
* The read-only Resource Kit `wrkc24_3.htm:204-212`, `wrkc26_5.htm:12-28`
  describes DIB fallback and incremental display acceleration. The local
  driver-pack description is for DOS peripherals, not gen2 programming.
  No proprietary text or driver is copied.

## Exact command evidence


The implementation names only the following source-defined commands. It
does not introduce a new MMIO register, GTT mapping, reset or interrupt.

| Packet/field | Mesa 7.11.2 file:line |
| --- | --- |
| MI_FLUSH / map-cache invalidation | `intel/intel_reg.h:35-42` |
| Linear color/depth buffer info; byte pitch; base address | `intel/intel_reg.h:206-220`; `i915/i830_vtbl.c:633-639` |
| Inline triangle-list primitive and length | `intel/intel_reg.h:222-232` |
| Destination ARGB8888/D16, half-pixel biases | `i915/i830_reg.h:65-83`; `i830_vtbl.c:644-658` |
| Draw rectangle and disabled scissor | `i915/i830_reg.h:90-104,430-440` |
| Enables, write masks, blending and comparisons | `i915/i830_reg.h:106-152,178-193,323-372`; `intel/intel_context.h:471-478,506-521` |
| Color/alpha combiner operations and arguments | `i915/i830_reg.h:196-252`; `i830_state.c:903-929` |
| Coordinate mapping, transform disable and normalized wrap/clamp | `i915/i830_reg.h:257-310`; `i830_vtbl.c:322-361` |
| XYZ/XYZW plus diffuse, two-component UV | `i915/i830_reg.h:461-488`; `i830_vtbl.c:88-103,128-160` |
| Linear ARGB texture load, pitch, no mip/filter, border, cube disable | `i915/i830_reg.h:528-650`; `i830_texstate.c:161-175,186,249-309`; `i830_vtbl.c:540-555` |
| Default diffuse/specular/Z, disabled stipple, W state | `i915/i830_reg.h:58-62,510-522`; `i830_vtbl.c:304-361`; `i830_state.c:1060` |

The integer serializer converts fixed-point to IEEE single with nearest-even
rounding, including the rational normalized D16 depth. Native coordinates
already have the renderer's screen origin. No API-origin inversion is hidden
in packet encoding. Half-pixel destination biases follow Mesa exactly.


## Positive heap ownership (D-F3)

The **existing 2D adapter** is the reservation producer. For an explicit gen2
probe it computes a mode-sized heap from two guarded color buffers, one
D16 buffer, a 256 KiB texture pool and four permanent 12 KiB baseline extents.
Dimensions are at least 64 square for the minimum qualification. Each target
uses `align4096(align64(width*bpp)*height)+8192`. No existing system memory
limit is changed. The adapter records required bytes and free/reserved host
pages before allocation. Allocation failure can retain the ordinary 25-page
2D path with no renderer heap.

The producer allocates one contiguous PMM run, claims its MM_DMA ownership
and pins it bidirectionally below 4 GiB. PMM is already limited to the direct
map. The renderer backing precedes the original 25 pages (ring 16, physical
status 1, scanline scratch 8). It claims the matching disjoint aperture range
under the same registry lease, above scanout and the BIOS stolen GPU prefix.
Both physical and aperture provenance are positive owner allocations; no
valid BIOS mapping or apparently unused stolen page is adopted.

The complete GTT is checked for physical aliases of both halves. Every new
renderer slot must be invalid, and its exact previous bits are saved in
owner-allocated storage. The common start path verifies those originals,
writes only the owned entries, posts readback **before** chipset publication,
then verifies again. Stop proves GPU retirement, restores the disabled ring
and every original renderer/2D PTE, posts and flushes those stores, verifies
again, and only then releases claims, pins, pages and saved-PTE storage.
A failed stop/readback/publication retains the complete allocation and lease.

The service heap excludes the four permanent baseline extents. The texture
pool remains subject to the generic immutable-shadow, LRU eviction, queued
reference and fence rules. Every memory callback checks the generation,
claim and CPU-safety proof; application bytes never become packet pointers.

## Shared submission, restoration and lifecycle (D-F2)

There is one primary ring and one 2D/3D owner. The existing disabled-ring,
physical-HWS, secondary-ring/fence, PCI identity, scanout and chipset gates
remain. There is no reset, PCI command write, interrupt enabling, new ring,
foreign drain, global GTT takeover or arbitrary host-memory operand.

The shared bounded submit buffer is 256 words, fitting a 128-word renderer
packet plus the existing gen2 flush/breadcrumb overhead. Odd payloads get an
MI_NOOP for 8-byte tail alignment. Publication, breadcrumb, INSTDONE, ring
bounds, the 8-byte ring gap and frozen-clock polling cap remain mandatory;
HEAD==TAIL alone is never completion. One deadline bounds a submission;
recovery has a separate bounded proof window and retains backing on failure.

Ciuki's 2D path emits only blits and never writes 3D state. As the sole 3D
writer, the backend implements the lead's contract B.4 decision by restoring
its **shadowed baseline**, not reading write-only state. The normal serializer
constructs that baseline over permanent color/depth/two-texture resources,
including every affected stream, coordinate, comparison, mask, combiner and
argument; its primitive is stripped. No special invented context layout is
used. State validation occurs before memory or packet writes. Each started
transaction re-emits the baseline after a fresh idle/ownership proof; a
preflight refusal leaves state untouched. Unproved idle never licenses more
submission or CPU restoration: quarantine retains the common owner.

`intel_engine_selfcheck` performs genuine FILL and scratch-mediated COPY,
compares eight saved scanout pixels and restores them only after completion.
Activation and the post-3D callback use the same implementation, with a
single deadline, normal flush/fence/idle proof and no renderer-counter credit.
A failed check quarantines. After an unsafe failure, inability to prove the
2D path also leaves the owner quarantined.

The explicit boot hook uses the existing family `record` orchestration (f7-13
is absent at this base). It pins the presenter generation, allocates CPU
scratch outside presenter ownership, commits a keyed `intel3d` attempt marker
before 3D writes, then executes one probe case per window with preemption
points between windows. The marker is also declared for generic display
recovery. Retained/failed markers refuse admission. File I/O never runs under
presenter/engine ownership. Attachment waits for completed marker persistence,
matching generation, live ownership and qualification; only one service
attaches at a time. Detach permits ordinary client recreation. Shared stop
closes/cancels the consumer before the 2D owner can unmap or unpin backing.
Mode/generation loss invalidates admission; boot qualification is once per
boot, and another mode can remain software until reboot.

## Qualification and measured precision limits

The owner supplies disjoint canonical hardware/scalar shadows and a request
allocated off the kernel stack. All descriptors/extents are preflighted.
Scalar reference work is outside presenter ownership and yields between
slices. A case's engine work,
guards, uploads/readback, restoration and 2D check are bounded. No allocation
or logging occurs inside the critical window.

1. Minimum: 126 64-square cases for winding, flat/Gouraud, texture diagnostics,
   eight depth/alpha functions, legal blend pairs, clear/copy and shared edges.
2. Full-size: 128 cases at the actual mode, including corners, complementary
   edges, maximum 768-vertex submission and the four-frame-area work limit.
   Host owner evidence uses 96x80; separate
   H1 candidate evidence covers 640x480 and 1024x768. Neither is silicon proof.
3. Precision: 80 two-stage/filter/combiner/signed-repeat/mip/reciprocal-W
   witnesses. Every safely restored numerical mismatch retains the first
   case/resource/pixel and expected/actual values, records maximum error and
   continues collecting witnesses. A transport/ownership/check failure stops
   immediately. This diagnostic **never sets a precision bit**, even if all
   witnesses happen to agree: a complete silicon envelope is still missing.

The comparison keeps exact coverage and guards, at most two color levels and
one D16 unit. Those are existing diagnostic limits, not a measured gen2
sampling envelope. The fake's 126 minimum cases pass with 622,592 samples;
128 full-size cases pass with 1,182,720 samples (maximum color error 2).
The 80 precision cases cover 614,400 samples and expose maximum color error
**60**. First mismatch: case 0, color resource 0, pixel 120, scalar `911d3223`,
model `91383223`. All 334 completed normal windows run the 2D callback model;
the real ring self-check is tested separately through its independent model.

The scalar truncates two barycentric weights to Q16 and recovers the third
(`render3d_scalar.c:165-169`), then floors texture coordinates (`:73-88`). The
independent mathematical model can select another texel at a repeat seam;
a small coordinate error need not imply a small color error. No oracle
limit is widened. Application texture sampling therefore refuses before I/O
until a measured precision envelope and its complete predicate exist. Client
varying depth and varying alpha at comparison thresholds also refuse without
precision. Untextured qualified capabilities remain separate from potential
packet support and from the synthetic H1 flags.

## Remaining hardware evidence and risks

Source-backed ownership, baseline restoration, marker/attach/stop orchestration
and fake-engine tests are implemented. The next canonical image and real-card
qualification belong to the lead. There is no silicon evidence on this clone.
Unmeasured gen2 raster/filter/LOD behavior, physical cache-publication behavior,
full-mode transfer cost under deadlines and the retained 830M/865G gates remain
material limits. Actual-card failure must leave software admission or retain
quarantined resources; host execution is never an FPS estimate. Hardware
procedure and exact verification commands are in the implementation report.

## Source-file SHA-256

Mesa paths below are relative to `Mesa-7.11.2/src/mesa/drivers/dri/`; X.Org
paths to `xf86-video-intel-2.21.15/`; Linux paths are within the pinned v6.1
repository. No upstream C translation unit is vendored into the build.

| Source file | SHA-256 |
| --- | --- |
| `Mesa i915/i830_context.c` | `02ce9b040cc15e79f8d4a7b7fc6e532e9943a89b02766c2509c803e4d3cba2b4` |
| `Mesa i915/i830_context.h` | `31681b4fb3ec8543c8ad9e049891b6969591cd3f61796d8e094b965db0a260e2` |
| `Mesa i915/i830_reg.h` | `4fe2a675d674b010c65d2c82ca54c31e23c470ec4968291b1ea5668e28d1c292` |
| `Mesa i915/i830_state.c` | `8cb85e8022c59ef774888a312c9d3d033efbd145889dd9934d8e4939c552945a` |
| `Mesa i915/i830_texblend.c` | `90e580dad110996398b99483e37a0a6f3eb0cd286d3b30f967d192a09454a7f4` |
| `Mesa i915/i830_texstate.c` | `668bb3abb200c53fd7077b6a87a193e208cf7e74df4a6a03191df0fb0e5cedc8` |
| `Mesa i915/i830_vtbl.c` | `61ea29f81cbb8d58b0b40dbefebd3bae5509c581d16254f44e45417843be43d7` |
| `Mesa i915/i915_tex_layout.c` | `435b4e5b8b050f5565fd7fb50aef6e9e1ea032d8d9c53d62ec97b5ab46987ec5` |
| `Mesa i915/intel_mipmap_tree.c` | `34697d6c3855764271685be4d1e066499ee5adddda55cfa8096001fb40f45627` |
| `Mesa i915/intel_tex_layout.c` | `131b8630accd9308f97f285aa6f831b448a30e5a66218b23e74013d1d666d30f` |
| `Mesa intel/intel_context.h` | `191022469f52c4e42832a69d0857f4393947dca938e59604807fb057d3dd3d14` |
| `Mesa intel/intel_reg.h` | `e403b9f86aa051408113fd05a54fc79784102e8cd863af2887b51a84c9729259` |
| `Mesa intel/intel_tex_layout.c` | `131b8630accd9308f97f285aa6f831b448a30e5a66218b23e74013d1d666d30f` |
| `X.Org COPYING` | `5808e89f4b9a30afc59f335bfa8219ecf2dacb89a81d16b322bc6d92993a48fa` |
| `X.Org src/uxa/i830_reg.h` | `5d6cc5522246c78e2447df48c77fe2635d2dcc6bc544e6726507dbb366df43fc` |
| `X.Org src/uxa/i830_render.c` | `6b2bc2884fd2f439873ae2cf35d491b3714bfffe2ca8c3afb4246f6c14d1eb6b` |
| `X.Org src/uxa/intel_driver.c` | `f06994f86e886a90fe1a725ae5afad934798a286608cc6c5be689fbef67379f8` |
| `X.Org src/uxa/intel_memory.c` | `2f1ac215b02659fd11c85583d3fdbc63c5f3d4398c2975c4a3857c64e54d0346` |
| `Linux drivers/gpu/drm/i915/gt/gen2_engine_cs.c` | `66b78fe894e6f4d957e197633235fee19df8a1508975cc5a29d7b574832f7241` |
| `Linux drivers/gpu/drm/i915/gt/intel_ring_submission.c` | `957820d7efa762518641430c01a1614b82c13e7cc26e4ea3008d764ec448b083` |
| `Linux drivers/gpu/drm/i915/gt/intel_ggtt_gmch.c` | `4ec9c875e4faa71f0cb54f3d25ca3e9973a591b2aa98d6b7239a2da0d9d4ceb5` |
| `Linux drivers/gpu/drm/i915/gt/intel_ggtt.c` | `ded9fa5941afc63361e96227e1674017c3d9d3bbe458826d1e1dd5632a93abd5` |
| `Linux drivers/char/agp/intel-gtt.c` | `3ac63c308f16996682d82d915f2d1744d7c170a5ae84852668b75f04c0f9f9b0` |
| `Linux drivers/char/agp/intel-agp.h` | `cb3bce560a2a3921f516b88cf0d9e01fcf53ee837df52033ad0a84dd6e9a3faa` |
| `Linux drivers/gpu/drm/i915/gem/i915_gem_domain.c` | `62b486663fd27219f128cc3ed886268a14f8a6d2ac59aecb0bf949ce797189db` |
| `Linux drivers/gpu/drm/i915/gem/i915_gem_clflush.c` | `f6fd8f0200f4c4212203c6a00062214acc6f9c09eb68adab8fa0a0850e580e79` |

Archive hashes:

- Mesa 7.11.2: `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
- X.Org Intel 2.21.15: `7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc`.

Read-only ancillary sources (no proprietary text is copied):

| File | SHA-256 |
| --- | --- |
| Resource Kit `wrkc24_3.htm` | `d4a5b4b5e4f72b906575879331b7fbae7c0a9e2ebb1c9d2e6cb7cd91abb5bf1d` |
| Resource Kit `wrkc26_5.htm` | `4e115ceba3762aeceefe86bd40b6a242f3be0d52e35f11c44020197244f04a64` |
| Driver-pack `# Description.txt` | `202ab47270dd336b37fe80ffbe38a2471323b90b9e29ffc1591c9abe537c1171` |

## Unified harness integration audit (f7-unify2, round 2)

The auto-merged backend, owner and probe retain their existing gates. The
integration moves the old standalone H1 build into `KERNEL_FAMILIES['i830']`
and the `GL_KERNEL_FAMILY_I830` engine/replay branches. Unqualified and synthetic
precision runs remain distinct. The contract/status map now reflects gen2
UNQUALIFIED and gen3 NOT_IMPLEMENTED; application texturing remains software.
No register programming, public header or precision tolerance changes.

Primary bytes rechecked before editing (URLs and decisions in the contract):

| File / range | SHA-256 |
| --- | --- |
| Mesa 7.11.2 `i915/i830_vtbl.c:300-327` | `61ea29f81cbb8d58b0b40dbefebd3bae5509c581d16254f44e45417843be43d7` |
| Linux v6.1 `gt/gen2_engine_cs.c:17-43` | `66b78fe894e6f4d957e197633235fee19df8a1508975cc5a29d7b574832f7241` |
| X.Org Intel 2.21.15 `src/uxa/i830_render.c:574-585` | `6b2bc2884fd2f439873ae2cf35d491b3714bfffe2ca8c3afb4246f6c14d1eb6b` |
| Read-only Resource Kit `wrkc24_3.htm:204-212` | `d4a5b4b5e4f72b906575879331b7fbae7c0a9e2ebb1c9d2e6cb7cd91abb5bf1d` |

The invariant-state/flush sources confirm retaining the current baseline and
publication recipe; Resource Kit fallback is policy context, not gen2 register
evidence. No private material or upstream C implementation is copied.

The target/owner host checks exposed one additional stale-layout dependency:
`intel3d_owner.c` allocated its large request and full-mode shadows with the
class heap. Main's compile-time `KHEAP_MAX_REQUEST` check correctly rejected
the request. The integration uses the same charged page-backed probe allocation
recipe as `s3savage/savage3d_owner.c` and `mach64/mach64_3d_owner.c`, including
allocation prefixes, page rounding, backend residency and `R3D_RAM_LIMIT`.
Every probe buffer is freed through that allocator on success and failure;
no heap limit or memory reservation is enlarged. Owner fixtures validate the
allocation size/owner at free and inject request, scratch and partial-shadow
allocation failures. The existing precision refusal remains unchanged.

The adapter host fixture also defines the real `(kmalloc)` symbol with a
parenthesized name, retaining the production size-check macro at callers and
refusing runtime requests beyond `KHEAP_MAX_REQUEST`. This only adapts the
old fixture to main's existing heap contract.

The same audit found that the 2D owner's GTT snapshot is larger than the class
heap at full modes (`intel3d_heap_bytes(width,height)/1024` bytes). Its storage
now uses `desktop_buffer_alloc/free` charged to MM_IO_REQUEST; the exact byte
count follows it through safe release, DMA-allocation fallback and pin/claim
rollback. GPU backing, PTE contents, chipset flushes and unsafe-retention
rules do not change. Adapter fixtures exercise 640x480 and 1024x768 heap
preparation, snapshot/DMA allocation refusal and pin failure, and verify
snapshot bytes/owner and complete release. Their larger synthetic backing
models these modes; no production RAM, VRAM or heap limit is enlarged.


## f7-bgqual: background qualification (2026-10-29)

This amendment supersedes earlier notes leaving the background-hook adaptation
pending. `intel3d_boot_diagnostic()` in `intel2d/intel3d_owner.c` captures the owner and mode and queues an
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

Intel 830–865 keeps **current-mode-only** qualification: it has no device/layout
raster-evidence cache, and its stop/generation/target-size checks revoke
admission after a mode change. It does not inherit Savage/VIA's cached Q2/Q3
results. A short Q1 recheck cannot establish an unmeasured full-size target.
The host owner fixtures cover deferred execution, stale queued work and
restored budget refusal; backend models remain host evidence, not silicon
qualification. See [research and validation](../validation/f7-bgqual.md).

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

The active gen2/gen3 path is the unified i915 module described in f7-family-intel-gen2-gen3.md. Its ordinary desktop worker/first OPEN now performs functional admission; no hardware-check-page prerequisite or colour oracle remains. Historical chip-evidence holds do not apply.
