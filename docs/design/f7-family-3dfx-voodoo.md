# 3dfx Voodoo family (f7-28)

Research checkpoint: 2026-10-26. This document distinguishes the proposed
backend from the implementation: the checked-in helpers do not constitute a
qualified renderer. The family remains `R3D_NOT_IMPLEMENTED`, with zero
hardware capabilities. Do not nominate a backend until all the gates below
are implemented and tested. No real-card evidence is available here.
The helpers are enumerated in the kernel's source census and compile with
the target flags, but no runtime driver path calls them.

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
