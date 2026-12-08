# fx-d3d89: Direct3D 8 and 9 over CiukiOS OpenGL, round 1 (2026-12-08)

Directive: `docs/directives/fx-d3d89.md` (owner decision 2026-12-08 12:17:
Direct3D 8/9 now, for Grand Theft Auto III and the 2001-2004 Direct3D 8
titles). Base: `wt/upd13t` at `e510d11c2`. Host evidence only (no QEMU, no
image, no hardware); the full command table and exit codes are in
`build/codex/d3d89-report.md`.

Result of this round: Wine 9 `d3d8`/`d3d9` over `wined3d` pass the native
host qualification on every family that has a host boundary (Savage 32 and
16 bpp, Mach64, Rage 128, Matrox G400, i810, SiS, Unichrome, i740), full
screen and windowed, after three groups of fixes: the harness had drifted
from the product's windowed-rendering rule, Mach64 had no Direct3D boundary,
and WineD3D advertised blend factors that the family's GL either refuses or
runs in software. The declared DirectX level **stays 7.0a**
(`sdk/win32/include/w32/dxlevel.h`); the reasons are in "Level" below.

## Primary sources

- Wine 9.0 (`build/downloads/wine9/wine-9.0.tar.xz`, SHA-256
  `7cfd090a…6ca6ee`): `dlls/wined3d/adapter_gl.c` (extension map, core
  table, `select_shader_backend`, `adapter_gl_get_wined3d_caps`),
  `directx.c` `wined3d_get_device_caps` (blend caps), `device.c`
  `wined3d_device_validate_device`, `swapchain.c`/`device.c` reset and
  lost-device paths, `utils.c` `wined3d_array_reserve` (HeapReAlloc with
  `HEAP_ZERO_MEMORY`). Wine master on the GitHub mirror
  (https://github.com/wine-mirror/wine, `dlls/wined3d/wined3d_gl.h`, read
  2026-12-08) has no `NV_BLEND_SQUARE` either.
- `GL_NV_blend_square`: https://registry.khronos.org/OpenGL/extensions/NV/NV_blend_square.txt
  ("four additional blending factors ... SRC_COLOR and ONE_MINUS_SRC_COLOR for
  source blending factors, and DST_COLOR and ONE_MINUS_DST_COLOR for
  destination blending factors"); OpenGL 1.4 made them core,
  https://registry.khronos.org/OpenGL/specs/gl/glspec14.pdf appendix G.2
  "Blend Squaring".
- Mesa 7.11.2 (vendored in `third_party/mesa-7.11.2`, from
  https://archive.mesa3d.org/older-versions/7.x/7.11.2/):
  `src/mesa/main/blend.c` `legal_src_factor`/`legal_dst_factor`
  (`GL_INVALID_ENUM` for the same-colour factors without the extension);
  `drivers/dri/common/utils.c` `driInitExtensions` ->
  `_mesa_enable_imaging_extensions` (`GL_EXT_blend_color` for every DRI1
  driver); `drivers/dri/unichrome/via_state.c` `viaBlendFunc`
  (`GL_SRC_ALPHA_SATURATE` source -> `VIA_FALLBACK_BLEND_FUNC`);
  `drivers/dri/mga/mgastate.c` `mgaDDBlendFuncSeparate`
  (`SRC_ALPHA_SATURATE` over `ZERO` -> `MGA_FALLBACK_BLEND`);
  `drivers/dri/i810/i810state.c`, `radeon/radeon_state.c` (constant colour
  in software), `r200/r200_state.c` (constant colour in hardware); the
  `card_extensions` lists of `mach64_context.c`, `mga_xmesa.c`,
  `savage_xmesa.c`, `tdfx_context.c`; the `DrawBuffer` hooks
  (`mach64_state.c` `mach64DDDrawBuffer`, `mgastate.c` `mgaDDDrawBuffer`,
  `savagestate.c` `savageDDDrawBuffer`, `tdfx_state.c` `tdfxDDDrawBuffer`,
  `r128_state.c` `r128DDDrawBuffer`/`r128UpdateWindow`).
- Mesa 6.5.3 `main/blend.c` `_mesa_BlendFuncSeparateEXT` (the i740 module,
  `sdk/mesa-historical/i740`).
- Microsoft Direct3D 9 documentation: D3DBLEND
  (https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dblend),
  D3DPBLENDCAPS in D3DCAPS9
  (https://learn.microsoft.com/en-us/windows/win32/api/d3d9caps/ns-d3d9caps-d3dcaps9),
  IDirect3DDevice9::ValidateDevice
  (https://learn.microsoft.com/en-us/windows/win32/api/d3d9helper/nf-d3d9helper-idirect3ddevice9-validatedevice),
  Lost devices
  (https://learn.microsoft.com/en-us/windows/win32/direct3d9/lost-devices),
  HeapReAlloc
  (https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heaprealloc).
- DirectX version detection: DirectX 7 SDK "Detecting DirectX Versions" and
  `DirectXSetupGetVersion`
  (https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dxintro_2uwf.htm,
  https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dsetup_5prk.htm);
  the SDK's GetDXVer sample (`Samples\Multimedia\DXMisc\GetDXVer`); NSIS
  "Detect DirectX Version" (https://nsis.sourceforge.io/Detect_DirectX_Version,
  registry `Version` string, 801/900 integers); Wine
  `loader/wine.inf.in` section `[DirectX]` (`InstalledVersion` 9.0c =
  `00 00 00 09 00 00 00 00`, GitHub mirror `wine-mirror/wine`, tag wine-10.0).
- Grand Theft Auto III start-up checks, from the re3 reconstruction of its
  Windows skeleton, `src/skel/win/win.cpp`
  (https://raw.githubusercontent.com/Yggge/re3/master/src/skel/win/win.cpp,
  read 2026-12-08): `GetDXVersion()` loads `DDRAW.DLL`, creates an
  `IDirectDraw7` (0x700), loads `D3D8.DLL` (0x800) and then
  `LoadLibrary("dpnhpast.dll")` (0x801, "dpnhpast.dll exists. We must be at
  least DX8.1"); `psInitialize()` refuses Windows 95 (`WIN_95`), a version
  below 0x801 (`WIN_DX`), less than 12 MB of
  `IDirectDraw7::GetAvailableVidMem(DDSCAPS_VIDEOMEMORY)` (`WIN_VDM`), and
  a display without a 640x480 mode ("Cannot find 640x480 video mode"); input
  is `DirectInput8Create`. The reVC reconstruction of Vice City
  (https://raw.githubusercontent.com/mrxenginner/reVC/master/src/skel/win/win.cpp,
  read 2026-12-08) has the same probe chain and the same three refusals.

## Fixes

### Harness drift: windowed rendering on every family (no product change)

Since fx-gpuhist round 24 (commit `34097bc51`) every family's kernel owner
presents windows and opengl32 `gl_caps_window` answers
`cm_device_window_present && (bits >= 24 || (bits == 16 &&
gl_mesa_window_16bit_family))`, with every harness family in
`sdk/win32/opengl32/module.c` `gl_module_window16`. The D3D harness still
expected windowed rendering only on Savage at 32 bpp, so the base failed on
`D3DCAPS2_CANRENDERWINDOWED` for Savage 16 bpp and every other family
(`scene.c` assertion, `build/codex/d3d89-matrix/`).
`tests/host/win32/d3d9/window_family.inc` now models the kernel's
`PRESENT_WINDOW` for those families with the real `drm.c`
`drm_present_window`, and `mesa_common.inc` `d3d_native_window_rendering`
follows the 16 bpp rule (`D3D_WINDOW16`). `test_d3dsav.py` takes the same
rule from one helper (`family_windowed`), and `public_bridge.c` refuses a
windowed Direct3D 7 device only where the family renders no windows (it
expected a refusal on Savage at 16 bpp, failing `test_provider`).

The i740 module-family acceptance (`test_module_family`) asserted that the
chip rasterized pixels in each run, but the boundary printed only the last
client session's count (`model_init` clears it at every open), and with
window rendering on the 16-bit family the last Direct3D 7 session (the
retarget step) draws nothing. `mesa_i740_boundary.c` now sums the chip's
pixel and violation counters over all sessions; before, a violation in an
earlier session also went unchecked.

### Mach64: a Direct3D boundary

`tests/host/win32/d3d9/mesa_mach64_boundary.c` (new, `build.py --driver
mach64`): production WGL -> Mesa 7.11.2 mach64 -> copied DRM -> the
unmodified drm.git mach64 DRI1 module in pseudo-DMA mode -> the independent
register/VRAM decoder of `tests/host/mesa_mach64_mock.h`. The owner's layout
(`mach64_mesa_layout`, xf86-video-mach64 6.9.6 order), D16 only (ATI DDX
`ATIDRIKernelInit`), RGB565 desktop, idle proofs at present and close.

### Mode change through Reset

`scene.c` `mode_reset89` (Savage 32/16 bpp and Mach64, the boundaries whose
DRM open follows the display mode): Reset to 640x480 and back changes the
display mode, re-opens the GPU client at the new size, draws and presents,
and keeps the managed texture. `platform.c` lists 640x480 beside the start
mode, tracks `ChangeDisplaySettingsExW` during that step, and implements
`HeapReAlloc(HEAP_ZERO_MEMORY)` (WineD3D grows its cached mode list with it;
the fixture used to abort).

### Display-mode list freed (Wine patch W4)

The ASan tier then found `Direct leak of 40 byte(s)` (Savage and Mach64)
from the fixture's `HeapReAlloc`: WineD3D's cached display-mode list
(`directx.c` `wined3d_output_update_modes`), which upstream never frees
(`wined3d_output_cleanup`, Wine 9.0 and master). The mode-change step is
the first to enumerate two modes. **W4** frees it in
`wined3d_output_cleanup`; both ASan runs are then clean.

### Blend capabilities reported truthfully (Wine patches W1-W3, i740 item 22)

`scene.c` `blend_sweep89` draws every advertised source and destination
factor (and each source factor over `ZERO`) and requires ValidateDevice
`D3D_OK`, no GL error, no software fallback and no rejected packet; a
`ZERO` pair may instead be refused with `D3DERR_CONFLICTINGRENDERSTATE`.
Before W1-W3 the sweep failed on Mach64 (`SRCBLEND SRCCOLOR`, `GL_errors=1`),
Unichrome (`SRCALPHASAT`, software fallback), i810 (`BLENDFACTOR`, software
fallback) and the i740 caps check. Changes to upstream WineD3D, in
`third_party/wine9-d3d/ciuki-platform.patch` (SHA-256 `7a8d43da…6a7` with W4; detailed in
`third_party/wine9-d3d/README.md`, "fx-d3d89 changes"):

- **W1** `GL_NV_blend_square` tracked (core from OpenGL 1.4); without it
  `SRCCOLOR`/`INVSRCCOLOR` (source) and `DESTCOLOR`/`INVDESTCOLOR`
  (destination) are not advertised and ValidateDevice refuses them.
- **W2** Unichrome: no `SRCALPHASAT` source; Matrox G200/G400: ValidateDevice
  refuses `SRCALPHASAT` over `ZERO`.
- **W3** below OpenGL 1.4 `BLENDFACTOR`/`INVBLENDFACTOR` are not advertised
  (the imaging-subset `GL_EXT_blend_color` is not a hardware constant colour
  on the DRI1 families).

`sdk/mesa-historical/i740/i740_context.c` exports `GL_NV_blend_square`: the
module's `blend_factor()` already programs the same-colour factors and
Intel's HAL reports them (`PATCHES.md` item 22).

Measured caps (D3D8; D3D9 identical minus `BLENDFACTOR`):

| Family (renderer) | TextureOpCaps | Stages/textures | SrcBlendCaps | DestBlendCaps | VS / PS |
| --- | --- | --- | --- | --- | --- |
| Savage 32/16 (SuperSavage) | 0x104f | 2/2 | 0x1bf3 | 0xff | 0.0 / 0.0 |
| Mach64 (Rage Pro) | 0x100f | 2/2 | 0x1ff3 | 0xff | 0.0 / 0.0 |
| Rage 128 Pro | 0x100f | 2/2 | 0x1fff | 0x3ff | 0.0 / 0.0 |
| Matrox G400 | 0x0306ffff | 2/2 | 0x1ff3 (ZERO pair refused) | 0xff | 1.1 / 0.0 |
| i810 | 0x0200bbff | 2/2 | 0x1fff | 0x3ff | 0.0 / 0.0 |
| SiS | 0x104f | 2/2 | 0x1fff | 0x3ff | 0.0 / 0.0 |
| Unichrome | 0x0200bbff | 2/2 | 0x1bff | 0x3ff | 0.0 / 0.0 |
| i740 (Mesa 6.5.3) | 0x100f | 1/1 | 0x1b3f | 0x33f | 0.0 / 0.0 |

Pixel shaders are 0.0 everywhere. The G400's vertex shader 1.1 comes from
Mesa's `GL_ARB_vertex_program` (vertex programs in Mesa's software TnL;
WineD3D selects its ARB backend); it is what the GL offers, but no fixture
draw uses a vertex shader yet.

## Gate state after this round (native host, Wine 9 C sources, UBSan)

Every row is D3D8 and D3D9 (plus D3D9Ex ResetEx) through the real Wine COM,
WineD3D and the production opengl32/Mesa/DRM path; "scene" is the packet
scene with uploads, hardware draws, no GL error, no fallback, no rejected
packet, and teardown with no leak.

| Check | Savage 32 | Savage 16 | Mach64 | Rage 128 | G400 | i810 | SiS | Unichrome | i740 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Full-screen device, scene, present | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS |
| Windowed device through the window region | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS |
| Lease loss (Alt-Tab): DEVICELOST, NOTRESET, Reset | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS |
| Mode change through Reset (640x480 and back) | PASS | PASS | PASS | n/m | n/m | n/m | n/m | n/m | n/m |
| FF texture stages / caps checks | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS |
| Advertised blend factors in hardware | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS |

n/m: not modelled (those boundaries open the client at a fixed size).
Radeon, tdfx and nv have no Direct3D host boundary yet. ASan (leak
detection on) passes D3D8/D3D9 on Savage and Mach64 with W4.

### Found, not fixed: Direct3D 7 windowed on the DRI1 families (harness)

With window rendering on every family, `test_d3dsav` runs Direct3D 7
windowed on Matrox, i810, SiS, Unichrome and Rage 128 through the GL window
path. The scene's windowed Blt (`mesa_common.inc` `d3d_native_window_blt`)
then requires one DRI1 back-to-front swap and one window present; the
window present happens in hardware (front plane, no readback), but only the
Savage boundary reports the swap (`D3D_SWAPS`, `D3D_SWAP_PLANES`). The MGA
and Unichrome mocks do not decode their swap at all; the Rage 128, i810, SiS
and Mach64 mocks count it but their boundaries do not export it. Before this
round the same runs stopped earlier, on the CANRENDERWINDOWED check. This is
Direct3D 7 harness modelling, outside the Direct3D 8/9 gates; it needs the
per-family swap decoding.

### Found, not fixed: Mach64 front-buffer drawing (Direct3D 7 flips)

The new Mach64 boundary fails Direct3D 7 full-screen (`--version 7`): after
the first selected-plane Flip the frame drawn with `GL_DRAW_BUFFER =
GL_FRONT` lands at the back plane (`draw plane offset=bf000 expected=97000`,
`mesa_common.inc` `d3d_native_check_draw`). Root cause in the pinned
upstream driver: Mesa 7.11.2 `mach64_state.c` `mach64DDDrawBuffer` updates
only the cliprects and re-emits `dst_off_pitch` from `drawOffset`, which is
set once in `mach64DDInitState` (the back buffer of a double-buffered
visual), so `glDrawBuffer(GL_FRONT)` draws into the back buffer in
hardware. Class audit of the other Mesa 7.11.2 DRI1 drivers: MGA
(`setup.dstorg`), Savage (`destCtrl.ni.offset`), tdfx
(`GR_BUFFER_FRONTBUFFER`) and r128 (the draw renderbuffer's offset in
`r128UpdateWindow`) retarget the plane; only Mach64 does not. Direct3D 8/9
are not affected (they never draw to `GL_FRONT`); Direct3D 7 page flips and
any GL program drawing to the front buffer on Mach64 are. The driver is
pinned unmodified (`third_party/mesa-7.11.2/MACH64-SHA256SUMS`), so the
fix is a lead decision (see the report).

### Found, not fixed: borrowed adapter identity and video memory

WineD3D identifies the adapter from the GL vendor and renderer strings. For
the families without a CiukiOS card entry (all except i740, fx-i740 round 6,
and the Voodoo boards, `ciuki_board`) the vendor is unrecognised ("Received
unrecognized GL_VENDOR \"S3 Graphics Inc.\". Returning HW_VENDOR_NVIDIA" in
every Savage log), and Wine 9.0 `directx.c` `wined3d_gpu_from_feature_level`
picks an NVIDIA card by the feature level of `adapter_gl.c`
`feature_level_from_caps`: two textures without DOT3 is level 6, "NVIDIA RIVA
TNT", 16 MB (Savage, Mach64, Rage 128, i810, SiS, Unichrome); the G400's
vertex programs make it level 8, "NVIDIA GeForce3", 64 MB. This is static
reading of the source; the fixture prints the identifier only for i740. The
reported vendor, device, description and video memory
(`GetAdapterIdentifier`, `GetAvailableTextureMem`, DirectDraw
`GetAvailableVidMem`) are therefore not the board's. GTA III's start-up gate
reads `GetAvailableVidMem`. A truthful identity needs a card per family and
the board's memory from the kernel (decision in the report).

## Level

`dxlevel.h` stays at DirectX 7.0a (4.07.00.0716). Every consumer now derives
from it (registry `Version` and `InstalledVersion`, `DirectXSetupGetVersion`,
the DXSETUP records, and since this round the DirectX DLLs' Windows 98
version resources, `scripts/win32/win98_versions.py`), so the declaration is
one edit once the gates pass. Not declared now because:

1. the runtime gate is open: `config/wine9-d3d.json` has
   `runtime_qualified: false`; no PE32 execution of d3d8/d3d9 on CiukiOS and
   no trial-machine run exists (host fixtures do not qualify a title);
2. DirectX 8.1's other mandatory components are absent: DirectPlay 8
   (`dpnet`, `dpnhpast`, `dpnhupnp` are only in the Wine audit) and
   DirectMusic; the Win32 personality contract Q4 forbids a version that
   promises what is not there;
3. GTA III's own 8.1 test is `LoadLibrary("dpnhpast.dll")`, independent of
   the registry; declaring 8.1 alone would not pass it, and shipping a stub
   DirectPlay NAT helper only to pass a version probe needs an owner decision;
4. the 8.1 string: the directive names 4.08.01.0810; the Windows 98
   redistributable of DirectX 8.1 writes 4.08.01.0881 (0810 is Windows XP's
   in-box build). Not chosen here.

The registry now writes `InstalledVersion` with the major number in the
fourth byte (Wine `wine.inf.in` `[DirectX]`: 9.0c is `00 00 00 09 00 00 00
00`; CiukiOS wrote the 7 in the fifth byte) and rewrites `Version`/
`InstalledVersion` once per level on persisted hives (marker
`HKLM\Software\CiukiOS\Components\DirectX\Level`), so a level change reaches
installed systems.

## Class (what the period's software checks)

| Kind | Check | CiukiOS state |
| --- | --- | --- |
| Installers (InstallShield, NSIS, Wise) | `HKLM\Software\Microsoft\DirectX\Version` string, sometimes `InstalledVersion` | derived from `dxlevel.h` |
| DirectX redistributable / DXSETUP-based setups | `DirectXSetupGetVersion` (dsetup.dll), then run DXSETUP | derived; DXSETUP installs only helper DLLs (fx-inst-dxredist) |
| GetDXVer-style probes (SDK sample, re3/RenderWare skeletons) | LoadLibrary/CreateEx chain: DDRAW+IDirectDraw7 (7), D3D8.DLL (8.0), dpnhpast.dll (8.1), D3D9.DLL (9.0) | 7 and 8.0 present (d3d8.dll staged); dpnhpast.dll absent |
| D3D8 RenderWare titles (GTA III 2001; GTA Vice City 2002, whose reVC skeleton has the same `win.cpp` checks) | D3D8 HAL device, FF T&L or software vertex processing, 640x480, GetAvailableVidMem | FF path qualified on host; title runs untested |
| D3D9 FF titles (period titles with a DX7-class fallback path) | D3D9 HAL device without shaders, caps-driven | FF path qualified on host; title runs untested |

GTA III's requirements (re3 `win.cpp`): not Windows 95; DirectX >= 0x801 by
the probe chain above; 12 MB of available video memory from DirectDraw 7;
a 640x480 mode; DirectInput 8; Direct3D 8 device (RenderWare). The
SafeDisc wrapper is fx-gta3's scope.

## Remaining

- PE32 build and record of the four DLLs with the new patch (lead's
  `scripts/win32/wine9_d3d.py --record`), then runtime qualification on
  CiukiOS and the trial ThinkPad (SuperSavage): a D3D8 title, the caps dump,
  `GetAvailableVidMem`.
- Radeon (r200/R100), tdfx and nv Direct3D boundaries; mode-change Reset on
  the fixed-size boundaries; a vertex-shader draw on the G400.
- The Mach64 front-buffer defect above (Direct3D 7 on Mach64).
- The borrowed adapter identity and video memory above.
- Direct3D 7 windowed swap modelling on the DRI1 families (above).
- The Wine 9 d3d8/d3d9/ddraw conformance units (`tests/host/win32/d3d9/conformance.py`,
  `test_conformance.py`, fx-d3dsav round 14) skipped in this worktree: they need the core builtin
  store, the reused Wine upper PEs and the recorded Wine 9 PEs, and the record no longer matches the
  patch until the lead's `--record`. On the H1 adapter (no GL provider) their device tests skip
  anyway; the GPU evidence is the fixture matrix.
- W3 under-reports `BLENDFACTOR` on r200 (OpenGL 1.3 with a hardware
  constant colour); no r200 boundary measures it.

# Round 2 (2026-12-08)

Directive section "Round 2" (lead, 2026-12-08 16:45). Host evidence only;
commands and exit codes are in `build/codex/d3d89-report.md` ("Round 2").
The DirectX 8.1 runtime (item 2) has its own record,
`docs/validation/fx-d3d89-dx81.md`. The declared level stays **7.0a**
(`dxlevel.h` unchanged, item 1).

## Primary sources (round 2)

- Microsoft: `D3DADAPTER_IDENTIFIER9`
  (https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dadapter-identifier9:
  `VendorId`/`DeviceId` identify the manufacturer and chip set, zero if
  unknown; `Driver`/`Description` are for presentation),
  `IDirect3D9::GetAdapterIdentifier`
  (https://learn.microsoft.com/en-us/windows/win32/api/d3d9helper/nf-d3d9helper-idirect3d9-getadapteridentifier),
  `IDirect3DDevice9::GetAvailableTextureMem`
  (https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-getavailabletexturemem:
  an estimate rounded to the nearest MB), `DDDEVICEIDENTIFIER2`
  (https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-dddeviceidentifier2)
  and `IDirectDraw7::GetDeviceIdentifier`
  (https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getdeviceidentifier).
- GTA III's 12 MB gate: re3 `src/skel/win/win.cpp` (cited above):
  `IDirectDraw7::GetAvailableVidMem(DDSCAPS_VIDEOMEMORY)` below 12 MB is
  `WIN_VDM`.
- Wine 9.0 `dlls/wined3d/directx.c`: `query_gpu_description` (user override
  and `WGL_WINE_query_renderer` only), `wined3d_guess_card` ->
  `wined3d_gpu_from_feature_level` (an NVIDIA card by feature level),
  `wined3d_driver_info_init`/`get_driver_version_info` (no entry for
  `DRIVER_UNKNOWN`: the adapter is refused).
- OpenGL 1.2.1 specification section 2.7, Vertex Specification
  (https://registry.khronos.org/OpenGL/specs/gl/glspec121.pdf): `TexCoord2`
  sets s and t, r = 0, q = 1.
- Mesa 7.11.2 (`third_party/mesa-7.11.2`): `r128/r128_tris.c` 651-664
  (`R128_FALLBACK_PROJTEX` for a texcoord size above 2), `sis/sis_tris.c`
  903-917 (`SIS_FALLBACK_TEXTURE`, same test); `r200/r200_state.c`
  `blend_factor`/`r200BlendColor` (hardware constant colour),
  `radeon/radeon_state.c` (none on R100); `radeon/radeon_screen.c`
  `radeonCreateScreen` 1289-1310 (any GETPARAM error fails the screen) and
  1504-1509 (SETPARAM FB_LOCATION, result ignored); `radeon/radeon_span.c`
  1092-1097 (every span pass maps the depth and stencil renderbuffers too);
  `radeon/radeon_bo_legacy.c` 412 and `common/texmem.c` 326;
  `tdfx/tdfx_context.c` `card_extensions`/`napalm_extensions` and
  `MaxTextureUnits`.
- CiukiOS: `src/kernel/include/ciuki/abi.h` `CIUKI_DISPLAY_QUERY`
  (`struct ciuki_display_info`), `src/kernel/drivers/video/drm/drm.c`
  `drm_dispatch` `CIUKI_DRM_PRESENT_PLANE` (-EOPNOTSUPP without the
  driver's `present_plane`), the family owners' `drm_driver` tables.

## Item 3: the adapter's identity and video memory

One source of truth, the kernel's display record. opengl32 exports
`gl_adapter_query` (`sdk/win32/opengl32/adapter.c`): the PCI vendor and
device of the display-class function, its video memory, and the name
CiukiOS gives the device in Control Panel (`adapter_names.inc`, generated by
`scripts/win32/adapter_names.py` from `config/hardware-support.json` and
`assets/hwids/pci-ids.json`, 511 entries; else the firmware product string).
WineD3D (patch W5, below) and the authored DirectDraw
(`sdk/win32/ddraw/glcaps.c` `dd_gl_adapter`, `device.c` `identifier()`)
describe the adapter from it. The DirectDraw budget already read the
kernel's VRAM (`dd_budget`). Measured on the fixtures
(`GetAdapterIdentifier`, `GetAvailableTextureMem`, D3D7
`GetDeviceIdentifier`/`GetAvailableVidMem`):

| Family | Vendor:device | Description | Driver | Memory |
| --- | --- | --- | --- | --- |
| Savage (T23) | 5333:8c2e | S3 Graphics SuperSavage IX/C SDR | wined3d.dll | 16 MiB |
| Mach64 | 1002:4c4d | AMD/ATI Rage Mobility AGP 2x Series | wined3d.dll | 8 MiB |
| Rage 128 | 1002:5046 | AMD/ATI Rage 4 Rage 128 PRO AGP 4X | wined3d.dll | 16 MiB |
| Matrox G400 | 102b:0525 | Matrox G400/G450 - Espaol (hwids defect, below) | wined3d.dll | 16 MiB |
| SiS 300 | 1039:0300 | SiS 300/305 PCI/AGP VGA Display Adapter | wined3d.dll | 16 MiB |
| Unichrome | 1106:3122 | VIA/S3G UniChrome IGP | wined3d.dll | 16 MiB |
| i810 | 8086:7121 | Intel 82810 (CGC) Chipset Graphics Controller | wined3d.dll | 4 MiB |
| Radeon 7500 (R100) | 1002:5157 | RADEON 7500 SERIES | wined3d.dll | 64 MiB |
| Radeon 8500 (R200) | 1002:514c | ATI RADEON 8500 SERIES (WineD3D's table) | ati2dvag.dll (WineD3D's table) | 64 MiB |
| i740 | 8086:7800 | Intel740 Win9x PV4.0 (WineD3D's table) | gfxdrv.drv | 8 MiB |
| Voodoo3 | 121a:0005 | 3Dfx Interactive Voodoo 3 | wined3d.dll | 16 MiB |
| VSA-100 (16 bpp) | 121a:0009 | 3Dfx Interactive Voodoo 4 / Voodoo 5 | wined3d.dll | 32 MiB |

D3D7 `GetAvailableVidMem` reports the board's memory less the primary
(16 MiB board, 320x240x4 primary: 16,470,016 bytes); D3D8/9
`GetAvailableTextureMem` reports the board's memory. Before this round the
same fixtures reported "NVIDIA RIVA TNT" 16 MB or "NVIDIA GeForce3" 64 MB
(round 1). The 12 MB gate is therefore the board's: the T23's 16 MiB
SuperSavage passes it; an 8 MiB i740 or a 4 MiB i810 fails it, as on
Windows 98 with their own drivers.

## Item 4: W3 refined to a renderer list

W3 no longer hides `D3DPBLENDCAPS_BLENDFACTOR` on renderer "Mesa DRI R200":
measured R200 `SrcBlendCaps 00003fff`, `DestBlendCaps 000023ff` (with
`BLENDFACTOR`/`INVBLENDFACTOR`), R100 `00001fff` (without);
`limited_caps.inc` checks it per family (`D3D_BLEND_FACTOR`), and the blend
sweep draws `BLENDFACTOR` in hardware on R200.

## Item 5: Direct3D 7 windowed per family

The 15 round-1 failures were the harness: the window drawable's DRI1 swap
(back plane copied into the front plane by the family's own blit, before the
kernel's window present) was reported only by the Savage boundary. Each mock
now decodes its swap and records its planes: MGA (BITBLT with SRCORG/DSTORG,
`mesa_mga_mock.h`), i810 (the 0x50c00004 blit packet), SiS (the 0x3cc00 copy),
Unichrome (GECMD ROP 0xCC, SRCBASE/DSTBASE), Rage 128 (its swap blit),
Radeon (the CP back-to-front blit) and tdfx (Glide's tiled-source blit); each
boundary exports `D3D_SWAPS`/`D3D_SWAP_PLANES` and the check asserts one swap
of the family's back plane into its front plane per windowed Blt
(`D3D_PLANE_OFFSET` or `D3D_SWAP_LAYOUT`). Two real defects surfaced on
Rage 128 and SiS: WineD3D's blit quad sent three texture coordinates, so
both drivers drew every DirectDraw blit in software (W8 below). The
render-target switch reads one span pass per mapped plane: Radeon maps
colour and depth (`spans=2`), the others colour only (`test_d3dsav.py`
`span_passes`).

## Item 6: Radeon and tdfx boundaries; nv not done

- `tests/host/win32/d3d9/mesa_radeon_boundary.c` (`build.py --driver
  radeon|r200`): the production Radeon owner (`radeon2d/mesa_owner.c`), the
  Linux v4.4 verifier port and the CP decoder of `mesa_radeon_mock.h`; R100
  (RV200, three units) and R200 (six units, constant colour). It found two
  production defects in `sdk/mesa/drivers/radeon/radeon.c` (below).
- `tests/host/win32/d3d9/mesa_tdfx_boundary.c` (`build.py --driver
  tdfx|vsa100`): the production tdfx owner (`tdfx/mesa_owner.c`), its
  command-FIFO verifier and transport, the Linux tdfx module's admission and
  the chip model of `mesa_tdfx_mock.h`; Voodoo3 at 16 bpp (legacy texture
  environments, no `NV_blend_square`) and the VSA-100 at 32 bpp (combine,
  blend square; `--color 16` for its 16 bpp mode). Measured:

  | Fixture | D3D8/9 full screen | D3D8/9 windowed | D3D7 windowed | D3D7 full screen |
  | --- | --- | --- | --- | --- |
  | Voodoo3, 16 bpp | pass (121a:0005, 16 MiB, "Mesa DRI Voodoo3", 2 units, no combine) | pass | Blts pass (swap f80000 -> 321000); render-target switch fails (Voodoo3 limit, below) | Flip `DDERR_SURFACELOST` (no `present_plane`, below) |
  | VSA-100, 32 bpp | no hardware adapter (below) | same | same | same |
  | VSA-100, 16 bpp | `Present` `D3DERR_DEVICELOST` (below) | `CreateDevice` fails | `E_OUTOFMEMORY` | not reached |

  The VSA-100 boundary therefore fails today; it is the evidence for the
  two VSA-100 defects below, not a passing gate.
- nv (nouveau NV04-NV2x) has a Mesa boundary (`mesa_nouveau_wgl_kernel_test.c`
  over the nv2d owner and the Linux v3.3 nouveau port) but no Direct3D
  boundary: nouveau reads its colour and depth buffers through GEM
  `BO_READ` controls on the wire, not the DRM plane transfers whose bytes the
  harness's attachment accounting (`attachments.inc`) gates, so that
  accounting needs a nouveau form first. Riva 128 (NV3) has its module-family
  boundary.

## Production fixes found by the new boundaries

- **Radeon capability context.** opengl32's capability context opens the
  device read-only (`cm_display.read_only`). Mesa's `radeonCreateScreen`
  asks `GETPARAM` for `GART_BUFFER_OFFSET`, `GART_BASE` and `IRQ_NR` and
  fails the screen on any error (1289-1310); the adapter refused them
  (-13), so WineD3D had no Radeon caps context. `radeon.c` now answers those
  three with 0 locally for a read-only context (no kernel call, as the MGA
  and r128 adapters do since fx-legacydrm round 3) and -EINVAL for any
  other parameter.
- **Radeon sticky error.** On the same context `SETPARAM FB_LOCATION`
  (1504-1509, result ignored by Mesa) failed in the adapter's `send()`, whose
  error is sticky in `cost.error`; opengl32 then answered every
  `glGetError` with `GL_INVALID_OPERATION` and WineD3D's `checkGLcall` loop
  never ended (a 4.6 GB log before the 120 s run limit). A read-only
  context's SETPARAM now succeeds without reaching the kernel.
- **W7**: the 3D add-in board's WineD3D adapter used `DRIVER_UNKNOWN`, which
  `wined3d_driver_info_init` refuses (no `driver_version_table` entry);
  now `DRIVER_WINE`.
- **W8**: WineD3D's DirectDraw blit quad (`context_gl.c`
  `wined3d_context_gl_draw_textured_quad`) sends `glTexCoord2fv` for 2D and
  rectangle sources. Before: `fallback_mask 0x200` (Rage 128) and `1` (SiS)
  on every D3D7 windowed render-target switch.
- Host tier only: `sdk/mesa/build.py` compiles the unchanged upstream
  `radeon_bo_legacy.c` with `-fno-sanitize=null` in the sanitizer tier
  (`bo_free` 412 takes `&tobj->base` of a NULL `tobj`, an address
  `driDestroyTextureObject` ignores).

## Found, not fixed: no selected-plane present on five families

WineD3D's Direct3D 7 flip chain presents a selected plane
(`gl_present_source` -> opengl32 `gl_present` -> `CIUKI_DRM_PRESENT_PLANE`).
The production DRM tables of Rage 128, SiS, Mach64, Radeon and tdfx have
no `present_plane` (`rage128/sis/mach64/radeon2d/tdfx mesa_owner.c`), so
`drm.c` answers -EOPNOTSUPP there, while opengl32's
`w32_gl_present_source` accepts a selected plane on any Mesa full-screen
context and WineD3D binds the chain on that answer. The Rage 128, SiS and
Mach64 boundaries use the fixture's generic driver table, which has one,
and the Radeon boundary adds it explicitly; their Direct3D 7 full-screen
passes therefore model a capability production lacks. Savage, Matrox,
i810, Unichrome, i740, S3 ViRGE and nv2d have it. Direct3D 8/9 present the
whole surface (`PRESENT`) and are not affected. Measured on the production
tables: the Radeon boundary with `D3D_PRODUCTION_DRIVER_TABLE=1` (R100) and
the tdfx boundary (Voodoo3, which always uses the production table) both
fail the Direct3D 7 full-screen `Flip` with `DDERR_SURFACELOST`
(`887601c2`, `scene.c` 1288). The tdfx boundary logs the kernel's answer
to the selected-plane present: `DRM kind=8 ... error=-95`. With the
fixture's `present_plane` the same Radeon run passes every Direct3D 7
step. A fix is a lead decision (report).

## Found, not fixed: VSA-100 at 32 bpp has no hardware adapter

The kernel's native 3D encoder caps (`tdfx3d_backend.c` `caps`, 104-105)
advertise `depth_formats=CIUKI_R3D_D16` and, on the VSA-100,
`color_formats=CIUKI_R3D_ARGB8888`. gdi32 ranks the formats that pass
`CIUKI_R3D_QUERY` first (`pixelformat.c` `accelerated_formats`), so a
32-bit colour, 16-bit depth request (WineD3D's capability context,
`adapter_gl.c` 342-350, depth 0 -> the D16 default) gets 32/16. The Mesa DRM
admits only 16/16, or 32/24 on napalm (`tdfx/mesa_owner.c`
`tdfx_mesa_layout` 49-55), as upstream does: Mesa 7.11 `tdfx_screen.c`
421-424 offers depth 16 at 16 bpp and depth 24 with stencil 8 at 32 bpp.
The QUERY is refused (`DRM kind=1 320x240 format=32 levels=16
error=-95`), WineD3D gets no capability context and the adapter has no
hardware Direct3D; a GL program that asks for the default depth would get
the same refused format (inferred, not measured). The boundary's capability guard
(`mesa_common.inc` 276-279, the same request) fails on
`build.py --driver vsa100`. The encoder's caps and the Mesa layout disagree;
which one moves is a lead decision.

## Found, not fixed: VSA-100 at 16 bpp opens a 32-bit drawable

With the back buffer `R5G6B5` and `AutoDepthStencilFormat` D16, WineD3D's
backbuffer-mode swapchain context (`context_gl.c`
`wined3d_context_gl_create_wgl_ctx`, its `ds_formats` loop) tries D24S8
first and accepts any format whose colour bits are at least the back
buffer's (`context_choose_pixel_format`). opengl32's `w32_gl_caps_format` lists the
formats the kernel's DRM QUERY admits; the tdfx QUERY and OPEN check the
layout only, not the leased mode's depth, so on a VSA-100 the list holds
32/24/8 on a 16 bpp desktop and the D24S8 pass picks it (no "exact match
failed" message; Voodoo3, which has no 32-bit format, logs it five times and
gets 16/16). The OPEN is 32/24 on the 16 bpp lease; the tdfx `present`
(`mesa_owner.c` 290-291) then refuses it (`fb->bpp != color_bits`, -13) and
`Present` returns `D3DERR_DEVICELOST`. Windowed, `CreateDevice` fails and
Direct3D 7 returns `E_OUTOFMEMORY`. A Windows 98 ICD enumerates
accelerated formats of the display's depth only (gdi32 already applies that
rule while a full-screen mode is published, `screen_depth`; at
`Direct3DCreate8` none is). Options: the tdfx QUERY/OPEN refuse a colour
depth the lease cannot present, or gdi32 uses the desktop's depth when no
full-screen mode is published; a lead decision.

## Found, not fixed: Voodoo3 texture limit and the Direct3D 7 render-target switch

WineD3D's backbuffer-mode render-target load uploads the 320x240 target as
a texture; Voodoo3's `GL_MAX_TEXTURE_SIZE` is 256 (`tdfx_context.c`
281-285: `MaxTextureLevels` 9, 12 on napalm), so `glTexImage2D` returns
`GL_INVALID_VALUE` (`texture.c` 1058) and the Direct3D 7 windowed
render-target switch fails (`mesa_common.inc` 436). The Blts before it
pass. 256x256 is the Voodoo3 hardware's texture limit;
whether WineD3D should split such a load or refuse the switch is not
settled.

## Remaining (round 2)

- Runtime qualification on CiukiOS and the trial machine (PE32 d3d8/d3d9,
  the DirectX 8.1 DLLs); the level stays 7.0a.
- The selected-plane gap above; the two VSA-100 defects and the Voodoo3
  texture limit above (the VSA-100 boundary fails until they are settled;
  tdfx and VSA-100 are not in `test_d3dsav`'s `FAMILIES`); the Mach64
  front-buffer defect (owner).
- `assets/hwids/pci-ids.json` has 70 Matrox names ending in " - Espaol" (a
  localized INF string with its non-ASCII letter dropped), 4 of them display
  ids in `adapter_names.inc` (G200, G400); Control Panel shows the same
  names. The generator's source needs a fix (not this directive's scope).
- user32 `EnumDisplayDevices` `DeviceString` still shows the kernel's
  product string (`display.c`), not the adapter-name table.
- nv Direct3D boundary (above); Mach64's D3D7 windowed swap is not decoded.
