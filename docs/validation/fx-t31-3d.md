# fx-t31 item 1 (3d): the img31c gate refusals, decoded and decided

- **Written:** 2026-11-08, worktree `wt/fx-t31-3d` from `wt/beta-img31`
  (3ac987e39, image `3ad8ec67`).
- **Evidence:** `legacy/local/physical/3ad8ec67/LOGS/BOOT.LOG` lines
  290–505 (read in place). Every word quoted below is from that log.
- **Rule followed:** no change to the hardware programming without a
  document or an upstream source line; every decision names its source.
  The hardware state of fx-t29/fx-t30 (Savage4 register set, Mesa 7.7
  savage register image, CR6F/CR3F reset, MM48C24) is unchanged by this
  item: all four refusals turned out to be on the reference/fixture side.

## Sources

| Key | Document / source | Used for |
| --- | --- | --- |
| RE046-B | S3 *Savage4 Registers*, April 1999 (`legacy/local/docs/s3-savage/RE046-B_Savage4_Registers_199904.pdf`, printed page numbers) | p. 198 DrawLocalCtrl (PD, DF, perspective), p. 190–191 TexCtrl (filter mode, MIPMAP LEVEL BIAS S4.4, MAX D LEVEL), p. 201 StencilCtrl, p. 202 ZBufCtrl (Z exponent offset, FZ, Z/W select, inversion), p. 203 ZBufOffset, p. 204 DestCtrl (DPF RGB565/XRGB8888), p. 204 DrawCtrl0 (DP, Aref 5 MSBs), p. 205 DrawCtrl1 (DE dither, default on) |
| SI052-A | S3 *Savage4 E Step Information* (errata) | no entry on Z precision, texture filtering, LOD or colour conversion (checked; #42 flush watermarks already satisfied) |
| MESA | Mesa 7.7 `src/mesa/drivers/dri/savage` (`build/downloads/f7-sources/mesa-7.7/`) | `savagestate.c` 1432–1440 (zBufCtrl: wToZEn, zExpOffset 0, floatZEn 0 without float_depth), 689–712 (reversed depth range, SUBPIXEL_X/Y), 1469 (dPerfAccelEn), 1499–1501 (ditherEn from the color_reduction option); `savagespan.c` 130–176 (fixed S8_Z24 = 0x00FFFFFF−d, float24 encode); `savagespan.h` 95–106 (savageEncodeFloat24: 5-bit exponent, 19-bit mantissa); `savagetex.c` 52–55 (`SAVAGE4_LOD_OFFSET 10`: "the texture LOD-bias needs an offset of ~0.3 to get somewhere close to software rendering"), 1120–1150 (filter modes), 1371–1380 (dBias); `savage_xmesa.c` 443–445 (depth_scale 1/0xffffff), 88–92 (color_reduction default DITHER, float_depth default false) |
| MESA history | GitLab API, `mesa/mesa` commits on `savagespan.h`/`savagestate.c` | e3748eb1 (2005-01-03, float depth: "compensate the loss of accuracy of far objects"; "polygon offsets ... making the offset unit as big as the lowest resolution of depth values"); cbc8d759 (2005-04-24: "passes all glean tests except exactRGBA on both Savage4 and Savage3D") |
| MESA span | Mesa `spantmp2.h` with `GL_UNSIGNED_SHORT_5_6_5` | 565 packing by truncation of the 8-bit components |
| CiukiOS | `docs/design/savage-3d-architecture.md` §7 (no documented fill convention or sample point), `docs/design/savage-fullsize-admission.md` round 2 ("Ciuki acceptance thresholds, not claimed Savage specifications"; RE046-B "do not specify internal interpolation or filter-weight fraction bits"), `docs/validation/fx-t24-savage3d.md` round 3 (three-level colour policy, `SAVAGE3D_COLOR_ERROR`), `docs/validation/fx-t30-3d.md` (a) (fixture tie) | the existing policy and its limits |

## The gate chain on img31c

```
fullsize 640x480  qualified  channel_error=3 depth_error=0      (344)
precision         refused    phase=1 samples=1 actual=ff0c0d00 x=1 y=0   (345)
attachment D24S8  refused    expected=00800000 actual=0080007f x=0 y=0   (352)
attachment RGB565 refused    expected=ff212429 actual=ff182429 x=0 y=0   (357)
fullsize 1024x768 qualified  channel_error=3 depth_error=0      (474)
precision         refused    phase=1 samples=0 actual=ff040d00 x=0 y=0   (475)
attachment D24S8  refused    0080007f                                     (485)
attachment RGB565 refused    ff182429                                     (490)
fullsize 800x600  refused    phase=9 channel_error=4 x=80 y=224
                             expected=bf263235 actual=c0223034            (499)
probe result=qualified hardware=1                                        (503)
```

Everything up to the comparisons worked: 466 packets, 545 triangles, 20
copies, no hang, no quarantine, idle `07e00000`. The chip drew; the
comparisons refused. The decisive question for each refusal is therefore
whether the comparison asserted something a document promises.

### Method

The production scalar reference (`render3d_scalar.c`) and the production
precision oracle (`savage3d_precision.h`) were linked into a scratch host
program with the exact gate requests (`fullsize_scene`, `precision_scene`,
the owner's `scratch_create` textures). It reproduced every `expected=`
word of the log bit for bit (`bf263235` at 800x600 80:224, `ff212429` at
0:0, the precision envelopes 13..16 at 640x480 1:0 and 6..8 at 1024x768
0:0), so the decoding below is of the real reference, not of a model of
it. The backend fixture (`tests/host/savage3d_backend_test.c`) then
reproduced each `actual=` word with one mock property per gate, and its
800x600 reference hash `7b791ac5` equals the log's (line 499).

## 1. Precision (perspective) — `error=-84 phase=1 ... actual=ff0c0d00 x=1 y=0`

**Decoding.** Precision phase 1 is `precision_scene(phase 0)`: a
full-screen quad with reciprocal W 0.5 at x=0 and 2.0 at x=w (ratio 4),
two bilinear REPEAT textures of ramps (stage 0: R = texel x, G = 255,
B = texel y; stage 1: R = 255, G = texel x, B = texel y), white vertices,
MODULATE. The red channel of the result is the sampled texel column of
stage 0, so `actual=ff0c0d00` at pixel (1,0) of 640x480 means the chip
sampled texel ≈12 where the reference's envelope admits 13..16 (centre
14.44); `ff040d00` at (0,0) of 1024x768 means texel ≈4 against 6..8
(centre 6.9). Green (`0d` both) and blue (`00`) agree with the reference.
The deviation is two to three levels in one channel; the oracle's final
colour allowance was one level (`c+1<lo || c>hi+1`).

**What the documents say.** RE046-B p. 190–198 describe TexCtrl and the
perspective control, not interpolation or filter arithmetic widths
(already recorded in savage-fullsize-admission.md round 2). Mesa's own
assessment of the family: the LOD bias "needs an offset of ~0.3 to get
somewhere close to software rendering" (savagetex.c 52–55) and the driver
"passes all glean tests except exactRGBA" (commit cbc8d759). The lead's
round-3 decision (fx-t24) accepted a three-level RGB deviation of this
chip, measured on img23 and reproduced on img31c by the full-size gates
(`channel_error=3` in both qualified modes, lines 344 and 474). The
precision oracle kept a one-level allowance ("final one-level allowance
remain unchanged", fx-t24 round 3), so the same chip that passes the
full-size gates at three levels must fail the precision gate at its first
pixel whose deviation exceeds one.

**First decision (commit 4e554abb4) and its review.** The first fix widened
the oracle's final channel allowance to the three-level colour policy. The
independent review rejected it: in phase 0 the red channel *is* the sampled
texel column (one level per texel), so `12` against `14.4` and `4` against
`6.9` are texel **position** deviations of 2.4 and 2.9 texels (0.4 and 0.7
pixel at the edge gradient of 6.4 and 4 texels per pixel), and a three-level
allowance buys three texels of position on every ramp phase while the
0/255 checker phases (never run on hardware) would still refuse. The
allowance is back to one level (`PRECISION_COLOR_ALLOWANCE 1`, as
savage-fullsize-admission.md round 2 declares), so the gate keeps refusing
these words until their cause is known.

**What the setup check found (review item 1).**

- *Sample position.* `savage3d_hw_triangle_packet` sends every draw,
  precision scenes included, with Mesa's SUBPIXEL_X −0.5 / SUBPIXEL_Y −0.375
  (savagecontext.h 318–319, applied in savageCalcViewport 696–698): the
  chip's integer raster position *i* is window *x* = *i*+0.5, the pixel
  centre the reference samples in X; the Y eighth is irrelevant to phase 0,
  whose u/w and 1/w planes do not depend on y (both left vertices share x,
  W and u). Consistent.
- *W and texture coordinates.* Mesa's Savage4 vertex carries W = 1/w from
  `EMIT_4F_VIEWPORT` (the NDC w) and plain s,t from `EMIT_2F`
  (savagetris.c 957, 983); the chip forms u·W itself. Ours is the same
  (`draw_packet`: `savage3d_fixed_ieee(rhw)`, `signed_ieee(u)`). Consistent.
- *Texel centre.* The reference uses OpenGL's u·w−0.5; the chip's
  convention is documented nowhere (RE046-B p. 190–198). A half-texel
  convention would shift phase 0 by +0.5 texel (red higher), not lower by
  2.4–2.9, so it is not this cause; it is now measured (profile kind 3).
- *LOD bias unit.* RE046-B p. 190–191 define MIPMAP LEVEL BIAS as S4.4
  (bits 11–3), so dBias 10 is +0.625 level; Mesa writes `LodBias*32 + 10`
  into the same 9-bit field (savagetex.c 1374, savage_3d_reg.h 152), i.e.
  it treats the field as S3.5 and its own comment measures the needed
  offset as "~0.3". Phase 0 is not mipmapped (EM=0, bias 8 pinned by the
  minimum), so the unit cannot cause this refusal; it decides the 800x600
  question below and is now measured (profile kind 2).
- *Perspective.* No uniform position offset fits the three data points
  (0:0 exact at 640x480, 1:0 low by 2.4 texels, 0:0 low by 2.9 at
  1024x768). A perspective divide that takes the reciprocal of 1/W once per
  two-pixel span and multiplies each pixel's interpolated u/W by it gives
  the 640x480 red words exactly (0:0 exact, 1:0 → texel 12.1 → `0c`) and
  is the fixture's position model (`sampling3d.span_reciprocal`); it does
  not give the 1024x768 `04` at 0:0, and it moves stage 1's y-only
  coordinate as well (green 12 in the fixture) where the chip kept green
  `0d` exact at both failing pixels. The chip's deviation is therefore in
  the x-varying interpolant of stage 0 (u/W or its plane), not in a shared
  1/W or divide. The host cannot settle the perspective arithmetic of the
  chip.

**Lead decision (after b460443b3): a sample-position allowance in pixel
space.** The owner needs Quake III on hardware in this image, and the
img31c data shows the chip drawing correctly apart from a sub-pixel
sample-position deviation (0.4 and 0.7 px, consistent with per-span
perspective correction; stage 1's y-only coordinate exact). OpenGL 1.1
§3.5 (rasterization) and §3.8 (texturing) leave the precision of
rasterization and texture-coordinate interpolation implementation-
dependent and require no exact per-pixel perspective division. The gate
therefore accepts a sample-position deviation of up to
`PRECISION_POSITION_PX` = 1 pixel along one screen axis: when the tight
check fails, `precision_pixel_controlled` moves both stages' coordinates
by their per-pixel slope (`step_uv`, the same neighbour difference the LOD
footprint uses) times δ ∈ [−1, 1] px along x and then along y, with moved
points at most 1/64 texel apart (`PRECISION_POSITION_REACH`, the reach of
the fit's grid witnesses; at most 1024 per side), and runs the tight
oracle at the moved point (one-level colour allowance, 1/16-texel UV box,
LOD box, alpha decision; the base arithmetic prunes, a candidate within
three levels gets the grid witnesses and LOD trials of the first two fit
phases — no bisection, since the spacing already puts a grid witness on
the true position). Order per pixel: the cheap exact check at the centre
(all arithmetic modes, first fit phase), then the position search starting
from the displacement that explained the previous pixel of the phase
(`precision_work` hint, ±1 step) and only then the full scan, and last the
exhaustive exact search at the centre. Two earlier versions were wrong:
one spaced the moved points a full box radius apart with grid witnesses
only (the true witness fell between grid points: 417:16 of 640x480 under
the fixture's −0.375 px model was refused although its envelope contained
the word); the next ran the exhaustive exact search before the position
search and the full witness set with bisection per candidate, which the
fixture's all-pixels-displaced model turned into hours. Host harness
(`scratchpad/model/oracle.c shiftcheck`): an exactly displaced
production-reference sample is accepted at every sampled pixel of phases
0, 1, 5 and 23 (1240 each), in 0.1/0.5/7.8/1.2 s with the hint
(2.3/4.5/35.6 s without) on this host with every pixel displaced; the
gate's engine/CPU budget refusal still bounds the T23's cost. The allowed
texel error is thus the phase's local texels per pixel
(ramp phase 0: |du/dx| at the sample). Strict and position-independent
remain: the filter mode (phase 6 level count ≥192), the texel centre
(phase 6 at 640 pixels per texel, where half a texel is 320 pixels), wrap
and seam behaviour (REPEAT/CLAMP phases), colour (one level), depth and
stencil, and — new — mip selection and LOD bias through **phase 23**: both
textures' levels are flat, red 16·level+8, TRILINEAR, sixteen repeats,
W 1, so the sampled red is the LOD itself wherever the sample lands and
the LOD box (±1/16 octave) applies regardless of position. A qualified
gate sets `perspective_qualified`, which `query_caps` turns into
`CIUKI_R3D_PROJECTIVE_BILINEAR`, textures to 256 and all blend factors,
so Quake III and Half-Life GL perspective triangles go to the chip.

Fixture evidence (`img31`, `fullsize`): the recorded class qualifies
(fault 35, attribute sample 0.375 px left of the centre: 640x480 1:0
reads red 12 like the T23 and all 24 phases pass); a nearest-like filter
(faults 10, 12: 1 and 7 fraction bits), an off-by-one mip level (fault 11:
+1 octave), a wrong texel centre (fault 9: half-texel address bias), an
affine interpolator (8) and a 7-bit address (13) are still refused; the
colour fault (30) and the span model (34, whose reciprocal error reaches
two pixels where the gradient is small) are refused. b460443b3 refused
fault 35 at phase 1.

**Alpha-rejected fragments under the position allowance (after
8bd6c88be).** The final chain on 8bd6c88be (`final-8bd6c88be.log`)
refused fault 35 at 640x480 with `phase=10 x=5 y=0 actual=ff102030`:
the gate's phase 10 is the alpha-tested scene (index 9: BILINEAR,
GEQUAL 64, per-texel alpha `(x*17+y*29+level*37)&255`, W 64→256 along x),
and `ff102030` with the clear depth is the clear colour, i.e. the chip
model *rejected* the fragment: its sample, 0.375 px left of the centre,
read an alpha below 64 where the centre's passes. The precision oracle
searched moved positions for drawn fragments only (a rejected fragment
"has no position"), so a rejection decided at a displaced sample was
checked at the centre alone. That contradicts the allowance itself: the
alpha decision is sampled exactly like the colour (same texture lookup,
OpenGL 1.1 §4.1.3 applies the alpha test to the fragment's textured
alpha), so a chip whose sample position deviates moves both. Not a test
or fixture error and not a precision limit of the chip model: a gap in
the gate. Fix (`savage3d_precision.h`): a rejected candidate (clear
colour, clear depth, alpha test on) goes through the same steps as a drawn
one — the cheap centre check, then the position search, pruned on alpha
alone (some alpha within the three-level margin of the moved box must fail
the test), accepted by the unchanged `precision_fit(..., rejected=true)`
witness — before the exhaustive centre search. The tolerance is unchanged
(1 px along one axis, 1/16-texel UV box, LOD box, exact alpha decision).
Audit of the class (outcomes that depend on the sample position): colour
and the alpha decision of a drawn fragment were already evaluated at the
moved point; the rejection was the missing one; depth is constant over
the gate triangles and coverage is the centre's (the full rectangle has
no holes); vertex colour is white in every precision phase; the LOD box
keeps the centre's LOD, whose change over one pixel in these scenes
(perspective 64→256 over 640 px: at most 2·0.3/(65.5·ln2) ≈ 0.013 octave,
3.4/256) lies inside its ±14/256 radius. Host evidence (scratch harness
over the production oracle and scalar reference, phase index 9, pixel
5:0): a scalar sample 1/8 px left of the centre is a rejection; the
pre-fix oracle refused it, the fixed oracle accepts it.

With the gate fixed, fault 35 qualifies at 640x480 and the case reached,
for the first time, 8bd6c88be's profile assertion for the affine ramp
(kind 1), which expected red 4..6 at x=1. The ramp's stage-0 texel is
256·u − 0.5 with u = −2 + 1385/65536 + 4·(x+0.5)/640, i.e. 4.91 +
1.6·(x+0.5) modulo 256: 5.71 and 7.31 at the centres of x = 0 and 1,
5.11 and 6.71 with the sample 0.375 px left. The fixture reads 5 and 7,
which is right; the expectation (and the fault-34 comment's "4.9 and 6.5")
had taken the pixel's left edge for its centre. The assertion now reads
red 5 at x=0 and 6..7 at x=1.

The i686 object check of `tests.host.test_render3d.test_target_objects`
also failed in that chain: its regex ran over the whole `objdump` listing
and matched the address `fadd` (`precision_search+0xfadd`), with no x87
instruction present. It now checks each instruction's mnemonic and
operands only (`--no-show-raw-insn`, symbol annotations removed): any
f-prefixed x87 mnemonic (also `flds`, `fstpl`, `faddp`, `fld1`, which the
old `\bfld\b` pattern missed) or MMX/SSE/AVX register is refused; checked
against a float function compiled with `-m32 -march=pentium3`.

**Hardware diagnostics added (review items 1 and 7).** After the precision
gate, qualified or refused, `precision_profile` draws four scenes on the
same allocations and records row 0's red at x = 0..8, 12, 16, 32, 64, 128,
256 and w−1 (`[3d] precision_profile kind=… red=…`, never a decision input):
`perspective` (phase 0 as drawn), `affine` (the same ramp with every W = 1:
a difference between the two is the perspective divide, a shared deviation
is sample position or texel addressing), `mip` (stage 0 a texture whose
level *l* is red 16·*l*+8, TRILINEAR, sixteen repeats, so red = 16·LOD+8:
with GL LOD log2(16·256/h) = 3.09/2.77/2.42 at 480/600/768 rows, an S4.4
bias reads +0.625 above it, Mesa's ×32 reading +0.3125, and a lower native
LOD shows as such), and `centre` (0/255 texel columns magnified sixteen
times: with the OpenGL centre u·w−0.5 the pixel centres read 120 at x=0,
8 at x=8 and 135 at x=16; a half-texel convention moves the profile by
eight pixels). The next T23 log therefore gives the chip's
sampling position profile, its LOD and bias unit and its texel-centre
convention in four lines.

## 2. D24S8 — `depth_error=127 expected=00800000 actual=0080007f`

**Decoding.** D24S8 phase 1 draws the full-screen quad at z = 0x800000
(0.5) over a clear of 0xffffff. The driver sends the reversed depth
(`normalized_depth_ieee(0xffffff−0x800000, 0xffffff)` = 0x7fffff/0xffffff
= 0.5−2^-25, IEEE `3EFFFFFF`) with ZBufCtrl bit 31 set, and reads the
word back XOR 0xffffff. `actual=0080007f` therefore means the chip stored
`0x7fff80` where the reference stores `0x7fffff`. `0x7fff80` is exactly
the float's mantissa truncated to 16 significant bits
(1.111111111111111b × 2^-2 × 2^24): the 24-bit Z the chip writes carries
16 significant bits of the Z it was sent. The stencil byte (`00`) agrees.

**What the documents say.** RE046-B p. 202: "Z EXPONENT OFFSET ... is used
to adjust the Z (actually W) range so that a fixed Z format can be used.
The adjusted Z is then inverted and stored in the Z-Buffer unless bit 31
of this register is set to 1"; bit 30 "FZ: 0 = Fixed Z stored in z buffer
in Z32 format"; Rev. A bit 31 "Z is not inverted by the hardware", Rev. B
"1 = Use Z Buffer". The conversion width is not documented. Our state is
Mesa's exactly: `wToZEn=1, zExpOffset=0, floatZEn=0` (savagestate.c
1432–1440 without `float_depth`), fixed S8_Z24 written as `0x00FFFFFF−d`
(savagespan.c 130–147). Mesa's float_depth commit (e3748eb1) exists
because the fixed path has a "loss of accuracy" and names the consequence
for polygon offset ("the offset unit as big as the lowest resolution of
depth values"); its float24 keeps 19 mantissa bits, so the precision loss
is specific to the fixed conversion, which is what we and Mesa's default
use. D16 is exact to one level in the same gates because 16 bits are all
it stores.

**Decision: the reference is wrong, and two consumers of the 24-bit depth
must follow the chip (review items 2–4).** No document promises 24-bit
interpolation precision; the chip's conversion is documented only by its
output. The gate models that output exactly: the stored word (the readback
XOR undone) must equal the reference's reversed word, or that word ±1 (the
reference rounds its own interpolation to one step), with every bit below
2^(e−15) cleared (`savage3d_d24_truncate`, `SAVAGE3D_D24_SIGNIFICANT_BITS`
16), or the untruncated word itself (a device keeping all 24 bits, as the
host fixture's ideal model does). Whether the chip scales the truncated
fraction back by 2^24 (the cleared word) or by 2^24−1 (one step below it)
is not separable with the one sample, where both give `7FFF80`; both are
accepted. A 15- or 17-bit chip (fixture attachment fault 9: 15 bits,
refused), a rounding chip (its word exceeds the reference's truncation
except at a step boundary), a wrong plane, a missing write or a stencil
fault all fail; the recorded `7FFF80` for `7FFFFF` passes. The
first fix's bound `(raw>>15)+1` (up to 512 near the top, and satisfied by a
15-bit chip) is gone. `depth_error=` reports the measured maximum (≤256).

- *Polygon offset.* OpenGL 1.1 §4.1.4 defines the offset as m·factor +
  r·units with r "the minimum resolvable difference in window coordinate
  depth values"; Mesa's float-depth commit e3748eb1 notes that on this
  chip the offset unit has to be "as big as the lowest resolution of depth
  values". The GL engine applied units as raw 24-bit steps, so Quake III's
  `glPolygonOffset(-1,-2)` marks and Half-Life decals would z-fight on a
  target that resolves 256 steps near the camera. The previously unused
  `ciuki_r3d_caps.polygon_offset` (abi.h, layout unchanged, row already in
  the ABI oracle) now carries the D24S8 unit: Savage reports 2^(24−16) =
  256 when D24S8 is qualified; `gl_hw_caps.depth_unit` receives it and
  `engine.c` multiplies `offset_units` by it for 24-bit contexts.
- *Scalar fallback.* `gl_hw_software` reads hardware depth back and the
  scalar path then wrote exact 24-bit words, so a GL_EQUAL/GL_LEQUAL pass
  split across the two paths disagreed. `sw_state.depth24_bits` (16 on a
  Savage D24 context, from the same unit) makes the scalar path store and
  compare the chip's truncated word.

## 3. RGB565 — `expected=ff212429 actual=ff182429 x=0 y=0`

**Decoding.** The RGB565 gate's phase 1 is the full-size phase-0 scene on
a 565 target. The reference's 8-bit colour before packing at (0,0) is
`ff20252a`: red exactly 32, a 5-bit boundary; it packs by truncation to
red 4 (`0x21` expanded). The chip's `0x18` is red 3: an 8-bit red of
31 or less, a deviation of one level or more at a boundary, becoming nine
expanded levels. Green and blue agree (`24`, `29`).

**What the documents say.** RE046-B p. 204 (DestCtrl DPF 0 = RGB565)
defines the destination format, not the conversion; p. 205 DrawCtrl1 bit
24 is dither (default on; we write 0, the Mesa behaviour with
`color_reduction` ≠ dither, savagestate.c 1499–1501). Mesa's 565 spans pack
by truncation (`spantmp2.h` with `GL_UNSIGNED_SHORT_5_6_5`); the scalar
reference does the same (`render3d_pack565`). The chip's accepted colour
deviation is three levels (fx-t24 round 3), less than one 6-bit quantum
(4) and one 5-bit quantum (8), so a value within policy can differ by at
most one packed quantum from the reference, and does so whenever the
reference sits at a boundary.

**Decision: the reference is wrong.** `fullsize_compare` compares RGB565
targets in packed 5/6/5 fields, one quantum apart at most (reported as
expanded levels in `channel_error=`); ARGB8888 targets keep the three-level
rule. The `[3d] attachment` record names the rule (`allowance=9` for
RGB565: one quantum, at most nine expanded levels; `allowance=256` for
D24S8: the largest truncation step) and now carries `channel_error=`. Truncation versus rounding in the chip is not separable from this
sample (a rounding chip would also be within one quantum) and does not
need to be.

## 4. Full-size 800x600 — `phase=9 channel_error=4 x=80 y=224 expected=bf263235 actual=c0223034`

**Decoding (corrected on review).** Phase 3 of the full-size gate (`fullsize_scene(2)`): blend
SRC_ALPHA/INV_SRC_ALPHA of vertex alpha 0x80 over phase 0's colour
(`ff252a2a` at this pixel), stage 0 BILINEAR_MIP and stage 1 TRILINEAR,
REPEAT at 16 repeats, with the owner's gate textures (ramps 96+x·32/side
in red, 112+y·32/side in green, 128+4·level+i in blue). Solving the blend
for the chip's source colour gives R 1f..20, G 35..36, B 3d..3e against
the reference's 26, 39, 3f. Blue depends only on the mip level: the chip
sampled stage 0 one level below the reference's (LOD 2.77 taken at level
2). Red and green depend on where in texel space the bilinear filter sat:
row 224 at 800x600 has v = 5.9867, which places both textures inside the
REPEAT seam cell (texel 31.07 of the 32-texel level), where the ramp
jumps from 127 back to 96. One arithmetic fit of the word (a level below
the reference plus a half-texel address offset in the seam cell) was
offered in the first version of this document; the review points out that
a half-texel offset contradicts the 1/16-texel policy the 0/255 checker
phases enforce and would have failed them outright, so that fit is
withdrawn as an explanation. What stands: the deviation sits in a REPEAT
seam cell, where any LOD or sub-texel difference the chip has (undocumented
in RE046-B; Mesa's LOD remark) is multiplied by a 32-level jump, and at
640x480 and 1024x768 no sampled row (y%16 == 0 or the last row) falls that
deep into a seam cell, which is why they passed at `channel_error=3`. The
chip's LOD, bias unit and texel-centre convention are now measured by the
profile diagnostics above, in the same boot and the same modes.

**What the documents say.** RE046-B gives MIPMAP LEVEL BIAS as S4.4 and MAX
D LEVEL (p. 190–191) and no LOD or filter arithmetic; the D performance
accelerator (DrawCtrl0 bit 11) is on in Mesa (savagestate.c 1469) and in
CiukiOS. Mesa records the family's LOD as only approximately GL's
(savagetex.c 52–55). Our own admission policy admits 1/16 texel and
1/16 octave of sampling error (round 2); on a seam of 32 levels that
policy alone moves the bilinear result by two levels, before the chip's
three-level deviation. A flat three-level comparison cannot hold on a
REPEAT seam, so the fixture violated the assumptions of its own
reference, exactly as the fx-t30 (a) fixture sampled an edge tie.

**Decision: the fixture is wrong (unchanged on review).** The gate textures (owner
`scratch_create`, fixture `gate_texture3d`, the reference-cost scene) are
now triangle waves of the same range (0..32), continuous across the wrap
(levels of four texels or less are flat). The scene's purpose (blend,
mip, trilinear, REPEAT, two units, coverage, copy) is unchanged; the
seam sensitivity is gone, and a half-texel offset or a one-level mip
difference moves a channel by at most one level. The exact-LOD and
sub-texel questions belong to the precision oracle with its witness
search. The reference-cost golden hash changes to `4b099ac1`.

## What each game path needs, and what falls back

Traced through `sdk/win32/gdi32/pixelformat.c`, `sdk/win32/opengl32/`
(`backend.c`, `encode.h`, `provider.inc`, `census.c`) and the kernel's
`render3d_transport.c`/`savage3d.c`:

| Game path | Pixel format asked | Needs from the gates | If refused |
| --- | --- | --- | --- |
| Quake III Arena, 32-bit colour (`r_colorbits 32`, `r_depthbits 0/24`, `r_stencilbits 8`) | 32/24/8 | full-size (mode), D24S8 (24-bit depth and stencil), precision (every perspective-textured triangle, textures up to 256, blend factors beyond the first four) | D24S8 refused → `DescribePixelFormat` marks the 24-bit formats generic and `ChoosePixelFormat` prefers accelerated formats (class before cost), so the game gets 32/16/0 on hardware without stencil (`cg_shadows 2` only). Precision refused → `PROJECTIVE_BILINEAR` missing, textures limited to 64, blend factors to 15: `gl_hw_encode` refuses each perspective triangle, `batch()` returns 0 and `gl_hw_software` runs the draw on the scalar path with a coherence sync: effectively software. Full-size refused at the mode → caps `max_size=64`, the provider query fails, the whole context is software (`[gl] path=scalar reason=target_unqualified`). |
| Quake III Arena, 16-bit colour | 16/16/0 | full-size, RGB565, precision | RGB565 refused → the 16-bit formats are generic; `ChoosePixelFormat` gives 32/16/0 (hardware, ARGB8888 target). Precision as above. |
| Half-Life, OpenGL mode | 24- or 32-bit colour, 32-bit depth requested (`precision_cost` picks 24) | full-size, D24S8, precision; `r_texturebits`-class textures ≤256 | as Quake III 32-bit; img31c ran Half-Life in its DirectDraw software mode (item 2), so no GL records exist in this log. |

With the four fixes every gate the T23 reached now qualifies on its
recorded words; the 22 later precision phases and the 32 later D24S8
phases run on the T23 for the first time. What still silently went to
software was the per-draw refusal: `batch()` only counted it. Now the first
refusal of a hardware context writes one record,
`[gl] path=render3d phase=refusal reason=<class|device-caps|texture-upload>
c= hardware_draws= refusals= width= height= depth= stencil= rgb565=
textured=`, where the class is the census verdict of the command under the
fully qualified profile (format, scissor, color-mask, fog, offset-range,
blend-pair, texture-layout, sampler, stage-env-or-q, w-range, uv-range,
mip-gradient, state-or-coverage, non-triangle) and `device-caps` means the
profile admits it and this adapter's qualification refused it (the
`[3d] precision`/`attachment`/`fullsize` records say which gate). Later
refusals are counted, not logged.

## Tests

- `tests/host/savage3d_backend_test.c`, `savage3d_fullsize.inc`,
  `savage3d_sampling.inc`: mock properties `precision_bias3d` (−3 levels
  under the precision phases), `sampling3d.span_reciprocal` (the position
  model: reciprocal of 1/W held per N-pixel span), `d24_significant_bits3d`
  (16: the stored Z keeps 16 significant bits of the sent float),
  `gate_bias3d` (−1 level on the full-size/attachment scenes),
  `gate_lod_bias3d` and `sampling3d.bias` (−0.3 octave and +0.5 texel on
  the full-size phases); the fixture's gate textures are the owner's
  (`gate_texture3d`, seamed under `FX_T31_BEFORE`); faults 30 (colour
  bias), 34 (position model), 33 (800x600 seam) and attachment faults 7
  (D24, 16 bits), 8 (RGB565) and 9 (a 15-bit D24 word); case `img31`. The profile records are printed by
  the fixture (`img31 profile kind=…`).
- Against 4e554abb4 (`-DFX_T31_BEFORE`, that commit's `savage3d.c` and
  `savage3d_precision.h`): fault 30 is *accepted* (the three-level
  allowance absorbed a colour fault) and fault 34 is refused only at
  x=269 (the first 268 pixels' position deviations absorbed); against the
  fx-t30 sources the img31c words themselves (precision `phase=1 x=0 y=0`,
  D24S8 `00800000/0080007f depth_error=127`, RGB565 `ff212429/ff182429
  x=0 y=0`, 800x600 `phase=9 channel=4` with the log's reference hash
  `7b791ac5`) were reproduced in the first round.
- New code: fault 30 refused at phase 1 (0:0, `ff050b00`); fault 34 refused
  at phase 1, 1:0, red `0c` (the T23's), with the profile's perspective
  red 8,12 at x=0,1 against the affine ramp's 6,7, mip red 57 (16·3.06+8
  at 480 rows) and centre 120/8/135 at x=0/8/16; D24S8 and RGB565
  attachments qualify under the exact truncation model and the packed-field
  rule; 800x600 fault 33 qualifies. Figures in the report.
- `tests/host/test_savage_cost.py`: golden `4b099ac1`.
- `tests/host/savage3d_review4.inc`: unchanged from fx-t30 (the one-level
  allowance is back).

## Records to read on the next T23 boot

1. `[3d] precision result=… allowance=1 …`: the phase-0 refusal is
   expected to recur at the same pixels (`x=1 y=0 actual=ff0c0d00`,
   `x=0 y=0 actual=ff040d00`) until its cause is found; then the four
   `[3d] precision_profile kind=perspective|affine|mip|centre … x=0,1,2,…
   red=…` lines per mode: perspective against affine at the same x
   separates the perspective arithmetic from position/addressing; `mip`
   red = 16·LOD+8 (GL LOD 3.09/2.42 at 480/768 rows: 57/47 exact, 67/57
   with +0.625, 62/52 with +0.3125) decides the dBias unit; `centre`
   120/8/135 at x=0/8/16 confirms the OpenGL texel centre, a shift by eight
   pixels a half-texel convention.
2. `[3d] attachment format=D24S8 result=qualified … depth_error=<≤256>
   allowance=256` and `format=RGB565 result=qualified … channel_error=<≤9>
   allowance=9` per mode; D24S8 phases 2..33 are new ground.
3. `[3d] fullsize result=qualified ... width=800 height=600
   channel_error=<≤3> reference=<new hash>` (the reference hash is no
   longer `7b791ac5`).
4. On the first Quake III/Half-Life GL frame: `[gl] path=render3d
   phase=select reason=qualified ... depth=24 stencil=8` (32-bit colour)
   and no `[gl] path=render3d phase=refusal` record; if one appears, its
   `reason=` is the next thing to fix, and `device-caps` points back to
   the gate records above.
