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

Remaining limits after round 1 (round 2 addressed all four: section 5): a Direct3D client that loads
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

## 5. Round 2: lead decisions of 2026-11-22 (20:40)

### 5.1 Savage combiner (decision 1): research done, no source, subset kept

Approved sources were searched for the Savage4 `TexBlendCtrl` combiner
programming behind the Windows driver's TextureOpCaps `0x001effff`:

| Source | Result |
| --- | --- |
| Mesa history of `src/mesa/drivers/dri/savage/savagetex.c` and `savagetex.h` (GitLab API, `ref_name=mesa-7.11.2`, 56 commits, 2004-02-22 to 2011-04-10) | `__HWEnvCombineSingleUnitScale` and `__HWParseTexEnvCombine` are empty macros already in the first commit, `263581bba4` "Imported the Savage DRI driver from the savage-2-0-0-branch of DRI CVS" (Felix Kuehling); no later commit adds a combiner (`07d91bbb59` fixed GL_BLEND/GL_ADD only). |
| DRI wiki "S3Savage" (`wiki.freedesktop.org/dri/S3Savage/`) | S3/VIA released their DRI driver for XFree86 4.2.0; Felix Kuehling merged it with the UtahGLX Savage3D driver into Mesa: the Mesa import above is that code. |
| Luc Verhaegen's `~libv/mesa-dri-savage` (cgit.freedesktop.org) | a standalone build of the Mesa 7.0.3 savage driver (its only indexed page is the 7.0.3 diff); cgit answered HTTP 503 on 2026-11-22 and the Wayback Machine holds no copy. As a Mesa 7.0.3 copy it carries the same empty macros. |
| S3 "Savage4 Graphics/Video Accelerator Family Hardware Reference", April 1999 (DB046, vgamuseum.info, SHA-256 `1cc39002...c548`, 72 pages) | pins, electrical data, memory configuration, PCI/AGP, VIP and strapping; no 3D engine register chapter. |
| S3 "Savage4 E Step Information" (7/1999, SHA-256 `1216a2b2...00bd`, marked confidential) | errata only; item 29 confirms SR1B bit 3 = gamma correction (used below as corroboration only). |
| Driver pack (`SSAV1014.INF`, `ssav1179.inf`) | registry options (`GammaFor16BppModes`, `GammaFor32BppModes`, `GammaSupportEnabled`); binaries only, not usable as a source. |

No published document programs the combiner registers, so, as decision 1
requires, no combiner code was written: TextureOpCaps stays `0x0000104f`
and MODULATE2X/4X, ADDSIGNED, SUBTRACT, BLENDDIFFUSEALPHA... stay reported
unsupported through the caps and ValidateDevice (section 1).

### 5.2 Direct3D without a HAL when the GL provider refuses (decision 2)

Windows 98 creates the Direct3D object of a display driver without a
Direct3D HAL and fails only device creation. Implemented:

- Direct3D 8/9 (Wine 9 platform patch, `d3d8/directx.c`, `d3d9/directx.c`):
  `wined3d_create` retried with `WINED3D_NO3D`; the object answers adapter,
  identifier and mode queries; `GetDeviceCaps`, the `Check*` queries and
  `CreateDevice(Ex)` return `D3DERR_NOTAVAILABLE` for every device type.
  Record `load check=direct3d8:no-hal-gl-refused module=d3d8.dll`.
- Direct3D 3-7 (the authored DirectDraw keeps the process, round 1): its
  `QueryInterface` answers `IID_IDirect3D`, `2`, `3`, `7` with a Direct3D
  object of the DirectDraw object (`sdk/win32/ddraw/direct3d.c`, switched on
  by Wine's DirectDraw at the handover: `w32_ddraw_direct3d_no_hal`). It
  enumerates no device (no HAL; CiukiOS has no RGB rasterizer behind
  DirectDraw), `FindDevice` answers `DDERR_NOTFOUND` and `CreateDevice`
  `DDERR_OUTOFMEMORY` - the DDERR equivalent: Wine 9's
  `dlls/ddraw/tests/d3d.c` (164-166), run on Windows, accepts `E_OUTOFMEMORY`
  (= `DDERR_OUTOFMEMORY`) from `IDirect3D7::CreateDevice` for a HAL device
  the display cannot create and then falls back, and Wine's own NO3D path
  (`device.c d3d_device_create`) returns it. DirectDraw-only processes never
  switch it on (Worms keeps `E_NOINTERFACE`, fx-wormsrun).

### 5.3 Direct3D processes classified at start (decision 3)

`sdk/win32/ldr/loader.c`: while the process start maps the executable and
its static DLL closure, every application module (builtins excluded: Wine's
own DLLs hold these GUIDs) is scanned for `IID_IDirect3D/2/3/7` and for
imports of `d3d8.dll!Direct3DCreate8` or `d3d9.dll!Direct3DCreate9` (the
Direct3D 8/9 entry points, DirectX 8/9 SDK; Wine `d3d8.spec`, `d3d9.spec`).
The closure's `ddraw.dll` import slots are recorded instead of bound and are
bound once the closure is classified, before any DllMain (order of import
descriptors irrelevant). A Direct3D process gets Wine's DirectDraw
(`wineddraw.dll`, delay-loaded as before) for every static import, and
`LoadLibrary`/`GetModuleHandle("ddraw.dll")` name it too
(`w32_ldr_dynamic_name`, ntdll `LdrLoadDll`/`LdrGetDllHandle`), so programs
that load DirectDraw only at run time work. Wine's GL-refused fallback asks
ntdll's private `w32_ldr_authored_ddraw` for the authored module. Explicit
`ddraw-wined3d` entries decide as before (hl.exe keeps its hw.dll scope).
Records: `load check=direct3d-process:iid|d3d8|d3d9 module=<module>`,
`check=ddraw.dll:direct3d-process module=<importer>`,
`check=direct3d-process:wineddraw.dll module=ddraw.dll` (LoadLibrary).

### 5.4 Windowed hardware rendering and full-screen gamma (decision 4)

Windowed: fx-glwindow already renders a static-Mesa context into the
window's GPU region (DRI1 drawable model, `docs/design/gl-window-regions.md`):
WineD3D's windowed swapchain (GL context on the window DC, `SwapBuffers`)
takes that path when the back buffer equals the client area and the desktop
is 32 bpp. `WINED3DCAPS2_CANRENDERWINDOWED` is advertised again (upstream);
D3D9 drops the bit by definition (`d3d9caps.h` has none).

Full-screen gamma, as the X.Org Savage driver programs it: xf86-video-savage
2.3.9 enables the CLUT in the 32 bpp pixel path (`SavageWriteMode`,
savage_driver.c 2533-2538: SR1B = 18h "Enable gamma correction, set CLUT to 8
bit"; `SavageModeInit` 3817-3824 the same at depth 24) and registers
`xf86HandleColormaps(..., CMAP_PALETTED_TRUECOLOR)`, so every gamma ramp
reaches `SavageLoadPalette` (SR21/SR47 CLUT 1, 3C8h, 3C9h R,G,B; no retrace
wait on SuperSavage). 16 bpp keeps SR1B = 10h (CLUT bypassed): no hardware
ramp there upstream. Implementation (kernel structures: two bytes of lease
state, no new buffers; the B,G,R,0 table reuses the request's pinned page):

- `present_abi.h`: `W32_DISPLAY_GAMMA` with `first=W32_DISPLAY_GAMMA_HARDWARE`
  (1) asks for the ramp in the hardware; the record validator admits
  `first` 0 or 1 for GAMMA.
- `core/display_present.c`: the hardware request (and any later ramp of the
  same lease) goes to `display_present_gamma` -> the native provider's
  `lease_gamma`; accepted, the lease's software LUT returns to identity (one
  correction only, CPU frames are not corrected again); refused,
  `EOPNOTSUPP`. A new grant resets it. Record
  `[display] present_lease=gamma token=<n> path=native-clut result=<e>`.
- `drivers/video/s3savage/platform.c` `savage_display_lease_gamma`: a
  published 32 bpp lease with SR1B bits 3 and 4 set loads the 256 entries
  through the upstream `SavageLoadPalette` (registers claimed for the load
  only, as the 8-bpp lease palette); LeaveVT restores the saved colormap and
  the next mode transaction loads the unit ramp.
- opengl32 (`present.c gl_mesa_gamma_lease`): a Mesa context of a family
  with `cm_driver.lease_gamma` (Savage) sends the current GDI ramp as a
  hardware request at bind and after every new ramp or grant; accepted, it
  registers as GDI's device-ramp presenter (SetDeviceGammaRamp then
  succeeds), refused, it blocks device gamma as before. Windowed regions share
  the desktop colormap and have no device ramp.
- WineD3D: `FULLSCREENGAMMA` and `DDCAPS2_PRIMARYGAMMA` only for such a family
  (`opengl32!gl_caps_gamma`); gamma calls open `\\.\DISPLAY1`, which GDI's
  `CreateDC` now accepts as the display (Microsoft `CreateDCA`: "either
  DISPLAY or the name of a specific display device").

Windows' Savage driver also offered gamma at 16 bpp (`GammaFor16BppModes`);
no open source programs that, so 16 bpp keeps the program's own software
gamma (D3D: "If the device does not support gamma ramps in the swap chain's
current presentation mode ... no error return is given").

### 5.5 Maximum texture size (decision 5)

Mesa 7.11.2 savage passes `driCalculateMaxTextureLevels(heaps, 4 bytes per
texel, 2^11 = 2048, mipmaps 12, all_textures_one_heap=FALSE,
allow_larger_textures=0)` (`savage_xmesa.c`): the conservative limit is the
largest size of which one full mipmapped texture per unit (2 units) fits the
card and AGP heaps (`texmem.c` `fill_in_maximums`, `get_max_size`, region
granularity `driLog2((size-1)/16)`). With the trial machine's recorded heaps
(`[3d] mesa heaps`: card 7.4-13.3 MiB, AGP 16 MiB at agp=on, the default)
that is **1024** at every recorded mode (512 only at 800x600x32/D24 with AGP
off); 2048 needs 21.3 MiB per texture and never fits. The Windows driver's
2048 comes from its own texture management; the driver stays upstream. The
host fixture used an 11 MiB card heap and no AGP heap (512); it now models
the trial layout (heap of the 640x480x16 record, the 16 MiB AGP heap of every
real client, none for the capability QUERY): D3D7/8/9 report 1024.

## 6. Round 3: lead decisions of 2026-11-22 (23:50)

### 6.1 The QEMU D3D7 failure of image 382f030d (item 0)

The run (`acc-d3dsav` on image `382f030d`, integration `fa8e820fc` with round
1 only) did not hang in a Direct3D call. Its serial log shows, in order:

- `load check=ddraw.dll:direct3d-client module=d3dsav.exe` and
  `ddraw.dll:wineddraw.dll-delayed`: round 1's automatic Direct3D-client
  selection bound the program's `ddraw.dll` import to Wine's DirectDraw.
  `[win32] start ... shims=` lists only SHIMS.INI / AppCompat shims
  (`src/kernel/proc/win32/diagnostics.c`, the configured mask); the Direct3D
  selection is a loader decision recorded by the `load check=` lines, so an
  empty list there is expected. `assets/win32/SHIMS.INI` has no entry that
  matches `d3dsav.exe` (only `shim-fixture.exe` and `hl.exe`).
- `delay-load:DirectDrawCreateEx module=wineddraw.dll`, the software GL
  provider's capability context (`[gl] path=mmx-sse1 phase=select
  reason=target_unqualified`), then `direct3d:authored-fallback-gl-refused`:
  QEMU has no nominated Mesa driver, WineD3D was refused and the authored
  DirectDraw took the process, as designed.
- `[d3dsav] path=fallback api=7 reason=no-direct3d hr=80004002` (round 1's
  authored DirectDraw had no Direct3D object), then `[win32] crash ...
  code=c0000005 module=d3dsav.exe+00003082` and the Windows 98 fault dialog
  ("has performed an illegal operation"), which waits for the user: no RESULT
  line within the 600 s step.

The fault is in the program: its fallback branch released `dd7` without
clearing it, and `close7` then called `IDirectDraw7::RestoreDisplayMode`
(vtable slot 19) on the freed object. The round 1 source rebuilt today gives
the same PE (SHA-256 `ed819653...6dbb`), whose instruction at RVA `0x3082` is
`movl (%eax),%ecx` before `call *0x4c(%ecx)`, with `eax` the freed object.
Round 2's no-HAL Direct3D object no longer takes that branch, but the defect
is fixed in the program for every branch (`RELEASE` clears the pointer
first; `RestoreDisplayMode` only after a successful `SetDisplayMode`).

Every run of `d3dsav.exe` is now bounded and reports its end:

- a top-level exception filter (`SetUnhandledExceptionFilter`; kernel32
  runs it before the fault dialog, `sdk/win32/ntdll/exception.c`
  `UnhandledExceptionFilter`) writes `RESULT fail stage=exception code=...
  address=... last=<stage>` and ends the process;
- a watchdog thread writes `RESULT fail stage=watchdog last=<stage> ms=...`
  after 120 s + 500 ms per frame (180 s for the 120-frame acceptance runs,
  below the 600 s outcome step) and ends the process;
- both end it with `TerminateProcess(GetCurrentProcess())` (no DLL detach
  while another thread may hold the loader or a DirectDraw lock), falling
  back to `ExitProcess`; `last=` names the API stage entered last;
- the acceptance steps after `start` fail at once on
  `[win32] crash pid=<<d3d_pid>>` or a `RESULT fail` line instead of waiting
  for their timeouts.

Running `d3dsav.exe` through the real loader on the H1 adapter (the first
H1 run since round 1) found a second, round 2 defect: the start-closure
classification binds the deferred `ddraw.dll` IAT slots after `load_one`
has already given each image its final protection, and `w32_pe_write`
reopens pages only when the global services map images themselves (their
`image` hook; the i386 adapter has none, the CiukiOS services do). The IAT
of a lld-link or MSVC program lies in `.rdata`, so the H1 run faulted in
`w32_put32` (`c0000005`, IAT slot `0x00407818`). `bind_deferred` now opens
the slot's pages through the services that protected them (`open_slot`,
read/write/execute as `writable()` does) and restores the final protection
afterwards. The loader test gained an executable whose IAT is in a read-only
section (`d3dro.exe`); it faulted (SIGSEGV) before the change.

H1 evidence (`tests/host/win32/d3d9/test_d3dsav.py`, adapter without a
render3d service, so the GL provider refuses WineD3D): `7 2`, `7 2 w`,
`8 2` and `8 2 w` each end with `RESULT pass path=fallback`, D3D7 through
`direct3d-process:iid`, `ddraw.dll:direct3d-process`,
`direct3d:authored-fallback-gl-refused`, `direct3d:no-hal`,
`direct3d:create-device-no-hal` and `createdevice=8007000e`, D3D8 through
`direct3d8:no-hal-gl-refused` and `createdevice=8876086a`; the guard
self-test arguments (`x`: a write to address 0, `h`: a 2 s watchdog) end
with `RESULT fail stage=exception code=c0000005 ... last=selftest-fault`
(exit 3) and `RESULT fail stage=watchdog last=selftest-hang ms=2001`
(exit 4). The acceptance cases never pass these arguments.

### 6.2 Windowed Direct3D 7 (item 1)

`d3dsav.exe 7 [frames] w` and the Savage fixture (`--windowed --version 7`)
follow the DirectX 7 SDK windowed framework (`d3dframe.cpp`
`CreateWindowedBuffers` / `ShowFrame`): `SetCooperativeLevel(DDSCL_NORMAL)`,
a primary surface with a clipper on the window, an offscreen
`DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE` render target of the client size
(desktop format) with its Z buffer, `CreateDevice(IID_IDirect3DHALDevice)`,
and per frame `Blt(client rectangle in screen coordinates, target, NULL,
DDBLT_WAIT)`. `DDCAPS2_CANRENDERWINDOWED` is required first.

On the Savage model the frames render without GL errors and reach the screen
as window presents (fx-glwindow GPU region), with two findings:

1. **Legacy texture-environment state after a blit (fixed).** The round 1
   patch made `sampler_texdim` (`wined3d/utils.c`) activate the stage's
   texture dimensions unconditionally. When a blit has dirtied a sampler and
   the stage's colour operation in the same draw (WineD3D's ffp blitter
   invalidates them), `tex_colorop` disables `GL_TEXTURE_2D` for a legacy
   mode that ignores the texture (`set_tex_op`: `SELECTARG2(DIFFUSE)` gives
   mode 0) and `sampler_texdim`, applied after it, enabled it again: frame 6
   of the windowed scene drew stage 0 with the previous `GL_DECAL`
   environment. In legacy mode `sampler_texdim` now follows the same
   `wined3d_ffp_legacy_texenv_mode` decision. This affects every Direct3D
   program on Savage, SiS 300 and Rage 128 that mixes blits (HUDs, 2D
   overlays) with 3D, full screen as well.
2. **Per-frame render-target readback (measured; decision below).** These
   DRI1 families have no FBOs, so WineD3D runs in backbuffer offscreen mode:
   the offscreen target is drawn in the window drawable's back buffer, and
   when the Blt makes the window's front buffer the target,
   `wined3d_context_gl_setup_target` saves the old target into its texture
   (`texture2d_load_fb_texture` -> `glCopyTexSubImage2D`, which Mesa 7.11
   implements as `_mesa_meta_CopyTexSubImage2D`: swrast `ReadPixels` of the
   colour attachment; Mesa savage has no hardware CopyTexImage,
   `savagestate.c`), then the ffp blitter draws that texture to the front
   buffer. The fixture scopes and counts the reads: 1,843,200 attachment
   bytes per Blt for a 320x240x32 target (the span model maps the colour,
   back and depth planes for each swrast access, two accesses per Blt). The
   Windows 98 Savage driver blits the offscreen target in video memory.
   Full-screen Direct3D 7 (the bound flip chain) and windowed Direct3D 8/9
   (`SwapBuffers` of the swapchain back buffer) have no such readback.

### 6.3 Proposal for a readback-free windowed Direct3D 7 present (lead decision)

The full-screen chain already binds DirectDraw allocations to the drawable's
planes (`wined3d_swapchain_bind_drawable`, selected-plane present through
`opengl32!gl_present_source`). A windowed counterpart would bind the device's
render target, when it is the window's client size in the swapchain format,
to the drawable's back buffer, and turn a `Blt(primary, client rectangle,
target, NULL, DDBLT_WAIT)` without stretch, keys or effects into a
selected-plane present of `GL_BACK` (opengl32 already sends it to the
window's region: `cm_device_present_window(CIUKI_DRM_BACK)`, the DRI1 blit of
the back buffer to the window). Other blits keep the upstream route. Open
points before code: (a) a bound target lives in `GL_BACK`, where backbuffer
offscreen mode also draws every other offscreen render target, so a program
that switches render targets corrupts it (the full-screen chain has the same
limit today); (b) once a context has selected a plane,
`mesa_independent_planes` stops `glFlush` from presenting the front buffer,
so the upstream route then needs the swapchain front buffer bound to
`GL_FRONT` and presented the same way; (c) families without window presents
fall to the RAM path either way.

## 7. Round 4: lead decision of 2026-11-23 (01:00)

### 7.1 Windowed Direct3D 7 target bound to the window drawable (decision 1)

Implemented as proposed in 6.3, with the open points resolved as follows.
Change list: `third_party/wine9-d3d/README.md` (round 4).

**Binding.** `d3d_device_init` (DirectDraw `device.c`) binds the target of a
hardware device on a non-exclusive DirectDraw when it is an offscreen 3D
surface (not primary, front, back, flip, texture, Z, overlay or system
memory): `wined3d_swapchain_bind_window_target` accepts a windowed swapchain
in backbuffer offscreen mode, a GPU render-target texture of the window's
client size in the swapchain format, and a window drawable whose family
presents windows on the GPU. The texture becomes the drawable's back buffer
(`ciuki_drawable_buffer = GL_BACK`, attached to the swapchain: WineD3D renders
it onscreen, without the offscreen y flip). Records:
`[win32] load check=direct3d:window-target-bound module=wineddraw.dll` (or
`...-unavailable`). Releasing the device unbinds it (contents read into
system memory first, rows flipped as upstream reads an onscreen buffer); a
swapchain retirement (`ddraw_destroy_swapchain`, `wined3d_swapchain_cleanup`)
unbinds it too.

**Present: the drawable's own swap, not a selected plane.** A `Blt` to the
non-exclusive primary whose clipper names the swapchain window, of the whole
bound target to exactly the window's client rectangle in screen coordinates,
without stretch, keys, effects or flags other than `DDBLT_WAIT`,
`DDBLT_ASYNC`, `DDBLT_DONOTWAIT` (the DX7 SDK `ShowFrame`), is
`wined3d_swapchain_present_drawable`: WGL `SwapBuffers` of the window
drawable, i.e. Mesa's `savageSwapBuffers` (`savageioctl.c` 440-474,
`SAVAGE_CMD_SWAP`) whose DRM dispatch is one BCI rectangle copy of the back
plane into the front plane (Linux `savage_state.c` `savage_dispatch_swap`
908ff., ROP 0xCC), then the kernel's copy of the front plane into the
window's visible boxes (`savage3d_owner.c` `mesa_present_window`,
fx-glwindow). 6.3 proposed presenting `GL_BACK` as a selected plane instead;
that was not done because (1) the kernel repaints an exposed window from the
front plane (`core/display_drawable.c` 233-236: "The intact front plane holds
the last swapped frame"), which a back-plane present would leave stale, and
(2) a selected plane sets `mesa_independent_planes`, after which `glFlush`
no longer presents the front buffer that DirectDraw's upstream route
(partial `Blt`s, `Lock`/`GetDC` of the primary, colour fills) draws into:
open point (b) of 6.3 disappears with the swap. The cost is one more
copy in video memory (back to front plane) per frame; no attachment is read
either way. The DRI1 swap is a copy, so the back plane (the target) stays
intact and WineD3D keeps its drawable copy current. After the swap the
swapchain front buffer's drawable is its only current location, as after
upstream's own swap. The present keeps the clipper's window
(`wined3d_swapchain_set_window` would otherwise return to the device window).
First use recorded: `check=direct3d:window-present`. Anything else keeps
the upstream route.

**Render-target switching (open point a).** In backbuffer offscreen mode
WineD3D draws every offscreen target, and every blit or clear whose
destination is an offscreen surface, in `GL_BACK`
(`wined3d_context_gl_get_offscreen_gl_buffer`). `wined3d_context_gl_setup_target`
therefore reads a bound window target whose drawable copy is current into
its texture before any target drawing into `GL_BACK` becomes current (also
when the window target is not the current target, e.g. after a front-buffer
blit), as upstream reads an offscreen target into its texture when it is
left; the read uses the context's drawable as its render target, without a
nested context acquisition. The system-memory copy is dropped afterwards
(unless mapped) so the next clear stays on the GPU (`blitter_use_cpu_clear`
clears a DirectDraw surface's pinned system memory when that copy is
current). Drawn or presented again, the target is drawn back from its
texture. The read happens when WineD3D next uses another target (a clear
or a draw acquires the context with it), not at `SetRenderTarget`.

**Families without window presents (open point c).** `sdk/mesa`
`cm_driver.window_present` (Savage 1: the kernel's Savage owner is the only
driver with `present_window`) is answered by `opengl32!gl_present_source(dc,
0)` on a window drawable, without selecting a plane; WineD3D's binding probe
asks it. Refused (any other family, a 16 bpp desktop where the window has no
Mesa context, a target not of the client size), the target stays an
offscreen target and every `Blt` keeps the upstream route of round 3.

**Limits.** Wine's copy of the primary is not written by the hardware
present, so reading the primary's window rectangle (`Lock`, `GetDC`, a `Blt`
from the primary) returns what DirectDraw last wrote through its upstream
route; on Windows 98 the primary is screen memory (the same class of limit
as gl-window-regions.md, "Desktop features that read its RAM frame"). Only
the device's creation target is bound (a later `SetRenderTarget` to another
window-sized surface keeps the upstream route); one target per swapchain. A
resized window (client size no longer the target's) keeps the upstream route
per `Blt`; its Mesa context is bound to the old drawable size (fx-glwindow
limit). Depth: in this mode every target uses the drawable's depth buffer
(upstream).

**Measured on the T23 model** (the Savage host fixture with the trial
machine's card and AGP heap layout, Mesa 7.11.2 savage, copied Linux DRM
verifier; packets and span-model attachment bytes, not bus timings):

| Windowed D3D7, per `Blt` | 320x240 | 640x480 |
| --- | --- | --- |
| round 3 (upstream route; now `--no-window-present`) | 1,843,200 attachment bytes read, 2 swrast span accesses, 0 swaps, 1 window present | 7,372,800 bytes, 2 span accesses |
| round 4, bound | 0 bytes, 0 span accesses, 1 back-to-front swap copy, 1 front-plane window present | 0 bytes, 0 span accesses, 1 swap, 1 present |
| render-target switch (texture drawn, then the window target) | 1,843,200 bytes once (both targets read, as upstream for the texture) | 7,372,800 bytes once |
| device release (unbind) | 921,600 bytes once | 3,686,400 bytes once |

The span model maps the colour, back and depth planes for every swrast
access, so the bytes are an upper bound of what the CPU reads through the
aperture; the trial machine's `d3dsav.exe 7 600 w` gives the frame timings
and its `[gl] mesa frame=` records the software spans per frame.

Sources: Wine 9.0 (prepared tree) `dlls/wined3d/context_gl.c`
`wined3d_context_gl_setup_target`, `wined3d_context_gl_acquire`,
`wined3d_context_gl_get_offscreen_gl_buffer`; `surface.c`
`texture2d_read_from_framebuffer`, `texture2d_load_fb_texture`; `texture.c`
`wined3d_texture_load_drawable`, `wined3d_texture_gl_load_texture`,
`blitter_use_cpu_clear`, `ffp_blitter_clear_rendertargets`; `cs.c`
`wined3d_cs_exec_present`; `swapchain.c` `wined3d_swapchain_set_window`,
`swapchain_gl_present`; `dlls/ddraw/surface.c` `ddraw_surface_blt_clipped`,
`ddraw_surface_update_frontbuffer`, `ddraw_surface7_SetClipper`;
`ddraw.c` `ddraw_attach_d3d_device`; `device.c` `d3d_device_init`. Mesa
7.11.2 `drivers/dri/savage/savageioctl.c` `savageSwapBuffers`. Linux v6.1
`drivers/gpu/drm/savage/savage_state.c` `savage_dispatch_swap`
(`third_party/linux-savage-drm`). CiukiOS `src/kernel/core/display_drawable.c`,
`src/kernel/drivers/video/s3savage/savage3d_owner.c` `mesa_present_window`,
`docs/design/gl-window-regions.md`. Windows 98 Resource Kit
(`build/rskt/wrkc12_1.htm`, "Overview of Multimedia"): DirectDraw provides
"direct access to bitmaps in off-screen display memory as well as extremely
fast access to the blitting and buffer-flipping capabilities of a computer's
video adapter". DirectX 7 SDK windowed framework (`d3dframe.cpp`
`CreateWindowedBuffers`/`ShowFrame`), as round 3.

## 8. Round 5: lead decisions of 2026-11-23 (02:20)

### 8.1 Window drawables refused on families without window presents (decision 1)

Before: on a family whose kernel DRM driver has no `present_window` (every
family but Savage: Matrox, i810, Unichrome, Rage 128, SiS, 3dfx, Mach64,
Radeon, nouveau; `test_presenter_display.test_window_present_families` reads
every kernel `drm_driver` table), opengl32 obtained the window's GPU region,
the window drawable's DRM client opened, and every swap then failed with
`EOPNOTSUPP` (`drm.c drm_present_window`): the window showed nothing.

Now:

- Kernel. `drm.c drm_window_open_refused(service)` is true when the bound
  family has a DRM driver without `present_window` (false without any DRM
  driver: `drm_dispatch` refuses that OPEN itself). `core/display_drawable.c
  display_drawable_drm_control` refuses a window drawable's `CIUKI_DRM_OPEN`
  with `EOPNOTSUPP` after the existing checks (authority `EACCES`,
  generation `ENODEV`, size `EOPNOTSUPP`), counts it on the drawable (the
  `refused=` field of its destroy record) and writes one record:
  `[display] drawable=refused pid=<n> handle=<n> request=open error=-95
  reason=no-window-present`. QUERY (capability probing) and lease clients
  are unchanged. No ABI change (no new constant, call or message; the error
  is the one a size mismatch already returns).
- opengl32 (`mesa.c gl_mesa_bind`, `present.c gl_mesa_window_refused`).
  `EOPNOTSUPP` is a final answer (only `EBUSY`/`ETIMEDOUT`/`EAGAIN` are
  retried), so the HGLRC stays on the software provider (the provider choice
  is permanent per HGLRC); the GPU region is given back at once (USER action
  0, the desktop recomposes it from RAM) instead of staying granted and
  unused; records `[gl] mesa phase=open result=refused error=-95 attempts=1`
  and `[gl] provider=software reason=window-open error=95 c=<n> width=<w>
  height=<h> bpp=32`. Frames reach the window like any software window
  (`gl_present`: `StretchDIBits` + damage).
- 16 bpp windows never ask for a region (fx-glwindow: XRGB8888 contexts
  only), so i810, Mach64 and the Voodoo3 at 16 bpp keep `reason=window`
  without any OPEN; the kernel would refuse one.
- Windows model: an OpenGL ICD that cannot draw into a window leaves it to
  the generic implementation (Microsoft, *PIXELFORMATDESCRIPTOR*,
  `PFD_GENERIC_FORMAT`: "The pixel format is supported by the GDI software
  implementation, which is also known as the generic implementation.";
  https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor).
- Direct3D on those families. WineD3D's GL context of a windowed device
  lands on the software provider, which the platform patch rejects
  (`context_gl.c`: a context whose `GL_VERSION` lacks "Mesa" is invalid, so
  that caps measured on Mesa never run on another provider): windowed device
  creation fails instead of presenting nothing; full-screen Direct3D is
  unchanged. The caps still advertise windowed rendering (WineD3D
  `directx.c`: `WINED3DCAPS2_CANRENDERWINDOWED`, D3D8's
  `D3DCAPS2_CANRENDERWINDOWED`, DirectDraw's `DDCAPS2_CANRENDERWINDOWED`,
  "The driver is capable of rendering in windowed mode.", Microsoft *DDCAPS*,
  https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddcaps_dx7):
  see 8.3.

Tests: `tests/host/display_drawable_test.c` (the real module: refusal, no
dispatch, one record, drawable kept, order of checks, Savage-like family
dispatched); `test_presenter_display.test_window_present_families` (every
kernel table: only `s3savage` presents windows; the WGL tests' mirrored
tables agree; each family has its windowed case); the WGL host tests of
every family (`tests/host/mesa_window_refusal.h`, the kernel rule applied with
the real `drm.c` helper on each family's driver table: real tables for
i810, Mach64, Rage 128, Radeon, 3dfx and nouveau's kernel module, mirrored
for MGA, SiS, Unichrome and the nouveau WGL model): no DRM client, region
given back, both records, a software frame read back and composed into the
window); `mesa_wgl_test.c` (Savage still binds the window; the same window
with Savage's table minus `present_window` takes the refusal); the D3D
fixture's window authority (`mesa_boundary.c`) applies the rule too.

### 8.2 Host checks from fx-anim3d (decision 2)

- `test_display_driver_names` (DM12) flagged `apps/desktop/anim3d_mesa.c`
  `.name="mesa-savage"`. The check is right: generic desktop code names no
  family. The name is never read (`anim3d.c`); the family is the file's
  adapter registry (`cm_drivers`: Savage alone) and the kernel's QUERY. Now
  `.name="mesa"`.
- `test_mesa_sdk` flagged `apps/desktop/build_desktop.py`. Its assertion
  (fx-q3cpu round 6, `docs/validation/fx-q3cpu.md` 12.6: no native program
  links `sdk/mesa`, because the native configuration is upstream's POSIX one)
  stopped holding when fx-anim3d linked the native static Mesa into the
  desktop, and the risk it guarded is real: that configuration had
  `MAX_WIDTH` 16384 (frames `_swrast_CopyPixels` 327,980 bytes, `zoom_span`
  263,880, `_mesa_convert_colors` 262,260, `_swrast_read_rgba_span` 262,168,
  `_swrast_Accum` 196,824; the PE build had swrast frames over 4 KiB of
  1,979,960 bytes together under the same limits, 12.6) while a native
  thread has a 1 MiB stack (`abi.h` `CIUKI_MAIN_STACK_BASE`..`LIMIT`,
  `CIUKI_THREAD_STACK_DEFAULT`). Fix, as upstream does for 1 MiB Windows
  stacks: native SDK builds force-include `sdk/mesa/compat/sdk_limits.h`,
  which reads Mesa 7.11.2 `main/config.h` once with `WIN32` defined
  (153-167: `MAX_WIDTH`/`MAX_HEIGHT` 4096, 13/9/13 texture levels,
  rectangles 4096), as `compat-pe/pe_config.h` does for the PE build; host
  builds keep the POSIX values. Measured (`build/codex/mesa-sdk`, SDK
  recipe with `-fstack-usage`): largest frame 135,208 bytes
  (`_mesa_optimize_program`, the shader compiler), swrast 23 functions over
  4 KiB together 510,184 bytes, largest 82,220 (`_swrast_CopyPixels`), every
  frame static. The desktop calls Mesa from its main thread (`anim3d.c`
  creates no thread), whose 1 MiB stack has a 3 MiB guard reservation below
  (`proc/thread.c allocate_stack`). `MAX_WIDTH` 4096 stays above the desktop
  client's bound (`CM_COMP_MAX_WIDTH` 2048, `cm_device_open` 2048). The test
  now allows exactly the listed native users with their reasons
  (`NATIVE_USERS`) and asserts the limits and the frame bound (at most half
  of a native thread's stack).

### 8.3 Open: windowed caps per family

The bit is the driver's statement that it can render in windowed mode
(`DDCAPS2_CANRENDERWINDOWED`, `D3DCAPS2_CANRENDERWINDOWED`, 8.1); a program
that reads it can choose full screen instead of failing at windowed device
creation. WineD3D advertises it on every family (round 2). To report it only where `cm_driver.window_present` holds
(Savage) needs a fifth private opengl32 export for WineD3D's adapter probe
(`gl_caps_window(HDC)`, beside `gl_caps_gamma`), a platform-patch change in
`directx.c` (Caps2 and the DirectDraw caps2) and the PE re-record; not done
without the lead's decision (report).

Approved by the lead on 2026-11-23 03:25 and implemented in round 6 (9.1).

## 9. Round 6: lead decisions of 2026-11-23 (03:25)

### 9.1 Windowed rendering reported per family (decision 1)

A windowed Direct3D device reaches the screen only through the window's GPU
region, which only a family whose kernel driver presents windows has
(Savage, 8.1), and only for a desktop of the region's depth (32 bpp:
XRGB8888 contexts, `gl-window-regions.md` Limits). Elsewhere its GL context
lands on the software provider, which WineD3D rejects. What a program reads
before it chooses:

- Direct3D 7: `IDirectDraw7::GetCaps` `DDCAPS2_CANRENDERWINDOWED`, "The
  driver is capable of rendering in windowed mode." (Microsoft, *DDCAPS*,
  https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddcaps_dx7).
- Direct3D 8: `D3DCAPS8.Caps2` `D3DCAPS2_CANRENDERWINDOWED` (0x00080000, Wine
  9 `include/d3d8caps.h`). The DirectX 8 SDK framework (`D3DApp.cpp`,
  "Copyright (c) 1998-2000 Microsoft Corporation", `BuildDeviceList`, read in
  a copy at https://github.com/ddionisio/homies/blob/master/GraphicsX/d3dapp.cpp)
  sets `bCanDoWindowed` only with
  `bFormatConfirmed[0] && (pDevice->d3dCaps.Caps2 & D3DCAPS2_CANRENDERWINDOWED)`,
  picks a windowed default device only among those and otherwise creates the
  device full screen (`m_d3dpp.Windowed = pDeviceInfo->bWindowed`).
- Direct3D 9 has no such bit (Wine's `d3d9/device.c` masks it out of
  `Caps2`); a windowed application "should call IDirect3D9::CheckDeviceType
  to determine if the device can support rendering to a back buffer of the
  specified format while in desktop mode" (Microsoft, *Selecting a Device
  (Direct3D 9)*, https://learn.microsoft.com/en-us/windows/win32/direct3d9/selecting-a-device),
  and `D3DERR_NOTAVAILABLE` is its answer when "hardware acceleration is not
  available for the specified formats" (*IDirect3D9::CheckDeviceType*,
  https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3d9-checkdevicetype).
  Direct3D 8 reaches the same WineD3D function.

Implementation:

- opengl32 (`sdk/win32/opengl32/mesa.c`): the fifth private WineD3D entry
  `gl_caps_window(HDC)`, over the current read-only capability context of
  that DC as `gl_caps_gamma`: 1 when the nominated family's Mesa adapter has
  `cm_driver.window_present` (Savage) and `GetDeviceCaps(dc, BITSPIXEL)` is
  at least 24. opengl32 imports `GetDeviceCaps` from GDI32
  (`scripts/win32/opengl32.py`).
- WineD3D (platform patch): `adapter_gl.c` stores the answer as
  `wined3d_adapter.ciuki_window_rendering`; `directx.c` sets
  `WINED3DCAPS2_CANRENDERWINDOWED` and `WINEDDCAPS2_CANRENDERWINDOWED` only
  with it, and `wined3d_check_device_type` answers `windowed` without it with
  `WINED3DERR_NOTAVAILABLE`; `swapchain.c` `wined3d_swapchain_gl_init`
  refuses a windowed swapchain without it before any context or window
  region is asked for (D3D8/9 `CreateDevice` and `CreateAdditionalSwapChain`:
  `D3DERR_NOTAVAILABLE`). The DirectDraw emulation adapter (NO3D, GDI
  presentation) keeps the upstream bit.
- DirectDraw (platform patch): with the windowed swapchain refused at
  `SetCooperativeLevel(DDSCL_NORMAL)` (which upstream logs and still answers
  `DD_OK`), `d3d_device_create` answers `DDERR_OUTOFMEMORY`, upstream's answer
  for a DirectDraw without 3D just above it, instead of creating a device
  with no GL context that would draw nothing; primary and offscreen surfaces
  are still created. `ddraw_attach_d3d_device` destroyed `window` when the
  swapchain failed, which is the application's own window unless ddraw had
  created a hidden one (Wine 9 `dlls/ddraw/ddraw.c`); it now destroys only
  its hidden window. That path was already reachable before this round
  wherever a windowed swapchain could not get a Mesa context (Savage on a
  16 bpp desktop since fx-glwindow; every other family since round 5).
- A program that tries anyway and then takes the frameworks' fallback (full
  screen on the same DirectDraw or Direct3D object) renders normally.

Records: the PEs (`config/wine9-d3d.json`): `wined3d.dll`
`a10ce786ba4c81f5d656da700952c2750d7153ecbd26be39c7fbbc956f824c6b`,
`ddraw.dll` (staged `wineddraw.dll`)
`dd23a71173a2daf2acb04f5692a90ee5b27f4c8bd7920d7f7e5b8795187e2d79`, bases and
sizes unchanged, `d3d8.dll`/`d3d9.dll` unchanged; patch
`61958ef592e5a16f86bab85d7edcab9b9f42f9148f82e8b65e9b99d10d89b83d`, recipe
`93672dbdfd73d24a6eb06e1865cddd8dd3316660beb42176173ef9a653734691`; two builds
(archive + patch, prepared) byte-identical. `config/wine-upper.json` is
unchanged (no fx-winerecord step needed).

Tests: the D3D fixture runs a windowed case on each of its families
(`tests/host/win32/d3d9`: `build.py --driver <f> --windowed`; the five
non-Savage boundaries now model a captioned window, its GPU region and the
kernel's round 5 refusal, `window_family.inc`): Savage at 32 bpp reports the
bits, `CheckDeviceType` windowed `D3D_OK` and keeps every round 2-5 windowed
path; Savage at 16 bpp, Matrox, i810, SiS, Unichrome and Rage 128 report
neither bit, answer `CheckDeviceType` windowed `D3DERR_NOTAVAILABLE`, refuse
`CreateDevice` (D3D7 `DDERR_OUTOFMEMORY`, D3D8/9 `D3DERR_NOTAVAILABLE`) with
no GPU client and no window region asked, and then run the whole scene full
screen on the same objects (`test_d3dsav.WindowedCapsTests`). Full-screen
runs check the bits on every family. `test_presenter_display` checks that
the Mesa adapters with `window_present` are exactly the kernel families
with `present_window`; the Savage WGL test checks `gl_caps_window` 1 at
32 bpp and the Rage 128, i810 and 3dfx WGL tests 0 (their DRM models answer
the read-only `QUERY`; the Savage model now does too, as the kernel's open
does).

Found while testing (not changed, report): on Mach64, releasing a read-only
capability context (`wglMakeCurrent(NULL, NULL)`) runs `mach64DDFlush` ->
`mach64FlushDMALocked` (Mesa 7.11.2 `mach64_dd.c` 89, `mach64_ioctl.c` 842),
which exits the process when the read-only device refuses the flush. WineD3D's
adapter probe releases exactly such a context, so a Direct3D process on a
Mach64 would exit at `Direct3DCreate*`/`DirectDrawCreate`.

### 9.2 Native Mesa limit from a measured stack budget (decision 3)

The desktop calls Mesa only from its main thread (`anim3d.c` ->
`anim3d_mesa.c` -> `sdk/mesa/compositor.c`, no thread), whose stack is 1 MiB
(`abi.h` `CIUKI_MAIN_STACK_BASE`..`CIUKI_MAIN_STACK_LIMIT`). The worst-case
chain is measured by `tests/host/stack_budget.py` in i686 frame sizes of the
exact SDK code (`-fstack-usage` of the SDK Mesa build and of the desktop's
100 units compiled with the SDK flags; the 4-byte return address, which
`-fstack-usage` leaves out, added per frame: `_mesa_problem` is
`push ebp; push esi; sub $0xfa8` = 4,016 bytes in both):

| Part | Bytes | How |
| --- | ---: | --- |
| desktop `main` -> an `anim3d.c` function | 69,692 | static direct-call graph of the desktop's units; its 13 recursive components each charged with all their frames once (one of 137 functions: the modal service loops) |
| backend (`anim3d_mesa.c`) + `exchange` | 52 | largest backend frame and the DRM exchange callback |
| Mesa | 238,388 | the larger of the two rows below |
| - executed paths + every direct call from them | 87,556 | host replay of the desktop's animation stream (`mesa_anim3d_test.c`) through Mesa built with `-finstrument-functions` and the native limits: 2,523 caller->callee pairs (GL dispatch, tnl pipeline and driver tables included), joined with the i686 objects' direct calls (1,928 functions); deepest: `cm_comp_draw` ... `savageFallback` -> `_swrast_flush` -> `_swrast_write_rgba_span` (16,536) -> `_mesa_convert_colors` (65,652) -> `_mesa_problem` |
| - software fallback | 2,444 + 235,944 | deepest executed chain (`cm_comp_open` -> `savageCreateContext` -> `driCalculateMaxTextureLevels`) plus the deepest static chain from any swrast/swsetup/tnl entry (`_swrast_CopyPixels` 82,220 -> `zoom_span` 67,272 -> `_swrast_write_rgba_span` -> `_mesa_convert_colors` -> `_mesa_problem`) |
| libc | 4,716 | SDK archives, prologue frames and direct calls, from the 60 external functions those Mesa functions call (deepest from `vsnprintf`; printf internals one recursive component) |
| **worst case** | **312,848** | 735,728 bytes (70 %) of the 1 MiB stack free; every frame on these paths static |

Tools: clang `-fstack-usage` "Emit .su file containing information on
function stack sizes"; a `static` record means "a fixed number of bytes are
allocated for the frame on function entry" (GCC, *Developer Options*,
https://gcc.gnu.org/onlinedocs/gcc/Developer-Options.html; clang,
https://clang.llvm.org/docs/ClangCommandLineReference.html). clang
`-finstrument-functions` "Generate calls to instrument function entry and
exit", before inlining (`-finstrument-functions-after-inlining` is the
variant after it); GCC: `__cyg_profile_func_enter(void *this_fn, void
*call_site)`, "This instrumentation is also done for functions expanded
inline in other functions" (*Instrumentation Options*,
https://gcc.gnu.org/onlinedocs/gcc/Instrumentation-Options.html). So the
host run sees every source-level call, and a function the i686 build inlines
costs nothing of its own (its frame is in its caller's). The host hook is
`tests/host/stack_trace_hook.c`.

Decision: the native configuration keeps Mesa's Windows limits (8.2,
`MAX_WIDTH` 4096): with upstream's POSIX 16384 the same swrast frames are
about four times larger (`_swrast_CopyPixels` 327,980, `zoom_span` 263,880,
`_mesa_convert_colors` 262,260, 8.2) and the fallback chain alone would pass
900 KiB. The half-stack rule on the sum of swrast frames (round 5) is not
needed by the measured chain and is replaced in `test_mesa_sdk` by the budget:
worst case <= stack - 256 KiB, no dynamic frame on the measured paths, every
external resolved in the SDK archives. The 256 KiB margin is for what the
measurement does not see: recursion deeper than one level of a recursive
component (the desktop's modal loops), frames pushed by the kernel on the
user stack at signal delivery (`proc/sigframe.c` `sigframe_build` places the
frame at `user_esp - sizeof(*frame)`, no alternate stack), and later Mesa,
libc or compiler changes, which `test_mesa_sdk` re-measures. The executed paths alone use 2,444
bytes in Mesa: the hardware path never reaches swrast (no fallback,
`mesa_anim3d_test.c`).

## 10. Round 7: lead decisions of 2026-11-23 (05:00)

### 10.1 acc-d3dsav-d3d8 on QEMU: `outcome` after the RESULT line (item 0)

Run `e50fc996` (image `aa926f0b`, rounds 1-3): the program wrote
`[d3dsav] path=fallback api=8 reason=no-hal-device createdevice=8876086a`
and `[d3dsav] RESULT pass path=fallback api=8` and exited 0, yet the case
failed: the `gamma` step's wait had the RESULT line as an alternative
(`gamma=hardware ...|RESULT pass path=fallback api=8`), matched it, and moved
the cursor past it, so `outcome` waited 600 s for a line that was behind it.
The fallback path has no device and no gamma record; that step belongs to
the hardware path only.

Fix in the runner (`scripts/test/acceptance.py`) and the suite:

- `when` (new step key): maps variables captured by earlier waits to
  line-anchored patterns; the step runs only when every value matches,
  otherwise it is `skipped` and not counted (as `unless`); a variable never
  captured leaves it `not_run`. Validated: the variable must be captured by
  an earlier wait, patterns are anchored, compile and take no placeholders.
- `since` accepts the name of an earlier step besides `cursor|boot|case`:
  the wait searches from that step's window (its first line), so a line an
  earlier step's alternative already passed is still found. The keywords
  keep their meaning and come first.
- `acc-d3dsav.json`: each `device-or-no-hal` step captures `d3d_device`; the
  d3d8 `gamma` step waits only for `gamma=hardware readback=1 caps2=...` and
  runs `when` `d3d_device` is `^device8 `; every `outcome` searches `since`
  `program` (the program's start).

Host evidence (`tests/host/test_acceptance.py`): `PathConditionTests` (the
two keys, their validation, the e50fc996 model with and without `since`),
`D3dsavSuiteTests` (the three real cases replayed over the records of the
QEMU runs 48fc5683, e50fc996 and 86b11673 and over the Savage path's
records; the round 6 `gamma` step reproduces the 600 s timeout; on the
hardware path the gamma record stays required).

### 10.2 Windowed Reset on families without windowed rendering (decision 1)

A full-screen Direct3D 8/9 device `Reset` with `Windowed` TRUE on an adapter
without `D3DCAPS2_CANRENDERWINDOWED` (round 6: every family but Savage at
32 bpp) now fails with `D3DERR_INVALIDCALL` in `d3d8_device_Reset` and
`d3d9_device_reset` (Reset and ResetEx), after the presentation parameters
are converted and before the streaming buffers, the state block, the
swapchain, a resource or the window change (`wined3d_device_get_device_caps`
`Caps2`, the round 6 bit). Upstream switched the swapchain to a window
(`wined3d_swapchain_state_set_fullscreen`) whose lease-bound context could
not present it, and the frames were lost.

Device state after the refusal: "not reset", as after any failed Reset on
Windows. Wine 9's conformance tests, which run on Windows, check it:
`dlls/d3d8/tests/device.c` `test_reset` resets to invalid modes
(`BackBufferWidth` 32 or 801, `Windowed` FALSE) and expects
`D3DERR_INVALIDCALL` followed by `TestCooperativeLevel`
`D3DERR_DEVICENOTRESET`; `dlls/d3d9/tests/device.c` `test_reset` expects the
same after a Reset refused for a `D3DPOOL_DEFAULT` resource ("Reset again to
get the device out of the lost state"). Wine's own failure branches set
`D3D8_DEVICE_STATE_NOT_RESET` / `D3D9_DEVICE_STATE_NOT_RESET` (non-extended);
the refusal does the same, so `Present` answers `D3DERR_DEVICELOST` and a
full-screen Reset restores the device. A D3D9Ex device stays in its state, as
Wine's extended path does.

Host evidence: `tests/host/win32/d3d9/scene.c`, on each family without
windowed rendering (Savage 16 bpp, Matrox, i810, SiS, Unichrome, Rage 128),
D3D8 and D3D9: Reset to a window in the desktop format -> `D3DERR_INVALIDCALL`,
no window region asked, `TestCooperativeLevel` `D3DERR_DEVICENOTRESET`,
`Present` `D3DERR_DEVICELOST` with no presentation, full-screen Reset,
`TestCooperativeLevel` `D3D_OK`, a drawn frame presented through the lease.

### 10.3 Mach64: capability-context release (decision 2)

Reproduced on the host (`tests/host/mesa_mach64_wgl_test.c`, before the
fix): a read-only capability context (`opengl32!gl_caps_context`, WineD3D's
adapter probe) released with `wglMakeCurrent(NULL, NULL)` printed
`Error flushing DMA... exiting` and the process exited with 255. Upstream
Mesa 7.11.2 flushes on every release and `glFlush` (`mach64_dd.c`
`mach64DDFlush` -> `mach64_ioctl.c` `mach64FlushDMALocked`:
`DRM_MACH64_FLUSH`) and waits on `glFinish` (`mach64DDFinish` ->
`mach64WaitForIdleLocked`: `DRM_MACH64_IDLE`); both `exit(-1)` on any error
(after `DRM_MACH64_RESET`). The read-only device refuses every hardware
operation (`sdk/mesa/device.c` `exchange`: -13), so both failed.

For the lock holder, the Linux module answers both from its descriptor ring
(`third_party/linux-dri1-drm/mach64/mach64_dma.c`: `mach64_dma_flush` ->
`mach64_do_dma_flush` -> `mach64_ring_idle`; `mach64_dma_idle` ->
`mach64_do_dma_idle` -> `mach64_ring_idle`), which returns 0 at once when the
ring holds no work. A capability context never queues work (opengl32 refuses
its rendering and copy commands, `gl_mesa_dispatch`), so the Mach64 adapter
(`sdk/mesa/drivers/mach64/mach64.c` `command`) now answers its
`DRM_MACH64_FLUSH` and `DRM_MACH64_IDLE` with 0 without reaching the device,
as the Unichrome (`DRM_VIA_FLUSH`) and Savage (retirement events) capability
clones do; every other command of a capability context stays refused
(-EACCES). Upstream files are unchanged.

Host evidence: `mesa_mach64_wgl_test.c` `capability_release` (a capability
context, `glFlush`, `glFinish`, release, twice; no OPEN, no module
initialisation, no DRM client) and `WINDOW_MODEL_CAPS` (round 6's
`gl_caps_window` 0 check, now also on Mach64), both sanitizer tiers.

### 10.4 d3dsav.exe takes full screen when the window is refused (decision 3)

The DirectX SDK frameworks decide windowed or full screen from the caps:
the DirectX 7 `d3denum.cpp` ("Copyright (c) 1997-1998 Microsoft
Corporation") sets a device's `bWindowed` only when
`ddDriverCaps.dwCaps2 & DDCAPS2_CANRENDERWINDOWED` (and the desktop depth is
supported), and `D3DEnum_SelectDefaultDriver`'s last passes "allow
fullscreen modes"; the DirectX 8 `d3dapp.cpp` ("Copyright (c) 1998-2000
Microsoft Corporation") `BuildDeviceList` sets `bCanDoWindowed` and
`bWindowed` only with `bFormatConfirmed[0] && (Caps2 &
D3DCAPS2_CANRENDERWINDOWED)` and `Initialize3DEnvironment` creates the device
with `m_d3dpp.Windowed = pDeviceInfo->bWindowed`. A failing `CreateDevice`
there falls back to the reference rasterizer, not to full screen. (Copies
read: https://github.com/dizzy2003/MuckyFoot-UrbanChaos/blob/master/thrust/d3denum.cpp,
https://github.com/ddionisio/homies/blob/master/GraphicsX/d3dapp.cpp.)

`tests/win32/d3d/d3dsav.c` now does the same: with "w", Direct3D 7 checks
`DDCAPS2_CANRENDERWINDOWED`, Direct3D 8 checks `D3DCAPS2_CANRENDERWINDOWED`
and `CheckDeviceType(HAL, desktop format, desktop format, Windowed TRUE)`
(desktop format from `GetAdapterDisplayMode`); without them it records
`[d3dsav] windowed refused api=<7|8> reason=<ddcaps2|caps2|checkdevicetype>
caps2=<hex> hr=<hex> switch=fullscreen` and runs the full-screen path on the
same objects (`device8 windowed=0` or `device7 windowed=0 width=640
height=480`, the gamma case, `RESULT pass ... windowed=0`). A windowed
`CreateDevice` that fails after positive caps stays `RESULT fail
stage=device8`: it would be a caps/creation inconsistency, and the frameworks
do not switch there either. `acc-d3dsav-d3d8-windowed` qualifies windowed
rendering, so its device step fails at once on the switch record (with the
reason) instead of waiting 300 s.

Host evidence: `tests/host/win32/d3d9/d3dsav_switch.c` compiles `d3dsav.c`
itself as i686 Linux code (UBSan) against mock DirectDraw 7, Direct3D 7 and
Direct3D 8 objects at the vtable slots `HeaderTests` checks against Wine 9's
headers (two added: `IDirect3D8::GetAdapterDisplayMode` 8, `CheckDeviceType`
9; `D3DDISPLAYMODE` 16 bytes); `test_d3dsav.SwitchTests` runs it: refused by
`Caps2` and by `CheckDeviceType` -> full screen, no windowed `CreateDevice`;
caps present -> windowed device; windowed `CreateDevice` failure after
positive caps -> `RESULT fail`; full screen asks nothing about windows;
Direct3D 7 without `DDCAPS2_CANRENDERWINDOWED` -> `FULLSCREEN|EXCLUSIVE`,
640x480x16, flips; with it -> `NORMAL`, a 472x332 target, Blts to the client
rectangle. The H1 loader run still covers the fallback path (no GL provider
there), unchanged.

## 11. Round 8: lead decisions of 2026-11-23 (05:45)

### 11.1 Cooperative-level changes under a live Direct3D 7 device (item 1)

Upstream: Wine 9.0 `dlls/ddraw/ddraw.c` `ddraw_set_cooperative_level`
destroys the swapchain at every call that finds one (saving the state block
and the render-target and depth views) and creates a new one with
`windowed = !(cooplevel & DDSCL_FULLSCREEN)`; Wine 10.0 is the same
(`ddraw.c` 954/958 in the 10.0 archive).

What Windows answers (Wine 9.0 `dlls/ddraw/tests/ddraw7.c`, conformance
tests that also run on Windows):

- `test_lost_device`: after exclusive mode with a flipping primary,
  `SetCooperativeLevel(window, DDSCL_NORMAL)` is `DD_OK`,
  `TestCooperativeLevel` `DD_OK`, the primary's `IsLost` and `Flip`
  `DDERR_SURFACELOST`, a video-memory surface lost ("Trying to restore the
  primary will crash, probably because flippable surfaces can't exist in
  DDSCL_NORMAL").
- `test_coop_level_d3d_state`: a level change with a live Direct3D 7 device
  is `DD_OK`; its render target is lost until `RestoreAllSurfaces`; the
  device keeps its render target and render states and draws again.
- `test_window_style`: after `DDSCL_NORMAL` the window has its original
  style again.

Windows never refuses the level change, so refusing it would be an invented
answer; the device must keep a swapchain. The Windows 98 Resource Kit
(`build/rskt`, searched for DirectDraw, cooperative and exclusive) has only
general DirectDraw text (`wrkc12_1.htm`, `wrkc12_4.htm`, `wrkc13_1.htm`,
`wrkc30_3.htm`, `wrkc30_5.htm`).

Defects reproduced on the host fixture before the fix (Matrox, UBSan):

- A, every family: `SetCooperativeLevel(EXCLUSIVE|FULLSCREEN)` again with the
  device alive replaced the swapchain; `ddraw_destroy_swapchain` unbound the
  flip chain from the old drawable and nothing bound it to the new one, so
  every later `Flip` returned `DDERR_UNSUPPORTED` (`80004001`)
  (`build/codex/fx-d3dsav-r8-before-mga-A.log`).
- B, families without windowed rendering: `SetCooperativeLevel(NORMAL)`
  destroyed the swapchain and the windowed one was refused (`8876086a`,
  round 6); the device had none, and its next `DrawPrimitive` dereferenced
  `device->swapchains` (UBSan `wined3d/context_gl.c:4676: load of null
  pointer of type 'struct wined3d_swapchain *'`,
  `build/codex/fx-d3dsav-r8-before-mga-B.log`), a page fault in a program.

Fix (Wine patch, listed in `third_party/wine9-d3d/README.md` "round 8"):

1. Parking. When a device exists and the new level's swapchain would be
   refused (windowed, adapter without `WINEDDCAPS2_CANRENDERWINDOWED`),
   DirectDraw keeps the full-screen swapchain. Its state goes to windowed
   through the exported `wined3d_swapchain_state_set_fullscreen` with the
   current display mode (no mode change: the mode is `SetCooperativeLevel`'s
   own business, `RestoreDisplayMode` for IDirectDraw2+), so the window gets
   its own style back as at an upstream swapchain's end. DirectDraw presents
   nothing through it (the flip chain's drawable present and `SetClipper`'s
   swapchain window skip it; the normal level's route without a swapchain
   runs), no window region is asked for, `CreateDevice` is refused on it
   (`DDERR_OUTOFMEMORY`, round 6's answer), and the next level change
   replaces it as upstream. The device's draws keep a GL context; in
   production USER grants the window no lease after the level change, so
   the hardware context's work is discarded (opengl32 `gl_mesa_bind`, q3vid)
   and nothing reaches the screen. Record `direct3d:swapchain-parked`.
2. Binding again. At the end of every level change with a live device, and
   after `SetDisplayMode` resizes the swapchain to the primary, the device's
   render target is bound to the current swapchain with the CreateDevice
   rule (now `d3d_device_ciuki_bind`; a target already bound is left alone).
   A swapchain replaced at the desktop mode has the chain's size only after
   `SetDisplayMode`, which is where the binding then succeeds.
3. Plane contents. A flip-chain plane that leaves its drawable has its other
   locations discarded (no read-back at unload) and is marked; bound again,
   it is current in the new drawable with undefined contents, as a lost and
   restored DirectDraw surface's. Without this, WineD3D cleared the stale
   system-memory copy on the CPU (`blitter_use_cpu_clear`: pinned DirectDraw
   surface) and drew it into the plane with a textured quad, which the SiS
   and Rage 128 Mesa drivers render with software spans (an attachment
   write the fixture rejects; Matrox drew it in hardware, one wasted quad).
4. Upstream undefined behaviour: `context_resource_released` took
   `&current_rt.texture->resource` with a NULL texture (UBSan, once the
   program released its render target before the device's push-constant
   buffers went at the next swapchain end; same line in Wine 10.0). A NULL
   check, no behaviour change.

Behaviour now, on every family: the same exclusive level again (after
`RestoreAllSurfaces` where the level change lost the surfaces) presents
selected-plane Flips with no attachment transfer. On a family without
windowed rendering: `DDSCL_NORMAL` is `DD_OK`, `TestCooperativeLevel`
`DD_OK`, the primary lost (`IsLost` and `Flip` `DDERR_SURFACELOST`), the
window style `WS_OVERLAPPEDWINDOW|WS_VISIBLE` again, render state and
render target kept, a frame drawn without a present or a window region;
back at `EXCLUSIVE|FULLSCREEN`, `SetDisplayMode`, `Restore` of the primary
and depth: the chain is bound again and selected-plane Flips present.

Host evidence: `tests/host/win32/d3d9/scene.c` `coop_level7` in every full-
screen D3D7 run (Savage 32 and 16 bpp, Matrox, i810, SiS, Unichrome,
Rage 128, both sanitizer tiers through the family matrix);
`tests/host/win32/d3d9/test_d3dsav.py` `CooperativeLevelTests` checks the
records per family.

### 11.2 Direct3D 9Ex ResetEx (item 2)

Windows (Wine 9.0 `dlls/d3d9/tests/d3d9ex.c` `test_reset_ex`, conformance
test): a `ResetEx` failing with `D3DERR_INVALIDCALL` (`Windowed` FALSE
without a mode, back buffer and mode sizes that differ, a zero mode) leaves
`TestCooperativeLevel` `D3D_OK`: Direct3D 9Ex has no lost or not-reset
state. Round 7's refusal in `d3d9_device_reset` (shared by `Reset` and
`ResetEx`) leaves an extended device's state alone, as Wine's extended path
does.

`scene.c` `ex_reset9`, after the D3D9 scene on every family:
`Direct3DCreate9Ex`, `CreateDeviceEx` full screen with a
`D3DDISPLAYMODEEX`, a `D3DUSAGE_DYNAMIC` `D3DPOOL_DEFAULT` texture, a
presented frame (`PresentEx`). Without windowed rendering: `ResetEx` to a
window (desktop format, no mode) -> `D3DERR_INVALIDCALL`, no window region,
`TestCooperativeLevel` `D3D_OK`, the next frame presented without another
`ResetEx`. Then a full-screen `ResetEx` with the mode presents again with
the same default-pool texture. On Savage with `--windowed` (windowed
rendering): `CreateDeviceEx` windowed, `ResetEx` windowed `D3D_OK` (the
shared path's other branch), presenting through the window region. No Wine
change was needed; the case passed on the first run.

### 11.3 Audit: Wine's DirectDraw at the normal level without a device

Same class (a WineD3D device without a swapchain), found while checking
item 1: on a family without windowed rendering, a Direct3D-classified
process whose DirectDraw is at the normal level and has no device keeps no
swapchain at all (round 6 refuses the windowed one), so WineD3D is never
3D-initialised there. Probed on the Matrox fixture (D3D7, `--windowed`,
after the refused device; temporary probe, not kept): `Lock` of a
video-memory offscreen surface -> `context_gl.c:4676` NULL swapchain;
colour-fill `Blt` -> `cs.c:796` NULL `struct wined3d_blitter`;
`Restore` of the primary -> `swapchain.c:299` NULL swapchain;
`SetDisplayMode` with a primary -> `swapchain.c:2150` NULL swapchain. On
Windows these 2D operations work at the normal level on any display driver.
The fix needs a design decision (report: decisions needed); parking does not
apply (no lease, the hardware context's work is discarded, so 2D contents
would be wrong).

## 12. Round 9: lead decisions of 2026-11-23 (06:45)

### 12.1 What Windows does and what the authored DirectDraw does

- Microsoft, *Cooperative Levels* (DirectX 6/7 SDK documentation,
  <https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/ddoverv_9w6v.htm>,
  <https://learn.microsoft.com/en-us/previous-versions/ms847103(v=msdn.10)>):
  `DDSCL_NORMAL` is the level of an ordinary windowed application; no page
  flipping there, no window handle needed.
- Microsoft, *Clip Lists*
  (<https://learn.microsoft.com/en-us/previous-versions/ms847091(v=msdn.10)>):
  a windowed program attaches a clipper bound to its window
  (`IDirectDrawClipper::SetHWnd`) to the primary surface, and DirectDraw
  clips writes to the primary to that window's visible region.
- Microsoft, *Hardware emulation layer*
  (<https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-emulation-layer>)
  and *Software Emulation* (DirectX SDK,
  <https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/ddoverv_7fhz.htm>):
  DirectDraw calls the display driver for what its caps report and the HEL,
  in software, for the rest; applications never see the difference. So on
  Windows 98 every 2D operation (Lock, Blt, colour fill, Restore,
  SetDisplayMode) works at the normal level on any display driver, with or
  without a Direct3D HAL and whether or not that HAL renders in windows.
- The Windows 98 Resource Kit (`build/rskt`, searched for DirectDraw,
  emulation, cooperative) has only general DirectDraw text (`wrkc12_1.htm`,
  `wrkc12_4.htm`, `wrkc13_1.htm`).
- The authored CiukiOS DirectDraw (`sdk/win32/ddraw/surface.c` `dd_present`,
  `native.c` `window`) keeps the primary in system memory and, at the
  normal level, presents it through GDI: `GetDC` of the clipper's window,
  then the screen-sized primary drawn at minus the window's client origin
  (`StretchDIBits`), so the window shows the part of the primary under it;
  USER/the presenter compose the window. It never writes the screen DC.

### 12.2 Wine's own CPU path

WineD3D already has the HEL equivalent, used upstream when DirectDraw runs
without 3D (`DDRAW_NO3D`, the `no3d` adapter, Wine 9.0 `dlls/wined3d`):

- `swapchain.c` `swapchain_no3d_ops`: `swapchain_gdi_present`,
  `swapchain_gdi_frontbuffer_updated` (the front buffer's own DC, `GetDCEx`
  of the swapchain window, `ClientToScreen`, `BitBlt` of the front buffer at
  minus the client origin: the same route as the authored DirectDraw);
  `swapchain_create_texture` gives no3d swapchain buffers CPU access and an
  own DC (`WINED3DUSAGE_OWNDC`) and never marks the front buffer
  `WINED3D_LOCATION_DRAWABLE`.
- `surface.c` `wined3d_cpu_blitter_create` (`cpu_blitter_clear`,
  `cpu_blitter_blit`), `surface_cpu_blt` (copies, stretching, colour keys,
  format conversion through `find_converter`), `surface_cpu_blt_colour_fill`.
- `directx.c` `adapter_no3d_*`, `texture.c` `wined3d_texture_no3d_ops`,
  `buffer.c` `wined3d_buffer_no3d_ops`: every resource lives in system
  memory; only `WINED3D_LOCATION_SYSMEM` is prepared or loaded.
- `ddraw/surface.c` `ddraw_surface_update_frontbuffer`: with a swapchain
  window, a write to the primary is a blit into the swapchain's front
  buffer (then its `frontbuffer_updated`); without one, the primary's DC is
  `BitBlt` to the screen DC.
- `texture.c` `texture_resource_unload`: "D3D is not initialised, so no GPU
  locations should currently exist" (a resource of a device without 3D has
  only system-memory locations).

### 12.3 Design

The process keeps Wine's DirectDraw and its one WineD3D device on the GL
adapter (the device it needs for full-screen Direct3D later); only while it
has no GL swapchain does that device take Wine's CPU path:

1. **Where the surfaces live.** In system memory. DirectDraw surfaces are
   already pinned there (`WINED3D_TEXTURE_CREATE_GET_DC_LENIENT`, map binding
   `WINED3D_LOCATION_SYSMEM`). A GL device without 3D (no swapchain, or
   after `wined3d_device_uninit_3d`, which unloads every resource to system
   memory and deletes every GL object) has no GPU location; while it runs
   the CPU path nothing creates one: the GL adapter's texture and buffer
   location operations take the no3d semantics (system memory only), the
   buffer-object allocator refuses, every 2D blit is `surface_cpu_blt`,
   every clear the CPU blitter. Back to full screen, the GL swapchain's
   device uploads them from system memory on first use, as after any
   upstream swapchain replacement.
2. **How they reach the screen.** DirectDraw's implicit swapchain at the
   normal level on an adapter without windowed rendering
   (`WINEDDCAPS2_CANRENDERWINDOWED` clear, round 6) is a GDI-presented one:
   the upstream no3d swapchain (`swapchain_no3d_ops`, CPU-access buffers
   with their own DCs) created by the GL adapter on DirectDraw's request
   (private swapchain flag `WINED3D_SWAPCHAIN_CIUKI_CPU`). Its window is the
   cooperative window or the primary's clipper window (`SetClipper`, as
   upstream), so a write to the primary goes into the swapchain's front
   buffer and from there through GDI into the window's DC at minus its
   client origin: the authored DirectDraw's route (12.1). No GL context, no
   lease, no window region, no GPU client.
3. **The device's state.** `wined3d_device` gains a CPU context (a plain
   `struct wined3d_context`: device, D3D info and state table, no GL
   context) and a CPU blitter, both owned by the GL device for its whole
   life. The device runs the CPU path while its implicit swapchain is the
   GDI one, and whenever it has no 3D at all (no swapchain: before the first
   `SetCooperativeLevel`, or after a failed swapchain creation); in that
   state upstream code acquired a GL context through `device->swapchains`
   and dereferenced NULL. Context acquisition then returns the CPU context,
   its release does nothing, the bo-address helpers work on plain memory.
4. **Direct3D stays refused there** (round 6): `IDirect3D7::CreateDevice` on
   the GDI swapchain answers `DDERR_OUTOFMEMORY`; Direct3D 8/9 never get the
   GDI swapchain (only DirectDraw asks for it).
5. **A device released while its swapchain is parked** (round 8, normal
   level): DirectDraw replaces the parked full-screen swapchain with the GDI
   one, so the normal level without a device is the same state however it
   was reached; the primary's clipper window becomes the swapchain window
   again.
6. **No NULL dereference without a swapchain** (residual state, a failed
   swapchain creation): `Restore` of the primary takes the display mode from
   DirectDraw's output, `SetDisplayMode` resizes no swapchain,
   `SetPalette` of the primary sets no swapchain palette, a level change
   restores no render targets into a device without a swapchain; Lock,
   Blt, colour fill and GetDC run on the CPU path above (3), the primary
   through the upstream GDI route.

Families with windowed rendering (Savage at 32 bpp) are unchanged: their
normal level keeps the GL windowed swapchain (fx-glwindow GPU region).

### 12.4 Implementation and host evidence

Wine patch changes are listed in `third_party/wine9-d3d/README.md`
("round 9"). Two latent upstream defects surfaced once a device could go
from a GL swapchain to one without 3D, and are fixed there:
`ddraw_destroy_swapchain` freed `ddraw->decls` and left the pointer for the
next destruction to free again, and a previous GL swapchain's render window
(the application's own) stayed in `ddraw->d3d_window` and was destroyed at
the next swapchain destruction.

Host fixture (`tests/host/win32/d3d9/scene.c`): `cpu_2d7` (normal level,
no device: Lock, Blt, stretched Blt, colour fill and GetDC checked pixel by
pixel; the primary through its clipper window checked in window 7's GDI
surface; Restore; SetDisplayMode; no GPU client, present or window region;
one surface restored, read and blitted later on the full-screen GL device)
and `unpark7` (a device released at the normal level), on Savage 16 bpp,
Matrox, i810, SiS, Unichrome and Rage 128, UBSan and (Matrox, Savage 16 bpp)
ASan+UBSan; Savage 32 bpp keeps its GL windowed swapchain. `d3dsav.exe`
gains `c` (lead decision 2): the cooperative level set again with the live
device, and the normal level and back where the HAL cannot render windowed
(mock objects in `d3dsav_switch.c`; trial-machine command in the report).

Not covered: 2D at the normal level while a device still exists (its
swapchain parked, round 8): the 2D work runs on GL contexts USER grants no
lease, and the primary goes through `GetDC(NULL)`, whose drawing CiukiOS
USER discards; reported as a decision.

## 13. Round 10: lead decisions of 2026-11-23 (07:55)

### 13.1 Decision 1: 2D at the normal level while a device keeps the parked swapchain

The state: a family without windowed rendering (Savage at 16 bpp, Matrox,
i810, SiS, Unichrome, Rage 128), a program at `DDSCL_NORMAL` whose Direct3D 7
device still exists, so DirectDraw keeps the device's full-screen GL
swapchain parked (round 8, 11.1). USER grants that window no lease, so the
parked GL context's hardware work is discarded and its reads return no
defined contents (`sdk/mesa/device.c` `exchange`: "while the lease is gone
the device does no hardware work and reports success"). Before this round
DirectDraw's 2D still ran on that context (GL blits, clears, downloads) and
the primary went through `GetDC(NULL)`, which CiukiOS USER discards.

Primary sources:

- Microsoft, *Losing Surfaces* (DirectX SDK,
  <https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/ddoverv_4euv.htm>):
  surface memory is freed when the mode changes or another application
  takes exclusive access; lost surfaces answer `DDERR_SURFACELOST` until
  restored.
- Microsoft, `IDirectDrawSurface7::Restore`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore>):
  Restore reallocates the memory and "does not reload any bitmaps that might
  have existed in the surface before it was lost": the contents of a
  restored video-memory surface are the application's to reload.
- Wine 9.0 `dlls/ddraw/tests/ddraw7.c` `test_lost_device` and
  `test_coop_level_d3d_state` (conformance tests that also run on Windows,
  11.1): `SetCooperativeLevel(DDSCL_NORMAL)` with a live device is `DD_OK`,
  the exclusive surfaces are lost, the device keeps its render target and
  state; flippable surfaces cannot exist at the normal level (the test
  releases the flipping primary and creates a plain one there).
- Microsoft, *Clip Lists* and *Hardware emulation layer* (12.1): at the
  normal level the primary is clipped to the clipper's window, and every 2D
  operation works on any display driver (the HEL where the driver cannot).
- The authored DirectDraw's normal-level present (12.1,
  `sdk/win32/ddraw/native.c` `window`) and WineD3D's GDI front-buffer update
  (`swapchain.c` `swapchain_gdi_frontbuffer_updated`, round 9).
- Windows 98 Resource Kit (`build/rskt`, searched again for DirectDraw,
  lost, restore, cooperative): general DirectDraw text only (`wrkc12_1.htm`,
  `wrkc12_4.htm`, `wrkc13_1.htm`).

What a program can do in that state: its flip chain is lost and cannot be
replaced while the device renders into it (one primary per DirectDraw; a
complex chain is destroyed with its root, Wine `ddraw_surface_release_iface`,
as on Windows), so a visible primary at the normal level belongs to a
program whose device renders into an offscreen 3D surface (the full-screen
form of the DirectX 7 framework's "Blt instead of Flip") or that pointed the
device at one with `SetRenderTarget`; any program can still Lock, Blt, fill
and GetDC its offscreen and texture surfaces.

### 13.2 Design (lead option (b))

1. **Where the 2D runs.** WineD3D gains a *parked swapchain* mark, set by
   DirectDraw when it parks (new private export
   `wined3d_swapchain_ciuki_park`, one-way: a parked swapchain is only ever
   replaced, never unparked in place) and gone with the swapchain. While the
   device's implicit swapchain is parked, every DirectDraw 2D entry point
   runs inside a *CPU scope* of the device: `texture2d_blt` (Blt, BltFast,
   stretched and converted blits, and DirectDraw's own draw/default
   texture copies), colour-fill clears (`clear_rendertarget_view` with
   `WINED3DCLEAR_TARGET`, only DirectDraw's `DDBLT_COLORFILL` uses it on
   this device), texture maps and unmaps (Lock/Unlock) and the creation of a
   surface DC (GetDC). Inside the scope `wined3d_device_ciuki_cpu` is true,
   so these operations use round 9's machinery unchanged: the CPU context
   (no GL context is acquired, made current or called), the CPU blitter,
   `surface_cpu_blt`, the no3d texture location operations. Outside the
   scope the device is the ordinary GL device: its draws, clears, state and
   resource uploads keep the parked GL context (round 8), invisible on these
   families. Depth fills (`DDBLT_DEPTHFILL`) stay with the device: a Z buffer
   only serves the device's own (invisible) draws.
2. **Coherence of the device's targets and the CPU copies.** Each texture
   has one copy per owner: the map binding (system memory, pinned for every
   DirectDraw surface) is the CPU path's, the GL locations are the device's.
   - A 2D read of a texture whose current contents exist only on the GPU
     (what the device drew while parked or before the level change) takes
     the map binding as it is in memory, without a download: the parked
     context cannot read the chip, and Windows had already lost such a
     video-memory surface at the level change (its contents are the
     application's to reload, `Restore`). The GPU copies other than the
     drawable are then dropped, so one version remains; the device's next
     use uploads the system-memory copy (`glTexSubImage2D`, the device's own
     context).
   - A 2D write goes to the map binding and invalidates the texture
     locations as upstream, except `WINED3D_LOCATION_DRAWABLE`: a texture
     current in the drawable is a flip-chain plane bound to the parked
     drawable (round 8) or the offscreen target the device is drawing (in
     WineD3D's backbuffer offscreen mode every target draws in the drawable).
     That location stays valid inside the scope, so the device keeps drawing
     into its plane without a transfer: invalidated, its next draw would load
     the drawable from system memory with a textured quad, which the SiS and
     Rage 128 Mesa drivers render with software spans (round 8, 11.1 item 3)
     directly in framebuffer memory the parked context does not lease. The
     plane's contents are undefined for the CPU path either way (the
     device's draws stay invisible on these families, lead decision 1).
   - The device's draws are unchanged: they make the drawable current and
     invalidate the map binding of their target, as upstream, so a later 2D
     read of that target takes its system-memory copy as above.
   - The device's clears follow the same ownership: a clear of a target
     current in the drawable stays on the device's context while parked.
     Upstream `blitter_use_cpu_clear` clears a pinned DirectDraw surface on
     the CPU whenever its map binding is current, which after a 2D read of
     the target dropped the drawable and made the next draw load it with
     the textured quad (found on the SiS and Rage 128 fixtures; added during
     implementation).
3. **How the primary reaches the screen.** While parked, a write to the
   primary (Blt, colour fill, Unlock, ReleaseDC) is drawn through GDI into
   the window of the primary's clipper (else the cooperative window, as
   `SetClipper(NULL)` names it upstream): the primary's system-memory copy
   through its own DC, `BitBlt` into `GetDCEx(window, 0, DCX_CLIPSIBLINGS |
   DCX_CACHE)` at minus the window's client origin. That is the route of the
   authored DirectDraw (`native.c` `window`) and of the normal level's
   GDI-presented swapchain without a device (round 9), so the window shows
   the same thing before and after the device is released. A read of the
   primary (Lock, GetDC, a Blt from it) keeps DirectDraw's copy, as upstream
   with a swapchain window: nothing but DirectDraw writes the primary. No GL
   context, lease, window region or present is involved. Record
   `direct3d:parked-primary-gdi` once per process.
4. **Return to full screen.** The next `SetCooperativeLevel` replaces the
   parked swapchain as before (round 8): the flip-chain planes leave the
   drawable (discarded, no read-back), `wined3d_device_uninit_3d` unloads
   every resource and the full-screen swapchain's device starts from system
   memory. At the end of a parked swapchain the unload reads nothing
   through its context: a sub-resource whose map binding is current keeps
   it (what the CPU path wrote is the surface's contents), every other one
   is discarded, and one the device had current in the drawable is marked
   as having left it (round 8's `ciuki_drawable_lost`), so its next clear
   stays on the GPU and makes it current in the new drawable without a
   load. Upstream discarded the map binding of every video-memory surface
   (no `WINED3D_RESOURCE_ACCESS_CPU`, DirectDraw's
   `wined3d_resource_desc_from_ddraw`), which left the bytes in the pinned
   memory but made a later Blt from such a surface a no-op ("source
   sub-resource is discarded"), found when the device was released after the
   parked 2D. As on Windows, a program still reloads its lost video-memory
   surfaces after Restore before the device samples them.
5. **Release.** The last device released while parked: round 9's unpark
   replaces the parked swapchain with the normal level's GDI-presented one
   (CPU path for the whole device); the same window keeps receiving the
   primary through GDI, and the surfaces keep their system-memory contents
   (item 4: their map binding stays current), as Windows keeps surfaces
   when a device is released.
6. **Families with windowed rendering** (Savage at 32 bpp) never park
   (round 8); nothing changes there.

### 13.3 Decision 2: `d3dsav.exe 7 <frames> 2`

The normal level without a device on any DirectDraw the process gets: Wine's
on the trial machine (round 9's CPU path at 16 bpp, the GL windowed
swapchain at 32 bpp), the authored one where the GL provider refuses WineD3D
(QEMU). A captioned window, `DDSCL_NORMAL`, two 64x64 video-memory offscreen
surfaces in the desktop format: a pattern written with Lock and read back, a
Blt, a stretched Blt and a colour fill read back with Lock; a primary with a
clipper on the window, the pattern and a colour fill Blt into the client
area for the requested frames (timed), DirectDraw's own copy of the
primary read back with Lock, 200 ms of message loop (a DirectDraw that
paces normal-level presents to frame slots, as the authored one does with
`w32_ddraw_tick`, draws its last frame from there), then the window's pixels
read back with `GetDC(window)` + `GetPixel` (what GDI composed there). Records
`normal2d ...`; any mismatch ends with `RESULT fail stage=normal2d-...`.
The window samples are judged where GDI presents the primary: the authored
DirectDraw (which reports `DDCAPS2_CANRENDERWINDOWED` for its own GDI
windowed path, H1 record `ddcaps2=000a0800`) and Wine's without that bit;
Wine's with it (Savage at 32 bpp) draws a GL window region that GDI does not
read, so the samples are recorded there with `judged=0`. Existing modes are
unchanged.

### 13.4 Implementation and host evidence

Wine patch changes are listed in `third_party/wine9-d3d/README.md`
("round 10"). Sections 13.1-13.3 were written before the code; two
additions to 13.2 (the device's clears in item 2, the parked unload in
item 4) came from the fixture during implementation:

- SiS and Rage 128: after a 2D read of the device's target (map binding
  current, drawable kept), the device's own `Clear` took upstream's CPU
  clear for pinned surfaces, dropped the drawable, and the next draw loaded
  it with a textured quad in software spans (the fixture's attachment
  guard). Fixed by the clear rule in 13.2 item 2.
- Every family: after the device was released at the normal level, a Blt
  from a surface written by the parked 2D drew nothing: the unload at the
  parked swapchain's end discarded the surface's current system-memory
  copy (upstream treatment of video-memory surfaces), and WineD3D skips a
  blit from a discarded source. Fixed by 13.2 item 4; the same unload no
  longer reads anything through the parked context, and a device target it
  discards is marked so that its first clear on the new swapchain stays on
  the GPU (otherwise the same quad load on SiS and Rage 128).

Host fixture (`tests/host/win32/d3d9/scene.c` `parked_2d7`, every
full-screen D3D7 run on Savage 16 bpp, Matrox, i810, SiS, Unichrome,
Rage 128; Savage 32 bpp has windowed rendering and never parks): a device
rendering into an offscreen 3D target, `DDSCL_NORMAL` with that device alive
(parked), then offscreen Lock, Blt, stretched Blt, colour fill and GetDC,
a Blt and a colour fill into the device's target read back, a plain primary
with a clipper on window 7 (pattern, colour fill and the device's target
Blt into it, pixels checked in the window's surface, GetDC), all inside
`d3d_native_quiet`: no command submission, draw, texture upload, readback,
software span, attachment transfer or present. Then a device draw without an
attachment transfer, the return to full screen (the CPU path's contents
read back, the device draws) and the device released at the normal level
(the same window route, contents kept). `d3dsav.exe 7 <frames> 2`: mock
objects with pixel memory (`d3dsav_switch.c`, broken window and stretch
output fail the run) and the H1 run through the real loader on the authored
DirectDraw (offscreen, primary copy and window all match). Acceptance case
`acc-d3dsav-d3d7-2d` (QEMU: authored DirectDraw, `judged=1`; trial machine
at 16 bpp: WineD3D's CPU path, `judged=1`).

## 14. Round 11: lead decisions of 2026-11-23 (08:50)

### 14.1 Decision 1: a primary created at the exclusive level with a live device

Found in round 10 (13.4 note, report decision 1): upstream
`ddraw_surface_create` (Wine 9 `dlls/ddraw/surface.c`) sizes the swapchain to
the mode whenever a primary is created at the exclusive level, with
`wined3d_device_reset(..., reset_state = TRUE)` after
`wined3d_stateblock_reset(ddraw->state)`. With a Direct3D 7 device alive,
that reset dropped the device's render target view (the device rendered
into the swapchain's back buffer while `GetRenderTarget` still answered its
surface), its depth view (the next `Clear(D3DCLEAR_ZBUFFER)` failed), every
render state (`ZENABLE` set from the absent auto depth buffer), the viewport
and a stateblock being recorded.

Sources checked:

- Wine 9 `dlls/ddraw/tests/ddraw7.c` (also `ddraw4.c`, `ddraw2.c`,
  `ddraw1.c`, `d3d.c`), conformance tests that run on Windows. No test
  creates a primary at the exclusive level and then reads the live device's
  state (a scan of every test that creates a device before a primary:
  `test_ck_complex`, `test_surface_lock`, `test_cross_device_blt`; none reads
  device state afterwards). `test_coop_level_d3d_state` records what Windows
  does for the step that precedes the creation in a program, the change to
  `DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN` under a device created at the normal
  level: `GetRenderTarget` returns the same surface, `ZENABLE` and
  `ALPHABLENDENABLE` keep their values, after `RestoreAllSurfaces` the
  depth buffer is still attached, and `Clear(D3DCLEAR_TARGET |
  D3DCLEAR_ZBUFFER)` and a draw work. Upstream's
  `ddraw_set_cooperative_level` passes that test by saving a `WINED3D_SBT_ALL`
  stateblock, the render target view and the depth view around its
  swapchain change and restoring them.
- DirectX SDK, *Losing Surfaces*
  (https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/ddoverv_4euv.htm):
  surfaces are lost when the display mode changes or another application
  takes exclusive access; creating a surface is not among those events.
  `SetRenderTarget` in the Direct3D Immediate Mode reference of the same
  SDK mirror (IDirect3DDevice2 generation,
  https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/d3dimref_2isk.htm):
  the device's render target changes only through that call (the old
  target's handles are invalidated, and the viewport is invalid for a target
  of other dimensions or format); no Direct3D call ties the device to the
  primary.

Decision implemented: when a device exists, the primary's creation saves
and restores the device's state exactly as upstream's
`ddraw_set_cooperative_level` does (a `WINED3D_SBT_ALL` stateblock of
`ddraw->state`, the render target view unless it is WineD3D's own front
buffer, the depth view), around the unchanged upstream reset, and keeps a
stateblock being recorded (upstream dropped it). Without a device the
upstream path is unchanged. A failed reset restores the saved stateblock
and releases the views. Record `direct3d:primary-device-state-kept`.

The same reset discards the device's target's drawable contents (the
resource unload below). Upstream's `blitter_use_cpu_clear` then cleared the
pinned DirectDraw target on the CPU and the next draw loaded the drawable
from that copy with a textured quad: on SiS and Rage 128 in software spans
through the attachments (found by the fixture on those two families, as in
round 10). `texture_resource_unload` now gives a drawable-current target
that it discards round 8's `ciuki_drawable_lost` mark, so its next clear
stays on the GPU (the rule round 10 added for the parked swapchain's end).
The contents are undefined either way. This changes only discarded
targets; a target whose system-memory copy is current (decision 2 below)
keeps upstream's rule.

Not changed, found while writing the fixture: the same upstream reset
unloads every resource (`wined3d_cs_emit_unload_resource` in
`wined3d_device_reset`), and `texture_resource_unload` discards the
contents of every DirectDraw video-memory surface (GPU access without
`WINED3D_RESOURCE_ACCESS_CPU`: upstream `ddraw_surface_create` access
flags). A program that creates a primary at the exclusive level while its
offscreen video-memory surfaces hold contents loses them, an event
*Losing Surfaces* does not list. Round 10's
`parked_2d7` therefore still does not create a primary there. Report
decision 1 (round 11) asks whether to change it. (Round 12, section 15:
resolved with upstream Wine's own fix; the stateblock save/restore of this
section is replaced by it.)

### 14.2 Decision 2: device clears of pinned targets outside the parked state

Kept as round 10 left it: `blitter_use_cpu_clear` keeps a device's clear on
the GPU only for a drawable-current target while the swapchain is parked and
for targets marked `ciuki_drawable_lost`. Everywhere else upstream's rule
stands: a pinned DirectDraw render target whose map binding is current or
discarded is cleared on the CPU, and the next draw loads the drawable from
that copy with a textured quad (WineD3D's FBO-less backbuffer mode). In the
host fixture that load ran in software spans on SiS and Rage 128 (Mesa 7.11
sis and r128; 13.4).

Measurement item for hardware of those families (not the SuperSavage trial
machine): a full-screen Direct3D 7 program that Locks its back buffer (for
example to draw a HUD) and then calls `Clear(D3DCLEAR_TARGET)` every frame;
record per frame the CPU clear time, whether the following draw falls back
to software spans (`[gl] mesa` cost record `software_spans`) and the frame
time, against the same program without the Lock. A change to the upstream
rule needs that measurement first.

### 14.3 Item 3: SetRenderTarget to a flip chain created after the level change

Round 8 (11.1) applied CreateDevice's binding rule
(`d3d_device_ciuki_bind`: a two-allocation exclusive flip chain bound to the
drawable's GL_FRONT/GL_BACK planes; windowed, a client-size offscreen target
bound to the window drawable's back buffer) after level changes and
`SetDisplayMode`, not after `SetRenderTarget`. A device created on a window
target (the DirectX 7 framework's `CreateWindowedBuffers`) or on an offscreen
target at full screen, whose program then goes to the exclusive level,
creates a flip chain and points the device at its back buffer, kept an
unbound chain: every Flip answered `DDERR_UNSUPPORTED`.

`d3d_device_set_render_target` (every `SetRenderTarget` version) now applies
the rule to the new target before setting its view. The rule leaves alone a
target already bound to the current swapchain (the render-to-texture
round trip of the scene, the chain's own back buffer) and the parked
swapchain, and refuses textures, depth buffers and unmatched chains, so no
other path changes. The first activation for the bound chain reads the
previous offscreen target out of GL_BACK once (upstream's render-target
switch in backbuffer offscreen mode, round 4), keeping its contents as
Windows does.

### 14.4 Host evidence

Fixture `retarget7` (`tests/host/win32/d3d9/scene.c`), after the main D3D7
scene on every family at full screen (Savage 32 and 16 bpp, Matrox, i810,
SiS, Unichrome, Rage 128) and after the windowed scene on Savage at 32 bpp
(the device created on the bound window target): render states, a viewport
of the target's size and an attached 16-bit depth buffer; the exclusive
level and the mode (windowed: the window target's last frame read out of its
drawable, round 4); the old primary released; a `PRIMARYSURFACE | FLIP |
COMPLEX | 3DDEVICE` chain created with the device alive. Checked:
`GetRenderTarget`, `ZENABLE`, `LIGHTING`, `CULLMODE`, `FOGCOLOR`,
`GetViewport`, the attached depth buffer, `Clear(D3DCLEAR_TARGET |
D3DCLEAR_ZBUFFER)` and a draw with no attachment transfer. Then a depth buffer attached to the chain's
back buffer, `SetRenderTarget(back)` (one render-target switch readback),
and three Flips, each presenting the selected plane with no attachment
transfer of its own. Negative runs with each change removed: without the
state save, `ZENABLE` reads `D3DZB_FALSE` after the creation; without the
binding, the first Flip fails with `DDERR_UNSUPPORTED` (0x80004001), at full
screen and windowed; without the unload mark, SiS and Rage 128 hit the
fixture's attachment guard at that draw. Fixture support: `d3d_native_check_flip` counts only
transfers outside the windowed-Blt and render-target-switch brackets (one
run now flips after both), the render-target-switch bracket accepts a GL
context replaced by a level change inside it, and the mock keeps an open
window drawable (token 21) authorised after the program goes to full screen
until its context closes.

## 15. Round 12: lead decisions of 2026-11-23 (09:52)

### 15.1 Decision 1: video-memory contents across a primary's creation

Lead decision: a primary created at the exclusive level keeps the contents
of video-memory surfaces (a game that loads textures before its primary must
not see them blank).

Sources checked:

- DirectX SDK, *Losing Surfaces*
  (https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/ddoverv_4euv.htm):
  surfaces are lost on a display mode change or when another application
  takes exclusive access; creating a surface is not among those events, and
  nothing reports the surfaces lost there.
- Wine commit `8911dd0b7397c420596d0250d2b93487773c8f65` (Paul Gofman,
  2024-06-18, "ddraw/tests: Add tests for preserving d3d state during primary
  surface creation"): `test_d3d_state_reset` in `dlls/ddraw/tests/ddraw2.c`,
  `ddraw4.c` and `ddraw7.c`, conformance tests that run on Windows. A device
  created at `DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN`, FOGCOLOR and ZENABLE set,
  a different display mode, then a `DDSCAPS_PRIMARYSURFACE` created with the
  device alive: on Windows the viewport, FOGCOLOR and ZENABLE keep the
  program's values (`todo_wine` on Wine until the next commit).
- Wine commit `69138c85edbc5c38fccb27e0f93b8e85aa26bcc5` (Paul Gofman,
  2024-06-18, committed 2024-06-27, first release wine-9.12, "ddraw:
  Preserve d3d device state in ddraw_surface_create()"): the primary's
  creation calls `wined3d_device_reset(..., ddraw_reset_enum_callback,
  FALSE)` instead of `TRUE` and no longer resets the devices' stateblocks,
  drops their recording stateblocks or updates ZENABLE; the test's
  `todo_wine` markers are removed. Current Wine master
  (https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/ddraw/surface.c,
  read 2026-11-23) still passes `FALSE`; its `texture_resource_unload`
  (`dlls/wined3d/texture.c`) is unchanged from Wine 9.0 (resources without
  `WINED3D_RESOURCE_ACCESS_CPU` are discarded when unloaded).
- Wine 9.0 `dlls/wined3d/device.c` `wined3d_device_reset`: only
  `reset_state` unloads every resource (`wined3d_cs_emit_unload_resource`)
  and recreates the 3D state (`adapter_uninit_3d`/`adapter_init_3d`); without
  it the swapchain is resized and WineD3D's own back buffer and automatic
  depth view are bound.

Cause: the vendored Wine 9.0 still has the code that 69138c85 fixed. Its
`reset_state = TRUE` reset the device state (round 11) and unloaded every
resource, and `texture_resource_unload` discarded every DirectDraw
video-memory surface (GPU access without `WINED3D_RESOURCE_ACCESS_CPU`). The
next draw then loaded the texture from `WINED3D_LOCATION_DISCARDED` (an
uninitialised GL texture) and the next GPU Blt did the same for a sprite.

Implemented (driver method: the upstream fix, not a CiukiOS mechanism):
69138c85 backported to the Wine 9.0 structure in `ddraw_surface_create`
(one `ddraw->state`; the per-device stateblocks came with `aa8487a4` in
March 2024). `reset_state = FALSE` and no stateblock reset, ZENABLE update
or dropped recording stateblock. WineD3D unloads nothing there. Every
surface keeps its contents with no readback: textures, sprites, the device's
target (its frame stays in its drawable) and the depth buffer. The GL context
also survives (no `adapter_uninit_3d`).

Kept from round 11: the render-target and depth-view restore.
`wined3d_device_reset` unbinds both views and binds WineD3D's own back buffer
even without a state reset, and Wine 9.0's DirectDraw does not set the
device's target again per draw (`d3d_device_sync_rendertarget` only loads
draw textures). Upstream's `ddraw_set_cooperative_level` restores both views
the same way. Dropped from round 11: the `WINED3D_SBT_ALL` stateblock
save/restore, which the upstream fix makes unnecessary.

Records: `direct3d:primary-device-state-kept` (with a device, as in round
11) and the new `direct3d:primary-contents-kept` (every primary created at
the exclusive level with a swapchain). Only `wineddraw.dll` changes;
`wined3d.dll` is identical to round 11.

Tried first and replaced in this round: a CiukiOS latch that made
WineD3D's unload keep the contents of every mappable resource during this
reset (a sixth private WineD3D export). It worked, but it read a drawn
device target back at the creation. In the host fixture that was 921600
attachment bytes at 320x240x32. The next draw then reloaded the target from
system memory, in software spans on SiS and Rage 128. The upstream fix
avoids both costs and adds no export.

### 15.2 Decision 2: the unload mark's broad scope

Recorded as accepted. Since 15.1 the primary's creation unloads nothing, so
round 11's `ciuki_drawable_lost` mark in `texture_resource_unload` now applies
only to the other discarding unloads. In DirectDraw those are the
swapchain's end at a cooperative-level change and the device teardown
paths. Its effect is unchanged: a GPU clear instead of a CPU clear for a
target whose drawable contents are already gone.

### 15.3 Item 3: `d3dsav.exe 7 <frames> r` and `acc-d3dsav-d3d7-retarget`

The mode follows the device-before-primary order of the DirectX 7 SDK's
"Blt instead of Flip" programs and of games that load resources first:

1. The exclusive level and 640x480x16.
2. An offscreen `3DDEVICE` render target in video memory with a 16-bit
   depth buffer, and the device on it. The stage cases are validated as in
   the plain run.
3. Render states (LIGHTING off, CULLMODE none, ZENABLE true, FOGCOLOR
   `0x00123456`).
4. A 64x64 `TEXTURE|VIDEOMEMORY` texture and a 64x64
   `OFFSCREENPLAIN|VIDEOMEMORY` sprite in the display format, each holding an
   RGB565 8x8-block pattern written with Lock.
5. One frame into the target with the texture (SELECTARG1, point sampling),
   which uploads the texture.
6. A `PRIMARYSURFACE|FLIP|COMPLEX|3DDEVICE` chain created with the device
   alive (timed).

Records the lead reads on the trial machine:

- `retarget7 primary ms=<n> state rt=1 zenable=1 lighting=0 cull=1
  fogcolor=00123456 viewport=640x480 depth=1 clear=00000000`. Checked:
  `GetRenderTarget`, the four states, `GetViewport`, the depth buffer still
  attached, and `Clear(TARGET|ZBUFFER)`. The duration of the creation is
  recorded.
- `retarget7 contents texture_samples=64 texture_mismatches=0
  blt_samples=64 blt_mismatches=0 sprite_samples=4096 sprite_mismatches=0`.
  Only the depth buffer is cleared. The texture is drawn 1:1 at (0,0) and the
  sprite Blt at (128,0). The target is Locked and the centre of every block
  compared, then the sprite's own 4096 pixels. A mismatch adds the first
  pixel and ends with `RESULT fail stage=retarget7-contents`. A wrong state
  ends with `stage=retarget7-state`.
- `retarget7 setrendertarget=00000000`: the device pointed at the chain's
  back buffer with its own depth buffer (round 11 item 3). The requested
  frames then Flip the chain (`RESULT pass path=hardware api=7 cases=<n>
  windowed=0 mode=retarget`).
- WineD3D's `[win32] load check=direct3d:primary-device-state-kept` and
  `direct3d:primary-contents-kept` records for the process.

Without a HAL device (QEMU: the GL provider refuses WineD3D) the program
ends with the fallback's `RESULT pass path=fallback api=7`. The case's
hardware steps are skipped there (`when` on the device record). `w` is
ignored by this mode. Acceptance case `acc-d3dsav-d3d7-retarget` (60
frames) in `tests/suites/acc-d3dsav.json`.

### 15.4 Host evidence

Fixture `retarget7` (every family full screen, and the windowed device on
Savage at 32 bpp) now also loads the texture and the sprite before the chain
and draws the texture once. After the creation it checks:

- no attachment transfer (the mock's attachment guard);
- the record;
- the GL texture WineD3D binds on unit 0 for the next draw holds the
  pattern (`glGetTexImage` of Mesa's copy: the pixels the draws sample);
- the sprite keeps the pattern.

The draw after the creation clears only the depth buffer.

`parked_2d7` now creates a primary on its return to full screen and checks
its CPU-path surfaces after it. Round 11 had to leave that creation out.

Negative run: `wineddraw`'s `surface.c` replaced by round 11's (Wine 9.0's
state-resetting reset with round 11's save/restore, plus only the new record
line). On Savage and SiS the texture after the creation reads
4096/4096 wrong texels (`000000` and `e3f248` for the expected `00005a`).
The texture is the discriminating check. The fixture's sprite Lock is not
expected to discriminate: a discarded sprite's pinned system-memory copy still
holds its bytes, and the discard shows only when WineD3D uploads the sprite
from `WINED3D_LOCATION_DISCARDED`. On hardware, `d3dsav.exe r` Blts the
sprite into the target and reads the result back.

`d3dsav_switch.c` runs the mode's control flow against mock objects with
pixel memory. It covers the normal run, `w r` (window ignored), and the two
failure injections `MOCK_BLANK_CONTENTS` (upstream's discard: 64/64/4096
mismatches, `RESULT fail stage=retarget7-contents`) and `MOCK_BROKEN_STATE`
(`stage=retarget7-state`). The H1 run ends "r" on the authored fallback
with its RESULT pass line. `tests/host/test_acceptance.py` replays the case
over fallback and hardware records, a contents failure (fails at once) and
a missing WineD3D record (the hardware path does not pass).

## 16. fx-wormsdd (2026-11-23): Direct3D decided at QueryInterface (supersedes sections 3 and 5.3)

Numbered 7 on the integration line; renumbered 16 when fx-d3dsav rounds 4-12
(sections 7-15) were merged with it.

Trial upd12o (boot 63) moved Worms Armageddon to WineD3D: `load
check=ddraw.dll:direct3d-client module=DirectX2D.dll`, then WineD3D's fake
windows and a crash in opengl32. Team17's DirectX2D.dll (WA 3.0, 1999) holds
`IID_IDirect3D`, `2` and `3` in a table of DirectX GUID constants (also
`IID_IDirectDraw`, `IID_IDirectDraw4`, `IID_IDirectDrawSurface`/`4`,
`IID_IDirect3DTexture`/`2`) linked without reference elimination; no
relocation references the Direct3D ones (its
code references `IID_IDirectDraw2` only, at 100010E7h and 100033BEh), and it
draws with 2D DirectDraw only (docs/validation/fx-wormsrun.md). The image
scan of section 3 (round 1, 4a6946172) treated it as a Direct3D client; the
start classification of section 5.3 (round 2) widened the same test to whole
processes. A GUID constant in an image proves nothing: modules built with
`INITGUID` or dxguid.lib and no `/OPT:REF` carry every DirectX GUID.

Windows decides nothing at load time: there is one `ddraw.dll`, and a
program becomes a Direct3D 1-7 client when it asks a DirectDraw object for
`IDirect3D`..`IDirect3D7` through `QueryInterface` (Wine 9
`dlls/ddraw/ddraw.c` `ddraw7_QueryInterface`; Wine's tests, which run on
Windows, reach Direct3D only so: `tests/ddraw2.c` 507, `tests/ddraw7.c` 542).

Now:

- **Loader** (`sdk/win32/ldr/loader.c`): no classification. The IID scan,
  the Direct3DCreate8/9 import scan, the deferred `ddraw.dll` binding and
  `w32_ldr_dynamic_name` are gone; every static `ddraw.dll` import,
  `LoadLibrary` and `GetModuleHandle` name the authored DirectDraw. Explicit
  `ddraw-wined3d` entries still decide (Half-Life's `hw.dll`).
- **Authored DirectDraw** (`sdk/win32/ddraw/direct3d.c`
  `dd_direct3d_query`), at `QueryInterface(IID_IDirect3D*)` of a device:
  1. after Wine's GL-refused hand-back: the Direct3D object without a HAL
     (section 5.2, unchanged);
  2. under an explicit `ddraw-wined3d` entry: `E_NOINTERFACE` (the answer
     before fx-d3dsav);
  3. on a **pristine** object (no live surface, palette or clipper of it,
     no live `DirectDrawCreateClipper` clipper): Wine's `DirectDrawCreate`
     or `DirectDrawCreateEx` (as the object was created, same driver
     argument) makes Wine's object; the authored object gives its lease back
     and becomes a forwarder of Wine's `IDirectDraw`, `2`, `4`, `7` (the
     program keeps its pointers); the cooperative level and display mode it
     had set are replayed; Wine's `QueryInterface` answers the request. The
     process is then a **proven Direct3D client**: `DirectDrawCreate`, `Ex`
     and `DirectDrawCreateClipper` return Wine's objects directly;
  4. otherwise `E_NOINTERFACE` (existing authored surfaces cannot move into
     Wine's DirectDraw); the process is proven all the same.
- Wine's GL-refused fallback during the hand-over calls back into the
  authored module (`dd_direct3d_no_hal` set); the authored object it returns
  is released and case 1 answers.
- Records (`[win32] load check=<detail> module=ddraw.dll`):
  `direct3d:requested` (first request of the process),
  `direct3d:handover-wined3d`, `direct3d:handover-refused-objects`,
  `direct3d:handover-unavailable`, `direct3d:handover-replay-failed`,
  `direct3d:proven-wineddraw`. The round-2 records `direct3d-process:*` and
  `ddraw.dll:direct3d-*` no longer exist.

Limit (decision for the lead in build/codex/fx-wormsdd-report.md): a
Direct3D program whose first request comes after it created surfaces on
the same object (Wine's own test helper `tests/ddraw2.c` 495-507 does so)
gets `E_NOINTERFACE` in that first session.

### 16.1 fx-wormsdd round 2 (2026-11-23): the Codex review findings

Lead decisions on round 1 (directive `fx-wormsdd`): the limit above is kept
(decision 1 (a)), proof of the process at the request is confirmed
(decision 2), and the stale recorded text of `config/wine9-d3d.json` moves
to fx-winerecord (decision 3). The Codex review raised three defects in the
hand-over. Each is fixed at its cause.

**P1: authored objects reaching Wine's methods.** A clipper belongs to no
DirectDraw object:

- Wine 9 `ddraw7_CreateClipper` simply calls `DirectDrawCreateClipper`
  (`dlls/ddraw/ddraw.c` 3481-3488);
- `struct ddraw_clipper` holds no DirectDraw pointer (`ddraw_private.h`
  401-408);
- `ddraw_surface7_SetClipper` (`surface.c` 4585) takes any clipper through
  `unsafe_impl_from_IDirectDrawClipper`, which asserts Wine's vtable
  (`clipper.c` 389-396).

Palettes behave the same way: `ddraw_surface_set_palette` (`surface.c` 523)
checks no owner. Blt, BltFast and AddAttachedSurface take any surface. So a
clipper made through object A could reach the `SetClipper` of a handed-over
object B's Wine surface. The same holds for a palette or surface of any
other authored object, and for anything created through a surviving
authored object after the hand-over.

The rule is now that authored and Wine objects never live side by side
(outside explicit `ddraw-wined3d` entries):

- An object is handed over only when it is the one authored object alive
  (`objects.c` `dd_handover_ready`). No other DirectDraw object may be
  alive, and no surface, palette or clipper, whoever created it.
- A proven process creates Wine's objects (`DirectDrawCreate`, `Ex`,
  `DirectDrawCreateClipper`) only while no authored object is alive
  (`dd_authored_alive`, record `direct3d:proven-authored-alive`).

Wine's surfaces therefore never receive an authored object. In the other
direction, the authored surface methods (`SetClipper`, `SetPalette`, `Blt`
and `BltFast` sources, `AddAttachedSurface`) now recognise their objects by
vtable (`dd_interface_is`), as Wine's `unsafe_impl_from_*` do, instead of
reading a `kind` field that a foreign layout would supply.

**P2: COM identity.** After the hand-over the forwarder sent
`QueryInterface(IID_IUnknown)` to Wine. That returned Wine's
`IDirectDraw7`, not the pointer the object had answered before. Microsoft's
[Rules for Implementing QueryInterface](https://learn.microsoft.com/en-us/windows/win32/com/rules-for-implementing-queryinterface)
require IUnknown to return the same pointer for the object's lifetime. Now
`QueryInterface` of a forwarder answers the object's own interfaces:

- IUnknown is entry 0, as in `dd_query`;
- `IDirectDraw`, `2`, `4` and `7` are entries 0-3;
- `IDirect3D`, `2`, `3` and `7` are entries 7-10, which forward to Wine's
  `IDirect3D*` of the same generation (`dd_forward_d3d_vt`, slots of Wine 9
  `include/d3d.h`).

Wine's `QueryInterface` still runs for each Direct3D request, because it
records the program's Direct3D version (`ddraw.c` 176-198). That version is
read by EnumDevices (3869) and by vertex buffers (`vertexbuffer.c` 456).
The first reference of each generation is kept. Wine never dereferences a
program-supplied `IDirectDraw*` or `IDirect3D*` (no `unsafe_impl_from_*`
exists for them), so passing the forwarders to Wine's `Initialize` methods
is safe.

Residual: objects that Wine creates still name Wine's object.
`IDirectDrawSurface7::GetDDInterface` and `IDirect3DDevice*::GetDirect3D`
return Wine's interfaces. Making Wine's DirectDraw answer through the
authored identity needs a platform-patch change, which goes with
fx-winerecord.

**P3: the hand-over is a transaction.** A failed `SetCooperativeLevel` or
`SetDisplayMode` replay was only logged, and the request still returned
success over a lost display state. Now the object becomes a forwarder only
after three steps on Wine's object succeed: the level, the mode, and the
Direct3D interface. Otherwise:

1. Wine's object is released, and Wine 9 `ddraw_destroy` sets
   `DDSCL_NORMAL` and restores its display mode (`ddraw.c` 421-424).
2. The authored object takes the program's level and mode back through its
   own methods (`device.c` `dd_device_restore`, which takes a new lease).
3. The request answers `E_NOINTERFACE`. The records are
   `direct3d:handover-replay-failed` and `direct3d:handover-query-failed`,
   plus `direct3d:handover-restore-failed` if the authored object could
   not take the mode back. In that last case its own state shows the loss,
   and its methods report it.

The process is proven all the same (the request was real, as in case 4).
Wine is never called with the DirectDraw lock held: the platform patch
calls `w32_ddraw_direct3d_no_hal` under its wined3d mutex.

## 17. Round 13: merge with the integration line (lead decisions of 2026-11-23 23:05)

The lead merged `wt/beta-img53L` into this worktree (`git merge --no-commit`);
the conflicts were resolved keeping both sides:

- `src/kernel/drivers/video/drm/drm.c`: round 5's `drm_window_open_refused`
  (it reads only the bound family's static `drm_driver` table, so it needs no
  user reference) beside fx-q3exit's reference-holding `drm_reap`.
- `apps/desktop/anim3d_mesa.c`: round 5's backend name `"mesa"` (DM12) with
  fx-anim3d's `clear` entry.
- `tests/host/test_mesa_sdk.py`: round 5's `NATIVE_USERS` and Windows-limit
  probe and round 6's measured stack budget (9.2), plus fx-redsd's structural
  conditions of the desktop exception (desktop target only, `compositor.h`
  and `driver.h` only, UI thread only, the reviewed GL entry points and
  enables, its coarse half-stack fallback chain), each user needing both a
  reason and an exception check.
- This record: fx-wormsdd's section (numbered 7 on the integration line) is
  section 16; `docs/validation/fx-wormsdd.md` points to 16.1.

fx-wormsdd removed the load-time classification (section 16): the records
`ddraw.dll:direct3d-process` no longer exist, and a process reaches Wine's
DirectDraw at its `QueryInterface(IID_IDirect3D*)`. Two consequences for
rounds 10-12 that the textual merge did not show:

- `acc-d3dsav-d3d7-2d` and `acc-d3dsav-d3d7-retarget` waited for
  `ddraw.dll:direct3d-process`, so on any image they would have timed out
  at that step. They now wait for `direct3d:requested`, as fx-wormsdd's own
  `acc-d3dsav-d3d7`. The replay in `tests/host/test_acceptance.py` feeds that
  record instead of the old two.
- `d3dsav.exe 7 <frames> 2` read `GetCaps` before its Direct3D request. The
  request hands the authored object over, so the caps came from the
  authored DirectDraw (`device.c get_caps`: `DDCAPS2_CANRENDERWINDOWED`
  always) rather than from the DirectDraw the 2D runs on. On the trial
  machine at 16 bpp (WineD3D's CPU path without windowed rendering) the
  window check would have been recorded with `judged=0` instead of being
  judged. The mode now asks for Direct3D first and reads the caps after.
  `d3dsav_switch.c` models the hand-over: the authored caps before the
  first `IID_IDirect3D7` request, the configured HAL's after it. With the
  old order, `test_d3d7_normal_level_2d` fails on its `ddcaps2=00000000
  judged=1` line.

Other modes request Direct3D before any `GetCaps` or surface: `run7` (every
full-screen, windowed, `c` and `r` run) queries `IID_IDirect3D7` right
after `DirectDrawCreateEx`, so its objects are pristine at the request.

## 18. Round 14: lead decisions of 2026-11-24 (01:10)

### 18.1 Decision 1: the authored DirectDraw's `DDCAPS2_CANRENDERWINDOWED`

Since fx-wormsdd (section 16) a process reaches Wine's DirectDraw only at its
first `QueryInterface(IID_IDirect3D*)`. A program that reads
`IDirectDraw::GetCaps` first (the DirectX 7 SDK framework's `d3denum.cpp`
enumerates the driver caps right after `DirectDrawCreateEx`) read the
authored object's caps, whose `dwCaps2` always carried
`DDCAPS2_CANRENDERWINDOWED` ("The driver is capable of rendering in windowed
mode", Microsoft, *DDCAPS (DX7)*,
<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddcaps_dx7>),
while Wine's DirectDraw reports it only where the family renders windows
(round 6, section 9: opengl32 `gl_caps_window`, Savage at 32 bpp).

Lead option (a): `sdk/win32/ddraw/glcaps.c` `dd_gl_window_rendering` asks
the question Wine's DirectDraw asks, the same way as WineD3D's adapter
(Wine 9 `dlls/wined3d/adapter_gl.c` `wined3d_caps_gl_ctx_create` with the
platform patch): a hidden `WS_OVERLAPPEDWINDOW` window of the screen's size
(a private class with `DefWindowProcA`), a double-buffered RGBA pixel format
of the display depth (`ChoosePixelFormat`, `DescribePixelFormat`,
`SetPixelFormat`), opengl32's private `gl_caps_context` made current with
the caller's context saved and restored, then `gl_caps_window` on that DC;
everything is released and opengl32 is unloaded again if the question loaded
it. The depth is the display depth the DirectDraw object found when it was
created (`dd_device.display.bpp`), as WineD3D reads it when Wine's object is
created. `device.c get_caps` asks once per object, at the first `GetCaps`,
outside the DirectDraw lock (window creation and the provider's capability
context run there; the caller's reference keeps the object alive), so 2D
programs that never read the caps pay nothing. No opengl32, no capability
context (the GL provider refused, as on the H1 adapter) or a missing entry:
the bit is clear, which matches the Direct3D without a HAL such a program
gets. `NOPAGELOCKREQUIRED` and `PRIMARYGAMMA` are unchanged. The authored
DLL imports `FreeLibrary` in addition.

Edge recorded: a program that changes the display mode before its first
`GetCaps` is answered for the creation-time depth, as Wine's object is, but
`gl_caps_window` reads the DC's depth at the time of the question; the
DirectX 7 and 8 frameworks read the caps before any mode change.

Host evidence:

- `tests/host/win32/ddraw/test_ddraw.py` `test_authored_caps_window_rendering`
  (engine mode `window-caps`, the whole authored DirectDraw with resolver
  stand-ins): set where the answer is yes at 32 bpp; clear at 16 bpp, for a
  family without window presents, without a capability context, without the
  entry and without opengl32; asked once per object; the window is never
  visible, has the screen's size and is destroyed, its DC released, the
  context deleted, the program's own current context restored, opengl32
  freed when loaded for the question; a second thread takes the DirectDraw
  lock during the question. With round 13's `device.c` the case fails (no
  question is asked).
- `tests/host/win32/d3d9/test_d3dsav.py` `DirectDrawFirstTests` (fixture
  option `--ddraw-first`): the same `glcaps.c` over each family's production
  opengl32 and Mesa driver, then Wine's DirectDraw `GetCaps` after the
  hand-over: `authored=wine=window_rendering`, 1 on Savage at 32 bpp, 0 on
  Savage at 16 bpp, Matrox, i810, SiS, Unichrome and Rage 128; no GPU client
  is opened by the question.
- `d3dsav_switch.c` (the hand-over model of `d3dsav.exe`) now gives the
  authored caps the HAL's own windowed bit.

### 18.2 Decision 3: upstream Wine fixes after 9.0 (driver method rule 3)

Source of the selection: fx-cxwinefix's inventory of the 483 commits of
`dlls/ddraw`, `d3d8`, `d3d9`, `wined3d` and `ddrawex` between `wine-9.0`
(`fd1153552d779e1ac14b0b1c48fbd1cde894eb0a`) and `wine-11.0`
(`db11d0fe6a169c457e23d007e20404643d067aa8`), batches B1-B8 in its order; B9-B14
are outside this round. Each upstream commit was fetched as its
`git format-patch` text from the GitHub mirror of the Wine repository
(`https://github.com/wine-mirror/wine/commit/<sha>.patch`) and applied to
the prepared Wine 9 tree in upstream order, conformance commits included:
production hunks with zero fuzz (a fuzzed hunk of `d8379aa2` landed in the
wrong function, which is how the rule was set), test hunks with the fuzz
the 9.0 test files need (each new test function was checked to sit at file
scope; a hunk that only appends calls to `START_TEST` is appended at its
end). A hunk that did not apply was written by hand from the upstream
change and is listed in `third_party/wine9-d3d/README.md` with its reason;
nothing else was reinterpreted. The recorded patch is regenerated from the
prepared tree for every changed file (`diff -u` against the pristine
vendored bytes) and checked to reproduce that tree from the pristine
inputs with zero fuzz.

Per batch: the platform patch, an incremental Wine 9 PE build and
`wine9_d3d.py --record` (per-batch hashes below; reproducibility is checked
by an independent second build of the final state, 18.4), the backport
regressions on every family with the fix reverted as the negative run, the
fixture matrix (UBSan every family, plain, windowed and `--backport`; ASan
on Matrox and Savage 32/16 bpp), `test_d3dsav`, `test_ddraw` and the
Direct3D candidate suites (`test_recipe`, `test_integration`,
`test_hl_d3d6`).

B1 (small cleanup and state-input fixes; upstream has no tests for them):

| Upstream commit | Change | Focused regression (`backport.c`) | Without the fix |
| --- | --- | --- | --- |
| [1600f2e6](https://github.com/wine-mirror/wine/commit/1600f2e6bd0d4624dad10f61d08439aca967ce95) | `ddraw_texture_init`'s failure path releases the draw texture's parent only when there is one | Savage 16 bpp: a 64x64 video-memory surface whose reservation `calloc` fails | UBSan: member access within null pointer (`texture.c`) |
| [2c8d4f5a](https://github.com/wine-mirror/wine/commit/2c8d4f5abd264f68565bd393bf7c9355ecfd762a) | RGB device description buffer of 64 bytes (Wine-Bug 56367) | `IDirect3D3::EnumDevices` callback writes 63 characters, twice | ASan: global-buffer-overflow |
| [eb262acd](https://github.com/wine-mirror/wine/commit/eb262acd2bca69b7c0d5c4ffa0e5fef066ff8707) | no division by a missing component's zero mask (Wine-Bug 56969) | RGB565, XRGB8888 and A8 keys with FE_DIVBYZERO/FE_INVALID unmasked | SIGFPE |
| [5b4237d2](https://github.com/wine-mirror/wine/commit/5b4237d2be3ef559473751271bef756780585cd7) | window DC released before the backup DC | the device's first `wglMakeCurrent` on window 7 fails once | window 7: 1 GetDC, 0 ReleaseDC |
| [83efb10b](https://github.com/wine-mirror/wine/commit/83efb10b598c11fb4fc16af06c051d7d8d1131fb) | MAXANISOTROPY 0 disables anisotropy | anisotropic filters with MAXANISOTROPY 0, zero GL errors | not reachable: no family exposes `EXT_texture_filter_anisotropic` |

B2 (Reset and managed-resource lifecycle; upstream conformance `10bd0238`,
`f3c28065`, `4ed71ed6`, `dba168f0` in the patch):

| Upstream commit | Change | Focused regression | Without the fix |
| --- | --- | --- | --- |
| [c9a49ed5](https://github.com/wine-mirror/wine/commit/c9a49ed5f80b9ad579faecbe7d10f6e54a96074f) | a state-resetting `wined3d_device_reset` ends an open scene; d3d9 clears its own flag | Direct3D 8 and 9: BeginScene, Reset, EndScene `D3DERR_INVALIDCALL`; the same after a device loss inside the scene; Direct3D 7: a scene stays open across the primary's creation (reset without the state, round 12) | EndScene `D3D_OK` after the Reset |
| [769e0e2f](https://github.com/wine-mirror/wine/commit/769e0e2f4a90e12213cf2addee3ccddfb322c9f9) | managed textures get their system memory at creation and start there (Wine-Bug 58483) | a failed system-memory allocation fails `CreateTexture`; one- and two-level managed textures written through read-only locks are uploaded as written, a later read-only write is not, a Reset reloads the system copy | creation succeeds (no allocation yet); the content checks pass with and without the fix on these families |

The scene end applies to state-resetting resets only, so DirectDraw's
primary creation (round 12) never ends a Direct3D 7 scene. The managed
textures' system memory is the same a program's first Lock allocated
before; no memory limit changes.

B3 (pinned system memory and the X byte; lead D3: the final upstream CPU
behaviour; conformance `48ecde18` with `b712d6c8`'s test hunk, `4cfe7510`):

| Upstream commit | Change | Focused regression | Without the fix |
| --- | --- | --- | --- |
| [d6204ccd](https://github.com/wine-mirror/wine/commit/d6204ccd54fd2cb6404d86ce5d89ed92c856db0a) | blits use a system-memory surface's own system texture | (part of the sequence below) | not distinguished by it |
| [469442db](https://github.com/wine-mirror/wine/commit/469442db9edc595ebfb3bb76ab326eb9c2aa600c) | `cpu_blitter_clear_texture` helper | (refactor) | |
| [5942da6c](https://github.com/wine-mirror/wine/commit/5942da6c6ca66170d3546016328c4c3e0cf8f1b5) | colour fills of system-memory surfaces on the CPU, on their system texture (Wine-Bug 56205) | XRGB fill keeps X = 0, rectangle fill, a kept Lock pointer sees the fill and its writes reach a BltFast, all without hardware work; a partial video-memory fill still issues GPU commands, no readback | the kept pointer reads `0000`, the BltFast copies the GPU fill |

`b712d6c8` (a GPU fill read back into system memory) is the intermediate
upstream fix `5942da6c` replaced; only its test hunk is taken. Because
`5942da6c` removes the function `b712d6c8` had added, its `ddraw/surface.c`
change was written into 9.0's colour-fill branch by hand (README). Video
memory keeps WineD3D's GPU clear, including the parked-target rules of
rounds 8-12 (the system-memory branch only takes `DDSCAPS_SYSTEMMEMORY`
destinations).

B4 (overlapping stretched Blt to self; conformance `f14062ca` `test_blit_to_self`):

| Upstream commit | Change | Focused regression | Without the fix |
| --- | --- | --- | --- |
| [12444052](https://github.com/wine-mirror/wine/commit/12444052a77632222d7b1616a256ad3a12ecfdba) | `surface_cpu_blt` stretches from a copy of the source when source and destination are one sub-resource (Wine-Bug 57283) | upstream's four cases plus Y-only, X-only and non-overlapping, every pixel; the copy's allocation made to fail | XY stretch: 108 wrong pixels (also with the failed allocation, upstream's in-place fallback) |

B5 (FFP matrix updates; no upstream test):

| Upstream commit | Change | Focused regression | Without the fix |
| --- | --- | --- | --- |
| [5f0d6afc](https://github.com/wine-mirror/wine/commit/5f0d6afcd7b27b6af381d8c99ab9cb692933d09c) | the vertex declaration and viewport handlers re-apply the projection (and world) matrix even when it is dirty (upstream `ffp_gl.c`, Wine 9.0 `state.c`) | Direct3D 8/9: GL projection and modelview after XYZRHW -> new matrices -> XYZ equal a clean XYZ draw's, zero GL errors | passes too: not distinguished on the six families (guard) |

B6 (API and caps accuracy; conformance `119499505`'s, `f95380c0`, the d3d9
`test_format_conversion` of `d8379aa2`, `9fc3862d` and `211bc1ce` in the
patch):

| Upstream commit | Change | Focused regression | Without the fix |
| --- | --- | --- | --- |
| [03321ea6](https://github.com/wine-mirror/wine/commit/03321ea66a6d47b44dff9e8f302ae1e5a918531e) | d3d9 non-indexed draws with instance count 0 | XYZ `DrawPrimitive` from a vertex buffer and `DrawPrimitiveUP`, a hardware draw each | the vertex-buffer draw draws nothing (WineD3D's instancing path without `ARB_instanced_arrays`) |
| [119499505](https://github.com/wine-mirror/wine/commit/11949950509a8cc569f1c28e39d6bdcda52eb5d1) | video-memory placement asks for the surface's own binding only | Z-buffer and 3D target without memory caps: `DDSCAPS_VIDEOMEMORY`, a device clears the depth | the Z-buffer is placed in system memory |
| [d8379aa2](https://github.com/wine-mirror/wine/commit/d8379aa2cc33e5b69c0ddceff59921e0822c7722) | `wined3d_check_device_format_conversion` from the formats' blit capability; d3d9 identical formats `S_OK` after the no-HAL refusal (hand-placed, README) | same `D3D_OK`, D16 source and A8 destination `D3DERR_NOTAVAILABLE`; no HAL: `NOTAVAILABLE` (`--gl-refused`) | everything `D3D_OK` |
| [0f54ca3f](https://github.com/wine-mirror/wine/commit/0f54ca3feafcae8152ca9053efee99ae18d3e71a) | UpdateSurface refuses multisampled surfaces | not reachable: no family offers multisampling | |
| [696270eb](https://github.com/wine-mirror/wine/commit/696270ebc8919d4e19130636fea03a244408f291) | `dwZBufferBitDepths` from the depth formats the adapter offers | equals `EnumZBufferFormats` (D16, D24) | 0 |

`03321ea6` matters beyond conformance: on all six families a Direct3D 9
program that draws untransformed geometry with `DrawPrimitive` from a vertex
buffer drew nothing before this round (the fixture's Direct3D 9 scenes use
transformed vertices through the user-pointer path, which WineD3D draws in
immediate mode, so the matrix never showed it).

B7 (vertex upload policy, Wine-Bug 44863, Prince of Persia 3D; conformance
`08c34e3f` `test_vb_desc`):

| Upstream commit | Change | Focused regression | Without the fix |
| --- | --- | --- | --- |
| [498f0f11](https://github.com/wine-mirror/wine/commit/498f0f115db61b7259dde738aef6804d4c062fcd) | version 4 vertex buffers in system memory | a 4096-vertex `IDirect3DVertexBuffer` drawn with `DrawPrimitiveVB`: 80 bytes through the user-pointer route | 0 bytes: drawn from a GPU buffer |
| [4d289c0c](https://github.com/wine-mirror/wine/commit/4d289c0cb833384a07e85976d98d30e52b3686bd) | `DrawIndexedPrimitive` uploads only the indexed range, base vertex shifted | 4096 vertices, indices 4000-4003: 92 bytes uploaded, one draw | 81932 bytes |
| [6f2466ea](https://github.com/wine-mirror/wine/commit/6f2466ea0c20245955d0d2b13b5162a1fe62815b) | `dwMaxVertexCount` 2048 (Windows 9x drivers' value; not enforced) | HAL `dwMaxVertexCount` 2048, a 4096-vertex buffer still created and drawn | 65536 |

No memory limit is introduced: 2048 is a reported value, and larger buffers
and draws keep working (upstream comment, checked by the regression).

B8 (primary, window and full-screen presentation; conformance `0fc4abbc`):

| Upstream commit | Change | Focused regression | Without the fix |
| --- | --- | --- | --- |
| [b2494e99](https://github.com/wine-mirror/wine/commit/b2494e993259d12c7077f2382080c9068d65a799) | releasing the primary after a mode change invalidates the window (Wine-Bug 57599) | one `RedrawWindow` on window 7 | none |
| [98d1f8bb](https://github.com/wine-mirror/wine/commit/98d1f8bb3847b18ca0797cbc58e9a65311a21381) | GDI's front buffer is recognised by `DDSCAPS_PRIMARYSURFACE` (a single primary has no `DDSCAPS_FRONTBUFFER`; Wine-Bug 53751; first hunk hand-placed, README) | exclusive level, popup in front, single primary filled: swapchain route, no screen DC | the screen-DC `BitBlt` route |
| [3c99dab7](https://github.com/wine-mirror/wine/commit/3c99dab751d8b3dac56694721ba6b09edd9c5e47) | full-screen swapchains use the back buffer size, not the client rectangle | D3D9 full-screen `Present` with an empty client rectangle presents once, no GL errors | passes too (the WGL present uses the drawable size); guard |

Finding: Wine's swapchain route for GDI's front buffer writes the whole
front drawable on these no-FBO families (921,600 attachment bytes for one
32x32 fill at 320x240x32). It is the route a single-primary Direct3D program
already took when its window was foreground; 2D-only programs stay on the
authored DirectDraw. Recorded as a measurement item, not changed. On Rage
128 the same route never ends (WineD3D: `B8G8R8X8` not texturable, endless
`GL_INVALID_OPERATION` from `glDisable(GL_TEXTURE_2D)`), also with the
program's window in front, i.e. before `98d1f8bb` too: a pre-existing defect
of that family's path, reported as a decision item; the regression skips
that case on Rage 128 with a printed reason.

### 18.3 Decision 4 (D2): the Wine 9 conformance programs

The upstream test hunks of every batch are in the platform patch, so the
prepared Wine 9 tree holds the patched `dlls/ddraw/tests`, `dlls/d3d8/tests`
and `dlls/d3d9/tests`. `tests/host/win32/d3d9/conformance.py` configures that
tree a second time, without `--disable-tests`, in `build/win32/d3d9-tests/`
and builds `ddraw_test.exe`, `d3d8_test.exe` and `d3d9_test.exe` with the
canonical i686 cross flags; the PE recipe (`scripts/win32/wine9_d3d.py`, its
record and its four DLLs) is untouched. As `wine_upper.py
conformance_build` does for the Wine 10 units, an import that the core
builtin store, the reused upper DLLs and the recorded Wine 9 graphics PEs do
not export is bound to a stub inside the program (`ERROR_CALL_NOT_IMPLEMENTED`)
and listed: only `kernel32!GetProcessId` (the test framework's). The units
the batches touch run on the H1 adapter (`test_conformance.py`: production
loader, confined i386 process, graphics PEs staged as in the image).

The adapter has no GL provider: WineD3D refuses its adapter, a Direct3D
request through DirectDraw comes back to the authored DirectDraw without a
HAL, and Direct3D 8/9 objects sit over the NO3D adapter. The device tests of
these units therefore skip on H1, and their DirectDraw 2D tests run against
the authored DirectDraw (a test program imports `ddraw.dll`). The H1 run is
load, binding and API evidence for the PEs, not rendering evidence; the GPU
paths of the backports are covered by the fixture's `--backport` regressions
on the six Mesa families and by the trial machine.

### 18.4 Host evidence

Final platform patch `a001f74adb111837a2893ca32cab376ad35c2ef06d4736502abeb4c44e670b86`
(51 files reproduce the prepared tree from the pristine inputs with zero
fuzz), recipe `4617ffea71bc5f13d21722213922fb999c390b73661022bdcd0d72853a95da78`.
An independent fresh build (`wine9_d3d.py --output` into a disposable
folder: archive, vendored bytes, patch, configure, four DLLs) reproduced all
four recorded PEs byte for byte with the same bases and sizes; the folder was
deleted after the comparison.

| PE | Round 13 | Round 14 (after B8) |
| --- | --- | --- |
| `wined3d.dll` | `555067ac...` | `000d04f42b34b941f28c68a70188930316116c573be87d9a0d46b85af8af7f82` |
| `d3d8.dll` | `ed8ea48c...` | `9b0ebf3ec8e09a66ecaa3e6d42c7657a3ea627cb77c9ab89459be0ecf62f3037` |
| `d3d9.dll` | `92677fd5...` | `2bfa35ac0cb4c3abc8cabdd0a084a11cb8bcf5c2e77e8db7e2acbe23ee936420` |
| `ddraw.dll` (`wineddraw.dll`) | `4e416d1e...` | `f67b837d618b5107df5e12a62e99170eebb0e90135ca3fd2d9c167bbe7e242ec` (size 356,352) |

After every batch: the fixture matrix (UBSan on the six families, plain,
windowed and `--backport`; Savage 32/16 bpp variants; ASan+UBSan on Matrox
and Savage 32/16 bpp), `test_d3dsav`, `test_ddraw`, `test_recipe`,
`test_integration` (its first run after a recipe change adopts the recorded
PEs, the rerun is current) and `test_hl_d3d6`: green, except two fixture
findings recorded above (Unichrome's 4x4-level readback in B2, fixed in the
regression; Rage 128's front-buffer route in B8, skipped with its reason).
`docs/validation` is unchanged: the evidence of this round is host evidence
of the graphics lane, recorded here and in the README.

## 19. fx-d3dquery: shared DirectDraw/Direct3D ownership (2026-11-27)

This is directive `fx-d3dquery`, including the Round 2 amendments required
by `build/codex/d3dquery-design-review.md`. The contract replaces section
16's pristine-object/process-wide handover restrictions. Runtime completion
and its evidence are recorded separately in the Round 2 report; the design
alone does not close MM-10. No Windows runtime execution or hardware
qualification is claimed here.

### 19.1 Primary sources and the actual boundary

| Primary source | Observation and consequence |
| --- | --- |
| Microsoft DirectX 6 SDK, [Immediate Mode Object Types](https://library.thedatadungeon.com/directx6/devdoc/live/directx/imover_8cys.content.htm) | Direct3D 1/2/3 are interfaces of the DirectDraw object; texture interfaces belong to surfaces. Public identity belongs to those objects, independently of the rendering provider. The search transport returned the text; a subsequent direct fetch was unavailable. |
| Microsoft DirectX 7 SDK, [Accessing Direct3D](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imover_3p9g.content.htm) and [Creating a Direct3D Device](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imover_0v50.content.htm) | The DirectDraw/Direct3D interface query precedes device creation and accepts an existing render-target surface at CreateDevice. The SDK distinguishes the legacy DirectDraw factory from DirectDrawCreateEx and its Direct3D7 family. Provider selection is not an application-visible replacement of the original objects. |
| Microsoft [COM QueryInterface rules](https://learn.microsoft.com/en-us/windows/win32/com/rules-for-implementing-queryinterface) | Preserve the canonical IUnknown pointer, a fixed supported-IID set and reachability between supported interfaces. Every returned interface owns a reference. An allocation or provider failure must not turn a supported IID into E_NOINTERFACE. |
| Wine 9 [ddraw.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/ddraw.c), `ddraw7_QueryInterface`, AddRef/Release and `ddraw_destroy` | DirectDraw and Direct3D interfaces share one implementation. Query records the requested D3D version and does not test for live child objects. Wine has distinct DirectDraw version counters; D3D 1/2/3 use the DD1 counter and D3D7 uses DD7. Destruction restores mode/level, so a disposable second display-owning root is unsafe. Wine explicitly documents its broader-than-Windows interface-generation support. |
| Wine 9 [surface.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/surface.c), `ddraw_surface7_QueryInterface`, `GetDDInterface`, attachment/blit methods and `unsafe_impl_from_*` | Surface and texture interfaces must keep their surface identity. Wine consumes private surface implementations, not arbitrary COM-compatible layouts. Parent getters and methods returning or accepting surfaces all need translation; wrapping only CreateDevice is insufficient. |
| Wine 9 [clipper.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/clipper.c), [palette.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/palette.c) and [ddraw_private.h](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/ddraw_private.h) | A clipper has independent lifetime, with no DirectDraw parent field; Wine's clipper/palette conversions assume Wine layouts. Keep standalone and cross-root clippers/palettes as public objects, with provider-specific private views. |
| Wine 9 [device.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/device.c), QueryInterface, GetDirect3D, GetRenderTarget and texture methods | Device identity is distinct from root identity (with legacy aggregation rules). Returned parent/target/texture pointers must map back to the public objects; the private Wine root must not escape through a getter. |
| Wine's Windows-run [ddraw2 tests](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/tests/ddraw2.c), lines 464-512, and [ddraw7 tests](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/tests/ddraw7.c), lines 505-550 | Both create a render target and, at normal cooperative level, attach a window clipper before querying Direct3D. DD7 then releases its DirectDraw pointer. The vendored, manifest-pinned sources were read because both web fetches were unavailable. They specify the required creation and release orders; they are not a Windows 98 run performed here. |

All eight consulted Wine implementation/test files match their SHA-256
entries in `third_party/wine9-d3d/UPSTREAM.json`. The palette web fetch was
also unavailable; its unsafe conversion was checked in that pinned source.

The supplied Windows 98 Resource Kit, `wrkc12_1.htm`, Overview of
Multimedia / DirectX, was read from the owner's read-only extraction. It
distinguishes DirectDraw blitting/flipping and Direct3D rendering, but does
not specify this COM lifetime boundary. No private text is reproduced.

Repository comparison: `objects.c:dd_handover_ready` inspects the global
authored-object list, not only this root's children. `direct3d.c` changes
the root's vtables only after Wine creation, level/mode replay and a D3D
query; `device.c:dd_device_give_back` also loses its surfaces. The forwarder
returns raw Wine children and `dd_direct3d_forward` changes later factories
process-wide. `surface.c:init_surface` retains its authored root;
`dd_surface_destroy` releases that reference, attachments, clipper, palette
and private data. These are real ownership edges that cannot be discarded
or recreated during QueryInterface. Existing host `engine.c` cases 5/5b in
`direct3d_handover` currently assert the MM-10 refusal.

### 19.2 Proposed public objects and private provider views

Keep the authored DirectDraw root and every already-issued interface at
their existing addresses for their whole lifetimes. Its Direct3D interfaces
use that root's canonical IUnknown (entry 0). Keep authored surfaces,
clippers and palettes as the public objects, both before and after the
query. A separate Wine root is a private rendering implementation, bound
to exactly one public root; it owns no independent application display mode.

Ordinary DirectDrawCreate, Ex, COM activation and DirectDrawCreateClipper
continue returning public authored objects even after a Direct3D query.
Remove the process-wide raw-Wine factory switch for this path, together
with the pristine/global-object exclusion, only when the bridge is complete.
A process-use diagnostic may remain; it must not decide object layout.
Another root may remain entirely 2D. Querying root A never promotes root B
or all outstanding process objects. Explicit `ddraw-wined3d` bindings retain
their separate entry policy; a genuinely foreign object must receive the
method's existing invalid-object/parameter error before any private cast.

Each surface has at most one private Wine view for its owning root. A
clipper or palette can have a view in each consuming provider root; a view
is keyed by public object identity and provider identity, not by the object
used to create it. Public attachments retain the public clipper/palette;
view caches do not acquire a public reference merely by existing. Detached
or outliving clippers/palettes remain usable and mutable. Cross-root
surface operations retain their existing legality checks and use an
explicit synchronized copy when legal, never a surface from the wrong
Wine root.

The implementation needs a private, versioned provider operations table in
the authored module and the Wine platform patch: root open/close without
display ownership; resource view acquire/release; upload/readback and
completion; display-state notification; and identity export/import. It is
an internal DLL boundary, not a kernel ABI or public SDK extension. Reject
an absent or mismatched table as provider unavailable without touching any
existing object. Exact C signatures and the complete slot audit belong to
the reviewed implementation round.

All COM object arguments must be unwrapped to the appropriate private Wine
interface before calling Wine; all object results/callback arguments must
be mapped back, with the public method's reference semantics. Cover root
Create/Duplicate/EnumSurfaces, GetGDISurface/GetSurfaceFromDC; surface
attachments, enumerations, Blt/BltFast/Flip, clipper/palette getters/setters,
GetDDInterface, texture aliases; D3D CreateDevice, render-target and texture
getters/setters, Load/texture Load, and legacy device/texture queries and
handles. Retain NULL-argument semantics and generation-correct vtables.
Identity maps use held private objects and a generation, never a stale
reusable pointer. No authored interface reaches Wine's unsafe casts.

D3D device/texture wrappers and the Wine private parent-return hooks must
close every reverse route. GetDirect3D returns the public root's interface;
GetRenderTarget/GetTexture return the existing public surface identity.
Texture aliases use their public surface's IUnknown. Legacy D3D1 device
aggregation follows Wine's existing outer-unknown behavior, rather than
creating an unrelated identity. Other Wine D3D children can be wrapped
without changing their distinct COM identities. Public DD wrappers must
never escape to a raw-Wine parent through a child method.

### 19.3 Query, data and display state

For a supported IID, QueryInterface returns the preallocated public D3D
interface and exactly one public reference, regardless of live objects,
lost surfaces, an outstanding Lock/GetDC, or another root. Unsupported IIDs
return E_NOINTERFACE with a NULL result. Supported generation masks are
fixed at root creation; provider loading/allocation errors are reported by
the operation needing the provider, not as changing interface support.
COM-created, uninitialized roots keep their Initialize contract; the query
does not initialize them. The no-HAL case still exposes its interfaces and
enumerates/creates devices according to actual provider availability.

Open the provider lazily for an operation needing it, outside the authored
mutex. Pin the root/resources, snapshot their generation and state, build
private objects, then recheck before publishing under the mutex. Keep a
single initialization in flight per root; simultaneous queries need no
provider initialization and simply AddRef their public result. A racing
mutation invalidates a staged resource snapshot; retry or return the
operation's normal busy/resource error. It does not fail QueryInterface.
On allocation, bind, upload or capability failure release only staged
private references. Preserve the public objects, contents, references and
mode. Never enter a new panic path or run Wine/application callbacks while
holding the authored mutex; do not acquire the authored mutex through a
Wine callback while holding Wine's mutex either. Stage callback work or
use pinned immutable snapshots to avoid both lock orders.

Keep one logical resource with explicit CPU/provider content generations:

| Operation | Ownership and synchronization rule |
| --- | --- |
| QueryInterface | No surface allocation/copy, lock/DC replacement, loss, display replay or presentation. |
| Lock/GetDC, CPU Blt source or destination read | Finish prior provider writes and copy back the newest contents before exposing/reading CPU storage. Respect READONLY, subrect, pitch and masks; do not invalidate an outstanding pointer/DC. |
| Unlock/ReleaseDC, CPU Blt/fill and client-memory SetSurfaceDesc | Mark the affected CPU content newer. Import/upload before the next provider read; retain caller storage and its ownership. A busy resource remains busy for operations that use it. |
| D3D draw/Clear/texture Load and render-target changes | Import the current target, textures and depth/attachment graph, retain them through completion, and mark written views newer. Repeated GetRenderTarget/GetTexture reuses the same public identity. |
| Flip, including target override | Rotate backing roles consistently for the public chain and private views. Synchronize the selected current front buffer before presentation; never leave Wine and the authored chain with different front/back associations. |
| Palette/clipper/color key/gamma/private data | Keep public metadata authoritative; update/rebind consuming views by generation. Preserve palette entries, clip-region/window semantics, keys, private-data references, uniqueness values and gamma; do not double-release application IUnknown data. |
| Loss/Restore and real display changes | Only the public root processes lease revocation and invalidates both views. Preserve SYSTEMMEMORY as today; restore video resources and implicit chains with existing content-loss semantics. QI/provider attachment alone causes no loss. |

A CPU allocation and GPU view are representations of one resource, not two
independently writable surfaces. Count actual storage once per allocation,
including extra view memory against the relevant budget. No universal
zero-copy assumption is made: primary/video/depth resources cannot all be
imported with DDSD_LPSURFACE. Correct synchronization uses WineD3D's existing
resource transfer/completion paths. Any required readback/upload must be
measured and must not be reported as passing an existing no-software-span
GPU gate. Presentation optimizations need the same identity/coherence
tests; no new renderer or fabricated acceleration caps are proposed.

The public root remains the sole owner of HWND, cooperative level, logical
mode, USER lease/token/generation, primary and pacing. Provider open borrows
the current drawable/state through the platform boundary; it must neither
call dd_device_give_back nor replay public SetCooperativeLevel/SetDisplayMode.
Private Wine root teardown must skip its ordinary mode restore/release for
this borrowed-display binding. Ordinary explicit Wine roots retain their
normal teardown. Actual application level/mode changes notify the provider
under the same logical transaction and normal surface-loss rules. Unrelated
roots cannot steal the active exclusive lease by querying or opening a
provider. The authored primary and existing clipper remain the presentation
authority; Wine rendering integrates with the existing drawable/present
boundary and does not create a second application primary or pacing worker.

### 19.4 References and destruction

Keep public references separate from private Wine references. Each returned
public pointer adds one public reference, never an extra reference per
cached Wine interface. A surface keeps its root's storage alive with the
creation-interface reference or internal pin described below; surface
attachments retain their public resources; a D3D device retains its root,
target and bound resources while required. Releasing the application's
DirectDraw pointer before its D3D pointer, surface or device must be safe.
A clipper/palette does not gain a public root lifetime dependency just
because it has a private view. Releasing all D3D interfaces while keeping a
DD pointer does not discard resource or rendering state needed by a later
query.

Creation-time parent ownership is independent of a cached provider view.
The Windows-run Wine 9 [refcount tests](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/tests/refcount.c)
(`test_ddraw_refcount`, lines 93-193) require this table. The creating
interface, rather than the root's factory or a later surface QI, selects
the parent edge:

| Created object | Through DD1/DD2 | Through DD4/DD7 |
| --- | --- | --- |
| Explicit surface | No observable parent AddRef | Retain the creating interface until final resource destruction |
| Palette | No parent reference | Retain the creating interface until final palette destruction |
| Factory or standalone clipper | No parent reference | No parent reference |

The implementation may use a separate, unobservable lifetime pin to keep
an authored legacy surface's backing device safe; this must not manufacture
a DD1/DD2 public AddRef. A palette attached to a different root keeps its
original creation-time parent edge. An unattached DD4/DD7 palette can be
the last child keeping a display owner alive. A standalone clipper cannot.

Avoid a root/view/surface ownership cycle: root lists and identity maps are
weak registries; a cached private view holds no public AddRef back to its
owner. In-flight operations and devices hold explicit public pins instead.
Final public Release is insufficient to retire a surface identity while
an underlying provider resource remains retained by a device, binding,
in-flight operation or state block. Keep the mapping and public wrapper
storage until those resource references end; a getter may legitimately
return the same identity after the application's reference reached zero.
The mapping is weak and must not itself retain the provider resource.
Remove the mapping before dropping its final storage pin. Release device
bindings/completions
before targets; retire resource views before the provider root; release the
public root's display once at its final destruction. Do not release a
borrowed display from a private Wine destructor. Preserve the existing
process-termination detach policy: no application private-data IUnknown
calls from DllMain after thread teardown.

The current authored root uses one counter across its interfaces, unlike
Wine's version groups described above. MM-10 must balance public references
and retain current valid clients without silently changing those observable
counts. Exact Windows generation-counter conformance is a separate review
choice below, not an assumed consequence of provider sharing.

State-block retention follows Wine's
[stateblock implementation](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/stateblock.c)
and Windows-run [stateblock tests](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/d3d9/tests/stateblock.c):
recording retains each recorded texture, EndStateBlock transfers those
references to the resulting block, and CreateStateBlock retains textures
selected by its state mask. Capture acquires replacement references before
releasing the previous contents; it changes only the states selected by
that block. Apply leaves the block alive and retains the applied textures
in device state. Delete releases the block's references independently of
current bindings. Device destruction releases active state, unfinished
recording and every remaining block. Failure leaves earlier contents and
references intact. Texture identity is retained through every one of
these edges, including bind/capture/unbind/application-Release/apply/
GetTexture and capture-replacement/delete/device-destruction orders.

The root's Direct3D family is fixed at factory creation, following the
period SDK rather than Wine's documented compatibility exception:
DirectDrawCreate exposes D3D1/2/3, DirectDrawCreateEx exposes D3D7. COM
CLSID_DirectDraw and CLSID_DirectDraw7 select those respective families,
including before Initialize. Querying a different DD interface does not
change the family. This is separate from numeric per-generation counter
fidelity: the latter is not required to implement factory-specific masks.

### 19.5 Implementation gates after review

Extend the existing host engine with a strict fake private provider that
rejects foreign interfaces, records ownership/transfers and injects each
allocation/bind failure. Do not leave cases 5/5b asserting the old refusal.
Then exercise the actual Wine platform bridge in the graphics fixtures;
fake-provider passes alone cannot establish that Wine accepts the views.

| Required matrix | Assertions |
| --- | --- |
| D3D first; surface, primary/flip chain, palette, clipper first; every permutation of surface/palette/clipper; all alive together | QI succeeds for the supported family; existing pointers, descriptors, bytes, metadata and lease remain unchanged. Include factory and standalone clippers, attached-only references, caller-memory and lost surfaces. |
| Root A with children, query B; query A with B alive; palette outliving A then attached to B; shared standalone clipper | No global exclusion, cross-provider private cast, dangling owner or layout change in later factories. |
| Legacy DD/D3D1/2/3 and DD7/D3D7; COM activation before/after Initialize; explicit binding and no-HAL | Fixed supported-IID set; reflexive/symmetric/transitive QI; stable IUnknown for every root/surface alias; generation-correct parent getters. Unsupported IID yields NULL without a ref leak. |
| Parent first, D3D first, surface/device first, attachments last; release D3D then query again; repeated AddRef/QI/Release | Balanced public/private counters, state retained, no root/view cycles, one display release and zero live allocations/views at the end. Check numeric refcounts separately from lifetime. |
| Held Lock/DC during QI; CPU write -> D3D read/write -> CPU read/Blt/Flip; palette/clip updates after import | Original pointer/DC stays valid, independent pixel oracle agrees, both providers see the newest data, no stale front/back view. |
| Windowed/exclusive mode set before query; revocation, Restore, mode change; provider/resource failure and concurrent creation/release/query | No QI-induced mode/lease/surface change, no duplicate primary/presenter, clean rollback of staged objects, no deadlock or resurrection. |

Run host tests serially with nice -n 19. The review-round baseline and exact
commands are in `build/codex/d3dquery-report.md`; no new-behavior test is
claimed yet. Step 2 also needs sanitizer runs of the expanded DD host
suite and the real Wine graphics fixtures, followed by the lead's i386 H1
loader/conformance runs outside this sandbox. H1 has no GL provider and
therefore cannot qualify rendering; keep rendering evidence separate.

Lead review decisions before step 2:

1. Approve the per-root private resource bridge and borrowed-display
   boundary, including Wine platform-patch changes, as the MM-10 fix.
   Removing the guard alone permits unsafe casts; replacing all 2D sessions
   with Wine at creation would undo the established authored 2D route.
2. Round 2 adopts the SDK's legacy/DD7 families as required by review P2.
   Per-generation numeric root counters remain a separate conformance item;
   creation-interface parent references follow the table above.
3. Review transfer/presentation costs against the existing GPU gates in the
   implementation round. A passing QI is necessary; coherent rendering and
   unchanged 2D behavior are also acceptance requirements.

Round 2 authorizes implementation after correcting all three review
findings. Its report must distinguish implemented behavior, host evidence
and outstanding real-provider or external-sandbox gates.

### 19.6 Round 2 implementation status

This records the first implementation round. Section 19.9 supersedes its
description of the public handover path and remaining wrappers.

The authored root and its existing forwarder now enforce the creation-time
legacy/DD7 family mask. COM activation records the class separately from
the requested DD interface. DD4/DD7 surfaces and palettes retain the
creating interface. DD1/DD2 surface storage uses a separate internal device
pin, excluded from public AddRef/Release results; legacy palettes and all
clippers have no creation-time parent reference. Palette attachment across
roots preserves the original parent. DLL cleanup drops palette parent
edges before forcing roots to their final counts. Dedicated host engine
cases exercise these changes, including allocation rollback and release
orders.

The continuation in section 19.7 adds the private resource protocol, staged
view registry and borrowed-root teardown. The public D3D interface/device
bridge and state-block/public-identity retention remain unimplemented.
The old global handover exclusion, raw Wine factory switch and QI-triggered
display handover remain in the runtime. Its cases 5/5b still test the old
refusal. The existing no-HAL switch also still changes successful QI
availability; the new family mask alone does not satisfy static COM
interface support. Later raw Wine factory objects retain Wine's broader
generation policy. Consequently MM-10 remains open and the complete matrix
in section 19.5 has not passed. See the Round 2 report for exact host
evidence and outstanding work.


### 19.7 Round 2 continuation: private resource protocol (2026-11-27)

The internal boundary is `sdk/win32/ddraw/provider.h`, version 1, with an
exact-size handshake. It uses fixed-width scalar fields and opaque private
COM pointers; it is neither a public SDK extension nor a kernel ABI. Its
operations open a private root, borrow a display snapshot, create surface,
palette and clipper views, transfer rows, attach depth views, bind metadata,
query private aliases and release private references. A missing export or
mismatched table is an operation failure; it cannot change public QI support.
Every output is staged and cleared on failure. Public interfaces never cross
this table. Private views are keyed by public identity and provider root.

The Wine implementation initializes its own root directly, bypassing the
public factories and their authored fallback. Borrowed roots skip ordinary
cooperative-level/display restoration at destruction. Borrowed display updates
store state without SetCooperativeLevel or SetDisplayMode. Resource views use
ordinary Wine surfaces and its Lock/Unlock transfer path, preserving its
completion, format and pitch rules. A public primary is represented by an
explicit private renderable surface, not another application primary.
The display owner and presenter remain authored. This follows the SDK's
existing-target CreateDevice model and COM's static interface set; it does
not claim an internal Windows implementation.

The authored resource registry holds private references and weak public
identities. Staging pins public storage, marks participating resources busy,
and releases the authored mutex for all provider calls. It publishes only
complete views. Failed creation, upload, metadata binding or depth attachment
releases staged references, leaving CPU contents and public attachments intact.
A palette/clipper view belongs to its consuming root, independently of its
creation-time parent. Resource destruction removes all its cached views before
public storage can be reused. A provider root closes after its final view.

This continuation must separately verify the protocol against a strict fake
provider and the actual patched Wine sources. These checks alone do not
establish the D3D child-wrapper, state-block, content-generation or presentation
parts of section 19. Runtime integration and remaining gates are recorded in
the continuation report; no acceptance claim follows from this protocol alone.

The native fixture initially failed before reaching the provider: its capability
context required `glDrawElementsBaseVertex` even when Savage did not advertise
`GL_ARB_draw_elements_base_vertex`. The [ARB specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_draw_elements_base_vertex.txt)
defines that entry under its extension. The repository's
`context.c:wglGetProcAddress` now filters Mesa procedure lookup by advertised
support. The fixture must check both outcomes and exercise a resolved OpenGL
1.2 `glDrawRangeElements` drawing entry for its capability-context refusal
assertion; the [EXT predecessor specification](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_draw_range_elements.txt)
defines its indexed-draw arguments. This repairs the fixture's capability
assumption without changing runtime GL exports or rendering policy.

The actual clipper view also exposed Wine 9's `ExtCreateRegion(NULL, 0,
region)` assumption. CiukiOS's existing GDI implementation validates the
buffer length. Microsoft documents [ExtCreateRegion's byte-count argument](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-extcreateregion)
as the size of the region data. The platform patch supplies the actual header
and rectangle bytes at that Wine call site; no GDI validation is relaxed.
An unconfigured public clipper (no HWND and no region buffer) imports as an
unconfigured private clipper, preserving the distinction from an explicit
empty clip list.


### 19.8 Public bridge implementation contract

The next continuation implements the public bridge against the pinned Wine 9
`include/d3d.h` inventory (20 interfaces, 247 methods excluding IUnknown).
Each slot has its own scalar signature and explicit object import/export;
there is no argument-vector forwarding ABI. Root interfaces occupy their
existing preallocated slots. Texture aliases occupy preallocated surface
slots and share the surface IUnknown. Other children have a per-root weak
identity registry and preallocated interfaces for their class. An operation
may lazily open a private provider; QueryInterface cannot do so.

Calls stage and pin public arguments before dropping the authored mutex.
Private aliases are released after the call. Reverse results are normalized
through private IUnknown and resolved to the existing public identity; a
foreign or cross-root argument is rejected before calling Wine. Data-only
callbacks run with the authored mutex released. Root getters always return
the public root. Device targets, texture bindings, child attachments and
state-block selected textures retain public objects. Recorded texture masks
are distinct from active state; capture takes every replacement reference
before dropping the old set. Handle lookup must never keep a dangling weak
surface pointer, nor turn a private pointer into an application handle.

This implements the COM identity/static-support rules and period SDK
BeginStateBlock contract cited in 19.1/19.4. Wine's pinned device.c distinguishes
legacy device families and uses a surface as the outer unknown of a D3D1
device; the public legacy route must preserve that identity. Generated slot
coverage is necessary but insufficient: the strict-provider and actual Wine
regressions must establish translation, lifetime and content behavior before
this continuation is called complete. The old public path is removed only
with the corresponding safe replacement, and separate non-display board
entry points keep their documented policy.

### 19.9 Public bridge continuation (2026-11-27)

`d3dbridge.c` and its generated `d3dslots.inc` now implement the 20-interface,
247-method boundary. `generate_slots.py` derives the typed signatures from
the prepared, pinned Wine header. It is an explicit maintenance operation,
not a dependency of an image build. Public root QI returns preallocated
interfaces without loading Wine, allocating, or changing display state.
Factory family masks remain fixed. Later surfaces, clippers and palettes
remain authored; the global pristine-object exclusion and QI display
handover have been removed. The separate non-display 3dfx board entry keeps
its previous policy.

Private aliases and all public object arguments are pinned across unlocked
calls. Reverse results normalize private IUnknown and recover the same
public root, surface or child. Scalar legacy texture/material handles have
a weak public map, removed before object retirement and pinned for Execute.
The D3D1 device delegates public IUnknown/AddRef/Release to its surface outer;
the surface owns the cached device, avoiding a public target/root cycle.
Generic IDirect3DDevice queries on eligible legacy surfaces use the same
creation route as HAL queries, including before the first HAL query. This
is an inference from COM interface reachability, rather than a claim that
Wine implements that query: Wine's surface.c accepts device-class GUIDs.
DD7-created roots cannot obtain this legacy route by querying DD4 first.

The pinned Wine [device.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/device.c)
distinguishes borrowed NextViewport results from owned getter results.
The wrapper preserves that distinction. Wine's D3D3 GetTexture path returns
a texture alias but acquires the underlying DD7 reference; the private
`bound_texture` operation instead obtains an owned DD7 alias, which is
normalized and released with the matching counter. Public objects are never
passed into Wine's layout converters. Private protocol version 2 also adds
explicit activation, color keys, surface creation generation and the actual
USER lease token/generation/active tuple. Both sides require an exact size
and version match.

D3D7 devices retain public active textures and separate recorded/captured
state-block texture selections. Capture acquires all new references before
releasing the previous set. Apply updates selected active bindings; delete,
unfinished recording and device destruction release their edges. Following
Wine's [stateblock.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/stateblock.c),
the ALL block captures texture bindings; PIXELSTATE and VERTEXSTATE do not
implicitly select them. Viewport/light attachments, current viewport,
background depth and render targets also retain public identities. DLL
unload first removes application private-data reference edges outside the
authored mutex, then dismantles the child graph.

RGB/indexed/alpha texture storage and the validated packed depth formats
use exact public pixel-format records. Depth is a separate attachment,
never an authored flip-chain member. A 24-bit Z description uses 32-bit
physical storage, as Wine's [format conversion](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/utils.c)
requires. Color keys and consuming palette/clipper views are synchronized;
gamma, uniqueness and private data remain public metadata. Texture Load
updates the corresponding public key/palette metadata. In-flight rendering
pins the target, bindings, depth graph and legacy handle resources. GPU/CPU
content generations synchronize through the existing Wine Lock transfer
path; Flip marks both changed backing roles for the next upload.

Private activation borrows the application's existing drawable. A display
snapshot change preserves Wine state/resources, replaces its private
swapchain and rebinds the device target/depth without replaying application
cooperative-level or mode calls. Lease revocation closes the borrowed
swapchain; rendering reports SURFACELOST while identity getters remain
available. Regrant/Restore recreates the drawable lazily. Neither teardown
nor activation destroys or changes the borrowed application window.

Host evidence now includes every surface/palette/clipper creation
permutation, both release orders, held Lock/DC, failure-injected QI and
resource creation, strict object translation, state-block capture replacement,
CPU/D3D/Flip transport oracles, actual Wine D3D1/2/3/7 public objects and
display loss/regrant. The report records exact commands and their limits.

At this continuation's boundary, two implementation acceptance gaps remained
(addressed by section 19.10 below). Authored surface creation still
rejects mipmap/compressed/FourCC and other texture layouts that Wine may
advertise; enumeration/capabilities must agree with the implemented builder.
Also, Wine's [resource.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/resource.c)
accounts its video resources and allocates padded system-memory copies, but
the authored `dd_bytes` counter tracks only public allocations. All heap
allocations still go through the process allocator and GPU admission still
uses the existing DRM budget; this does not establish combined private-view
peak accounting or correct authored GetAvailableVidMem results. No memory
limit has changed. Those gaps, measured rendering/presentation costs and
the external loader/sanitizer gates prevent a complete lane claim.

### 19.10 Remaining acceptance work: formats and storage

The continuation retains the supported single-level RGB/palettized/depth
builder. It filters private-provider texture enumeration to that subset and
removes cube, mip-filter, bump-format and nonlocal-memory claims from the
borrowed root's capabilities. It does not add capabilities to Wine's answer.
Both enumeration and creation use the same private pixel-format predicate;
unsupported extended caps and mip counts fail before allocation. Raw Wine
roots retain their upstream format/capability policy. This follows Wine 9's
[device enumeration](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/device.c)
and [capability conversion](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/ddraw.c),
intersected with the actual authored storage implementation.

The existing authored allocation budget also admits private Wine resource
reservations, actual padded sysmem allocations and transient download staging.
A private callback is installed before the borrowed device creates resources.
Wine reserves a GPU-accessible resource's logical size at resource_init and
returns it only when destruction runs; separately it admits size plus
RESOURCE_ALIGNMENT before allocating sysmem, rolls back failed allocation,
and returns that charge on free. This counts reserved resource payload and
actual sysmem bytes separately; it does not claim that logical resource size
equals physical GPU allocation or include every allocator/driver metadata byte.
DRM's physical admission remains authoritative. Public available-memory answers
subtract all these outstanding charges, saturating rather than wrapping.
Microsoft's [GetAvailableVidMem contract](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getavailablevidmem)
requires an allocatable free amount, and Wine's
[resource allocator](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/resource.c)
distinguishes resource size, video admission and padded sysmem. Neither source
specifies this private CiukiOS accounting boundary. The existing budget and
hardware reservation limits are unchanged. The callback must work while the
authored lock is suspended, preserve failure rollback and outlive delayed
resource destruction. Tests must observe peak charges, budget refusals and
zero balances, independently of LeakSanitizer.

For public presentation, private explicit surfaces keep their COM identities.
An eligible two-buffer exclusive chain binds its two private textures to the
existing drawable planes. Flip uses Wine's texture-rename operation to exchange
backing resources and render-target views, then presents the selected plane;
public CPU backing and freshness swap only after success. Failed presentation
reverses the private rename. Windowed full-client, unkeyed Blt from the bound
target uses that drawable's existing window present, with the exact clipper
window and screen-coordinate client rectangle checked in Wine. Other Blts keep
the authored path. As in the existing raw-Wine window-present path, a GPU
window present does not replace the primary's authored CPU shadow. This
preserves [Flip's allocation-exchange contract](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
and follows Wine's [surface rename implementation](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/surface.c).
Pins and busy marks cover every unlocked bind/present, with no second display
owner or primary. Admission, unsupported dimensions/formats, rendering,
revocation/regrant and rejected presents must be tested through public objects.

### 19.11 Round 2 host acceptance boundary (2026-11-27)

Section 19.10 addresses the implementation gaps recorded at the end of
section 19.9. The continuation's source is present at `b207f4249`; final
verification does not introduce another runtime implementation. The 39 selected
DirectDraw host tests and all eight actual-Wine provider tests pass, including
ASan/UBSan resource, identity/state-block and public-presentation runs. The two
i386 DirectDraw H1 methods are excluded explicitly; selected tests have no skips.
The worktree report records exact commands, source/PE audits and measured costs.

The actual public fixture creates all six offered texture layouts through
D3D1/2/3/7 and all three offered depth layouts through D3D3/7. It checks captured
texture identity after application Release, recorded capture replacement,
unfinished recordings, allocation failure and concurrent public calls during
Wine allocation/rendering. The presentation matrix covers 16/32-bit exclusive
320x240/640x480 chains, 32-bit window Blt, failed-present rollback, front-plane
draws and loss/regrant. Per-frame attachment transfers and software spans are
zero. Final window-target preservation remains a separately measured lifecycle
transfer. The existing 16-bit window-device refusal stays explicit and must
leave no GPU client, storage charge or display change.

These checks exercise the design derived from the period
[DirectX 7 factory contract](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imover_3p9g.content.htm),
[recorded-state contract](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imref_8ias.content.htm),
Wine's Windows-run [parent-reference tests](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/tests/refcount.c),
[state-block resource tests](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/d3d9/tests/stateblock.c)
and [capture implementation](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/stateblock.c).
The tests unavailable through the web transport were inspected as manifest-pinned
local upstream sources. No Windows 98 runtime execution is claimed.

LeakSanitizer and i386 H1 remain the lead's external reruns under the explicit
sandbox exception. Host DRM is mocked and does not rasterize: packet, plane and
transport evidence does not qualify physical pixels. `runtime_qualified` remains
false pending the lead's review, integration and exact-image gates. No public
SDK/kernel ABI changed; no memory limit, hardware reservation or panic path was
added. These qualification limits are separate from completion of the authorized
implementation and its runnable host checks.

### 19.12 Provider-choice records come from ddraw.dll (fx-d3dctx, 2026-12-19)

Since fx-d3dquery the Direct3D decision is taken in `ddraw.dll` at the request (sdk/win32/ddraw/direct3d.c), so the
records `load check=direct3d:requested`, the chosen provider and the fallback records named in sections 3 and 16 are
now written with `module=ddraw.dll`, not `module=wineddraw.dll`. Their names and meaning are unchanged; at most one
"requested" record and eight choice records per process. The acc-d3dsav D3D7 cases expect them from `ddraw.dll`
(docs/validation/fx-d3dctx.md).
