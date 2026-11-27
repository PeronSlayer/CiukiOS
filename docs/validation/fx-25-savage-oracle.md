# fx-img25-a: independent SuperSavage physical-readback oracle

Research checked on 2026-11-05 (`date -Is` run before writing). Scope:
`savage-oracle` only; the supplied directive has 12 lines, with no separate
amendments or lead notes. The supplied patch and independent analysis were
read completely. COPY programming is already integrated through EXA-style
register loads and is outside this change.

## Sources and decision before implementation

- [Mesa 7.7 source release](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  `src/mesa/drivers/dri/savage/savagetex.c:70-92,138-164,921-925`:
  `tileInfo_pro[4]` describes 32x16 tiles with four by two 8x8 subtiles;
  `tileInfo_pro[2]` describes 64x16 tiles with eight by two 8x8 subtiles.
  Upload walks subtile rows, then columns, then pixels within each subtile.
  The chipset branch selects this table after Savage4. Web attempts to
  retrieve the release and raw mirrors failed; inspected the retained
  versioned upstream source in the integration checkout's
  `build/downloads/f7-sources/mesa-7.7/Mesa-7.7/` read-only.
- [X.Org Savage acceleration source](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_accel.c),
  `GetTileAperturePitch`, `SavageSetGBD`, `SavageSetGBD_PM`: SuperSavage
  uses the PM path and destination tiling; the alias pitch is 8192/4096
  bytes for 32/16 bpp, distinct from the physical stride rounded to 128
  bytes. Retrieved online and checked against retained X.Org 2.3.9 source.
- Lead-supplied independent analysis,
  `/home/peronslayer/Desktop/CiukiOS/build/codex/fx-claude-savage-validation.md`,
  section “The physical diagnostic formula”: the img23 old physical
  offsets `1040/e40/3030` address `(0,18)/(48,10)/(4,49)` under the 8x8
  layout. The first and third points lie outside the triangle; the second
  samples the same texel as `(48,12)`. This explains the observed zero,
  color, zero readings independently of the incorrect row-linear model.

Decision: apply only the patch's physical sample addressing and destination
host-model correction. Use the fixed 64x64 ARGB probe's two 2 KiB tiles per
row and 8x8 subtiles. Keep the CPU aperture addressing and all existing
completion, deadline, restoration and admission behavior.

Correction to the supplied patch's comment: `tileInfo_s3d_s4[4]` actually
has eight by two **4x8** subtiles. The 8x8 reference is `tileInfo_pro[4]`.
Mesa documents texture storage; matching destination storage is an inference
supported by the lead's physical readings, not a new claim of a SuperSavage
destination specification.

## Verification design

Pin literal destination offsets at the four probe points, old-address
aliases and 8/16/32/64-pixel boundaries. Also enumerate physical tile,
subtile and pixel order for 16/32-bit surfaces at two pitches; this avoids
using the production address expression as the expected value. Existing
probe tests compare physical and aperture samples at all four stages.
Check that the old production formula fails with the corrected host model,
and the old host model fails the literal/traversal checks.

## Results

All host checks ran sequentially with `nice -n 19`.

| Command | Result |
| --- | --- |
| `nice -n 19 python3 -B tests/host/test_render3d.py RenderTests.test_t23_probe_command_golden` | PASS, 1 test, 5.680 s. Includes 25 literal destination offsets and 36,864 offsets traversed in physical storage order. |
| `nice -n 19 python3 -B tests/host/test_render3d.py` | PASS, all 27 tests, 1252.452 s, default UBSan; full-size, optional formats, fault containment, shaders, owner/transport and i686 production-object checks. |
| Temporary source copies compiled through `RenderTests.build_run`, then run with `probe2` (exact command in report) | Both old-formula controls rejected with expected exit 1: four physical/aperture mismatches for the old production expression; literal/traversal assertion failures for the old host model. |
| `nice -n 19 env CIUKI_DISPLAY_ASAN=1 python3 -B tests/host/test_render3d.py RenderTests.test_t23_probe_command_golden` | Assertions passed, then LeakSanitizer failed at shutdown because required process inspection is unavailable in the sandbox. Exit 1, not an ASan/LSan pass; leak detection was kept enabled. |
| `git diff --check` | PASS. |

Exact commands, including mutation reproduction and log destinations, are
recorded in `build/codex/fx-25-savage-oracle-report.md`. No public ABI or SDK
header changed and no code was vendored. No decisions remain for this item.
Physical hardware confirmation remains with the lead, tied to the integrated
image SHA-256; optional ASan/LSan verification needs a compatible environment.
