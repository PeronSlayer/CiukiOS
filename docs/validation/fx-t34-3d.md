# fx-t34 (3d): why img34 never qualified hardware 3D, decoded and fixed

- **Written:** 2026-11-10, worktree `wt/fx-t34-3d` from `wt/beta-img34`
  (`bf7a91db2`, image img34).
- **Evidence:** the real-hardware netlog `build/codex/t23/t23-session.log`
  (read in place, ignored file). It holds four qualification attempts on
  one SuperSavage IX/C (`5333:8c2e` rev 5, 16 MB): two interrupted ones
  (lines 569–1437 and 3715–4692), one blocked at the Quake III mode (4757–
  4800) and **one complete run** (5115–6556) that the earlier summary did
  not quote. Line numbers below refer to that file.
- **Rule followed:** no register value without a document or an upstream
  source line. Where the chip disagrees with its manual, the measurement is
  quoted and the programming follows the upstream driver.

## Sources

| Key | Document / source | Used for |
| --- | --- | --- |
| RE046-B | S3 *Savage4 Registers*, April 1999 (`legacy/local/docs/s3-savage/`, printed page numbers) | p. 190–191 Texture 0/1 Control (MM4858C/MM48590, BCI 20h/21h): bits 1–0 filter mode (11 = trilinear), bit 2 EML ("0 = Treat texture as a single map level (if MIPmapped, use level 0 only)"), bits 11–3 MIPMAP LEVEL BIAS ("Constant offset to MIPmap level (S4.4)"), bits 15–12 MAX D LEVEL ("Maximum D level"); p. 198 TexDescr bit 28 DF ("MipMapping must be enabled") |
| MESA | Mesa 7.7 `src/mesa/drivers/dri/savage` and `dri/common` (`build/downloads/f7-sources/mesa-7.7/`) | `savage_3d_reg.h` 145–168 (`savageRegTexCtrl_s4`: filterMode, mipmapEnable, dBias:9, dMax:4); `savagestate.c` 1479–1480 (dMax 0x0f at context init); `savagetex.c` 929 (`driCalculateTextureFirstLastLevel`), 1120–1152 (filter modes: GL_LINEAR = Bilin with mipmapEnable FALSE), 1371–1388 and 1575 (dBias = LodBias·32 + 10; **dMax = lastLevel − firstLevel** per unit), 52–55 (`SAVAGE4_LOD_OFFSET 10`, "~0.3"); `dri/common/texmem.c` 1267–1271 (GL_NEAREST/GL_LINEAR: "firstLevel = lastLevel = tObj->BaseLevel"); `savagecontext.h` 318–319 and `savagestate.c` 696–698 (SUBPIXEL_X −0.5, SUBPIXEL_Y −0.375) |
| CiukiOS | `docs/design/savage-3d-architecture.md` §6–§9, `docs/validation/fx-t31-3d.md` (position allowance, profile diagnostics), `tests/host/test_savage_cost.py` (img25 cost model) | the existing design and its limits |

## The four attempts

| Lines | Trigger of the end | Last records |
| --- | --- | --- |
| 569–1437 | 640x480 `fullsize_prepare` overran 500 ms (-110); 1024x768 fullsize passed, precision phase 1 ran 31.7 s, then a full-screen DOS session started (`[dosvm] fullscreen_request`, `desktop-revoke`) | `precision ... error=-4 samples=164 actual=ffc30d03`, `probe result=blocked reason=mode_change` |
| 3715–4692 | 640x480 fullsize passed, precision phase 1 ran 20.6 s, then Quake III's mode set | `precision ... error=-4 samples=36`, `[gl] path=mmx-sse1 phase=select reason=target_unqualified` (4720) |
| 4757–4800 | the probe for Quake III's mode: 1.13 s inside the first `prepare` with one yield, `free_vram=0` | `probe result=blocked reason=budget_phase` |
| 5115–6556 | **complete**, 143.7 s | fullsize **qualified** at 640/1024/800 (`channel_error=3`); precision **refused** -84 at phase 1, row 0, x=72/227/286 (`ff5d0d02`, `ff240c00`, `ffcb0c01`); D24S8 refused at phase 5, 0:0; RGB565 qualified; the four profiles **valid=1** |

## Answers

### (1) 640x480 `fullsize_prepare` -110

- **Which wait:** none. The phase is `scratch_create` twice (the hardware
  scratch with its 256- and 128-square mip chains, then the reference
  service): host allocation and texture fill, no engine access.
- **Which budget:** `SAVAGE3D_PROBE_PHASE_US` (500 ms), armed by
  `probe_phase` for every phase that is not a marker, and checked by
  `probe_check` as wall clock. `cpu_work()` credited scheduler latency only
  to the REFERENCE and COMPARE slices.
- **What happened:** `cost_work=fullsize_prepare ... yields=30
  yield_us=511255` (1407) of `elapsed_us=556419`: 45 ms of work, 511 ms
  waiting at P_IDLE while logon, w32srv and the session started (`[cpu]
  top=probes#8:179k`, 695–697). The overrun was contained as
  `optional_refused gate=fullsize reason=budget_phase` and the 640x480
  target, Quake III's mode, was never qualified. The same prepare took
  377 ms at 1024x768 (267 ms yielded) and 385 ms in the complete run.
- **Fix:** the two gate preparations (`fullsize_prepare`,
  `d24s8_prepare`/`rgb565_prepare`) are CPU work (`preparing` in
  `cpu_work()`): each yield's latency is credited and renews the phase
  allowance, as fx-t30 did for the slices. A real stall between two
  checkpoints still overruns 500 ms.
- **Regression:** owner variant 62 (`tests/host/savage3d_owner_test.c`):
  30 yields of 17042 us (511255/30) per preparation. The old owner ends
  `fullsize_prepare` with `error=-110`; the new one prepares all nine
  targets and qualifies.

### (2) Precision -4 after 31.7 s

- **-4 is -EINTR**, from `probe_check` on `fbdev_render3d_interrupted()`:
  the full-screen DOS session of 1300–1324 (and Quake III's mode set in
  the second attempt). It is the designed cancellation, not a budget, a
  watchdog or a signal.
- **Why 31.7 s:** three multiplying causes, all measured.
  1. *Every pixel fell out of the cheap check.* The chip read the wrong
     mip level (answer below), so phase 1's ramp deviated by 1–3 levels
     and each pixel needed the fx-t31 position search: 138538 compare
     slices × 16 = 2.22 M oracle steps for 164 pixels (13.5 k per pixel).
  2. *6.0 us per oracle step on the T23.* `(compare_us − yield_us) /
     (16 × slices)` gives 6.0 us for all five recorded precision phases
     (6368–6371, 6436–6439, 6504–6507, 1429–1432, 4684–4687), e.g.
     1024x768: (78415140 − 58113330) / (16 × 210847). Of that, 32.5
     `__divdi3` calls per step (measured with the test's i386 division
     lowering: 80.7 M calls for 2.49 M steps) came from `sample_bounds`
     dividing 64-bit box offsets by the texture side.
  3. *P_IDLE.* 18.19 s of the 31.7 s were yields to other work (1431).
  The CPU slices are credited by design, so the 20 s non-CPU budget never
  ends this work; only a refusal or a cancellation does. The complete run
  shows the cost to a refusal: 20.0/20.3/21.0 s of CPU per mode, 143.7 s
  for the attempt.
- **The cost model** (`test_savage_cost.py`) covered only the scalar
  reference of the full-size phases (0.7 s here) and never the precision
  oracle, which is what dominated.

### (3) `fullsize ... phase=8 channel_error=3` at 1024x768

- The four full-size phases passed (`phase=fullsize index=1..4 ...
  error=0`, 753–885). `channel_error=3` is the largest colour deviation
  over them, inside `SAVAGE3D_COLOR_ERROR` 3; the complete run qualifies
  the same scenes at all three modes with the same 3.
- `phase=8` is not a full-size phase: it is `failed_phase` left by the
  precision job's draw (`execute` sets 8 before its attachment readback).
- `result=refused error=-4` is the precision interruption: a precision
  error other than -EILSEQ fails the whole full-size gate
  (`savage3d_fullsize_probe`).
- So neither the hardware nor the reference was wrong in that record. The
  reference and hardware hashes always differ; the tolerance comparison is
  the decision.

### (4) `precision_profile` all zero

The profile was drawn *after* the precision gate and only when the gate
had returned 0 or -EILSEQ. At 640x480 the gate never started (-110); at
1024x768 and in the second attempt it was cancelled (-4). In the complete
run it recorded valid=1 at all three modes (5284–5287, 6013–6016,
6235–6238). **Fix:** it now runs first, before the long gate (0.48–0.85 s
of engine and wall time on the T23), so a cancellation can no longer lose
it; two kinds were added (below).

## The root cause of the precision refusal: MAX D LEVEL 15

The complete run's profiles, row 0 red at x = 0,1,2,3,4,5,6,7,8,12,16,…:

| Mode | kind | T23 | GL reference (level 0) | level-2 texel (x·255/63) |
| --- | --- | --- | --- | --- |
| 1024 | perspective | 4,8,12,16,20,24,28,32,36,52,68 | 6.9,10.9,14.8,18.8,22.7,26.6,30.4,34.3,38.1,53.1,67.9 | 4,8,12,16,20,24,28,32,36,52,68 |
| 1024 | affine | 4,4,5,8,8,8,9,12,12,16,20 | 5.4,6.4,7.4,…,21.4 | 4,4,4,8,8,8,8,12,12,16,20 |
| 640 | affine | 4,5,8,8,12,12,13,16,16,24,29 | 5.7,7.3,8.9,… | 4,4,8,8,12,12,12,16,16,24,28 |
| 1024 | centre (magnified) | 119,103,87,71,55,39,23,7,7,71,135 | 120 … 8 at x=8 … 135 at x=16 | — |

- The stage-0 ramp was read from **level 2** (64 texels, four base texels
  per step) wherever its coordinates left [0,1], by point lookup, and from
  level 0 when magnified. The refusal pixels fit it: 1024x768 227:0 red
  0x24 = 36 is the level-2 texel (reference 39.0); a host model of exactly
  this (scalar reference, stage 0's level 0 replaced by its level-2
  texels) refuses at **227:0 with red 0x24**, as the T23 did.
- img31c's "position deviations" (12 for 13..16 at 1:0, 4 for 6..8 at
  0:0) are the same level-2 texels, not a sample position: the fx-t31
  position allowance was built on this misreading.
- **Programming:** CiukiOS wrote `dMax` 15 for every non-mipmapped
  sampler and relied on EML=0. Mesa writes `dMax = lastLevel −
  firstLevel`, and for GL_NEAREST/GL_LINEAR that is 0 (texmem.c
  1267–1271). RE046-B defines MAX D LEVEL as the maximum D level. With 0,
  level 0 is the only level whatever the chip does with EML.
- **Fix:** `state()` writes dMax 0 for non-mipmapped samplers
  (`0x00250040` for the minimum's point-sampled texture instead of
  `0x0025f040`). Games are affected the same way: a minified GL_LINEAR
  texture (lightmaps, UI) sampled a level CiukiOS never meant.
- **Not proven yet:** that dMax 0 alone makes the chip read level 0 under
  minification. The next boot's `kind=affine` at 1024x768 must read
  5,6,7,8,9,10,11,12,13 (±1) at x=0..8 instead of 4,4,5,8,8,8,9,12,12.

## Bounded gate cost (round 1; the position search it measures was removed in Round 2)

| Change | Effect (host, scalar reference as the chip unless noted) |
| --- | --- |
| Position search: the same candidates, nearest the centre/hint first | phases 0–6 at 640x480: 54.8 M → 6.4 M steps; identical outcomes (existential over the same set); the T23 level-2 refusal: 2.49 M → 2.53 M steps at 1024 |
| `precision_scale`: 32-bit box scaling in `sample_bounds` (exact: \|box·side\| < 2^30) | 64-bit division calls 80.7 M → 36.9 k for the T23 refusal (32.5 → 0.015 per step) |
| `PRECISION_PIXEL_STEPS` 2^24 | a runaway guard: a pixel not explained within it is refused with `capped=1`; 2^21 was tried and refused fixture fault 35 at 1024x768 (phase 11, 201:656), which the lead's position allowance accepts |
| `[3d] precision ... steps= max_steps= capped=` | the oracle's work on the next boot |

With dMax 0 and a chip like the fixture model (which the T23 matched in
every full-size phase), the whole 24-phase precision gate at 640x480 costs
955109 steps, at most 174 per pixel (`shader img34`): about 6 s at the old
6.0 us per step, less with the division change.

A per-phase bound was tried and dropped: the fixture chip whose every
sample sits 0.375 px left (fault 35, qualified by the lead's fx-t31
position allowance) needs more than 2^24 steps in precision phase 2
(record index) alone at 640x480, about 100 s at 6.0 us per step, and
858 M steps for its whole 640x480 gate and 2.13 G at 1024x768, with
one pixel needing 2.18 M (hours on the T23). The
position allowance therefore cannot be checked in seconds on a 1 GHz
Pentium III. Its only evidence, img31c's 0.4/0.7 px "position
deviations", is the level-2 read above; retiring it once the next boot
shows level 0 would make the gate both strict and fast. That is the
lead's decision.

## Next blockers, from the same evidence (round 1; mip and D24 resolved in Round 2 below)

- **Mip LOD.** `kind=mip` (TRILINEAR, dBias 10, level-coded texture) read
  56 (level 3) at all 16 points of all three modes. GL LOD is 3.09/2.77/
  2.42 (640/800/1024). Level 3 everywhere requires an offset b with
  0.58 ≤ b < 0.91 and no blending between levels: RE046-B's S4.4 reading
  of dBias 10 (0.625) fits; Mesa's ×32 reading (0.3125) does not (2.73 at
  1024 → level 2). A blending chip would read 67/62/57. The oracle checks
  GL's LOD within ±1/16 octave and GL trilinear, so phases 4–5 and 23 are
  likely to refuse next. Two profile kinds now measure it on row 0 with a
  falling LOD: `mip_persp` (TRILINEAR, perspective W) and `mip_nearest`
  (BILINEAR_MIP). Whether to reprogram dBias or model the programmed bias
  in the reference is a decision for the lead with those records.
  A scratch run of the fixture with that model (level floor(LOD+0.625)
  for both mip filters, no blending; not committed) and dMax 0 passes
  precision phases 1–4 and refuses phase 5 (BILINEAR_MIP) at 320:256 at
  640x480 after 6.36 M steps, the refused pixel taking 1.79 M (under the
  2^21 bound): the next boot is expected to stop there if the mip
  profile's reading holds for BILINEAR_MIP too.
- **D24S8 phase 5** (5310, 6068, 6255: `expected=00119586
  actual=001158df depth_error=15527` at 0:0). The phase's depth plane
  rises 0x700003 over 59 rows, 124407 units per pixel; one eighth of
  that is 15551, the recorded difference within one 16-bit-significand
  step (32). The chip evaluates depth 1/8 pixel above the reference's
  centre because the driver applies Mesa's SUBPIXEL_Y −0.375 against the
  −0.5 centre. The D16 tolerance absorbs it; the exact D24 model does not.
  The reference, not the chip, is off by the bias CiukiOS programs. The
  refusal only moves Quake III's 24/8 request to the accelerated 32/16/0
  format.
- **The attempt is restarted by every mode change** and Quake III picks
  its path at its first frame (`[gl] ... target_unqualified`, 4720,
  5576). A qualification that must finish before the user starts a game
  is only as good as its total time; keeping the result across boots
  (marker store) would remove that race.

## Files

- `src/kernel/drivers/video/s3savage/savage3d.c`: `state()` dMax 0 for
  non-mipmapped samplers; profile before the gate, kinds 4–5;
  `precision_probe` step bounds and statistics.
- `src/kernel/drivers/video/s3savage/savage3d_precision.h`: outward
  candidate order, `precision_scale`, step bounds, `capped`.
- `src/kernel/drivers/video/s3savage/savage3d.h`: statistics fields,
  `SAVAGE3D_PROFILE_KINDS` 6.
- `src/kernel/drivers/video/s3savage/savage3d_owner.c`: `preparing`
  credit; `steps= max_steps= capped=` in the precision record; profile
  kind names.
- Tests: `savage3d_probe2.inc` (golden `0x00250040`),
  `savage3d_sampling.inc` + `savage3d_backend_test.c` (`eml_level`, the
  img34 level model), `savage3d_fullsize.inc` (fault 36, case `img34`),
  `test_render3d.py` (`test_t23_img34_unmipped_level`, owner variant 62),
  `savage3d_owner_test.c` (variant 62), `savage3d_reference_cost.c` +
  `divdi3_cost.c` + `test_savage_cost.py` (precision cost on the T23
  words).

## Test results

- `test_render3d`: 32 tests OK (3646 s); `test_savage_cost`,
  `test_savage_family`, `test_savage_qualification`,
  `test_display_driver_model`, `test_selftest`: 42 OK; `test_libgl`: 5 OK.
- `shader img31` (fx-t31 regressions): PASS with unchanged outcomes.
- Old-code checks (HEAD sources, new fixtures): `probe2` FAIL on the dMax
  golden; `img34` fault 36 refused at phase 1 x=279 with affine
  4,4,8,8; fault 37 profile 0000; owner variant 62 `fullsize_prepare
  error=-110`; `test_savage_cost` 80.7 M divisions for 2.49 M steps.

## Round 2 (lead directive, 2026-11-10): mip LOD, D24 sample point, allowance retired

### Mip phases

- **What CiukiOS writes against Mesa.** For each GL min filter Mesa 7.7
  `savage4_set_filter_mode` (`savagetex.c` 1120–1152) writes NEAREST →
  point, LINEAR → bilinear, NEAREST/LINEAR_MIPMAP_NEAREST → point/bilinear
  with EML, *_MIPMAP_LINEAR → trilinear (11b) with EML; dBias = LodBias·32
  + `SAVAGE4_LOD_OFFSET` 10 (1371–1380, `savagetex.c` 55); dMax = lastLevel
  − firstLevel (1388/1575). `state()` writes the same for every mipmapped
  sampler (dBias 10, now named `SAVAGE3D_MIP_DBIAS`); the only difference
  was dMax for non-mipmapped samplers (round 1).
- **What the chip does with it.** RE046-B p. 190–191: MIPMAP LEVEL BIAS is
  "Constant offset to MIPmap level (S4.4)", so 10 = +0.625 level (Mesa's
  comment reads it as ×32, 0.3125: "an offset of ~0.3"). RE046-B gives no
  LOD formula, rounding rule or blend fraction. The img34 `kind=mip`
  records (5286, 6015, 6237) read 56 = level 3 at every point of all three
  modes, where GL's LOD is 3.09 (640x480), 2.77 (800x600), 2.42 (1024x768):
  only an offset in [0.58, 0.91) with the single level floor(LOD) and no
  blending gives that (0.3125 gives level 2 at 1024x768; GL+0.625 blended
  gives 67/62/57).
- **Fix: the reference models it.** A pixel of a phase with mipmapped
  samplers is explained under GL's rule or, as a whole model (all channels,
  both stages, one witness), under the SuperSavage's: LOD +
  `SAVAGE3D_MIP_LOD_BIAS_Q8` (dBias·16 = 160/256), the single level
  floor(LOD) for BILINEAR_MIP and TRILINEAR, no blend
  (`precision_mip_rule`, `precision_position.savage`). A first version
  merged the two rules' intervals channel by channel; `review4`'s
  joint-trilinear fault (independent UV per level) then passed, so the
  rules are tried separately. The fixture chip models the SuperSavage with
  `sampling_model3d.savage_mip` (fault 36); by default it stays GL's, so
  the GL-conformance fixtures (fixed function, sampled shaders, Quake
  base/lightmap) keep their meaning. BILINEAR_MIP's rule is the trilinear
  measurement's; `kind=mip_nearest` checks it.
- **Regression** (`shader img34`, fault 36 at 640x480, 1024x768 and
  800x600): the profile's mip kind must read 56 at all 16 points (the
  img34 words) and every precision phase qualifies. Round-1 code with the
  same chip refuses at precision phase 5 (BILINEAR_MIP), 320:256 at
  640x480.

### D24S8 phase 5

- **Cause.** No document gives the chip's sample point (RE046-B has
  none). CiukiOS sends Mesa's SUBPIXEL_X −0.5 and SUBPIXEL_Y −0.375
  (`savagecontext.h` 318–319, `savageCalcViewport` `savagestate.c`
  696–698), so the chip samples 1/8 pixel above the centre the reference
  uses (fx-t30 found the same at an edge tie). Phase 5's plane rises
  0x700003 over 59 rows: 124407 per row, one eighth 15551; recorded
  15527 (00119586 against 001158df), the rest the 16-bit-significand
  truncation.
- **Fix: the comparison models it.** `attachment_probe` derives each
  triangle's depth change over 1/8 row (`depth24_shift`, min/max), and the
  D24 check accepts the reference word at the centre or at that point,
  with the unchanged truncation model. D16 and colours keep their
  tolerances; the stencil byte and the clear stay exact.
- **Regression** (`shader img34-d24`, attachment fault 10: the fixture
  chip at the T23's sample point with 16 significant Z bits): round-1 code
  refuses at 0:0 with expected 00119586 actual 00115900 depth_error 15494
  (the T23: 00119586/001158df/15527); now qualified, depth_error 15551.

### Position allowance retired (lead decision)

The fx-t31 position search (tier 2 of `precision_pixel_controlled`, its
hint and `PRECISION_POSITION_*`) is removed; the gate checks the exact
pixel centre with the 2^24 per-pixel guard. Fixture faults 30, 34 and 35
are refused at precision phase 1 at 0:0, 1:0 and 0:0 (as b460443b3 did),
each after about 11 k oracle steps (≈66 ms at the T23's 6.0 µs/step; under
the allowance a refusal cost 0.9–1.3 M and fault 35's accepted gate 858 M
at 640x480). The level-2 cost model now refuses at 0:0 with ff040d00,
img31c's 1024x768 word, after 10965 steps.

### Round-2 results

`test_render3d` 32 OK, the savage group 42 OK, `test_libgl` 5 OK, `shader
img31` and `shader img34` PASS. A chip with the T23's dMax-fixed sampling,
mip rule and 1/8-pixel depth point qualifies all 24 precision phases in
0.96 M, 2.41 M and 1.50 M oracle steps at 640x480, 1024x768 and 800x600.
The SuperSavage rule is tried first: GL first cost about 1000 steps per mip
pixel (244 M at 1024x768).
