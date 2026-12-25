# Wine 9.0 Direct3D

The fx-d3d lead decision selects the complete Wine 9.0 `dlls/wined3d`,
`dlls/d3d8`, `dlls/d3d9`, `dlls/ddraw` directories and their private WineD3D
headers. Their original bytes, including upstream tests, are retained here.
`UPSTREAM.json` records every file hash and the approved archive SHA-256.
Other system Wine modules stay at 10.0. DXGI is not needed by these modules.

Source: <https://dl.winehq.org/wine/source/9.0/wine-9.0.tar.xz>.
License: LGPL-2.1-or-later; see COPYING.LIB, LICENSE, AUTHORS and the source
copyright notices. The source archive also supplies the matching headers,
build tools, VKD3D compiler, UUIDs and musl math dependency. Their original
notices remain in the extracted source and must accompany distributed builds.
The complete corresponding source, this platform patch and build recipe
must remain available with any binary distribution; the candidate DLL build
does not authorize release or qualify a system image.

`ciuki-platform.patch` is the complete change list, applied with zero fuzz:

- DirectDraw `ddraw.c`, `ciuki_provider_open`: reject a private root whose
  adapter has no 3D support. Wine's NO3D root still enumerates synthetic HAL
  identities; the authored public bridge instead retains its empty device
  enumeration and OUTOFMEMORY device-creation fallback. Explicit Wine roots
  keep their existing NO3D behavior. Initialize the private list before any
  post-initialization failure releases the root, including the accounting
  failure path.
- WineD3D `adapter_gl.c`, `directx.c`: release the output and mode lists of an
  adapter refused after `wined3d_adapter_init`. Upstream leaked them, here once
  for every root created without a GL provider.
- WineD3D `directx.c`, `utils.c`: use USER display enumeration and its stable
  single-display ID instead of WDDM adapter/ownership handles. DXGI exclusive
  ownership reports unsupported; D3D7/8/9 use the existing USER mode lease.
  Windowed rendering is advertised (fx-glwindow GPU window regions);
  fullscreen gamma only for a GL family whose lease takes the device ramp in
  hardware (fx-d3dsav round 2, below).
- WineD3D `swapchain.c`: GDI presentation uses a DIB with the upstream
  downloaded resource's actual masks/pitch, instead of WDDM DC creation.
  Ordinary OpenGL presentation retains Wine's complete swapchain pipeline.
- Round 5 adds private drawable binding and source-aware presentation in
  DirectDraw `device.c`, `surface.c`, `ddraw.c`, `ddraw_private.h`, WineD3D
  `swapchain.c`, `texture.c`, `wined3d_private.h` and `wined3d.spec`. A matching
  exclusive two-allocation chain uses the existing front/back drawable planes.
  Wine retains its parent/resource rotation, coordinate handling and Lock;
  WGL SwapBuffers presents the newly visible plane without an intermediate
  texture or back-to-front copy. Bindings detach before swapchain retirement.
  A transport failure becomes DirectDraw SURFACELOST and requires Restore.
  The three exports are private graphics-stack glue, not public SDK additions.
  Unmatched 3D flip chains reject before loading the source; the GL backup-DC /
  partial-copy GDI path also returns unavailable instead of reading pixels.
- WineD3D `surface.c`: combine mapped addresses and encoded buffer offsets as
  integers in the onscreen application-Lock path. This fixes the newly reached
  UBSan null-pointer arithmetic without changing the upstream readback/row flip.
- WineD3D `adapter_gl.c`: a hidden overlapped window uses private read-only
  `opengl32!gl_caps_context` / `gl_caps_format` entries for the nominated Mesa
  driver. No visible popup, display lease or GPU client is needed. Reject
  software providers. The fx-d3dcaps extension below adds exact legacy
  texture environments for drivers without combiners.
- WineD3D `wined3d_main.c`: synchronous command stream, GL renderer, maximum
  legacy GL 1.5, upstream backbuffer offscreen mode. Shader backend stays
  automatic (FFP/ARB/NV/ATI selected from actual extensions). Registry and
  environment options remain available.
- Module and dependency Makefiles: use the one system MSVCRT. Restrict musl
  to missing C99 math functions and their dependencies; do not override
  functions already exported by MSVCRT. `hlsl_constant_ops.c` declares the
  two missing float helpers and binds those local C99 implementations.
- WineD3D `wined3d_private.h`, `swapchain.c`, D3D8/9 `swapchain.c` and D3D9
  `device.c`: return the synchronous WGL presentation error and enter the
  wrapper's Reset-required state. Native lifecycle gates are separate from
  PE32 and hardware qualification.
- `include/wine/rbtree.h`: return a null container for a null iterator,
  preserving empty-tree iteration without undefined pointer subtraction.
- WineD3D `arb_program_shader.c`: clear the freed shader-private pointer and
  allow context removal after private teardown, fixing the ASan-observed
  use after free during synchronous Reset. Other backend context destructors
  were checked for the same access pattern.
- WineD3D `cs.c`: skip zero-length rectangle copies with null input.
- WineD3D `cs.c`, `directx.c`, `swapchain.c`: omit NT thread-description calls;
  Windows 98 has no such naming service. No success stub is imported.
- DirectDraw `surface.c`: apply the existing non-texture shader-binding retry
  to the separate draw allocation too, retaining D16 depth/stencil binding.
- WineD3D `utils.c`: remove mutual sampler/color-op deferral, using the mapped
  texture unit. This repairs the retained FFP handler dependency; it adds no
  replacement state translator.
- WineD3D `device.c`: guard null stream/index buffers before comparing their
  embedded resource addresses during teardown.
- WineD3D `context_gl.c`: validate fallback pixel formats against the same
  nominated-driver read-only query as enumeration, preventing unsupported D24
  selection on the RGB565/D16 i810 path. Skip MAX_LEVEL changes on the
  single-level rectangle target in both retained blit helpers; Mesa 7.11
  rejects that parameter on rectangles.
- WineD3D `context.c`, `context_gl.c`, `buffer.c`: combine encoded buffer
  offsets and addresses as integers instead of adding to a null pointer.
  These compiler adaptations preserve the upstream offset representation
  and remove the observed UBSan failures without disabling checks.
- WineD3D `context_gl.c`: refuse a software context after hardware capability
  probing, including the backup-context path. Adapter rejection frees its
  enumerated outputs. D3D8/9 state updates preserve an existing focus-loss
  state; 9Ex presentation maps transport loss to device removal.

fx-d3dinteg/fx-d3dhl (2026-11-18) add two changes to the same zero-fuzz patch:

- WineD3D `wined3d_private.h`, `state.c`: the fx-d3dcaps legacy texture
  environment helper takes `const uint32_t *` texture-stage states, the type
  of `wined3d_state.texture_states`. The PE (i686-windows) build failed with
  incompatible `DWORD *` (unsigned long) pointers; the native fixture build
  had hidden it.
- DirectDraw `surface.c` `ddraw_surface_create`: video memory surfaces with
  `DDSCAPS_3DDEVICE` or `DDSCAPS_ZBUFFER` no longer take the reserved,
  sysmem-pinned allocation of 16-bit display modes. A reserved render target
  starts in SYSMEM, so the first clear runs on the CPU and the first draw
  uploads a screen-sized texture (1024x512 for 640x480), beyond the Mesa
  Savage texture limit (GL_INVALID_VALUE: a Half-Life-class Direct3D 6 scene
  drew nothing at 640x480x16). Other video memory surfaces keep the upstream
  reservation.
- WineD3D `resource.c` `wined3d_resource_init`: a resource without bind
  flags (a DirectDraw offscreen or primary copy used as a blit source) passed
  every capability check, so after the non-power-of-two 2D texture type was
  skipped it took the texture rectangle even where the driver has no
  ARB_texture_rectangle (Savage, i810, SiS, Rage 128: GL_INVALID_ENUM, a
  DirectDraw software renderer presented nothing). A type that cannot be
  textured is now skipped there, so the padded 2D texture is used.

The image stages these PEs (`config/wine9-d3d.json`, `scripts/win32/wine9_d3d.py`
stage): `wined3d.dll`, `d3d8.dll`, `d3d9.dll`, and Wine's `ddraw.dll` as
`wineddraw.dll`, which the loader gives the module name `ddraw.dll` only in
processes with the `ddraw-wined3d@1` compatibility shim.

The private CiukiOS `opengl32/mesa_extensions.c` thunks are generated from
the retained upstream `include/wine/wgl_driver.h` declarations. They forward
the additional WineD3D GL procedures to Mesa under the existing GL lock and
stdcall ABI. Capability-only contexts reject rendering/copy extension calls.
They introduce no public SDK records or Direct3D state logic.

The shared Mesa platform loader supplies missing meta-state lifetime and the
VIA loader releases framebuffer attachment references before freeing VIA's
embedded renderbuffers, while retaining the drawable shell for upstream
retirement. These platform changes live under `sdk/mesa/`, outside the
pristine Wine/Mesa trees. The native fixture additionally checks six sampled
RGB/alpha formats, the actual depth/compression query matrix, XYZ and XYZRHW
vertices, managed-resource sampling after Reset, real PRESENT dispatches,
and DirectDraw's focus-loss/Restore lifecycle. Its draw-only D3D7 option
cannot qualify Flip; no failed fallback or GL-error check becomes a pass.

The round 4 application-Lock gate additionally found two Mesa loader issues:
i810's RGB565 attachments missed the original upstream span callbacks because
of GL_RGB/GL_RGBA metadata selection, and VIA attached its embedded buffers
after resizing their framebuffer, leaving their dimensions zero. The loaders
now invoke the existing i810 callback installer and Mesa framebuffer resize
respectively. The Wine patch and vendored source bytes are unchanged. Tests
scope explicit Lock reads separately from rendering, keep the complete Flip
gate independent, and compare DXT enumeration with actual Mesa S3TC support.

The round 5 platform path adds the one-shot `opengl32!gl_present_source`
selector. The existing WGL swap route finishes Mesa and dispatches the additive
DRM PRESENT_PLANE operation to the same authenticated GPU presenter. Ordinary
PRESENT remains compatible; old kernels reject the new opcode. Matrox, VIA and
RGB565 i810 copy the selected VRAM plane directly to scanout while leaving both
drawable allocations intact. No Mesa driver source or rendering translator is
changed. Tests additionally cover alternating planes, target override, NOVSYNC,
presentation failure, Restore and selector consumption. i810's 32-bit desktop
conversion is explicitly excluded from this GPU-only operation.
The MGA loader additionally binds the front/back drawable address before
invoking its retained DrawBuffer handler: upstream's cliprect helper otherwise
overwrites the selected destination with the initial back offset. Independent
packet destinations are checked on all three supported families. VIA checks
its original scratch/attachment guard layout while selecting the source
separately. These adaptations remain outside the pristine Mesa tree.

The Wine 9 recipe uses `CROSSCFLAGS`/`CROSSLDFLAGS`, including an explicit
i686 Windows target for configure's initial cross-compiler probe. It checks
the resulting Makefile against the canonical Pentium Pro/no-SSE/no-MMX flags;
Wine 10's configure argument names do not select those flags in Wine 9.

The fx-d3dcaps addition to the same zero-fuzz patch changes these Wine files:

- `wined3d/state.c`: extend the existing FFP backend with legacy REPLACE,
  MODULATE, DECAL and extension-gated ADD. A shared pure helper checks source
  arguments, modifiers, stage limits, result destination, texture format and
  coupled alpha behavior, including Wine's original color-key alpha equations.
  Ignore unmapped/disabled stages without touching
  another stage's physical unit. Derive TextureOpCaps and stage/texture counts
  from the actual GL extensions and limits. The combine backend is unchanged.
- `wined3d/device.c`: ValidateDevice calls that helper for each active legacy
  stage and rejects unsupported framebuffer blend factors. Unsupported
  operations/arguments return their color/alpha HRESULT; excess stages return
  TOOMANYOPERATIONS. Successful validation still reports one pass.
- `wined3d/adapter_gl.c`: recognize ARB/EXT_texture_env_add (including its GL
  1.3 promotion); retain the queried Savage renderer identity for its blend
  restrictions. Clear unsupported blend-factor caps on these legacy drivers
  and the additional factors missing from Savage's original register handler.
  fx-i740 round 6: the same for the Intel740 renderer (`legacy_i740`: no
  DESTALPHA, INVDESTALPHA or SRCALPHASAT, as Intel's PV4.0 HAL reports in its
  D3DPRIMCAPS, 0x1B3F), also refused by ValidateDevice (`wined3d/device.c`);
  the renderer string "Intel740" maps to the new card `CARD_INTEL_I740`
  (8086:7800, `wined3d_private.h`), described in `wined3d/directx.c` as
  Intel's gfx.inf names it ("Intel740 Win9x PV4.0", 8 MiB) with its Win9x
  driver `gfxdrv.drv` 4.11.01.2719 (`DRIVER_INTEL_I740`).
- `wined3d/context_gl.c`: initialize a legacy environment with MODULATE when
  combine is unavailable, avoiding an unconditional invalid combine command.
- `wined3d/wined3d_private.h`, `wined3d/wined3d_gl.h`: private helper declarations,
  HRESULT names, extension enum and renderer metadata. No public ABI changes.

Mesa changes for fx-d3dcaps: **none**. Its complete original environment
handlers and extension tables already expose the supported modes. This is
hardware state selection inside Wine's existing FFP backend, without a
software combiner, fabricated extension, removed backend or new panic path.
See [the source comparison and limits](../../docs/design/direct3d-limited-texture-env.md).

## fx-d3dsav changes (2026-11-22)

- `ddraw/main.c` (new section of the patch): `ddraw_ciuki_authored()`. At the
  first DirectDraw entry point of the process Wine's DirectDraw creates a
  WineD3D object with `DDRAW_WINED3D_FLAGS` once; when the GL adapter cannot be
  created (the GL provider refuses WineD3D: no nominated Mesa driver for the
  display) and `LoadLibraryA("ddraw.dll")` is another module (the authored
  DirectDraw, because the loader gave this DirectDraw to a Direct3D client as
  the separate module `wineddraw.dll`), `DirectDrawCreate`,
  `DirectDrawCreateEx`, `DirectDrawEnumerateA` and `DirectDrawEnumerateExA`
  forward to it. One record through ntdll's `w32_diag`
  (`load wineddraw.dll direct3d:wined3d-gl | direct3d:authored-fallback-gl-refused |
  direct3d:wined3d-no3d-gl-refused`). Under the whole-process shim the
  upstream NO3D retry stays.
- `ddraw/ddraw.c`: `DirectDrawCreateClipper` forwards to the same authored
  DirectDraw in that case (its clippers belong to its objects).
- `ddraw/ddraw_private.h`: the helper's declaration.
- `wined3d/state.c`: the legacy texture-environment helper treats DXT1-DXT5
  as RGBA textures (`legacy_s3tc`): Wine's format table gives compressed
  formats no channel sizes, and WineD3D samples them as the RGBA S3TC GL
  formats (`utils.c`). Before this, ValidateDevice refused every stage that
  sampled a DXTn texture on Savage, SiS 300 and Rage 128.

The DXTn formats themselves come from Mesa: `GL_EXT_texture_compression_s3tc`
appears on Savage4-class chips once Mesa finds libtxc_dxtn
(`third_party/libtxc_dxtn`, `sdk/mesa/dxtn.c`). Design record:
[direct3d-savage-qualification.md](../../docs/design/direct3d-savage-qualification.md).

## fx-d3dsav round 2 changes (2026-11-22)

Lead decisions 2-4 of `docs/directives/fx-d3dsav.md`; same zero-fuzz patch
(38 files reproduce the prepared tree from the pristine inputs):

- `d3d8/directx.c`, `d3d8/d3d8_private.h`, `d3d9/directx.c`,
  `d3d9/d3d9_private.h` (new sections): when `wined3d_create` fails (the GL
  provider refuses WineD3D), `d3d8_init`/`d3d9_init` retry with
  `WINED3D_NO3D` and mark the object `ciuki_no_hal`; `Direct3DCreate8`,
  `Direct3DCreate9` and `Direct3DCreate9Ex` then return their objects, as
  Windows 98 creates them over a display driver without a Direct3D HAL.
  Adapter count, identifier, modes and display mode answer from the
  display; `CheckDeviceType`, `CheckDeviceFormat`,
  `CheckDeviceMultiSampleType`, `CheckDepthStencilMatch`,
  `CheckDeviceFormatConversion` (9), `GetDeviceCaps`, `CreateDevice` and
  `CreateDeviceEx` (9Ex) return `D3DERR_NOTAVAILABLE` after the adapter
  index check. One record through ntdll's `w32_diag`
  (`load d3d8.dll direct3d8:no-hal-gl-refused`, `d3d9.dll direct3d9:...`).
  Upstream returns NULL / `D3DERR_NOTAVAILABLE` from `Direct3DCreate9Ex`.
- `ddraw/main.c`: the authored module comes from ntdll's private
  `w32_ldr_authored_ddraw` (in a Direct3D process `LoadLibrary("ddraw.dll")`
  names this module itself), falling back to `LoadLibraryA`; on handover the
  authored DirectDraw's `w32_ddraw_direct3d_no_hal(TRUE)` switches on its
  Direct3D object without a HAL (no device enumerated, `CreateDevice`
  `DDERR_OUTOFMEMORY`, the Windows runtime's answer for an unavailable HAL
  device: Wine's own `dlls/ddraw/tests/d3d.c` accepts it).
- `wined3d/adapter_gl.c`, `wined3d/wined3d_private.h`: after the capability
  context has been used, `opengl32!gl_caps_gamma` (private) answers whether
  the nominated Mesa family takes a full-screen lease's device ramp in
  hardware; stored as `wined3d_adapter.ciuki_fullscreen_gamma`.
- `wined3d/directx.c`: `Caps2` advertises `WINED3DCAPS2_CANRENDERWINDOWED`
  again (upstream value; windowed GL renders into the window's GPU region,
  fx-glwindow) and `WINED3DCAPS2_FULLSCREENGAMMA` only with
  `ciuki_fullscreen_gamma`; `WINEDDCAPS2_PRIMARYGAMMA` the same way.
  WineD3D sets and reads the ramp through `CreateDCW("\\.\DISPLAY1")` and
  `Set/GetDeviceGammaRamp` (unchanged upstream `wined3d_output_set_gamma_ramp`);
  CiukiOS GDI now opens that display device name as the display (Microsoft
  `CreateDC`: "either DISPLAY or the name of a specific display device").

## fx-d3dsav round 3 changes (2026-11-23)

Same zero-fuzz patch (38 files reproduce the prepared tree from the pristine
inputs); only `wined3d.dll` changes:

- `wined3d/utils.c` `sampler_texdim`: with the legacy texture environment
  (no texture-env-combine: Savage, SiS 300, Rage 128) the unit's
  `GL_TEXTURE_2D` follows `wined3d_ffp_legacy_texenv_mode`, as `set_tex_op`
  applies it: a stage whose mode ignores its texture is disabled instead of
  enabled. The earlier CiukiOS change to this function (unconditional
  activation) re-enabled the unit after `tex_colorop` had disabled it when a
  blit had dirtied the sampler and the colour operation in the same draw,
  and the stage then sampled with the previous environment. Upstream defers
  to `tex_colorop` while the colour operation is dirty.

## fx-d3dsav round 4 changes (2026-11-23)

Same zero-fuzz patch (38 files reproduce the prepared tree from the pristine
inputs). `wined3d.dll` and `ddraw.dll` change; `d3d8.dll` and `d3d9.dll` are
unchanged. Windowed Direct3D 7 (the DirectX 7 SDK windowed framework: an
offscreen 3D target of the window's client size, `Blt` to the primary clipped
to the window) no longer reads its render target back on every `Blt` in
backbuffer offscreen mode (the DRI1 families have no FBOs). Record:
`docs/design/direct3d-savage-qualification.md` section 7.

- `wined3d/swapchain.c`: new private `wined3d_swapchain_bind_window_target`
  (exported in `wined3d.spec`, prototype in `ddraw_private.h`). A windowed
  swapchain in backbuffer offscreen mode binds one GPU render-target texture
  of the window's client size, in the swapchain format, to the window
  drawable's `GL_BACK` (onscreen: no offscreen y flip), after
  `opengl32!gl_present_source(dc, 0)` confirms that the window drawable's
  family presents windows on the GPU; contents drawn earlier as an offscreen
  target are kept in system memory first. The binding holds a texture
  reference; `NULL` unbinds. `wined3d_texture_unbind_drawable` reads a bound
  window target into its map binding (rows flipped, the upstream onscreen
  read) before it becomes offscreen again; `wined3d_swapchain_cleanup`
  unbinds a target still bound. `wined3d_swapchain_present_drawable`
  presents a bound window target, while the client area still has its size,
  with the drawable's own swap (no plane selection: the DRI1 copy of the
  back plane to the front plane, then the kernel's window present of the
  front plane) and the clipper's window as the present's window; afterwards
  the swapchain front buffer's drawable is its only current location, as
  after upstream's own swap.
- `wined3d/context_gl.c` `wined3d_context_gl_setup_target`: before a target
  that draws into `GL_BACK` (an offscreen target in backbuffer offscreen
  mode, or an onscreen back buffer) becomes current, a bound window target
  whose drawable copy is current is read into its texture (through its map
  binding, rows flipped) and that copy and its system-memory copy (unless
  mapped) are dropped, as upstream reads an offscreen target into its
  texture when it is left; it is read as the context's render target, so no
  nested context acquisition happens.
- `wined3d/wined3d_private.h`: `struct wined3d_swapchain` gains
  `ciuki_window_target`.
- `ddraw/device.c` `d3d_device_init`: a hardware device created on a
  non-exclusive DirectDraw whose target is an offscreen 3D surface (not
  primary, front, back, flip, texture, Z, overlay or system memory) binds it
  as the window target; records `direct3d:window-target-bound` or
  `direct3d:window-target-unavailable`. `d3d_device_inner_Release` unbinds
  it (its contents kept).
- `ddraw/surface.c`: new `ddraw_surface_window_present`, called first in
  `ddraw_surface_blt_clipped`: a `Blt` to the non-exclusive primary whose
  clipper names the swapchain window, of all of the bound window target
  (source rectangle the whole surface), to exactly the window's client
  rectangle in screen coordinates, with no flags but `DDBLT_WAIT`,
  `DDBLT_ASYNC`, `DDBLT_DONOTWAIT` and no effects, is the drawable's swap
  (`wined3d_swapchain_present_drawable`); anything else, or a swap that does
  not succeed, keeps the upstream route. First use recorded as
  `direct3d:window-present`. Wine's copy of the primary is not written for
  that rectangle.
- `ddraw/main.c`: `ddraw_ciuki_diag` exposes the existing ntdll
  diagnostics record to the other DirectDraw files (`ddraw_private.h`).

Outside the Wine tree: `sdk/mesa` `cm_driver.window_present` (Savage 1; the
only kernel driver with `present_window`) and `cm_device_window_present`;
`opengl32` `gl_present_source(dc, 0)` on a window drawable answers that
capability without selecting a plane (the window's planes stay coupled:
`glFlush` of the front buffer still presents it).

## fx-d3dsav round 6 changes (2026-11-23)

Lead decision 1 on round 5; same zero-fuzz patch (38 files reproduce the
prepared tree from the pristine inputs). `wined3d.dll` and `ddraw.dll`
change; `d3d8.dll` and `d3d9.dll` are unchanged. Windowed rendering is
advertised only where the nominated GL family presents windows. Record:
`docs/design/direct3d-savage-qualification.md` section 9.1.

- `wined3d/adapter_gl.c`, `wined3d/wined3d_private.h`: after the capability
  context has been used, `opengl32!gl_caps_window` (private, the fifth such
  entry) answers whether a windowed context of the nominated Mesa family
  reaches the screen (the family's kernel driver presents windows and the
  desktop has the window region's 32 bpp depth); stored as
  `wined3d_adapter.ciuki_window_rendering`. The DirectDraw emulation adapter
  (`wined3d_adapter_no3d_create`, GDI presentation) sets it.
- `wined3d/directx.c`: `Caps2` sets `WINED3DCAPS2_CANRENDERWINDOWED` and the
  DirectDraw `caps2` sets `WINEDDCAPS2_CANRENDERWINDOWED` only with
  `ciuki_window_rendering` (upstream: always); `wined3d_check_device_type`
  returns `WINED3DERR_NOTAVAILABLE` for `windowed` without it (Microsoft,
  *Selecting a Device (Direct3D 9)*: a windowed application "should call
  IDirect3D9::CheckDeviceType to determine if the device can support
  rendering to a back buffer of the specified format while in desktop
  mode").
- `wined3d/swapchain.c` `wined3d_swapchain_gl_init`: a windowed swapchain
  without `ciuki_window_rendering` fails with `WINED3DERR_NOTAVAILABLE`
  before any context or window region is asked for (its context would land
  on the software provider, which the adapter rejects).
- `ddraw/device.c` `d3d_device_create`: no swapchain (refused at
  `SetCooperativeLevel`) is answered `DDERR_OUTOFMEMORY`, upstream's answer
  for a DirectDraw without 3D just above, instead of a device without a GL
  context.
- `ddraw/ddraw.c` `ddraw_attach_d3d_device`: on a failed swapchain only the
  hidden window this function created is destroyed; upstream also destroyed
  the application's own window (reached on CiukiOS whenever a windowed
  swapchain cannot get a Mesa context, e.g. Savage on a 16 bpp desktop).

## fx-d3dsav round 7 changes (2026-11-23)

Lead decision 1 on round 6; same zero-fuzz patch (39 files reproduce the
prepared tree from the pristine inputs; `dlls/d3d8/device.c` is new in the
patch). `d3d8.dll` and `d3d9.dll` change; `wined3d.dll` and `ddraw.dll` are
unchanged. Record: `docs/design/direct3d-savage-qualification.md` section
10.2.

- `d3d8/device.c` `d3d8_device_Reset`, `d3d9/device.c` `d3d9_device_reset`
  (Reset and ResetEx): a Reset with `Windowed` TRUE on an adapter whose
  `wined3d_device_get_device_caps` `Caps2` lacks
  `WINED3DCAPS2_CANRENDERWINDOWED` (round 6: no windowed rendering) fails
  with `D3DERR_INVALIDCALL` right after the presentation parameters are
  converted, before the streaming buffers, the state block, the swapchain,
  a resource or the window change; upstream switched the swapchain to a
  window its full-screen context could not present. The device is left
  `D3D8_DEVICE_STATE_NOT_RESET` / `D3D9_DEVICE_STATE_NOT_RESET` (D3D9Ex:
  unchanged), as Wine's own failure branches leave it and as Wine's
  `tests/device.c` `test_reset` expects of a failed Reset on Windows
  (`D3DERR_INVALIDCALL`, then `TestCooperativeLevel`
  `D3DERR_DEVICENOTRESET`); a full-screen Reset restores it.

## fx-d3dsav round 8 changes (2026-11-23)

Lead decision 2 on round 7 (approved 2026-11-23 05:45 as round 8 item 1);
same zero-fuzz patch (39 files reproduce the prepared tree from the pristine
inputs; no file added). `ddraw.dll` and `wined3d.dll` change; `d3d8.dll` and
`d3d9.dll` are unchanged. Record: `docs/design/direct3d-savage-qualification.md`
section 11.

- `ddraw/ddraw.c` `ddraw_set_cooperative_level`: when a Direct3D device
  exists, the new level asks for a windowed swapchain (no `DDSCL_FULLSCREEN`)
  and the adapter cannot render windowed (`wined3d_device_get_device_caps`
  `ddraw_caps.caps2` without `WINEDDCAPS2_CANRENDERWINDOWED`, round 6), the
  existing full-screen swapchain is kept instead of destroyed and refused
  (upstream left the device without a swapchain: its next draw dereferenced
  `device->swapchains`, NULL). New `ddraw_ciuki_window_rendering` and
  `ddraw_ciuki_park_swapchain`: the swapchain state goes to windowed through
  the exported `wined3d_swapchain_state_set_fullscreen` with the current
  display mode (no mode change; the window gets its own style back as at an
  upstream swapchain's end), `ciuki_swapchain_parked` is set, the swapchain
  window is cleared and `direct3d:swapchain-parked` is recorded. The rest of
  the level change (focus window, `RestoreDisplayMode`, exclusive owner) runs
  as upstream, so `SetCooperativeLevel` answers `DD_OK` and the exclusive
  surfaces are lost, as on Windows (`tests/ddraw7.c` `test_lost_device`).
  At the end of every level change with a live device the device's render
  target is bound to the (new) swapchain (`d3d_device_ciuki_bind`).
  `ddraw_destroy_swapchain` clears the parked flag.
  `ddraw7_SetDisplayMode`: after the swapchain is resized to the primary, the
  live device's target is bound (a swapchain replaced at the desktop mode
  gets the chain's size only here).
- `ddraw/device.c`: the CreateDevice binding (two-plane exclusive chain,
  round 5 of fx-d3d; window target, round 4) moved unchanged into
  `d3d_device_ciuki_bind(device, target)`, which returns early for no target,
  no hardware device, no or a parked swapchain, or a target already bound to
  the current swapchain (`wined3d_texture_get_swapchain`).
  `d3d_device_create` also refuses a device while the swapchain is parked
  (`DDERR_OUTOFMEMORY`, round 6's answer without a swapchain).
- `ddraw/surface.c`: nothing is presented through a parked swapchain: the
  flip chain's drawable present in `ddraw_surface_update_frontbuffer` is
  skipped (the normal level's route without a swapchain runs), and
  `ddraw_surface7_SetClipper` leaves the parked swapchain's window alone.
- `ddraw/ddraw_private.h`: `struct ddraw` `ciuki_swapchain_parked`;
  `d3d_device_ciuki_bind` declaration.
- `wined3d/swapchain.c` `wined3d_texture_unbind_drawable` (flip-chain
  branch): the plane's other locations are discarded (its contents were the
  drawable's; nothing is read back at unload) and the texture is marked
  `ciuki_drawable_lost`; `wined3d_swapchain_bind_drawable` makes a marked
  plane current in the new drawable (`WINED3D_LOCATION_DRAWABLE`, contents
  undefined as a restored DirectDraw surface's) instead of filling the stale
  system-memory copy on the CPU and drawing it into the plane (software
  spans on the SiS and Rage 128 drivers).
- `wined3d/wined3d_private.h`: `struct wined3d_texture` `ciuki_drawable_lost`.
- `wined3d/context.c` `context_resource_released`: checks
  `current_rt.texture` before taking `&texture->resource` (undefined
  behaviour reported by UBSan once a program released its render target
  before the device and push-constant buffers were released later; same line
  in Wine 10.0; no behaviour change, `resource` is the first member).

Patch `870b61dbba79b399d24439c1ba3c1447dbd492f20b74ba00fa0e3191b5294426` ->
`d84698d8c227d36ff94682decdc4033f0c153d5ef0c846cfeab2460c4b55b6d4`;
`ddraw.dll` -> `21db703d96aca559f002317cba78c629d14f91b1953e962a93b107fbb557fd75`,
`wined3d.dll` -> `df1def0362e5334daaf91b2394773ca842b4d72453967f030b27dc36b520dd8c`
(bases and sizes unchanged).

## fx-d3dsav round 9 changes (2026-11-23)

Lead decisions 1-2 on round 8; same zero-fuzz patch (40 files reproduce the
prepared tree from the pristine inputs; `include/wine/wined3d.h` is new in
the patch). `ddraw.dll` and `wined3d.dll` change; `d3d8.dll` and `d3d9.dll`
are unchanged. Record: `docs/design/direct3d-savage-qualification.md`
section 12. WineD3D's own CPU path (the upstream no3d swapchain, CPU
blitter and system-memory location operations) now also serves Wine's
DirectDraw at the normal level on a GL adapter without windowed rendering:

- `include/wine/wined3d.h`: private swapchain flag
  `WINED3D_SWAPCHAIN_CIUKI_CPU` (0x80000000, used only by Wine's DirectDraw
  and WineD3D).
- `wined3d/wined3d_private.h`, `wined3d/wined3d_gl.h`: `struct
  wined3d_device` gains `ciuki_cpu_context`, `ciuki_cpu_blitter`,
  `ciuki_cpu_swapchain` and the predicate `wined3d_device_ciuki_cpu` (the
  implicit swapchain is the GDI one, or the device has no 3D: no swapchain,
  not initialised); `struct wined3d_device_gl` holds the CPU context's
  storage; `wined3d_swapchain_ciuki_cpu_init` declaration.
- `wined3d/adapter_gl.c`: the GL device creates the CPU context (device, D3D
  info, state table; no GL) and the upstream CPU blitter, destroyed after
  the device's cleanup; `adapter_gl_acquire_context` returns the CPU context
  on the CPU path (upstream dereferenced `device->swapchains`, NULL, without a
  swapchain) and its release does nothing; the bo-address map/unmap/copy/flush
  work on system memory there (as `adapter_no3d_*`); `adapter_gl_alloc_bo`
  refuses there; `adapter_gl_create_swapchain` builds the no3d swapchain for
  an implicit windowed request with the flag on a device without 3D;
  `adapter_gl_init_3d`/`uninit_3d` only mark that swapchain (no GL context).
- `wined3d/swapchain.c`: `swapchain_is_no3d` (upstream's `WINED3D_NO3D`
  treatment of swapchain buffers: CPU access, own DC, front buffer not
  `DRAWABLE`) also for the flag; `wined3d_swapchain_ciuki_cpu_init` (the
  upstream `swapchain_no3d_ops`: GDI present and front-buffer update).
- `wined3d/texture.c`: the GL texture operations go through wrappers that
  take the no3d operations on the CPU path (system memory only; uploads,
  downloads and unloads of GPU locations refused); `texture_resource_unload`
  returns early there as without 3D. The GL operations themselves are
  unchanged.
- `wined3d/buffer.c`: maps keep system memory on the CPU path; the GL buffer
  operations take the no3d ones there; `wined3d_buffer_get_memory` prefers
  system memory there.
- `wined3d/swapchain.c` `wined3d_texture_unbind_drawable`: a window target
  still bound when the device has no 3D left reads nothing (the CPU path's
  context has no GL; the drawable is gone).
- `wined3d/surface.c`: `texture2d_blt` takes the CPU blit
  (`surface_cpu_blt`, which reports front-buffer updates to the GDI
  swapchain) on the CPU path; `surface_cpu_blt` uploads nothing there (a
  scaled blit into a block format is refused, as without 3D);
  `surface_convert_format` converts only on the CPU there.
- `wined3d/cs.c` `wined3d_cs_exec_clear`: the CPU blitter on the CPU path
  (upstream dereferenced `device->blitter`, NULL, on a device without 3D).
- `ddraw/ddraw.c` `ddraw_attach_d3d_device`: a windowed swapchain on an
  adapter without `WINEDDCAPS2_CANRENDERWINDOWED` is requested with the flag
  (no hidden window, no `d3d_window`), `ciuki_cpu_swapchain` set, record
  `direct3d:normal-level-cpu-2d` (once per process). New
  `ddraw_ciuki_unpark`: the last device released while the swapchain is
  parked (round 8) replaces it with the normal level's swapchain and gives
  it the primary's clipper window; record `direct3d:swapchain-unparked`.
  `ddraw_destroy_swapchain` clears `ciuki_cpu_swapchain` and, upstream
  latent defect, `decls`/`declArraySize` after freeing them (a swapchain
  without 3D allocates none, so the next destruction freed them again).
  `ddraw_set_cooperative_level` sets the saved render target and depth view
  only into a device that has a swapchain (WineD3D's depth/stencil change
  reads `swapchains[0]`); `ddraw7_SetDisplayMode` resizes no missing
  swapchain.
- `ddraw/device.c`: `d3d_device_create` refuses a device on the normal
  level's swapchain (`DDERR_OUTOFMEMORY`, round 6's answer);
  `d3d_device_inner_Release` calls `ddraw_ciuki_unpark`.
- `ddraw/surface.c`: `Restore` of the primary without a swapchain takes the
  mode of DirectDraw's output; `SetPalette` of the primary sets no missing
  swapchain's palette; an exclusive primary resets no missing swapchain.
- `ddraw/ddraw_private.h`: `ciuki_cpu_swapchain`, `ddraw_ciuki_unpark`.

Patch `d84698d8c227d36ff94682decdc4033f0c153d5ef0c846cfeab2460c4b55b6d4` ->
`e1a1df0ad52b0ba01e4872c8599de94cc69e53f128c819847c803e6f91f7cf40`;
`ddraw.dll` -> `b2925224ff5a668c8273d552eb59b26ca5ea5cb602436bc70755e0bf591f29af`,
`wined3d.dll` -> `2b145899e4527ec924ee2323080567ea44e8459bd363bf1123d1a2cd0b8b01ac`
(`size_of_image` 0x22f000 -> 0x230000; every base unchanged).

## fx-d3dsav round 10 changes (2026-11-23)

Lead decision 1 on round 9 (option (b)); same zero-fuzz patch (40 files
reproduce the prepared tree from the pristine inputs). `ddraw.dll` and
`wined3d.dll` change; `d3d8.dll` and `d3d9.dll` are unchanged. Record:
`docs/design/direct3d-savage-qualification.md` section 13. DirectDraw 2D at
the normal level while a Direct3D device keeps its full-screen swapchain
parked (round 8) on an adapter without windowed rendering runs on round 9's
CPU path in a scope of the device; the device's draws keep the GL context:

- `wined3d/wined3d.spec`, `wined3d/swapchain.c`: new private export
  `wined3d_swapchain_ciuki_park` (one-way mark of DirectDraw's parked
  swapchain, `struct wined3d_swapchain` field `ciuki_parked`).
- `wined3d/wined3d_private.h`: `struct wined3d_device` gains
  `ciuki_cpu_scope` and `ciuki_parked_unload`; `wined3d_device_ciuki_cpu`
  is also true inside the scope; new `wined3d_device_ciuki_parked`,
  `wined3d_device_ciuki_cpu_2d_enter`/`_leave`.
- `wined3d/surface.c` `texture2d_blt`: every blit while parked (complex
  blits included) is `surface_cpu_blt` inside the scope.
- `wined3d/cs.c`: `struct wined3d_cs_clear` gains `ciuki_view_fill` (set
  for a colour fill of a view, `wined3d_device_context_clear_rendertarget_view`
  with `WINED3DCLEAR_TARGET`; clear for the device's clears);
  `wined3d_cs_exec_clear` runs such a fill inside the scope while parked.
- `wined3d/texture.c`: Lock/Unlock (`texture_resource_ciuki_sub_resource_map`
  / `_unmap` wrap the upstream functions in the resource operations) and
  surface DC creation (`wined3d_texture_create_dc` wraps the renamed upstream
  `wined3d_texture_create_dc_upstream`) run inside the scope while parked;
  `wined3d_texture_gl_ciuki_load_location` takes the map binding without a
  download inside the scope and drops the other GPU copies;
  `wined3d_texture_invalidate_location` never invalidates the drawable
  inside the scope; `blitter_use_cpu_clear` keeps a device clear on the GPU
  for a target current in the drawable while parked, and for a target that
  left its drawable at the parked swapchain's end; `texture_resource_unload`
  at the parked swapchain's end keeps a current map binding, discards the
  rest without a read and marks drawable-current targets
  `ciuki_drawable_lost`.
- `wined3d/device.c` `wined3d_device_uninit_3d`: latches
  `ciuki_parked_unload` before `swapchain_count` is cleared, for the unload.
- `ddraw/ddraw.c` `ddraw_ciuki_park_swapchain`: calls
  `wined3d_swapchain_ciuki_park`.
- `ddraw/surface.c`: new `ddraw_ciuki_parked_present`, the primary while
  parked through its own DC `BitBlt` into the clipper window's DC (else the
  cooperative window) at minus the client origin; record
  `direct3d:parked-primary-gdi` once per process; called from
  `ddraw_surface_update_frontbuffer` instead of the screen-DC route.
- `ddraw/ddraw_private.h`: declaration of the export.

Patch `e1a1df0ad52b0ba01e4872c8599de94cc69e53f128c819847c803e6f91f7cf40` ->
`63f97f2af07a73372105a306d87cab1a6c2e8353a629f7c9cd21ea3f98ce25a6`; recipe
-> `f75d78f80d7c2e5c35b421a16d9f23b0d7e76d269dd8c62ab831c62d5fe532af`;
`ddraw.dll` -> `85647a55c095b0222bee2812cbc6ccd4a3e26035a92b6833ee38a9a09121b25e`,
`wined3d.dll` -> `08cebf49d78688279ec32020891534f8ffb43a4f9bda9621b269883bb2c9a6b0`
(`size_of_image` and every base unchanged).

## fx-d3dsav round 11 changes (2026-11-23)

Lead decisions 1 and 3 on round 10; same zero-fuzz patch (40 files reproduce
the prepared tree from the pristine inputs). `ddraw.dll` and `wined3d.dll`
change; `d3d8.dll` and `d3d9.dll` are unchanged. Record:
`docs/design/direct3d-savage-qualification.md` section 14.

- `ddraw/surface.c` `ddraw_surface_create`: a primary created at the
  exclusive level while a Direct3D device exists saves a `WINED3D_SBT_ALL`
  stateblock of `ddraw->state`, the render target view (unless WineD3D's
  own front buffer) and the depth view around the upstream
  `wined3d_device_reset`, and restores them after it (as upstream's
  `ddraw_set_cooperative_level`); a stateblock being recorded is kept; on a
  failed reset the stateblock is restored and the views released. Record
  `direct3d:primary-device-state-kept`. Without a device: upstream.
- `ddraw/device.c` `d3d_device_set_render_target`: calls
  `d3d_device_ciuki_bind` for the new target before setting its view (the
  CreateDevice binding rule; round 8 applied it after level changes and
  `SetDisplayMode` only).
- `wined3d/texture.c` `texture_resource_unload` (upstream branch): a
  sub-resource current in the drawable (draw binding `DRAWABLE`) that the
  unload discards marks the texture `ciuki_drawable_lost` (round 8's flag),
  so `blitter_use_cpu_clear` keeps its next clear on the GPU.

Patch `63f97f2af07a73372105a306d87cab1a6c2e8353a629f7c9cd21ea3f98ce25a6` ->
`df1af48c0f9367bd6a6ae7df4d27a942f7bb4cc23b83422ad75a8f1152ce98b5`; recipe
-> `53c57579a855314606675877abebb5513d26cb407ab3cd2720ed72253d18cf25`;
`ddraw.dll` -> `6ad9e6d529285fbe5d30956d49896d90db01d9ae0421c1ad2a8b730749949067`,
`wined3d.dll` -> `555067acd6de919300c69d620add9e215cb948eb1129308351dd0b39b67de1f9`
(`size_of_image` and every base unchanged).

## fx-d3dsav round 12 changes (2026-11-23)

Lead decision 1 on round 11; same zero-fuzz patch (40 files reproduce the
prepared tree from the pristine inputs). Only `ddraw.dll` changes;
`wined3d.dll`, `d3d8.dll` and `d3d9.dll` are identical to round 11. Record:
`docs/design/direct3d-savage-qualification.md` section 15.

- `ddraw/surface.c` `ddraw_surface_create`: upstream commit
  `69138c85edbc5c38fccb27e0f93b8e85aa26bcc5` (Paul Gofman, 2024-06-18, first
  release wine-9.12, "ddraw: Preserve d3d device state in
  ddraw_surface_create()") backported to the Wine 9.0 structure (one
  `ddraw->state` instead of per-device stateblocks, which arrived with
  `aa8487a4` in March 2024): the `wined3d_stateblock_reset(ddraw->state)`
  before the reset and the `ZENABLE` update after it are removed, and
  `wined3d_device_reset` gets `reset_state = FALSE`. Its test commit
  `8911dd0b` (`test_d3d_state_reset` in `tests/ddraw2.c`, `ddraw4.c`,
  `ddraw7.c`, which run on Windows) records that FOGCOLOR, ZENABLE and the
  viewport survive a primary's creation. Without the state reset WineD3D
  unloads no resource, so video-memory surfaces keep their contents.
  CiukiOS keeps round 11's render target and depth view restore around the
  reset (`wined3d_device_reset` unbinds them even without a state reset,
  and Wine 9.0's DirectDraw does not set the target again per draw) and
  drops round 11's stateblock save/restore and the recording-stateblock
  handling, which the upstream fix makes unnecessary. Records
  `direct3d:primary-device-state-kept` (with a device) and
  `direct3d:primary-contents-kept` (every such creation).

Patch `df1af48c0f9367bd6a6ae7df4d27a942f7bb4cc23b83422ad75a8f1152ce98b5` ->
`84f9546ffb98825b79f1abe9577de1ef1806d996fd58a8d48f8387d179bb179f`; recipe
-> `be7072d472da67f0889c847c98596ba1b5d701693d217a7209a8e09c71f28a00`;
`ddraw.dll` -> `4e416d1eb4e70c327c005f07b5e31c7bd7d26c3f2c73038e4b119fc7fc86de79`
(`size_of_image` and every base unchanged).

## fx-d3dsav round 14 changes (2026-11-24): upstream fixes after Wine 9.0

Lead decision 3 on round 13 (driver method rule 3): the upstream WineD3D,
DirectDraw, Direct3D 8 and Direct3D 9 fixes between `wine-9.0` and
`wine-11.0` that fx-cxwinefix selected (`build/codex/cxwinefix/` report,
batches B1-B8, in its order), backported as they are into the same
zero-fuzz `ciuki-platform.patch`, each with its upstream conformance hunks
(the vendored test files stay pristine; their hunks are part of the patch,
and the PE recipe keeps `--disable-tests`). Where upstream has no test,
`tests/host/win32/d3d9/backport.c` / `backport_wined3d.c` (fixture option
`--backport`) adds a focused regression; each was run against the tree with
its fix reverted and failed there (except where noted). Upstream hunks that
needed a context change for Wine 9.0 are listed; nothing else was
reinterpreted. Full SHAs and links: design record section 18.

### B1: small cleanup and state-input fixes

- `1600f2e6bd0d4624dad10f61d08439aca967ce95` (Andrew Nguyen, 2024-03-13,
  "ddraw: Release only valid texture parents on ddraw_texture_init
  failure"): `ddraw/surface.c`. Regression: a video-memory surface in a
  16-bit mode whose memory reservation fails returns its error instead of
  dereferencing the missing draw texture. The root surface of that path
  stays referenced, as in Wine 11.0.
- `2c8d4f5abd264f68565bd393bf7c9355ecfd762a` (Andrew Nguyen, 2024-03-10,
  "ddraw: Reserve extra space in the reference device description
  buffer", Wine-Bug 56367, Tomb Raider 3): `ddraw/ddraw.c`. Regression:
  a 63-character description written into the RGB device's buffer
  (AddressSanitizer reports the overrun of the old 23-byte array).
- `5b4237d2be3ef559473751271bef756780585cd7` (Haoyang Chen, 2024-08-06,
  "wined3d: Fix a memory leak"): `wined3d/context_gl.c`, the window DC
  released before the backup DC is taken. Regression: a context whose
  first `wglMakeCurrent` on the window's DC fails falls back to the
  backup window and releases the window DC (GetDC/ReleaseDC balanced).
- `eb262acd2bca69b7c0d5c4ffa0e5fef066ff8707` (Elizabeth Figura,
  2024-07-18, "wined3d: Avoid division by zero in
  wined3d_format_get_float_color_key()", Wine-Bug 56969):
  `wined3d/utils.c`. Regression: RGB565, XRGB8888 and A8 colour keys with
  the FPU's divide-by-zero and invalid exceptions unmasked (the helper is
  used by the ARB/GLSL colour-key paths, which none of the six Mesa
  families selects).
- `83efb10b598c11fb4fc16af06c051d7d8d1131fb` (Henri Verbeet, 2025-08-14,
  "wined3d: Disable anisotropic filtering for zero max_anisotropy in
  sampler_desc_from_sampler_states()"): `wined3d/stateblock.c`. None of the
  six families exposes `EXT_texture_filter_anisotropic`, so the GL call
  this changes is never made there; the regression draws with anisotropic
  filters and MAXANISOTROPY 0 and requires zero GL errors (it cannot fail
  without the fix on these families).

Patch `84f9546ffb98825b79f1abe9577de1ef1806d996fd58a8d48f8387d179bb179f` ->
`d7cbcc5f548c089df4e8bb6f8d4597b569f56ccc5419190358e041233fa41835`;
`ddraw.dll` -> `18681bb1a0c7d99fe64b90c6f919a19952bf301fb1aa47382629ab5090fe4a31`,
`wined3d.dll` -> `949aca36278c81b85f5854a81b77606db86afb10d4af298ddde4a3f3f024bba4`
(`d3d8.dll`, `d3d9.dll`, every base and `size_of_image` unchanged).

### B2: Reset and managed-resource lifecycle

- Conformance first, in upstream order: `10bd02382b2c75d64d0cf5d97adee1164d085bff`
  (Connor McAdams, 2024-07-10, d3d9 `test_scene` in `tests/d3d9ex.c` and
  `tests/device.c`: Reset after BeginScene) and
  `f3c280653901fcc55d927b226b3e0091809de808` (2024-07-15, the d3d8 one).
- `c9a49ed5f80b9ad579faecbe7d10f6e54a96074f` (Connor McAdams, 2024-07-15,
  "wined3d: Clear scene state on device state reset"): `wined3d/device.c`
  ends an open scene inside `wined3d_device_reset` only when the state is
  reset, `d3d9/device.c` clears its own `in_scene`; the tests lose their
  `todo_wine`. DirectDraw's primary creation resets without the state
  (round 12, Wine 9.12 `69138c85`), so a Direct3D 7 scene stays open there.
- `769e0e2f4a90e12213cf2addee3ccddfb322c9f9` (Stefan Dösinger, 2025-12-15,
  "wined3d: Initialize managed textures in LOCATION_SYSMEM", Wine-Bug 58483):
  `wined3d/texture.c` allocates a managed texture's system memory at
  creation (failure fails the creation) and starts it there, dirty; with its
  tests `4ed71ed6eb76e0a486f0be69fc6a4b998ea7fb77` (d3d9) and
  `dba168f046b7ddd71c7f372555cba3aa38c7a27f` (d3d8, `add_dirty_rect_test`,
  initially dirty textures and `D3DLOCK_READONLY`). The commitment is the
  same as before for every managed texture a program fills (Lock allocated
  it); only a never-locked managed texture now holds its system copy from
  creation. No memory limit changes.
- Regressions: Reset inside a scene and after a device loss inside a scene
  (Direct3D 8 and 9: EndScene `D3DERR_INVALIDCALL`, then a new scene;
  without `c9a49ed5` EndScene succeeds), a Direct3D 7 scene open across the
  primary's creation (EndScene `D3D_OK`), a managed texture whose system
  memory cannot be allocated fails `CreateTexture` (without `769e0e2f` the
  allocation happens later and creation succeeds), and one- and two-level
  managed textures written through read-only locks only, read back from GL
  after a draw and after a Reset. On the six families those textures are
  uploaded as written with and without `769e0e2f` (the first upload already
  takes the system copy there); upstream's own tests are in the patch.

Patch `d7cbcc5f548c089df4e8bb6f8d4597b569f56ccc5419190358e041233fa41835` ->
`47dca4d506c763ec35d600c31101e429a4f02cc17aafb68d1425d93cc4f43b30`;
`wined3d.dll` -> `c4716f67105b7e2adc1f1a3ea4072d551ac7f0ba25dfa0bd5a4bcdba9d40f4c1`,
`d3d9.dll` -> `03125850049a9341255e8b90120a6b1f5783a8fe22a8564739d0c038411340b3`
(`ddraw.dll`, `d3d8.dll`, bases and sizes unchanged). The record's
`selection` text (in `scripts/win32/wine9_d3d.py`, part of the recipe hash)
now describes fx-wormsdd's QueryInterface rule instead of the round-2
process classification (recipe `7586b4b28233677e65363f9ebe07ecef66f51b40a39e436e77f02137ab3816c6`).

### B3: pinned system memory and the X byte (D3 decision: the final CPU behaviour)

- Conformance: `48ecde18e047cd84a568324652be85d70f7a50ff` (Zebediah Figura,
  2024-01-03, `test_pinned_sysmem` in `tests/ddraw1.c`, Emperor: Rise of the
  Middle Kingdom), its two `todo_wine` removed as by
  `b712d6c8464681ca82f11cf49051401b874814c6` (test hunk only: that commit's
  production change, a GPU fill read back into system memory, is the
  intermediate fix the final one replaced; history only, not applied), and
  `4cfe75104da6339de46cae72821e752b3ce2e9c0` (Elizabeth Figura, 2024-12-16,
  `test_sysmem_x_channel` in `tests/ddraw1/2/4/7.c`, The Egyptian Prophecy).
- `d6204ccd54fd2cb6404d86ce5d89ed92c856db0a` (Zebediah Figura, 2024-01-03,
  "ddraw: Use the sysmem wined3d texture for sysmem surfaces if possible"):
  `ddraw/ddraw_private.h` `ddraw_surface_get_any_texture`.
- `469442db9edc595ebfb3bb76ab326eb9c2aa600c` (Elizabeth Figura, 2024-12-16,
  "wined3d: Separate a cpu_blitter_clear_texture() helper"): `wined3d/surface.c`.
- `5942da6c6ca66170d3546016328c4c3e0cf8f1b5` (Elizabeth Figura, 2024-12-16,
  "ddraw: Clear sysmem textures on the CPU", Wine-Bug 56205): new
  `wined3d_device_context_clear_sysmem_texture` (`wined3d/cs.c`, CS op
  `WINED3D_CS_OP_CLEAR_SYSMEM_TEXTURE`, `wined3d.spec`, `wined3d_private.h`,
  `include/wine/wined3d.h`); `ddraw/surface.c` `ddraw_surface_blt` sends a
  colour fill of a `DDSCAPS_SYSTEMMEMORY` surface there, on the surface's own
  system-memory texture. Adaptation for Wine 9.0: upstream's hunks remove
  `ddraw_surface_sync_pinned_sysmem` (added by `b712d6c8`, absent from 9.0),
  so the final code was written into 9.0's colour-fill branch: the
  system-memory return comes before 9.0's `wined3d_device_apply_stateblock`
  (a CPU fill needs no device state), which video-memory fills keep, with
  the upstream `location_flags`. Every other hunk applied as is.
- Regression: on a full-screen Direct3D 7 device (its GL context current),
  colour fills of 32 bpp XRGB and 16 bpp system-memory surfaces inside
  round 10's no-hardware-work bracket: `0x0000ff00` reads back with its X
  byte 0 (Wine's `test_sysmem_x_channel`), a rectangle fill only inside the
  rectangle, a pointer kept from an earlier Lock sees the fill and what the
  program writes there reaches a later BltFast (`test_pinned_sysmem`); a
  partial fill of the video-memory back buffer still issues GPU commands
  and reads nothing back. Without `5942da6c` the pinned pointer reads `0000`
  (the fill went to the GPU draw texture). `d6204ccd` alone is not
  distinguished by this sequence (after a CPU fill the surface's current
  copy is its system texture either way). A fill value whose X byte is `ff`
  is stored with X `00` (WineD3D converts the colour to XRGB); recorded,
  Wine's tests cover X = 0 only.

Patch `47dca4d506c763ec35d600c31101e429a4f02cc17aafb68d1425d93cc4f43b30` ->
`a98361d6dfc795363be38c4cde8c220903f1e79975d6e7b1a1082ae786fa8b57`;
`wined3d.dll` -> `965a2964091e7e6ebde030e2208840de3f4bc9281dc9c5c2478576c85a76059d`,
`d3d8.dll` -> `9b0ebf3ec8e09a66ecaa3e6d42c7657a3ea627cb77c9ab89459be0ecf62f3037`,
`d3d9.dll` -> `6f852cea55c35f12615717f590450f9b3d80c44389b49d0d16c94cbc8dc1aa94`
(the new `wined3d.spec` export changes the import libraries they link),
`ddraw.dll` -> `164b71162961187f4ab2c85737bfbd0a65213fa5cc73c5deade964cf27cd1e77`
(`size_of_image` 352256 -> 356352; it is the last image of the region, every
base unchanged).

### B4: overlapping stretched Blt to self

- `12444052a77632222d7b1616a256ad3a12ecfdba` (Yuri Hérouard, 2025-03-23,
  "wined3d: Use temporary buffer when stretching a surface to itself with
  cpu blit", Wine-Bug 57283): `wined3d/surface.c` `surface_cpu_blt`; with
  `f14062ca48a0e365f52b428084f7113942e22f6d` (Elizabeth Figura, 2025-04-08,
  `test_blit_to_self` in `tests/ddraw1/2/4/7.c`). When the copy cannot be
  allocated upstream stretches in place (the old result); recorded, not
  changed.
- Regression: a 64x64 XRGB system-memory surface blitted onto itself:
  upstream's four cases (offset copies down-right and up-left, a 2x XY
  stretch, a shrink) plus a Y-only and an X-only stretch and a
  non-overlapping one, every pixel checked (0 mismatches). Without
  `12444052` the XY stretch has 108 wrong pixels. When the copy's `malloc`
  fails, the stretch is done in place and gives those 108 again (upstream
  has no other fallback; recorded, not changed).

Patch `a98361d6dfc795363be38c4cde8c220903f1e79975d6e7b1a1082ae786fa8b57` ->
`5f758c08095e804571f6d245b4689a07d4e7539c4c3b4605735cbe75725c5241`;
`wined3d.dll` -> `3c52a269c0b46ea58065985b2fa1d79822503b22474acb043bac5f34507a7843`
(the other three, bases and sizes unchanged).

### B5: FFP matrix updates

- `5f0d6afcd7b27b6af381d8c99ab9cb692933d09c` (Matteo Bruni, authored
  2023-07-13, committed after 9.0, "wined3d: Don't skip FFP projection
  transform update"): upstream's file is
  `dlls/wined3d/ffp_gl.c`, which is `state.c` in Wine 9.0; the hunks apply
  there unchanged (path only). No upstream test.
- Regression (Direct3D 8 and 9): the GL projection and modelview matrices
  after an XYZRHW draw followed by new projection and world matrices and an
  XYZ draw equal those of a clean XYZ draw, with zero GL errors. It passes
  with and without the commit on the six families (WineD3D clears a state's
  dirty bit before applying it, so the matrices are re-applied in every
  order this sequence produces); kept as a guard. No upstream test.

Patch `5f758c08095e804571f6d245b4689a07d4e7539c4c3b4605735cbe75725c5241` ->
`49025fd5ac4c7454f4722e6676c0bd07670b0660816d043f1579e718b1f236b3`;
`wined3d.dll` -> `24371d4f315462a392438a672c68d63bc66f60e77d51641fb69eec2441934ba4`
(the other three, bases and sizes unchanged).

### B6: API and caps accuracy

- `03321ea66a6d47b44dff9e8f302ae1e5a918531e` (Matteo Bruni, authored
  2023-07-13, "d3d9: Don't do instanced draws in DrawPrimitive() and
  DrawPrimitiveUP()"): `d3d9/device.c` passes instance count 0. With count 1
  WineD3D took its instancing path, which on a GL without
  `ARB_instanced_arrays` (all six families) draws nothing for a
  non-indexed primitive ("Non-indexed instanced drawing is not
  supported"): a Direct3D 9 `DrawPrimitive` of untransformed vertices from a
  vertex buffer never reached the hardware.
- `11949950509a8cc569f1c28e39d6bdcda52eb5d1` (Paul Gofman, 2024-03-21,
  "ddraw: Don't demand WINED3D_BIND_SHADER_RESOURCE for making surface in
  vidmem"): `ddraw/surface.c`, with its `test_rt_caps` and
  `test_unsupported_formats` hunks (`tests/ddraw1/2/4/7.c`; its
  `dlls/quartz/tests/vmr7.c` hunk is outside the four modules, not taken).
  The CiukiOS retry of separate draw allocations without the shader binding
  (round 1 list above) stays.
- `d8379aa2cc33e5b69c0ddceff59921e0822c7722` (Elizabeth Figura, 2024-06-08,
  "wined3d: Implement wined3d_check_device_format_conversion()"):
  `wined3d/directx.c` and `d3d9/directx.c`, with `test_format_conversion`
  (`tests/visual.c`). Adaptation: the d3d9 hunk's identical-format `S_OK`
  is placed after the CiukiOS no-HAL refusal (`ciuki_no_hal`), so a Direct3D
  9 object without a HAL still answers `D3DERR_NOTAVAILABLE`
  (`platform.c gl_refused_check`).
- `f95380c0f2d5ca329e0bab651a8ac9a3e48f4da0` (2024-06-14, UpdateSurface
  tests) and `0f54ca3feafcae8152ca9053efee99ae18d3e71a` (Connor McAdams,
  2024-07-10, "d3d9: Return failure if a multisampled surface is passed to
  IDirect3DDevice9::UpdateSurface()"): `d3d9/device.c`. No fixture family
  offers multisampling, so this path cannot be reached on the supported
  hardware (CheckDeviceMultiSampleType refuses every type).
- `9fc3862dd4a09a8a457c1c449380e1e122228221` (Elizabeth Figura, 2025-09-29,
  "ddraw/tests: Fix test_caps() on Windows 98"),
  `211bc1ce2c52396d6bf3e4ad4738bfc849c91a67` (2025-09-29,
  `dwZBufferBitDepths` tests) and `696270ebc8919d4e19130636fea03a244408f291`
  (Elizabeth Figura, 2025-09-30, "ddraw: Fill dwZBufferBitDepths"):
  `ddraw/ddraw.c` asks `wined3d_check_device_format` for D16, X8D24 and
  D32 depth buffers at the display format, so only depths the family really
  offers are reported.
- Regressions: Direct3D 9 `DrawPrimitive` (vertex buffer) and
  `DrawPrimitiveUP` of XYZ vertices each reach the hardware (one draw each
  after a flush; without `03321ea6` the vertex-buffer draw is none);
  `CheckDeviceFormatConversion` identical formats `D3D_OK`, D16 source and A8
  destination `D3DERR_NOTAVAILABLE` (without `d8379aa2` both `D3D_OK`, the
  old stub); `dwZBufferBitDepths` equals the depths `EnumZBufferFormats`
  lists (D16 and D24 on every family; without `696270eb` 0); a Z-buffer and a
  3D target created without memory caps are placed in video memory and a
  device on them clears its depth (without `119499505` the Z-buffer went to
  system memory). `0f54ca3f` is not reachable: no family offers
  multisampling.

Patch `49025fd5ac4c7454f4722e6676c0bd07670b0660816d043f1579e718b1f236b3` ->
`c451d5fc2f0d295c7c164047299c9590cdc7ed9a7dc0cc008121451b67e27d0f`;
`wined3d.dll` -> `c7dd8f680534906e4019c394a6688cad87d1a5d5cf8c42077dcb178bc01c9c34`,
`d3d9.dll` -> `2bfa35ac0cb4c3abc8cabdd0a084a11cb8bcf5c2e77e8db7e2acbe23ee936420`,
`ddraw.dll` -> `26ce304923ca902c1455aae20511f629a349bab7a4d0ff08167e86cd64534232`
(`d3d8.dll`, bases and sizes unchanged).

### B7: vertex upload policy (Wine-Bug 44863)

- `498f0f115db61b7259dde738aef6804d4c062fcd` (Zebediah Figura, authored
  2023-01-13, "ddraw: Use system memory for version 4 vertex buffers"): `ddraw/ddraw_private.h`,
  `device.c`, `vertexbuffer.c`.
- `4d289c0cb833384a07e85976d98d30e52b3686bd` (Zebediah Figura, authored
  2023-01-13, "ddraw: Upload only the used range of indices in
  d3d_device7_DrawIndexedPrimitive()"): `ddraw/device.c`.
- `08c34e3f83ffb27c8fc41ecdeadc8b38bb028305` (Zebediah Figura, 2024-04-19, `test_vb_desc` in
  `tests/ddraw4.c` and `ddraw7.c`) and `6f2466ea0c20245955d0d2b13b5162a1fe62815b`
  (Stefan Dösinger, 2024-05-18, "ddraw: Set dwMaxVertexCount to 2048"):
  `ddraw/ddraw.c`. 2048 is the Windows 9x value upstream measured; it is a
  reported value, not a limit (larger buffers and draws still work).
- Regression (WineD3D's streaming-buffer uploads counted at the link):
  `DrawIndexedPrimitive` of a 4096-vertex array whose six indices use
  vertices 4000-4003 uploads 92 bytes (4 vertices and the indices; without
  `4d289c0c` 81932) and draws once; a version 4 vertex buffer (caps 0, 4096
  vertices, described with the program's caps) draws through the
  user-pointer route (80 bytes; without `498f0f11` none: it drew from a GPU
  buffer); the HAL device's `dwMaxVertexCount` is 2048 (without `6f2466ea`
  65536).

Patch `c451d5fc2f0d295c7c164047299c9590cdc7ed9a7dc0cc008121451b67e27d0f` ->
`f5a3ca9789b01cf367f26cc937893ca28c5ccd634a3c25a800574ff148cc1058`;
`ddraw.dll` -> `d5ef9733059b3d2ce3d05c390ff6432ef39685ca826c95820ff18ef4b1da9c71`
(the other three, bases and sizes unchanged).

### B8: primary, window and full-screen presentation

- `0fc4abbc52b8fd5461f8dab575dffa812a95d393` (Anton Baskanov, 2024-12-27,
  `test_coop_level_mode_set` window invalidation in `tests/ddraw1/2/4/7.c`)
  and `b2494e993259d12c7077f2382080c9068d65a799` (Anton Baskanov, 2024-12-27, "ddraw:
  Invalidate the window when the primary surface is released", Wine-Bug
  57599): `ddraw/surface.c`.
- `98d1f8bb3847b18ca0797cbc58e9a65311a21381` (Elizabeth Figura, 2025-12-16,
  "ddraw: Check for DDSCAPS_PRIMARYSURFACE in ddraw_gdi_is_front()",
  Wine-Bug 53751): `ddraw/surface.c`. Adaptation: the first hunk's trailing
  context is CiukiOS's round 10 comment after `ddraw_gdi_is_front`, so its
  one changed line was applied by hand; the comment hunk applied as is.
- `3c99dab751d8b3dac56694721ba6b09edd9c5e47` (Rémi Bernon, 2025-11-25,
  "wined3d: Use the backbuffer size rather than client rect when
  fullscreen"): `wined3d/context_gl.c`,
  `swapchain.c`, `texture.c`. No upstream test.
- Regressions: releasing the primary of a program that set a display
  mode calls `RedrawWindow` on its window once (without `b2494e99` never);
  at the exclusive level with another window in front, an update of a single
  primary goes through Wine's swapchain route and no screen DC is taken
  (without `98d1f8bb` the screen-DC `BitBlt` route); a full-screen Direct3D 9
  `Present` while the window's client rectangle is empty presents once with
  zero GL errors (also without `3c99dab7`: the CiukiOS WGL present uses the
  drawable's size; kept as a guard).
- Finding (not changed): on these families Wine's swapchain route for GDI's
  front buffer (exclusive level, single primary; with `98d1f8bb` also when
  a popup is in front, before it only when the program's window was
  foreground) writes the whole front drawable from system memory: 921,600
  attachment bytes (three 320x240x32 frames) for one 32x32 fill. The
  fixture's attachment guard allows it only inside the regression's scope.
- Finding (not changed, decision item): on Rage 128 that route does not end:
  WineD3D finds `B8G8R8X8` not texturable there and repeats
  `GL_INVALID_OPERATION` from `glDisable(GL_TEXTURE_2D)` (`texture.c`)
  without end. It does so also with the program's window in front, the
  route's case before `98d1f8bb`, so it predates this round; the regression
  skips that one case on Rage 128 with a printed reason.

Patch `f5a3ca9789b01cf367f26cc937893ca28c5ccd634a3c25a800574ff148cc1058` ->
`a001f74adb111837a2893ca32cab376ad35c2ef06d4736502abeb4c44e670b86`;
`wined3d.dll` -> `000d04f42b34b941f28c68a70188930316116c573be87d9a0d46b85af8af7f82`,
`ddraw.dll` -> `f67b837d618b5107df5e12a62e99170eebb0e90135ca3fd2d9c167bbe7e242ec`
(`d3d8.dll` `9b0ebf3ec8e09a66ecaa3e6d42c7657a3ea627cb77c9ab89459be0ecf62f3037`,
`d3d9.dll` `2bfa35ac0cb4c3abc8cabdd0a084a11cb8bcf5c2e77e8db7e2acbe23ee936420`
unchanged since B6/B3; bases unchanged; recipe
`4617ffea71bc5f13d21722213922fb999c390b73661022bdcd0d72853a95da78`).

## fx-voodoo12 round 3 changes (2026-11-26): the 3dfx board as a secondary adapter

Directive `docs/directives/fx-voodoo12.md` round 3 ("the board appears to
Direct3D as a secondary adapter as Windows 9x enumerates a Voodoo add-in");
design record `docs/design/f7-family-3dfx-voodoo.md`, "Direct3D: the board as
a secondary adapter". Same zero-fuzz patch; eleven sections regenerated, no
new file. Windows 9x behaviour reproduced: DirectX 6 SDK `DirectDrawEnumerate`
"enumerates the primary DirectDraw display device and a non-display device
(such as a 3-D accelerator that has no 2-D capabilities) if one is
installed"; `DirectDrawEnumerateEx` with `dwFlags` 0 "only the primary display
device and a non-display device if one is installed",
`DDENUM_NONDISPLAYDEVICES` "non-display devices, such as 3-D accelerators that
have no 2-D capabilities"; the `DDEnumCallbackEx` monitor is NULL for such a
device (Microsoft Learn `nc-ddraw-lpddenumcallbackexa`); Direct3D 8 on
Windows 98 numbers the Voodoo2 adapter 1 beside the primary adapter 0.

- `wined3d/directx.c` `wined3d_init`: when opengl32's private
  `gl_board_query` reports a Voodoo Graphics (121a:0001) or Voodoo2
  (121a:0002) board and the flags allow 3D (`WINED3D_NO3D` and the new
  `WINED3D_CIUKI_NO_BOARD` clear, not the Vulkan renderer), a second GL
  adapter (ordinal `WINED3D_CIUKI_BOARD_ORDINAL`, 1) is created after the
  primary. Without GL on the primary display the primary becomes the no3d
  adapter beside the board's (without the board the upstream `E_FAIL` stays,
  so the callers' `WINED3D_NO3D` retry and the authored-DirectDraw fallback
  are unchanged). The board's GL caps may lower the process-wide offscreen
  rendering mode (no FBO: `ORM_BACKBUFFER`); the primary keeps its mode and
  the board's applies when a device is created on the board
  (`adapter_gl_create_device`, `wined3d_adapter.ciuki_board_orm`).
  `wined3d_adapter_init` accepts ordinal 1 with private identifier 2 and the
  display's outputs (the board drives the same monitor through its
  pass-through cable). New `wined3d_adapter_is_no3d`.
- `wined3d/directx.c` (`wined3d_check_device_format`), `surface.c`,
  `swapchain.c` (`swapchain_is_no3d`): the three `wined3d->flags &
  WINED3D_NO3D` tests become per adapter (`wined3d_adapter_is_no3d`); with
  every adapter no3d (the upstream `WINED3D_NO3D` case) the answers are the
  same.
- `wined3d/wined3d_main.c`, `wined3d_private.h`: `struct wined3d` holds two
  adapters; `wined3d_adapter.ciuki_board`, `ciuki_board_orm`.
- `wined3d/adapter_gl.c`: the board's adapter takes its capability context
  from `gl_caps_context_board` and its pixel formats from
  `gl_caps_format_board` (16-bit depth, no stencil, no alpha); its identity is
  the board's (PCI 121a:0001/0002; fx-voodoo12 round 4: "3dfx DirectX
  Driver" / "Voodoo2 DirectX 7 Driver", the DirectDraw driver descriptions the
  3dfx kit INFs register, Voodoo Graphics kit 3.01.00 and Voodoo2 kit 3.02.02;
  frame-buffer plus TMU 0 memory) instead of a card guessed from fxMesa's
  strings.
- `wined3d/context_gl.c`: the board's devices take their contexts from
  `gl_board_context` and their formats from `gl_caps_format_board`.
- `include/wine/wined3d.h`: `WINED3D_CIUKI_NO_BOARD` (0x8000).
- `ddraw/main.c`, `ddraw_private.h`, `ddraw.c`: `CIUKI_VOODOO_DEVICE_GUID`
  (round 4: the two GUIDs the 3dfx kit INFs register under
  `HKLM\hardware\DirectDrawDrivers`, {3A0CFD01-9320-11cf-ACA1-00A02413C2E2}
  for the Voodoo Graphics driver `mm3dfx`, {472BEA00-40DF-11D1-A9DF-
  006097C2EDB2} for the Voodoo2 driver `3dfxV2`; the same bytes as the
  authored DirectDraw's `dd_voodoo_guids`, which refuses the GUID of the chip
  that is not present) names the board's adapter in `DDRAW_Create`/`ddraw_init`
  (no board: `DDERR_INVALIDDIRECTDRAWGUID`); `DirectDrawEnumerateExA` lists the
  board after the primary for `dwFlags` 0 and `DDENUM_NONDISPLAYDEVICES`
  (NULL monitor) and no longer lists its adapter as an attached display;
  `DirectDrawCreate`/`Ex` with the board's GUID never forward to the authored
  DirectDraw; `ddraw_ciuki_authored` asks about the primary display alone
  (`WINED3D_CIUKI_NO_BOARD`).

Evidence: two identical builds (`wine9_d3d.py`, then `--output` a second
folder), `--record`; `tests/host/win32/d3d9` recipe/integration tests; the
native fixture's Savage acceptance (D3D7/8/9) and GL-refused fallback without
a board; `tests/host/test_voodoo_d3d.py` (opengl32 second adapter, authored
DirectDraw enumeration/creation, the patch's private entries and GUID).

Patch `a001f74adb111837a2893ca32cab376ad35c2ef06d4736502abeb4c44e670b86` ->
`a2529ad5c0ac717eee188416db30f471979223d659722b712fa3808214eb774c`;
`wined3d.dll` -> `f38dd3d00e2ad3053356c1733471c3ce08805b36848c3d946bd5ec6a22633a6b`
(size of image 2293760 -> 2297856, so the following bases move by 64 KiB),
`ddraw.dll` -> `44cf0ac41bddecfdea99562570b5d70e2e717e6fd60203f0f466c4cea6be8999`,
`d3d8.dll` -> `d8d5ac8dafa80e02c664a2841a259ab5e3269111a803648ff9d8484d60c3b89d`,
`d3d9.dll` -> `f1edcc918da57bd6c255cfbde13c59ab5049f1efb7866469c318f86fc8ad4bae`
(both rebased only); recipe
`20dcf48bd13d33415629cc3d9c064b7d2e80e2ecf046eae5402215256ba2c9c0`.

## fx-voodoo12 round 5 changes (2026-11-26): the DirectDraw driver GUID

Directive `docs/directives/fx-voodoo12.md` round 5 item 2 ("make the
ddraw-wined3d shim honour the GUID a program passes as Windows DirectDraw does:
the primary's GUID or NULL gives the primary adapter, the 3dfx GUID gives the
board"). Upstream `DDRAW_Create` ignores every GUID but the two `DDCREATE_`
values (and `ddraw7_Initialize` has a FIXME for the GUID).

Sources: DirectX 7 SDK, `DirectDrawCreate` and `DirectDrawCreateEx`: `lpGUID`
"can be NULL to indicate the active display driver", or
`DDCREATE_EMULATIONONLY` / `DDCREATE_HARDWAREONLY`; otherwise a GUID that
`DirectDrawEnumerate(Ex)` reported; `DDERR_INVALIDDIRECTDRAWGUID` "The globally
unique identifier (GUID) passed to the DirectDrawCreate function is not a valid
DirectDraw driver identifier". Wine 9.0: `dlls/ddraw/main.c`
`ddraw_enumerate_secondary_devices` lists the primary display with its adapter
identifier's `device_identifier` for `DDENUM_ATTACHEDSECONDARYDEVICES`;
`dlls/wined3d/directx.c:57,1774` sets that to `IID_D3DDEVICE_D3DUID`
{aeb2cdd4-6e41-43ea-941c-8361cc760781} for every adapter.

- `ddraw/main.c`: new `ddraw_ciuki_driver_adapter(wined3d, driver_guid,
  &adapter)`: NULL and the two `DDCREATE_` values give the primary display;
  the GUID the enumeration lists for the primary display (its identifier's
  `device_identifier`) too; the present board's 3dfx kit GUID gives the board's
  adapter (`DDRAW_CIUKI_BOARD_ADAPTER`) when that adapter's identity is PCI
  121a:0001 with {3A0CFD01-...} or 121a:0002 with {472BEA00-...}; any other
  GUID, the other chip's kit GUID (a driver that is not installed) included,
  is `DDERR_INVALIDDIRECTDRAWGUID`, as the authored DirectDraw answers.
  `DDRAW_Create` passes the GUID to `ddraw_init` (the round 3 `adapter_idx`
  is gone).
- `ddraw/ddraw.c`: `ddraw_init(..., const GUID *driver_guid)` takes its
  adapter (or the refusal) from `ddraw_ciuki_driver_adapter` before the
  wined3d device is created, so a refused GUID opens nothing on the board.
- `ddraw/ddraw_private.h`: the two prototypes.
- `ddraw/ddraw.c` `ddraw7_Initialize` (IDirectDraw4/2/1 forward to it), the
  COM path: `CoCreateInstance(CLSID_DirectDraw)` gives an object the class
  factory made with `DDRAW_Create(NULL)`, and the DirectX SDK ("Creating
  DirectDraw Objects by Using CoCreateInstance") says Initialize "takes the
  driver GUID parameter that the DirectDrawCreate function typically uses";
  `IDirectDraw7::Initialize`: a `DirectDrawCreate` object answers
  `DDERR_ALREADYINITIALIZED`, and "If you do not call IDirectDraw7::Initialize
  when you use CoCreateInstance ... any method that you call afterward returns
  DDERR_NOTINITIALIZED". Upstream ignored the GUID (FIXME). Now, before the
  object is initialised, `ddraw_ciuki_driver_adapter` on the object's own
  wined3d decides: a refused GUID returns its error and leaves the object
  uninitialised; the adapter the object already has (NULL, `DDCREATE_`, the
  primary's GUID; and every `DirectDrawCreate`/`Ex` object, which upstream
  initialises with its own GUID) just initialises it; the present board's GUID
  on an object of the class factory runs `ddraw_ciuki_rebind`: the device (same
  type, ddraw_init's parameters) and the primary stateblock are created on the
  board first, then the primary's are released, the adapter, output,
  immediate context, stateblock state and `DDRAW_NO3D` follow; the wined3d
  object (its flags and adapters), interfaces, references and list entry stay.
  A failure leaves the object unchanged. Upstream Wine lets such an object be
  used before Initialize (it never answers `DDERR_NOTINITIALIZED`; kept), so
  the move is refused with `DDERR_GENERIC` when anything already lives on its
  device or changed its output (`ddraw_ciuki_pristine`: cooperative level,
  display mode, swapchain, surfaces, Direct3D device, vertex declarations,
  windows).
- Unchanged: `DirectDrawCreate`/`Ex` still send the board's GUIDs to Wine's
  DirectDraw in every process and other GUIDs to the authored DirectDraw when
  the GL provider refuses WineD3D (it refuses unknown GUIDs itself and has no
  class factory).

Evidence: two identical builds (`--output build/host/v12r5-d3d/wine9-a`,
`-b`), `--record`, `--cached` current; `tests/host/test_voodoo_d3d.py`
`test_4_wine_guid` (the GUID decision) and `test_5_wine_initialize` (the ddraw
sections applied with `--fuzz=0` to the vendored files, Initialize and the move
against a stub wined3d that counts devices and stateblocks).

Patch `20f38829f4c81b7384bdf672fcb59db443aaebc622745f4d33311bfea4f38eb1` ->
`f12f8fc9f4833286caa42f4ab929bd4dd53575b07b855b55eb955ca83a2a175b`;
`ddraw.dll` (staged `wineddraw.dll`) `cd4c66dcb7f088e751963c93fa7c452fb840cb506a9cc5653a52701b3d001ccd` ->
`8ea0371b7f85e1c40483089b35a25ca1b234c9775a687d301784df6d2c4b0c41`;
`wined3d.dll`, `d3d8.dll`, `d3d9.dll` and the bases unchanged; recipe
`2eb267c1f036bfbaceada33c81007b51b3e8e570593d62c7ce944d889dffebb5` ->
`e597d30153e6b246b098bb79b760951db6f9cae5dd721a3cac1fb21984110f7b`.

## fx-d3dquery Round 2 continuation (2026-11-27): private resource protocol

`ciuki-platform.patch` adds the versioned `ciuki_ddraw_provider` export and
its private operations table to `ddraw.c`, `ddraw_private.h` and `ddraw.spec`.
The table matches `sdk/win32/ddraw/provider.h` byte for byte apart from the
calling-convention macro. It opens private roots directly, creates private
surface/palette/clipper views, borrows display snapshots without setting a
mode/level, and uses Wine's surface Lock/Unlock path for row transfers.
Private surfaces retain their private parent exactly as DD7 CreateSurface
would. Borrowed roots are absent from the public global enumeration list;
the authored owner closes them. Their teardown skips application mode/level
restoration, and borrowed swapchains suppress mode switching and window changes.

The clipper SetClipList call supplies the actual RGNDATA byte size to
ExtCreateRegion instead of relying on Wine GDI accepting zero. CiukiOS's
GDI length validation remains intact. Primary specifications, decisions,
limitations and test evidence are in section 19 of
`docs/design/direct3d-savage-qualification.md` and the worktree continuation
report. The subsequent public-bridge continuation implements typed public D3D
wrappers and state-block identity retention, and removes the old handover.
All pristine upstream files and their manifest hashes remain unchanged.

The private protocol is now version 3. It includes the actual lease tuple,
surface creation generation, explicit drawable activation, color-key binding
and an owned bound-texture getter. `device.c` supplies the internal target/depth
rebind operation. Display transitions preserve resources/state without public
SetCooperativeLevel/SetDisplayMode calls; borrowed teardown does not destroy
the application window. A private surface's initial generation-specific
reference is converted to the DD7 reference held by the resource registry.
The D3D3 texture getter uses an owned DD7 result so its reference is released
through the same interface counter used to acquire it.

Borrowed roots intersect texture enumeration with the exact authored
RGB/palettized single-level builder and remove unsupported mip, cube, bump
and nonlocal-memory capabilities. Raw Wine roots keep their previous policy.
The shared private format predicate lives only in the internal protocol.
`resource.c` / `wined3d_private.h` and the private
`wined3d_device_ciuki_accounting` export admit logical GPU resource
reservations and actual padded sysmem allocations against the authored
budget. Failed allocations return their reservations; destruction returns
outstanding payload charges. The device callback is installed before its
first resource. Public CPU buffers and transient download staging share
that admission counter. These are payload/storage reservations, not a
measurement of every driver or allocator metadata byte; DRM still admits
physical GPU allocations. No memory limit or hardware reservation changed.

The table also binds the private textures of an authored two-buffer chain
to the existing drawable, exchanges their backing through Wine's texture
rename operation, and presents the selected plane. Rejected presents reverse
the exchange. Eligible public window Blts use the existing full-client GPU
window present. Public identities, metadata and display ownership stay with
the authored objects. Window-target teardown retains the existing upstream
content-preservation readback, measured separately from frame costs.

See design section 19.10 and the continuation report for source comparison,
native-host admission/failure/concurrency and presentation evidence.
`runtime_qualified` remains false; host tests and reproducible PE builds are
separate from the lead's external sanitizer/loader and exact-image gates.

### fx-integfix11: bound rasterizer and depth/stencil states released (2026-11-29)

`wined3d/stateblock.c` `state_unbind_resources()` now releases the context
state's rasterizer and depth/stencil states, as it already released the blend
state. `wined3d_device_context_set_rasterizer_state()` and
`set_depth_stencil_state()` take a reference for the context state exactly as
`set_blend_state()` does
([wine-9.0 device.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/device.c)),
but `state_unbind_resources()` released only the blend state
([wine-9.0 stateblock.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/stateblock.c);
unchanged in wine-10.0 and on master as of 2026-11-29). `uninit_3d()` and a
resetting `wined3d_device_reset()` then drop the device's state caches while
the bound objects keep one reference, so every device teardown leaked the
states created by `wined3d_device_apply_stateblock()` (LeakSanitizer on the
fx-d3dquery public bridge/presentation host tests: 1080 bytes in 10
allocations; the fx-d3dquery round 2 lane could not run LeakSanitizer). The
release order matches the blend state's on both paths. No upstream commit.

Patch `a81da83c42f53e912e9d87d12e0f7c54735994669796ff13bc2ad855d3a9610c` ->
`d5605199fe1f00096a32d62e8b6bce518d35bb3c00598e9767932235c39df516`;
`wined3d.dll` -> `bc86009f5d5e1737b90c7da97b76b0d6530cce4705c4f768ec5698f4d4a074a3`
(the other three, bases and sizes unchanged; two builds identical, clang 23.1.5).
The recorded `wined3d.dll` before this change
(`6e1e2beb7a0981af1186498d554cf737b97a26028aee340d926bb8f210414ef2`) was no
longer reproduced by the requalified 23.1.5 toolchain (`03dc5516...` from the
unchanged patch).
## fx-i740 round 8 changes (2026-11-29): leaks the sanitized D3D tier reports

The host harness's AddressSanitizer tier (`tests/host/win32/d3d9/build.py
--sanitize`, LeakSanitizer on) reported the same leaks on every family
(D3D7 1512 B / 14 allocations, D3D8 856 B / 8, D3D9 1208 B / 15). All three
are in upstream Wine 9.0 and still in Wine master (checked against
`gitlab.winehq.org/wine/wine` `master` on 2026-11-29, commit
`6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987`, "Release 11.23.": `wined3d/stateblock.c`
`state_unbind_resources`, `d3d9/device.c` `d3d9_device_reset`,
`d3d8/device.c` `d3d8_device_Reset`), so there is no upstream commit to
backport; the same zero-fuzz patch fixes them:

- `wined3d/stateblock.c` `state_unbind_resources()`: drop the context
  state's references to the bound rasterizer and depth/stencil states, as
  it does for the blend state. `wined3d_device_context_set_rasterizer_state`
  and `_set_depth_stencil_state` take a reference on the bound object; the
  device caches (`device_free_rasterizer_state`,
  `device_free_depth_stencil_state`) drop only their own, so the bound pair
  leaked at every Reset and device teardown (`wined3d_depth_stencil_state_create`,
  `wined3d_rasterizer_state_create`: 120 + 96 B per device).
- `d3d9/device.c` `d3d9_device_get_swapchains()`: `d3d9_device_reset()`
  calls it before and after `wined3d_device_reset()`; it overwrote the
  array without freeing it (one array per Reset). The new array now
  replaces the previous one (kept if the allocation fails), and the
  explicit `free()` after the reset is gone.
- `d3d9/surface.c`, `d3d8/surface.c`: a Reset wraps each back buffer and
  the auto depth/stencil buffer in a new surface, but
  `wined3d_swapchain_resize_buffers()` keeps those textures when the size,
  format and multisampling are unchanged, so the previous surface stopped
  being the sub-resource parent and nothing freed it (104 B per surface).
  `d3dN_surface_create()` frees a previous parent that has no reference, no
  container texture and no render target view (a 2D sub-resource parent is
  always a surface: the device parent leaves it NULL); a referenced one
  (Direct3D 9Ex keeps back buffers a program holds across ResetEx, with the
  device as container) is freed by `d3dN_surface_Release()` at its last
  reference, unless a render target view another owner holds can still call
  back into it (then it stays allocated, as before).

Regression: `tests/host/win32/d3d9/backport.c` `r8_reset_surfaces`
(`--backport`, D3D8 and D3D9): same-mode Resets with the back buffer and
depth surface taken and released each time; D3D9Ex: a back buffer held
across ResetEx stays usable (GetDesc, GetContainer gives the device) and is
released last. The `--sanitize` tier checks the frees and every later use.
Each fix was reverted alone and the leak came back (report
`build/codex/i740-report.md`, round 8).

Patch `4a6ebb2188791709f30637d18c91a4de1765de8ef62ffcd0694b4ee2361f60bc` ->
`026fd3063dc7cfb7fa63b02eb399db729c4c3cc5073e122ad8471bad2d57d334` (the
committed record `config/wine9-d3d.json` was already stale since fx-i740
round 6; the PE rebuild and requalification are the lead's).

## fx-gpumerge round 4 (2026-11-30): the patch after the merge of fx-i740

The installed line (fx-d3dquery's private resource protocol, fx-gpuhist) and
the fx-i740 lane (rounds 6-8: `CARD_INTEL_I740`/`DRIVER_INTEL_I740`, the
sanitized-tier leak fixes above) both changed `ciuki-platform.patch`. It was
not merged as text: each side's patch was applied with zero fuzz to the
pristine Wine 9.0 files (the vendored bytes, plus `libs/musl/Makefile.in`,
`libs/vkd3d/Makefile.in` and `libs/vkd3d/libs/vkd3d-shader/hlsl_constant_ops.c`
from the pinned archive), the patched files were merged three ways against the
common ancestor's patched tree (only `dlls/wined3d/wined3d_private.h` was
changed by both sides; it merged without conflict), and the patch was rebuilt:
each file's section is the side's own section where the merged file equals
that side's, and `wined3d_private.h`'s section is regenerated with
`diff -u` (empty context lines without the trailing space, as before). The
result applies to the pristine files with `patch --batch --fuzz=0 -p1` and
reproduces the merged tree exactly. Patch SHA-256 `9d007e1c…aa19c`
(`9d007e1c6b1e530d481c01e2868be2480a1226b190897a47d82c9b24681aa19c`);
`config/wine9-d3d.json` still pins the installed line's
`a81da83c…3610c` until the four PEs are rebuilt twice and recorded
(`scripts/win32/wine9_d3d.py --record`), which is the lead's step.

## fx-d3d89 changes (2026-12-08): blend caps the family's blender keeps in hardware; the output mode list freed

Changes to upstream, numbered **fx-d3d89 W1-W4** (`dlls/wined3d/wined3d_gl.h`,
`adapter_gl.c`, `device.c`, `directx.c`). W1-W3 each remove Direct3D blend
capabilities that the GL either refuses or runs in software on the family, and
make `ValidateDevice` (`wined3d_device_validate_device()`, fixed-function GL
pipeline, blending on) return `WINED3DERR_CONFLICTINGRENDERSTATE` for them.
Direct3D 7 gets the same caps through `ddraw`.

- **W1, `GL_NV_blend_square`.** WineD3D tracks the extension
  (`NV_BLEND_SQUARE` in the extension enum and map) and treats it as core
  from OpenGL 1.4 (the core-extension table, as `EXT_BLEND_SUBTRACT`).
  Without it `SrcBlendCaps` loses `SRCCOLOR`/`INVSRCCOLOR` and
  `DestBlendCaps` loses `DESTCOLOR`/`INVDESTCOLOR` (the `BOTH*` source
  factors override `DESTBLEND`). OpenGL 1.2 and 1.3 accept these
  same-colour factors only with the extension
  (https://registry.khronos.org/OpenGL/extensions/NV/NV_blend_square.txt:
  "four additional blending factors ... SRC_COLOR and ONE_MINUS_SRC_COLOR for
  source blending factors, and DST_COLOR and ONE_MINUS_DST_COLOR for
  destination blending factors"); OpenGL 1.4 made them core (glspec14.pdf
  appendix G.2 "Blend Squaring"). Mesa 7.11.2 `main/blend.c`
  `legal_src_factor()`/`legal_dst_factor()` (and Mesa 6.5.3's
  `_mesa_BlendFuncSeparateEXT`) refuse them with `GL_INVALID_ENUM` otherwise,
  and the previous factors stay. The classic Mach64, Matrox and Savage drivers
  do not export it (`card_extensions`), nor does tdfx on Voodoo3/Banshee (only
  `napalm_extensions`).
- **W2, two blender limits read from Mesa 7.11.2.** `ciuki_no_alpha_saturate`
  (renderer "UniChrome"): `SrcBlendCaps` loses `SRCALPHASAT`
  (`unichrome/via_state.c` `viaBlendFunc`: `GL_SRC_ALPHA_SATURATE` source is
  `VIA_FALLBACK_BLEND_FUNC`). `ciuki_mga_blend` (renderers "Mesa DRI G200",
  "Mesa DRI G400"): ValidateDevice refuses `SRCALPHASAT` over `ZERO`
  (`mga/mgastate.c` `mgaDDBlendFuncSeparate`: that pair is
  `MGA_FALLBACK_BLEND`); the factor stays, as with any other destination.
- **W3, `BLENDFACTOR` below OpenGL 1.4** (`ciuki_imaging_blend_color`).
  Below 1.4 a classic Mesa driver gets `GL_EXT_blend_color` from Mesa's
  imaging subset (`dri/common/utils.c` `driInitExtensions` ->
  `_mesa_enable_imaging_extensions`) whether or not its blender has a
  constant colour: Mesa 7.11.2 i810 (`i810state.c`), unichrome and radeon
  R100 take the software path for `GL_CONSTANT_*`, and mga, sis, tdfx,
  savage, mach64 and r128 have no case for them (mga maps them to ONE/ZERO).
  Direct3D 9's `BLENDFACTOR`/`INVBLENDFACTOR` are therefore not advertised
  below OpenGL 1.4. This under-reports r200 (OpenGL 1.3, a hardware constant
  colour, `r200_state.c`); the fixture has no r200 family to measure it.

Upstream WineD3D always advertises the same-colour factors
(`directx.c` `wined3d_get_device_caps()`) and `BLENDFACTOR` with
`EXT_blend_color`; Wine 9.0 and Wine master (GitHub mirror
`wine-mirror/wine`, `dlls/wined3d/wined3d_gl.h`, read 2026-12-08) have no
`NV_BLEND_SQUARE`, so there is no upstream commit to backport. fx-d3dsav's
`legacy_savage` and fx-i740's `legacy_i740` restrictions stay.

Regression: `tests/host/win32/d3d9/scene.c` `blend_sweep89()` (D3D8 and
D3D9, every fixture family): every advertised source and destination factor
validates and draws with no GL error, software fallback or rejected packet,
and each source factor over `ZERO` either validates and draws in hardware or
is refused by ValidateDevice; `limited_caps.inc` checks the caps and the
ValidateDevice refusal per family (`D3D_BLEND_SQUARE` in the family boundary).
Before W1 the Mach64 sweep stopped at `SRCBLEND SRCCOLOR` with
`GL_errors=1`; before W2/W3 the Unichrome sweep fell back at `SRCBLEND
SRCALPHASAT` and the i810 one at `SRCBLEND BLENDFACTOR` (software spans).

- **W4, `dlls/wined3d/directx.c` `wined3d_output_cleanup()`** frees
  `output->modes`, the display-mode list `wined3d_output_update_modes()`
  builds with `wined3d_array_reserve()` (GetAdapterModeCount,
  EnumAdapterModes, the closest-mode search). Wine 9.0 and Wine master
  (GitHub mirror, `dlls/wined3d/directx.c`, read 2026-12-08) never free it,
  so every released IDirect3D8/9 (and DirectDraw) object leaked it. Found by
  the ASan tier once the mode-change Reset step (`scene.c` `mode_reset89`)
  enumerated two modes: `Direct leak of 40 byte(s)` from
  `d3d_native_HeapReAlloc` (two 20-byte `struct wined3d_display_mode`),
  Savage and Mach64; with W4 both ASan runs are clean.

The sections of the four files were regenerated with
`diff -u --suppress-blank-empty` against the pristine Wine 9.0 files (the same
command reproduces the previous sections byte for byte); the patch applies to
them with `patch --batch --fuzz=0 -p1` and reproduces the edited tree exactly
(`scripts/win32/wine9_d3d.py` re-prepares and builds the four i686 DLLs from
it, exit 0).
Patch `885c97e9d020fff559cb7ce3628862e2fb074a1c68ad14124014b1ec8da6aea5` ->
`7a8d43dae2c6c9c1a61021acb42343a00f83c7cc13dd8908c725130fe41486a7`;
`config/wine9-d3d.json` still records the previous patch until the four PEs
are rebuilt twice and recorded (`scripts/win32/wine9_d3d.py --record`), which
is the lead's step.

## fx-d3d89 round 2 changes (2026-12-08): the display adapter's identity, the R200 constant colour, the board's driver entry, two-component blit coordinates

Changes to upstream, numbered **fx-d3d89 W5-W8** (`dlls/wined3d/directx.c`,
`adapter_gl.c`, `wined3d_private.h`, `context_gl.c`).

- **W5, the primary adapter is the board the kernel reports.** New
  `wined3d_ciuki_gpu_description()` (`directx.c`) asks opengl32's private
  export `gl_adapter_query` (`sdk/win32/opengl32/adapter.c`), which answers
  from the kernel's display record (`CIUKI_SYS_DISPLAY`/`CIUKI_DISPLAY_QUERY`,
  `struct ciuki_display_info`: PCI vendor, device, class and video memory)
  and the adapter name table generated from the shipped display INFs and the
  PCI ID list (`scripts/win32/adapter_names.py`). The user's
  `VideoPciVendorID`/`VideoPciDeviceID` override still applies first; a card
  WineD3D's table knows keeps its entry (description, driver file, version:
  i740 `Intel740 Win9x PV4.0`/`gfxdrv.drv`, Radeon 8500 1002:514c
  `ATI RADEON 8500 SERIES`/`ati2dvag.dll`); any other card is described as
  reported with `DRIVER_WINE`. The video memory is always the kernel's.
  The GL adapter (`adapter_gl.c` `wined3d_adapter_init_gl_caps`, except the
  3D add-in board's adapter, which keeps `gl_board_query`) and the no-3D
  adapter (`directx.c` `wined3d_adapter_no3d_create`, ordinal 0) use it;
  without an answer Wine's own selection applies. Upstream
  `query_gpu_description()` reads only the user override and
  `WGL_WINE_query_renderer`, which the DRI1 families lack, so
  `wined3d_guess_card()` then `wined3d_gpu_from_feature_level()` substituted
  an NVIDIA card by feature level (round 1 measured "NVIDIA RIVA TNT" 16 MB,
  and a GeForce3 64 MB on G400) for every CiukiOS family; GTA III and
  other titles read `GetAdapterIdentifier` and the available texture memory
  (Microsoft, `IDirect3D8::GetAdapterIdentifier`, `D3DADAPTER_IDENTIFIER8`;
  `IDirect3DDevice8::GetAvailableTextureMem`).
- **W6, W3 refined to a renderer list.** `ciuki_imaging_blend_color` is
  no longer set for renderer `Mesa DRI R200 ` (Mesa 7.11.2
  `radeon_common_context.c` renderer string): the R200 blender has a
  hardware constant colour (`r200_state.c` `blend_factor` ->
  `R200_BLEND_GL_CONST_COLOR`, `r200BlendColor` -> `RB3D_BLENDCOLOR`), so
  Direct3D 9 keeps `D3DPBLENDCAPS_BLENDFACTOR`. R100 (`radeon_state.c`)
  still takes the software path for `GL_CONSTANT_*` and loses it. Measured
  on the new Radeon boundary: R200 `SrcBlendCaps 00003fff`,
  `DestBlendCaps 000023ff`; R100 `00001fff`.
- **W7, the 3D add-in board's driver entry.** The board adapter
  (fx-voodoo12 rounds 3-4) set `DRIVER_UNKNOWN`, which has no
  `driver_version_table` entry, so `wined3d_driver_info_init()` (Wine 9.0
  `directx.c`, `get_driver_version_info` for the OS model then
  `DRIVER_MODEL_GENERIC`) logged `No driver version info found` and refused
  the adapter. It now uses `DRIVER_WINE` (`wined3d.dll`, a
  `DRIVER_MODEL_GENERIC` entry), as W5 does for cards WineD3D does not know.
- **W8, `dlls/wined3d/context_gl.c` `wined3d_context_gl_draw_textured_quad()`**
  sends `glTexCoord2fv` for `GL_TEXTURE_2D` and `GL_TEXTURE_RECTANGLE_ARB`
  sources (cube faces keep `glTexCoord3fv`). `TexCoord2` sets r = 0 and
  q = 1 (OpenGL 1.2.1 specification, section 2.7), these targets ignore r and
  the blit loads an identity texture matrix, so the result is unchanged.
  With three components Mesa 7.11.2's Rage 128 and SiS drivers take their
  projective-texture software fallback for every such blit
  (`r128_tris.c` 651-664 `R128_FALLBACK_PROJTEX`, `sis_tris.c` 903-917
  `SIS_FALLBACK_TEXTURE`: texcoord attribute size > 2). Found by the D3D7
  windowed render-target switch on r128 (`fallback_mask 0x200`) and SiS
  (`fallback_mask 1`).

Regression: `tests/host/win32/d3d9/scene.c` checks `GetAdapterIdentifier`
(D3D8/D3D9: vendor, device, description, driver file, at least one display
query) and `GetAvailableTextureMem` against the board's video memory, and
D3D7 `IDirectDraw7_GetDeviceIdentifier`/`GetAvailableVidMem`, on every
fixture family (`mesa_common.inc` `gl_host_display_query`); `limited_caps.inc`
checks `BLENDFACTOR` per family (`D3D_BLEND_FACTOR`); the new
`mesa_radeon_boundary.c` runs R100 and R200 through the production Radeon
owner; `test_d3dsav.py` runs the D3D7 windowed classes on r128, SiS, Radeon
and R200 with no software fallback.

The sections of the four files were regenerated with
`diff -u --suppress-blank-empty` against the pristine Wine 9.0 files; every
vendored section applies with `patch --batch --fuzz=0 -p1` and reproduces the
edited tree exactly. Patch
`7a8d43dae2c6c9c1a61021acb42343a00f83c7cc13dd8908c725130fe41486a7` ->
`12b25552e4b4c1c9231a2ab4ddcab9c984317227efde2b13f20f51f3faecd513`;
`config/wine9-d3d.json` is re-recorded by the lead
(`scripts/win32/wine9_d3d.py --record`).

## fx-d3d89 round 3 changes (2026-12-08): Flip without a selected plane, targets above the GL texture limit, the drawable at the screen's depth

Changes to upstream, numbered **fx-d3d89 W9-W11** (`dlls/ddraw/surface.c`,
`dlls/wined3d/wined3d_private.h`, `context_gl.c`, `texture.c`, `surface.c`).

- **W9, a Direct3D 7 full-screen `Flip` without a selected plane is Wine's
  copy.** `ddraw_surface_update_frontbuffer()` (`dlls/ddraw/surface.c`) has
  a CiukiOS branch for a flip chain whose swapchain is not bound to the
  drawable (`ciuki_drawable`, fx-d3dsav round 4): the new front is copied
  whole into the swapchain's back buffer (`wined3d_device_context_blt`,
  point filter) and `wined3d_swapchain_present()` shows it, as upstream
  ddraw does for every flip (Wine 9.0 `surface.c`
  `ddraw_surface_update_frontbuffer`: no page flipping, the textures are
  renamed and the front is blitted). Before, such a chain returned
  `DDERR_UNSUPPORTED`. The bound chain keeps the selected-plane present
  (opengl32 `gl_present_source`), which opengl32 now offers only on a family
  that presents a selected plane (`CIUKI_DRM_INFO_PRESENT_PLANE`, abi.h;
  Rage 128, SiS, Mach64, Radeon and tdfx do not). The present result follows
  the platform patch's synchronous `present_result`: a lost lease answers
  `DDERR_SURFACELOST` and marks the device not restored. The swap interval
  is the flip's (`DDFLIP_NOVSYNC` 0). The first such flip records the
  diagnostic `direct3d:flip-blit`. Cost (measured on the host boundaries): the
  blit reads the front back from the attachment it was rendered to
  (ORM_BACKBUFFER, `glCopyTexSubImage2D` in the DRI1 drivers' software
  path): 921,600 bytes read and 921,600 written per 320x240x32 Flip on
  Rage 128.
- **W10, a window target or flip plane above the GL texture limit never gets
  a GL texture** (`wined3d_private.h`, `context_gl.c`, `texture.c`,
  `surface.c`). Trigger: the Direct3D 7 windowed render-target switch on
  Voodoo3. Mesa 7.11.2 tdfx reports `GL_MAX_TEXTURE_SIZE` 256 (the Glide 3
  h5 limit for every chip but Napalm, `diget.c` `GR_MAX_TEXTURE_SIZE`) and
  has no NPOT textures, so the framework's 320x240 target is 512x256.
  `wined3d_texture_init()` refuses a shader resource above the limit
  (upstream since 604caf0caae8, Wine 1.1.41, "Remove oversize texture
  support"; a bind-flag test since 14434751dd85; Wine 9.0 `texture.c`
  3868), and `ddraw_texture_init()` retries without
  `WINED3D_BIND_SHADER_RESOURCE`, so the render-target-only surface exists.
  Upstream's own backbuffer-mode switch then fails: it loads the left
  target into a texture (`glTexImage2D` `GL_INVALID_VALUE`). Upstream never
  fixed this; it declared `ORM_BACKBUFFER` unsupported (0f8b0d9d0afd) and
  removed it (d2f13e5d8c0c). The change:
  - `wined3d_texture_ciuki_exceeds_texture_size()` is
    `wined3d_texture_init()`'s size test (pow2 extents), against the limit
    of the device's GL context: `GL_MAX_TEXTURE_SIZE` read in
    `wined3d_context_gl_init()` (`wined3d_device.ciuki_gl_texture_size`),
    or `d3d_info.limits.texture_size` before the first context. The adapter's
    limit is that of the context adapter creation used, and a DRI1 driver
    derives it from that context's texture heaps (Mesa 7.11.2
    `savage_xmesa.c` 428, `driCalculateMaxTextureLevels`): on Savage it is
    512, while a 640x480 device's own context takes 1024. Upstream gives the
    1024x512 flip chain a GL texture there, which that context accepts, so
    only a texture above the context's own limit (the one that fails with
    `GL_INVALID_VALUE`) takes this route. Found by
    `tests.host.win32.d3d9.test_provider` (Savage 32 bpp,
    `--public-present --mode=640x480`); with the adapter's limit the frame
    drew without its texture.
  - `save_window_target()` and `wined3d_context_gl_setup_target()` read such
    a target only into its map binding (the upstream onscreen read,
    `texture2d_read_from_framebuffer()`); the drawable is invalidated only
    once that read succeeded.
  - `wined3d_texture_load_drawable()` writes the map binding of any such
    texture back with `glDrawPixels` and `glPixelZoom(1, -1)`
    (`wined3d_texture_gl_ciuki_draw_pixels()`), as WineD3D did up to
    Wine 1.7.0 (`surface.c` `flush_to_framebuffer_drawpixels()`, removed by
    ac54753e7c9f in favour of the texture route these textures cannot take).
    The raster position is set at the blit projection's origin and moved
    with `glBitmap(0, 0, ...)`. After a write into the swapchain's front
    buffer the context flushes (`glFlush`), as upstream's front-buffer
    writes do, so a windowed present shows it.
  - `ffp_blit_supported()` refuses such a source (it has no texture), so the
    CPU blitter takes the blit through the map binding; the CPU blitter's
    upload into such a destination (`texture2d_blt` upload path) is skipped
    for the same reason.
  - `blitter_use_cpu_clear()` keeps the next clear of such a target on the
    GPU while only its map binding is current.
  - The upstream sliding-window oversize support (cfcdb6515b50, removed by
    604caf0caae8 and 65797d7f75f6) is not restored. Every texture within the
    limit, offscreen textures above it and shader resources above it are
    unchanged.
  Cost on Voodoo3 (`tdfx_drawpixels_R8G8B8A8` takes only 32-bpp BGRA, so the
  write is `_swrast_DrawPixels` through Glide's LFB): measured on the host
  boundary, about 37 MB of attachment transfers per 320x240x16 `Flip` of an
  unbound chain (W9 plus W10), 629 MB over the scene's 18 flips.
- **W11, the drawable at the screen's depth.** `context_choose_pixel_format()`
  (`context_gl.c`) admits every candidate of the adapter's list again
  through opengl32's private export `gl_screen_format` (the family's
  `gl_caps_format` at the screen's current colour depth); its fallback
  `ChoosePixelFormat` result takes the same test (the board adapter keeps
  `gl_caps_format_board`). WineD3D reads its list once, at adapter creation
  on the desktop (`wined3d_adapter_init_fb_cfgs`), and a full-screen device
  sets its mode afterwards (`wined3d_swapchain_init`). On X11 the screen's
  depth never changes; on CiukiOS (as on Windows 98) a mode change changes
  it, and no family's DRM OPEN compares the drawable's depth with the
  lease's mode, so a 16 bpp game could get a 32-bit drawable (the tdfx
  present refuses it with -13; Rage 128 and Mach64 quarantine the service).

Regression: `tests/host/win32/d3d9/scene.c` runs every Direct3D 7 `Flip`
through `flip_scoped()`, which counts the attachment bytes of a W9 copy;
the boundaries of the five families without a selected plane
(`D3D_SELECTED_PLANES 0`) expect the `direct3d:flip-blit` record and no
selected presents. The windowed Direct3D 7 scene on the tdfx boundary
(`--driver tdfx --version 7 --windowed`) covers W10.
`mesa_common.inc` `capability_guard` checks `gl_screen_format` against
`gl_caps_format` and the screen depth on every family (W11); the VSA-100
boundary at 16 bpp (`--driver vsa100 --color 16`) passes Direct3D 8 and 9.

The five files' sections were regenerated with `diff -u --suppress-blank-empty`
against the pristine Wine 9.0 files; applied to a pristine copy with
`patch --batch --fuzz=0 -p1`, every vendored section reproduces the edited
tree exactly (52 files; the three sections for files outside the vendored
subset are unchanged). Patch
`12b25552e4b4c1c9231a2ab4ddcab9c984317227efde2b13f20f51f3faecd513` ->
`ed159c327317604f10cf799905ebd4087a62a17a996cc813b2a3284eb7ad3823`.

Recorded: `scripts/win32/wine9_d3d.py` prepared and built the four PEs twice
from the archive (outputs `build/win32/d3d9` and `build/win32/d3d9-run2`).
The stripped PEs were byte-identical between the runs. The static archives in
`symbol_audit` were not, because clang stamps each COFF object's
`TimeDateStamp` with the build time on the `i686-windows` target; the link
uses `-Wl,-timestamp:0`, and the record covers only the PEs. `--record` then
wrote `config/wine9-d3d.json`: patch `ed159c32…`, recipe `7e478793…`,
`wined3d.dll` `ccb1d90b…`, `ddraw.dll` `9bf64c9b…`; `d3d8.dll` and
`d3d9.dll` are unchanged. `runtime_qualified` stays false.

## fx-triwin32 changes (2026-12-17): the private root without 3D, refused adapters released

- `dlls/ddraw/ddraw.c` `ciuki_provider_open`: a private root whose adapter
  has no 3D support (`DDRAW_NO3D`) is released and refused with
  DDERR_UNSUPPORTED. Wine's `d3d7_EnumDevices` still listed three devices on
  it, so the authored bridge never took its no-HAL path.
- `dlls/wined3d/adapter_gl.c` `wined3d_adapter_gl_create`, `directx.c`
  `wined3d_adapter_init`: an adapter refused after `wined3d_adapter_init`
  releases its output and mode lists. Upstream freed only the adapter. A
  failed `wined3d_adapter_init` clears the lists it has already released.

Regression: `tests/host/win32/d3d9/test_provider.py`
`test_public_no_hal_provider_falls_back_without_enumerating_devices`, under
the undefined-behaviour and the address and leak sanitizers.

The two wined3d sections were regenerated with
`diff -U3 --suppress-blank-empty` against the pristine files and apply with
zero fuzz. Patch
`ed159c327317604f10cf799905ebd4087a62a17a996cc813b2a3284eb7ad3823` ->
`a2a7bd764d930b7988a91de3d9c4733de4facfecadb08c2d3c413ec4d6e5b604`. Two fresh
builds gave identical PEs; `config/wine9-d3d.json` records `wined3d.dll`
`6651d1fe…` and `ddraw.dll` `fb3fee2f…`. `d3d8.dll` and `d3d9.dll` are
unchanged. `runtime_qualified` stays false.

### fx-triwin32 round 2: the refusal is remembered; 2D residency after it

The patch above is unchanged; the authored side (`sdk/win32/ddraw`) changed.

- `provider.c` `dd_provider_open`: a refusal (`ciuki_provider_open` returning
  DDERR_UNSUPPORTED, or no valid provider table) is stored on the `dd_device`
  with the display snapshot (window, cooperative flags, mode, mode-set
  generation, lease generation, token and state) and the driver GUID it was
  made for. Until one of them changes, every later Direct3D call (EnumDevices,
  FindDevice, CreateDevice, EnumZBufferFormats, a surface's device QI, ...)
  returns DDERR_UNSUPPORTED to its authored no-HAL fallback before the
  resident readback, without a new GL adapter attempt (capability context,
  hidden window), no-3D wined3d, `ddraw_init` and device. A mode set,
  cooperative-level change or `Initialize` with another driver asks again.
  Only the refusal is remembered; a busy, lost or out-of-memory open is
  retried. Before round 1 the no-3D root was opened once and kept.
- 2D residency stays available after a refused root. The refusal leaves
  `provider_ops` unset, and `resident.c` `dd_resident_ensure` gives lease
  storage only while `provider_ops` is NULL. Before round 1 the first
  Direct3D call on a display without 3D opened the no-3D root, which turned
  resident 2D storage off for the rest of the process; now the resident
  surfaces handed over at the refusal can become resident again at their next
  2D operation. The handoff itself (`dd_resident_read`, then
  `dd_resident_forget`) runs once per refused snapshot.

Regression: `test_public_no_hal_provider_falls_back_without_enumerating_devices`
counts provider OPENs and resident READs through EnumDevices, CreateDevice,
EnumZBufferFormats and EnumDevices on one snapshot (one open, one readback,
the surface re-marked resident in between stays resident), then a
cooperative-level change (a second open and readback, then none). With the
stored refusal disabled the same sequence made four opens and two readbacks.

## fx-gtad3d round 2 changes (2026-12-18): the answers of IDirect3D8 and IDirect3D9 recorded

- `dlls/d3d8/directx.c`, `dlls/d3d9/directx.c`: `d3d8_ciuki_query` and
  `d3d9_ciuki_query` send one `d3d-query` diagnostic
  (`w32_diag("d3d-query", "d3dN.dll", "API:ADAPTER:A0:A1:A2:RESULT:V0:V1:V2:V3")`,
  lower-case hexadecimal) for each distinct answer of the IDirect3D8/9
  adapter queries a program asks: `GetAdapterCount`,
  `GetAdapterIdentifier`, `GetAdapterModeCount`, `EnumAdapterModes`,
  `GetAdapterDisplayMode`, `CheckDeviceType`, `CheckDeviceFormat`,
  `CheckDeviceMultiSampleType`, `CheckDepthStencilMatch`, `GetDeviceCaps`
  and `CreateDevice`. Wrappers `d3dN_ciuki_<method>` call the original
  method and take its place in the vtable; nothing the program sees
  changes.
- Recorded values are numbers only: no string of the adapter
  identifier. `GetAdapterIdentifier` gives `VendorId<<16|DeviceId`,
  `SubSysId` and the two halves of `DriverVersion`. `GetDeviceCaps` gives
  `DevCaps`, `Caps2`, `MaxTextureWidth<<16|MaxTextureHeight` and the
  vertex and pixel shader versions. `CreateDevice` gives the back buffer's
  width, height, `Windowed<<16|SwapEffect` and the automatic depth format.
- The records are deduplicated by an FNV-1a hash of the method name and
  the nine numbers, with at most 96 per module and process. The kernel
  bounds them again, at 128 records per process
  (`src/kernel/proc/win32/diagnostics.c`, event `d3d-query`).
- The IDirect3D9Ex-only methods are not wrapped.

Why: on the T23 trial of boot 187, GTA III released a Direct3D 8 object that
had its HAL and exited without a record of what the object answered
(review `build/codex/evidence/gtad3d-review-r1.md` finding 3). Regression:
`tests/host/win32/d3d9/platform.c` (`--gl-refused`: the NO3D answers,
deduplicated across two objects) and `scene.c` (`--caps-mode-change`: the
HAL caps and `CreateDevice` at 640x480 for Direct3D 8 and 9).

The two sections were regenerated with `diff -u --suppress-blank-empty`
against the pristine files. Applied to a pristine copy with
`patch --batch --fuzz=0 -p1`, they reproduce the edited tree exactly. Patch
`a2a7bd764d930b7988a91de3d9c4733de4facfecadb08c2d3c413ec4d6e5b604` ->
`ecef0fc44d0abbc4ca7a3db31720c4faf79de603286c75a1e50c57882e3c9244`.

Two fresh builds (`scripts/win32/wine9_d3d.py --output` to two separate
directories, 44 s each) gave byte-identical PEs. `--record` wrote
`config/wine9-d3d.json`:

- recipe `3234b0b6…`;
- `d3d8.dll` `41b88ff0…`, whose `size_of_image` grew from 0x20000 to
  0x22000;
- `d3d9.dll` `83bbe913…`, rebased from 0x75260000 to 0x75270000;
- `ddraw.dll` `5179e71d…`, rebased from 0x75290000 to 0x752a0000; its
  source is unchanged;
- `wined3d.dll` unchanged, `6651d1fe…`.

`runtime_qualified` stays false.

## fx-gtad3d round 3 changes (2026-12-18): the d3d-query budget stops at its caps and keeps room for deciding answers

- `dlls/d3d8/directx.c`, `dlls/d3d9/directx.c`: the records of
  `d3dN_ciuki_query` are claimed by `d3dN_ciuki_claim`, a
  compare-exchange loop that never moves the counter past its cap. The
  round 2 `InterlockedIncrement` kept counting past 96 (review r2 finding 1).
- After the first 96 records of a module, `D3DN_CIUKI_DECIDING` (16) more
  are kept only for the answers that decide a program's path:
  `GetDeviceCaps`, `CreateDevice`, any failed `HRESULT`, and a
  `GetAdapterCount` or `GetAdapterModeCount` of 0 (review r2 finding 3). A
  long enumeration of modes or formats no longer hides why a program left
  Direct3D. Deduplication covers both tables.
- ntdll's `w32_diag` is looked up once, by `d3dN_init`, before it takes
  `wined3d_mutex_lock`, and kept in `d3dN_ciuki_diag`. Neither a query
  wrapper nor `d3dN_ciuki_record` calls `GetModuleHandleA` or
  `GetProcAddress` any longer (review r2 finding 1). The kernel keeps 16
  deciding records too, after its 128
  (`src/kernel/proc/win32/diagnostics.c`, `d3d_query_reserved`).

Regression: `tests/host/win32/d3d9/platform.c` (`--gl-refused`).
`GetAdapterIdentifier` is called with 200 distinct flag values; the module
must stop at exactly 96 records. Then `GetDeviceCaps`, `CreateDevice` and 30
failed `CheckDeviceType` calls must add exactly 16, and a later deciding
answer must add none. This holds for both d3d8 and d3d9. On the round 2
patch, the case stops at `*count==97`: the deciding `GetDeviceCaps` was
dropped.

The two sections were regenerated with `diff -u --suppress-blank-empty`.
Applied with `patch --batch --fuzz=0 -p1` to a pristine copy, the whole patch
reproduces the edited `dlls/` and `include/` exactly. Patch
`ecef0fc44d0abbc4ca7a3db31720c4faf79de603286c75a1e50c57882e3c9244` ->
`cf02f0192d26fb6c53b1baa5ea6a11789cabf22c4ee354efaa985ea5cb125b4a`.

Two fresh builds (`scripts/win32/wine9_d3d.py --output` to two separate
directories, 43 s each) gave byte-identical PEs. `--record` wrote
`config/wine9-d3d.json`:

- recipe `55c375a5…`;
- `d3d8.dll` `8beed3ba…`;
- `d3d9.dll` `7fb17065…`.

Sizes and bases are unchanged. `ddraw.dll` (`5179e71d…`) and `wined3d.dll`
(`6651d1fe…`) are unchanged. `runtime_qualified` stays false.

## fx-d3dbeta changes (2026-12-19): constant colour on NV1x/NV2x and Intel gen2, defined ARB vertex-program results on Mesa, one capability probe per display generation

Changes to upstream, numbered **fx-d3dbeta W12-W14** (`dlls/wined3d/adapter_gl.c`,
`arb_program_shader.c`, `utils.c`, `wined3d_gl.h`).

- **W12, the other classic renderers with a hardware constant colour.** W3
  hides `D3DPBLENDCAPS_BLENDFACTOR` below OpenGL 1.4 because Mesa's imaging
  subset exports `GL_EXT_blend_color` whether or not the blender has a
  constant colour; W6 exempted R200. New `ciuki_hardware_blend_color()`
  (`adapter_gl.c`) exempts the renderers whose Mesa 7.11.2 drivers emit a
  hardware constant colour and map `GL_CONSTANT_*` to hardware factors:
  nouveau NV1x/NV2x, renderer `Mesa DRI nv%02X` (`nouveau_driver.c`
  `nouveau_get_string`; `nv10_state_raster.c` `nv10_emit_blend_color`, also
  used by `nv20_context.c`; `nouveau_gldefs.h` `nvgl_blend_func`), not NV04/NV05
  (`nv04_state_raster.c` `get_blend_func` has no constant factors); and Intel
  gen2, the i830 context of the i915 driver (`intel_context.c`
  `intelGetString`: `830M`, `845G`, `852GM/855GM`, `865G`, and the 854 as
  `Unknown Intel Chipset`; `i830_state.c` `i830BlendColor` ->
  `_3DSTATE_CONST_BLEND_COLOR_CMD`; `intel_state.c`
  `intel_translate_blend_factor` -> `BLENDFACT_CONST_COLOR`). Gen3 and later
  report OpenGL 1.4 or above, outside W3. These families get a WineD3D HAL
  with fx-drmrender (`docs/design/wine9-direct3d-port.md`, "Families without
  a WineD3D HAL"); `tests/host/win32/d3d9/test_blend_renderers.py` checks the
  classification on the production function.
- **W13, defined ARB vertex-program results on Mesa.** `GL_ARB_vertex_program`
  leaves result registers a program does not write undefined (issue 16:
  "it was decided to leave these values uninitalized"); `GL_NV_vertex_program`
  defines them as (0,0,0,1), and Wine's ARB backend skips its output
  initialisation when `GL_NV_vertex_program` is exported. Mesa 7.11.2's
  software vertex programs (`tnl/t_vb_program.c` `init_machine`) set the
  NV defaults for NV programs only, while the classic drivers export both
  extensions (mga: driconf `arb_vertex_program`, `nv_vertex_program`). On
  the G400 a vs_1_1 that wrote `oT0.xy` gave q = 0, NaN texture coordinates
  and a kernel refusal of the vertex buffer. New `gl_info` flag
  `ciuki_arb_results_undefined` (`wined3d_gl.h`), set when `GL_VERSION`
  names Mesa (`adapter_gl.c`). With it the ARB backend
  (`arb_program_shader.c` `need_helper_const`, `shader_arb_generate_vshader`)
  initialises the secondary colour (upstream's non-NV path), the primary
  colour to 1.0 and every texture coordinate the shader does not write
  completely to (0,0,0,1). Direct3D draws an unwritten `oD0` as 1.0 and
  unwritten texture coordinate components as 0.0 (Wine 9
  `dlls/d3d9/tests/visual.c` `test_uninitialized_varyings`: 0xffffffff for a
  vs_1_1 that writes `oPos` only, 0xff7fffff after `mov oD0.x, 0.5`; Wine's
  GLSL backend writes `vec4(1.0)` there, `glsl_shader.c`). q is 1.0 because
  the GL fixed-function lookup divides by q (OpenGL 1.2.1 section 3.8) and a
  Direct3D lookup without `D3DTTFF_PROJECTED` does not.

The clipped vertex-shader draw on the G400 also needed a Mesa core change
(`sdk/mesa/patches/0004-tnl_dd-fake-projective-texture-clip-interpolation.patch`,
`third_party/mesa-7.11.2/CORE-PATCHES.md`): the fake projective-texture
interpolation of the drivers without projective vertices (mga, i810)
recovered the q of a clipped end point from a w that `emit()` never wrote.

Regression: `tests/host/win32/d3d9` `--driver mga` and `--driver r200`
(`scene.c` `vshader89`: a vs_1_1 quad under Direct3D 8 and 9, clipped by
WineD3D's half-pixel position fixup; before W13 and the Mesa change it
stopped with `drmMgaSetFence: -22`).

The three sections were regenerated with `diff -u --suppress-blank-empty`;
every other section is byte-identical. Applied with `patch --batch --fuzz=0
-p1` to a pristine copy, the whole patch reproduces the prepared `dlls/` and
`include/` exactly. Patch
`cf02f0192d26fb6c53b1baa5ea6a11789cabf22c4ee354efaa985ea5cb125b4a` ->
`045eb8eaeb378ac19d92611f2173b67c7db5d8271598c8271faf4fc67036435c`.

Two fresh builds (`scripts/win32/wine9_d3d.py --output` to two separate
directories) gave byte-identical PEs. `--record` wrote
`config/wine9-d3d.json`: recipe `9a41237a…`; `wined3d.dll` `df1e518d…`.
Sizes and bases are unchanged; `d3d8.dll` (`8beed3ba…`), `d3d9.dll`
(`7fb17065…`) and `ddraw.dll` (`5179e71d…`) are unchanged.
`runtime_qualified` stays false.

- **W14, one GL capability probe per process and display generation** (lead
  decision 2 of 2026-12-19, `docs/design/wine9-direct3d-port.md`, "Probe
  cost"). Since fx-drmrender a capability context of a render-node family
  opens a kernel render client, and on i915 or radeon without a KMS
  provider and on vmwgfx that open loads and unloads the family's Linux
  module. Upstream `wined3d_adapter_gl_create` builds a new adapter, with its
  own capability context (`wined3d_caps_gl_ctx_create`), for every wined3d
  object: every `Direct3DCreate8`/`Direct3DCreate9` (`d3d8`/`d3d9`
  `directx.c`), `DirectDrawCreate`/`DirectDrawCreateEx` (`ddraw.c`
  `ddraw_init`) and `DirectDrawEnumerate` (`main.c`). On Windows the runtimes
  take the HAL capabilities the display driver reported:
  `DrvGetDirectDrawInfo` "returns the capabilities of the graphics hardware"
  in `DD_HALINFO`, which "describes the capabilities of the hardware and
  driver", with `ddCaps` and `lpD3DGlobalDriverData`, "the 3D capabilities
  of the driver and its device" (Microsoft Learn,
  https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-drvgetdirectdrawinfo
  and https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_halinfo).
  No rendering context is created to answer. No Microsoft Learn page found
  on 2026-12-19 states when the driver is asked again; the answer here is
  kept per display mode and display generation. `wined3d_adapter_gl_create` now
  keeps, for ordinal 0, the answer of a successful probe: a copy of the
  adapter as `wined3d_adapter_gl_init` left it (`gl_info`, `d3d_info`,
  `driver_info`, UUIDs, pipes and backends, pixel formats, the CiukiOS gamma
  and window answers) and one format table per front-end creation-flag
  class. The format tables depend on three creation flags
  (`WINED3D_SRGB_READ_WRITE_CONTROL` in `init_format_texture_info`,
  `WINED3D_LEGACY_UNBOUND_RESOURCE_COLOR` in `apply_format_fixups`,
  `WINED3D_NORMALIZED_DEPTH_BIAS` in `init_format_depth_bias_scale`):
  DirectDraw and Direct3D 8 set the second, Direct3D 9 all three. The probe
  that fills the table of its own front end fills the other class's table
  on the same capability context, so a program that uses Direct3D 9 and
  DirectDraw (a video-memory query, a DirectShow window) still probes once.
  The answer is keyed by the display generation (opengl32 private
  `gl_caps_generation`: a read-only DRM QUERY at the current mode,
  `ciuki_drm_info.generation`, the kernel's frame-buffer generation), the
  mode `EnumDisplaySettingsExW` reports and the offscreen rendering mode
  as the probe left it (`wined3d_adapter_init_gl_caps` lowers
  `ORM_FBO` to `ORM_BACKBUFFER` where the GL has no framebuffer objects, and
  the fill offset and the format tables are tested under the lowered mode);
  it is kept only when the generation and mode are the same before and
  after the probe (a mode change during the probe, fx-gtad3d, keeps
  nothing). Each wined3d
  object still gets its own adapter (`wined3d_adapter_init`: its outputs,
  LUID and memory accounting; its own creation flags), copied from the
  answer. A refused capability context is kept as a refusal of the key only
  when opengl32 reports it final (private `gl_caps_probes`: exactly one probe
  during the creation, `CAPS_REFUSED`); a refusal the kernel gave as EBUSY,
  ETIMEDOUT or EAGAIN, or a local allocation or Mesa context failure, is
  asked again as upstream asks. The 3D add-in board's adapter (ordinal 1)
  is not kept. The whole creation of ordinal 0 runs under the wined3d mutex
  (Direct3DCreate8/9 and DirectDrawCreate already hold it;
  DirectDrawEnumerateEx did not). New helper
  `wined3d_adapter_format_table_size` (`utils.c`, `wined3d_gl.h`). Lifetime:
  the kept answer lives as long as `wined3d.dll`; its GL entry points stay
  valid because opengl32 keeps the family module it selected loaded for the
  process (`sdk/win32/opengl32/module.c` `select_dll`).

  Regression: `tests/host/win32/d3d9` `--probe-cost` (`scene.c`
  `probe_cost7`/`probe_cost8`/`probe_cost9`): one probe for two objects of a
  front end, the two other front ends and the authored DirectDraw's
  `GetCaps`; the copied adapter's HAL caps, identifier and 444 (Direct3D 8)
  or 1332 (Direct3D 9) `CheckDeviceFormat` answers, or DirectDraw's caps,
  HAL device description and depth formats, equal the probed adapter's, and
  its device draws and presents; one more probe in a new display
  generation, where the table filled for the other front end equals the
  table of a probe made for this one. The DirectDraw-first sequence probes
  twice per generation (the authored DirectDraw's `GetCaps` before the
  hand-over, then WineD3D), recorded in the test.

  The `adapter_gl.c`, `utils.c` and `wined3d_gl.h` sections were regenerated
  with `diff -u --suppress-blank-empty`; every other section is
  byte-identical. Applied with `patch --batch --fuzz=0 -p1` to a pristine
  copy, the whole patch reproduces the prepared `dlls/` and `include/`
  exactly. Patch `045eb8eaeb378ac19d92611f2173b67c7db5d8271598c8271faf4fc67036435c`
  -> `c5d6ff1905fae66431839b3806889b75b9c72fd81d79a20c6ad6cda02c2c8c77`. Two
  fresh builds gave byte-identical PEs; `--record` wrote
  `config/wine9-d3d.json`: recipe
  `88c18393e0a1b1929490c3cd11fd02873223e3cd2802168018ea9aaf212ff4b8`;
  `wined3d.dll` `1514d03c7ea097f0139015fff3524b80d41819c962901944f0e19b7369cb1a4f`
  (size and base unchanged); `d3d8.dll`, `d3d9.dll` and `ddraw.dll`
  unchanged. `runtime_qualified` stays false.

## fx-gtatexconv changes (2026-12-20): the IDirect3DDevice8 failures recorded

Same zero-fuzz patch; only `d3d8.dll` changes. GTA III's first-run texture
conversion on the T23 (upd14j, boot 197) stopped partway while its
streaming thread kept reading `gta3.img`, and the log had no record of the
device calls that decide whether a RenderWare texture dictionary loads
(managed textures created, written and read back through `LockRect`) or a
frame reaches the screen. `docs/validation/fx-gtatexconv.md`.

- `d3d8/directx.c`: `d3d8_ciuki_device_failure()`, a deciding
  `d3d8_ciuki_query` record (same per-process slots and deduplication:
  one record per distinct call, arguments and result).
- `d3d8/device.c`: the vtable's `TestCooperativeLevel`, `Reset`, `Present`,
  `CreateTexture` and `BeginScene` entries are thin wrappers around the
  upstream methods; a failed HRESULT (or a `TestCooperativeLevel` answer
  other than `D3D_OK`) is recorded with its arguments as numbers
  (`CreateTexture`: width<<16|height, levels, format; values usage, pool,
  device state). Successful calls are not recorded; the upstream methods are
  unchanged.
- `d3d8/texture.c` (new section): a failed `IDirect3DTexture8::LockRect`
  records the level, flags, whether a rectangle was given, and the level's
  format, size, pool and usage (zero for a level that does not exist).
- `d3d8/d3d8_private.h`: the declaration.
- The kernel's `d3d-query` table (`src/kernel/proc/win32/diagnostics.c`)
  names the six calls; each such record is a deciding answer.

Regression: `tests/host/win32/d3d9` `--rwconv` (`rwconv.c`): GTA III's
device and conversion sequence sends no device-failure record; a refused
P8 `CreateTexture` (twice: one record), a lock of a missing level and a
nested `BeginScene` each send one record with their arguments. The
`d3d8/device.c`, `directx.c` and `d3d8_private.h` sections were regenerated
with `diff -u` (blank context lines without their space, as in the rest of
the patch); `texture.c` is new after `surface.c`; every other section is
byte-identical. Applied with `patch --batch --fuzz=0 -p1` to a pristine
copy, the whole patch reproduces the prepared tree (`test_recipe`
`test_prepared_tree_is_exactly_the_archive_plus_documented_patch`). Patch
`c5d6ff1905fae66431839b3806889b75b9c72fd81d79a20c6ad6cda02c2c8c77`
-> `277c10f182366a22f8ff1fd6073eae135f4cb4717669479a85af19591ba7cc53`. Two
builds (the second from a fresh archive extraction and the patch) gave
byte-identical PEs; `--record` wrote `config/wine9-d3d.json`: recipe
`04696d2e13d49a0a8f19b808e59f2d212ba2330edfd55a50d29d5982f6ddd53a`;
`d3d8.dll` `ea953693858a2ee186f135e61fa68e78e1294508e786a67e5cc248dc3efd4718`
(size and base unchanged); `wined3d.dll`, `d3d9.dll` and `ddraw.dll`
unchanged. `runtime_qualified` stays false.

## fx-d3dbeta round 2 (2026-12-20): sampler objects without GL_ARB_shadow

Change to upstream, numbered **fx-d3dbeta W15** (`dlls/wined3d/sampler.c`).

- **W15, a sampler object's depth comparison only with GL_ARB_shadow.**
  `wined3d_sampler_gl_cs_init` set `GL_TEXTURE_COMPARE_FUNC` (and, for a
  comparing sampler, `GL_TEXTURE_COMPARE_MODE`) on every sampler object.
  Those parameters exist with `GL_ARB_shadow` (OpenGL 1.4), and
  `GL_ARB_sampler_objects` does not imply that extension. Mesa 7.11.2's i830
  context (Intel gen2, classic i915) exports sampler objects without
  `GL_ARB_shadow`: `intel_extensions.c` gives `card_extensions` to every
  generation and `i915_extensions`, which add the shadow extensions, only to
  gen3. `samplerobj.c` `set_sampler_compare_mode`/`set_sampler_compare_func`
  then return `INVALID_PNAME`, and the call raises `GL_INVALID_ENUM`. The
  first Direct3D 9 sampler on that family logged `GL_INVALID_ENUM` at
  `sampler.c:122` ("sampler creation"). Both calls are now made only with
  `ARB_SHADOW`. Without it no format has `WINED3D_FORMAT_CAP_SHADOW`
  (`utils.c:3255`), so `desc->compare` is never set. The comparison function
  is then never used, as on the texture path
  (`texture.c` `wined3d_texture_gl_apply_sampler_desc` sets only the mode,
  and only when `compare` changes). Upstream Wine master still sets
  `GL_TEXTURE_COMPARE_FUNC` unguarded (checked on the GitHub mirror of
  `wine-mirror/wine`, `dlls/wined3d/sampler.c`, 2026-12-20).

  Regression: `tests/host/win32/d3d9` `--driver i915gen2` (the classic i915
  driver's i830 context on the Linux v6.1.100 i915 module and the gen2 GPU
  model, `mesa_i915_boundary.c`): Direct3D 9 acceptance with
  `D3D_MESA GL_errors=0`.

  The `dlls/wined3d/sampler.c` section is new, generated with
  `diff -u --suppress-blank-empty`; every other section is byte-identical.
  Applied with `patch --batch --fuzz=0 -p1` to the pristine copies of the
  56 files the patch names, the whole patch reproduces the prepared
  `build/win32/d3d9/source` exactly. Patch
  `c5d6ff1905fae66431839b3806889b75b9c72fd81d79a20c6ad6cda02c2c8c77`
  -> `1a660cf4dda630c48438f247ef5e1ab9726436afdfe3f95f1a9cb225918876d0`. Two
  fresh builds gave byte-identical PEs; `--record` wrote
  `config/wine9-d3d.json`: recipe
  `e093685faab3dfc58f06cf301cd72a5696ae39aa931eb97c5f3fc97b479ad1d8`;
  `wined3d.dll` `46f92c5cb5a38738b79ec8361543237a3dc15da7718791d72cb6622a1d46cd36`
  (size and base unchanged); `d3d8.dll`, `d3d9.dll` and `ddraw.dll`
  unchanged. `runtime_qualified` stays false.

## fx-d3dbeta round 2 (2026-12-20): fixed-function varyings counted on legacy contexts

Change to upstream, numbered **fx-d3dbeta W16** (`dlls/wined3d/glsl_shader.c`).

- **W16, the full fixed-function varying set counts the colours and the
  fog coordinate on a legacy context too.** `shader_glsl_full_ffp_varyings`
  compared `limits.glsl_varyings` with `WINED3D_MAX_FFP_TEXTURES * 4` (32) on
  a legacy context and with `(WINED3D_MAX_FFP_TEXTURES + 2) * 4 + 1` (41) on a
  core one. The legacy-syntax pipeline writes and reads built-in varyings
  (`gl_TexCoord[]`, `gl_FrontColor`/`gl_Color`, `gl_FrontSecondaryColor`/
  `gl_SecondaryColor`, `gl_FogFragCoord`). OpenGL 2.1 section 2.15.3 counts
  "all components of any varying variable written by a vertex shader, or read
  by a fragment shader" against `MAX_VARYING_FLOATS`, and a program over the
  limit "may fail to link". Mesa counts the built-ins (7.11.2
  `src/glsl/linker.cpp` `assign_varying_locations`; 21.3.9
  `src/compiler/glsl/link_varyings.cpp` `var_counts_against_varying_limit`
  excludes only the position, the facing flag and the point coordinate).
  Mesa 7.11.2's i915 context (the E7221, Intel gen3 on the classic driver)
  reports `MAX_VARYING_FLOATS` 32 (`MaxVarying` = `I915_TEX_UNITS`, 8), so
  the legacy test passed and the pipeline wrote all eight texture
  coordinates plus the colours. The link failed with "shader uses too many
  varying components (40 > 32)", and the next draw crashed in Mesa's
  software clip path (`t_vb_vertex.c` with no program). The count is now the
  core one on every context; below it, the pipeline writes only the
  coordinates in use, as upstream does on a core context. A family with
  `MAX_VARYING_FLOATS` 64 (Mesa's default `MAX_VARYING` 16) is unchanged. Upstream
  Wine master keeps the legacy count (checked on the GitHub mirror of
  `wine-mirror/wine`, `dlls/wined3d/glsl_shader.c`, 2026-12-20).

  Regression: `tests/host/win32/d3d9` `--driver i915e7221` (the classic
  i915 driver's gen3 context on the Linux v6.1.100 i915 module and the
  E7221 GPU model, `mesa_i915_boundary.c` with `D3D_I915_GEN3`): Direct3D 8
  and 9 acceptance, including the `ps_1_1` and `ps_2_0` draws, with
  `D3D_MESA GL_errors=0`.

  The `dlls/wined3d/glsl_shader.c` section is new, generated with
  `diff -u --suppress-blank-empty`; every other section is byte-identical.
  Applied with `patch --batch --fuzz=0 -p1` to the pristine copies of the
  57 files the patch names, the whole patch reproduces the prepared
  `build/win32/d3d9/source` exactly. Patch
  `1a660cf4dda630c48438f247ef5e1ab9726436afdfe3f95f1a9cb225918876d0`
  -> `4202f059b42f3a75889da32c1be80c810dbdc65ca67cd23e357124f6c58d774e`. Two
  fresh builds gave byte-identical PEs; `--record` wrote
  `config/wine9-d3d.json`: recipe
  `6c9ebbc6de0031bb7af7a438c4beaa336e0552bc8b8158a2df76ba91ee274c34`;
  `wined3d.dll` `2baf084f07e27cbc3e6c7534dbcf2d1827650768e6275fb5fb1098a0784a747d`
  (size and base unchanged); `d3d8.dll`, `d3d9.dll` and `ddraw.dll`
  unchanged. `runtime_qualified` stays false.

## Merge of fx-gtatexconv and fx-d3dbeta round 2 (2026-12-20)

Both changed the zero-fuzz patch in different files (`d3d8/` and
`wined3d/sampler.c`, `wined3d/glsl_shader.c`); the sections merged without
overlap. Patch `01d2714885811e5197b940f6c8092e1c49a261415449fd8c06c318cdbf55465b`;
recipe `8a0e51c91fa65a267435c59ba31f02a5fa4ea274b3bf56e754edd0c47192c4cb`.
A fresh build gave `d3d8.dll` `ea953693858a2ee186f135e61fa68e78e1294508e786a67e5cc248dc3efd4718`
(as fx-gtatexconv recorded) and `wined3d.dll`
`2baf084f07e27cbc3e6c7534dbcf2d1827650768e6275fb5fb1098a0784a747d` (as fx-d3dbeta
round 2 recorded); `d3d9.dll` and `ddraw.dll` unchanged. `runtime_qualified`
stays false.

## fx-gtamenu2 managed resources and AGP texture memory

Wine 9's d3d8 and d3d9 texture initializers attach WINED3DUSAGE_MANAGED
to both copies of a managed texture. The draw copy has GPU-only access.
Charging it for its entire life caused D3DERR_OUTOFVIDEOMEMORY on the
SuperSavage after about 15 MB, before the driver could page textures.

* `dlls/wined3d/resource.c` clears WINED3DUSAGE_VIDMEM_ACCOUNTING on
  managed resources before storing usage. This covers 2D, cube and volume
  textures and both buffer kinds. The existing CPU-access check already
  exempted the managed buffers. Resize and cleanup see the same flags as
  creation. Default resources keep their checks and adjustments, and
  system allocation failures still propagate. Mesa's DRI texture heaps
  perform residency management (`driAllocateTexture`, `driSwapOutTextureObject`).
* `adapter_gl.c` reads the live client's nonlocal texture capacity from
  the fourth DWORD of opengl32's private `gl_adapter_query` after the
  primary GL context opens. `wined3d_private.h` stores it per device.
  The read-only capability probe has no such grant. Uninitializing 3D
  clears it. The add-in board, CPU path and explicit texture RAM override
  keep their own budgets.
* `ddraw/ddraw.c` selects the private WINED3D_CIUKI_LOCAL_VIDMEM flag
  in `include/wine/wined3d.h`. DirectDraw uses this same balance with a
  local-only physical total. Including AGP gave it more free than total.
  Its separate borrowed-display accounting is unchanged.
* `device.c` uses local VRAM plus that grant less current charges for
  admission and GetAvailableTextureMem, saturating at zero and UINT_MAX.
  The S3 Savage and the Intel740 report their AGP texture heap on DRM
  OPEN, so their D3D8/9 budget is local VRAM plus that heap (the i740
  textures only from AGP); R200 and Intel report none and keep a
  local-only budget. The reported physical VRAM stays local. See the [DX8 SDK and Microsoft
  AGP references](../../docs/validation/fx-gtamenu2.md).

Host checks in `tests/host/win32/d3d9` exercise live managed rasters and
dictionary loading with and without AGP (`test_rwconv.py`), then default
pool exhaustion, managed creation and release (`backport.c`, D3D8/9).
Two clean builds from the zero-fuzz patch produced identical PE hashes.
Patch `2b3d63ec03bf68918a383d157012363b36dfb4dabfdea48ab8852c5bd1cda11b`,
recipe `6ea35e09de545a8926949ae4bbeb965c6055a98c1fcd96e55a5eaaa5a5e1b9f6`,
`wined3d.dll` `3d32b0a00ee6840857885740a186ce632da3db5a49a956d90513674097b17e71`,
`ddraw.dll` `68a33eaaa789112f8b15dbd45177128b308ad433611dd6757d6ce5ab2f4a0f39`.
The D3D8 and D3D9 PEs are unchanged. Runtime qualification remains open.

### fx-gtaperf — legacy texturing and indexed geometry

Local changes against Wine 9.0 in `ciuki-platform.patch`. The archive and
the vendored Wine source hashes are unchanged.

* In wined3d/state.c, utils.c and wined3d_gl.h, apply the legacy enable
  and equation together on sampler, colour or alpha changes. An RGB-only
  target with a single stage and no key, alpha test, blending or alpha to
  coverage can use exact RGB modulation even when its unused output alpha
  would differ. context_gl.c invalidates that decision on changes to those
  consumers. ValidateDevice and format discovery keep their strict rules.
* In context.c and context_gl.c, load each referenced stream once when
  resolving a declaration. Retain the attribute offsets, BO invalidation,
  index references and negative-base system-memory handling. Accumulate
  the initial offset, signed base vertex and BO offset in uintptr_t.
  A VBO's first attribute can have byte offset zero.
* In stateblock.c, reuse a successfully bound sampler on texture-only
  changes when the sampler inputs are invariant. Fall back to the full
  descriptor and tree for changed sampler state, nonzero LOD or max mip,
  conditional NPOT, cubemaps, shadow and unfilterable formats. The tree
  owns the sampler. A different live binding or unbind forces a lookup.
* In swapchain.c use the WGL format ID to look up the swap method in
  the compacted table only on a partial copy. Full presents never need
  it. The Savage 16-bit D3D9Ex PresentEx test exercises the last format.

The D3D8 `--rwframe` fixture checks the SuperSavage packets through the
native Wine and Mesa path. See `docs/validation/fx-gtaperf.md`.
Two Wine 9 graphics builds reproduce the four PE hashes in
`config/wine9-d3d.json`. The updated wined3d.dll SHA-256 is
`13cd9d446f82496e2b6c073542ebf7a38e76a8c27e1927eafd62d291604da1b3`.
Runtime qualification remains open.

### fx-gtaperf round 2

The local changes in `ciuki-platform.patch` report the first 32 distinct
legacy texture-stage failures in `state.c`. Each WARN also sends the numeric
tuple to the fixed diagnostic parser because the Wine site collector folds
numbers. The successful legacy equations and fallback decisions are unchanged.
`texture.c`, `swapchain.c` and `wined3d_private.h` aggregate successful
shader-resource texture allocations by D3DFORMAT per device. A creation or
present checks the one-second clock. The byte count uses Wine's resource
size, including mip levels and alignment. The conversion follows Wine 9's
`dlls/d3d9/device.c` format mapping, including FourCCs. These counters do
not measure transfers or residency. The new wined3d.dll SHA-256 is
`f124675c27c11be5bd50ceb01ed78b5088421c013eed0d108aab0eac9adc46b8`.

### fx-gtatexenv — rejected legacy pairs keep their texture

On GL drivers without texture_env_combine (Savage, SiS 300, Rage 128,
Intel740) `wined3d_apply_legacy_texenv` disabled `GL_TEXTURE_2D` for a stage
whose colour/alpha pair no legacy environment expresses exactly. GTA III's
alpha sprites use MODULATE (TEXTURE, DIFFUSE) colour and SELECTARG1 (TEXTURE)
alpha, the Direct3D 5 D3DTBLEND_MODULATE pair (Wine 9 `ddraw/device.c`
`fixup_texture_alpha_op`). They were drawn in their diffuse colour, as white
rectangles. Upstream on such a GL keeps every stage whose equations read the
texture enabled with GL's default GL_MODULATE (`context_gl.c`
`context_update_fixed_function_usage_map`, `state.c` `tex_colorop`; the
combine calls fail). This supersedes, for rejected pairs whose equations
read the texture, the fx-d3dcaps and fx-d3dsav round 3 statement that such a
stage is disabled; a stage whose equations read no texture is still
disabled. The usage rule is upstream's except that an equation whose
operation is DISABLE reads nothing (upstream marks such a stage used through
its default ALPHAARG1 = TEXTURE).

* `wined3d/state.c`: `wined3d_ffp_legacy_texenv_draw` gives the draw's
  environment. An accepted pair draws the validator's mode. A rejected pair
  keeps its texture whenever its colour or alpha equation reads it, with the
  environment nearest the colour equation: GL_REPLACE for SELECTARGn
  (TEXTURE), GL_MODULATE for MODULATE, GL_ADD for ADD with texture_env_add,
  GL_DECAL for BLENDTEXTUREALPHA on RGB/RGBA/S3TC textures, and GL_MODULATE
  otherwise (and for an alpha-only read). It is disabled only when neither
  equation reads the texture or none is bound. The choice uses the
  application's stage states; a stage-0 colour-keyed RGB texture whose colour
  does not read the texture and whose own alpha does not either draws
  untextured, as before (the key cut-out is not applied). For the GTA III pair
  GL_MODULATE is exact whenever the diffuse alpha is 1. ValidateDevice and
  the caps are unchanged (`wined3d_ffp_legacy_texenv_mode`).
* `wined3d/state.c` `legacy_rejection`: the deduplicated record gains the
  applied environment as its 15th word (`applied=` in the kernel's
  `[win32] texenv` line). `wined3d/texture.c` `ciuki_texture_diag` accepts
  15 words. `wined3d/wined3d_gl.h` declares the helper.

Two Wine 9 graphics builds reproduce the four PE hashes in
`config/wine9-d3d.json`. Only wined3d.dll changes:
`ad1a7acb561a089a826a9166ef37b9cb5141e93ea585a3e1b49ba0bea4073e27`.
Sources and the decision are in `docs/validation/fx-gtatexenv.md`.
Runtime qualification remains open.
