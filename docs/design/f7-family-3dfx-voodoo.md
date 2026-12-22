# 3dfx Voodoo family (f7-28)

## fx-tdfxfin Part 4: original initialization continuation (2026-12-20)

The next dependency closure is the complete original per-chip register
bring-up and information/sizing routines in pinned Glide
[`cvg/init`](https://github.com/sezero/glide/tree/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init)
and `sst1/init/initvg`. The original `info.c` renders and reads the owned
LFB to measure memory; its chip-specific branches must execute rather than
using the former common transcription. Keep instance-local sum tables,
checked register/LFB/configuration access, original retry counts and the
owner's latched errors and bounded waits. Clock arithmetic crosses the
existing hash-checked original PLL table service; it grants no additional
device authority. Source adaptations and verification are recorded in
`third_party/glide3x/ciuki/PATCHES.md` and the Part 4 report. This work does
not itself establish physical qualification or close explicit multisample,
arbitrary LFB event capture or inherited active SLI/AA admission.

Review round 2 supersedes the implementation status in the initial research
and Review round 1 checkpoints below. The family now nominates a reduced
`R3D_UNQUALIFIED` direct-register backend. It remains software-only until the
current device/mode/generation completes the owner probe and durable marker
clear. No real-card qualification is claimed. The wider private plane encoder
is exercised by the host oracle; production sampling admits exact constant
nearest coordinates and shared constant reciprocal W only. Bilinear/mip LOD
precision, general perspective sampling and the full Quake III state set
remain software-only. The final section records those limits and evidence.

## Sources and repository comparison

The register source is [sezero/glide, pinned commit
2f226f0f9225ce8ee83e6a4a7042981e719d19ee](https://github.com/sezero/glide/tree/2f226f0f9225ce8ee83e6a4a7042981e719d19ee).
References below use repository paths, with `H3` meaning
`glide3x/h3` and `H5` meaning `glide3x/h5`. Downloaded research files are
under `build/downloads/f7-sources/glide/`, named `<h3|h5>-<basename>`.
They are not vendored into runtime code. The source manifest below records
the exact bytes retrieved with the GitHub connector, including SHA-256.
Shell DNS could not resolve GitHub; the browser cache could not retrieve the
pinned files. The connector resolved the exact pinned commit successfully.

`gsstdef.h` is not the actual register map: it includes `incsrc/h3regs.h`
and `incsrc/h3defs.h`. In particular, the H3/H5 `h3regs.h` declarations
must not be confused with one another.

The local Mesa 7.11.2 `src/mesa/drivers/dri/tdfx/tdfx_context.c:267-289`
establishes one TMU for Banshee, two for the other chips, 9 texture levels
on Voodoo3 (256 maximum) and 12 on Napalm (2048 maximum).
`tdfx_context.h:187-203` supplies the PCI identities.
Mesa is a Glide client, not a register-programming reference.
The draw calls are in `tdfx_tris.c:77-92,578-704`; vertex layouts in
`tdfx_context.c:365-426`; clear/depth/stencil calls in
`tdfx_render.c:94-165`; per-unit uploads in `tdfx_texman.c:726-802`.
The [Mesa release archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
is the provenance of the existing read-only source tree.

The existing `tdfx/driver.c` matches only 121a:0005 and 121a:0009, uses
BAR0 for MMIO, BAR1 for VRAM, and refuses VSA multi-chip/SLI/AA configurations.
Consequently the target is Voodoo3 and **single-chip** VSA-100; this does
not claim support for a normal multi-chip Voodoo5 board. Banshee 121a:0003
needs a separate lead-approved 2D match extension. No match is changed here.

The accessible `third_party/` tree contains no 3dfx documentation or driver
pack. The read-only Resource Kit `wrkc24_3.htm:204-212` was checked: unsupported
operations fall back to its DIB engine, and failed initialization preserves
a software display path. No private book text is copied here.

## Engine and API envelope

H3 `incsrc/h3regs.h:204-368` and H5 `incsrc/h3regs.h:278-456`
describe fixed-point parameter planes, floating-point parameter planes,
the hardware vertex setup interface, texture state, framebuffer, depth,
fog, alpha test and blending. H3 `incsrc/h3defs.h:160-260,298-462,500-532`
defines the associated bit fields. H5 additionally exposes 32-bit colour,
24-bit depth and stencil (`incsrc/h3defs.h:116-184`), extended combine
state and larger texture addressing.

The intended common vertex input is X/Y Q16.16, RGBA8, D16 and shared
reciprocal W, with two S/T pairs. The hardware takes IEEE floats through
setup registers or packet 3. Integer-only, ties-to-even conversion is
required in kernel code; no FPU use is permitted. Q4 raster coverage,
reciprocal-W limits, texture coordinate wrap, LOD and interpolation error
must be measured rather than inferred from the float input format.

Both chips have two TMUs. H3 native texture formats include RGB565,
ARGB4444, alpha/intensity and palette/NCC formats (`h3defs.h:169-188`).
H5 adds 32-bit texture formats. The canonical service decodes all client
images into ARGB8888 RAM shadows, retaining the original format tag.
Quantizing those shadows for H3 cannot be hidden: the precision comparisons
must explicitly account for its RGB565 render target and supported texture
format. Unsupported combinations select software for the whole context.

The current shared service has `R3D_MAX_SIZE=1024`, `R3D_MIPS=11`, and
`render3d_texture_shape()` rejects textures larger than 1024. It exposes
D16 only; the GL encoder refuses D24. Fog and stencil have no corresponding
request state. Thus a claim of a full VSA-100 OpenGL feature set or 2048
textures cannot be implemented solely in this family directory. These are
shared-interface follow-ups, not capabilities to advertise now.

Blend factors must be mapped by source/destination role. `A_COLOR` means
destination colour for the source factor and source colour for the
destination factor; it is not an arbitrary enum ordinal. H3 has no
destination alpha when the auxiliary buffer holds depth. Refuse DST_ALPHA
and inverse DST_ALPHA there. Alpha compare functions map to the vendor
LT/EQ/GT mask (`H3 h3defs.h:434-462`); the service enum order differs.
Two-stage MODULATE, REPLACE, ADD and DECAL require actual TMU/FBI combine
packing and differential tests; a capability mask is not proof of support.
H3 `glide3/src/gglide.c:466-504` additionally restricts the alpha-channel
source and destination blend factors to ONE/ZERO, while RGB factors are
separate. Passing the public blend enum into every factor field would
therefore be incorrect even where RGB blending is supported. H3's lack
of target alpha must be reflected in the reference/admission policy.

## Submission and restoration

Direct register submission is present in the pinned H3 source:
`glide3/src/fxcmd.h:160-168,1129-1157,1229-1338` implements FIFO-room
checks and direct register/group writes when `USE_PACKET_FIFO` is false.
H5 has the corresponding branch. This establishes a source-backed
alternative to a VRAM command ring; it does not by itself validate a
complete new triangle/state/texture sequence. Prefer direct MMIO once
those sequences have an independent decoder and real-chip qualification.

The CMDFIFO alternative is specified by H3 `glide3/src/fifo.c:850-1017`
and `incsrc/h3regs.h:124-161`: room is bounded by both read pointer and
end of buffer, wrap emits a jump, one slot is withheld, and the read
pointer is a VRAM address. H3 `fifo.c:1070-1095` samples it around a
status read. No CMDFIFO, AGP or bus-mastering is enabled by this work.
Any later ring must be wholly inside the claimed VRAM heap.

The preparatory transport uses the existing 2D signature: free slots are
`STATUS & 31`, NOP is 0x200120, completion requires three consecutive
not-busy observations after the ordered NOP. Sources: H3
`incsrc/h3defs.h:96-108,1272-1278`, `incsrc/h3regs.h:290`, and the
existing Haiku-derived `tdfx/engine.c:90-143`. Every poll has a clock
deadline and a finite read cap even when the clock stops. Dead MMIO,
clock reversal, delay failure or exhaustion returns an error. It never
resets the engine or changes clocks, scanout, memory control or PCI state.

The helpers use exactly these MMIO registers; no draw/state packet exists
in this checkpoint:

| Register | Offset / access | Pinned source |
| --- | --- | --- |
| IO `status` | 0, read only | H3 `incsrc/h3regs.h:50-53`; H5 `incsrc/h3regs.h:115-118` |
| `nopCMD` | 0x200000 + 0x120, write zero | H3 `incsrc/h3regs.h:215-290`, `h3defs.h:1276`; H5 `incsrc/h3regs.h:285-360`, `h3defs.h:2095` |

Save/restore must include every touched FBI/TMU state register, texture
base/LOD/combine, setup state, colour/depth base/stride/clip and H5
render/stencil/extended combine state. Command registers are not saved and
replayed. A successful restore must itself be drained and compared under
the writable-bit masks. If an idle proof fails, do not perform CPU VRAM
access or unsafe speculative restore: quarantine both engines, retain the
claims and marker, and report restoration as failed. A timeout is never
reported as a successful contained probe.

## VRAM and colour depth

Use one page-aligned, registry-claimed heap after the entire live 2D
framebuffer mapping, before cursor/firmware reservations, and excluding
every live MMIO reservation. The pure planner requires those exclusions
as input; it cannot establish ownership. Each colour/depth/linear-copy
allocation has a page guard on both sides. Pitches are padded to 16
bytes, kept within the vendor 14-bit linear-stride field. The proposed
layout holds two colour targets, one depth target, one XRGB8888 copy, and
two disjoint TMU partitions, each with outer guards and at least 128 KiB
of payload (at least 256 KiB total).

H3 colour/depth payloads use 2 bytes per pixel; H5 32-bit colour/depth
use 4. H3 base addresses are 24 bits (`h3defs.h:515-532`), H5 26 bits
(`h3defs.h:1027-1044`). These are address-field bounds, not discovered
VRAM sizes. The planner clips them against the caller's measured extent.
It neither changes the 2D driver's conservative 32 MiB VRAM policy nor
allocates host memory for device commands.

The TMU partition requirement comes from H3 `glide3/src/gsst.c:1171-1195`:
non-UMA mode splits the texture pool and assigns independent offsets.
`ditex.c:540-605` returns per-unit min/max addresses. The current service
has one texture allocator and one offset per resource. The eventual
backend must supply safe per-unit residency/duplication, fenced uploads
and eviction with canonical shadows, including one texture bound to both
units. Merely dividing a heap in a plan does not implement residency.

H5 explicitly supports ARGB8888 (`glide3/src/gsst.c:1543-1570`,
`incsrc/h3defs.h:116-145`). H3 renders RGB565. The existing 2D port only
uses same-format blits; H3 `glfb.c:667-805` is CPU LFB copying, not proof
of a hardware RGB565-to-XRGB8888 blit. The official X.Org release/cgit
endpoints were inaccessible during research, so that conversion remains
unproven. The conservative **proposed** H3 admission restriction is an
RGB565 scanout plus explicit CPU conversion of owned offscreen colour
shadows after an idle fence. No 32-bit H3 scanout admission is justified.
The helpers implement deterministic truncation/bit-replication conversion,
not an accelerated conversion blit. The framebuffer-format predicate and
format ranking must be integrated before hardware admission.

## Qualification and capability publication

Q1 uses <=64x64 owned colour/depth surfaces, Gouraud and textured
triangles, clear and copy. Guard pages and saved registers are checked
after every phase. Expected pixels come from the scalar reference and
the family precision envelope; no software rasterization may supply the
claimed hardware result. Missing coverage or wrong texture quadrant fails.

Q2 repeats clear, texture, perspective and copy at the current mode size,
in bounded chunks with independent save/restore. Q3 measures the existing
23 sampling families, including filter fractions, LOD, two stages, alpha,
blend factors and REPEAT. Unsupported features are explicitly refused;
their masks remain zero. Tolerances remain the common contract's: no
wider acceptance band may be invented to make H3 pass.

This needs a lead decision before H3 qualification is implemented. For
example, a scalar constant red channel of 4 becomes 0 after RGB565
packing; the 4-level error exceeds both the Q1 +/-2 channel check and
the sampled-colour one-final-level envelope. Comparing the result to an
explicitly RGB565-quantized scalar target would define different target
semantics; it must be recorded as a contract decision, not slipped into
the test oracle. Until resolved, no H3 qualification pass is claimed.

Q4 publishes only successfully measured features for the current
device/generation/mode, with framebuffer format, texture budget,
`max_pixel_work` and whole-context fallback. The private backend and
capability query must share this predicate. Native GL and opengl32 must
receive the same snapshot; family names stay in the family directory.

Qualification starts only after a fresh durable `3d-tdfx` marker with
121a:0005 or 121a:0009 is committed, after a registry claim and presenter
pin. Missing/retained/unwritable markers refuse before the first write.
Clear the marker only after successful restoration. The current checkout
has the synchronous Savage record hook, not the f7-13 background job.
The lead must adapt that hook if f7-13 lands before integration. Never run
the long full-size/precision work while holding display locks.

## Quake III, risks and completion gates

The intended H1 replay covers textured Gouraud geometry, depth compares,
alpha test, blend, lightmap multitexture, mipmaps and perspective.
Voodoo3 needs RGB565, texture dimensions <=256 and a measured 16-bit
precision policy. VSA-100 has the hardware features for the intended
state set; this is research metadata, not a tested implementation.
Unqualified chips and any refused shader select scalar for the entire
context, with explicit GPU/CPU counters.

Remaining implementation gates: state/draw/texture encoders; independent
rasterizing engine model; differential and validator fuzz suites;
TMU residency and eviction; source-backed copy; owner claim/marker/loss
lifecycle; Q1-Q4 and capabilities; H1 replay and GPU/CPU counts. The
preparatory pure helpers and bounded status transport alone close none
of these acceptance gates. The family descriptor must remain unchanged.

Risks include restored-but-unreadable write-only registers, H3 colour
quantization, H5 depth scaling, setup/subpixel conventions, texture cache
invalidation, single-chip versus SLI topology, and shared API limits.
No reset, panic, AGP or speculative undocumented register write is an
acceptable recovery mechanism.

## Licence handling

The Glide source headers and `LICENSE` retain the upstream 3dfx notice
in the ignored downloads. No whole Glide source file is compiled,
included or redistributed as runtime code. The new helpers are original
CiukiOS code using register facts and carry source citations. Any future
copied programming fragment must retain the 3dfx notice and ship its
licence; do not label such a fragment GPL-only or MIT. No `.c` inclusion
or external library vendoring is introduced by this checkpoint.

## Hardware evidence procedure

After the remaining gates pass host testing and lead review, the lead
builds the canonical image and records SHA-256. On each eligible real
card, boot the explicit `3d=probe` path with durable logging, collect PCI
identity/revision/topology, detected/reserved VRAM, mode/format, every
Q1-Q4 record, precision samples, restoration results and marker outcome.
Exercise whole-context fallback, repeated mode revocation, texture
eviction and a forced refusal; inspect guards and the original 2D
framebuffer. Retained markers require administrator clearance after
investigation. Voodoo3 and single-chip VSA-100 require separate evidence.
No host result, emulator or persisted previous pass qualifies a new boot.

## Review round 1: binding decisions and guarded direct-register experiment

D-F1 resolves the RGB565 oracle question above: compare RGB channels in
5/6/5 units against the quantized scalar attachment, with at most one unit
of error; alpha is opaque and destination-alpha blend factors are refused.
The dependency `e4d880f96` was inspected read-only (`savage-default-formats.md`
and its f7-12 directive). Its typed RGB565 colour/linear resources and scalar
normalization are absent from this worktree. This experiment therefore does
not attach a two-byte physical target to the existing four-byte public
colour resource or advertise it to GL. Integrate the dependency first.
The earlier unanswered precision-policy question is superseded by D-F1.

D-F2 supplies the restoration rule for write-only triangle/parameter state:
the exclusive owner must supply a valid baseline shadow before entry. Every
transaction that writes the engine re-emits that baseline, drains, checks
all allocation guards and invokes the owner's independent 2D self-check.
Unrecoverable wait/restore/guard failures invoke quarantine and retain the
claims/marker; they never authorize CPU access after an unproven idle.
Validation refusals happen before entry or any device/memory write.

The new experiment encodes an untextured, single-triangle subset directly
into the fixed-point planes: vertices are Y-sorted, Q4 coordinates, RGBA
12.12 and Z 20.12 (H3) or 28.4 (H5). Native D16 expands to
`(z << 8) | (z >> 8)` for the H5 24-bit physical depth plane, with rational
round-to-nearest D16 recovery on readback. Pure encoding refuses degenerate
or unrepresentable gradients before emitting. Depth spans are bounded to
16384 native units; varying-depth comparisons are limited to ALWAYS/NEVER.
Other depth functions require constant depth. Nontrivial alpha comparisons
require constant alpha or flat shading. These restrictions prevent a
one-unit interpolation discrepancy from changing fragment acceptance.
No tolerance was widened. SGRAM uses native colour/auxiliary fastfill.
For SDRAM, use the explicit auxiliary-as-colour workaround in H3
`gglide.c:853-955` and H5 `gglide.c:1722-1902`: disable auxiliary writes,
clear colour if requested, point the colour base/stride at the owned depth
payload, encode the 16-bit depth as RGB565 channels (H3) or the 24-bit depth
as raw colour (H5), fastfill with dither/chroma/stipple disabled, then restore
the colour base/stride before geometry. All touched registers are already
in the shadow whitelist. H5 render mode follows `gsst.c:4059-4080` and
`distate.c:2367-2378`. The fake models both memory types separately and
rejects direct auxiliary fastfill on SDRAM. Colour, fog, alpha, clipping,
linear colour/auxiliary bases/strides and H5 render/stencil/combine mode
are explicit. Dithering, texture, fog, stencil, AA and culling are disabled.
Depth and alpha compare enums map explicitly to the vendor LT/EQ/GT masks.
H3 blend factors map by operand role and never read destination alpha;
H5 currently accepts only disabled blending or ONE/ZERO because the native
scalar blends alpha with RGB factors while the H3-compatible alpha fields
have a narrower set. No false alpha-factor equivalence is assumed.

Triangle launch polarity is corroborated by the pinned older SST1
`glide3x/sst1/glide3/src/gdraw.c:1879-1884` (fixed command -1/+1) and the H3
register map. That older engine is not evidence that this complete sequence
is qualified on H3/H5 silicon. The experiment has no production caller.

Every emitted register is in the following whitelist (offsets relative to
0x200000). Parameter/command registers are **not** read as saved state.
The caller's baseline is a complete software shadow, not guessed readback.

| Registers | Offsets | Primary source |
| --- | --- | --- |
| vA/vB/vC | 008..01c | H3 `incsrc/h3regs.h:204-219`; H5 `:277-290` |
| RGBA/Z, X and Y gradients | 020..030,040..050,060..070 | H3 `h3regs.h:220-247`; H5 `:291-318` |
| triangleCMD | 080 | H3 `h3regs.h:249`; H5 `:320` |
| fbzColorPath, fogMode, alphaMode, fbzMode, lfbMode, clips | 104..11c | H3 `h3regs.h:282-288`; H5 `:352-358`; H3 `h3defs.h:298-378,434-462` |
| nopCMD, fastfillCMD, zaColor, c1 | 120,124,130,148 | H3 `h3regs.h:290-301`; H5 `:360-371` |
| colour/auxiliary bases and strides | 1ec..1f8 | H3 `h3regs.h:315-318`, `h3defs.h:515-532`; H5 `h3regs.h:388-391`, `h3defs.h:1027-1044` |
| renderMode, stencilMode, stencilOp, combineMode (H5 only) | 1e0,1e4,1e8,208 | H5 `h3regs.h:385-399`, `h3defs.h:116-184` |

The independent host engine decodes those registers and rasterizes parameter
planes, never calls the scalar renderer, and observes every MMIO/VRAM write.
The production scalar supplies the separate differential oracle. Tests cover
both chip models, quantized RGB565, depth and alpha comparisons, flat/Gouraud,
blend mapping, conversion copy, malformed states/commands, shadow restore,
guards and bounded fault paths. The shared service also runs a textured
software request with unimplemented nomination and proves zero device
emissions and zero hardware capabilities. These are experiment tests; they do not
establish Q1-Q4 admission or a real-card register programming sequence.

Local primary Glide sources are now readable under the lead's cache. The
X.Org 1.5.0 archive is also available and inspected without redistribution.
Crucially, H3 `fxglide.h:1105-1127` has an eight-word texture post-flush in
packet mode, but **empty** non-packet flush macros. H3 `gtexdl.c:1356-1371`
explains that the documented NOP does not work on Banshee and uses a texture
base inversion plus 2D NOP; `gtex.c:1384-1388` builds those packets. The direct
state-write branch alone is not evidence that a cache-safe replacement of
resident texture data is implemented. No textured state is admitted by this
experiment, and no software rasterization is counted as GPU execution.

X.Org `tdfx_accel.c:119-159,428-458` programs the same pixel format into
source and destination; this supplies no new format-conversion proof. The
experiment's RGB565-to-XRGB copy is CPU work after an idle fence and is
reported as such. Also, H3 `h3defs.h:1268-1279` places the second TMU bank at
3D+0x1000. The existing 2D MMIO claim ends at 0x201000, before TMU1's
texture registers. A real owner must reserve/map the extra page explicitly;
the experiment never writes that bank or widens the mapping silently.

Because Q1 requires a textured triangle and Q3 includes sampling witnesses,
the candidate deliberately cannot produce a qualification pass. The existing
family descriptor remains `R3D_NOT_IMPLEMENTED`; production nomination,
registry/marker owner integration and H1 acceleration still require the
complete sampling/upload/residency path and f7-12 integration. This is an
explicit incomplete acceptance gate, not a request to change scope or a claim
that Voodoo hardware lacks the features. The earlier source-access blocker is
resolved; the backend implementation itself remains unfinished.

## Source manifest

The following manifest is generated from the research downloads.

| Local file | URL | SHA-256 |
| --- | --- | --- |
| `LICENSE` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/LICENSE) | `a65ccd270f7b418cbe3afce7ca385560d4dc87adeff3c55dcd717c425c320161` |
| `h3-distate.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/distate.c) | `3725ff8fee77a1d2a47f9a817e556e43e0afa968fdc18b6bcb466aa01ee36977` |
| `h3-distrip.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/distrip.c) | `cd6a8b837648b5d65780abff9c8fa40006463232cc55d393f7b1f57fd6fdde14` |
| `h3-ditex.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/ditex.c) | `a35ea9b992b09337b1952813b1c0e7c2f5ce0400362d87e96c8d1421cd314f01` |
| `h3-fifo.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/fifo.c) | `4404012bc4e55ab554f94d12cad98f08cff4127df94858d5cb184fb8fcdb13bb` |
| `h3-fxcmd.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/fxcmd.h) | `1751b17bd29b2a462555e26808b97e5ef2174c4e93eb4a75ecc68a4e70b67297` |
| `h3-fxglide.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/fxglide.h) | `639479bba7d75a7b193aa9eb544f10f4065a0cf59fcb1a4cf0eadfb1d750a3cd` |
| `h3-gdraw.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gdraw.c) | `1ca0cd5a5766f560f305f7e8bf32109be5abe7667bcdae90245223aab39944a7` |
| `h3-gglide.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gglide.c) | `7a36ca3e185926e2c7de22e872bdc94406b70d8ebb9155613e6fb9858610b8ef` |
| `h3-glfb.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/glfb.c) | `451ecf67cee1e330460da53beda238296e57ccb4d1dc3780a5e5519b4a915445` |
| `h3-gsst.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gsst.c) | `11f14a0e0df145d5d64e2f7fff850482ce08bcd43f40cb3af8cd3192a7f897fa` |
| `h3-gsstdef.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gsstdef.h) | `3fa1ffbd6bc76be616616daa663219de2a9037be5da0785f451037df90fb7fed` |
| `h3-gstrip.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gstrip.c) | `6d4bce958028097d9b28c9421ba0fe6828e87f65112447339ec9dc65d438ee04` |
| `h3-gtex.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gtex.c) | `e290e9fbe64fce229ccde7d3446c728a027d04c5a12e3a9e7b87643edfd468fe` |
| `h3-gtexdl.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gtexdl.c) | `398e171ef4c5fa6e3d8aeeea73a8b0a171729db25283b8cabb83b07110c0771c` |
| `h3-gxdraw.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gxdraw.c) | `5a6fd5fa8f5f80ac6ce6f40476a040ae763c24e3967b460c4849a4f6d936144a` |
| `h3-h3defs.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/incsrc/h3defs.h) | `3f7976a841c323299e07d139914f4f8113cb387bf8d4bc67c2ff28b67ea5461d` |
| `h3-h3regs.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/incsrc/h3regs.h) | `b72922075cdda558e255e69d927bf950ab55c874357942c8e8cffd7ad757dbab` |
| `h5-distate.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/distate.c) | `3a80c4affbe15e9dec0b6cfc3462f729eb087bb2ebf83745f03ed83efdbf829c` |
| `h5-fifo.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/fifo.c) | `292d31ff3a4a3b93f1a507f4ed468e3bf819a92951613513c6be18d3bc05c2f0` |
| `h5-fxcmd.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/fxcmd.h) | `27a923e75a636cafe9eae41101682479e76fbb36a906de3c2ec0facef996d303` |
| `h5-fxglide.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/fxglide.h) | `ec302c566fbaa34a85cd92747d8b2bb4c7ca4c89786d32451ba57335ab250a19` |
| `h5-gdraw.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gdraw.c) | `81f1b14f57275f04b30bfbde919675ff2cfe78a4576166c0a766a767326fd097` |
| `h5-gglide.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gglide.c) | `c984ef65f755f0797ab6937857813674bb3947a0f37223de2cb98158e3ea2929` |
| `h5-gsst.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c) | `e2c6cac0575ca175713d5d42072959b16ef7981be59724df9c8bfb98bb75b1ed` |
| `h5-gsstdef.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsstdef.h) | `0edc47d8ceff0a45412e85dabafa38e292c6b2945f93e38e5120422567ab8ef3` |
| `h5-gtex.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gtex.c) | `119e2a42c5c4b45123627325dd09a2aed9c804f1e01d1bbf97ed1a7dbf252b17` |
| `h5-gtexdl.c` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gtexdl.c) | `0d2346a7600728673522b63c38487d4b7c5f439160498b7bf9ef7771ee1eee13` |
| `h5-h3defs.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/incsrc/h3defs.h) | `4a86a40e13a8159b9fdfdea09e165b7bac1f1e25e236ba83f4b675e8bf036e6a` |
| `h5-h3regs.h` | [pinned source](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/incsrc/h3regs.h) | `1b6b5eed3fec627c09e91f50eb2df9d5efb0b7dc109e64417e54329cd4b070da` |

Existing read-only Mesa 7.11.2 files (local extracted bytes):

| File | SHA-256 |
| --- | --- |
| `tdfx_context.c` | `8d0f9401baf38097e571913e4c1001e9e4476db4e3434932d5aa6bdacb323900` |
| `tdfx_context.h` | `5e177200ee214abf4bd0b228edaac85f1530e4298d61740317f616644ceb7edd` |
| `tdfx_tris.c` | `aa6f60f148da0662dbb00c97d285614cb9bee5a8e28fb0712f98637f4e1c145a` |
| `tdfx_render.c` | `f016715a599d828cd1149b05700a648e003c137287b08f72fa34497c6e15cbe4` |
| `tdfx_tex.c` | `bb0d8f67052b519cebab6585328b50e0c02cac724ebdc6aa84632709d85c1a92` |
| `tdfx_texman.c` | `c0eb216793ec132afefa0187d11a53319e0c3d8e03dfc7c6386b97c035def003` |
| `tdfx_texstate.c` | `bfebf97dafb2985d970806e184c7ede389c68fe4f2585570081d74380f823ece` |
| `tdfx_state.c` | `d78b4e161f13370817ff663565648577dfea717b8d212ccbc00f64eda71c1655` |

Linux v6.1 corroboration: `drivers/gpu/drm/tdfx/tdfx_drv.c:47-73`
registers the legacy mmap/ioctl file operations and contains no
family command submission interface. It cannot supply a 3D encoder.

| File | URL | SHA-256 |
| --- | --- | --- |
| `tdfx_drv.c` | [v6.1 source](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/tdfx/tdfx_drv.c) | `d0d1d3b8ee9efac98f2abf4e6a6cb888797c93dcf599377556f4a5eb6f3eb498` |
| `tdfx_drv.h` | [v6.1 source](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/tdfx/tdfx_drv.h) | `be50bb3614740731dbd47e357b5dbd0671e56c1c22fc9d50218a34c8391be3ab` |

## Review round 1 source checksum supplement

The 30 pinned Glide files and eight Mesa files in the manifest above were
rehashed against the lead cache; all 38 match. No source-access blocker
remains. Browser retrieval of pinned Glide/X.Org returned cache misses; the
official Mesa archive index was reachable. New citations use these bytes:

| File | Primary provenance | SHA-256 |
| --- | --- | --- |
| `glide3x/sst1/glide3/src/gdraw.c` | [upstream](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/glide3/src/gdraw.c) | `888be4884d89d4bfaa48f0a959c0a1c1804b06736e856bf6efeba46adaaac93c` |
| `xf86-video-tdfx-1.5.0.tar.bz2` | [upstream](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2) | `2f4580e1f66901dd578d6e1f73df8150fd4b8480eb0c9653d4c5d8e0f8e78561` |
| `tdfx_accel.c` | [upstream](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2) | `c31d5f163ad57f9770fc06c7cf4242de01b75fcd1c8f8356447ebed865b2adc9` |
| `tdfx.h` | [upstream](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2) | `942e69aec2e3c1b073dab72d907b2c7e80438b845d509c3cdbcdd4e641b04103` |
| `tdfxdefs.h` | [upstream](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2) | `379a44ff62b7c1fbf1912ca4d957074941d9f7ed95fea51fe864e690c70ee0df` |
| `wrkc24_3.htm` | Owner-provided read-only Resource Kit; no text redistributed | `d4a5b4b5e4f72b906575879331b7fbae7c0a9e2ebb1c9d2e6cb7cd91abb5bf1d` |


## Review round 2: implementation contract

This round uses D-F1's typed RGB565 attachments (the compatible 6/7 resource
ordinals from f7-12) and opaque canonical shadows. Public records retain their
existing shape. D24/stencil and the f7-12 GL format-ranking integration remain
separate dependencies; no guessed D24 or 2048-texture capability is published.

Texture submission uses direct registers, linear VRAM and the exact semantic
sequence in pinned H3 `gsst.c:871-891`: 2D NOP/GO before the CPU upload, inverted
TMU base, broadcast 3D NOP, restored base, 2D NOP/GO afterwards. H3
`gtexdl.c:1238-1249,1318-1371` establishes linear LFB upload and the need for
this flush even with idle and immutable handles. Non-packet macros being empty
is not taken as proof that flushing is unnecessary. Every command reserves
FIFO room. No CMDFIFO or bus mastering is enabled. This is a new direct-MMIO
implementation of the packet's register semantics, requiring real-chip Q1-Q4.
The 2D command register is 0x100070 (H3 `h3regs.h` SstGRegs, command);
NOP/GO is 0x100. TMU0/1 are 3D+0x800/0x1000 (H3 `h3defs.h:1269`).
TMU texture mode/LOD/detail/base are at bank+0x300..0x30c (H3
`h3regs.h:359-366`); S/T/W and gradients are bank+0x34..0x3c,
0x54..0x5c,0x74..0x7c (`h3regs.h:220-247`). Their formats are 14.18,
14.18,2.30. Fixed planes are normalized together before conversion.

Each texture's service reservation represents two equal physical reservations,
one in each disjoint TMU half. Both contain guards and the same immutable
canonical image, so binding one texture to both units is safe. The service's
existing pinned-reference LRU eviction supplies lifetime fencing; uploads occur
after idle and are flushed before sampling. No resource pointer is retained in
an independent residency cache. Square power-of-two textures 4..256 are the
initial envelope. H3 uses source RGB565/ARGB4444, H5 also native ARGB8888.
Linear mip addresses subtract the hypothetical larger levels as in H3
`ditex.c:459-490`; H5 retains the 256-coordinate convention for non-big textures
(`gtex.c:2850-2909,3738-3759`). Unsupported rectangular, mip/filter/combiner
states must refuse before writes; their shared scalar implementation remains
available. A reduced envelope is permitted by B.5, never a wider tolerance.

The runtime owner extends the MMIO claim by one page, reserves the heap from
an inventory snapshot above the complete framebuffer mapping and below the
cursor reservation, and uses the existing presenter pin/attempt marker hooks.
The old synchronous diagnostic seam is used because f7-13 is absent here;
lead integration must move it into the common background budgeted worker.
The baseline is a driver-owned write-only shadow per D-F2; each transaction
re-emits it and executes an independent offscreen 2D readback self-check.
No scanout or clock register is changed. Loss retains claims and markers.
Qualification must be bound to identity, framebuffer format, mode and generation;
Q1/Q2/Q3 results alone never bypass marker clearing or publish Q4.


### Review round 2: implemented envelope and containment

The production `render3d_backend` validates the complete request before entry.
All triangles' gradients are preflighted; a late invalid triangle emits nothing.
Valid coordinates outside the family envelope return `EOPNOTSUPP`. Public
RGB565 colour/linear resources use the f7-12 ordinals 6/7; canonical shadows
are normalized at creation, upload and every scalar fragment/clear. No ABI
record size/version changes. The new constants have independent oracle rows.

The mirrored texture reservations divide the logical allocation's offset and
size by two in each TMU half. Uploads fence before CPU access and execute the
source-backed base-inversion flush afterwards. Immutable RAM shadows and the
shared pinned-reference LRU provide eviction/reload, without retaining stale
resource pointers. One texture can occupy both TMUs. Host tests exercise
maximum-size eviction, native RGB565/ARGB4444 and H5 ARGB8888/RGBA8888 storage,
and scalar differentials. Small/rectangular resources and mip-filtering states are refused;
they are never silently converted to a different sampling state.

The source declarations specify filter/LOD controls, but do not give a bound
for address rounding or fractional bilinear/mip interpolation sufficient to
prove the common 1/16-texel/1/16-LOD envelope. No numerical filter precision
is invented in the fake engine. Production nearest sampling is therefore
constant per triangle: normalized W is exactly 1/4, S/T have exact Q16 input
recovery, and no derivative or reciprocal interpolation changes the sampled
texel. Varying affine/perspective planes remain private experiment/probe
witnesses, not production admission; `sampling_features` stays zero. The GL
encoder already interprets that zero as constant sampling. H5 remains limited
to <=256 textures and D16 in this backend. The shared D24/stencil/2048 interface
and full f7-12 GL format-ranking work are not imported by this change.

The runtime owner claims/maps the extra TMU1 page at BAR0+0x201000 separately,
and takes a fresh registry snapshot for the entire offscreen heap. It never
widens the 2D PCI matches. A private guarded 2D fill page is outside the service
heap. Its 2D register offsets are H3 `h3regs.h:162-199`: clip 0 at 0x100008/0x10000c,
destination base/format 0x100010/0x100014, foreground 0x100064, size/XY
0x100068/0x10006c and command 0x100070. The fill is RECTFILL|GO|COPY, from
`h3gdefs.h:43-73`; source/destination formats are corroborated by X.Org
`tdfx_accel.c:124-159,451-458`. The baseline owner already keeps commandEx
zero. The self-check saves/restores readable 2D state, checks its readback,
all eight rows and both guard pages. No command is replayed during restoration.

CPU transfers release presenter/engine ownership every four rows, call the
owner's preemption point outside the locks, reacquire the same generation and
prove idle again before any CPU VRAM access. There is no allocation, oracle,
logging or marker I/O inside those ownership intervals. Failure to re-enter
after partial work quarantines rather than replaying a partly blended frame.
Each MMIO wait retains its clock deadline and frozen-clock read cap. No reset,
AGP/DMA, scanout/PLL write or panic is introduced.

Q1 has 64-square Gouraud/textured, colour/depth/copy and guard witnesses. Q2
repeats mode-sized Gouraud, one/two-TMU and private perspective witnesses.
Q3 runs 23 reduced-envelope phases: 14 differential draws (including depth
functions, alpha, blend and repeat) and nine pre-emission refusal witnesses
for unqualified filter/combiner/alpha/coordinate/W states. RGB565 compares
quantized scalar 5/6/5 units within one LSB; H5 compares channels and recovered
D16 within one unit. Q4 is never set by the oracle: only the owner can publish
it after Q1-Q3 and successful durable marker clear. Native attach and both GL
queries use that generation/mode snapshot. Texture budgets and pixel-work
limits come from the claimed heap/current mode.

A fresh durable marker also covers runtime attachment, separately from the
completed qualification transaction. Ordinary worker close clears it only
while CPU safety is proved. Faults retain it with both-engine quarantine and
all claims. Forced stop/mode revocation runs under presenter and retains the
runtime marker instead of doing filesystem I/O there; an administrator may
need to clear it before a later boot's probe. Moving marker cleanup and the
probe to f7-13's background owner is an integration follow-up for the lead.

AUTO whole-context software latching is a backend option in the private
service interface. This backend enables it; existing families retain their
established native-service recovery policy. Public GL already latches its
own context fallback. No family name or policy enters generic code.

The synthetic ordered state replay reports eight real GPU triangles followed
by four CPU triangles per chip, including permanent fallback after an
unsupported filter. This is distinct from H1. The unchanged complete H1 GL
workload reports **zero GPU triangles**, 3000/4600 CPU triangles per frame for
one/two-pass worlds, at 640x480 and 1024x768 on both models. Those results prove
honest fallback, not Quake III acceleration. Voodoo3's GL RGB565 provider still
needs the full f7-12 dependency, and H1's varying bilinear/mipmapped shaders
are outside the measured sampling envelope on both chips. No speed or full
feature claim is made from these results.

The H1 and ABI binaries completed their assertions but the sandbox prevented
LeakSanitizer's final thread inspection. Leak detection was left enabled;
these commands are **not green** and require a lead rerun. See the exact
verification table and remaining acceptance items in
`build/codex/f7-28-report.md`. No QEMU/image/hardware evidence was produced.

New primary-source checksum (all other cited file hashes are in the manifest
above, rechecked against the lead cache):

| File | Primary provenance | SHA-256 |
| --- | --- | --- |
| `glide3x/h3/incsrc/h3gdefs.h` | [pinned upstream](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/incsrc/h3gdefs.h) | `4b72398568fa521aa587352ff92c07c8a06434d2b732566ec99b9c6e42c18f62` |

The direct-submit owner additionally refuses any inherited enabled or nonempty
command FIFO before claims or writes. Its read-only controls are CAGP+0x24,
+0x44 (FIFO0 baseSize/depth), +0x54/+0x74 (FIFO1), with CAGP at 0x80000.
Sources: H3 `h3regs.h:117-145`, `h3defs.h:1152-1155,1274`; H5
`h3regs.h:190-218`, `h3defs.h:1802-1803,2093`. No queue or AGP control is
changed to make a board eligible. A 2D quarantine or generation/mode/format
change immediately closes the shared capability snapshot through an owner
readiness predicate, before another submission can emit.


The final texture storage path includes consecutive square mip chains through
1x1. H3 `gtexdl.c:1256-1329` (H5 `:1495-1581`) computes the larger-level prefix and the small-level
alignment tail; for the admitted square formats this is the consecutive texel
sum (16-byte base alignment, 2/4 bytes per texel). Both partitions reserve and
upload the entire chain, including the small tail, and preserve its canonical
shadow across LRU eviction. `tLOD` remains clamped to level zero for NEAREST;
this does not qualify derivative-selected mip filtering. The fake engine tests
physical payloads for every stored level independently of the bound sampler.

## f7-unify2 integration audit

The shared renderer, scalar oracle, wire capability filter, public ABI and
ABI oracle are retained byte-for-byte from the integration HEAD. Its typed
RGB565 and D24/stencil definitions supersede the older dependency statements
above. No new ABI field, constant, capability or register sequence is added.
Main already retires a whole AUTO context after a backend refusal; the
branch's duplicate `software_latched` field is omitted. The ordered 8-GPU /
4-CPU replay instead verifies that the context and all live resources lose
hardware residency, offsets and reservations, preserving the original
permanent-fallback requirement.

The unified `KERNEL_FAMILIES['tdfx']` row selects the branch's independent
register engine through `GL_KERNEL_FAMILY_TDFX`. Both the family H1 entry
and the shared GL module run the same test class. The complete and multipass
world streams are unchanged, and Savage/T23 presentation assertions are
excluded for this selector. The separate 32-bit nearest-texture witness
continues to require one GPU triangle on VSA-100 and software on Voodoo3;
it enumerates an explicit 32-bit visual because main's format ranking can
otherwise prefer hardware RGB565 on Voodoo3. It makes no claim about a
16-bit GL visual. All Review round 2 admission
limits and the synchronous-owner/background-worker follow-ups remain.

The integration reread the lead's read-only primary source cache. Online
requests for the pinned Glide files returned cache misses; the
[Mesa archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
was accessible. The source decisions below rely on these exact cached bytes:

| Source and inspected range | Primary provenance | SHA-256 |
| --- | --- | --- |
| H3 `fxcmd.h:160-168,1129-1157,1229-1265`: direct MMIO and bounded room accounting | [pinned Glide](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/fxcmd.h) | `1751b17bd29b2a462555e26808b97e5ef2174c4e93eb4a75ecc68a4e70b67297` |
| H3 `fifo.c:850-880,995-1020`: alternative ring accounting; no ring enabled here | [pinned Glide](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/fifo.c) | `4404012bc4e55ab554f94d12cad98f08cff4127df94858d5cb184fb8fcdb13bb` |
| H3 `gsst.c:865-895`: 2D NOP/GO, inverted/restored TMU base and broadcast NOP flush | [pinned Glide](https://raw.githubusercontent.com/sezero/glide/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h3/glide3/src/gsst.c) | `11f14a0e0df145d5d64e2f7fff850482ce08bcd43f40cb3af8cd3192a7f897fa` |
| Mesa `tdfx_context.c:267-292`: TMU and potential texture-level limits | [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2) | `8d0f9401baf38097e571913e4c1001e9e4476db4e3434932d5aa6bdacb323900` |
| Mesa `tdfx_context.h:187-205`: PCI IDs | [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2) | `5e177200ee214abf4bd0b228edaac85f1530e4298d61740317f616644ceb7edd` |
| X.Org `tdfx_accel.c:124-159,451-458`: same-format source/destination programming | [X.Org 1.5.0 archive](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2) | `c31d5f163ad57f9770fc06c7cf4242de01b75fcd1c8f8356447ebed865b2adc9` |

The Resource Kit `wrkc24_3.htm:202-214` was reread from the read-only book
(SHA-256 `d4a5b4b5e4f72b906575879331b7fbae7c0a9e2ebb1c9d2e6cb7cd91abb5bf1d`).
It supports incremental acceleration with DIB and failed-initialization
fallback; it supplies no 3D register recipe. No book text or upstream source
is vendored by this integration. The existing reduced, probe-gated policy
and D-F1 quantized RGB565 oracle remain unchanged.


## f7-bgqual: background qualification (2026-10-29)

This amendment supersedes earlier notes leaving the background-hook adaptation
pending. `tdfx3d_boot_diagnostic()` in `tdfx/tdfx3d_owner.c` captures the owner and mode and queues an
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

3dfx Voodoo keeps **current-mode-only** qualification: it has no device/layout
raster-evidence cache, and its stop/generation/target-size checks revoke
admission after a mode change. It does not inherit Savage/VIA's cached Q2/Q3
results. A short Q1 recheck cannot establish an unmeasured full-size target.
The host owner fixtures cover deferred execution, stale queued work and
restored budget refusal; backend models remain host evidence, not silicon
qualification. See [research and validation](../validation/f7-bgqual.md).

## fx-tdfxall: Voodoo4 0007 and multichip Voodoo5 boards (2026-11-25 01:27)

Directive `docs/directives/fx-tdfxall.md` (lane 5 of `build/codex/cxhwmatrix-report.md`).
This section is the contract for the lane; it supersedes the identity statements
above that restrict 3D to 121a:0005/0009 and the probe rule that refused every
board with a second VSA-100 die. All line references are to the vendored,
hash-recorded upstream bytes (`third_party/glide3x/SHA256SUMS`,
`third_party/mesa-7.11.2/TDFX-SHA256SUMS`, `third_party/xf86-video-tdfx-1.5.0/SHA256SUMS`,
`third_party/linux-dri1-drm/tdfx/SHA256SUMS`).

### Upstream facts

Identity of the VSA-100 IDs across the mandated stack:

| Component | 121a:0007 | 121a:0009 | Source |
| --- | --- | --- | --- |
| Linux v6.2 tdfx DRM | listed | listed | `drm_pciids.h:762-769` (`tdfx_PCI_IDS`: 0003, 0004, 0005, 0007, 0009, 000b) |
| xf86-video-tdfx 1.5.0 | `PCI_CHIP_VOODOO4`, card type Voodoo5 | `PCI_CHIP_VOODOO5` | `tdfx.h:81-82`, `tdfx_driver.c:165-166`; DRI passes the raw ID, `tdfx_dri.c:300-302` |
| X server 1.7.7 PCI table | absent | `PCI_CHIP_VOODOO5` | `xf86PciInfo.h:602-606` |
| Glide3x h5, family test | Napalm (`IS_NAPALM`: 6..15) | Napalm (`SST_DEVICE_ID_AP_OEM`) | `incsrc/fxhal.h:40-55` ("H4+ 6-9"), `minihwc/minihwc.h:520-524` |
| Glide3x h5, board detection | **not probed** | probed | `glide3/src/gpci.c:1068-1071` tries `hwcInit(0x121a, 0x9)`, then 0x5, then 0x3; DRI `hwcInit` accepts only `dID == driInfo.deviceID` (`minihwc/linhwc.c:217-223`) |
| Mesa 7.11.2 tdfx | **refused** ("unrecognized 3dfx deviceID") | Voodoo4 and Voodoo5 | `tdfx_context.h:185-192` defines both `PCI_CHIP_VOODOO4` and `PCI_CHIP_VOODOO5` as 0x0009; `tdfx_context.c:809-823` |
| pci.ids 2026.10.01 (host `/usr/share/hwdata/pci.ids`) | no entry | "Voodoo 4 / Voodoo 5"; subsystems 121a:0003 "Voodoo5 PCI 5500", 121a:0009 "Voodoo5 AGP 5500/6000" | the PCI ID repository |

Consequence: production Voodoo4 4500 and Voodoo5 boards report 0009, which the
production owner already admitted as a single chip. 0007 is an ID that the
DDX and the Linux module list but that no upstream 3D client ever ran: under
upstream Linux DRI a 0007 board got 2D only.

Multichip operation in the stack that Mesa tdfx needs (Glide3x h5 built with
`DRI=1`, `glide3/src/Makefile.linux:240-250`: `linhwc.o`, not `minihwc.o`):

- Glide DRI hwc: `hwcInit` sets `h3nwaySli=1` (`linhwc.c:237`);
  `hwcInitRegisters` sets `numChips=1` ("Determine the number of chips on
  the board XXX", `linhwc.c:317-318`). `grSstWinOpen` takes
  `gc->chipCount = bInfo->pciInfo.numChips` (`gsst.c:1522-1535`) and in
  `DRI_BUILD` forces the DRI pixel format ("XXX Check for AA flags here too",
  `gsst.c:1611-1616`), so `sliCount == 1`, `grPixelSample == 1`, and
  `_grEnableSliCtrl`/`_grAAOffsetValue` never run (`gsst.c:2917-2928`).
  `grGetString(GR_HARDWARE)` therefore reports "Voodoo4" (`diget.c:910-920`,
  `realNumChips` is never set by `linhwc.c`).
- X.Org DDX 1.5.0: `TDFXFindChips` counts the functions on the board's
  bus/device, then "Disable the secondary chips for now" sets `numChips=1`
  (`tdfx_driver.c:593-616`); the libpciaccess probe sets `numChips=1`
  (`tdfx_driver.c:391`). `TDFXSetupSLI` (`tdfx_sli.c`) is only reachable from
  `#if 0` blocks (`tdfx_driver.c:2257-2265`, and `tdfx_dri.c:403-433`: "the
  FullScreen DRI code is dead; this is just left in place to show how to set
  up SLI mode", calling an obsolete one-argument form). `TDFXSetupSLI` itself
  states of the AA buffers "Thess are wrong, because we don't know where the
  secondary buffers are located" (`tdfx_sli.c:252-253`). The mapping loop
  says "I'm not convinced that this is correct for SLI cards, but I don't
  have any such hardware to test" (`tdfx_driver.c:1262-1264`), and
  `TDFXInitChips` would assign each die's BARs at `mem0base + i * 32 MiB`
  through configuration writes (`tdfx_driver.c:620-696`).
- The only upstream code that drives a second die is Glide3x h5 **without**
  `DRI=1` (`minihwc.c` with `dos_mode.c`, `lin_mode.c` or `win_mode.c`):
  slave detection by reading the configuration of functions 1 and 3 of the
  master's device (`minihwc.c:1779-1811`, "[dBorca] Hack alert: fails badly
  on bare Linux"), relocation of the master's decode and programming of the
  slave BARs inside it (`lin_mode.c:265-345`), copying PLL/DRAM timings into
  the slave (`initSlave`, `lin_mode.c:364-427`), and `hwcSetSLIAAMode`, which
  writes `cfgInitEnable`, `cfgSliLfbCtrl`, `cfgAALfbCtrl`, `cfgVideoCtrl0-2`
  on every die (`lin_mode.c:629-1544`). That build sets the video mode itself
  (`cinit/h3cinit.o`), has no `grDRI*` entry points (they live in
  `linhwc.c:118` and the `DRI_BUILD` paths), and keeps "sliCount = 4; /*
  doesn't work yet */" (`gsst.c:1765`). Mesa tdfx requires
  `grDRIOpen/Position/ImportFifo/InvalidateAll/ResetSAREA/BufferSwap`
  (`tdfx_context.c:951-957`).

### Decisions (contract of this lane)

1. **0007 kernel lifecycle.** Every kernel layer treats 121a:0007 exactly as
   121a:0009: identity (`driver.c` probe, unchanged), chip class
   (`tdfx3d_chip_of`: 0005 Voodoo3, 0007/0009 VSA-100; Banshee/Velocity stay
   outside the f7-28 owner), limits (`tdfx3d_chip_limits`), owner
   qualification Q1-Q4 with the durable marker `3d-tdfx` 121a:0007, the
   Mesa DRM admission (`tdfx_linux_device`) and the verifier's Napalm rules
   (`tdfx_mesa_napalm`, already 0007/0009/000b).
2. **0007 client: three identity-only upstream hunks.** Glide `gpci.c`
   probes `hwcInit(0x121a, 0x7)` after 0x9 (with the dated notice the 3dfx
   GLIDE licence section 3.2(d) requires); Mesa `tdfx_context.h` defines
   `PCI_CHIP_VOODOO4` as 0x0007 (the DDX's `tdfx.h:81` value; 0x0009 stays
   Voodoo5 and Napalm), and `tdfxInitGlide` accepts `PCI_CHIP_VOODOO4`.
   No register value, sequence or Glide code path changes: 0007 runs
   Glide's own Napalm programming, which `IS_NAPALM` already selects for it.
   The hunks are listed in `docs/validation/fx-mesatdfx.md` and
   `third_party/glide3x/UPSTREAM.json`. They are a lead decision (report):
   without them 0007 keeps the f7-28 reduced backend and Mesa contexts use
   the software provider, which is upstream's own behaviour.
3. **Multichip boards render on the master die only**, as both upstream DRI
   paths do. The 2D owner admits a Voodoo4/5 board only after a read-only
   topology proof:
   - dies are discovered as Glide and the DDX discover them: configuration
     dword 0 of functions 1, 2 and 3 of the master's bus/device (vendor 121a,
     `IS_NAPALM` device), plus the inventory's functions on the same
     bus/device. A function whose ID, class/revision, BAR0, BAR1 and
     subsystem dwords equal function 0's is an alias of function 0 (a
     single-function device that ignores the function number), not a die;
   - accepted topologies: 1 die, 2 dies (function 1) or 4 dies (functions
     1-3), the counts `minihwc.c` detects and `TDFXSetupSLI` handles; any
     other set refuses (`die_topology`);
   - every die, and every other VSA-100 function in the inventory, must be in
     the state `TDFXDisableSLI` (`tdfx_sli.c:17-75`) establishes for the bits
     that make a die take part in SLI/AA: `cfgInitEnable` (40h) address,
     memBase0, memBase1 and init-register snoop and snoop-slave clear
     (bits 11-14 and 30); `cfgVideoCtrl0` (80h) enhanced video and slave
     clear (bits 0-1); `cfgSliLfbCtrl` (8Ch) chip count and SLI LFB
     write/dispatch/read enables clear (bits 24-28); `cfgAALfbCtrl` (94h)
     AA LFB enables clear (bits 26-28). Bit positions: DDX `tdfxdefs.h:283-381`,
     identical to Glide `h3defs.h:1861-1922` with the documented 8-bit shift of
     `cfgInitEnable`;
   - `cfgInitEnable` bit 28 (multi-function device, the bit that exposes the
     slaves) is accepted on the master only when dies were found; on a
     one-die board it still refuses, as before;
   - no configuration write, no slave BAR mapping, no slave register access,
     no reset. A refusal keeps the firmware/VESA path and logs one line
     `[tdfx] board refused reason=<die_snoop|die_video|die_sli|die_aa|die_topology|multifunction> fn=<n> value=<hex>`.
4. **3D on a multichip board is single-die by construction**: the verifier
   refuses non-zero `sliCtrl`/`aaCtrl` and its prologue re-emits zero for both
   at every submission (`mesa_drm.c:179,375`); the f7-28 owner never writes
   them. The GL renderer string stays Glide's "Voodoo4". The board's second
   die contributes nothing; a Voodoo5 5500 performs as one VSA-100 with the
   master's 32 MiB.
5. **FIFO 2D/3D serialization and resources on a multichip board** are the
   single-die ones: command FIFO 0 of the master, lent inside the presenter's
   3D section (fx-gap61-tdfxddx decision 5); leases cover only the master's
   BAR0 register window, BAR1 top (FIFO and cursor), BAR2 I/O block and the
   VGA resources; the 3D heap lies inside the master's VRAM below the DDX
   FIFO. No slave address range is claimed or mapped, so the registry's
   ownership and the presenter's serialization are unchanged.
6. **SLI band interleave and FSAA are not implemented**, because no upstream
   source in the mandated stack implements them (facts above). Enabling them
   would require, from the non-DRI Glide hwc only: PCI configuration writes
   on every die (CiukiOS refuses configuration writes to this device,
   fx-gap61-tdfxddx decision 4), relocation of the master's decode and slave
   BAR assignment outside the firmware's resource map, a second display owner
   (Glide programs the mode and the SLI video mux itself) and a Glide API
   client path; plus a DDX that renders the desktop in SLI, which no upstream
   DDX ever did. This is recorded for the owner (report), not invented here.
7. **Logging for tester evidence.** The `[tdfx] start` line adds
   `dies=<n> pci_decode=<cfgPciDecode>`; the 3D owner's `phase=armed` line
   adds `dies=<n>`. `cfgPciDecode` memBase0 is strapped for 32 MiB per die at
   power-up according to `lin_mode.c:278-284` (its arithmetic at
   `lin_mode.c:285-297` divides the field index, not the size, and the
   result is unused, so the value is logged as evidence only and decides
   nothing).

### Evidence each piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| 0007 identity/limits/owner Q1-Q4/Mesa admission | `test_tdfx3d.py` (`h5-v4`), `test_tdfx3d_helpers`, `test_mesa_tdfx.py` (0007 sessions), `test_tdfx.py` | none (no stock QEMU 3dfx model) | a 0007 board, if one exists (pci.ids has none) | `[3d] probe ... pci=121a:0007 result=qualified` |
| die discovery and proof | `test_tdfx.py` scenarios on the chip model extended to two and four dies | none | Voodoo5 5500 AGP and PCI: `[tdfx] start ... dies=2`, picture kept, 2D and 3D on the master | 5500/6000 owners: start line, `board refused` lines |
| single-die 3D and FIFO serialization | `test_tdfx_mesa_platform.py`, `test_mesa_tdfx*.py` | none | 5500: GL session, `fifo_releases == fifo_reclaims` | Q1-Q4 lines with `dies=2` |
| VRAM reconciliation on 5500 | `vram_mismatch` scenario (refusal path) | none | `ddx_vram_kb` must equal `vram/1024`; a VBE total covering both dies refuses the start (bounded, VESA path) | start line `reason=` |

## fx-tdfxold: Banshee/Velocity and the 3D-only Voodoo Graphics/Voodoo2 (2026-11-25 03:33)

Directive `docs/directives/fx-tdfxold.md` (lead decision 2026-11-25,
fx-hwevidence round 2). This section is the contract for the lane. It
supersedes the statements above that keep Banshee (121a:0003) and 121a:0004
outside the f7-28 owner ("Never add Banshee", "Banshee 121a:0003 needs a
separate lead-approved 2D match extension": the 2D match already covers both
since fx-gap61 tdfxddx, `tdfx/driver.c:67-69`). Line references are to the
vendored, hash-recorded bytes (`third_party/glide3x/SHA256SUMS`,
`third_party/mesa-7.11.2/TDFX-SHA256SUMS`, `third_party/xf86-video-tdfx-1.5.0/SHA256SUMS`)
unless a cache path is named.

### Part A — Banshee and Velocity: upstream facts

| Identity | Glide3x h5 (the library Mesa tdfx loads) | xf86-video-tdfx 1.5.0 | Mesa 7.11.2 tdfx | Linux v6.2 tdfx | pci.ids 2026.10.01 |
| --- | --- | --- | --- | --- | --- |
| 121a:0003 | `SST_DEVICE_ID_H3` (`incsrc/fxhal.h:48`), `SST.type = GR_SSTTYPE_Banshee`, **one TMU** (`glide3/src/gpci.c:1103-1104,1168-1171`), `GR_HARDWARE` "Voodoo Banshee (tm)" (`diget.c:903-905`) | `PCI_CHIP_BANSHEE`, card type Banshee (`tdfx.h:78`, `tdfx_driver.c:155`) | `PCI_CHIP_BANSHEE`, `haveTwoTMUs = GL_FALSE`, `MaxTextureUnits` 1, 9 levels (`tdfx_context.c:267-289`) | in `tdfx_PCI_IDS` | "Voodoo Banshee" |
| 121a:0004 | `SST_DEVICE_ID_H4` "Avenger low speed" (`fxhal.h:49`), `GR_SSTTYPE_Voodoo3`, **two TMUs** (`gpci.c:1172-1179`), `GR_HARDWARE` "Voodoo3 (tm)" (`diget.c:906-908`), revision "voodoo3 = banshee + voodoo2" (`diget.c:639-640`); **not probed** by `_grSstDetectResources` (upstream list 0x9, 0x5, 0x3) | `PCI_CHIP_VELOCITY`, card type `Voodoo3_Unknown` (`tdfx.h:79`, `tdfx_driver.c:157`) | **refused** ("unrecognized 3dfx deviceID", the `tdfxInitGlide` switch, `tdfx_context.c:809-825`, before this lane) | in `tdfx_PCI_IDS` | "Voodoo Banshee [Velocity 100]" |
| 121a:0005 subsystems 121a:004b/004c | Voodoo3 (no subsystem test anywhere in h5) | Voodoo3 | Voodoo3, two TMUs | listed | "Velocity 100", "Velocity 200" |

Consequences:

- 0003 is H3 silicon with a single texture unit. Its 3D register map is the
  H3 map already used for Voodoo3 minus the TMU1 bank (3D+0x1000) and the
  TMU1 page of BAR0 (0x201000, H3 `h3defs.h:1268-1279`).
- For 0004 the two sources that program the chip, Glide (3dfx's own
  library) and the DDX, both name Voodoo3-class silicon; the pci.ids label
  is a community name and decides nothing. Like 0007 (fx-tdfxall), it is an
  identity Glide's own switch already handles but its detection list and
  Mesa's library selection do not reach.
- The retail Velocity 100/200 are 0005 boards. Contemporary reviews report
  two physical TMUs with the second turned off by the 3dfx Windows driver in
  Glide/OpenGL "for memory management purposes" and no disadvantage when a
  registry setting re-enables it ([AnandTech, Velocity 100 review, p. 3](https://www.anandtech.com/show/401/3)).
  The Linux stack (Glide h5, Mesa, DDX) has no subsystem test and uses both
  TMUs; CiukiOS keeps that upstream behaviour (no subsystem quirk is invented).
- Glide h5 still names TMU1 on a one-TMU Banshee: `initGC` builds the state
  packets for all `GLIDE_NUM_TMU` units (`gsst.c:1246-1250`), `_grTexCheckTriLinear`
  writes `eChipTMU1` tLOD (`gtex.c:969`), and several NOPs address
  `eChipTMU0 | eChipTMU1` (`gtex.c:1050,3040`, `distate.c:1591`). The host
  Banshee session observes 3 textureMode and 3 tLOD writes with the TMU1-only
  chip mask per session. Linux DRI1 sent them to the chip.
- Which Glide tree: Mesa asks for `libglide3-v3.so` on Banshee/Voodoo3 and
  `libglide3-v5.so` on VSA-100 (`tdfx_context.c:809-819`); those are
  distribution file names. In the pinned repository both `h3` and `h5`
  build `libglide3.so` (cache `glide3x/h3/glide3/src/Makefile.linux:54-56`,
  same in h5; h3 is not vendored) and the README lists h5 for "Voodoo Banshee, Velocity 100/200,
  Voodoo3/4/5", Linux DRI working (`glide3x/README`, cache SHA-256
  `0f95325c…bc1d`). h5 carries Banshee-specific gates that h3 lacks
  (`gtex.c:3515,3623,3692` `GR_SSTTYPE_Banshee`). The port keeps the one
  vendored h5 library for all chips (one Glide per process, fx-mesatdfx
  decision 4); importing h3 as a second library would duplicate every Glide
  symbol without adding a Banshee path. **Lead decision requested** if the
  directive's "Glide3x h3" was meant literally.

### Part A — decisions

1. **Identity.** `tdfx3d_chip_of`: 0003 → `TDFX3D_BANSHEE` (new class,
   appended after `TDFX3D_VSA100` so existing ordinals keep their meaning);
   0004 and 0005 → `TDFX3D_VOODOO3`; 0007/0009 unchanged. `tdfx3d_h3()` names
   the H3 formats (RGB565, D16, 16 MiB address field) shared by Banshee and
   Voodoo3; `tdfx3d_tmus()` the unit count (Banshee 1).
2. **Limits.** Banshee: 1 texture unit, 256 texels, 9 levels, 2-byte colour
   and depth, 16 MiB address field (Mesa `tdfx_context.c:267-289`; H3
   `h3defs.h:515-532`). 0004: the Voodoo3 limits.
3. **Owner lifecycle.** The f7-28 owner runs unchanged on Banshee except:
   only the 2D owner's MMIO window and the 3D heap are claimed — the TMU1
   page (BAR0+0x201000) is neither claimed, mapped nor revoked; the texture
   pool is one guarded partition (`tdfx3d_plan_vram`: `tmu[1]` empty); a
   texture reservation is one guarded copy (not two mirrored halves); the
   register whitelist and the restored baseline shadow exclude the TMU1
   bank (`tdfx3d_register_allowed`), so no write can reach it; the encoder
   refuses `R3D_TEXTURE1` before any emission; Q2/Q3 run their scenes with
   the single unit; the attached service uses `tdfx3d_backend_chip()`, whose
   feature mask and capability snapshot leave out `R3D_TEXTURE1` and report
   `texture_units=1`. Format restriction: RGB565 scanout only (a Banshee in
   a 32-bit mode is refused before any write, as Voodoo3). Marker identity
   `3d-tdfx` with 121a:0003/0004, durable marker, Q1-Q4, presenter pin and
   the background budget are unchanged. The armed line adds `tmus=` and
   reports `mmio_extra=0` on Banshee.
4. **Mesa DRM admission and verifier.** Admission stays the Linux module's
   `tdfx_PCI_IDS` (0003 and 0004 already listed). `tdfx_mesa_layout` admits
   16-bit colour/depth only on non-Napalm chips (unchanged). The verifier's
   per-chip rule is the unit count (`tmus()`: Banshee 1), which limits the
   texture-footprint check to TMU0. It does **not** refuse TMU1-addressed
   writes on Banshee: Glide emits them (facts above) and a refusal would
   break the unchanged upstream driver; this was tried and the host Banshee
   session failed, so it was reverted. The FIFO threshold already follows
   the DDX's Banshee value (`mesa_transport.c:68`, `tdfx_priv.c:91`).
5. **0004 client: identity-only upstream hunks (lead decision, as 0007).**
   Glide `gpci.c` probes `hwcInit(0x121a, 0x4)` after 0x5 (dated notice,
   3dfx GLIDE licence section 3.2(d)); Mesa `tdfx_context.h` defines
   `PCI_CHIP_VELOCITY` 0x0004 (the DDX's `tdfx.h:79` value) and
   `tdfxInitGlide` selects the Banshee/Voodoo3 library for it. No register
   value, sequence or Glide code path changes: 0004 then runs Glide's own
   `SST_DEVICE_ID_H4` programming. Without the hunks a 0004 board keeps the
   f7-28 reduced backend and Mesa contexts use the software provider, which
   is upstream's behaviour.
6. **Logging for tester evidence.** `[3d] probe driver=tdfx phase=armed
   pci=121a:0003 ... tmus=1 mmio_extra=0` and the usual result line; the
   Mesa renderer string is "Mesa DRI VoodooBanshee" (0003) or "Mesa DRI
   Voodoo3" (0004).

### Part B — Voodoo Graphics (121a:0001) and Voodoo2 (121a:0002): research

These are PCI add-in boards with a 3D engine and frame buffer but no VGA/2D
core; a pass-through cable feeds the primary adapter's VGA signal through
the board, whose relay selects either that signal or the board's own output.
The Windows 98 Resource Kit requires a secondary display to be a PCI/AGP
device with a driver that makes it a secondary display (`wrkc24_3.htm:465`,
SHA-256 `d4a5b4b5…bd1d`); these boards have no such display driver, which is
consistent with the directive: the desktop stays on the primary adapter.

Upstream components (cache: `build/downloads/f7-sources/glide`, the pinned
sezero/glide checkout `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`, which also
contains `Device3Dfx`):

| Piece | Upstream | What it does | Evidence |
| --- | --- | --- | --- |
| Glide 3 for Voodoo Graphics | `glide3x/sst1` ("Linux working", README) | user-space library; register stores are plain memory writes through the mapped board (`sst1/glide3/src/fxglide.h` `SET(d,s) d = s`); its init library programs PCI configuration, PLL, DAC and video timing | `glide3x/README`; `sst1/glide3/src/Makefile.linux` CDEFS `-DINIT_LINUX -DSST1` |
| Glide 3 for Voodoo2 | `glide3x/cvg` ("Linux working") | packet command FIFO in board memory (`-DUSE_PACKET_FIFO=1`, `cvg/glide3/src/Makefile.linux:79`); init library writes PCI configuration (`PCICFG_WR(SST1_PCI_INIT_ENABLE, ...)`, `cvg/init/dac.c:213,228,819,840`), programs the video mode and takes the monitor (`sst1InitVgaPassCtrl(sstbase, 0)` "3D now owns monitor", `cvg/init/video.c:640-642`; back to VGA `video.c:791-793`); `grSstControl` toggles the relay (`cvg/glide3/src/gsst.c:1822-1830`) | SHA-256 `video.c` `48860e7f…4c03`, `dac.c` `05992f99…817a`, `gsst.c` `6d2f31bb…a6b1a5`, `util.c` `75e433f9…62d` |
| Glide's Linux hardware access | `swlibs/newpci/pcilib/fxlinux.c` | `/dev/3dfx` (else `iopl(3)` and `/dev/mem` `mmap`), the process maps the board | SHA-256 `cb2040e2…6084` |
| Kernel module for 3D | `Device3Dfx/3dfx_driver.c` (out of tree, never in mainline) | `/dev/3dfx`: `remap_pfn_range` of the board into the process (`:210`), MTRR setup, configuration reads and **writes** for the process (`doQueryUpdate`, `pci_write_config_dword`, `:465-527`); IDs Voodoo, Voodoo2, Rush, Banshee, Voodoo3, Voodoo4 (`:126-186`); no command checking | SHA-256 `78b9d02b…00ec` |
| Mainline Linux | `drivers/video/fbdev/sstfb.c` (v6.1, `sstfb_id_tbl` = 0001, 0002, `:1486-1492`) | fbdev framebuffer on the board (mode, PLL, DAC detection), `vgapass` relay control (`:694-716`), no 3D interface | Linux 6.1 tarball `2ca1f170…5deb`; file `428410a7…eaaf` |
| Mesa | `src/mesa/drivers/glide` (fxMesa) over Glide 3: Voodoo Graphics, Rush, Banshee, Voodoo2, Voodoo3/4/5 (`fxapi.c:383-405`); X11 integration `drivers/x11/xm_glide.c` (`MESA_GLX_FX` fullscreen through the relay, or the "window hack" copying the board's front buffer into the X window with `grLfbReadRegion`, `:33-110,150-200`) | last release that ships it: **Mesa 7.7.1** (`MesaLib-7.7.1.tar.bz2`, SHA-256 `dc44f73e50d2ccdb96e7b72cc71e56024c198a228112c69c5e86dbc610fd4e84`, 15 files under `drivers/glide`; 7.8, 7.8.2, 7.9.2, 7.10.3 have none, listed from [archive.mesa3d.org](https://archive.mesa3d.org/older-versions/7.x/) on 2026-11-25). Cited lines from the cached 7.7 archive (`6252d7d4…357a`): `fxapi.c` `72b6d328…bf87`, `fxdd.c` `f66ebcdf…71ca6`, `xm_glide.c` `a8ed0e44…9055` |
| X.Org DDX | [xf86-video-voodoo](https://gitlab.freedesktop.org/xorg/driver/xf86-video-voodoo) (latest 1.2.6, 2022) | 2D X screen on the board through a shadow framebuffer; its manual states 3D rendering is not supported | [voodoo(4)](https://man.archlinux.org/man/voodoo.4.en) |

So a complete upstream client pair exists (Mesa 7.7.1 fxMesa + Glide3x
sst1/cvg), but its platform contract is "the process owns the board":
direct stores to a user mapping, PCI configuration writes, its own PLL/DAC/
video programming and relay switching, and on Linux a kernel module that
does nothing but grant that access. No upstream kernel piece checks
commands, and mainline Linux only drives the board as an fbdev display.

### Part B — decision: recorded for the owner, nothing implemented

No code is added for 0001/0002 (they stay outside every display match,
`tdfx/driver.c:67-69`, so the selector never picks them; their ledger row
is `display.3dfx.voodoo-graphics`, all tiers `absent`). Implementing them
requires choices that are the owner's/lead's, not an implementer's:

1. **Security model.** CiukiOS keeps device registers out of processes
   (the h5 port uses Glide's own `SET_SWIZZLEHACK` seam into a kernel
   verifier). sst1/cvg have no such seam: every register, LFB and FIFO
   access is a direct store (`SET(d,s) d = s`; cvg `STORE_FIFO`). Options:
   (a) add a CiukiOS seam to the Glide macros (a non-identity upstream
   change in every store macro) plus a new kernel verifier/replayer for the
   sst1 register stream and the cvg packet FIFO; (b) grant the process the
   board as Device3Dfx does (no verifier: contrary to the CiukiOS boundary).
2. **PCI configuration writes.** The Glide init libraries write `initEnable`
   (and VCLK enable/disable) in configuration space; CiukiOS refuses
   configuration writes to 3dfx devices today (fx-gap61-tdfxddx decision 4).
   They would have to move into a kernel owner that performs exactly the
   upstream sequences (as `sstfb.c` and `cvg/init` do).
3. **Second display owner.** Fullscreen 3D means the board programs its own
   mode and switches the relay, so the monitor shows the board, not the
   primary adapter: a second scanout owner during the session, with
   ownership return on exit, crash and mode change (Glide `grSstControl`,
   `sst1InitVgaPassCtrl`). Windowed 3D (xm_glide's window hack) copies the
   board's front buffer through the CPU into the desktop each frame.
4. **A second Mesa.** fxMesa exists only up to Mesa 7.7.1; the CiukiOS GL
   core is 7.11.2. Either a second complete Mesa core 7.7.1 inside the GL
   provider for these boards, or porting fxMesa onto 7.11.2 (changes to the
   driver's code against core API changes between 7.7 and 7.11, not an
   identity port).
5. **Board topology.** Voodoo2 SLI (two boards and a ribbon, `cvg/init/sli.c`)
   and boards with one or two TMUs and 2-12 MiB need the init library's own
   detection; not covered by any CiukiOS test model.

Proposed lane plan if the owner approves (each a separate directive):
vendor Glide3x sst1/cvg and Mesa 7.7.1 `drivers/glide` byte for byte with
hashes; a `voodoo` kernel owner claiming the 0001/0002 function (BAR0 only,
no display match) that performs the Glide/sstfb init sequences with
bounded failure and a relay-safe exit; a decision on 1 and 4; host tests on
a chip model of the sst1 register file and the cvg FIFO; real boards for
evidence (no QEMU model exists).

### Evidence each piece needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Banshee identity, limits, plan, whitelist | `test_tdfx3d.py` helpers + register experiment (Banshee model refuses any TMU1-bank write) | none (no stock QEMU 3dfx model) | Banshee PCI/AGP | `[3d] probe driver=tdfx phase=armed pci=121a:0003 ... tmus=1 mmio_extra=0` |
| Banshee owner Q1-Q4, marker, single claim | `test_tdfx3d.py` owner `h3-banshee` (1 claim, Q1_Q4), `h5-banshee` (32-bit mode refused, no write) | none | Banshee in a 16-bit mode | result line `result=qualified reason=Q1_Q4` |
| Banshee Mesa/Glide client through the verifier | `test_mesa_tdfx.py` (Banshee session, TMU1 writes recorded), `test_mesa_tdfx_wgl.py` (Half-Life H1 states) | none | GL session, renderer "VoodooBanshee" | `[3d] tdfx-mesa lost` must be absent |
| 0004 identity and client hunks | `test_tdfx3d.py` `h3-velocity`, `test_mesa_tdfx.py` and `_wgl.py` "Velocity 0004", `test_tdfx.py` hunk pins | none | a 121a:0004 board, if one exists | `pci=121a:0004`, renderer "Voodoo3" |
| Velocity 100/200 (0005 + 004b/004c) | covered by the Voodoo3 paths | none | Velocity board: two-TMU multitexture correct | subsystem in the hardware report |
| Voodoo Graphics / Voodoo2 | none (no code) | none | — | hardware report lists them as `absent` |

## fx-voodoo12: Voodoo Graphics (121a:0001) and Voodoo2 (121a:0002), contract (2026-11-25)

Directive `docs/directives/fx-voodoo12.md`. The owner decided on 2026-11-25 at
20:00 that both 3D-only add-in boards are supported for the beta, fully, without
SLI, and settled the five open points of "Part B — decision" above (fx-tdfxold),
which this section supersedes: (1) security model option (a), a CiukiOS seam in
Glide3x's store macros plus a kernel verifier/replayer; (2) PCI configuration
writes by a kernel owner performing the upstream sequences; (3) a second display
owner for full-screen 3D through the pass-through relay, returned on exit, crash
and mode change, plus windowed 3D by copying the board's front buffer as
xm_glide does; (4) a second complete Mesa 7.7.1 core with fxMesa; (5) one or two
TMUs, 2-12 MiB, by the init library's own detection, one board, no SLI.

### Primary sources

All line numbers refer to the vendored bytes. Glide3x is sezero/glide commit
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`, the same tree as h5. Its hashes are in
`third_party/glide3x/SHA256SUMS`, where 148 sst1/cvg files were added byte for byte.
Mesa 7.7.1 is under `third_party/mesa-7.7.1`, with the archive and file hashes in
`UPSTREAM.json` and `SHA256SUMS`.

| Source | Used for | SHA-256 |
| --- | --- | --- |
| cvg `init/sst1init.c` | `sst1InitMapBoard` relay polarity (:391-394), `sst1InitRegisters` (:421-747), `sst1InitRenderingRegisters` (:749-855), `sst1InitShutdown` (:857-986) | `f3e1d40d…1326e32c` |
| cvg `init/util.c` | idle loops (:55-277), `sst1InitClearSwapPending` (:297-336), `sst1InitVgaPassCtrl` (:338-364), `sst1InitResetTmus`/`ResetFbi` (:369-536), `sst1InitCmdFifo`/`Direct` (:610-806), LFB lock (:820-935) | `75e433f9…72e9f62d` |
| cvg `init/video.c` | `sst1InitVideoBuffers` (:115-734), `sst1InitVideoShutdown` (:773-801), `sst1InitSetResolution` (:835-864), `sst1InitSetGrxClk` (:902-976) | `48860e7f…1df74c03` |
| cvg `init/info.c` | sum tables, TMU configuration, `sense`, `sst1InitGetTmuMemory`, `fbiMemSize`, `sst1InitFillDeviceInfo` (:45-632) | `13337bd6…280ef211` |
| cvg `init/dac.c` | DAC detection order ICS, AT&T, TI (:173-241), clock and mode brackets (:767-1204), `sst1InitCalcGrxClk` (:473-506) | `05992f99…390d817a` |
| cvg `init/gamma.c` | `sst1InitGammaRGB`/`GammaTable`, the 33rd CLUT entry | `444217cb…fc1662a1` |
| cvg `init/sst1init.h` | init defaults and bits, video timing table (`SST_VREZ_*`) | `00fa9daa…8761b9eb` |
| cvg `glide3/src/gsst.c` | `grSstWinOpen` → `sst1InitVideoBuffers(..., FXTRUE)` (:734-739), `_grSstControl` (:1805-1830), `sst1InitShutdown` on close (:1707) | `6d2f31bb…d746b1a5` |
| cvg `glide3/src/fxglide.h` | ring macros (:1900-1935, :2357-2560), chip field (:2236-2247) | `70e3e1a6…a41cd90b` |
| cvg `glide3/src/gglide.c` | SGRAM page-fill clear (:684-777) | `19f05dc0…e2cc990e` |
| cvg `incsrc/fxhal.h`, `cvgdefs.h`, `cvgregs.h` | store macros (:110-116), packets and bits, register layout | `4d538cde…8e6dbbfe`, `571f7bea…68b66df3`, `91ae8582…34f9686f` |
| sst1 `incsrc/sst.h` | store macros (:1043-1047), V1 register layout | `a67fafb9…4c2f1f9b` |
| sst1 `init/initvg/{sst1init,util,video,info}.c`, `init/sst1init.h` | V1 variants (VCLK, per-TMU init, `ResetTmus` flush triangle, `sst1InitVideo`, memory-FIFO entries) | `34b2675c…82feed50`, `c2141481…99e93da1`, `ac402056…cbe527f6`, `8630637c…4fe88f03`, `4e4ff7f3…a6497c00` |
| Linux v6.1 `drivers/video/fbdev/sstfb.c`, `include/video/sstfb.h` | PCI initEnable/VCLK writes, DAC access, detection and PLL programming (:240-330, :870-1140), `sst_shutdown` (:1244-1271), `vgapass` (:694-717), `sstfb_id_tbl` (:1486-1492) | `428410a7…eaaf`, `dea22334…6b01` |
| Mesa 7.7.1 `drivers/glide/fxglidew.c`, `drivers/x11/xm_glide.c`, `docs/README.3DFX` | `FX_grSstControl` → `grEnable/grDisable(GR_PASSTHRU)` (:64-79), full-screen/window creation (:33-110), the window copy `FXgetImage` (:136-217), `XMesaSetFXmode` (:237-276), `MESA_GLX_FX` | `2b0373dd…2e0cccd3`, `a8ed0e44…60bb9055`, `ece61e37…8a28f381` |
| Windows 98 Resource Kit `wrkc24_3.htm:459-467` | a secondary display must be a PCI/AGP device with a Windows 98 secondary-display driver; the Voodoo boards are not secondary displays, so the desktop stays on the primary adapter | `d4a5b4b5…bd1d` |

Glide calls the init library directly. In cvg, `grSstWinOpen` brings the board
up (`sst1InitMapBoard`, `sst1InitRegisters`, `sst1InitGetDeviceInfo`), then
`sst1InitVideoBuffers(..., switchPassThru = FXTRUE)` takes the monitor. Closing
the window calls `sst1InitShutdown`, which gives the monitor back. Glide 3's
`grEnable(GR_PASSTHRU)` maps to `GR_CONTROL_ACTIVATE`, which gives the board the
monitor through `sst1InitVgaPassCtrl(base, 0)`. Glide's default polarity is
`vgaPassthruDisable = SST_EN_VGA_PASSTHRU`: setting `fbiInit0` bit 0 hands the
monitor to the board. sstfb names the same bit `DIS_VGA_PASSTHROUGH`.

### 1. Kernel owner (decision 2): `src/kernel/drivers/video/voodoo`

The owner claims the first 0001/0002 function in bus order
(`voodoo_pick_board`). The kernel binding claims only that function's 16 MiB BAR0:
registers in the first 4 MiB, of which the 2 MiB command-FIFO window is used on
Voodoo2, the LFB from 4 MiB and texture space from 8 MiB. The board has no
display match. Further boards are reported once and left untouched (decision 5).
Only this owner writes the PCI configuration of 0001/0002. The refusal of
configuration writes for the Banshee/Voodoo3/VSA-100 functions
(fx-gap61-tdfxddx decision 4) is unchanged. The owner writes only:

- `initEnable` (40h), with no bits besides INITWR, PCI_FIFOWR and FBIINIT23_REMAP;
- `busSnoop0/1` (44h/48h), 0;
- VCLK enable/disable (C0h/E0h).

The bring-up is lazy, at the first session; a boot claim only identifies the
board.

Each upstream routine has one kernel counterpart (`voodoo_hw.c`):

| Upstream | Kernel |
| --- | --- |
| `sst1InitMapBoard` defaults + `sst1InitRegisters` + `sst1InitFillDeviceInfo` | `voodoo_board_init` |
| `sst1InitVideoBuffers` (V2) / `sst1InitVideo` (V1) without the relay switch | `voodoo_video_open` |
| `sst1InitVgaPassCtrl` | `voodoo_relay` |
| `sst1InitGammaTable` / the gamma 1.0 ramp of `sst1InitGammaRGB` | `voodoo_gamma` |
| `sst1InitCmdFifo(FXTRUE/FXFALSE)` + `sst1InitCmdFifoDirect` (offscreen, holes on) | `voodoo_cmdfifo_enable/disable` |
| `sst1InitVideoShutdown(switchPassThruToVGA)` | `voodoo_video_close` |
| `sst1InitShutdown` + sstfb `sst_shutdown` final VCLK/initEnable writes | `voodoo_board_shutdown` |
| sstfb `sstfb_setvgapass(1)` on a possibly hung engine | `voodoo_exit` |

Floating point is not allowed in the kernel. Glide's
`sst1InitComputeClkParams` is floating point (dac.c:537-766), so DAC detection
and PLL programming come from sstfb.c. That code is integer kernel code for the
same three DACs (ICS5342, AT&T 20C409, TI TVP3409), detected in Glide's order.

- The DAC accesses keep Glide's bracket: idle, save `fbiInit1/2`, video reset,
  DRAM refresh off, `initEnable | FBIINIT23_REMAP`, then back.
- The graphics clock frequency is Glide's `sst1InitCalcGrxClk`. Voodoo2 uses
  83 MHz for 1 TMU with 2 + 2 MiB, otherwise 50 MHz plus the `fbiInit7` strap.
  Voodoo Graphics uses the board straps.
- Clock changes keep `sst1InitSetGrxClk`'s reset, a 200 000-read
  stabilisation and `sst1InitResetTmus`.
- Video timings are the `SST_VREZ_*` entries as integer kHz:
  `voodoo_modes.inc`, generated from both headers and cited by file hash and
  line. The modes are 640x480, 800x600 and 1024x768 (V2) at 60/75/85 Hz, plus
  512x384@60.
- FBI memory and TMU count and memory are measured as the init library
  measures them. That method renders with dither and reads back
  (`initSumTables`/`unDither`), sends the TMU configuration word, and writes
  `sense` texels and renders them. The board matrix is 1/2/4 MiB FBI, one or
  two TMUs with 1/2/4 MiB each, from 2 to 12 MiB.

Bounds that upstream lacks:

- every wait has a 200 ms deadline and a cap on status reads, where upstream
  loops forever;
- a failed wait marks the board faulted, and `voodoo_exit` gives the monitor
  back without reading status;
- environment overrides are absent and their defaults apply.

Not ported in round 1:

- the silicon-measured clock delays (`sst1InitMeasureSiProcess` and
  `sst1InitSetClkDelays`); the owner keeps the "basic values" Glide programs
  before measuring;
- `sst1InitMonitorDetect`;
- the `voodoo2.ini` DAC path;
- SLI.

These are recorded gaps, see the report.

The owner's sessions are in `voodoo_owner.c`:

- One session per board. A second client gets `EBUSY`; a foreign process gets
  `EACCES`.
- OPEN brings the board up and runs the video mode, then the command FIFO on V2.
  With FULLSCREEN it also takes the relay.
- CLOSE gives the monitor back, then video shutdown and board shutdown.
- A fault gives the monitor back and marks the session LOST; the client's next
  call gets `EPIPE`.

The PCI claim, MTRR (write combining for LFB/texture as Glide's
`sst1InitCaching`), the DRM device, the process-exit hook and the presenter hook
are the binding lane. They are not in round 1, and `scripts/build_kernel.py` does
not link the directory yet.

### 2. Seam, verifier and replayer (decision 1)

**Listed upstream change (next lane, with the dated notice of GLIDE licence
section 3.2(d)).** Under `CIUKI_GLIDE_SEAM`, the store macros become calls into
the CiukiOS glue:

- `GET/GET16/SET/SET16/SETF` in `sst1/incsrc/sst.h:1043-1047`;
- `GET8/GET16/GET/SET8/SET16/SET/SETF` in `cvg/incsrc/fxhal.h:110-116`.

Every store Glide makes to the board therefore reaches the glue with its
address. This is the counterpart of h5's `SET_SWIZZLEHACK` seam. No other Glide
code changes.

The init library (`sst1/init`, `cvg/init`) is not compiled into the client. Its
entry points become glue functions that send `CM_VOODOO_*` requests
(`voodoo_wire.h`), as h5 replaces `fxlinux.c`:

| Init entry point | Request |
| --- | --- |
| `sst1InitMapBoard`, `sst1InitRegisters`, `sst1InitGetDeviceInfo` | QUERY |
| `sst1InitVideoBuffers` | OPEN |
| `sst1InitVgaPassCtrl` | RELAY |
| `sst1InitGamma*` | GAMMA (32-entry table computed in the client with `pow()`) |
| `sst1InitIdle` | IDLE |
| `sst1InitShutdown` | CLOSE |
| `sst1InitCaching` | none |
| `sst1InitSli` | fails (no SLI) |
| `sst1InitNumBoardsInSystem` | 1 |

Under the seam:

- Glide sst1 stores become RECORDS: address and value pairs, with bit 24 marking
  a 16-bit LFB store.
- Glide cvg writes its packets into a RAM ring. The glue sends each written
  range as PACKETS and answers `cmdFifoReadPtr` reads as "reached".
- Glide cvg's LFB/texture stores inside `grLfbLock` become RECORDS. The kernel
  disables the command FIFO around them, as `sst1InitLfbLock/Unlock` do.

The verifier (`voodoo_verify.c`) and replayer follow the semantics stated in
`voodoo_verify.h`:

- Refused: init, video, DAC/CLUT, command-FIFO, interrupt and TMU-init
  registers, and the statistics counters.
- Drawing commands need rectangle clipping, a clip within the screen, a front
  or back draw buffer, and no aux writes without an aux buffer. The commands
  are triangle, Ftriangle, fastfill, the setup unit and packet 3. Under these
  conditions the memory mapper keeps every pixel inside the colour and aux
  buffers. The memory FIFO and command FIFO pages that follow them are out of
  reach.
- The only blit is Glide's SGRAM page fill inside the buffer pages.
- LFB stores stay within the visible buffers for the lfbMode format.
- Texture stores name an existing TMU. TMU memory belongs to the session.
- Control packets: NOP, plus Glide's final local jump, which is consumed.
  Packets 2, 6 and 7 are refused.
- A refused submission changes no state and writes nothing.

The kernel copies the client's data before verifying, so the verified copy is
what gets replayed.

Replay:

- On V1, verified stores become MMIO stores after PCI-FIFO room
  (`status & 0x3f`), as `GR_CHECK_FOR_ROOM` does.
- On V2, the kernel writes verified packets into its own memory command FIFO
  through the BAR0 + 2 MiB window, behind the session's buffers (256 KiB
  maximum).
- The ring is drained before the kernel's own local jump, so the reader never
  runs ahead of the writer.

Voodoo Graphics and Voodoo2 have no bus mastering, so no DMA path exists to
verify.

### 3. Relay owner (decision 3)

The desktop presenter grants the monitor through `struct voodoo_display`, with
`acquire` and `release`:

- RELAY(1) or OPEN(FULLSCREEN) first gets `acquire`, then
  `sst1InitVgaPassCtrl(0)`.
- RELAY(0), CLOSE, a fault, process exit or crash, and a desktop mode change
  call `voodoo_owner_revoke`. It gives the monitor back with
  `sst1InitVgaPassCtrl(1)`, or `voodoo_exit` on a faulted board, without
  waiting on the engine, then calls `release`.
- A mode change keeps the session in windowed mode, and it may ask again. The
  same applies to DOS full screen and suspend.
- Exit, crash or a fault end the session.

The primary adapter keeps running behind the relay. Input stays with the
application's window.

Windowed 3D is the xm_glide "window hack". After each swap the GL module calls
READ (`grLfbReadRegion` of the front buffer, RGB565). The kernel sets the
lfbMode, waits for idle, copies only visible rows and restores the client's
lfbMode. The module then presents the pixels into its window through the
desktop's existing window path in software. This costs one CPU copy per frame:
600 KiB at 640x480.

### 4. Second Mesa core (decision 4)

`drivers/glide` exists only up to Mesa 7.7.1. In 7.8, 7.8.2, 7.9.2 and 7.10.3 it is
absent, per archive.mesa3d.org, listed on 2026-11-25. The GL provider for these
boards is a separate module containing the complete Mesa 7.7.1 core
(`src/mesa`, from `configs/linux-glide` with `FX`), `drivers/glide`, and Glide3x
sst1 or cvg built with the seam. Glide sst1 and cvg export the same symbols, and
fxMesa needs one Glide per process, so there are two modules selected by device
ID: `ciukigl-voodoo1.dll` (sst1) and `ciukigl-voodoo2.dll` (cvg).

This mirrors the Gallium families of `sdk/win32/opengl32/module.c`, whose rule
is one module per process. The classic Mesa 7.11.2 inside `opengl32.dll` is
never mixed with 7.7.1 symbols. Vendoring the 7.7.1 core is a later lane: round 1
vendored only `drivers/glide`, `xm_glide.*`, `fxmesa.h`, `configs/linux-glide`
and the licence documents.

### 5. opengl32 module selection

The family number is `CM_VOODOO_FAMILY` 15 (`voodoo_wire.h`), the next free
value after `CG_FAMILY_I915` 14 in `sdk/gallium/ciuki_gallium.h`. (fx-gpuhist
round 25, lead decision 4: 15 was already the classic i915 driver's
`CM_I915_DRIVER_ID`, assigned earlier by fx-i915 round 2; the board, the newer
of the two, is now family 22, the next free id after 21, in `voodoo_wire.h`,
`sdk/voodoo/mesa/frontend.c` `CMV_FAMILY` and opengl32 `GL_MODULE_FAMILY_VOODOO`.) The board is
not the display service, so the binding exposes it as a separate DRM device next
to the primary adapter's service. QUERY reports the board without touching it.

Proposed policy for the lead: the first GL context of a process decides. The
Voodoo module serves it when a board is present and either:

- the system setting "3D add-in board" is `fullscreen` (the default) and the
  context is full screen; or
- the setting is `always`, which uses the windowed copy.

Otherwise the primary adapter's family serves the process as today. This is
upstream's `MESA_GLX_FX = fullscreen | window | disable` as a CiukiOS setting.
A failed OPEN leaves the process on the primary family. The refusal is recorded
once: `[gl] module refused dll=ciukigl-voodoo2.dll reason=open`.

### 6. Ledger rows

Round 1 keeps `display.3dfx.voodoo-graphics` without an owning driver, so the
ledger rule allows only `absent`, `undecided` or `not-applicable`:

- 2d: `not-applicable`;
- opengl: `absent`, with a basis that now records the owner decision and the
  round-1 state;
- direct3d: `absent`;
- the upstream field names Mesa 7.7.1, Glide3x sst1/cvg and sstfb.c.

When the binding lands, the row gets driver `voodoo` and source table
`voodoo/driver.c matches` (0001, 0002, as `sstfb_id_tbl`). opengl becomes
`implemented` with the Mesa 7.7.1 module. direct3d stays `absent`: WineD3D needs
GL features beyond Voodoo1/2, and 3dfx's own DirectX HAL is not part of the
mandated stack. That last point is a lead decision.

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Bring-up, detection (1-2 TMUs, 2-12 MiB, ICS/AT&T/TI), PCI sequence | `test_voodoo.py` init (chip model) | none (no stock QEMU 3dfx model) | Voodoo Graphics 4/6 MiB, Voodoo2 8/12 MiB | `[voodoo] start pci=121a:000N dac= fbi= tmus= tmu=` |
| Relay owner, revocation | relay, fault | none | pass-through cable, both directions, crash and mode change | `[voodoo] relay 3d/vga reason=` |
| Verifier and replay | triangle_cvg, triangle_sst1, wire | none | Glide test programs and GL sessions | `[voodoo] lost reason=` absent |
| Mesa 7.7.1 module | later lane | none | GL games | renderer string "Mesa Glide" / Voodoo |

### Round 1 status (2026-11-25)

Implemented:

- the contract above;
- the vendored bytes;
- the kernel owner (`voodoo_regs.h`, `voodoo_hw.c`, `voodoo_verify.c`,
  `voodoo_owner.c`, `voodoo_wire.h`, `voodoo_modes.inc`), compiled with the
  kernel's flags and free of FPU instructions;
- host tests on the chip model in `tests/host/voodoo_model.h`, which covers
  PCI gating, three DACs, FBI/TMU memories with their wrap/backing behaviour,
  the dither, a flat rasterizer, fastfill, swap, the page fill and the V2
  command FIFO.

Not yet built: the kernel binding, the seam and glue, the Mesa 7.7.1 core, the
modules and the opengl32 selection. No QEMU, image or hardware evidence exists.
See `build/codex/voodoo12-report.md`.

## fx-voodoo12 round 2 (2026-11-25 21:08, lead)

The lead's round 2 settles the ten round-1 questions by upstream and Windows
behaviour and asks for the remaining pieces. Integration head:
`git merge --no-commit --no-ff wt/beta-img53L` (9372c8d2f) before the work.

### Points settled and how they are implemented

1. **Licence label.** The f7-28 rule ("Licence handling" above): CiukiOS
   code that uses register and timing facts with citations is original
   CiukiOS code; a copied programming fragment keeps the 3dfx notice. The
   kernel files keep `GPL-2.0-only`: `voodoo_regs.h` (register facts),
   `voodoo_modes.inc` (timing facts) and the new `voodoo_clocks.inc` (the
   integers Glide's clock search returns). No Glide statement is in the
   kernel; Glide code is compiled only by the host oracle (point 2) and by
   the client builds, in their vendored files with their notice.
2. **Clocks as Glide's init library programs them.** `voodoo_hw.c` now
   follows Glide for the whole DAC path, not sstfb:
   - access: `sst1InitDacRd/Wr` (cvg `dac.c:58-113`) with
     `sst1InitIdleFBINoNOP`;
   - detection: `sst1InitDacDetect` (`:173-241`), ICS (`:418-470`), AT&T
     (`:268-341`), TI (`:343-416`), 100 attempts each as upstream;
   - indexed mode: `sst1InitDacIndexedEnable` (`:1264-1371`);
   - PLL parameters: `sst1InitComputeClkParams` (`:537-582`) picks the TI
     search (`:686-765`) on a Voodoo2 with a TI DAC and the AT&T search
     (`:590-684`) otherwise (ICS boards included); Voodoo Graphics has only
     the AT&T search (`initvg/dac.c:515-609`, identical body, checked);
   - programming: `sst1InitSetVidClkATT` (`:767-796`) and
     `sst1InitSetGrxClkATT` (`:925-981`) write M, P|N and **L|IB** (AD2/BD2,
     the loop-filter fields) and select them in CC; ICS through
     `sst1InitSetVidClkICS` (`:798-854`) and `sst1InitSetGrxClkICS`
     (`:983-1053`); video mode `sst1InitSetVidModeATT/ICS` (`:1128-1204`);
     `sst1InitSetGrxClk` (cvg `video.c:902-976`: always `sst1InitResetTmus`;
     Voodoo Graphics `initvg/video.c:1077-1110`: the `0xf00000` fix, reset
     only if TREX is busy).
   The kernel has no floating point, so the parameters are Glide's own
   results precomputed: `voodoo_clocks.inc`, 168 rows (kHz, M, N, P, L,
   IB) for every clock the init library requests (16, 30, 40-71 and 50-113
   MHz graphics clocks; each mode's `clkFreq16bpp`/`clkFreq24bpp`).
   `tests/host/test_voodoo.py` regenerates it on every run by compiling the
   upstream functions verbatim from the hash-checked files (an x87 build,
   the arithmetic of every shipped x86 Glide) and compares byte for byte.
   An SSE single-precision run of the TI search differs at 5 exact ties
   (two M/N pairs with the same frequency, e.g. 36 MHz: 18/0/2 and 28/1/2);
   the test proves each is a tie, so the clock is the same either way. The
   Canopus integer branch (`canopus.c:59-149`) is unreachable:
   `fbiBoardID` is 4 bits and `CANOPUS_ID` is 0x10 (`canopus.h:30`).
3. **Clock-delay measurement and monitor detection** (Voodoo2 only; the
   Voodoo Graphics init library has neither):
   - `sst1InitMeasureSiProcess` (cvg `util.c:970-1046`), called by
     `sst1InitFillDeviceInfo` (`info.c:633-635`): PCI configuration 54h, NAND
     then NOR tree; doubled below 3000 (66 MHz PCI). 54h joins the
     configuration registers the owner may write.
   - `sst1InitSetClkDelays` (`video.c:1344-1484`) after the video clock and
     DRAM refresh (`:604-608`): FT 3 below NAND 5000 else 4; TF per TMU 7
     when `sst1InitCalcTClkDelay` (`util.c:1055-1104`: eight constant
     patterns from palette entry 0 through `sst1InitCheckTmuMemConst`
     `:1117-1154`, two triangles `:1156-1183`, `stats.fbiChromaFail`) passes
     at the reset delay (11 for TMU 1/2, 9 for TMU 0), else 6; one more of
     each below 80 MHz; board ID 3 keeps its fixed values.
     `sst1InitIdleFBIWithTimeout` (`util.c:97-148`) timing out is an answer
     there (the test may hang the TMU), not a board fault.
   - `sst1InitMonitorDetect` (`video.c:1256-1337`) at the session's first
     switch of the relay to the board (Glide runs it in
     `sst1InitVideoBuffers(switchPassThru)`, `:637-660`): constant 0x5c
     gamma, refresh/4 retraces, fbiInit6 GPIO_3 read twice with the beam in
     the active area, then the last gamma table again or gamma 1.0. Glide
     uses the result only to order SLI boards (`gsst.c:820-860`); the owner
     logs it.
   Every wait is bounded (200 ms, read caps); a failed wait faults the
   board and the relay-safe exit gives the monitor back.
4. **opengl32 selection** (Windows 9x behaviour): see the client section.
5. **Two client modules**, one per Glide build: see the client section.
6. **Direct3D**: measured, see the client section.
7. **Texture memory cleared at each session open**
   (`voodoo_clear_texture_memory`): every TMU's detected memory written
   with zero through texture space as `info.c sense()` addresses it (RGB565,
   tLOD 0, 128 KiB per `texBaseAddr` step), PCI FIFO room checked every 32
   stores, texture registers left at 0; after the video mode, before the
   command FIFO. Glide clears only the frame buffer.
8. **Identity at boot, bring-up at the first session** (`voodoo_boot`): the
   boot claims BAR0 and logs `[voodoo] board ... bringup=first-session`;
   no register or configuration access until OPEN, which runs
   `sst1InitRegisters` and `sst1InitVideoBuffers` as `grSstWinOpen` does.
9. **A refused relay opens the session windowed**: OPEN(FULLSCREEN) keeps
   the session when the presenter refuses the relay; `info.fullscreen` is 0
   and the client uses the window copy.
10. **Family number**: on the integration head the classic families are
    1-10 (`drm_driver.id`) and the Gallium families 11-14
    (`sdk/gallium/ciuki_gallium.h`, nv30 is 12); 15 stays
    `CM_VOODOO_FAMILY`.

### Kernel binding (`src/kernel/drivers/video/voodoo/driver.c`)

- **Match table** `matches[]` = Linux `sstfb_id_tbl` (121a:0001, 121a:0002);
  the ledger's source for the row. The first function in bus order is used,
  others are counted and left alone.
- **Claim and caching**: BAR0's 16 MiB in the resource registry
  (`registry_claim(RES_MMIO)`, owner `voodoo`). Glide's `sst1InitCaching`
  (`sst1init.c:1136-1215`) makes the lower 8 MiB write-combining except the
  register page. The binding maps the first 2 MiB (registers and their
  chip-field aliases) uncached and the command FIFO window, LFB and texture
  space through `vmm_ioremap(VMM_CACHE_WC)`, which uses the PAT
  write-combining entry and falls back to UC where the CPU has no PAT. The
  kernel's MTRR planner is reserved to the framebuffer, so no variable MTRR
  is programmed (recorded gap for Pentium II-class CPUs: uncached there).
  An LFB read first drains write-combining stores.
- **PCI configuration**: writes only to 40h, 44h, 48h, 54h, C0h, E0h (the
  registers the upstream sequences write); anything else is refused and
  logged once.
- **Client route**: `CIUKI_DRM_VOODOO_TOKEN` (abi.h, value 0x3DF00012) in
  `w32_render3d_call` before the display-service checks; kind
  `CIUKI_DRM_CONTROL`, resource = the private request, the record copied in
  and back after every request (also on error). READ runs in 16 KiB row
  bands. The session is the calling process; the board has its own kernel
  mutex. No new syscall or message number.
- **Hooks**: `proc/process.c close_resources` calls `voodoo_process_exit`
  after `display_present_process_exit` (exit or crash: relay back, then
  `sst1InitShutdown`); `core/display_present.c` calls
  `voodoo_display_event` on a lease grant to another program, a lease
  revoke and the secure attention sequence; `core/display.c` on the DOS
  full screen. The presenter never waits behind a long board request: when
  the board lock is busy the revocation is applied by its holder before it
  unlocks. The relay is granted only when no other program holds a
  full-screen lease and DOS does not own the screen.
- **Build**: the four files are in `scripts/build_kernel.py`'s video list
  (built into VMM.ELF, not a `.CKM` module: the callers name the binding
  weakly, which the module rules forbid).
- **Log lines**: `[voodoo] board`, `[voodoo] start` (DAC, memories, clocks
  with L/IB, NAND/NOR, FT/TF, fullscreen, monitor, texture clears),
  `[voodoo] relay 3d|vga|revoked`, `[voodoo] lost`, `[voodoo] close`.

### Second Mesa core: the finding that blocks decision 4

Mesa 7.7.1 ships `src/mesa/drivers/glide`, but no 7.7.1 makefile builds it
(`sources.mak` has no glide list; `Makefile.mgw` names the removed
`GLIDE_DRIVER_SOURCES`) and its sources do not compile against the 7.7.1
core: 311 errors per chip in 6 of 10 units, measured with the recipe's
flags (`fxvbtmp.h:60` reads `VB->PointSizePtr`, which `tnl/t_context.h:226`
replaced by `AttribPtr[_TNL_ATTRIB_*]`; `fxdd.c:137,422` call
`_mesa_resize_framebuffer` and `_swrast_DrawBuffer`, gone from the core; the
7.7 texture-format rework; the span template order). A bisect over the
official archives (each release's drivers/glide against its own core)
gives 0 errors for 6.2.1 and nonzero from 6.3.2 on (7.0.4 comments the span
unit out of its own list and links with an unresolved symbol). Mesa 6.2.1
is the last release whose fxMesa builds, the base of the community
MesaFX-6.2 line. The choice of core is an owner/lead decision (report
decision 1); the 7.7.1 bytes stay vendored and verified meanwhile.

What does not depend on it is in place (`sdk/voodoo/mesa`,
`build/codex/voodoo12-r2-mesa.md`):

- `third_party/mesa-7.7.1`: the core's dependency closure for
  `configs/linux-glide` (468 files, byte for byte, notices extended);
- `sdk/voodoo/mesa/build.py`: host (`-m32`, static archives) and PE (the
  Gallium modules' profile) recipes for `ciukigl-voodoo1.dll` (Glide sst1)
  and `ciukigl-voodoo2.dll` (Glide cvg) (round 2 point 5: one module per
  Glide build, since both Glides export the same symbols); the core compiles
  for both profiles; the link stops at drivers/glide;
- `sdk/voodoo/mesa/frontend.c`: the 26 `cm_*` exports over fxMesa as
  upstream's `drivers/windows/fx/fxwgl.c` and `drivers/x11/xm_glide.c` bind
  it: `fxMesaCreateBestContext`; full screen through
  `CM_VOODOO_OPEN_FULLSCREEN`; otherwise, or when the relay is refused or
  revoked, xm_glide's window copy (`grLfbReadRegion` of the front buffer
  into opengl32's software present path).

### opengl32 selection (round 2 point 4)

As Windows 9x with a Voodoo add-in board: the 3dfx kit ships a Display
Properties page (`3dfxV2PS.DLL`, Voodoo2 reference kit 3.02.02 readme), and
the page is a front end for Glide's variables, which Glide reads from the
environment, then `HKLM\Software\3Dfx Interactive\Voodoo2\Glide`, then
`HKLM\Software\3Dfx Interactive\Voodoo2` (cvg `init/parse.c:31-36,
1100-1125`). Mesa's own switch is `MESA_GLX_FX` (`docs/README.3DFX:192-200,
382-425`; Win32 `fxwgl.c:313-356` full screen by default). opengl32
(`module.c`, `mesa.c`): family 22 (15 before fx-gpuhist round 25) maps to `ciukigl-voodoo1.dll` (0001) or
`ciukigl-voodoo2.dll` (0002) through a `CM_VOODOO_QUERY`; the first
rendering context of a process decides; a full-screen context (the
program's full-screen lease) takes the board unless `MESA_GLX_FX` starts
with `d`; a windowed one only with `w`; the value is read from the
environment, then the two Glide keys, default full screen. A failed board
OPEN releases the module, logs `[gl] module refused reason=open dll=...`
once, and the primary family serves the process as before. No Display
Properties page writes the setting yet (report decision 3).

### Direct3D (round 2 point 6)

Measured structurally on the host (scenario `d3d-caps-first`): WineD3D's
adapter probe uses opengl32's capability context, which never selects the
board, so the probe runs on the primary adapter's GL and the process keeps
that module (one module per process); a later full-screen D3D context
cannot reach the board. The GL feature comparison (version, extensions,
FBO) could only be read from sources, since fxMesa does not build. Tier:
`absent`. A runtime measurement needs a buildable fxMesa (decision 1) and
WineD3D enumerating the board as a second adapter (report decision 2).

### Glide3x sst1/cvg client builds (`sdk/voodoo/glide`)

- **Builds**: each chip's upstream Linux build (`glide3/src/Makefile.linux`
  `GLIDE_OBJECTS`/`CDEFS`, `USE_X86` unset: C triangle setup and texture
  download), cross-checked by `recipe.check()`; the init library and pcilib
  are not compiled; `init/gdebug.c` and `swlibs/fxmisc/{fxos,fximg}.c` stay
  upstream. Recipe API for the modules: `sources/flags/includes/defines/
  patched/check(root, chip)`.
- **Listed upstream changes** (`sdk/voodoo/glide/PATCHES.md`, applied
  `patch --fuzz=0` to build copies; each modified file carries the dated
  notice of GLIDE licence 3.2(d)): 0001/0002 the store seam
  (`sst1/incsrc/sst.h:1042-1047`, `cvg/incsrc/fxhal.h:110-116`, under
  `CIUKI_GLIDE_SEAM`); 0003/0004 LFB window hooks in `grLfbLock`/
  `grLfbUnlock` (`glfb.c` of each chip), because the lock pointer is written
  with plain stores (Mesa's span functions), not through the macros.
- **Routes**: sst1 register, triangle, texture and packer-workaround stores
  → RECORDS (batched in order); cvg ring → PACKETS (the kernel consumes
  Glide's wrap jump; the glue answers `cmdFifoReadPtr` so Glide's lap
  counting in `fifo.c:574-620` advances); lock-pointer stores → LFB records
  by comparison with the locked image; lock reads and `grLfbReadRegion` →
  `CM_VOODOO_READ_BUFFER` (front, back or aux; added to the wire, 0x59);
  register loads answered by the glue. Locks the comparison cannot
  reproduce (8888 writes, pixel pipeline) return `FXFALSE` before any store,
  so Mesa falls back to software spans.
- **Init entry points** (`init_sst1.c`, `init_cvg.c`) → QUERY/OPEN/RELAY/
  GAMMA/IDLE/CLOSE; gamma tables computed in the client as `gamma.c` does.
  Glide detects memory at `grGlideInit`; QUERY reports memory only after the
  board's first bring-up, so the glue runs one windowed OPEN/CLOSE probe the
  first time (report decision 4).
- **Board window**: the module reserves 16 MiB laid out as BAR0 with only
  the ring (2-4 MiB) and LFB window (4-6 MiB) accessible, so any access that
  bypasses the seam faults.
- **Verifier change**: texture-space stores with TMU select 3 (sst1's packer
  workaround, `fxglide.h:1243-1290`) are accepted; they can only reach the
  session's own texture memory, cleared at every OPEN.

The Voodoo2 OPEN makes one `nopCMD` store while initEnable has PCI FIFO
writes off: Glide's own `sst1InitCmdFifoDirect` (`util.c:767-784`) calls
`sst1InitIdle` there; the kernel keeps upstream's sequence and the model
counts it (tests compare the count before and after OPEN).

## fx-voodoo12 round 3 (2026-11-25 22:47, lead)

Lead decision (owner: "the best and complete"): the Voodoo GL provider uses the complete Mesa 6.2.1 core with its
fxMesa driver, unmodified, vendored byte for byte as a second GL core used only for these boards; it replaces the
Mesa 7.7.1 plan of rounds 1-2 (section "Second Mesa core: the finding that blocks decision 4"). Round 3 also covers
the board as a Direct3D secondary adapter, the Display Properties page with 3dfx's registry keys, board memory from
Glide's detection path, write combining through an MTRR on CPUs without PAT, every LFB lock type Glide and fxMesa use,
the two GL modules and the Glide DLLs for Glide games.

### Kernel: detection at QUERY and write combining without PAT

**Board memory from Glide's own detection path, without a full bring-up.**
Glide reads the board's memory at `grGlideInit`, before any window:
cvg `glide3/src/gpci.c:432-476` (`_grSstDetectResources`) runs
`sst1InitMapBoard`, `sst1InitCaching`, `sst1InitRegisters` (which calls
`sst1InitFillDeviceInfo`, the memory and TMU detection by rendering,
`cvg/init/info.c:566-636`) and `sst1InitGetDeviceInfo`, which only copies
the board record (`info.c:550-557`); sst1 does the same three calls
(`sst1/init/init.c:161-163` with `initMapBoard` at `:257-273`, `initvg/info.c:484-490`). The video timing,
the relay switch and the command FIFO belong to `grSstWinOpen`
(`sst1InitVideoBuffers`, `sst1InitCmdFifo`). The owner now does exactly
that at the first `CM_VOODOO_QUERY` of an idle board
(`voodoo_owner_detect`, `voodoo_owner.c`): `voodoo_board_init` (MapBoard
defaults + Registers + FillDeviceInfo), the result kept
(`struct voodoo_found`: DAC, FBI MiB, TMUs, TMU MiB), then
`voodoo_board_shutdown` (`sst1InitShutdown` + sstfb's final VCLK/initEnable
writes), the state every session close leaves. Later QUERYs answer from the
kept result without a register or configuration access; during another
program's session the OPEN's own detection answers (every OPEN refreshes
the result). A failed detection gives the monitor back (`voodoo_exit`) and is
kept as the QUERY's answer (no retry storm from each process's first GL
context); the next OPEN brings the board up again. Round 2 point 8 stands:
identity only at boot, the full bring-up at the first session. Deviation,
recorded: Glide leaves the board initialised between `grGlideInit` and
`grGlideShutdown`; the kernel has no owner between a QUERY and an OPEN, so
it shuts the board down after detecting it. Log: `[voodoo] detect
pci=121a:<dev> dac=<n> fbi=<MB> tmus=<n> tmu=<MB>/<MB> pid=<p>` (or
`result=<errno> reason=<why>`); the boot line now ends
`detect=first-query bringup=first-session`. The Glide glue's first-time
windowed OPEN/CLOSE probe (round 2 decision 4) is replaced by QUERY (GLIDE
section below).

**Write combining through an MTRR on CPUs without PAT.** Upstream:

| Source | Ranges | Rule |
| --- | --- | --- |
| Glide sst1 `sst1InitCachingOn` (`sst1/init/initvg/sst1init.c:872-904`, called by `vgdrvr.c:93`) | WC over BAR0's 16 MiB | an exact WC pair already present is reused (`pciFindMTRRMatch`), else a free pair |
| Glide cvg `sst1InitCaching` (`cvg/init/sst1init.c:1135-1215`, called by `glide3/src/gpci.c:472`) | WC over the first 8 MiB (registers, command FIFO, LFB), UC over the first 4 KiB | "We only succeed if we have them both since having only uswc seems to cause problems" |
| Linux v6.1 `sstfb.c:1371-1378` | none | plain `ioremap` of the registers and of the 4 MiB LFB; sstfb programs no MTRR and no WC (file SHA-256 `428410a7…eaaf`, torvalds/linux tag v6.1) |

So the directive's "as Glide and Linux sstfb do" holds for Glide only;
the kernel follows Glide. `mtrr_device_write_combining(phys, wc_bytes,
uc_bytes)` (`core/mtrr.c`, `ciuki/mtrr.h`) programs Glide's pairs when the
CPU's PAT cannot give WC (`mtrr_pat_write_combining()` false: no PAT,
Pentium II class): Voodoo Graphics `(BAR0, 16 MiB, 0)`, Voodoo2 `(BAR0,
8 MiB, 4 KiB)`, both pairs or nothing. It reuses an exact pair already there,
refuses (nothing written) when the MTRRs or WC are unavailable, the caches are
disabled, a valid pair overlaps the range without matching it (a BIOS UC pair
over the PCI hole would win over WC anyway, SDM Vol. 3A 12.11.4.1), an E820
descriptor other than reserved overlaps it, or too few pairs are free; it uses
the framebuffer planner's SDM 12.11.8 sequence (`set_begin`/`set_end`, now
shared with `program_wc`), interrupts off, and reads every written MSR back.
The pairs are never retired (the board lives as long as the machine); the
framebuffer's own pairs and later extensions use other free slots and leave
them alone (host test), and suspend restores all variable pairs
(`arch/sleep.c`). The binding asks for them before mapping the board (Glide's
order; Linux `arch_phys_wc_add` before `ioremap_wc`): under the WC pair the
UC- alias `vmm_ioremap` gives without PAT (`PTE_PCD`) is WC, while the
register alias stays UC (`PCD|PWT`, SDM Table 12-7). On Voodoo2 the texture
space (8-16 MiB) stays UC, as in Glide cvg, whose textures go through the
command FIFO. The boot line reports `cache=uc+wc` (PAT), `cache=uc+mtrr-wc8`
or `uc+mtrr-wc16` (MTRR) or `cache=uc`; mtrr.c logs `[mm] mtrr device wc
base=... size=... uc=... result=... programmed=n reused=n`. LFB reads drain
the write-combining buffers with `cpu_write_drain` (a locked add) instead of
`framebuffer_write_drain`, which drains only when the framebuffer has a WC
MTRR.

### Mesa 6.2.1 core and fxMesa modules (`third_party/mesa-6.2.1`, `sdk/voodoo/mesa`)

The Voodoo GL provider is the complete Mesa 6.2.1 core with its fxMesa driver, unmodified (round 2 bisect: the
last official release whose `drivers/glide` builds against its own core).

- **Vendored** (`third_party/mesa-6.2.1`, 320 files, `SHA256SUMS`, `UPSTREAM.json`, `NOTICE.txt`): archive
  `https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.2.1.tar.gz`, SHA-256 `ba7b9cdb…8fbb` (fetched twice,
  identical; upstream published no checksum, its `docs/news.html` says "tbd"). Every unit of `src/mesa/sources`
  `CORE_SOURCES` and `COMMON_DRIVER_SOURCES` (135), all 17 files of `drivers/glide`, the header closure
  (`clang -M`, both profiles, both chips), and as references `configs/{default,linux-glide,linux-x86-glide}`,
  `src/mesa/{sources,Makefile,Makefile.mgw}`, `drivers/x11/xm_api.c`, `docs/{COPYING,license.html,README.3DFX}`.
  Licences: MIT (core, fxMesa), LGPL-2+ (`include/GL/fxmesa.h`), SGI Free Software License B 1.1 (`glext.h`,
  `glcore.h`).
- **Recipe** (`sdk/voodoo/mesa/build.py`): `src/mesa/Makefile`'s stand-alone libGL (CORE + COMMON + GLIDE driver
  sources) with `configs/linux-glide`'s C configuration (`-DFX -DPTHREADS`, no x86 assembly: the modules run on
  every i686 of the baseline, and `Makefile.mgw` adds the assembly only with X86=1). `-O2` without upstream's
  `-ffast-math` (exact IEEE, identical results on both profiles). No unit is adapted. Host `-m32` archives for the
  tests; PE modules through the Gallium profile's `link_pe`: `ciukigl-voodoo1.dll` (Glide3x sst1) and
  `ciukigl-voodoo2.dll` (Glide3x cvg), 26 `cm_*` exports, imports `msvcrt.dll` and `kernel32.dll` only. The PE
  profile leaves `__WIN32__` undefined, so `fxdd.c:1626-1645`'s Win32-only WGL names are not in `GL_EXTENSIONS`
  (opengl32 reports the WGL extensions itself); `fxapi.c`'s Linux signal handlers are host-only and switched off
  in the tests with upstream's `MESA_FX_NO_SIGNALS`.
- **Frontend** (`sdk/voodoo/mesa/frontend.c`): unchanged over the 6.2.1 fxMesa API (`include/GL/fxmesa.h`):
  `fxMesaCreateBestContext` as `fxwgl.c:313-377` and `xm_api.c:1808-1877`; full screen through the relay, else
  `FXgetImage`'s copy (`xm_api.c:2259-2340`).
- **GL strings** (measured): `Brian Paul` / `Mesa Glide v0.62 Voodoo Graphics` or `Mesa Glide v0.62 Voodoo2` /
  `1.2 Mesa 6.2.1`; 256 texels max; 2 texture units on Voodoo2 only (ARB_multitexture), none of ARB
  texture_env_combine/dot3/cube_map/compression, FBO or fragment programs; software ARB/NV vertex programs and
  VBOs from the core. 1.2, not 1.3: `main/get.c:6483-6547`.
- **Known upstream leak** (unchanged code): 6768 bytes per context (`fxddtex.c:457-474` skips
  `_mesa_delete_texture_object` for the core's default and proxy textures; `tnl/t_vertex.c:1283-1290` keeps the
  codegen buffer).
- `third_party/mesa-7.7.1` is removed: nothing builds it, and `tests/host/test_voodoo.py` checks the 6.2.1 tree (and that
  the 7.7.1 tree is gone).

### LFB locks and the Glide DLLs (`sdk/voodoo/glide`)

**LFB locks: every type through the copy path.**

- A write lock's window (`glue.c`) starts as a baseline. The units that differ from it are sent as LFB records with the lock's `lfbMode`, so the board converts them as it converts the application's stores (format, lanes, swap, swizzle, origin, pixel pipeline).
- Raw locks: the baseline is the store the board turns into the pixel it holds. This is exact for 565, 888, 8888, depth halves and ZA16; 555/1555 use the nearest preimage (one green step).
- Pixel-pipeline locks: per-lock sentinels, missing a written pixel with probability 2^-16 (16-bit) or 2^-32 (32-bit). The chroma key is used when keying is on, which is exact.
- The only refusal is a second lock held at once on another buffer or origin (one shared pointer). fxMesa's `glBitmap`/`glDrawPixels` therefore take the hardware pipeline path again.
- The verifier refuses LFB stores that would reach a missing aux buffer, and pipeline stores to a draw buffer other than front/back.
- The window is 4-8 MiB (4096-byte rows for 32-bit formats).

**Glide2x and the game DLLs.**

- Glide2x sst1/cvg are vendored from the same commit (`third_party/glide3x/glide2x`, 123 files).
- They are built as recipe chips `g2-sst1`/`g2-cvg` with listed changes 0005-0008 (the round-2 seam and hooks).
- `dll.py` builds `glide{3,2}x-voodoo{1,2}.dll` (`__stdcall`, exports `_name@N` as MSVC gave 3dfx's `Makefile.win32` builds) and the front `glide3x.dll`/`glide2x.dll`, which load the board's build named by `CM_VOODOO_QUERY` at the first call. Without a board, every export returns 0.
  Superseded for the no-board case by fx-hlupd12u (2026-11-27, `docs/validation/fx-hlupd12u.md`): without a board the front DLL refuses `DLL_PROCESS_ATTACH`, so it does not load at all, as on a Windows 9x machine where no 3dfx kit was installed; the stubs remain for a name the board's build lacks.
- Glide init uses QUERY alone; the kernel runs Glide's detection.

**Voodoo2 control-panel settings.**

- cvg's `sst1InitGetenv` order is environment, then `HKLM\Software\3Dfx Interactive\Voodoo2\Glide`, then `...\Voodoo2` (`parse.c:1100-1145`).
- It feeds `SSTV2_REFRESH_<res>`/`SSTV2_SCREENREFRESH`/`SSTV2_SCREENREZ` (`video.c:1021-1245`, applied before the OPEN) and `SSTV2_*GAMMA`.
- Voodoo Graphics has no registry path upstream; its glue is environment-only.

**Video timings (parent, after the GLIDE lane's decision 5).** The glue asks for exactly the timing Glide's
`sst1InitFindVideoTimingStruct` selects, so the kernel's table now holds every timing that routine can return
without SLI (`voodoo_modes.inc`, regenerated from the vendored headers by the round's scratch generator, kept as
`build/codex/v12r3-gen_modes.py.txt`; the 17 earlier rows are reproduced byte for byte): cvg 512x256@60,
512x384@60/75/85/120, 640x400@70/75/85/120, 640x480@60/75/85/120, 800x600@60/75/85/120, 856x480@60,
960x720@60/75/85, 1024x768@60/75/85 (`init/video.c:1082-1190`); sst1 512x256@60, 512x384@60/72/75/85/120,
640x400@70/75/85/120, 640x480@60/75/85/120, 800x600@60/75/85, 856x480@60, 960x720@60 (`init/initvg/video.c:916-975`).
The SLI-only rows (cvg 512x384@72, `*_NOSCANDOUBLE`) and the `H3D` entries are not reachable on one board. Glide's
PLL table (`voodoo_clocks.inc`) was regenerated for the new clocks by `test_voodoo.py --write-clocks` (38 rows
added, none changed). `voodoo_find_mode` also applies the routine's per-resolution fallback (a rate Glide lacks for
the resolution gives its base timing: 70 Hz for 640x400, 72 Hz for sst1 512x384, 60 Hz otherwise), and the sst1 glue
(`init_sst1.c`) applies the client's part of the routine: `SST_SCREENREZ`/`SST_SCREENREFRESH` and the 512x384 rule
(60 Hz only with `SST_ARCADE`). The control panel's 120 Hz choice therefore opens the 120 Hz timing where Glide has
one and the base timing where it has none (cvg 1024x768, sst1 800x600), as on Windows.

### Direct3D: the board as a secondary adapter

As Windows 9x with a 3dfx kit installed, the board is a DirectDraw **non-display device** and Direct3D's **second
adapter** (DirectX 6 SDK: `DirectDrawEnumerate` lists "the primary DirectDraw display device and a non-display device
(such as a 3-D accelerator that has no 2-D capabilities) if one is installed"; `DirectDrawEnumerateEx` lists it for
`dwFlags` 0 and `DDENUM_NONDISPLAYDEVICES`, with a NULL monitor; Direct3D 8 on Windows 98 numbers the Voodoo2 adapter
1). Kits: Voodoo2 3.02.02 (`3dfxV2.DRV`, D3D 4.12.01.1151, INF device "Voodoo2 3D Accelerator"), Voodoo Graphics
3.01.00 (`MM3DFX.DRV`, DirectX 4.10.01.0017).

- **opengl32, one module per adapter** (as the Windows ICD runtime keeps one dispatch table per context): the board's
  module has its own slot beside the primary adapter's; the generated dispatch keeps one entry cache per slot
  (`sdk/mesa/generate_dispatch.py`). Private entries for WineD3D: `gl_board_query` (device, revision, FBI and TMU 0
  bytes; one QUERY; FALSE without a board or with the setting `d`), `gl_caps_context_board` (a windowed 640x480
  board session for the probe), `gl_board_context` (the board or nothing), `gl_caps_format_board` (16-bit depth, no
  stencil or alpha). The board's gamma and window answers are FALSE. Round 2's selection is unchanged.
- **Authored DirectDraw**: enumerates the board (GUID `{3dfa0012-7c1b-4b1e-a12f-766f6f646f6f}`, CiukiOS's; "Voodoo2 3D
  Accelerator"/"voodoo2", "Voodoo Graphics 3D Accelerator"/"voodoo"); creating it hands the program Wine's DirectDraw
  on adapter 1.
- **WineD3D** (platform patch, zero fuzz): adapter 1 for the board (also beside a no3d primary when the display has no
  GL); its own capability context, formats, contexts and identity (121a:0001/0002); offscreen mode per adapter,
  applied at device creation; per-adapter no3d tests; Wine DirectDraw maps the GUID to adapter 1 and lists it.
- **Feature check** (measured fxMesa strings, patched sources): passes; feature level 6 (Voodoo2) / 5 (Voodoo
  Graphics); legacy texture environment; backbuffer offscreen rendering; no windowed rendering. Direct3D tier:
  `partial` proposed (runtime evidence pending).
- Limits: desktop mode list on adapter 1; a full board session per probe; one fxMesa context per process.
- Relation to the Display Properties page: CiukiOS's Direct3D on the board is WineD3D over the board's GL module and
  Glide, so the refresh, gamma and vertical-sync values it follows are the Glide key's (the page writes the same
  refresh and gamma into both keys; `SSTV2_SWAPINTERVAL` in the D3D key has no reader in CiukiOS yet).

### Display Properties page and 3dfx registry keys

3dfx's Windows driver for the Voodoo2 added a "3Dfx Voodoo2" tab to Display
Properties (3dfx, Voodoo2 Support Guide and FAQ, T. Tamasi, 1998-02-27,
groups.google.com/g/3dfx.products.voodoo2/c/5BFm3u-je6U: "right click on
desktop to bring up display properties and click on the 3Dfx Voodoo2 Tab";
the refresh rate under the resolution; Advanced: vertical sync off "in both
Glide and D3D games"). The page is `3DFXV2PS.DLL`, "Voodoo 2 Display Control
Page" (Creative 3D Blaster Voodoo2 CD README, 1998, archive.org item
`3-dbvoodoo-2_202302`); the Voodoo2 INF registers it as the "3Dfx Voodoo2
Property Sheet" (`{00BD7141-4A41-11d1-89EA-0020AFC43773}`, InProcServer32
`3dfxv2ps.dll`) and writes `Software\3Dfx Interactive\Voodoo2\Glide`
defaults `SSTV2_RGAMMA/GGAMMA/BGAMMA` "1.30" and `SSTV2_REFRESH_<res>` "60"
(INF quoted in falconfly.vogonswiki.com YaBB thread 1112441319). The README's
registry reference:

| Key (HKLM) | Value | Type | Meaning |
| --- | --- | --- | --- |
| `SOFTWARE\3Dfx Interactive\Voodoo2\D3D` and `...\Glide` | `SSTV2_REFRESH_512x384`, `_640x400`, `_640x480`, `_800x600`, `_1024x768` | REG_SZ | "60", "75", "85", "120" (640x400 also "70") |
| both | `SSTV2_RGAMMA`, `SSTV2_GGAMMA`, `SSTV2_BGAMMA` | REG_SZ | gamma per channel |
| `...\D3D` | `SSTV2_SWAPINTERVAL` | REG_DWORD | 0 = "VSync OFF" |
| `...\Glide` | `FX_GLIDE_SWAPINTERVAL` | REG_DWORD | 0 = "VSync OFF" |

"Glide applications use the same Refresh Rate and Gamma settings as Direct3D
applications." Glide reads every one of these through `sst1InitGetenv`: the
environment, then `HKLM\Software\3Dfx Interactive\Voodoo2\Glide`, then
`...\Voodoo2`, REG_DWORD as decimal text (cvg `init/parse.c:31-36,
1028-1052, 1100-1125`; `fxglide.h:473` includes `sst1init.h`, whose
`GETENV` is `sst1InitGetenv`, so `gpci.c:745-758`'s `FX_GLIDE_*` reads go the
same way); the refresh override is `init/video.c:1082-1190` (75, 85, 120 Hz,
anything else the mode's base rate), gamma `init/gamma.c:46,90-120` (default
1.3, the user value scales the request). Voodoo Graphics' init library has
no registry path (environment only, `SST_*` names), and no 3dfx page for it
was found.

CiukiOS (`apps/control/voodoo_page.inc`, `voodoo_settings.inc`,
`voodoo_settings.h`): Display Properties gains a fifth tab, "3Dfx Voodoo2"
(or "3Dfx Voodoo Graphics" for 121a:0001), only when the device snapshot has a
board (`main.c voodoo_board`), as the tab appeared once the driver was
installed. It offers: "Use the 3D board for: Full-screen programs /
Full-screen and windowed programs / No programs" (`MESA_GLX_FX` "fullscreen",
"window", "disable": the round 2 point 4 setting opengl32 reads in Glide's
order, Mesa `docs/README.3DFX`); the refresh rate per resolution (the
README's five, "Program default" removes the value); gamma (one slider for
the three channels, 0.50-3.00, default 1.30); vertical sync for Glide and for
Direct3D programs. Apply/OK writes through the Control Panel's Win32 registry
exchange (`desk_w32_exchange`, as Fonts does): refresh and gamma into both the
Glide and D3D keys, `FX_GLIDE_SWAPINTERVAL` (Glide key) and
`SSTV2_SWAPINTERVAL` (D3D key) as REG_DWORD 0 when sync is off and removed
when on, `MESA_GLX_FX` REG_SZ in the Glide key; the same names are removed
from the `Voodoo2` key, which Glide reads second; then FLUSH. A
non-administrator's write is refused (`-EACCES`: "Only administrators can
change the 3D board settings.") and OK keeps the sheet open on the message.
The page reads what Glide would read (Glide key, then Voodoo2 key, no
environment). The Glide game DLLs (`glide2x.dll`/`glide3x.dll`) read these
values as Glide does on Windows (GLIDE section). The GL modules' Glide reads
the environment only: the module cannot import advapi32 under the Gallium
`link_pe` review list and no registry reader crosses the `cm_*` boundary yet,
so for OpenGL programs only `MESA_GLX_FX` (read by opengl32) applies (a
remaining gap). The D3D key's values are written for fidelity, but
CiukiOS's Direct3D on the board runs WineD3D over the board's GL module and
Glide, which read the Glide key (D3D section).

## fx-voodoo12 round 4 (2026-11-26 09:15, lead)

Directive section "Round 4", items 1-8 follow Glide/Windows or keep the capability; then the image inclusion and the
classifications. The integration's newer platform was merged first (`git merge --no-commit --no-ff wt/beta-img53L`:
two additive conflicts, `apps/control/po/it.po` and `tests/host/mtrr_test.c`, both sides kept).

### Items 1, 2 and 6: confirmed, nothing to change

- **Glide DLL scheme (1).** Per-chip `glide{2,3}x-voodoo{1,2}.dll` plus the front `glide2x.dll`/`glide3x.dll`, which
  load the board's build at the first call (round 3, `sdk/voodoo/glide/dll.py`, `front.c`), as on Windows 9x each
  board's kit installed its own build (Voodoo Graphics kit 3.01.00 `voodoo.inf` and Voodoo2 kit 3.02.02 `voodoo2.inf`
  copy `GLIDE2X.DLL`/`GLIDE3X.DLL` to DestDir 11).
- **16-bit pixel-pipeline locks (2).** Kept, no software fallback; the 2^-16 miss probability per written pixel
  (exact with a chroma key) stays listed (round 3 decision G2).
- **Mesa 6.2.1 build (6).** Accepted and listed: the unmodified upstream per-context leak (6768 bytes,
  `fxddtex.c:457-474`, `t_vertex.c:1283-1290`) and `-O2` without upstream's `-O3 -ffast-math`
  (`configs/linux-glide`; exact IEEE results, identical across profiles).

### Item 3: the CiukiOS window copy for Glide games

A session without the pass-through relay (refused at `grSstWinOpen`, revoked by the desktop, or released by the program)
copies the front buffer after each `grBufferSwap` into the window `grSstWinOpen` named (NULL: `GetActiveWindow`,
Glide's own definition), widened from RGB565 as the OpenGL path does and stretched with `StretchDIBits`. The relay is
asked for again when the window becomes the foreground window and the program's last request was the board (Windows 9x
activation). Wrappers are exported under `grSstWinOpen`/`grBufferSwap`/`grSstWinClose` (`dll.py` `WRAPPED`,
`sdk/voodoo/glide/window.{c,h}`); Glide is unchanged. The glue's flush now refreshes the relay state
(`CM_VOODOO_QUERY`), so the OpenGL modules' copy also follows a revoke (a defect found and fixed in this round).
Upstream Glide has no window copy; this is CiukiOS glue (owner-approved windowed copy path).

### Item 4: the Display page's settings for OpenGL programs

`cm_display.registry` (`sdk/mesa/ciuki_mesa.h`, optional, last member; private header, not shipped in the SDK, so no ABI
record) carries opengl32's HKLM reader (`gl_module_registry`, the reader that already serves `MESA_GLX_FX`) to the board's
module, whose frontend binds it as the Glide glue's `io.registry`. In `ciukigl-voodoo2.dll`, Glide3x cvg's
`sst1InitGetenv` (environment, then `Voodoo2\Glide`, then `Voodoo2`: cvg `init/parse.c:1100-1145`, `GetRegistryKey`
`:1028-1052`) then applies `SSTV2_REFRESH_<res>`, `SSTV2_*GAMMA` (scaling the 1.3 Glide asks for at open,
`gsst.c:1476`) and `FX_GLIDE_SWAPINTERVAL` (`gpci.c:753`, `gglide.c:988`) as for Glide games. Voodoo Graphics' Glide
has no registry reader upstream (only cvg's `parse.c` calls `RegQueryValueEx`) and is unchanged; fxMesa's own
`MESA_FX_*` settings stay environment-only, as upstream.

### Item 5: Direct3D with the strings 3dfx's Windows drivers used

Windows 9x DirectDraw lists a non-display driver from `HKLM\hardware\DirectDrawDrivers\<GUID>` (`Description`,
`DriverName`), which the 3dfx kit INFs write. Read from the original kits (downloaded, unpacked with 7z, not run, deleted):

| Kit | Archive SHA-256 | INF SHA-256 | GUID | Description | DriverName | DeviceDesc |
| --- | --- | --- | --- | --- | --- | --- |
| Voodoo Graphics 3.01.00 (`rkvg.exe`, archive.org `softwarevoodoowindowsdriverkitversion3.01.00`) | `1858b298...b83b` | `voodoo.inf` `b56ea522...b272` | `{3A0CFD01-9320-11cf-ACA1-00A02413C2E2}` | `3dfx DirectX Driver` | `mm3dfx` | `Voodoo Graphics 3D Accelerator` |
| Voodoo2 3.02.02 (`voodoo2-30202.zip`, 3dfx.retropc.se) | `56e3837c...1158` | `voodoo2.inf` `6aa9a699...3407` | `{472BEA00-40DF-11D1-A9DF-006097C2EDB2}` | `Voodoo2 DirectX 7 Driver` | `3dfxV2` | `Voodoo2 3D Accelerator` |

Earlier kits use the same GUIDs (Voodoo Graphics `VOODOO.INF` DirectX release 2.16: "3Dfx DirectX 5 Driver"; Voodoo2
2.18: "Voodoo2 DirectX 6 Driver"; Microsoft's DirectX `DXMM3DFX.INF`: "3Dfx Interactive DirectX Driver", `mm3dfx`);
CiukiOS uses the last kits' strings. The authored DirectDraw (`sdk/win32/ddraw/device.c` `dd_voodoo_guids`) enumerates
the present board under its kit's GUID, description and name and refuses the other chip's GUID with
`DDERR_INVALIDDIRECTDRAWGUID` (a driver that is not installed), after one `gl_board_query`; the Wine 9 platform patch
uses the same two GUIDs and names, and WineD3D's adapter description is the same `Description`. The round-3 CiukiOS GUID
`{3dfa0012-...}` is gone. `config/wine9-d3d.json` re-recorded from two identical builds (patch `20f38829...`, ddraw.dll
and wined3d.dll changed, d3d8/d3d9 identical).

### Item 7: exact colours and orientation in the chip model

`tests/host/voodoo_model.h` now computes the pixel pipeline from the register state (re-expressed from MAME 0.270
`src/devices/video/voodoo_render.cpp`, BSD-3-Clause, no code copied; file hashes in the lane report): iterated RGBA/Z/W
from the fixed and float registers with Glide's sub-pixel adjust, fbzMode's Y origin about fbiInit3 yOrigin, clipping,
stipple, depth, the texture combine units (TMU1 then TMU0), the colour/alpha combine unit with chroma key and alpha mask,
alpha test and blend, every texture format with NCC and palettes, the 4x4/2x2 dither or truncation to RGB565, the
Voodoo2 setup unit (sVertex, packet 3 with float colours, strips, fans, culling). The triangle tests of the kernel
(triangle_cvg, triangle_sst1), Glide sst1/cvg and Mesa fxMesa on both chips check exact pixels with expected values
derived from the vertices and the documented arithmetic. Not evaluated: fog, trilinear, the LFB pipeline subset.

### Item 8: the board initialised from its first session until shutdown

Glide keeps the board initialised from `grGlideInit` (`gpci.c:561` hwInitP) to `grGlideShutdown`
(`gglide.c:2019-2026`), and `grSstWinOpen` skips `sst1InitMapBoard`/`sst1InitRegisters` on an initialised board
(`gsst.c:480-549`). The kernel owner is the one Glide instance of every program, so:

- the first QUERY or OPEN brings the board up and it stays initialised (no `sst1InitShutdown` after the detection);
- a session close runs `voodoo_session_end`: the part of `sst1InitShutdown` before its `SSTV2_NOSHUTDOWN` test
  (`sst1init.c:879-894`: idle, command FIFO off, idle) and `sst1InitVideoShutdown(switchPassThruToVGA)`
  (`video.c:773-801`), with the relay on the VGA first; registers, memory configuration, DRAM refresh and the graphics
  clock stay;
- the next OPEN goes straight to the video buffers, clears texture memory and senses the monitor again;
- a refused mode keeps the board initialised (grSstWinOpen's BAILOUT keeps hwInitP); a fault gives the monitor back
  and the next OPEN brings the board up again;
- `voodoo_power_down` (driver.c) is grGlideShutdown: the terminal power sequences (orderly after the DOS display owner
  and the display stop, stage record `voodoo`; forced off) run `sst1InitShutdown` once and nothing opens afterwards;
  standby runs it too, because the board loses its state (the next OPEN brings it up; a live session is ended as a
  crash ends it, monitor first). Hooked weakly from `core/power_quiesce.c`. Boot line `kept=until-shutdown`.

### Image inclusion and inventories

- `scripts/win32/voodoo.py` (run by `make apps` after the builtins) builds the two GL modules and the six Glide DLLs
  (10 s, cached on the hash of its inputs, reproducible), checks their imports (modules msvcrt/kernel32; Glide fronts
  msvcrt/kernel32; per-chip builds also advapi32/user32/gdi32) and writes `build/apps/win32/voodoo/voodoo.json`.
- `scripts/build_image.py` stages them, hash-checked, as `/WINDOWS/SYSTEM/CIUKIGL-VOODOO{1,2}.DLL`,
  `GLIDE{2,3}X.DLL` and `GLIDE{2,3}X-VOODOO{1,2}.DLL`: plain system DLLs, not builtins (a builtin binds to the system
  copy, so a game's own `glide2x.dll` would be overridden; Windows searches the application directory first). The
  directory is already in the System File Checker baseline. Notices: `/system/licenses/Mesa-6.2.1-{NOTICE.txt,
  COPYING.txt,license.html,UPSTREAM.json}`; Glide's are already installed.
- `config/release-sources.json`: `mesa-6.2.1` (binary, CIUKIOS.TXZ, notices) and the Glide row's binaries;
  `config/cd-components.json` source tree includes `third_party/mesa-6.2.1/`; `docs/credits.md` and the About data
  (`apps/desktop/credits.inc`) list Mesa 6.2.1 and the Voodoo Glide builds; `third_party/glide3x/NOTICE.txt` names the
  new derivative binaries.
- Native layout: every hit of the lane (109 lines from rounds 1-4) is classified in
  `config/native-layout-classes.json`; the gate's remaining 117 unclassified and 42 stale hits belong to other lanes.

## fx-voodoo12 round 5 (2026-11-26 10:15, lead)

Directive section "Round 5", items 1-6, following Glide and Windows 98. The integration's newer platform was merged first
(`git merge --no-commit --no-ff wt/beta-img53L`, 10 commits, no conflict).

### Item 1: the board lifecycle per program, nothing at standby (corrects round 4's item 8)

Upstream facts (vendored Glide):

- cvg `grSstWinClose` (`glide3/src/gsst.c:1633-1730`): `sst1InitIdle`, `sst1InitCmdFifo(FXFALSE)`, `sst1InitIdle`,
  `sst1InitCaching(FXFALSE)`, `sst1InitShutdown`, `hwInitP = FXFALSE`. sst1 `grSstWinClose` (`gsst.c:1078-1130`):
  `initIdle`, `initDisableTransport`, `initRestoreVideo`, which is `sst1InitShutdown` (`init/vgdrvr.c:79-81`).
- `grGlideShutdown` (cvg `gglide.c:1980-2034`) closes every board and shuts down one a program only initialised: "only
  necessary to properly shutdown the hw and vxd if the application never called grSstWinOpen because they are doing some
  sort of hw/dll detection".
- Every Glide DLL runs `grGlideShutdown` from `DllMain(DLL_PROCESS_DETACH)` (cvg `gpci.c:341-347`, sst1 Glide3x
  `gpci.c:162-167`, Glide2x sst1 `glide/src/gpci.c:141-146`).
- The next `grSstWinOpen` brings the board up again ("If we've been closed via grSstWinClose then we need to re-init the hw
  registers", cvg `gsst.c:470-549`).

The kernel owner (`voodoo_owner.c` `shut_down`) runs that shutdown (`voodoo_board_shutdown`: `sst1InitShutdown` and Linux
sstfb's final VCLK/initEnable writes) at the end of every program's use of the board:

- after the first QUERY's detection (the detection-only program's `grGlideShutdown`; the QUERY holds no state between
  calls, and later QUERYs still answer from the kept result);
- at CLOSE, after the relay is back on the VGA (`grSstWinClose`);
- at the owning process's exit or crash (`voodoo_process_exit`, `DllMain`'s `grGlideShutdown`);
- after a refused OPEN (`grSstWinOpen`'s BAILOUT keeps `hwInitP` only until the program's `grGlideShutdown`; no session
  holds the board in between);
- in the terminal power sequences, for a session whose process is still there (forced off).

Every OPEN therefore brings the board up (`sst1InitRegisters`), clears texture memory and senses the monitor. Round 4's
`voodoo_session_end` is removed. Boot line `detect=first-query bringup=per-program shutdown=per-program`. The Glide game
DLLs close an open session at `DLL_PROCESS_DETACH` (`sdk/voodoo/glide/dll.c`), as upstream's `DllMain` does; the kernel's
exit hook covers a process that ends without it. `sst1InitCaching(FXFALSE)` belongs to Glide's own mapping, which
`sst1InitShutdown` unmaps (`pciUnmapPhysical`); the kernel keeps the bound board's mapping and its MTRR pair (round 3)
for the binding's lifetime, a kernel resource with no board register behind it.

Standby. The 3dfx Windows 9x driver is the Glide DLLs, `FXMEMMAP.VXD` (board mapping), the DirectX HAL (`MM3DFX.DRV`,
`MM3DFX16/32.DLL`; Voodoo2 `3dfxV2.drv`, `3dfx16v2/32v2.dll`) and the property sheet. Read from the kits (downloaded into
an empty folder, unpacked with 7z, never run, deleted):

| File | Kit | SHA-256 |
| --- | --- | --- |
| `rkvg.exe` | Voodoo Graphics 3.01.00 (archive.org `softwarevoodoowindowsdriverkitversion3.01.00`) | `1858b298...b83b` |
| `FXMEMMAP.VXD` 4.11.01.0015, 8072 bytes | Voodoo Graphics 3.01.00 | `ea9f1a5d1fb0b2f8a838d05f477f502dbaeb7a06b9917b596e9f2474b15e293d` |
| `voodoo2-30202.zip` (`Voodoo2-30202.exe` inside) | Voodoo2 3.02.02 (3dfx.retropc.se) | `56e3837c...1158` (`8ebbde22...3b13b`) |
| `FXMEMMAP.VXD` 4.11.01.0015, 8104 bytes | Voodoo2 3.02.02 | `0296a33a113a1705c448422123ef7f80a798a59d436b0cc707294951013fbec6` |

- Both `FXMEMMAP.VXD` control procedures (LE object 1, offset 0x16c, identical code) compare EAX only with 1Bh
  (`Sys_Dynamic_Device_Init`), 1Ch (`Sys_Dynamic_Device_Exit`) and 23h (`W32_DeviceIoControl`, whose handler reads
  `DIOCParams.dwIoControlCode` at `[esi+0Ch]`) and return with carry clear for every other system control message,
  `Power_Event` included. Message numbers: Geoff Chappell, "VXDLDR" notes (control functions 001Bh/001Ch); the Windows 95
  DDK "System Control Messages" and `W32_DEVICEIOCONTROL` pages (techshelps mirror).
- No power-management string or handler in any other kit component (`strings` of the Glide DLLs, the DirectX HAL, the
  OpenGL ICD and the property sheets), and no power handling in the vendored Glide sources.

So the 3dfx Windows 9x driver does nothing on APM suspend or resume, and CiukiOS does the same: `power_quiesce.c` no
longer calls the binding before standby (round 4's call is removed; the standby path is the integration head's again),
and no ABI constant is needed. A session that is running continues across standby. If the board lost its state, its
bounded waits end the session as lost and give the monitor back (the board's relay powers up in pass-through); a board
idle at standby is already shut down, and the next OPEN brings it up.

### Item 3: System File Checker, Windows 98 behaviour kept

Windows 98's System File Checker reports a file whose date, size, version or CRC differs from `Default.sfc` and offers
"Update verification information", "Restore file" (backing the current file up to `\Windows\Helpdesk\SFC` first) or
"Ignore" (Resource Kit ch. 27 "Using System File Checker", Tables 27.3-27.4, `build/rskt/wrkc27_2.htm`). CiukiOS's
checker (`apps/sysrecovery/sfc.c`, `startup-recovery.md` 2.6) does the same for every `SFC.LST` entry, and the image
builder puts `/WINDOWS/SYSTEM/` payloads in that baseline (`scripts/build_image.py` `SFC_INCLUDE`). A game installer that
replaces `GLIDE2X.DLL` is therefore reported as changed; nothing restores it by itself. `test_voodoo_image.py`
`test_4_system_file_checker_baseline` stages the eight built DLLs through `stage_sfc` and checks each line (path,
SHA-256, size) and that `sfc.c` exempts no Glide name; `sysrecovery_test.c` covers the report, update and restore flow.

### Item 4: the Voodoo Graphics page through the environment, as 3DFXPS.DLL did

The Voodoo Graphics kit 3.01.00 installs its own Display Properties sheet, `3DFXPS.DLL` (1998-07-10, SHA-256
`4124517fc87519cc0f682a679c69de31bc8a2a6f50b8c8e4c91725b6ff668ee6`; `README.TXT` "3DFXPS.DLL - Control Panel Applet").
Read from its dialog resource, strings and code (disassembled, not run):

- Dialog 132: "Glide Settings" (one "Refresh Rate" combo, "Sync Glide to refresh"), "Gamma Correction" (R/G/B sliders,
  "1.0" labels, "Link Sliders", "Apply Gamma to Glide(tm)", "Defaults"), "Direct 3D Settings" (refresh for 512x384,
  640x400, 640x480, 800x600; "Sync Direct 3D to refresh"), "Enable Direct3D Hardware Acceleration", "System Info".
- Glide sst1 reads only the environment (`init/sst1init.h:60`), so Apply writes `%WINDIR%\glideenv.bat` (`fopen "w"`,
  `ExpandEnvironmentStringsA`) with `SET SST_RGAMMA=%.1f`, `SET SST_GGAMMA=%.1f`, `SET SST_BGAMMA=%.1f`,
  `SET SST_SCREENREFRESH=%d`, `SET FX_GLIDE_SWAPINTERVAL=%d` (1 or 0), when the Glide refresh, the Glide sync or (with
  "Apply Gamma to Glide") the gamma changed. If `c:\autoexec.bat` has no `glideenv.bat` line it asks "Your AUTOEXEC.BAT
  file needs to be modified in order for Glide(tm) to be aware of the changes you have made. Would you like the changes
  to be made for you?" and appends `REM Added by the 3Dfx display properties control panel.`, `REM Please don't modify`,
  `call %WINDIR%\glideenv.bat`. It reads the current values back with `ExpandEnvironmentStringsA("%SST_SCREENREFRESH%")`
  and `"%FX_GLIDE_SWAPINTERVAL%"` (unset: sync on).
- The Direct3D settings go to `HKLM\SOFTWARE\3Dfx Interactive\Voodoo Graphics` (`Refresh_<res>`, `SST_GAMMAR/G/B`, read
  by `MM3DFX32.DLL`) and `WIN.INI [3Dfx] SST_SWAP_EN_WAIT_ON_VSYNC`; the sheet's own state to
  `HKLM\SOFTWARE\3Dfx Interactive\Display Properties Page` (`ApplyToGlide`).

CiukiOS (Glide, OpenGL and Direct3D on the board all run on Glide sst1, so the Glide settings are the board's settings):

- The tab on a Voodoo Graphics board (`apps/control/voodoo_page.inc`) shows one refresh rate for all resolutions
  (Program default, 60, 72, 75, 85, 120 Hz: what `init_sst1.c` accepts for `SST_SCREENREFRESH`), gamma in steps of 0.1
  with Glide sst1's own 1.70 shown as the default (Glide2x sst1 `gsst.c:912`, Glide3x sst1 `gsst.c:953`), and one
  "Wait for vertical sync in Glide, OpenGL and Direct3D programs" (`FX_GLIDE_SWAPINTERVAL`, which Glide and fxMesa read,
  Mesa 6.2.1 `fxapi.c:573-577`). The OpenGL combo stays opengl32's `MESA_GLX_FX`.
- Apply (`voodoo_settings.inc` `cpv_sst1_save`) writes `MESA_GLX_FX` to the registry, then replaces
  `C:\WINDOWS\GLIDEENV.BAT` (`apps/control/main.c`, native `/WINDOWS/GLIDEENV.BAT`) with the sheet's lines in its order and
  format: gamma lines with one decimal, `SST_SCREENREFRESH`, `FX_GLIDE_SWAPINTERVAL=1|0` always; a refresh or gamma at
  Glide's default is left out (CiukiOS keeps the page's "Program default"; the sheet had no such choice). The kernel's
  path policy decides who may write it (an administrator; a refusal keeps the sheet open on its message).
- CiukiOS's Windows programs do not take their environment from AUTOEXEC.BAT (`apps/desktop/protocol.h`
  `DESK_SETTING_ENVIRONMENT`), so there is no AUTOEXEC.BAT question: the board's client libraries load the file
  themselves. `sdk/voodoo/glide/glideenv.h` reads it as COMMAND.COM runs `SET` lines (command word in any case after
  blanks or `@`, name upper-cased, the last SET of a name wins, empty values and other commands ignored), taking the
  `SST_`/`FX_` names only; `init_sst1.c` `cm_voodoo_glide_glideenv` reads `%windir%\GLIDEENV.BAT` (else
  `C:\WINDOWS`, `GetWindowsDirectoryA`'s answer) once per process and sets each name the process does not already have
  (msvcrt `_putenv`, also the Win32 environment), so a value the program inherited or sets later wins, as a SET after
  AUTOEXEC.BAT does on Windows 9x. The Voodoo Graphics Glide game DLLs call it at process attach (`dll.c`), before the
  program's `grGlideInit`; `ciukigl-voodoo1.dll` calls it in `cm_create` before fxMesa creates its context. Settings apply
  to programs started afterwards, without a restart.
- Upstream fact recorded: Glide3x sst1 sets its gamma with `guGammaCorrectionRGB` (`gsst.c:953`, `:1421-1433`), which on a
  Voodoo Graphics calls `sst1InitGammaRGB` without the `SST_?GAMMA` overrides (`initvg/gamma.c:45-97`: only
  `sst1InitGamma` reads them), so the page's gamma reaches Glide2x games (`grGammaCorrectionValue` → `initGamma`) but
  not Glide3x programs or the OpenGL module, as with 3dfx's own Glide3 3.04 for this board.

### Item 2: DirectDraw honours the GUID a program passes

Windows DirectDraw creates the driver a GUID names: NULL (or `DDCREATE_HARDWAREONLY`/`EMULATIONONLY`) is the active
display driver, an enumerated GUID its device, and a GUID of no installed driver gives `DDERR_INVALIDDIRECTDRAWGUID`
("The globally unique identifier (GUID) passed to the DirectDrawCreate function is not a valid DirectDraw driver
identifier": DirectX SDK `DirectDrawCreate` and Return Values, techshelps mirror `ddref_4z3r.htm`, `ddref_71rr.htm`;
Microsoft Learn `DirectDrawCreate`, `DirectDrawCreateEx`, `DirectDrawEnumerateExA`). The pre-WineD3D Wine refused such a
GUID too (`DDRAW_FindDriver`); Wine 9's `DDRAW_Create` ignores it (`dlls/ddraw/main.c:282-336`). The kits' GUIDs stay
(round 4).

- Wine 9 platform patch (`third_party/wine9-d3d/ciuki-platform.patch`): `ddraw_ciuki_driver_adapter` picks the adapter in
  `ddraw_init`, before any device exists: NULL, the two `DDCREATE_` values and the primary's GUID (the one Wine 9 lists
  for the primary with `DDENUM_ATTACHEDSECONDARYDEVICES`, `IID_D3DDEVICE_D3DUID`, `wined3d/directx.c:57,1774`) give the
  primary adapter; the present board's kit GUID gives `DDRAW_CIUKI_BOARD_ADAPTER` (adapter identifier vendor 121a,
  device 1 or 2 matching the GUID); the other chip's kit GUID, an unknown GUID, a board adapter of another identity or
  an unreadable identifier give `DDERR_INVALIDDIRECTDRAWGUID`. Applies with `--fuzz=0`; `config/wine9-d3d.json`
  re-recorded from two identical builds (only `wineddraw.dll` changed).
- The authored DirectDraw (`sdk/win32/ddraw/device.c`) already behaved so (`create_device` refuses any GUID above
  `DDCREATE_EMULATIONONLY`, `board_guid` refuses the other chip's) and is unchanged.
- `test_voodoo_d3d.py` `test_4_wine_guid` compiles the patch's own added lines against a stub wined3d (Wine 9's types
  and values) under ASan/UBSan: 36 checks over a Voodoo Graphics, a Voodoo2, no board and no adapter.
- The COM path: `CoCreateInstance(CLSID_DirectDraw)` "returns an uninitialized object" and `Initialize` "takes the driver
  GUID parameter that the DirectDrawCreate function typically uses" (DirectX SDK "Creating DirectDraw Objects by Using
  CoCreateInstance", `ddoverv_9ltj.htm`; `IDirectDraw7::Initialize`). Wine 9's `ddraw7_Initialize` ignored the GUID
  (FIXME, `ddraw.c:2024-2040`). Now: a refused GUID returns its error and leaves the object uninitialised; a GUID of the
  object's own adapter marks it initialised (every `DirectDrawCreate` object, whose Wine `Initialize` call carries the
  creation GUID, then answers `DDERR_ALREADYINITIALIZED` as upstream's tests expect); the present kit GUID on a
  class-factory object moves it to the board (`ddraw_ciuki_rebind`: the board's device and stateblock are created first,
  then the primary's released; interfaces, references and the wined3d object kept). Wine 9 never returns
  `DDERR_NOTINITIALIZED`, so an object already used on the primary before `Initialize` refuses the move with
  `DDERR_GENERIC` (state on the primary's device would be stranded). `test_voodoo_d3d.py` `test_5_wine_initialize`:
  273 checks on the patch's real functions against a stub wined3d counting devices and stateblocks. Patch
  `f12f8fc9...`; `wineddraw.dll` `8ea0371b...`.
- Outside this lane (pre-existing): the authored `ddraw.dll` exports no `DllGetClassObject`, so `CoCreateInstance` of
  DirectDraw fails in a process without the ddraw-wined3d shim (`CLSID_DirectDraw` maps to `ddraw.dll`,
  `apps/w32srv/defaults.c:302`); on Windows 98 `DDRAW.DLL` is the COM server.

### Item 6: fog, trilinear filtering and the LFB pixel pipeline in the chip model

`tests/host/voodoo_model.h` (host test reference, never shipped; comparisons stay diagnostic under driver rule 1) now
computes, re-expressed from MAME 0.270 (`voodoo_render.cpp`, `voodoo.cpp`, BSD-3-Clause) and, for the trilinear bit MAME
does not implement, 86Box 4.2.1 (`vid_voodoo_render.c`, GPL-2.0-or-later), with Glide's headers as the register
reference (cvg `cvgdefs.h`, sst1 `sst.h`):

- the chip's texture memory layout for every LOD (TSPLIT, aspect, multibase), so mipmapped textures work;
- trilinear filtering (the blend direction reversed on odd integer LODs, LOD fraction, bias, LOD dither);
- fog: the 64-entry table with deltas, Voodoo2's fog dither and zones, iterated alpha/Z/W sources, constant fog,
  FOGADD/FOGMULT, depth bias;
- the LFB pixel pipeline (clip, stipple, depth, chroma range, alpha mask and test, fog, every blend factor, dither,
  write masks); chroma range on Voodoo2 only.

Exact checks with expected values from the documented arithmetic: `tests/host/voodoo_model_test.c` (both chips, run by
`test_voodoo_glide.py` `test_7_model`), the Glide `pipeline` scenario (fog table, one-pass trilinear as fxMesa sets it,
pipeline LFB locks with fog and alpha test), fxMesa GL_LINEAR fog on both chips and GL_LINEAR_MIPMAP_LINEAR on Voodoo2;
ten deliberate model mutations are each detected. The model's fog difference stays signed as Glide's equations state
(MAME clamps it); iterated alpha/W fog for LFB stores is counted unmodelled (MAME and 86Box disagree).

The model exposed a real-path defect, fixed in the kernel: the Voodoo2 clock-delay check (`sst1InitCheckTmuMemConst`,
cvg `init/util.c:1117-1154`, run by `sst1InitSetClkDelays` in the video bring-up, `video.c:604-608`) leaves `chromaKey`,
`chromaRange` (range compare on), `textureMode` and NCC table 0 entry 4 as it drew. Glide3x cvg's register cache starts
from `sst1InitRenderingRegisters`' zeros (`sst1init.c:749-855`) and writes `chromaRange` only from `grGlideSetState` (the
splash) or `grChromaRange*`, so without the splash a program keyed with the stale range while Glide, the glue's keyed LFB
sentinel (`glue.c` `chroma_sentinel`) and the kernel verifier assumed it off. `voodoo_video_open` now writes those four
registers back to the values `sst1InitRenderingRegisters` gave them after the check (`voodoo_hw.c`), as
`voodoo_clear_texture_memory` restores its own; `voodoo_test.c` `lifecycle` checks both chroma registers after every
Voodoo2 OPEN.

## fx-integfix6: generic interfaces to the board (2026-11-26)

Display-driver-model.md DM12 (amendment fx-integfix6) keeps the board's
names and protocol inside its family files; behaviour is unchanged.

- **Kernel.** The binding's entry points (`voodoo_boot`,
  `voodoo_render3d_call`, `voodoo_process_exit`, `voodoo_display_event`,
  `voodoo_power_down`) are reached only through the descriptor
  `voodoo_addin` (`<ciuki/display_addin.h>`), listed by
  `drivers/video/addin.c`. The generic callers of the hooks above call the
  dispatchers (`display_addin_*`) at the same places and in the same order;
  `display_addin_route` performs the token match and the wire checks that
  `w32_render3d_call` did before the display-service checks.
  `voodoo_binding_test.c` now drives the requests, the attention revocation,
  process exits and the terminal power hook through those dispatchers.
- **Display Properties.** `voodoo_page.inc` is a provider of
  `apps/control/board_page.h` (registered in `board_pages.h`): its PCI table
  (`121a:0001`, `121a:0002`), its titles, build/event/reopen. Its values
  live in `cpv_page` (`voodoo_page.h`); `GLIDEENV.BAT` is read and written
  through the host's generic `windows_file` service (one leaf of the
  Windows directory). Registry paths and file contents are unchanged.
- **opengl32.** `sdk/win32/opengl32/voodoo_board.c` is the board's GL adapter
  (`board.h`): the private wire under `CIUKI_DRM_VOODOO_TOKEN`, QUERY, the
  module selection, the setting, the 640x480 capability size, the 16-bit
  depth/no stencil/no alpha pixel formats and the `[gl] voodoo ...` record
  texts. `mesa.c` keeps the bind/present/close flow with board-neutral calls.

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

Banshee/Velocity/Voodoo3/VSA-100 retain their functional boot probe and diagnostic precision comparisons. Voodoo Graphics/Voodoo2 retain Glide detection, session bring-up and live failure containment without a tester requirement. Voodoo5 SLI/AA and Voodoo1/2 SLI remain implementation exclusions, not evidence gates.

The Voodoo Graphics/Voodoo2 ledger OpenGL tier is now `implemented`: the
complete staged fxMesa/Glide path no longer has a partial tier solely for
missing board evidence. Direct3D keeps its actual reduced/full-screen limits.

## fx-gpuhist round 26: conversion inside the family's copy

A 16-bit R5G6B5 client on an X1R5G5B5 desktop is not blitted (`SST_2D_SCRNTOSCRNBLIT` copies pixels as stored).
`mesa_owner.c convert_rects` first drains the engine with the existing idle proof (destination context plus the FIFO's NOPs,
the no-box window present; `TDFXSync` of xf86-video-tdfx 1.5.0), copies the needed rows out with the owner's `memory()`
accessor (the linear front buffer in spans, Glide's tiled back buffer one tile row at a time, untiled in RAM) and calls
`drm_convert_copy`; the desktop is only written, a stalled engine quarantines as the blit's. The Voodoo display driver
publishes 16 bpp as R5G6B5 only, so the path is the class closure. Record: `docs/validation/fx-gpuhist-r26-A2-convert.md`.

## fx-tdfxops continuation: original individual-chip readback and fresh reset admission

The pinned Glide non-DRI `minihwc.c` now supplies the complete
`hwcReadRegion565`, `hwcReadRegion1555`, `hwcReadRegion8888` and
`hwcAAReadRegion16` bodies to the kernel port. The generated view preserves
per-chip remapping, snoop/SLI/AA read controls, packed scanlines, primary and
secondary sample accumulation and restoration. Its checked platform loads
use owned LFB offsets; its original scalar branch needs no kernel FPU/MMX.
The listed adaptations, source/version and failure-rollback contract are in
[tdfx-ddx-port.md](tdfx-ddx-port.md),
`third_party/glide3x/ciuki/PATCHES.md` and `UPSTREAM.json`. Input bounds
follow the real stride/tile fields, owned extents and address widths.

This is the readback dependency for the SLI bridge. The production DRI
client still reports one chip; verified geometry, texture uploads and
front/back/depth residency still use the master. Slave initialization,
per-chip FIFO/heap authority, the client interface to render masks,
resolved fullscreen/windowed presentation and complete pair handback
remain implementation work. The new readback fixture does not establish
second-chip rendering or an operational multi-chip provider.

A successful original DDX reset now permits a new service at the unchanged
mode. The completed-reset epoch authorizes full saved 3D baseline emission,
a fence and an independent 2D self-check under presenter ownership. The
worker's service reservation and DRM lifetime exclusion then cancel old
queues, close the old DRM client, retire attachments/claims, and schedule
fresh Q1-Q4. Handle and fence counters never rewind. Lost contexts are
retired, never resumed; the first new draw uses new handles and new owner
qualification. A guard violation, stale epoch/mode, live request, failed
reset or failed restore keeps admission closed. Marker errors retain the
existing fx-gpugates diagnostic policy. The optional private recovery hook
leaves other families' quarantine behavior unchanged.

Host fixtures cover exact sample components on one/two/four dies, all
supported sample counts and LFB strides, reversed scanline ownership,
nonzero-origin subrectangles, rollback at every access, permanent rollback
failure, queued hardware/software cancellation, DRM exclusion/refusal,
stale handles, the same-mode fresh qualification/draw and failed baseline
restoration. These are host results; no image, QEMU or physical test runs.
Exact commands and outstanding obligations remain in
`build/codex/tdfxops-report.md`.

## fx-tdfxops continuation: independent read buffers and missing Glide exports

Mesa 7.11.2 `main/buffers.c` selects the read renderbuffer independently of
the draw renderbuffer. The tdfx colour spans now lock that renderbuffer,
matching their existing pitch selection; `tdfxDDReadBuffer` records the
resolved selection and the draw callback no longer overwrites it. This
fixes the empty-callback gap recorded above without replacing the driver.

A Glide front export absent from the selected board's original library
cannot return a fabricated success value. The generated missing-export
thunk raises the noncontinuable missing-entry exception; an absent board
library raises the missing-library exception. Available exports still
forward to the original library. Sources: Microsoft's
[NTSTATUS values](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-erref/596a1078-e883-4972-9bbc-49e60bebca55)
and [RaiseException](https://learn.microsoft.com/en-us/windows/win32/api/errhandlingapi/nf-errhandlingapi-raiseexception).
This changes process error reporting, not kernel panic or device policy.

## fx-tdfxops continuation 7: paired rendering and presentation

The production Mesa/Glide provider now uses two/four VSA-100 dies for
split-scanline rendering, rather than stopping at the transport/readback
dependencies. The original complete `initSlave`, `_grEnableSliCtrl`,
`hwcReadRegion*` and format packers are connected through private owned
apertures, verified streams, per-die packed attachments and both fullscreen
and clipped-window presentation. Glide receives the board's physical
identity through a private topology query while retaining its logical DRI
screen. The complete client fixture reports Voodoo5 and exercises both chips.

The source/version/decision and restoration contract is
[tdfx-ddx-port.md, continuation 7](tdfx-ddx-port.md#fx-tdfxops-continuation-7-operational-split-scanline-mesa-provider).
It supersedes earlier master-only and missing-production-SLI statements for
this path. Host evidence covers actual per-die fastfill, geometry delivery,
replicated textures, colour/depth LFB round trips, Y-origin reversal at odd
heights, swap and resolved output, retained slave writers and fresh-service
recovery primitives. It makes no physical timing/raster or image claim.

The lane is still incomplete: multisample visuals/production FSAA are
unwired, and Voodoo1/2's whole-source init, custom INI DAC configuration,
exact lock-pointer write tracking and LFB fog model gaps remain. Host H1,
i386 runtime and default LeakSanitizer gates require the lead's external
rerun; they are not owner decisions or evidence waivers. No diary edit,
image, QEMU, systemd scope or git commit is part of this continuation.

## fx-tdfxops continuation 8: LFB fog source audit

The manufacturer specifications resolve the model's alpha/W uncertainty:
[SST-1 revision 1.61, sections 5.17 and 5.20](https://device.report/m/e3306908ac4da148a70fcc27f6847fce6ee2fe7b959953a463dd53c424c2bdbf)
and [Voodoo2 revision 1.16, sections 5.18 and 5.21](https://dosdays.co.uk/media/3dfx/voodoo2.pdf).
LFB formats provide their own alpha or select zaColor. The model uses that
pipeline input for alpha fog; this follows the documented pipeline routing.
Voodoo2 integer-W fog is zero for LFB writes because only fractional W bits
are populated. WSELECT changes that fractional value, not its integer part.
The existing table-fog path remains separate. SST-1's reserved W-fog mode
still counts as unmodelled. Exact-format tests distinguish these sources
from stale triangle alpha, zaColor overrides and zero-alpha substitution.

This closes a diagnostic model gap, not the unimplemented whole-source init,
custom INI DAC integration or exact lock-pointer store tracking. FSAA's
source-backed configuration and independent-aperture gather are recorded in
[tdfx-ddx-port.md](tdfx-ddx-port.md); production FSAA remains unwired.

## fx-tdfxops continuation 9: live forced FSAA

Continuation 9 connects the already ported original AA-plan/gather routines to
production Mesa/Glide and WGL on one/two/four VSA-100 dies. Private pre-submit
negotiation reserves secondary attachments and supplies the texture budget;
physical AA controls, sample-preserving swaps/transfers and original resolve
serve both presentation paths under the existing reversible all-die owner.
The [design/validation account](tdfx-ddx-port.md#fx-tdfxops-continuation-9-live-offscreen-fsaa-transaction)
and `build/codex/tdfxops-report.md` distinguish forced `FX_GLIDE_AA_SAMPLE`
operation from explicit multisample GL/WGL visuals, which remain unfinished.
Original Voodoo1/2 init/INI and exact returned-pointer store tracking also remain
unfinished; the earlier sentinel mechanism is not made exact by this change.
No new owner decision or evidence waiver is required.

## fx-tdfxops continuation 10: complete jitter transport and legacy-AA correction

All 28 original per-offset jitter settings now cross the private copied
configuration boundary and remain with the physical owner's immutable AA
layout. The complete original table/control capture consumes them at each
Y-origin change and during resolve. Nonfinite/out-of-range client conversion
and malformed copied masks/values refuse before configuration or device writes.

The generated original four-chip `forceOldAA` branch now consistently uses
four SLI groups, two samples per chip and the existing per-chip two-sample
jitter tables. This is a listed upstream bug fix; original sources retain
their hashes. The source comparison and adaptations are recorded in
[tdfx-ddx-port.md](tdfx-ddx-port.md#fx-tdfxops-continuation-10-copied-jitter-overrides)
and Glide's `ciuki/PATCHES.md`/`UPSTREAM.json`.

The lane is incomplete: explicit multisample GL/WGL visuals and sample-state
semantics, whole-source Voodoo1/2 init and custom INI integration, exact
returned-pointer LFB store events, and inherited active SLI/AA adoption remain.
No image, QEMU, physical or default-policy sandbox-excluded evidence is claimed.

## fx-tdfxfin: final integration and original DAC detection

The family's reset retirement now composes with the integration's returned
resident heaps, shared DRM lifetime exclusion and system-GL capability
hooks. An idle parked service retires without accessing returned mappings;
an active service still needs the restored baseline, fence and independent
2D proof. Old contexts stay lost, and fresh qualification uses new handles.
See [the integration contract](tdfx-ddx-port.md#fx-tdfxfin-integration-with-returned-heaps-and-reset-retirement).

The saved custom-INI hardware continuation has real copied QUERY_INI and
OPEN_INI callers, per-session ownership and shutdown/failed-open cleanup.
The default detection path now also executes the complete original Glide
DAC detection functions for both Voodoo Graphics and Voodoo2, replacing
those detection transcriptions. Source identities, platform adaptations
and the remaining method gaps are in
[tdfx-ddx-port.md](tdfx-ddx-port.md#fx-tdfxfin-original-default-dac-detection)
and Glide's `ciuki/PATCHES.md`/`UPSTREAM.json`. Exact final-round commands
and the inherited numbered obligation audit are retained in the Codex
reports. No implementation tier or physical qualification is promoted.

## fx-tdfxfin Part 2: built-in programming and custom-only-DAC selection

The seven complete original per-chip built-in indexed DAC/PLL/video-mode
functions now replace their `voodoo_hw.c` transcriptions. Their generated
source view retains pinned bytes, original notices and checked accesses;
its indexed save state belongs to one transaction and restores valid zero
register values too. The clock search remains the original host-verified
integer table, and original settling reads stay bounded. Full source and
adaptation account:
[tdfx-ddx-port.md](tdfx-ddx-port.md#fx-tdfxfin-part-2-original-built-in-programming-and-configured-selection).

Front attach and OpenGL adapter preselection now identify the PCI chip
without running a default DAC search. OpenGL obtains memory through the
loaded original chip client's configured query; no success or fabricated
memory result substitutes for custom detection. Temporary resources are
retired and a live context keeps its binding. The native fixture proves
the path with an identity the default detection rejects.

This closes custom-only-DAC preselection in the implementation and the
built-in DAC-programming portion of whole initialization. Explicit GL/WGL
multisample semantics, other original init units, exact arbitrary LFB
pointer access events and inherited active SLI/AA adoption remain open.
Current commands/results and external default-policy/i386/H1 reruns are in
`build/codex/tdfxfin-report.md`; no lane-completeness or hardware claim.

## fx-tdfxfin Part 7: paired initialization dependencies and live buffer selector

The generated original init views now retain 106 complete functions. Six
were added from the same pinned Glide source: both chip variants' SLI
setup/shutdown, SST-1 PCI-owner selection and its triple-buffer flag.
Private initializer APIs execute the complete paired routines on two
caller-owned domains. Register target resolution preserves the separate
original current-board/configuration selection; checked callbacks bound
BAR relocation and snooping to the pair's reserved bases. Either board's
fault closes both access domains. The source and adaptation account is
[tdfx-ddx-port.md, Part 7](tdfx-ddx-port.md#fx-tdfxfin-part-7-original-paired-initialization)
and Glide ciuki/PATCHES.md; original bytes/hashes/notices are retained.

CVG Glide2x/Glide3x AllocBuffers now reaches its complete original kernel
selector through a private copied request. It selects among the original
four layouts within InitVideoBuffers' already allocated storage, with no
FIFO relocation or register-shadow reset. Foreign, malformed or unowned
storage requests refuse before hardware access; client attachment caches
are invalidated after successful selection. A lost session retains its
resources and returns the monitor through the existing fault exit.

The add-in binding still owns one PCI function: live paired discovery,
claims/mappings, shared SST-1 decode, render/read/storage layout and full
handback remain unfinished. The new two-domain initializer fixtures are
not a paired rasterizer or a claim that the second card serves production
sessions. SST-1 triple-buffer storage and the complete optional caller
account also remain unfinished. Exact returned-pointer LFB access events,
explicit GL/WGL multisampling and inherited active VSA SLI/AA remain open.
Current verification and the lead's default-policy/i386/H1 commands are in
the Part 7 report; implementation tiers and physical evidence are retained.

## fx-tdfxfin Part 8: production Voodoo1/2 paired ownership

The production add-in binding now reserves and maps two independent 16 MiB
same-chip PCI domains before either original initializer executes. Original
strap/setting detection decides whether they form an SLI pair; an inventory
peer alone is insufficient. Independent original parser/DAC state receives
the same validated copied video settings. The complete original video,
SLI, command-FIFO and shutdown routines run under that authority. CVG keeps
separate decodes and command snooping; SST-1 shares only the two reserved
BAR bases and restores the peer decode before successful handback. The
source comparison and decision are in
[tdfx-ddx-port.md, Part 8](tdfx-ddx-port.md#fx-tdfxfin-part-8-binding-the-original-paired-initialization).

The owner captures the original programmed packed spacing and validates
each physical card's storage before exposing it. Completion checks both
FIFO readers, textures follow the original broadcast route, and readback
selects each physical line owner. Client discovery carries the original
settings before detection; CVG's second original video caller consumes its
actual result from the atomic paired OPEN transaction only for identical
input, the same owner and an all-die idle proof. There is no successful
stand-in for an unexecuted initializer. The generated setting-name inventory
now covers all seven original init units per chip (164 names); original
source bytes and the 106-function inventory remain unchanged.

Native fixtures exercise production claims/mappings and routing, original
two-card discovery/video/SLI/shutdown, actual packed fills and readback,
texture replication, clean close/reopen, DOS and process-exit handback.
Second-domain reservation failures unwind without device initialization.
An unconnected peer stays out of SLI. A hung peer retains both claims and
mappings and refuses reopen; repeated terminal callbacks must preserve that
retention. The allocator keeps its pre-existing aggregate 16 MiB parser
arena limit; the client adds virtual board identity space without committing
additional peer RAM. No memory cap is raised and no admission tier changes.

This closes the missing production paired binding and base two-colour/one-
aux storage path. It does not close the whole initialization obligation:
optional physical monitor/master routing and SST-1 triple-buffer storage
and live callers remain incomplete. Exact arbitrary returned-pointer LFB
access events, explicit GL/WGL multisample semantics and inherited active
VSA SLI/AA adoption remain incomplete. Full i386 Glide/fxMesa execution and
the repository's forced LeakSanitizer gates require the lead's normal host
environment. Current exact results and rerun commands are in the Part 8
report. No OS image, physical timing or hardware qualification is claimed.

## fx-tdfxfin Part 9: physical monitor selection and SST-1 triple storage

The original CVG detectors now select the connected physical master before
the private logical screen is published. Both complete hardware objects and
their reserved/parser authority move together, including the explicitly
SLI-disabled physical-pair case. Successful original shutdown restores the
enumeration order; a selected-peer fault retains both domains. Original
monitor overrides remain authoritative. No monitor result is invented.

Actual SST-1 buffer counts reach its complete original pre-video triple
selector. Three colors occupy its three physical slots and have no separate
depth/alpha attachment. The listed generated view reserves all live slots
before the FIFO, checks actual mapper spacing and clears color 2 using the
original synchronized swaps/back clear. Copied region/raw reads handle the
original third-color tile defect. All four original client views retain the
actual counts; CVG also starts its physical-buffer bookkeeping at the actual
completed display selector. A separate bounded pending-swap proof prevents
engine idle from publishing an unfinished triple display swap. The primary
sources and detailed adaptation are in
[tdfx-ddx-port.md, Part 9](tdfx-ddx-port.md#fx-tdfxfin-part-9-monitor-routing-and-sst-1-storage).

Native fixtures cover both bindings, monitor combinations, disabled SLI and
overrides, selected-peer retention, all three physical colors, paired line
owners, third-color readback, FIFO separation, pending swaps and clean
reopen. The complete original Glide 2/3 triple fixtures compile/link for all
four clients; execution is an external i386 gate. Original vendor bytes,
the 106-function inventory, public SDK/ABI and admission tiers are unchanged.
Exact returned-pointer access events, explicit GL/WGL multisample semantics
and inherited active VSA SLI/AA adoption remain incomplete. The Part 9 report
records exact evidence, sanitizer limitations and lead reruns.

## fx-tdfxfin Part 10: copied individual LFB accesses

Research checked the pinned [CVG glfb.c:1160–1230](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/glide3/src/glfb.c#L1160-L1230):
region reads issue individual GET/GET16 accesses; the pointer returned by
Lock also permits applications to access memory without these macros.
The original [Linux v6.2 tdfx module](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c#L35-L93)
supplies legacy mapping and registration, without an instruction/access
interceptor. A final-value comparison cannot reconstruct those accesses.

The private copied LFB access request retains individual admitted 16/32-bit
transactions, including identical-value and overlapping stores. Stores use
the existing verifier and original LFB lock/unlock; reads use the current
hardware read selector and origin, without changing the LFB state. Ring and
engine completion precede reads. Both paired chip domains remain owned and
the original SST-1 PCI-owner selector is restored after a slave read. The
binding serializes the whole request under the existing board mutex. This
is a transport boundary, not a CPU instruction interceptor: arbitrary
application pointer dereferences still use the existing window mechanism.
The chip-model read oracle follows the vendor [SST-1 specification,
section 5.20](https://vgamuseum.info/images/doc/3dfx/voodoo_graphics.pdf#page=46):
LFB bit 13 also selects the read origin; read word swap and byte swizzle
are bits 15 and 16. The previous model omitted these three read controls.
The runtime preserves those controls and lets the hardware perform them.
The paired fixture exposed a distinct original origin: [CVG sli.c:351–352](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/sli.c#L351-L352)
programs the full video height, whereas video.c:319–320 uses height minus
one. OPEN must retain the protected register's actual value. Validate
physical rows after the original ten-bit subtraction in both the copied
access path and the existing record/packet verifier; do not assume that a
logical row inside the screen still reaches a visible physical row.
Original [SST-1 sli.c:106–107](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/sli.c#L106-L107)
uses height minus one for the slave and height for the master (:249–250).
Keep both readbacks. Broadcast stores must fit every participating die's
owned physical rows. The coherent copied read view uses the master's
origin and translates a selected slave's address to that same physical row;
it must not assume matching origin controls or alter those controls.

The [ARB_multisample specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
requires coverage/alpha controls and individual color/depth/stencil samples.
The pinned [Mesa 7.11.2 source](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
still supplies zero samples in tdfx_screen.c:378, no sample-coverage driver
callback in tdfx_state.c, and no multisample extension in tdfx_context.c.
Forced Glide FSAA is not proof of those semantics.

The pinned [mapSlavePhysical](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c#L265-L345)
changes PCI decode and BARs; it does not save inherited sample storage.
Active-state adoption therefore also needs storage capture before that
relocation and before DDX writes, plus a verified complete restore.
Neither the active-state admission gate nor zero-sample visual enumeration
can be removed as an implementation substitute. The owner's read-only
Resource Kit wrkc24_3.htm, Display Driver Overview, confirms the display
minidriver/DIB split; it supplies none of these missing mechanisms.

## fx-tdfxfin Part 11

Part 11 closes the three obligations Part 10 left, in this order.

### 1. Returned-pointer LFB access interception

Sources: Intel 64 and IA-32 Architectures Software Developer's Manual
(<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>):
Vol. 2 instruction entries for every form executed; Vol. 1 4.1.1
(alignment), 8.1.8 (x87 FIP/FCS/FOP/FDP/FDS), 8.5/8.6 (x87 exceptions,
masked responses and deferred #MF), 10.5.1 (FXSAVE layout), 9.6 (MMX
transition: TOP 0, tags valid); Vol. 3A 6.15 (#PF priority, the faulting
instruction restarts), 9.1.1 (a misaligned or crossing operand is split
into the processor's own bus cycles) and 18.3.1.4 (single step: #DB after
the instruction). 3dfx SST-1 specification (Voodoo Graphics), sections 5.20
and 7.2 (<https://vgamuseum.info/images/doc/3dfx/voodoo_graphics.pdf>):
the LFB read path is independent of the write format; the board decides
what a byte-lane subset does. Glide 3.0 Reference Manual, `grLfbLock` and
`grLfbUnlock`: the pointer is valid between lock and unlock. Original Glide
at the pin: CVG `glfb.c`
[raw third-buffer read refusal](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/glide3/src/glfb.c#L262-L288)
and [grLfbReadRegion `swapP` correction](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/glide3/src/glfb.c#L1010-L1070).
CiukiOS maps no device page into the process.

Decision. The application's `grLfbLock` pointer is Glide's own `lfb_ptr`,
the board window's LFB range `[board + 4 MiB, board + 8 MiB)`. The module
reserves it without access (`CM_VOODOO_GLIDE_RAM_END` is now 4 MiB) and the
session registers it with the kernel (`CM_VOODOO_LFB_TRAP`, a copied
`struct cm_voodoo_lfb_trap`, page aligned, exactly 4 MiB, inside the
caller's user space; CLOSE and the session's end remove it). Every access
there page-faults; `arch/trap.c` asks the display add-ins
(`display_addin.user_fault`) before delivering it; the Voodoo module
resolves the window for the session's process and calls the core executor
`user_trap_execute` (`src/kernel/vm/user_trap.c`, `ciuki/user_trap.h`) with
`voodoo_owner_lfb_operand` as the operand callback. Each operand inside the
window reaches the owner as one access of the instruction's own width (1,
2 or 4 bytes at any byte offset) or, for a wider operand, as the
processor's ascending dword pieces; the owner admits it through the same
verifier as the RECORDS of its dwords and issues it with `voodoo_io.lfb`,
one volatile access of that width at that address, so the processor
repeats the application's own bus cycles and byte enables. Loads fence
the engine first and keep the client's read selector, origin and swizzle;
an operand crossing into a row of the other SLI die is repeated on each
die for its bytes. Memory outside the window is the process's own, with
its user permissions (`ua_user_read`/`ua_user_write`), accessed before the
window part. The executor runs a bounded burst (64 instructions, ending
after 8 without a window operand, at single step or at the first
instruction no executor implements; REP strings retire at most 1024
elements per call and otherwise resume as an interrupted REP).

Executors. The integer instructions the memory-operand emulator
(`vm/vga_x86.c`, now with an exact `operand` bus hook) implements run
there. `user_trap.c` implements the rest from the SDM entries: LOCK-prefixed
read-modify-writes (lockable forms only, else #UD), CMOVcc, BT/BTS/BTR/BTC
(register offsets address beyond the operand), SHLD/SHRD, CMPXCHG (always
writes), CMPXCHG8B, XADD, BSF/BSR, POPCNT/LZCNT/TZCNT (by CPUID), MOVNTI,
PUSH/POP/CALL/JMP through memory, BOUND, LDS/LES/LFS/LGS/LSS and MOV Sreg
(descriptor checks), SGDT/SIDT/SLDT/STR/SMSW (UMIP honoured), every x87
memory form and the MMX/SSE/SSE2/SSE3 data transfers, MASKMOVQ/MASKMOVDQU,
FXSAVE/FXRSTOR, LDMXCSR/STMXCSR and CLFLUSH. No code is generated at run
time (the kernel's FPU audit): x87 forms run in the isolated evaluators
`arch/x87_store.asm` (existing) and `arch/x87_load.asm` (new, 44 labelled
operations admitted one mnemonic each in `scripts/build_kernel.py`) on the
thread's FNSAVE image, with FIP/FCS/FOP/FDP/FDS as the processor sets them;
a pending unmasked exception raises #MF, an unmasked IE/OE/UE suppresses
the store. MMX/SSE moves act on the thread's FXSAVE image (MMX transition,
alignment #GP, CR4.OSFXSR #UD). An exception the instruction raises is
returned in `tf->vector` (0, 1, 5, 6, 13, 16, 19) and delivered as the
processor would.

Not executed (the original page fault is delivered; the program sees the
same access violation it would see without the executor): MMX/SSE/3DNow!
arithmetic with its memory operand in the window (for example `paddb m64`,
`addps m128`), the 0F 0F (3DNow!), 0F 38 and 0F 3A (SSSE3 and later) maps,
far CALL/JMP through memory (FF /3, /5), VERR/VERW/LAR/LSL and XSAVE. Data
breakpoints (DR0-DR3) and alignment checking (#AC) inside the window are not
emulated. These are the remaining instruction-coverage gaps of the
mechanism, recorded in the report.

Ordering. A lock sends everything Glide produced; while an application lock
is held every Glide store goes out at once, so Glide's stores and the
application's trapped accesses reach the board in program order. Glide's
own seam accesses are exact (a store is an LFB RECORD of its width or one
`CM_VOODOO_LFB_ACCESS`; a load is one `CM_VOODOO_LFB_ACCESS` after the
stream). A pointer used after `grLfbUnlock` is outside Glide's contract; it
still executes in instruction order but is not ordered against Glide stores
buffered after the unlock.

Upstream behaviour restored: the client patches 0010/0011 are removed, so
Glide3 CVG refuses an application's raw read lock of the third colour
buffer and its region reader corrects the tile swap itself; Glide2 grants
the lock. The host model emulates the hardware erratum on CPU reads of
physical buffer 2 (`vm_lfb_load`).

Evidence (host): `tests/host/user_trap_test.c` runs 92 instruction forms
natively and through the executor on a PROT_NONE window and compares
registers, defined flags, the FXSAVE image, both memory areas, the raised
vector and the operand widths (90 executed identically, 2 documented
not-executed forms deliver the fault). The Glide3/Glide2 sst1/cvg sessions,
the Glide game-DLL window sessions and the Mesa 6.2.1 fxMesa sessions run
in i386 processes whose LFB range is PROT_NONE; the SIGSEGV harness
`tests/host/user_trap_host.c` builds the kernel's trap frame and runs the
same executor and owner path (`tests/host/user_trap_build.py`). The model's
`vm_lfb` takes one operand and issues one bus cycle per covering dword with
its byte lanes (MAME `voodoo` `lfb_w` byte-lane semantics for a partial
store).

### 2. GL/WGL multisample semantics (Voodoo4/5)

Sources (pinned, local): Mesa 7.11.2
([archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/))
`src/mesa/drivers/dri/tdfx/tdfx_screen.c:361-388` (the driver's visual list:
`msaa_samples_array[0] = 0`, one zero-sample entry), `tdfx_context.c:472`
(Glide is opened with `grSstWinOpen`, no explicit AA pixel format),
`src/mesa/main/extensions.c:346-350` (`GL_ARB_multisample` is a default
extension), `enable.c:679-706` and `get.c:472` (core multisample state and
`GL_SAMPLE_BUFFERS` from the visual), `state.c:398-408` (the derived enable
needs `Visual.sampleBuffers`). Mesa 6.2.1 and 6.5.3 Glide driver
`fxapi.c:385-520`: FSAA is selected from the Glide environment
`SSTH3_SLI_AA_CONFIGURATION` and turns into a `GR_PIXFMT_AA_n_*` window
format; `fxdd.c`/`fxwgl.c` contain no multisample visual or enable. Glide3
h5 `gpci.c` (`FX_GLIDE_AA_SAMPLE`, jitter tables) and `distate.c`
(`GR_AA_MULTI_SAMPLE`) are Glide API, below GL. The
[ARB_multisample specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt):
with `SAMPLE_BUFFERS` zero, multisample rasterization is not performed and
`MULTISAMPLE` is retained state. The only explicit multisample API for
VSA-100 was 3dfx's own ICD extension `GL_3DFX_multisample`/
`WGL_3DFX_multisample` (OpenGL registry extension 207; tokens in the
vendored `include/GL/glext.h:3289-3293` and `wglext.h:274-276`), which Mesa
7.11.2 lists only in its enum tables (`gl_API.xml:10926`) and never
implements; its driver was closed and is not a source this port can take.

Decision. The upstream contract is the GL/WGL contract: zero-sample
visuals, core `GL_ARB_multisample` state with `SAMPLE_BUFFERS` = `SAMPLES` = 0,
and Glide's forced FSAA as a driver override below GL (the CiukiOS port
carries `FX_GLIDE_AA_SAMPLE`, `FX_GLIDE_FORCE_OLD_AA` and the jitter
variables through `CM_TDFX_CONFIGURE_AA`, Continuations 8-10). The CiukiOS
WGL layer offers no `WGL_ARB_pixel_format`, `WGL_ARB_multisample` or
`WGL_3DFX_multisample` for any family, and a `PIXELFORMATDESCRIPTOR` has no
sample field, so no explicit sample format can be requested. Advertising
sample buffers would need a GL driver feature that no upstream source for
this hardware implements; under the directive's rules (whole upstream
ports, CiukiOS code only as platform glue) it is not a port obligation. If
the owner wants explicit multisample visuals, that is a new feature that
needs its own directive (WGL attribute formats for every family plus a
3DFX_multisample-style bridge to `GR_AA_MULTI_SAMPLE`); the report lists it
under decisions.

Evidence (host): `tests/host/mesa_tdfx_wgl_test.c` `multisample_contract`
checks, in every WGL session (Banshee, Voodoo3, Velocity, VSA-100,
Voodoo5 SLI with two and four dies, and all 32 forced-FSAA sessions with
1/2/4 dies and 2/4/8 samples), `GL_SAMPLE_BUFFERS` = `GL_SAMPLES` = 0,
`GL_MULTISAMPLE` initially enabled and retained across disable/enable,
no `GL_3DFX_multisample`, and WGL extension strings without multisample or
pixel-format extensions. The frame loop alternates `GL_MULTISAMPLE` while
the FSAA sessions check that every die keeps the original `aaCtrl` value
(the forced AA is independent of the GL enable, as upstream).

### 3. Inherited active VSA SLI/AA adoption

Sources (pinned, local): Glide3x h5
([sezero/glide 2f226f0f](https://github.com/sezero/glide/tree/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5))
`minihwc/minihwc.c` `hwcInitVideo` 5283-5297 (a multichip window open
calls `hwcSetSLIAAMode` with the session's SLI/AA; with neither it runs the
disable branch), `hwcRestoreVideo` 5628-5643 (every multichip release calls
it with SLI and AA off) and 5645-5680 (the single-chip release clears
`cfgSliLfbCtrl`, `cfgAALfbCtrl`, `cfgAADepthBufferAperture` and
`cfgVideoCtrl0-2`, with 3dfx's note that the ROM should clear the AA/SLI
configuration after any mode change or exclusive-mode release);
`minihwc/lin_mode.c:1514-1549` (the disable branch: snoop, swap and quick
sampling bits off in `cfgInitEnable`; SLI/AA LFB, misc, video controls and
AA depth aperture zero; slave sync outputs tristated, slave DACs to DPMS
off and slave video processors disabled) and `mapSlavePhysical`
`lin_mode.c:265-358`. xf86-video-tdfx 1.5.0 `tdfx_sli.c:17-75`
(`TDFXDisableSLI`: the same controls for every chip; its callers are
compiled out in 1.5.0, `tdfx_dri.c:405-431`, `tdfx_driver.c:2258-2264`).
Register offsets: `h3regs.h:486-509`, bits `h3defs.h:1905-1922, 2010-2011`.

Decision. Inherited SLI/AA is state an exclusive SLI/AA client left behind;
upstream never preserves it: Glide clears it when it opens a non-AA window
and again when it releases the board. Probing stays read-only; a die of
this board that snoops or takes part in SLI/AA video or LFB routing
(`cfgInitEnable` snoop bits, enhanced video, SLI or AA LFB enables) is
now adopted instead of refused (another VSA-100 adapter in an SLI/AA chain
is still refused, and so are unknown topologies and a multifunction master
without dies). `start` (driver.c `board_adopt`) binds the board before the
DDX reads the master: it captures every die's configuration, relocates the
slaves through the original `mapSlavePhysical`, then runs the original
disable branch inside the original capture/rollback transaction
(`tdfx_port_napalm_begin`: configuration, 25 registers and VGA state of every
die, restored and verified on failure). A failed adoption, a refused DDX
start or a missing primitive restores the inherited board exactly
(`tdfx_port_napalm_end`, then the decode rollback) and the firmware path
keeps the display. Once the desktop owns the board (`board_commit`), the
handback baseline is the original disable branch applied to the captured
configuration, computed without device access (`baseline_io`): stop
restores the firmware decodes and leaves the controls as Glide's release
leaves them. Restoring the leftover routing would scan the desktop's
single-die frame as interleaved die bands. The inherited picture is not
carried over: the master's memory holds only its own SLI bands, so until
the desktop draws, the kept firmware scanout shows those rows. Upstream
programs a new mode in the same situation and keeps no picture either.

Evidence (host): `tests/host/tdfx_test.c` `test_inherited` on the chip
model (`inherited_1`, `_2`, `_4`, `_write`, `_ddx`): adoption log, every die
normalized before the DDX (slave DAC/video off), 2D on the master, firmware
display restored at stop, firmware decodes plus normalized controls after
handback; a failed `cfgSliLfbCtrl` write inside the original branch and a
refused DDX start each restore the complete inherited configuration and
slave registers. `test_topology` and `test_identity` cover the read-only
probe of every inherited case. The chip model gained the VSA-100 3D
registers the original state transaction reads (`sliCtrl`, `aaCtrl`,
`chipMask`).

## fx-tdfxfin Part 12: the remaining trapped-window instruction forms

Part 11 left the instruction forms no executor implemented: their original
page fault was delivered. Part 12 executes every one of them exactly.

Sources: Intel 64 and IA-32 Architectures Software Developer's Manual
(<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>):
Vol. 2 instruction entries (the operand sizes of every 0F, 0F 38, 0F 3A and
VEX GPR form; CALL far: "Push(CS) (padded with 16 high-order bits); Push(EIP)"
for a 32-bit operand size; ARPL writes its destination only with ZF set;
LAR/LSL/VERR/VERW access 16 bits and raise #AC(0) unaligned at CPL 3; XSAVE,
XRSTOR, XSAVEOPT, XSAVEC, XSAVES, XRSTORS: "#UD if CR4.OSXSAVE[bit 18] = 0"),
read through <https://www.felixcloutier.com/x86/> (CALL, ARPL, LAR, LSL,
VERR/VERW, XSAVE, XSAVEC, XSAVES, XRSTORS, ANDN, MULX, MOVUPS); Vol. 3A 6.5
(a fault leaves no state, the faulting instruction restarts), 6.9 (priority:
#DB traps before the next instruction), 6.15 (#AC: CR0.AM, EFLAGS.AC, CPL 3;
#DB), 4.3 (32-bit paging has no execute-disable bit); Vol. 3B, debug
chapter: DR6 (sticky B0-B3, BS), DR7 (L/G enables, R/W 01 write and 11
read/write, LEN 00/01/10/11 = 1/2/8/4 bytes), the data-breakpoint trap after the instruction or
string iteration, the single-step trap after the instruction (at the target
of a far transfer), RF. AMD 3DNow! Technology Manual (publication 21928:
`0F 0F /r ib`, the opcode suffix after the operand); AMD64 APM Vol. 4
(MOVNTSS/MOVNTSD). Measured on the host (AMD Zen 4): a misaligned operand on a
PROT_NONE page with EFLAGS.AC raises #AC, not #PF (MOV, MOVUPS, PADDB, MOVQ,
LDDQU, PMOVZXBW, LSL), so the alignment check precedes the page walk; LLDT,
LTR, LGDT, LIDT, LMSW and XSAVES/XRSTORS raise #GP at CPL 3 before their
memory access; a segment base plus offset wraps at 4 GiB.

Decision: the processor executes a copy. On the window fault of a form no
other executor implements (`vm/user_trap.c` `step_arm`), the operand bytes
(read through the window callback, or the ordinary memory around it) go to
the thread's scratch at the operand's own page offset; a copy of the
instruction runs once in ring 3 with EFLAGS.TF set. The copy keeps every
prefix but the segment overrides and 67h, every opcode byte (VEX included)
and the original bytes after the displacement (immediate, 3DNow! suffix);
its ModRM is mod 00 r/m 101 with the scratch address as disp32, in a flat
data segment (DS, else ES or SS by override). This is the lead's proposal
with one change: instead of rebasing the base and index registers, the copy
addresses the operand without them, so a register that is both the address
base and a data operand (`cvttss2si 0x10(%esi), %esi`, `andn 0x10(%esi),
%ebx, %esi`), ESP-based or segment-relative operands (`%gs:`, wrapping at
4 GiB) stay exact. The single-step #DB (`arch/trap.c`) calls
`user_trap_step_finish` through the board's `user_step` add-in hook: a
store goes back through the window callback (ARPL only with ZF set), EIP
becomes the original instruction's end (head + the processor's own tail
length), a far CALL's pushed return offset becomes the original's (the far
transfer traps at its target), TF is the program's again. DR6 is reset when
the copy is armed. A page fault the address space resolves (the stack a far
CALL pushes, a scratch page) resumes the copy; any other exception of the
copy is delivered at the original instruction with its registers. The
completion itself runs under the board's lock (Part 15, review r3 finding
1): a page it needs and finds not resident there (the scratch data page or
the far CALL's stack reclaimed before it runs, the ordinary head or tail of
a store straddling the window) undoes the copy, is resolved like the
executor's own (`user_trap_result.resolve`, `arch/trap.c` `ua_fault`) and
the instruction runs again; no window byte is stored before that undo. The
return path to ring 3 (`proc/signal.c`) shows the original EIP and EFLAGS
to signals, APCs, suspensions and context reads, and drops the copy when
they change the frame (the instruction then faults again and is re-armed).

Scratch: three pages (code, the operand's page, the page an operand may
continue into), private memory of the process owned by the thread
(`proc/thread.c` `arch_user_step`): an anonymous mapping, or in a Win32
space (which takes no POSIX mapping) a locked allocation like the TEB
(64 KiB reservation, the program cannot free it). It is revalidated before
each use (the same address space, base, size, owner and extent
generation), so a range the program unmapped or replaced, or an exec, is
never written; a layout that is not one extent is released at once.
Without PAE the read/write pages are executable.

Forms: MMX, SSE, SSE2, SSE3, SSSE3, SSE4.1, SSE4.2, SSE4a, AES, PCLMULQDQ,
SHA and GFNI arithmetic, comparisons and conversions (including UNPCK*,
PINSR*/PEXTR*/EXTRACTPS stores, PMOVSX/ZX widths, MOVNTDQA, the PCMP?STR?
forms), MOVBE, CRC32, ADCX/ADOX, MOVDIRI, the VEX BMI1/BMI2 forms (ANDN,
BEXTR, BLSI/BLSR/BLSMSK, BZHI, MULX, PDEP/PEXT, RORX, SARX/SHLX/SHRX: their
exception class has no CR4.OSXSAVE condition), 3DNow! (`0F 0F`), far
CALL/JMP m16:16 and m16:32, VERR/VERW/LAR/LSL, ARPL and the privileged
system loads (which raise #GP at CPL 3). The XSAVE family raises #UD while
CR4.OSXSAVE is clear; CiukiOS never sets it (`arch/entry.asm`, `core/fpu.c`
and `arch/vme_install.inc` write CR4 without bit 18; `arch_user_simd` bit
2), and AVX/EVEX vector forms raise #UD at decode for the same reason, so
neither reaches a window on CiukiOS. CLWB and CLFLUSHOPT are executed as
CLFLUSH is.

#AC and data breakpoints as on the bare page: the faulting access passed
the processor's alignment check; the executors check every further access
of the same instruction (the other operand of MOVS/CMPS, the stack of
PUSH/POP/CALL m), the copy repeats the original's alignment, and a burst is
one instruction while EFLAGS.AC or a data breakpoint is active. Each
window access (and each executor access of ordinary memory) is compared
with the thread's enabled DR0-DR3 (`arch_user_breakpoints`: the watchpoints
of a VM worker; native and Win32 threads have none); a hit raises #DB after
the instruction or the string element with DR6's B bits, the program's own
TF adds BS.

Refused (the original page fault is delivered): a copy that cannot be
formed (ten or more bytes of kept prefixes and opcode before the operand,
only with redundant prefixes; no flat DS/ES/SS; no scratch); LOCK on these forms
(#UD while decoding anyway); the XSAVE family while CR4.OSXSAVE is set (never
on CiukiOS); MOVDIR64B and ENQCMD(S) (two memory operands); an instruction
whose implicit stack is itself inside the window.

Evidence (host): `tests/host/test_user_trap.py`: 267 i386 differential
cases (139 through the copy) against the processor, with data breakpoints
(a perf_event hardware breakpoint natively, the emulation trapped: count,
EIP, registers, TF, state), the program's TF, #AC, the return-path
hide/show, a non-flat LDT DS, the copy's own #GP and #XM; unit checks of the
3DNow! and MOVDIRI copies (the host has neither); the production
`arch_user_step` against an address-space double. Eleven executor mutants
and five allocator mutants are each detected. Not established on this
host: a differential run of 3DNow! (needs an AMD K6-2/Athlon class
processor) and of MOVDIRI.

## fx-tdfxfin Part 13: review r1 findings

Part 13 closes every finding of the lane's review r1
(`build/codex/evidence/tdfxfin-review-r1.md`) with the lead decisions of
`docs/directives/fx-tdfxfin.md` Part 13.

Sources: Intel 64 and IA-32 Architectures Software Developer's Manual
(<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>):
Vol. 3A 4.7 (page-fault error code: P is 0 for a non-present page and 1
for a protection violation, W/R the access, U/S the privilege; CR2 the
linear address of the access that faulted), Vol. 3A 5.7 (a data-segment
load needs max(CPL, RPL) <= DPL), Vol. 2 MOV and LDS/LES/LFS/LGS/LSS
(<https://www.felixcloutier.com/x86/mov>, <https://www.felixcloutier.com/x86/lds:les:lfs:lgs:lss>:
SS needs RPL = CPL and a writable data segment, a null SS is #GP(0), the
type and privilege checks come before presence, a descriptor that is not
present is #SS(selector) for SS and #NP(selector) otherwise), Vol. 2 REP
(an interrupted REP string reports its progress in ECX/ESI/EDI), Vol. 3A
6.5 (a fault leaves no state). POSIX `read`/`write`
(<https://pubs.opengroup.org/onlinepubs/9799919799/functions/read.html>,
<https://pubs.opengroup.org/onlinepubs/9799919799/functions/write.html>):
a partial transfer returns the bytes transferred. Glide 3.0 Reference
Manual, `grLfbLock`/`grLfbUnlock` (the pointer is valid until the unlock).
Pinned upstream code: CVG Glide3 `glfb.c:788,927,1024,1211`
(`fifoLfbP` brackets Glide's own region locks), SST-1 Glide3 `glfb.c:613-760`
(`grLfbWriteRegion` locks internally and stores through `GR_SET`), SST-1
`initvg/sst1init.c:674-760` (`sst1InitShutdown`), h5 `minihwc/lin_mode.c:1514-1549`
(the disable branch of `hwcSetSLIAAMode`).

Decisions and their implementation:

- **DOS native mode on an inherited board (finding 1).** `mode_adapter`,
  `single_adapter` and `enter` require a normalized board: an inherited
  SLI/AA board the desktop has not adopted keeps the firmware VBE path for
  DOS; after a committed adoption the board reads back normalized and DOS
  native mode is admitted again.
- **Rollback failure (finding 2).** A failed decode rollback after a
  refused DDX mode keeps claims and mappings, blocks the driver, keeps CPU
  access off (`engine.touched`, `cpu_safe` false) and records
  `board_rollback_failed`; nothing is swallowed.
- **One operand budget per fault (finding 3).** `user_trap_execute` makes
  at most `USER_TRAP_ELEMENTS` (15) window operands per call over the whole
  burst; a later instruction whose operands do not fit is not executed, a
  REP string retires the elements that fit and resumes as an interrupted
  REP. The bound comes from the PCI cycles of one window operand: 66 on a
  Voodoo2 SLI pair (`ciuki/user_trap.h` gives the arithmetic; the binding
  host test counts every configuration, register and LFB transaction:
  CVG SLI store 58 measured + 8 for the paths not taken, load 10 + 6; SST-1
  SLI store 17 (34 crossing a doubleword), load 35 + 1), so 15 x 66 =
  990 us at 1 us per uncached PCI read. Only the fault's own instruction
  may exceed the budget (an extended-executor form is indivisible:
  FXSAVE/FXRSTOR 72 operands, 4,752 us; FNSAVE/FRSTOR 27-29; corrected
  and asserted in Part 14). No preemption point is taken with the Voodoo
  mutex held.
- **Ordinary memory beside the window (finding 6).** A later instruction of
  a burst never stores to ordinary memory: the burst ends there and the
  processor executes that instruction natively (so XCHG and other
  read-modify-write forms on ordinary memory stay the processor's). The
  fault's own instruction transfers each ordinary operand piece whole
  (`transfer()` checks the whole range first), and a store straddling the
  window checks its ordinary part (`ua_range`, read and write) before the
  window part: no byte is written before a page fault the processor would
  raise first.
- **Windows 98 retirement rule (finding 4).** On Windows 98 the LFB is
  plain memory and the program keeps running. An operand the owner refuses
  (-EINVAL: policy or layout, for example a store past the screen's
  width), cannot reach (-EOPNOTSUPP) or whose session is lost (-EPIPE)
  retires: a store is dropped, a load reads 0, `stats.lfb_retired` counts
  it, and the first error is kept for the session. The fault is delivered
  only for -ENODEV and -EACCES (no board, not this session's window). The
  Glide glue asks `CM_VOODOO_LFB_CHECK` (0x65) at `grLfbUnlock`, so the
  session reports the retired operand at the unlock. The kernel logs
  `[voodoo] lfb trap` and `[voodoo] lfb retired` once per session.
- **Kernel copies through the trapped range (finding 5).** The session's
  trapped range is registered on the address space (`ua_trap_set`);
  `copy_from_user`/`copy_to_user` and `ua_pin` route its non-accessible
  pages through the display add-in's `user_access` hook, which executes
  aligned doubleword operands (byte or word at the edges) under the driver
  lock, at most `USER_TRAP_ELEMENTS` per hold with a preemption point
  between holds, refuses re-entry from the trap path (-EDEADLK), and
  applies the finding 4 rule. `read(2)`/`write(2)` return a short count
  only when the window goes (-ENODEV/-EACCES) after some bytes moved.
  Remaining difference: Win32 `ReadFile`/`WriteFile` through
  `proc/files.c` use the same routing but copy all or nothing, so a window
  lost mid-copy is an error rather than a short count.
- **Exact fault reports (findings 7, 8).** A fault the executor raises on
  ordinary memory reports that access's CR2 and error code (P from
  residency, as the processor does), also for a later REP element and for
  the other operand of MOVS. Segment loads follow the SDM order: RPL is not
  checked for data segments (only SS needs RPL 3), and a descriptor that
  is not present raises #NP/#SS with its selector
  (`arch_user_segment` answers -2). A thread that enters a system call
  inside an armed single-step copy drops the step state first.
- **Other low findings.** The tdfx findings 9-11 are recorded in
  [tdfx-ddx-port.md](tdfx-ddx-port.md#fx-tdfxfin-part-13-review-r1-board-findings).
  SST-1 `lfb_store` reserves one PCI FIFO entry per doubleword the store
  covers (finding 12). The add-in dispatch reads `user_fault`/`user_step`
  after `kmod_enter` (finding 13). `generate_pack.py` raises instead of
  asserting (finding 16). Each H1 SLI session compares its own replicated
  textures (finding 17). The trap log flags are per session, and the
  operand contract lists -EOPNOTSUPP (finding 18).
- **SST-1 write region (finding 18).** `grLfbWriteRegion`'s own lock is
  marked as CVG's `fifoLfbP` marks its region paths (patches 0003/0007):
  its stores stay buffered as records in program order instead of one
  RECORDS call per store (about 150k for a full-screen region before),
  and go out once at the region's end while an application lock is held.
- **Original bodies (finding 15).** The host-computed PLL table is a test
  fixture (`tests/host/voodoo_clocks.inc`, `voodoo_clocks.h`); the kernel
  runs the original searches at run time. The SST-1 video close runs the
  original `sst1InitShutdown` (Voodoo Graphics has no video-only
  shutdown). The Part 9 SST-1 third-colour clear and three-slot memOffset
  stay as recorded CiukiOS glue (lead decision, `ciuki/PATCHES.md` Part 9).

Evidence (host, Part 13 report): the reverted-fix check makes the focused
test fail for each of findings 1-5; `test_user_trap.py` (279 i386 cases,
the budget rows at 15 operands per call), `files_test` (a 565 image
through `write(2)`/`read(2)` into and out of the window, straddling
buffers, short counts), `voodoo_binding_test` (operand cycles, user_access
holds, retirement and `CM_VOODOO_LFB_CHECK`), `voodoo_glide_test` (a store
past the width retires and reports at unlock; the write region's single
flush), `tdfx_test` (inherited release/primitive, slave ring refusal) and
`mesa_tdfx_wgl_test --sli` (each H1 session compares its own replicated
textures).

## fx-tdfxfin Part 14: review r2 findings

Part 14 closes findings 1-4 of the lane's review r2
(`build/codex/evidence/tdfxfin-review-r2.md`) with the lead decisions of
`docs/directives/fx-tdfxfin.md` Part 14.

Sources: Intel 64 and IA-32 Architectures Software Developer's Manual
(<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>):
Vol. 3A 4.7 (page-fault error code and CR2: the linear address of the
access that faulted; a fault leaves the instruction to be restarted once
the handler has made the page present, Vol. 3A 6.5), Vol. 1 10.5.1 and
Vol. 2A FXSAVE (<https://www.felixcloutier.com/x86/fxsave>, Table 3-53:
outside 64-bit mode the image's used bytes are 0-287, the header,
ST0-ST7/MM0-MM7 and XMM0-XMM7; bytes 288-511 are reserved and not
written; without CR4.OSFXSR the XMM registers are not saved), Vol. 1 8.1.10
and Vol. 2A FNSAVE (<https://www.felixcloutier.com/x86/fsave:fnsave>: the
32-bit protected-mode image is 108 bytes) and FSTENV (28 bytes). CiukiOS
contracts: `docs/design/execution-abi.md:266-269` (ring 0 is voluntarily
scheduled; `kpreempt_point()` does nothing under an automatic-preemption
hold; kernel loops target one point per 1 ms with a 5 ms limit),
`core/task.c` `kpreempt_hold` (taken by `fs_lock_take`, the VFS namespace
lock, and by the Voodoo kmutex), `proc/uaddr.c` `resolve_page` (demand
paging, copy-on-write and swap-in are refused with -EBUSY under a hold;
`ua_fault` resolves them with no hold). POSIX `read`/`write`
(<https://pubs.opengroup.org/onlinepubs/9799919799/functions/read.html>):
a partial transfer returns the bytes transferred.

Decisions and their implementation:

- **No lock held while the board copies (finding 1).** The add-in serves
  a trapped buffer an operand at a time with a preemption point after each
  bounded run of `USER_TRAP_ELEMENTS` operands; under a lock those points
  do nothing, so a copy of a whole frame inside the namespace lock held
  the processor for its whole length. `read(2)` now copies out after
  `vfs_unlock` (the write's copy-in already ran before the lock); a failed
  copy-out retakes the lock only to rewind the descriptor's position (to
  the bytes that reached a window before it went away, or to where the
  read started), and leaves a position another call moved meanwhile. Win32
  `ReadFile` into a trapped buffer skips the cached path (which copies
  under the lock) and takes the complete path, which releases the
  namespace lock around each relay chunk's copy in either direction; the
  file position stays under the lock (`file_io_locked`) and the relay turn
  keeps a file's synchronous calls serialized. Any other caller that still
  holds a preemption hold gets at most `USER_TRAP_ELEMENTS` operands (one
  bounded run, at most 990 us); a longer copy fails with -EFAULT and the
  add-in layer logs `[display] addin user_access refused` once. The
  `user_access` contract (`ciuki/display_addin.h`) states it is called with
  no lock held, with that one exception.
- **Ordinary operands not resident (finding 2).** The executor runs under
  the Voodoo mutex, a preemption hold, so an ordinary operand on a page not
  yet paged in, copy-on-write or swapped out was refused and, in Part 13,
  delivered as a fatal page fault. The ordinary transfer now names the
  exact byte that failed (`ua_user_read_at`/`ua_user_write_at`: the
  operand's first byte, or the first byte of the later page); the
  executor returns it with the error code in `user_trap_result.resolve`,
  the add-in passes it out of `user_fault`, and `arch/trap.c`, after the
  board's lock is released, resolves it with `ua_fault` (the kernel's own
  resolver for a fault on that page) and resumes the thread at the same
  instruction; REP elements already retired stay retired. A page the
  resolver cannot make accessible falls through to the page fault the
  processor would raise. The add-in's once-per-session `[voodoo] lfb
  trap` line stays for a fault the program takes: a page sent for
  resolution does not use it. Retry loop: the review's loop came from Part 13's
  guess at `user_trap.c:158`, which named the next page whenever the
  first page's extent allowed the access, even when that first page was
  the one not resident, so the wrong page was resolved on every retry. The
  address now comes from the transfer itself, so each retry makes the
  failing page resident; a page reclaimed again before the retry repeats
  the fault exactly as a native access would under the same pressure.
  Same class, found while auditing: the single-step scratch (Part 12) is
  ordinary demand-paged memory written under the same lock; its first use
  in a process failed the same way. `step_arm` now writes the copy and,
  for loads, pre-writes the data page before the window operands are
  read, and reports a scratch page it could not write for the same
  resolution.
- **Indivisible forms (finding 3, accepted exception).** FXSAVE/FXRSTOR
  move bytes 0-287: 72 doubleword operands (38 without CR4.OSFXSR),
  72 x 66 = 4,752 us of PCI cycles; FNSAVE/FRSTOR 27 aligned, at most 29
  misaligned (1,914 us); FSTENV/FLDENV 7-9. They stay indivisible within
  the 5 ms kernel limit: `USER_TRAP_INDIVISIBLE` (72) with
  `_Static_assert(USER_TRAP_INDIVISIBLE * USER_TRAP_OPERAND_CYCLES <=
  5000u)`; the 1 ms assertion now covers "a call's budgeted operands".
  Part 13's "72-128" was wrong: 128 operands would be the whole 512-byte
  image, of which 224 bytes are reserved outside 64-bit mode. The host
  differential fails any call above 72 operands and reports the largest
  (72, the FXSAVE/FXRSTOR rows).
- **All-or-nothing copies (finding 4).** `transfer()` and the copies of
  `copy_*_user_part` check every ordinary run of the range before any run
  moves (`runs_accessible`; a supervisor transfer still needs only a
  non-guard extent): an inaccessible ordinary page fails the copy with
  -EFAULT, nothing moved and the add-in not called, as before Part 13.
  `copy_from_user`, `copy_to_user`, `ua_read`, `ua_write`, `ua_user_read`
  and `ua_user_write` map the window's errors (-ENODEV, -EACCES, and
  -EDEADLK from the trap path's own thread) to -EFAULT; the `_part` copies keep the window's own errno with a short
  count only for -ENODEV/-EACCES (`read(2)`/`write(2)` short counts,
  Part 13 finding 5). Errors of ordinary memory keep their values
  (`ua_pin`'s -EBUSY/-EINTR/-ENOMEM; the f0-44 peer-walk case expects
  -EBUSY from `copy_to_user`), as `ciuki/uaddr.h` documents.

Evidence (host, Part 14 report): the reverted-fix check makes the focused
test fail for findings 1, 2 and 4; `test_user_trap.py` (286 i386 cases;
not-present, copy-on-write and straddling ordinary operands resolved once
per page at the exact address; the scratch paged out; largest call 72
operands), `files_test` (no filesystem lock held at any `user_access`
entry; 16 operands under a hold refused once; -EFAULT with nothing moved
past the window; the production `resolve_page`/`ua_fault` pair under a
hold for a not-present and a copy-on-write page), `kernel32_files`
(`WriteFile`/`ReadFile`, cached-size and positioned, through a trapped
window with no lock held) and `voodoo_binding_test` (the resolve record
out of `user_fault`).

## fx-tdfxfin Part 15: review r3 findings

Part 15 closes findings 1 and 2 of the lane's review r3
(`build/codex/evidence/tdfxfin-review-r3.md`) with the review's exact fixes
and the lead decisions of `docs/directives/fx-tdfxfin.md` Part 15 (lead
decision 4 of Part 14 stands: undo and re-execute; decision 2: no retry
limit).

Sources: Intel 64 and IA-32 Architectures Software Developer's Manual
(<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>):
Vol. 3A 6.5 (a fault is reported with the machine state before the
faulting instruction, so the handler can make the page present and restart
it; the faulting instruction leaves no partial store), Vol. 3A 4.7
(page-fault error code and CR2), Vol. 2A ARPL (the destination is written
only when ZF is set), MASKMOVDQU/MASKMOVQ (the selected bytes of one
instruction), FXSAVE (Table 3-53: without CR4.OSFXSR, MXCSR and XMM0-7 are
not saved, so the image is stored in two parts, bytes 0-23 and 32-159).
CiukiOS contracts: `proc/uaddr.c` `resolve_page` (no frame, swap-in or
section fault under a preemption hold: -EBUSY; a swapped slot is paged in
as a private writable frame, a never-touched page read in maps the shared
zero frame copy-on-write), `ua_fault`, the reclaim eligibility of
`frame_slot` (a Win32 scratch is `w32_locked` and never reclaimed; a native
scratch and any stack page can be).

Decisions and their implementation:

- **Undo and retry at the completion (finding 1).** `user_trap_step_finish`
  runs under the board's kmutex. Its accesses of process memory are the
  scratch data read (stores and ARPL), the store's ordinary head or tail
  beside the window part, and a far CALL's return fix-up on the stack. Each
  can find a page not resident there: the scratch or the stack reclaimed
  while the #DB slept on the board's lock, or a store's ordinary part that
  the native step never touched (it wrote only the scratch copy), first
  touch, copy-on-write or swapped out. Part 14 turned these into a page
  fault the program saw. `step_retry` now restores the original frame
  (EIP at the instruction, the program's TF, the registers before the
  copy) and returns the page in `user_trap_result.resolve` with its access's
  error code; `voodoo_user_step` passes it out of the `user_step` add-in
  hook (new `struct user_trap_page *resolve` parameter of
  `display_addin_user_step`), and `arch/trap.c` resolves it with `ua_fault`
  after the board's lock is released and resumes the thread: the
  instruction faults on the window again and is executed anew. Restoring
  the frame undoes the copy completely, because nothing has reached the
  window when the undo runs (the readiness check below refuses the store
  before its window part) and every stepped form that stores changes only
  the scratch and the registers of the saved frame (ARPL's ZF is in
  EFLAGS; a far CALL's pushes lie below the restored ESP). A page that
  cannot be resolved is delivered as the processor would: at the ordinary
  page (the store's head or tail, the stack) with that access's error code,
  or, for the scratch the program does not know about, as the original
  window fault. The window gone (no board) still unwinds as before.
  Repeated window loads on a retry are reads; a store reaches the board
  once.
- **Stores ready before the window part (finding 2).** New
  `ua_user_write_ready` (`proc/uaddr.c`, `ciuki/uaddr.h`): the
  `transfer_plain` prologue (bounds, the pin transaction, the whole range's
  read/write rights, naming the first denied byte) and then `resolve_page`
  on every page in ascending order, copying nothing. `ua_user_write_at`
  runs it before it copies, so the executor's store is all or nothing on
  resident pages too: a page-split store whose later page is refused under
  the hold leaves the earlier page unwritten (the review's `files_test.c`
  case). In `vm/user_trap.c`, `store_ready` checks the ordinary head and
  tail of a store straddling the window (lowest page first) before the
  window part is made; it replaces Part 13's rights-only `ua_range` checks,
  so a store whose ordinary page must first be resolved makes no window
  access before the retry (probe B1 of the review: two LFB stores for one
  `mov [win-2], eax`, now one). The same class, audited in the executors:
  the instructions that make more than one store, FXSAVE without
  CR4.OSFXSR (two parts) and MASKMOVQ/MASKMOVDQU (one store per run of
  selected bytes), check every part's ordinary bytes before the first part
  reaches the window, and run only as the fault's own instruction: as a
  later burst instruction they end the burst (X_REFUSE) and the processor
  faults on them again, so the burst budget can never stop them between two
  stores (review r4 finding 1, lead fix of 2026-12-22; host rows "burst:
  maskmovdqu after a store" and "burst: fxsave (no OSFXSR) after a store",
  one window store each, nine and seven with the refusal reverted). Every
  other executor form makes at most one store, after its loads; a retry
  repeats only loads.

Evidence (host, Part 15 report `build/codex/tdfxfin-report.md`):
`test_user_trap.py` (295 i386 cases, ASan/UBSan/LSan) adds the review's
rows: PEXTRD and ARPL (ZF set) with the scratch data page reclaimed at the
#DB, a far CALL m16:32 with its stack page reclaimed at the #DB (probe A1),
PEXTRD and ARPL straddling the window's first byte with the head page not
present or copy-on-write (probe A3), `mov [win-2], eax` with the head page
not present (probe B1), MASKMOVDQU across the window's last byte with the
tail page not present, and FXSAVE without OSFXSR with its second part
ending in a tail page not present; each completes with the native result,
one resolution per page and each window store once.
`files_test` (production `uaddr.c`): under a hold, `ua_user_write_at` and
`ua_user_write_ready` across a boundary whose second page is not present
return -EBUSY naming that page and leave the first page unwritten.
`voodoo_binding_test`: the resolve record out of `user_step`. The
reverted-fix check makes a focused test fail for each fix.
