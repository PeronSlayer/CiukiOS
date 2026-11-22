# Direct3D through WineD3D on the S3 SuperSavage, open to every Direct3D client (fx-d3dsav)

Beta item 11 (owner decision 2026-11-05: Direct3D through WineD3D is in the
beta). Directive `docs/directives/fx-d3dsav.md`, round 1, 2026-11-22. This
record states what the hardware and the original Windows driver do, what the
retained upstream code does, and the resulting decisions. Evidence and exact
commands: `build/codex/fx-d3dsav-report.md`.

## 1. Texture-stage operations on Savage

### What the original Windows driver reports

The driver pack holds the S3 Graphics SuperSavage/IXC driver for Windows
2000/XP (`SSAV1014.INF`, `DriverVer=01/23/2003, 06.13.10.1290`;
`third_party/Ultimate Windows Driver Pack .../Driver/D/A0400/S3SSAV.DLL`,
SHA-256 `2f3afdef94a84fb13c143f0ea0688705e027056c45d4fe2ac626b3337c5be4c2`, and
the `A0500` build `99dbb807...e55f7`). No Windows 98 SuperSavage driver is in
the pack. Its display driver holds a static DirectX 7
`D3DHAL_D3DEXTENDEDCAPS` record (dwSize 116, at file offset `0x53208`;
`0x51370` in the A0500 build), read field by field with the DirectX 7 DDK
`d3dhal.h` layout:

| Field | Value |
| --- | --- |
| Texture size | 1x1 .. 2048x2048, repeat 2048, aspect 1, no anisotropy |
| Guard band | -2048 .. 2048 |
| StencilCaps | `0xff` |
| **dwTextureOpCaps** | **`0x001effff`** |
| wMaxTextureBlendStages / wMaxSimultaneousTextures | 2 / 2 |
| Active lights, user clip planes, vertex blend | 0 (no hardware T&L) |

`0x001effff` is DISABLE, SELECTARG1, SELECTARG2, MODULATE, MODULATE2X,
MODULATE4X, ADD, ADDSIGNED, ADDSIGNED2X, SUBTRACT, ADDSMOOTH,
BLENDDIFFUSEALPHA, BLENDTEXTUREALPHA, BLENDFACTORALPHA, BLENDTEXTUREALPHAPM,
BLENDCURRENTALPHA and the four MODULATExxx_ADDxxx operations; not PREMODULATE,
BUMPENVMAP, BUMPENVMAPLUMINANCE or DOTPRODUCT3. The hardware therefore has a
general two-stage combiner (Savage4 `TexBlendCtrl`, fields `colorArg1Sel`,
`colorArg2Sel`, `colorInvAlphaEn`, `LeftShiftVal` ... in Mesa's
`savage_3d_reg.h`).

### What the retained upstream driver exposes

Mesa 7.11.2 `savage` (the last release with the driver; DRI1 drivers were
removed afterwards) handles `GL_REPLACE`, `GL_MODULATE`, `GL_DECAL`,
`GL_BLEND` and `GL_ADD` (`savagetex.c`, fixed `TBC_*` words from
`savage_bci.h`) and advertises `GL_ARB_multitexture`,
`GL_EXT_texture_lod_bias`, `GL_EXT_secondary_color`, `GL_EXT_stencil_wrap`, and
on Savage4-class chips `GL_ARB_texture_env_add` and
`GL_ARB_texture_mirrored_repeat` (`savage_xmesa.c` `card_extensions`,
`s4_extensions`). Its `GL_COMBINE_ARB` case calls `__HWParseTexEnvCombine`,
which `savagetex.h` defines as an empty macro, and no combine extension is
advertised. The combiner programming behind the Windows caps is not in the
upstream driver, the Linux savage DRM (a verifier) or the X.Org DDX (2D).

fx-d3dcaps (merged, `b009770f3`) already maps Wine 9's fixed-function
pipeline onto those GL 1.1/ADD environments and reports exactly what they
can do: TextureOpCaps `0x0000104f` (DISABLE, SELECTARG1, SELECTARG2, MODULATE,
ADD, BLENDTEXTUREALPHA), two stages, two textures, and ValidateDevice refusing
everything else. The fx-d3d round 5 failures (21/28 GL errors on stage-0
MODULATE, stage-1 MODULATE and SRCALPHA blending) are gone; this round
re-measured them on the current tree (report, baseline log).

| Operation used by 1998-2001 games | CiukiOS Savage | How |
| --- | --- | --- |
| MODULATE, SELECTARG1/2, ADD, BLENDTEXTUREALPHA | rendered, 0 GL errors | GL_MODULATE / GL_REPLACE / pass-through / GL_ADD / GL_DECAL |
| Two-stage MODULATE (lightmaps) | rendered | second unit, CURRENT argument |
| Alpha blending | rendered | glBlendFunc; SRCCOLOR, INVSRCCOLOR, SRCALPHASAT, DESTCOLOR, INVDESTCOLOR not offered (Savage register handler) |
| Alpha test, fog (vertex and table), specular | rendered | fixed-function state; specular through `GL_EXT_secondary_color` |
| MODULATE2X/4X, ADDSIGNED, SUBTRACT, BLENDDIFFUSEALPHA, ... | **reported unsupported** | absent from TextureOpCaps; ValidateDevice D3DERR_UNSUPPORTEDCOLOROPERATION |

**Decision needed (lead/owner).** Exposing the Windows driver's full
`0x001effff` needs a Savage4 combiner implementation in Mesa's savage
driver (`__HWParseTexEnvCombine` and `GL_ARB_texture_env_combine`). No
upstream or vendor source programs those register fields; writing it would be
new register programming derived from field names, which the driver method
(AGENTS.md, owner 2026-11-10/11-14) excludes. Until a source exists, games
that need MODULATE2X and friends see them unsupported through the caps, as
the directive permits, rather than through GL errors. History check: only the
7.11.2 release content was verified here (the combine hook is an empty macro
there); the per-file upstream log (Mesa cgit and the git.bitwiz.org.uk mirror)
could not be read on 2026-11-22, and the separate `~libv/mesa-dri-savage`
tree on cgit.freedesktop.org was not examined. Both remain to be read before
any combiner work.

## 2. S3TC / DXTn

Savage4-class chips decode S3TC in hardware. Mesa 7.11.2 already contains
the path: `savagetex.c` maps `GL_COMPRESSED_RGB(A)_S3TC_DXT1/3/5_EXT` to
`TFT_S3TC4Bit`, `TFT_S3TC4A4Bit`, `TFT_S3TC4CA4Bit` with the DXT tile tables,
and `savage_xmesa.c` enables `GL_S3_s3tc` plus, on Savage4-class chips,
`GL_EXT_texture_compression_s3tc` when `ctx->Mesa_DXTn` is set.
`ctx->Mesa_DXTn` is set by `main/texcompress_s3tc.c` when it finds the
libtxc_dxtn library (software compression for uncompressed uploads and
decompression for software paths). The CiukiOS build compiled Mesa with
`USE_EXTERNAL_DXTN_LIB=0`, so the extension never appeared.

Mesa itself imported libtxc_dxtn for Mesa 17.3 (commit 04396a13 and the
follow-up that combined it into `texcompress_s3tc_tmp.h`). CiukiOS now links
that file, byte-identical from the official Mesa 21.3.9 archive
(`third_party/libtxc_dxtn`), and answers Mesa 7.11.2's unchanged
`_mesa_dlopen("libtxc_dxtn.so")` / `_mesa_dlsym` lookups with its five entry
points (`sdk/mesa/dxtn.c`; `main/dlopen.c` is no longer compiled, it had no
other user). No Mesa 7.11.2 byte changes. Effects, all upstream behaviour:
Savage (`GL_S3_s3tc`, `GL_EXT_texture_compression_s3tc`) and Radeon
R100/R200 (`radeon_context.c`, `r200_context.c`) expose S3TC; tdfx already did;
SiS 300, Rage 128, Matrox, i810 and VIA (no S3TC in the Mesa 7.11 drivers) do
not. The Linux savage DRM verifies texture addresses, not formats
(`savage_state.c` `savage_verify_texaddr`).

WineD3D then exposes DXT1-DXT5 (`utils.c`: `EXT_TEXTURE_COMPRESSION_S3TC`).
Wine's format table gives compressed formats no channel sizes, so the
fx-d3dcaps legacy validator refused every stage sampling a DXTn texture; the
platform patch now classifies DXT1-5 as the RGBA textures WineD3D uploads
(`GL_COMPRESSED_RGBA_S3TC_DXT1/3/5_EXT`). The host fixture checks after the
draw that the sampled texture is held compressed (`GL_TEXTURE_COMPRESSED`,
S3TC internal format) with zero fallback and zero software spans.

Sources: [EXT_texture_compression_s3tc](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt),
[S3_s3tc](https://registry.khronos.org/OpenGL/extensions/S3/S3_s3tc.txt),
[Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[Mesa 21.3.9 archive](https://archive.mesa3d.org/mesa-21.3.9.tar.xz),
[libtxc_dxtn import series (mesa-dev, Oct 2017)](https://lists.freedesktop.org/archives/mesa-dev/2017-October/171265.html),
[Microsoft: compressed texture resources / DDSURFACEDESC2 linear size](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddsurfacedesc2).

## 3. Direct3D for every client, with a per-process fallback

Before: d3d8.dll and d3d9.dll were Wine's for every process already (staged
under their own names); Direct3D through DirectDraw (D3D 3-7) existed only
under the `ddraw-wined3d@1` shim entry of hl.exe (scoped to hw.dll).

Now (`sdk/win32/ldr/loader.c` `w32_ldr_d3d_client`, `auto_import`):

- A module is a **Direct3D client** when its image holds one of
  `IID_IDirect3D`, `IID_IDirect3D2`, `IID_IDirect3D3`, `IID_IDirect3D7`
  (DirectX 7 SDK `d3d.h`; DWORD-aligned GUID constants). A DirectDraw program
  reaches Direct3D 3-7 only by QueryInterface with one of them, so a
  DirectDraw-only program never holds them.
- Without a `ddraw-wined3d` entry, the static `ddraw.dll` imports of a
  Direct3D client (executable or DLL) bind to Wine's DirectDraw, the separate
  module `wineddraw.dll`, through the delay-load thunks of the importer-scoped
  shim; record `[win32] load check=ddraw.dll:direct3d-client module=<client>`.
  Every other module and `LoadLibrary("ddraw.dll")` keep the authored
  DirectDraw, so the DirectDraw 2D programs and their regressions are
  untouched.
- An explicit entry (SHIMS.INI or the AppCompat override) decides instead:
  `ddraw-wined3d@1` (whole process), `ddraw-wined3d@1(a.dll|b.dll)`
  (those importers; hl.exe keeps its hw.dll scope) and
  `ddraw-wined3d@1(ddraw.dll)`, the opt-out (no module imports itself).
- **Fallback.** Wine's DirectDraw decides once, at the first DirectDraw entry
  point, whether WineD3D gets a GL adapter. When the GL provider refuses (no
  nominated Mesa driver for the display; QEMU's VGA), `DirectDrawCreate`,
  `DirectDrawCreateEx`, `DirectDrawEnumerateA/ExA` and
  `DirectDrawCreateClipper` forward to the authored DirectDraw, the Windows
  98 behaviour of DirectDraw without a Direct3D HAL (QueryInterface for
  Direct3D fails). Record `load check=direct3d:authored-fallback-gl-refused
  module=wineddraw.dll` (or `direct3d:wined3d-gl`). Upstream's NO3D retry stays
  only under the whole-process shim, where no authored module can coexist.

Remaining limits (not changed this round): a Direct3D client that loads
ddraw.dll only with LoadLibrary keeps the authored DirectDraw unless an
entry selects the whole process; `Direct3DCreate8/9` return NULL when the GL
provider refuses (upstream Wine; Windows 98 returns an object whose HAL
device creation fails); windowed hardware rendering and fullscreen gamma are
not offered (`Caps2` omits CANRENDERWINDOWED and FULLSCREENGAMMA): the GL
provider renders only on a full-screen lease and the Savage GPU presenter
registers as a device-gamma blocker (`gdi32/pixelformat.c`). The Windows
driver's DirectDraw/Direct3D windowed and gamma caps are not part of its
static extended-caps record, so their original values are not established
from the binary.

## 4. PE32 evidence and acceptance

`tests/win32/d3d/d3dsav.c` (built by `scripts/win32/d3dsav_fixture.py`,
staged as `C:\System\Win32\Fixtures\d3dsav.exe`) is an authored Direct3D 7
(static ddraw.dll import, IDirectDraw7/IDirect3D7/IDirect3DDevice7) and
Direct3D 8 (d3d8.dll loaded at run time) program: COM vtables called by slot
from the SDK layouts, stdcall calling convention, rendering on a worker
thread, the stage cases of section 1 with ValidateDevice, DXT1 when offered,
and frame timings. Its records (`[d3dsav] ...`) and the opengl32 records
(`[gl] draws ... hw= cpu= refused=`, and the new `[gl] mesa error=` /
`[gl] mesa errors=`, the GL errors a rendering context's glGetError
returned) are the acceptance evidence. Suite `tests/suites/acc-d3dsav.json`
(qemu-t23: the fallback path); the Savage path runs on the trial machine.
