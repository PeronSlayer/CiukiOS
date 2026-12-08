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
