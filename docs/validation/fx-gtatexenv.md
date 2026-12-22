# GTA III alpha sprites on the legacy texture environment (fx-gtatexenv)

## Trial evidence

On upd14m (T23, Savage IX, boot 206) GTA III's main menu ran at 108-112
frames per second with no failed texture creation. The only legacy
texture-environment rejection of the run was:

`[win32] texenv pid=18 class=warn stage=0 color=4:2:0 alpha=2:2:0 format=75 has_alpha=1 key=0 blend=1 test=1 rt_alpha=0 hr=8876081b`

Stage 0 has COLOROP MODULATE (TEXTURE, DIFFUSE) and ALPHAOP SELECTARG1
(TEXTURE), on an alpha texture with alpha blending and alpha test. The
result is D3DERR_UNSUPPORTEDALPHAOPERATION. On upd14l the menu showed
white rectangles over correct background art.

## Cause

`legacy_texenv_mode` in `third_party/wine9-d3d/ciuki-platform.patch`
(`dlls/wined3d/state.c`) maps the colour equation to GL_MODULATE. No legacy
environment has the texture's alpha alone, so the pair is rejected. Before
this change `wined3d_apply_legacy_texenv` then disabled `GL_TEXTURE_2D` for
the stage. The sprite was drawn in its diffuse colour, which is white.
ValidateDevice reporting the pair is correct. Dropping the texture on the
draw path was the defect.

The host fixture reproduces the trial tuple (with fx-gtaload's D3DFORMAT
field, `15`, in place of the trial build's wined3d format id `75`:
`d3d-texenv 0:4:2:0:2:2:0:15:1:0:1:1:0:8876081b`, `GL_TEXTURE_2D=0`).
It does so on the Savage, SiS 300, Rage 128 and Intel740 boundaries, through
Direct3D 7, 8 and 9 (`tests/host/win32/d3d9/scene.c` frame 8).

## Sources

* Direct3D 5 `D3DTEXTUREBLEND`
  ([DirectX 5 SDK reference](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/d3dimref_7fs4.htm)).
  D3DTBLEND_MODULATE is `cPix = cSrc * cTex`, `aPix = aTex`: texture alpha
  replaces the vertex alpha. D3DTBLEND_MODULATEALPHA is `aPix = aSrc * aTex`.
* Wine 9.0 `dlls/ddraw/device.c` lines 2697-2722 (`fixup_texture_alpha_op`)
  and 2798-2813 maps D3DTBLEND_MODULATE on an alpha texture to MODULATE
  (TEXTURE, CURRENT) colour and SELECTARG1 (TEXTURE) alpha. That is the trial's
  pair, the Direct3D 5 legacy blend RenderWare's alpha sprites use.
* Mesa 7.11.2 `src/mesa/drivers/dri/savage/savage_3d_reg.h` lines 348-355
  names the Savage3D-series texture blend modes after those Direct3D modes:
  `SAVAGETBC_DECAL_S3D` 0, `SAVAGETBC_MODULATE_S3D` 1,
  `SAVAGETBC_DECALALPHA_S3D` 2, `SAVAGETBC_MODULATEALPHA_S3D` 3 and
  `SAVAGETBC_COPY_S3D` 6. The hardware has the exact pair as MODULATE_S3D,
  which is how the Windows 98 driver could draw it.
* Mesa 7.11.2 `savagetex.c` lines 1792-1799 selects the Savage3D path below
  `S3_SAVAGE4`. Lines 1647-1648 program GL_MODULATE as
  `SAVAGETBC_MODULATEALPHA_S3D`. GL 1.x has no environment for MODULATE_S3D.
  For RGB/RGBA textures Mesa never selects it (its only use is GL_REPLACE on
  GL_ALPHA, lines 1629-1630, marked FIXME).
* Linux v6.1.100 `drivers/gpu/drm/savage/savage_drv.h` line 116
  (`S3_SAVAGE3D_SERIES` includes `S3_SAVAGE_MX`, line 103, the MX/IX family)
  and lines 333-341. On Savage3D/MX/IX, DrawCtrl's global fields are only the
  cull mode and the alpha test (`SAVAGE_DRAWCTRL_S3D_GLOBAL`). The
  `savage_state.c` verifier (lines 135-163, `savage_verify_state_s3d`)
  checks the register range, the scissor and the texture address. It does
  not restrict the DrawCtrl texture blend field the client's driver chooses.
* Wine 9.0 upstream on a GL without texture_env_combine:
  `dlls/wined3d/context_gl.c` lines 2230-2231 issues
  `GL_TEXTURE_ENV_MODE = GL_COMBINE_EXT`. That call fails there and leaves
  GL's default GL_MODULATE. Lines 3749-3787
  (`context_update_fixed_function_usage_map`) mark a stage used when its
  colour or alpha equation reads the texture. `dlls/wined3d/state.c` lines
  3060-3120 (`tex_colorop`) enables the texture for a used stage and disables
  only stages at or above the first disabled one. The combine calls of
  `set_tex_op` (line 2009 on) fail, so the unit keeps the texture with
  GL_MODULATE. Upstream never draws a sampled stage without its texture.

## Decision

* ValidateDevice and the caps are unchanged (fx-d3dcaps):
  `wined3d_ffp_legacy_texenv_mode` still reports every inexact pair.
* The draw path uses `wined3d_ffp_legacy_texenv_draw`. An accepted pair
  draws the validator's environment. A rejected pair keeps its texture
  whenever its colour or alpha equation reads it (upstream's usage rule,
  context_gl.c `context_update_fixed_function_usage_map`, except that an
  equation whose operation is DISABLE reads nothing; upstream marks such a
  stage used through its default ALPHAARG1 = TEXTURE).
  It uses the environment nearest the colour equation: GL_REPLACE for
  SELECTARGn (TEXTURE), GL_MODULATE for MODULATE, GL_ADD for ADD with
  texture_env_add (GL_MODULATE without it), GL_DECAL for BLENDTEXTUREALPHA
  on RGB/RGBA/S3TC textures (GL_MODULATE on other formats, where GL 1.x
  leaves DECAL undefined), and GL_MODULATE for every other colour operation.
  A pair whose alpha equation alone reads the texture draws GL_MODULATE.
  The texture is disabled only when neither equation reads it, or when none
  is bound. The choice uses the application's stage states; a stage-0
  colour-keyed RGB texture whose colour does not read the texture and whose
  own alpha does not either draws untextured, as before (the key cut-out is
  not applied).
* For the trial pair GL_MODULATE is exact whenever the diffuse alpha is 1.
  With a fading vertex alpha it multiplies the texture alpha by it, where
  Direct3D would ignore it.
* The deduplicated rejection record gains the applied environment as a 15th
  word. The kernel prints `applied=<GLenum>` and accepts only 0, GL_ADD,
  GL_REPLACE, GL_MODULATE and GL_DECAL (`src/kernel/proc/win32/diagnostics.c`).
  The tester-log schema is regenerated (`apps/hwreport/log_schema.inc`).
  The longest possible line is 202 bytes, within the 254-byte record limit.

## Host evidence

* Scene frame 8 of `tests/host/win32/d3d9/scene.c` sets the trial stage on an
  A8R8G8B8 texture with alpha blending and alpha test. Before the fix it
  failed in 12 of 12 runs (Savage, SiS 300, Rage 128, Intel740, each through
  Direct3D 7, 8 and 9) with `GL_TEXTURE_2D=0` and the trial's record. After
  the fix all 12 read back `GL_TEXTURE_2D=1`, `GL_TEXTURE_ENV_MODE=GL_MODULATE`
  and the record `...:8876081b:00002100`. ValidateDevice still returns
  D3DERR_UNSUPPORTEDALPHAOPERATION. Same result under ASan/LSan (Savage,
  Intel740) and UBSan (Savage).
* `legacy_texenv.inc` enumerates 5,070,000 stage states: the validator is
  unchanged for every one, and the 4,866,290 rejected pairs draw disabled
  740,128, GL_REPLACE 153,880, GL_MODULATE 3,827,492, GL_DECAL 82,680 and
  GL_ADD 62,110 (all disabled before).
* Wine 9 PEs: two identical builds; only wined3d.dll changes
  (`ad1a7acb561a089a826a9166ef37b9cb5141e93ea585a3e1b49ba0bea4073e27`).
  On the H1 adapter the Wine 9 conformance units give the same outcomes and
  failure lines with the base and the new wined3d.dll.

## What the next trial must show

No `[win32] texenv` record with `applied=0` for a texture the colour
equation reads. The trial pair must appear as
`... hr=8876081b applied=2100`. The menu must have no white rectangles.
Hands, pistols and props in the first cutscene must be textured.
