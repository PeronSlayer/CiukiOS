# fx-hldecal: Half-Life's decals flicker on the Savage

Directive `docs/directives/fx-hldecal.md` (2026-12-06 15:28). Host evidence
only: no QEMU run, no image built, no trial yet. Report with exact commands:
`build/codex/hldecal-report.md` (lane worktree).

## Cause (proven on the host)

Mesa 7.11.2's Savage driver drops the constant term of `glPolygonOffset`.
Half-Life 1.0 relies on that term to lift a decal off its wall. Without it the
decal is drawn at the wall's own depth and fights it in every frame.

- **What hw.dll does** (retail 1998 hw.dll, SHA-256 `7a62c4a6...00fb1da`,
  disassembled in the lane's scratch only). The decal pass at `0x100863d0`
  (also `0x100866c0`) does `glEnable(GL_BLEND)`, `glEnable(GL_ALPHA_TEST)`,
  `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)` and `glDepthMask(0)`.
  Then, if `gl_polyoffset` is not 0, it enables `GL_POLYGON_OFFSET_FILL` and
  calls `glPolygonOffset(1, u)`. `u` is `+gl_polyoffset` when `gl_ztrick` is
  on and `gldepthmin >= 0.5`, `-gl_polyoffset` otherwise. Each decal is one
  `GL_POLYGON`.
  - The cvar defaults in that hw.dll are `gl_polyoffset "4"` (archived) and
    `gl_ztrick "1"`.
  - R_Clear (`0x1002f750`, the GLQuake code) alternates
    `glDepthRange(0,0.49999)` with `GL_LEQUAL` and `glDepthRange(1,0.5)` with
    `GL_GEQUAL`.
  - After GL_Init, hw.dll execs `hw/opengl.cfg`, then a vendor file chosen
    from GL_VENDOR/GL_RENDERER (3Dfx, NVIDIA RIVA 128/TNT, PowerVR PCX2/SG,
    V2200, 3Dlabs, Matrox G200, Viper V550).
  - pak0.pak sets `gl_polyoffset` to 4 for 3dfx and PowerVR, 25 for 3Dlabs
    and 0.1 for NVIDIA. Valve tuned the constant per Windows driver, so each
    driver scaled it differently.
  - Mesa Savage reports `S3 Graphics Inc.` / `Mesa DRI SuperSavage` and
    matches no vendor. The install has no `hw/opengl.cfg`, so the defaults
    apply.
- **GL 1.1** (https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf):
  - Section 3.5.5 defines the offset as `o = m*factor + r*units`, where `r`
    is "the smallest difference in window coordinate z values that is
    guaranteed to remain distinct ... in the depth buffer".
  - Appendix C.2 says the bias "is specified in units of depth buffer
    resolution, rather than in the [0,1] depth range".
- **Mesa 7.11.2.**
  - `tnl_dd/t_dd_tritmp.h:226-242` computes
    `(units*DEPTH_SCALE + slope*factor/_MRD) * _MRD`.
  - `main/framebuffer.c:75` sets `_MRD = 1/DepthMaxF`.
  - Savage defines `DEPTH_SCALE` as `imesa->depth_scale`
    (`savagetris.c:396`), which is `1/0xffff` at Z16 and `1/0xffffff` at Z24
    (`savage_xmesa.c:447`). Its vertex Z is already in [0,1]
    (`savagestate.c:709`). Each unit therefore moves the decal by
    `1/DepthMax` of a depth step instead of one step.
  - Upstream history:
    - Until 2007 `_MRD` was 1.0, which made Savage's units term one step
      (Felix Kuehling 2005,
      https://gitlab.freedesktop.org/mesa/mesa/-/commit/3b50f004333a922a259a4f733395c27002965ded).
    - Brian Paul's commit b755a2d9 (2007-07-11, "Properly compute _MRD
      field",
      https://gitlab.freedesktop.org/mesa/mesa/-/commit/b755a2d9de5b7977c410a904a8adb7c07c88f82a)
      made `_MRD = 1/DepthMaxF`.
    - Commit 0c1e96e6 (Haihao Xiang 2008-07-04, bug #12061,
      https://gitlab.freedesktop.org/mesa/mesa/-/commit/0c1e96e6d38c0acfd3fe6b4116f2a67f5bf62136)
      compensated only the slope term.
    - Savage, r128, mga, sis, i810 and unichrome all use a `1/DepthMax`
      `DEPTH_SCALE`. Radeon, r200 and tdfx use 1.0.
- **Depth buffer.** Upstream ties the Z depth to the colour depth.
  - xf86-video-savage `savage_dri.c` sets `zpp = cpp` and
    `init.depth_bpp = bitsPerPixel`.
  - Mesa `savage_xmesa.c:995` offers 16-bit depth for 2-byte colour.
  - The 16 bpp trial mode therefore has Z16, our format 2.
  - Z24 does not help: the defect is the same at Z24 (measured below).

## Measurement

`tests/host/mesa_hldecal.inc`, run by `tests/host/test_mesa_wgl.py`. HL's
pixel format request and decal pass go through the production WGL bridge,
Mesa Savage and the DRM verifier. Z is read from the Savage vertex packets
(depth steps toward the viewer):

| Case | Z16 (16 bpp) | Z24 (32 bpp) | GL 1.1, r = 1 step |
| --- | --- | --- | --- |
| facing wall, every gl_ztrick frame and gl_ztrick 0 | +0.000 | +0.000 | +4 |
| wall slope 0.5, ztrick LEQUAL half | -1.280 | -327.674 | 4 - m |
| wall slope 0.5, ztrick GEQUAL half | +1.282 | +328.224 | 4 + m |
| facing wall, `gl_polyoffset` 262140 / 67108860 | +4.000 | +4.000 | |

With the one-line proposal below (scratch build, not in the tree) the facing
wall gives +4.000 in every frame at both depths, and the whole WGL fixture
passes.

## Proposal (owner decision; not applied)

In `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetris.c:396`,
change `#define DEPTH_SCALE imesa->depth_scale` to `#define DEPTH_SCALE 1.0`.
This is what radeon, r200 and tdfx do, and it is Savage's own pre-2007
behaviour. It gives `r` = one depth step, as GL 1.1 C.2 requires.
`DEPTH_SCALE` is used only by the polygon-offset code of `t_dd_tritmp.h`.

This deviates from the Mesa 7.11.2 release, which was the last one with
Savage. It would be a listed patch like `CORE-PATCHES.md`.

Effect: HL decals on walls facing the viewer stand 4 steps in front of their
wall in every frame. On sloped walls hw.dll's own `factor = +1` still pushes
the decal back by `m` in the `GL_LEQUAL` half. Where `m` is above 4 steps per
pixel, the decal hides in alternate frames with `gl_ztrick 1`, or stays
hidden with `gl_ztrick 0`. That is the game's own call.

The same `1/DepthMax` `DEPTH_SCALE` is in r128, which is built in
`sdk/mesa/build.py` FAMILIES. It is also in mga, sis, i810 and unichrome, which
are in the tree.

## Trial checks (console, no new image)

- `gl_polyoffset 2`, `4` or `8`: no visible change is expected. Each is far
  below one depth step: `8/65535^2`.
- `gl_polyoffset 262140` at 16 bpp, or `67108860` at 32 bpp, makes upstream
  Mesa's units term 4 steps. The Training arrows and signs on walls that face
  the player should stop flashing.
- `gl_ztrick 0` in addition stops the per-frame alternation on sloped
  surfaces.
- Set `gl_polyoffset 4` again afterwards: the cvar is archived in
  `config.cfg`.
