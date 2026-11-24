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
