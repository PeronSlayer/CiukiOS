# fx-t34-3d round 3: the precision gate's reference must match the T23's measured texture sampling

- **Written:** 2026-11-10 10:35 by the lead. **Base:** `wt/beta-img34it` at `49b5d935c` or later
  (worktree `../CiukiOS-wt-fx-t34-3d-r3`). Rounds 1-2: `docs/validation/fx-t34-3d.md`,
  `docs/design/savage-3d-architecture.md` §10.
- **T23 result (2026-11-10 10:31, identity `f2304bfa`):** the boot contention fix works: the minimum
  was deferred, then qualified in 62 ms, and `probe result=qualified` (pixel, depth, copy, guards). The
  precision gate refuses in **phase 1** in every mode:
  - 640x480: `error=-84 phase=1 x=1 y=0 actual=ff0c0d00 steps=10967 max_steps=10965`;
  - 800x600: `phase=1 x=0 y=0 actual=ff050d00`;
  - 1024x768: `error=-110 phase=0` (timeout), but its profiles were recorded.
  Quake III therefore stays on the software path.
- **Measured profiles** (red channel along row 0, x=0,1,2,3,4,5,6,7,8,12,16,32,64,128,256,last):
  `build/lead-scratch/t23-3d/boot16-f2304bfa-precision.txt` (the main tree, read-only): `perspective`,
  `affine`, `mip`, `centre`, `mip_persp` and `mip_nearest` for 640x480, 800x600 and 1024x768.
  - The round-2 prediction for 1024 affine was "5,6,7,8,…"; the measurement is
    "4,4,5,8,8,8,9,12,12,16,20,36,69,134,4,4".
  - `mip_nearest` equals `mip_persp` in every mode, which settles round 2's open bilinear-mip question.

## What to do

1. Derive the chip's affine and perspective texture-coordinate rule from the measured profiles:
   - sub-texel precision, the rounding of S/T, the sample offset (SUBPIXEL_Y −0.375 already known for
     depth), and the bilinear weight quantisation;
   - use RE046-B (Savage4/IX register reference), Mesa 7.7 savage driver and the Utah-GLX savage notes
     as sources; record them.
   Fit every profile of all three modes with one model; report residuals per point.
2. Put that rule into the gate's reference as the chip's model (tried first), keeping the GL rule as the
   alternative, as round 2 did for mip. Explain why the per-pixel step guard fired at 10965 steps: the
   search did not converge. Fix the search so a refused pixel costs a bounded number of steps and an
   accepted one converges.
3. Add regression fixtures built from these exact T23 words and profiles. They must fail on round 2's
   code and qualify on the new code, together with the existing img31/img34 fixtures and every
   `test_render3d` / savage group test.
4. The 1024x768 gate timed out (-110) in phase 0. Check whether the reference cost at 1024x768 fits the
   budget on the T23 (6.0 µs per step) after the fix; if not, bound it as rounds 1-2 did.
5. Host tests only; no QEMU, no image builds, no commits, no helper agents. Report
   `build/codex/fx-t34-3d-r3.md`: the fitted rule with residuals, the sources, the changes, the tests, and
   the exact log lines the next T23 boot should print.
