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

**Decision: the reference is wrong.** The oracle's final channel
allowance is now `SAVAGE3D_COLOR_ERROR` (three levels,
`PRECISION_COLOR_ALLOWANCE` in `savage3d_precision.h`). The common
(u,v,LOD) witness within 1/16 texel, the 8 filter-fraction bits, the LOD
delta and the phase-6 filter-level count (≥192 distinct values) are
unchanged: a three-level slack can be traded for position only where the
texture changes by 48 levels per texel (the 0/255 checker phases), i.e. for
0.012 texel. The two recorded pixels now qualify (12 within 11..18, 4
within 4..10); the remaining 22 phases have never run on the T23. The
`[3d] precision` record carries the allowance (`allowance=3`).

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

**Decision: the reference is wrong.** No document promises 24-bit
interpolation precision; the chip's conversion is documented only by its
own output. The gate keeps the stencil byte, the compare semantics, the
clear and the write mask exact and allows the depth component the
truncation bound of 16 significant bits: for a stored word in
[2^e, 2^(e+1)) the error is below 2^(e−15), i.e. `allowed = (raw>>15)+1`
with `raw = 0xffffff ^ reference_z` (256 at the top of the range, 1 at the
far plane). The recorded 127 at raw `0x7fffff` is inside; a wrong plane, a
missing write or a stencil fault is still thousands of levels away.
`depth_error=` in the `[3d] attachment` record now shows the chip's real
deviation (expected ≤ 256). Changing the hardware state to Mesa's
`float_depth` (zExpOffset 32, FZ=1) would change the stored format and
the clear/readback/stencil contract; it is not a stability fix and is not
done.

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
rule. Truncation versus rounding in the chip is not separable from this
sample (a rounding chip would also be within one quantum) and does not
need to be.

## 4. Full-size 800x600 — `phase=9 channel_error=4 x=80 y=224 expected=bf263235 actual=c0223034`

**Decoding.** Phase 3 of the full-size gate (`fullsize_scene(2)`): blend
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
jumps from 127 back to 96; a half-texel address offset at that level
mixes 60 % of the wrapped texel instead of 7 %, and with the level choice
reproduces R `20`, G `36`, B `3d` → after the blend `22 30 34`, the
recorded word (alpha `c0` against `bf` is a one-level blend rounding, within
policy). At 640x480 and 1024x768 no sampled row (y%16 == 0 or the last
row) falls that deep into a seam cell, which is why they passed at
`channel_error=3`.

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

**Decision: the fixture is wrong.** The gate textures (owner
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
  under the precision phases), `d24_significant_bits3d` (16: the stored
  Z keeps 16 significant bits of the sent float), `gate_bias3d` (−1 level
  on the full-size/attachment scenes), `gate_lod_bias3d` and
  `sampling3d.bias` (−0.3 octave and +0.5 texel on the full-size phases);
  the fixture's gate textures are the owner's (`gate_texture3d`, seamed
  under `FX_T31_BEFORE`); faults 30 (precision), 33 (800x600 seam) and
  attachment faults 7 (D24) and 8 (RGB565); case `img31`.
- Old code (`-DFX_T31_BEFORE`, HEAD `savage3d.c`/`savage3d_precision.h`,
  seamed textures): refused with the log's own words — precision
  `phase=1 x=0 y=0`, D24S8 `expected=00800000 actual=0080007f
  depth_error=127`, RGB565 `expected=ff212429 actual=ff182429 x=0 y=0`,
  800x600 `phase=9 channel=4` with the log's reference hash `7b791ac5`.
- New code (`shader img31`, 7 min 35 s): precision qualified at both
  modes (23 phases under a −3 bias), D24S8 qualified (`depth_error=256`,
  the bound), RGB565 qualified, 800x600 qualified (`samples=124800`).
- Suites (`nice -n 19`): `test_render3d` 31 OK (2589 s), `test_libgl`
  4 of 5 ok with the installed-SDK parity assertion waiting for the
  lead's SDK rebuild (fresh builds reproducible), `test_display_driver_model`
  14 OK, `test_savage_family` 1 OK, `test_selftest` 13 OK,
  `test_splash_progress` 4 OK, `test_savage_qualification` 13 OK,
  `test_savage_cost` 1 OK.
- `tests/host/test_savage_cost.py`: golden `4b099ac1`.
- `tests/host/savage3d_review4.inc` (joint layout): the Savage oracle's
  RG-swap checks now follow the allowance: a blended swap within three
  levels is accepted by policy, one beyond six is refused, the band
  between (DST_COLOR/SRC_COLOR pairs scale the swap to four levels and the
  conservative blend interval accepts) is printed, not asserted. The GL
  oracle's one-level checks are unchanged.

## Records to read on the next T23 boot

1. `[3d] precision result=qualified ... delta_q16=4096 filter_bits=8
   phase=0 samples=<n> levels0=<≥192> levels1=<≥192>` at 640x480 and
   1024x768; a refusal now names `phase=` (2..23 are new ground) and
   `x= y= actual=`.
2. `[3d] attachment format=D24S8 result=qualified ... depth_error=<≤256>`
   and `format=RGB565 result=qualified ... channel_error=<≤9>` per mode.
3. `[3d] fullsize result=qualified ... width=800 height=600
   channel_error=<≤3> reference=<new hash>` (the reference hash is no
   longer `7b791ac5`).
4. On the first Quake III/Half-Life GL frame: `[gl] path=render3d
   phase=select reason=qualified ... depth=24 stencil=8` (32-bit colour)
   and no `[gl] path=render3d phase=refusal` record; if one appears, its
   `reason=` is the next thing to fix, and `device-caps` points back to
   the gate records above.
