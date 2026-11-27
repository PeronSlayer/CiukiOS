# Direct3D with legacy texture environments

The fx-d3dcaps directive permits a hardware-only fixed function path for GL
drivers without texture-env-combine. The complete upstream drivers remain the
authority; no combine extension or software combiner is added.

Primary sources checked before implementation:

- [Wine 9 adapter selection](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/adapter_gl.c),
  [state handlers and fragment caps](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/state.c),
  [context initialization](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/context_gl.c),
  [format handling](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/utils.c).
  This release has no `ffp_gl.c`: its fixed function fragment implementation is
  in `state.c`. It unconditionally issues combine parameters even without the
  corresponding extension and unconditionally advertises scaled modulation
  and signed addition. Extend that existing path, retaining all other backends.
- [Official Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/):
  `savage/savagetex.c`, `sis/sis_texstate.c`, `r128/r128_texstate.c`, and each
  driver's context/extension tables. Savage4 and later and Rage 128 expose
  texture-env-add; SiS 300 does not. All three expose legacy modulation,
  replacement and decal. Their upstream implementations already program
  these modes. Keep their source and extension tables intact.
- [Khronos texture-env-add](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_texture_env_add.txt)
  specifies coupled RGB/alpha results: RGBA ADD multiplies alpha, it does not
  add it. REPLACE preserves input alpha for RGB textures, but replaces it for
  RGBA textures. DECAL preserves input alpha. A capability bit alone cannot
  promise every color/alpha pairing.
- [Microsoft D3D driver validation contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/nc-d3dhal-lpd3dhal_validatetexturestagestatecb)
  requires checking operations and arguments together. Reject unrepresentable
  pairs with the specific unsupported color/alpha operation/argument HRESULT,
  excessive stages with TOOMANYOPERATIONS, and return one pass only for a
  setup executed in one pass. Applications choose any multipass rendering.
- [Microsoft ValidateDevice](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-validatedevice)
  likewise makes validation depend on current textures, states and arguments.
  Validation must perform no GL commands, uploads or display acquisition.

The upstream [DRI SiS status](https://dri.freedesktop.org/wiki/SiS/) explicitly
supports 300/305, 540 and 630/730 and excludes 315/Xabre. The retained SiS
Mesa/DRM path is for that 300 engine. The repository already keeps SiS 315 on
its separate software-family admission path. A 300 model is not evidence for
315. Similarly, [DRI Savage status](https://dri.freedesktop.org/wiki/S3Savage/)
distinguishes Savage3D/MX/IX from the Savage4-based two-unit chips and excludes
Savage2000. The measured fixture is SuperSavage, not every Savage chip.
No primary Windows 98 driver-specific numeric caps dump
has been established for these families; do not label inferred Mesa-backed
caps as measured original Windows driver caps. The private Resource Kit
chapter `wrkc12_1.htm` describes Direct3D hardware rendering, but supplies no
per-chip texture operation table.

Implementation decision: use the queried GL texture unit count and ADD
extension, map only exact legacy equations, and validate RGB/alpha coupling,
input sources, modifiers and result destinations. Stage zero CURRENT aliases
DIFFUSE; later stages can use CURRENT but cannot reintroduce DIFFUSE. Include
Wine's original color-key alpha fixup in the coupled-equation check: a keyed
RGB upload has effective alpha even though its source format has none. A
color/alpha pairing which cannot preserve that key is rejected.
Keep the full combine path on Matrox, i810 and VIA unchanged. Missing combine
operations remain unavailable. Restrict Savage framebuffer blend caps to
the factors its original `savagestate.c` implements; SiS/Rage 128 keep the
standard factors their original driver handlers implement. Preserve display
leases, read-only probing, command verification and quarantine.

| Driver path | Texture operations available to D3D | Stages / textures |
| --- | --- | --- |
| Savage4-derived (including SuperSavage) | DISABLE, SELECTARG1/2, MODULATE, BLENDTEXTUREALPHA, ADD | Queried GL limit, normally 2 / 2 |
| Savage3D/MX/IX | Same without ADD | Queried GL limit, 1 / 1 |
| SiS 300 | DISABLE, SELECTARG1/2, MODULATE, BLENDTEXTUREALPHA | 2 / 2 |
| Rage 128 | DISABLE, SELECTARG1/2, MODULATE, BLENDTEXTUREALPHA, ADD | 2 / 2 |
| SiS 315 | No retained upstream DRI path | Unavailable |

These bits describe the operations, while ValidateDevice checks whether the
specified arguments and paired alpha operation fit a legacy GL equation.
RGBA REPLACE requires texture alpha; RGB REPLACE preserves input alpha.
MODULATE and ADD multiply RGBA alpha and preserve RGB input alpha. DECAL
preserves input alpha. Complement, alpha replication, TFACTOR/CONSTANT/TEMP,
and later-stage DIFFUSE require unavailable combiners and are rejected. RGB
alpha modulation is equivalent to preserving input alpha, because its texture
alpha is one. The runtime does not implement additional passes.

The exact measured D3D7/8/9 masks, test commands and incomplete LeakSanitizer
results are recorded in `build/codex/fx-d3dcaps-report.md`.
