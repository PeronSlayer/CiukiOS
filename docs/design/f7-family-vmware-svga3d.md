# VMware SVGA II: SVGA3D (legacy VGPU9) fixed-function backend

Research date: 2026-10-26 (`date` on the workstation). Directive:
[f7-31](../directives/f7-31-vmware-svga3d.md); umbrella rules: the f7-20
[f7-20 directive](../directives/f7-20-other-families.md) and the VMware
section of [f7-3d-acceleration-contract.md](f7-3d-acceleration-contract.md). This is a source-derived implementation with a strict host
model; it is not a qualification on a real hypervisor. No QEMU, VirtualBox or
VMware session was run for this document. The VMware owner retains its
original synchronous `record` hook; integration 6's Savage background worker
is preserved without changes.
The resumption audit on 2026-10-28 (`date` checked) applies the lead's
binding D-F2 restoration/self-check rule and corrects the VirtualBox 2D
prerequisite and marker-clear ordering described below.

## 1. Sources and provenance

The pinned local primary-source files are preserved under
`build/downloads/f7-sources/`; `SOURCES.sha256` there lists all 70 files
with their hashes, paths and primary URLs. The table below lists the cited
files. The resumption audit rechecks the local hashes against that manifest. Paths in the text are abbreviated: `mesa:` =
Mesa 21.3.9 `src/gallium/drivers/svga/include/`, `mesa-svga:` = Mesa 21.3.9
`src/gallium/drivers/svga/`, `linux:` = Linux v6.1
`drivers/gpu/drm/vmwgfx/device_include/`, `linux-vmwgfx:` = Linux v6.1
`drivers/gpu/drm/vmwgfx/`, `vbox:` = VirtualBox commit
`b6bea72111fcff48f31c57c9f66365b1d3301bb9` `src/VBox/Devices/Graphics/`.

| File | Primary URL | SHA-256 |
| --- | --- | --- |
| mesa: svga3d_cmd.h | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/include/svga3d_cmd.h) | `bc3b1ea26b93406c89b1a5ff4847f9457aac4f816b284342af90f56dd0ad8885` |
| mesa: svga3d_types.h | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/include/svga3d_types.h) | `c3458f410f5b238a2ffb852988a11a9684e7a05dc48aecfb45f2a050f3fa12f7` |
| mesa: svga3d_devcaps.h | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/include/svga3d_devcaps.h) | `1a7c2439d7ff429e34062481745dcf206644da5605ef323e2cdd91382e011ee0` |
| mesa: svga3d_limits.h | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/include/svga3d_limits.h) | `44fe920f208a56612c60b7372b772e217197db7093938b65360da7872bd70bda` |
| mesa: svga_reg.h | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/include/svga_reg.h) | `a468afdc04c43fb902fd6b1f00375db66cb1605bfdd2022476f5d74fc02288e3` |
| mesa-svga: svga_cmd.c | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/svga_cmd.c) | `6b1a652e4f6dff13f152023e947ecb74fbb7abdf9bedbfa567e00d663a7925d6` |
| mesa-svga: svga_state_rss.c | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/svga_state_rss.c) | `0287d1778a6790a1d74c2185cc7f6a9b9cf06cedcccdc53654e28ea7f7d2dd99` |
| mesa-svga: svga_state_tss.c | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/svga_state_tss.c) | `ea7b3c9d5fde0b776c851438ba7487eb45d4c44f72393ae634f21d1cad6c7315` |
| mesa-svga: svga_screen.c | [mesa-21.3.9](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/svga_screen.c) | `773aceb065dfb40b73b236827a389bb52a5034fd01399a6549d68126ce4d71bc` |
| linux: svga3d_cmd.h | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/device_include/svga3d_cmd.h) | `be97542a60591fccfaf40aaf72738d8ad8a5e7218404410850ab234eb513152c` |
| linux: svga3d_types.h | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/device_include/svga3d_types.h) | `0e8b4172666e280837b87fbf8ac7ff8d76b09c3fc96a419688a3569779f80bff` |
| linux: svga3d_devcaps.h | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/device_include/svga3d_devcaps.h) | `847248f70f01fdf41f3cea3b82a3ba823a48ed1994b73052452d21393802fd63` |
| linux: svga3d_limits.h | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/device_include/svga3d_limits.h) | `b3f5e85c61b6795cbadfdb2ada87a4bffd59229a090bed022545067bd74e2191` |
| linux: svga_reg.h | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/device_include/svga_reg.h) | `1303b1df3983ea310862d1187a0d01797f3511fa6fc6bf406c9bb779beb4c4a4` |
| linux-vmwgfx: vmwgfx_cmd.c | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/vmwgfx_cmd.c) | `0687b061792c1aed5aa7f5c346b100fe8b58401939dc5fd64b01d375f2911080` |
| linux-vmwgfx: vmwgfx_devcaps.c | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/vmwgfx_devcaps.c) | `98393a1fe2d6ff44844f15365e45654bdef019b235f91c0e52ed9c121d177ff1` |
| linux-vmwgfx: vmwgfx_surface.c | [v6.1](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/vmwgfx/vmwgfx_surface.c) | `57237ed1807829656769123f18abdb36bfdf462093a69ce5ed57fa330ec48e6b` |
| vbox: DevVGA.cpp | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/DevVGA.cpp) | `169c2d0bdf842a906917ba0a4d57ca5e3154bed273a5b739e7360251b24618a3` |
| vbox: DevVGA-SVGA.cpp | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/DevVGA-SVGA.cpp) | `61aac563fa517843a6438e47cc4fc08fe74a5b95597235280d0018e6c98a0c6d` |
| vbox: DevVGA-SVGA-cmd.cpp | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/DevVGA-SVGA-cmd.cpp) | `796d641681de3f68478bcfc92bf8ba43848e528f0e2d88dff3c1303a6e366529` |
| vbox: DevVGA-SVGA3d.cpp | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/DevVGA-SVGA3d.cpp) | `fc35dab99b7f6cb4012b908c9c618add19dc8693854dad5936d7d55f4b4eb633` |
| vbox: DevVGA-SVGA3d-ogl.cpp | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/DevVGA-SVGA3d-ogl.cpp) | `ac21bedb026468bfa990be4322575456d6b52655a9a15fac17fad913b0522fd1` |
| vbox: DevVGA-SVGA3d-dx-dx11.cpp | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/DevVGA-SVGA3d-dx-dx11.cpp) | `c3aab68faa399ee9fe36db58c94ff2c6e19785749df50d95de54ad72f7961de7` |
| vbox: vmsvga_include/svga3d_caps.h | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/vmsvga_include/svga3d_caps.h) | `89224d516c14af1254d685a1a7d472f9d346b9f21b767df740ce9d477dd435c4` |
| vbox: shaderlib/shaderapi.c | [b6bea72](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/shaderlib/shaderapi.c) | `0641f5c09ead00bf5eda4edf3577252aea022ef8f35c071b75885659d5dbd267` |
| QEMU hw/display/vmware_vga.c | [v9.2.0](https://gitlab.com/qemu-project/qemu/-/raw/v9.2.0/hw/display/vmware_vga.c) | `f1f485237de897949ccc47daef71c4e3883e5bdcfc11bd3891ae5d1a98efbdbf` |

The VMware SVGA developer kit (SourceForge `vmware-svga`) could not be
fetched (its git and raw endpoints return HTML or 404 from this host); the
Mesa copies of the VMware headers carry the same MIT documentation comments.
No upstream code is vendored. `vmwaresvga3d_protocol.h` holds only numeric
values, each with its `mesa:` and `linux:` line;
`tests/host/test_vmwaresvga3d.py::test_protocol_citations` re-reads every
cited line (126 constants, 252 citations) when the pinned files are present.

## 2. Identity, capability and hardware-version gates

The existing 2D table is authoritative: 15ad:0405 only (`vmwaresvga/driver.c`),
the shared FIFO engine and its validated ring (`engine.c`). The family
descriptor moves from `R3D_NOT_IMPLEMENTED` to `R3D_UNQUALIFIED` with
`vmsvga3d_backend`; that alone admits nothing.

Gates, all before any 3D write (`vmsvga3d_read_caps`, owner preflight):

1. `SVGA_CAP_3D` (mesa: svga_reg.h:635, linux: svga_reg.h:409). QEMU v9.2.0
   reports only RECT_COPY/RECT_FILL/cursor bits (`vmware_vga.c:898-911`) and
   its FIFO decoder knows only 2D commands 0-30, treating anything else as an
   unknown command (`vmware_vga.c:630-790`). The owner refuses QEMU with no
   port I/O at all (`reason=no_svga3d`).
2. Extended FIFO with registers through `SVGA_FIFO_3D_CAPS_LAST`
   (mesa: svga_reg.h:811-812) and `SVGA_FIFO_CAP_FENCE` (mesa: svga_reg.h:1063).
3. Hardware version. Legacy hosts: `SVGA_FIFO_3D_HWVERSION_REVISED` when
   `SVGA_FIFO_CAP_3D_HWVERSION_REVISED` is set, else `SVGA_FIFO_3D_HWVERSION`,
   minimum `SVGA3D_HWVERSION_WS8_B1` = MAKE_HWVERSION(2,1) (mesa:
   svga3d_devcaps.h:52-64). Justification: Linux v6.1 `vmw_supports_3d`
   refuses anything older (linux-vmwgfx: vmwgfx_cmd.c:56-75) and it is exactly
   what VirtualBox reports (vbox: DevVGA-SVGA.cpp:8482-8483). Hosts with
   `SVGA_CAP_GBOBJECTS` (mesa: svga_reg.h:648) gate on `SVGA3D_DEVCAP_3D`
   instead (vmwgfx_cmd.c:43-51).
4. Devcaps. Legacy hosts: the bounded `SVGA3dCapsRecord` block at
   `SVGA_FIFO_3D_CAPS` (vbox: vmsvga_include/svga3d_caps.h:66-109; header
   length in words, DEVCAPS record types 0x100..0x1ff, zero length ends; at
   most 64 records, none past `SVGA_FIFO_3D_CAPS_LAST`). GB hosts: the
   `SVGA_REG_DEV_CAP` index/value register (mesa: svga_reg.h:187,
   linux-vmwgfx: vmwgfx_devcaps.c:85-100); Linux only synthesizes the FIFO
   record for such hosts (:126-140), so the block may be empty. The register
   path uses the shared index port and therefore runs inside
   `fbdev_render3d_enter`.
5. Required devcaps (mesa: svga3d_devcaps.h:73-188): `MAX_TEXTURES>=1`
   (two stages need >=2), `D16_BUFFER_FORMAT`, `MAX_TEXTURE_WIDTH/HEIGHT>=64`,
   `MAX_PRIMITIVE_COUNT>=256`, `MAX_VERTEX_INDEX>=767`,
   `SURFACEFMT_A8R8G8B8` with TEXTURE|OFFSCREEN_RENDERTARGET and
   `SURFACEFMT_Z_D16` with ZSTENCIL (mesa: svga3d_types.h:656-661),
   `MAX_CONTEXT_IDS>1`, `MAX_SURFACE_IDS>22`, and a present `DEVCAP_3D` must be
   nonzero. `TEXTURE_OPS` (devcap 31) gates the optional combiners (section 6).

Nothing is hard-coded per host: units, texture size limits and combiners come
from these answers and from this boot's Q1-Q4.

## 3. What VirtualBox implements and refuses

* **2D prerequisite:** the inspected VirtualBox caps omit legacy FILL
  (vbox: DevVGA-SVGA.cpp:8079-8091). The existing CiukiOS 2D owner requires
  that bit (`engine.c`, `native_fill_unavailable`) and therefore never binds
  there. The 3D model deliberately supplies this prerequisite to isolate
  VGPU9 semantics; its successful GL qualification and H1 prefix do not
  establish that an actual VirtualBox guest reaches the probe. Extending the
  2D binding needs a lead directive; this backend preserves its gate.
* Backend choice. `VMSVGA10` defaults to true (vbox: DevVGA.cpp:6898); then
  the DX backend is used, otherwise the legacy OpenGL one (vbox:
  DevVGA-SVGA.cpp:8016-8023). 3D itself defaults off (`VMSVGA3dEnabled`,
  DevVGA.cpp:6927).
* DX backend (default VirtualBox 7): its VGPU9 table exists
  (vbox: DevVGA-SVGA3d-dx-dx11.cpp:14717-14760) but `ContextDefine` returns
  `VERR_NOT_IMPLEMENTED` (:5578-5586) and SetRenderState, SetRenderTarget,
  SetTextureState, Clear, DrawPrimitives, SetViewPort, SetZRange and
  SetTransform are no-op stubs that return success (:5609-5760). On the FIFO
  path the 3D handler's status is ignored (vbox: DevVGA-SVGA.cpp:6478-6505),
  so the FIFO survives; nothing renders. Q1 therefore fails on coverage and the
  backend refuses cleanly (2D retained). VGPU9 cannot work there; it needs
  VGPU10 DX contexts, guest-backed objects and DXBC shaders (not in scope).
* Legacy OpenGL backend (`VMSVGA10=0`): implements contexts, surfaces, DMA,
  render targets, render/texture states and draws through wined3d-derived
  fixed function (vbox: DevVGA-SVGA3d-ogl.cpp). Reported facts the design
  relies on:
  * `SVGA_CAP_3D` when a 3D interface exists (DevVGA-SVGA.cpp:8133), FIFO
    caps FENCE and 3D_HWVERSION_REVISED (:8138-8143), hardware version
    `SVGA3D_HWVERSION_CURRENT` = WS8_B1 in both registers (:8482-8483) and a
    DEVCAPS record covering devcaps 0..83 (:8486-8506); with VGPU10 enabled
    it also sets `SVGA_CAP_GBOBJECTS`/`SVGA_CAP_DX` (:8097-8122).
  * `TEXTURE_OPS` = 0 (DevVGA-SVGA3d-ogl.cpp:1526-1527); COLOROP/COLORARG/
    ALPHAOP/ALPHAARG are ignored ("not yet supported", :5687-5698), so every
    enabled unit uses GL's default MODULATE. MODULATE (both stages) and the
    emulated stage-0 REPLACE qualify; ADD, DECAL and stage-1 REPLACE are never
    attempted there.
  * `MAX_TEXTURES` from `GL_MAX_TEXTURE_UNITS_ARB` (:961), texture sizes
    from `GL_MAX_RECTANGLE_TEXTURE_SIZE` (:970), D16 buffer/format support
    (:1454, :1599).
  * `SVGA_GMR_FRAMEBUFFER` DMA copies straight from/to VRAM with offset and
    pitch checks (vbox: DevVGA-SVGA-cmd.cpp:8660-8800); surface DMA works for
    texture and buffer resources only (DevVGA-SVGA3d-ogl.cpp:2881-3175).
    Colour and depth render targets are created as textures (:5336-5353,
    :5408-5414), so their readback works.
  * POSITION decls go to `glVertexPointer(size, ...)` (:6893-6900) and
    D3DCOLOR to `GL_BGRA` bytes (`vmsvga3dVertexDecl2OGL`); untransformed
    vertices use `ShaderTransformProjection(..., false)` with a
    63/64-pixel offset and z mapped [0,1]->[-1,1] (vbox: shaderapi.c:741-799).
  * Not used, recorded as refusals: the pretransformed POSITIONT path
    projects with `glOrtho(0,w,0,h,-1,1)` after a -1 z translation
    (shaderapi.c:782-791), which puts z>0 outside the clip volume, and passes
    the fourth component as GL w; it is also only recomputed when the
    transformed flag toggles (shaderapi.c:659-686). This is why the backend
    uses POSITION with a projection matrix instead of POSITIONT.
* Writing `SVGA_REG_ENABLE` with the same value (the 2D engine's FIFO
  disable proof) raises a mode change (DevVGA-SVGA.cpp:2147-2176) whose 3D
  effect on contexts is a no-op in the legacy backend
  (DevVGA-SVGA3d-ogl.cpp:4147-4172); `SVGA_REG_CONFIG_DONE` toggles FIFO
  processing and tracing only (DevVGA-SVGA.cpp:2288-2296). The persistent
  context survives the 2D engine's per-batch FIFO enable/disable.

VirtualBox is an implementation, not a specification; this section is what
the boot qualification is expected to find there.

## 4. Encoding: fixed function with a projection, no shaders

* Vertex buffer: one `SVGA3D_BUFFER` surface (mesa: svga3d_types.h:219,
  `SVGA3D_SURFACE_HINT_VERTEXBUFFER` :359) with nine dwords per vertex:
  POSITION FLOAT4 (X,Y,Z,W) at 0, D3DCOLOR at 16, TEXCOORD0 FLOAT2 at 20,
  TEXCOORD1 FLOAT2 at 28, stride 36 (decl types mesa: svga3d_types.h:1405-1424,
  usages :1377-1387; `SVGA3dVertexDecl` mesa: svga3d_cmd.h:649-722).
* Positions are homogeneous. A triangle with one reciprocal W emits
  (x, y, z/65535, 1). A triangle with varying W emits (x, y, z/65535)/rhw and
  W = 1/rhw: the host's clip divide restores screen x, y, z, and texture
  coordinates are interpolated with the request's reciprocal W, which is the
  render3d contract (`render3d_scalar.c` coordinate()).
* Projection (`SVGA_3D_CMD_SETTRANSFORM` 1047, mesa: svga3d_cmd.h:68, :937-945;
  WORLD/VIEW = identity, PROJECTION = P, mesa: svga3d_types.h:1518-1522),
  row-vector convention: x_ndc = 2(x-1/2)/W - 1, y_ndc = 1 - 2(y-1/2)/H,
  z_ndc = z. D3D9 puts pixel centres on integer viewport coordinates; the
  half-pixel term maps render3d's x+0.5 sample positions onto them.
  VirtualBox reaches the same convention through its 63/64 offset.
* Every float is produced by integer arithmetic only (no FPU in the kernel):
  `vmsvga3d_ratio_ieee` is a correctly rounded binary32 of an exact rational
  (round-half-to-even); 200,000 host-checked cases.
* Colour: the host interpolates diffuse perspective-correctly, the render3d
  contract affinely; the validator therefore refuses (software for the whole
  context) a varying-W triangle whose three colours differ, unless flat.
  Flat shading writes the flat colour into all three vertices.

## 5. Commands, render states and texture states

| Use | Command (id) | Layout | Mesa emitter | VirtualBox handler |
| --- | --- | --- | --- | --- |
| context | CONTEXT_DEFINE 1045 / DESTROY 1046 (mesa: svga3d_cmd.h:66-67) | :425-439 | svga_cmd.c:166, :200 | cmd.cpp:5769, :5779 |
| surfaces | SURFACE_DEFINE 1040 / DESTROY 1041 (:61-62) | :351-385 + SVGA3dSize, :417-423 | :274, :367 | :5632, :5668 |
| upload/readback | SURFACE_DMA 1044 (:65) with suffix | :552-632 | :428-485 | :5700, DevVGA-SVGA3d.cpp:760-905 |
| copy | SURFACE_COPY 1042 (:63) | :515-523 | :1054 | :5678 |
| targets | SETRENDERTARGET 1050 (:71), COLOR0/DEPTH (mesa: svga3d_types.h:1161-1164) | :505-513 | :586 | :5820 |
| viewport/z | SETVIEWPORT 1055 (:76), SETZRANGE 1048 (:69) | :1007-1014, :955-963 | :1142, :1258 | :5871, :5799 |
| transforms | SETTRANSFORM 1047 (:68) | :937-945 | (Mesa uses shaders) | :5789 |
| states | SETRENDERSTATE 1049, SETTEXTURESTATE 1051 (:70, :72) | :485-503, :925-935 | :1351, :1305 | :5809, :5830 |
| clear | CLEAR 1057 (:78), COLOR/DEPTH flags (mesa: svga3d_types.h:1148-1149) | :441-452 | :894 | :5891 |
| draw | DRAW_PRIMITIVES 1063 (:84), TRIANGLELIST (mesa: svga3d_types.h:1463) | :649-760 | :993 | :5961 |
| fence | SVGA_CMD_FENCE 30 (mesa: svga_reg.h:1301, :1508-1525) | 1 dword | linux-vmwgfx: vmwgfx_cmd.c:520-547 | DevVGA-SVGA.cpp:6226-6234 |

Render states, set in full every job (mesa: svga3d_types.h:829-932; Mesa
mapping svga_state_rss.c:111-239): ZENABLE (test or write), ZWRITEENABLE,
ZFUNC (ALWAYS for write-only depth, since D3D9 ZENABLE=0 also disables
writes), ALPHATESTENABLE, ALPHAFUNC, ALPHAREF as float ref/255 (:870),
BLENDENABLE, SRCBLEND, DSTBLEND (:1000-1009), BLENDEQUATION=ADD (:1025),
SEPARATEALPHABLENDENABLE=0 (the same factors apply to alpha, as in the
scalar), DITHERENABLE/FOGENABLE/SPECULARENABLE/STENCILENABLE/LIGHTINGENABLE=0,
SHADEMODE=SMOOTH, CULLMODE=NONE (:1063), COLORWRITEENABLE=0xf,
SCISSORTESTENABLE=0. Compare functions map one to one (:1077-1084).

Texture stage states per stage (mesa: svga3d_types.h:1216-1229; Mesa
svga_state_tss.c:361-375): BIND_TEXTURE (sid or INVALID), COLOROP/ARG1/ARG2,
ALPHAOP/ARG1/ARG2, ADDRESSU/V = WRAP or CLAMP (:1298-1300), MAG/MINFILTER =
NEAREST or LINEAR, MIPFILTER = NONE / NEAREST (nearest mip) / LINEAR
(trilinear) (:1312-1315), TEXCOORDINDEX = stage. A disabled stage is
COLOROP=ALPHAOP=DISABLE with no texture. All bindings and render targets are
reset to INVALID before the job's surfaces are destroyed.

## 6. Combine modes

Stage programs use D3D9 texture-stage semantics (combiners mesa:
svga3d_types.h:1262-1293, arguments :1345-1352); stage 0's current input is
DIFFUSE, stage 1's is PREVIOUS. The scalar contract keeps source alpha for
RGB-only formats and source RGB for alpha-only formats.

| Mode | Encoding | Gate |
| --- | --- | --- |
| MODULATE | COLOROP=ALPHAOP=MODULATE(TEXTURE, current) | Q1 (incl. explicit alpha-modulate check: D3D9's stage-0 default ALPHAOP is SELECTARG1) |
| REPLACE, stage 0 | MODULATE with the diffuse channels forced to 1.0 (all, RGB or alpha per format class); x*1.0 is exact | `REPLACE0` phase (three formats) |
| REPLACE, stage 1 | SELECTARG1 (TEXTURE or PREVIOUS per format class) | TEXTURE_OPS SELECTARG1 + `REPLACE1` phases |
| ADD | COLOROP=ADD, ALPHAOP=MODULATE; alpha-only textures need no combiner | TEXTURE_OPS ADD|MODULATE + `ADD` phases |
| DECAL | COLOROP=BLENDTEXTUREALPHA, ALPHAOP=SELECTARG1(current); RGB-only = REPLACE; alpha-only refused | TEXTURE_OPS BLENDTEXTUREALPHA|SELECTARG1 + `DECAL` phases |

Capability snapshot `combine_modes`: MODULATE always; REPLACE when REPLACE0
qualified (stage-1 REPLACE without REPLACE1 is refused per job by the
validator and retires that context to software); ADD and DECAL when qualified.
Texture uploads are the canonical ARGB8888 shadows for all six formats.

## 7. Transport, fences, ownership

* One synchronous batch per job through the existing ring
  (`vmsvga_engine_submit3d`): same idle/tail proof as 2D packets, CONFIG_DONE
  enable, words written with wrap, NEXT_CMD, SYNC, then the engine appends
  `SVGA_CMD_FENCE` with a nonzero 32-bit sequence. Completion requires BUSY=0,
  STOP==NEXT and `SVGA_FIFO_FENCE` equal to that value; a zero or stale value
  never completes (protocol fault, quarantine). FIFO disable and ENABLE
  re-assertion follow as for 2D.
* Waits: jobs 250 ms, context define/destroy 1 s (`VMSVGA_WAIT3D_LIMIT_US`),
  10 us polls, poll-count bound independent of the clock, the presenter pause
  hook every millisecond. Expiry quarantines the shared owner (both domains).
* CPU staging copies are chunked; a 256-word chunk taking more than 1 ms is a
  dead-mapping timeout. No AGP, GMR or host-memory ring (contract rule B.7):
  only `SVGA_GMR_FRAMEBUFFER` guest pointers into the claimed VRAM.
* Ownership: every job runs between `fbdev_render3d_enter/leave` (presenter
  plus a drained 2D engine). The owner's stop path runs under the presenter
  from the 2D runtime stop, before FIFO and port mappings are revoked.

## 8. Memory plan, surfaces and containment

* Heap: VRAM above the scanout lease (`fbdev` claims exactly
  [phys, phys+size); SVGA II scans out from offset 0), bounded by
  min(firmware VRAM, `SVGA_REG_VRAM_SIZE`), reduced to the largest run free
  of every live MMIO claim, capped at plan + 8 MiB. Plan: backend scratch
  (guard, 27,648-byte vertex image, guard), two colour targets, D16, 256 KiB
  minimum texture pool (480 KiB needed for Q2/Q3), all page aligned with a
  guard page before and after every extent. One registry claim
  `vmwaresvga-3d`; only the owner maps it.
* Images are tight (`pitch = width*bpp`); D16 is the canonical uint16 depth
  (D3D9 LESS = smaller is nearer, no inversion); colour and textures are the
  canonical ARGB8888 bytes (D3DCOLOR/A8R8G8B8 little-endian).
* Host objects: one persistent context (cid 1) per qualified generation; per
  job, surfaces with fixed ids 16..21 (colour, depth, texture 0, copy,
  texture 1, vertex buffer) defined, filled, used, read back, unbound and
  destroyed in the same batch, before the fence. No host surface outlives a
  job; the model asserts zero live surfaces after every batch.
* Uploads: a non-resident resource is copied from its shadow into staging;
  staging then remains the device copy (readback refreshes it), so resident
  colour/depth/texture data is not re-copied by the CPU. Texture eviction is
  the service's LRU over the pool; an evicted texture is re-staged.
* DMA containment: every guest image lies inside the claim and outside its
  guards (validated extents); the DMA suffix carries `maximumOffset` = image
  bytes (mesa: svga3d_cmd.h:575-632; Linux vmwgfx_surface.c:295-340 does the
  same). Guards are checked after every job; damage is a fault.
* Saved state: the 3D context state is private and re-programmed in full
  every job; shared FIFO enable/disable follows section 7. D-F2 applies:
  every completed batch
  re-emits the driver's shadowed baseline (unbound targets/textures,
  disabled depth/alpha/blend, identity transforms and mode viewport), using
  the already cited context-scoped commands and states. This owner is the
  only writer; no 2D state is part of that private context (vbox:
  DevVGA-SVGA3d-ogl.cpp:3266-3300, :4126-4138). Stop destroys the context,
  then releases the claim. On a shared 2D fault the consumer is marked lost
  before close/collection, so admission closes and hardware shadows stay
  charged. A lost device keeps marker, claim and shadows
  (quarantined); no writes are retried without a drain proof.

## 9. Boot qualification Q1-Q4

Runs from the vmwaresvga `record` hook when the boot options contain
`3d=probe`, after the 2D engine is active; all scratch allocation and scalar
reference rendering happen outside presenter ownership. Order: QEMU gate,
presenter pin, caps under `enter`, plan/claim/mapping, scratch, durable marker
`3d-vmwaresvga` (`accel-3d-vmwaresvga-15ad-0405.cfg`, declared as the 2D
driver's second attempt file so the Control Panel retry clears it), then:

* Q1: context define; the Savage minimum scene on a 64x64 A8R8G8B8+D16 target
  (textured triangle, LESS rejection of a farther triangle, Gouraud sample
  +/-2, D16 +/-1, clear, copy into a linear buffer, copy==target everywhere)
  plus the MODULATE alpha check.
* Q2: the four mode-sized f7-11 scenes, sampled rows, +/-2 / +/-1, coverage
  and copy equality.
* Q3: the 23 f7-11 precision phases with the family-neutral envelope
  (`vmwaresvga3d_precision.h`, verbatim copy of `savage3d_precision.h` per
  section E), then the combiner phases of section 6. A numeric (-EILSEQ) or
  budget (-ETIMEDOUT, 30 s total) refusal reduces claims only.
* Q4: the owner grants admission for this boot, generation and mode only
  after the marker is cleared; nothing persists a qualified state.

Before clearing the marker, any refused context is destroyed and the
existing 2D owner's fill/copy activation comparison runs again under
presenter ownership. Its saved 16x16 framebuffer block is restored before
leaving (the existing 2D self-test authorization, not a 3D presentation).
It uses legacy RECT_FILL and RECT_COPY (vbox: DevVGA-SVGA.cpp:6335-6348;
QEMU vmware_vga.c:644-680), never changes scanout registers and never lends
the display lease to a 3D surface. This implements D-F2's 2D self-check.
An unsafe/quarantined transport cannot run a self-check; it keeps the marker
and both domains quarantined instead. Context-destroy or self-check failure
also retains the marker. A marker-clear failure closes admission and tears
down a healthy context without retrying persistence.

Failures: a numeric mismatch with a drained engine refuses cleanly (context
destroyed, 2D checked, claim released, marker cleared, 2D retained). Fence timeout,
protocol fault or guard damage quarantine both domains and retain the marker.
Records: `[3d] probe phase=identity|preflight|armed`, `[3d] fullsize`,
`[3d] precision`, `[3d] combiners`, `[3d] probe driver=vmwaresvga result=`.

## 10. Admission and capability snapshot

`qualified()` = Q1 and Q2 passed in this boot, owner granted Q4, live
context, same generation, healthy engine. Snapshot: 64/3-vertex minimum until
Q2; then mode size, 768 vertices, `max_pixel_work = 4*w*h`,
`CIUKI_R3D_AFFINE_EXACT`; after Q3 also `CIUKI_R3D_PROJECTIVE_BILINEAR`,
texture size min(256, devcaps) and all blend factors. Units = 2 when
`MAX_TEXTURES>=2`. The backend sets `whole_context_fallback`: a refused AUTO
state retires the context.

## 11. Quake III (H1) and what stays in software

H1 through production GL/GDI/wire/service/backend and the host model
(`tests/host/test_vmwaresvga3d_h1.py`): with VMware semantics all 18 measured
frames run on the device (3000 draws one-pass, 4600 two-pass, 2202 prefix,
zero CPU draws); with VirtualBox-GL semantics the prefix (sky REPLACE, world,
models) runs on the device and complete frames retire to software at the HUD's
ADD. Software: fog, stencil, D24/D32, polygon offset beyond the GL frontend's
own handling, Gouraud colour under varying W, textures above the Q3-qualified
size, combiners the host did not qualify.

## 12. Risks

* Host behaviour is an implementation: VirtualBox's DX backend renders
  nothing for VGPU9; its legacy backend ignores combiners; VMware's
  conformance is untested here. Every boot requalifies.
* Modern VMware hosts with guest-backed objects may have dropped or changed
  legacy (non-GB) SVGA3D behaviour; the DEV_CAP path reads their caps, Q1
  decides.
* Per-job surface define/destroy costs host texture creation each job;
  acceptable for correctness, a persistent texture cache is a follow-up.
* Q3 on a slow host may exceed the 30 s budget: perspective refused,
  affine admitted.
* A mode change ends this boot's VMware admission; this family does not
  implement the Savage background requalification hook.

## 13. Lead procedure (VM evidence; VirtualBox use is lead decision G.2)

First inspect the 2D record. On the pinned VirtualBox source the expected
result is `native_fill_unavailable` and software, with no armed 3D probe.
The VGPU9 steps below become reachable only after the lead separately
qualifies a 2D binding for that host. They are a procedure, not VM evidence.

VirtualBox 7.x, VMSVGA with 3D, legacy backend first (VirtualBox 6.x spells
the option `--accelerate3d`):

```
VBoxManage modifyvm "$VM" --graphicscontroller vmsvga --vram 128 --accelerate-3d on
VBoxManage modifyvm "$VM" --uart1 0x3F8 4 --uartmode1 file "$PWD/svga3d-serial.log"
VBoxManage setextradata "$VM" "VBoxInternal/Devices/vga/0/Config/VMSVGA10" 0
```

Add `3d=probe` (and `serial=1`) to `BOOT.CFG`, boot the image once, and keep
the serial log plus `VBox.log`. Expected on the legacy backend:
`[3d] probe phase=identity ... gb_objects=0 hwversion=00020001 ...
texture_ops=00000000`, then `[3d] combiners ... replace0=1 replace1=0 add=0
decal=0` and either `result=qualified` or a clean `result=blocked
reason=minimum_probe` (or `fullsize_probe`) with the expected/actual pixels;
the desktop keeps 2D acceleration in both cases. Repeat after
`VBoxManage setextradata "$VM" "VBoxInternal/Devices/vga/0/Config/VMSVGA10"`
(no value: back to the default DX backend): expected `gb_objects=1` and
`result=blocked reason=minimum_probe`, 2D unaffected. VMware Workstation or
Player (Accelerate 3D graphics on): expected `result=qualified` and all four
combiners. `VBox.log` lines `VMSVGA3d: cap[...]` record the host devcaps for
comparison with the identity record. A `result=failed` line (quarantine) or a
retained `accel-3d-vmwaresvga-15ad-0405.cfg` marker on the next boot is a
finding to report, not to retry blindly.


## Merge6 allocation compatibility

Integration 6 enforces `KHEAP_MAX_REQUEST` in `ciuki/mm.h`. VMware's scratch
service and mode-sized resource shadows exceed the small-object heap bound.
Use the existing Savage owner pattern (`savage3d_owner.c`, `host_alloc` and
`host_free`): page-backed `desktop_buffer_alloc` with `MM_IO_REQUEST`
ownership, an extent/charge prefix, and a combined page-rounded ceiling of
`R3D_RAM_LIMIT` including backend staging. Scratch services, mip staging and
shadows share that accounting; failed allocation rolls its charge back.
No memory limit changes. The owner fixture enforces the heap bound and tracks
the page allocation sizes, owners, live bytes and failure cleanup.

Integration 6 also adds shared stencil flags and precision cancellation hooks.
The VMware precision envelope copy follows the integrated Savage version.
`VMSVGA3D_FEATURES` explicitly lists the seven already-qualified D16 features;
stencil test/clear must refuse before emission and are absent from capability
snapshots. The differential fixture uses that family subset instead of the
expanded shared feature mask. The encoder continues to disable stencil
(`SVGA3D_RS_STENCILENABLE`, pinned protocol citations in the family header).


## f7-bgqual: background qualification (2026-10-29)

This amendment supersedes earlier notes leaving the background-hook adaptation
pending. `vmsvga3d_boot_diagnostic()` in `vmwaresvga/vmwaresvga3d_owner.c` captures the owner and mode and queues an
idle-priority kernel task; it performs no qualification in `record()`. The task
waits for the first desktop-frame notification and refuses a stale generation
before touching the engine. It uses the private shared
`render3d_probe_worker.h`/`render3d_qualify.h` mechanism, following f7-13.

Budgets are five seconds total and 1.5 seconds per gate, including scalar
reference work and scratch preparation. CPU slices yield outside presenter
ownership; hardware scenes retain the existing bounded transactions and
restore proofs. A restored overrun refuses admission, clears the fresh durable
marker with its own bounded background VFS request, and leaves a healthy engine
out of quarantine. An unresolved writer still retains its marker/resources.
The existing `3d=probe` gate, marker identity, formats and silicon restrictions
are preserved. Qualification scratch is page-backed and charged with backend
residency under the existing render3d RAM ceiling.

VMware SVGA3D keeps **current-mode-only** qualification: it has no device/layout
raster-evidence cache, and its stop/generation/target-size checks revoke
admission after a mode change. It does not inherit Savage/VIA's cached Q2/Q3
results. A short Q1 recheck cannot establish an unmeasured full-size target.
The host owner fixtures cover deferred execution, stale queued work and
restored budget refusal; backend models remain host evidence, not silicon
qualification. See [research and validation](../validation/f7-bgqual.md).


## fx-svga: complete upstream stack (2026-11-25)

Written 2026-11-25 (`date` checked: 00:50–01:46 CET) for directive
[fx-svga](../directives/fx-svga.md), lane 11 of the hardware matrix
(`build/codex/cxhwmatrix-report.md`, row "VMware SVGA II / SVGA3D", table
"Exact graphics upstream inputs", lane `fx-svga-gallium`). Owner decision
2026-11-25 00:30 (complete upstream Mesa driver + complete Linux DRM module +
X.Org DDX, CiukiOS writes only platform glue) reverses D1 of 2026-11-22 for
this family. This section is the contract of the replacement; sections 1–13
and the f7-bgqual amendment above stay the record of the direct VGPU9
backend (f7-31), which remains the production path until the replacement is
admitted (round plan below). Nothing in this section is hypervisor evidence.

### S1. Pinned inputs (verified 2026-11-25)

| Input | Archive and SHA-256 | Verification | Imported as |
| --- | --- | --- | --- |
| Linux stable 6.1.100 | [linux-6.1.100.tar.xz](https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.1.100.tar.xz) `b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9` | same digest in kernel.org's signed [sha256sums.asc](https://cdn.kernel.org/pub/linux/kernel/v6.x/sha256sums.asc); every vendored file `cmp`-identical to the archive member | `third_party/linux-vmwgfx-6.1.100/` (104 files: the whole `drivers/gpu/drm/vmwgfx/` incl. `device_include/`, UAPI `vmwgfx_drm.h`/`drm.h`/`drm_mode.h`, the DRM/TTM/rbtree/dma-fence/dma-resv/iosys-map headers of the compile closure, `drm_mm.c`, `dma-fence.c`, `lib/rbtree.c`, COPYING, LICENSES) |
| Mesa 21.3.9 (MG21) | [mesa-21.3.9.tar.xz](https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz) `91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c` | digest published in the [21.3.9 release notes](https://docs.mesa3d.org/relnotes/21.3.9.html); the lead's cached archive (`build/downloads/batch2/`) has it | round 1: `third_party/mesa-21.3.9-svga/` (133 files); round 2 (2026-11-25): that copy is dropped and the svga driver and winsys files the build reads (102 of `drivers/svga`, 23 of `winsys/svga`, plus `os/os_mman.h`, `util/u_debug_flush.h`) are part of the shared MG21 tree `third_party/mesa-21.3.9/` (byte-identical to the archive, `UPSTREAM.json`, `NOTICE.txt`, manifest re-derived with `-Dgallium-drivers=swrast,svga`) |
| xf86-video-vmware 13.4.0 | [xf86-video-vmware-13.4.0.tar.xz](https://www.x.org/releases/individual/driver/xf86-video-vmware-13.4.0.tar.xz) `aed31ee5ed5ecc6e2226705383e7ad06f7602c1376a295305f376b17af3eb81a` | refetched from x.org, identical to the cached copy (`build/downloads/f7-sources/xorg/`); detached `.sig` published alongside | `third_party/xf86-video-vmware-13.4.0/upstream/` (complete archive, 89 files) |
| QEMU v11.0.0 `hw/display/vmware_vga.c` | [raw](https://raw.githubusercontent.com/qemu/qemu/v11.0.0/hw/display/vmware_vga.c) `486f6cc9159f5a3fc43b5bda8e4480897e042a0d9c21eb35854e632e173efceb` | behaviour reference only (not imported) | — |
| VirtualBox `b6bea72` `DevVGA-SVGA.cpp` | [raw](https://raw.githubusercontent.com/VirtualBox/virtualbox/b6bea72111fcff48f31c57c9f66365b1d3301bb9/src/VBox/Devices/Graphics/DevVGA-SVGA.cpp) `61aac563fa517843a6438e47cc4fc08fe74a5b95597235280d0018e6c98a0c6d` | same digest as section 1's pin; behaviour reference only | — |

v6.1 versus v6.1.100: `vmwgfx_cmd.c`, `vmwgfx_cmdbuf.c`, `vmwgfx_irq.c` and
`vmwgfx_devcaps.c` are byte-identical (so section 1's v6.1 citations of them
hold); `vmwgfx_fence.c`, `ttm_object.c`, `vmwgfx_drv.[ch]`, `vmwgfx_bo.c`,
`vmwgfx_execbuf.c`, `vmwgfx_kms.[ch]`, the display units, `vmwgfx_surface.c`,
`vmwgfx_resource.c` and `vmwgfx_validation.[ch]` changed; `vmwgfx_fb.c` and
`vmwgfx_hashtab.[ch]` are gone in 6.1.100 (fbdev via the generic helper,
`linux/hashtable.h`). The pin is 6.1.100 throughout.

### S2. Component map of the complete stack

```
application (OpenGL / WGL, later Direct3D through wined3d)
  -> Mesa st/mesa + Gallium core (MG21, fx-gpuplat 7.1)
  -> Gallium "svga" pipe driver           third_party/mesa-21.3.9/src/gallium/drivers/svga (CG_FAMILY_SVGA)
  -> "svga/drm" winsys (vmw_screen_ioctl.c: DRM_VMW_* ioctls through libdrm)
  -> libdrm personality (fx-gpuplat 7.4) -> /dev/dri/card0 DEVCTL W32_RENDER3D, CIUKI_R3D_DRM CONTROL_REF
  -> linuxdrm ioctl dispatch (fx-gpuplat 4.2) -> vmwgfx_drv.c vmw_ioctls[] (Linux 6.1.100, unchanged)
  -> vmwgfx core: execbuf verifier, resources (contexts, surfaces, shaders, cotables), TTM BOs,
     GMR/MOB managers, fences, FIFO / command buffers        third_party/linux-vmwgfx-6.1.100
  -> SVGA II device (I/O BAR0 index/value/IRQ status, BAR1 VRAM, BAR2 FIFO; guest memory by GMR2/MOB
     and command buffers by physical address)
2D: xf86-video-vmware 13.4.0 on src/kernel/drivers/video/xddx (server ABI 1.7.7):
     vmware_bootstrap.c tries the vmwgfx path (needs the kernel module's KMS, libdrm >= 2.4.38 and
     xatracker >= 0.4.0, i.e. Mesa's Gallium "xa" frontend) and falls back to the legacy FIFO path
     (src/vmware.c, vmwlegacy_hookup) -- configure.ac:115-153, vmware_bootstrap.c:232-258.
```

The family identity stays `15ad:0405` (SVGA II, I/O-port registers); SVGA3
(`15ad:0406`, MMIO registers) is outside the hardware baseline and refused
by the port's preflight (`pci_resources`).

### S3. Device ownership (one display owner, one FIFO user)

The SVGA FIFO has exactly one producer at a time. Today that is the native 2D
engine (`vmwaresvga/engine.c`): a synchronous user that enables the FIFO
(`CONFIG_DONE=1`) only around each packet and disables it again, so the
host's framebuffer tracing shows the presenter's CPU writes (section "Implementation
decisions" of [vmware-svga.md](vmware-svga.md)). vmwgfx instead owns the
device for its whole lifetime: `vmw_device_init` saves ENABLE/CONFIG_DONE/
TRACES, writes `ENABLE|HIDE`, sets TRACES to 0 whenever commands are
supported (`uses_fb_traces = !vmw_cmd_supported() && SVGA_CAP_TRACES`,
`vmwgfx_drv.c:430-457`), creates the FIFO with `CONFIG_DONE=1` and keeps it
on until `vmw_device_fini` restores the saved values (`:459-482`).

Contract for the handover (implemented by the owner integration round, not
round 1): the 2D owner stops its engine (drain proof, FIFO disabled, cursor
hidden) inside the presenter, then calls `vmw_port_create`; from then on the
port is the only FIFO user and the 2D owner's fill/copy/cursor hooks route
through the port's transport (`vmw_port_submit`) or are switched off. On
`vmw_port_destroy` (mode change, DOS entry, quarantine) the saved register
values come back and the 2D engine re-initialises its FIFO exactly as at
boot (`vmsvga_engine_init` writes MIN/MAX/NEXT/STOP itself). With TRACES off
the host no longer scans the framebuffer by itself: presentation needs
`SVGA_CMD_UPDATE` for damaged rectangles (the legacy display unit's dirty
path in `vmwgfx_ldu.c`, or the DDX legacy path's `vmwareSendSVGACmdUpdate`)
or screen-object blits. Which of the two serves CiukiOS's presenter is
decision S11.2. The port reproduces the Linux legacy-unit sequence after
`vmw_device_init` (`__vmw_svga_enable`, `:1318-1331`: ENABLE without HIDE
because the VRAM manager is in use by the scanout) when the owner's
framebuffer lives in VRAM (`vmw_port_config.scanout_in_vram`).

### S4. Round 1: the vmwgfx transport port

Location `src/kernel/drivers/video/vmwaresvga/vmwgfx/` (recipe `build.py`,
seam `vmw_port.h`). Compiled **unchanged** from the import:
`vmwgfx_cmd.c` (FIFO create/reserve/commit/bounce/ping, fences, 3D support
test), `vmwgfx_cmdbuf.c` (command-buffer manager: DMA pool, inline headers,
contexts, submission, completion, error recovery, preemption),
`vmwgfx_irq.c` (top half/thread, waiter masks, seqno and fallback waits),
`vmwgfx_fence.c` (fence manager on `dma_fence`, goal interrupts, user fence
objects), `vmwgfx_devcaps.c`, `ttm_object.c`, and the DRM core
`drm_mm.c`, `drivers/dma-buf/dma-fence.c`, `lib/rbtree.c`. The vendored
upstream headers are used as they are; `include/` holds the Linux service
headers (`ciuki_vmwgfx_linux.h` plus one-line `linux/`, `asm/`, `trace/`
headers), searched before the vendored trees, which are system directories
so the glue keeps the kernel's `-Wall -Wextra -Werror`.

Glue (every difference from upstream is listed in
`third_party/linux-vmwgfx-6.1.100/PATCHES.md`):

- `device.c`: read-only preflight; the steps of `vmw_driver_load`,
  `vmw_request_device`, `vmw_device_init`, `vmw_device_fini`,
  `vmw_release_device_*`, `vmw_write_driver_id` and `__vmw_svga_enable`
  that are `static` in `vmwgfx_drv.c` are reproduced in upstream order with
  their line numbers, until a later round compiles `vmwgfx_drv.c` itself;
  the display-unit choice `vmw_kms_init` would make (`vmwgfx_kms.c:1998-2003`
  with the predicates of `vmwgfx_stdu.c:1900-1905` and
  `vmwgfx_scrn.c:930-936`) is computed for `vmw_supports_3d`.
- `port.c`: the Linux services (log, 64-bit division, heap, coherent DMA
  memory and `dma_pool` with `mm/dmapool.c` semantics, idr, SVGA port I/O
  bounded to the claimed 16-port BAR, time, wait/wake with the Linux sleep
  protocol, deferred work, IRQ registration and delivery, dma-buf refusals).
- `pending.c`: refusal stubs (`-ENOSYS`, counted, logged once) for symbols of
  units later rounds compile (TTM `ttm_bo_kmap/kunmap/put`,
  `vmw_bo_create_kernel`, `vmw_mob_placement`, `vmw_execbuf_*`, DRM event
  queue), plus a copy of upstream `vmw_cmd_describe`
  (`vmwgfx_execbuf.c:3609-3651`) because command-buffer error recovery must
  skip exactly the failing command; only its debug-name lookup differs.

Execution model (the nouveau port's, `docs/validation/fx-mesanv.md`, also
fx-gpuplat 4.5/4.7): one port operation at a time under the render3d
reservation; locks are bookkeeping, bit operations on `irqthread_pending` are
atomic because the top half may run in IRQ context. The upstream handler pair
registered by `vmw_irq_install` is delivered either by the owner's interrupt
attachment (`vmw_port_io.irq_attach` + `vmw_port_interrupt`, top half in IRQ
context, thread at the next wait point) or polled at every wait point. Polled
delivery leaves the device's INTx asserted between wait points, so it is only
safe on a masked, unshared line; the owner integration must use the kernel
IRQ framework with fx-gpuplat 4.7's storm guard.

Failure containment (no new panic path): upstream `BUG()` unwinds through a
`__builtin_setjmp` frame armed by every seam entry point, marks the port lost
and returns `-EIO`; a lost port ends every wait at once, never returns DMA
memory to the owner (`vmw_cmdbuf_remove_pool` frees the pool after a failed
`vmw_cmdbuf_idle`; the glue checks idleness first and marks a non-draining
device lost), restores ENABLE/CONFIG_DONE/TRACES and masks the interrupt.
`vmw_device_fini`'s unbounded `while (vmw_read(SVGA_REG_BUSY))` is bounded by
the port's 10 s device-lockup limit. All upstream waits keep their own
timeouts (3 s FIFO space, 10 s command-buffer idle, `VMW_FENCE_WAIT_TIMEOUT`).

Round-1 state of 3D: TTM, the GMR/MOB resource managers and KMS are not
compiled, so `has_gmr = has_mob = false` (upstream's own "No GMR memory
available" outcome) and the display unit is the legacy one; the original
`vmw_supports_3d` therefore answers **false** on every host. The port is not
linked into the kernel image in round 1 (`build.py` docstring): no owner
binds it, and the host tests compile it with the kernel flags.

### S5. Stock QEMU and other hosts (truthful refusal)

QEMU v11.0.0 advertises only `RECT_COPY | RECT_FILL | CURSOR |
CURSOR_BYPASS | CURSOR_BYPASS_2` (`vmware_vga.c:898-911`), reads 0 from
`SVGA_REG_MEM_REGS` and `SVGA_REG_PITCHLOCK` (`:957-961`) and has no
extended FIFO, IRQ mask or 3D. Upstream `vmw_driver_load` refuses such a
device with "Hardware has no pitchlock" (`-ENOSYS`, `vmwgfx_drv.c:1002-1008`)
because neither `SVGA_CAP_DISPLAY_TOPOLOGY`, `SVGA_CAP_PITCHLOCK` nor the FIFO
pitchlock capability exists. `vmw_port_preflight` reproduces that decision
before any write: on the QEMU v11 model it performs two index selects and two
value reads (`SVGA_REG_ID`, `SVGA_REG_CAPABILITIES`), writes no register and
leaves the FIFO untouched, and reports `no_pitchlock` with `svga3d=false`.
The existing native 2D engine stays QEMU's owner and the f7-31 backend's
`no_svga3d` refusal (sections 2 and 9) is unchanged. Hosts with pitchlock but
without SVGA3D (no `SVGA_CAP_3D`, or a legacy hardware version below
`SVGA3D_HWVERSION_WS8_B1`) are refused with `no_svga3d`: the owner keeps its
2D engine; whether the vmwgfx module should also take 2D-only devices for the
DDX's vmwgfx path is decision S11.3.

VirtualBox VMSVGA (3D enabled, pinned source): device caps
`DevVGA-SVGA.cpp:8076-8091` plus `SVGA_CAP_3D` (`:8133`), FIFO caps
`:8137-8143`, hardware version WS8_B1 (`:8482-8483`); with `VMSVGA10` it adds
`SVGA_CAP_GBOBJECTS | SVGA_CAP_CAP2_REGISTER | SVGA_CAP_DX` and the CAP2 bits
(`:8102-8122`). The port loads on both models with command buffers, IRQ mask,
fences and devcaps (legacy FIFO caps block, or the 262 `SVGA_REG_DEV_CAP`
values).

### S6. Host evidence of round 1

`tests/host/test_vmwgfx_port.py` (registered in
`scripts/test/host_kernel_tests.sh`): hashes of the three imports; every one
of the model's 119 protocol numbers checked against the vendored header line
it cites; the i686 kernel object (kernel flags incl. the frame limit, 12
units, only `vmw_port_*` exported, only `memcpy/memset/strlen` and the stack
protector needed, no FPU/SIMD); then 15 scenarios of the unmodified upstream
units against `tests/host/vmwgfx_svga_model.h`, an independent SVGA II model
written from the MIT headers' protocol documentation (register semantics,
SYNC/BUSY/`SVGA_FIFO_BUSY`, fences and `SVGA_FIFO_FENCE_GOAL`,
`SVGA_IRQSTATUS_PORT`, command buffers and device-context commands), with an
optional concurrent host thread because a real host consumes the FIFO on its
own CPU (`vmw_local_fifo_reserve` spins for `SVGA_FIFO_STOP` without a wait
point when the reservation does not fit before it). Scenarios: QEMU v11, no
3D, old hardware version (refusals); VirtualBox legacy synchronous and
asynchronous command buffers (3001 commands in 893 buffers, IRQ-driven);
command-buffer `COMMAND_ERROR` recovery through the upstream work item
(preempt, restart, resume after the failing command); FIFO hosts with
RESERVE, with bounce copies and without IRQ mask (wraps and space waits);
VirtualBox VGPU10 devcaps; attached interrupt line; no DMA pool (upstream
FIFO fallback); load failure; wedged device (bounded waits, lost, DMA
retained); contained `BUG()`. ASan+UBSan with leak detection and UBSan-only
tiers both pass. Model assumptions not stated by a header (a COMMAND_ERROR
stops the context until restarted) are marked in the model.

Findings recorded by these runs (upstream behaviour, not changed):

1. `vmw_generic_waiter_add` writes `SVGA_IRQSTATUS_PORT` and
   `SVGA_REG_IRQMASK` even on a device without `SVGA_CAP_IRQMASK`
   (`vmwgfx_fence.c:178-191`, `vmw_fence_wait` via `vmw_seqno_waiter_add`); such a device
   ignores them.
2. Linux 6.1.100 `SVGA3D_DEVCAP_MAX` is 262 (`svga3d_devcaps.h:354`), Mesa
   21.3.9's is 261 (`svga3d_devcaps.h:444`). Compatible: the winsys sizes its
   array from `DRM_VMW_PARAM_3D_CAPS_SIZE` on guest-backed hosts
   (`vmw_screen_ioctl.c:1128-1140`).
3. `vmw_device_init` leaves `ENABLE|HIDE` set when `vmw_fifo_create` fails
   (no `vmw_device_fini` on that path); the glue restores the saved values so
   the owner's screen returns.

### S7. Services needed from fx-gpuplat (migration of `include/`)

The vmwgfx-local service layer is a round-1 stand-in with the same model as
fx-gpuplat sections 4–6. When `src/kernel/drivers/video/linuxdrm/include`
(fx-gpuplat round 2) exists, the port drops `ciuki_vmwgfx_linux.h`, its
`port.c` services and its copies of `drm_mm.c`/`dma-fence.c`/`rbtree.c`, and
registers `struct linuxdrm_module { "vmwgfx", CG_FAMILY_SVGA (13),
LINUXDRM_SVC_TTM | LINUXDRM_SVC_IRQ }`. Behaviour the shared layer must keep,
proven necessary here: atomic bitops shared with the IRQ top half; Linux
sleep protocol (`schedule_timeout` returns the remaining time after a
wake-up, 0 at the timeout; wake-ups before the sleep return at once) because
`dma_fence_default_wait` and `vmw_fence_wait` loop on it; `wait_event*` end
at once on a lost device; untimed waits bounded; `dma_free_coherent` after a
lost device retains the memory; `BUG()` contained per entry point;
`dma_pool` boundary semantics (64-byte aligned `SVGACBHeader`s, 1 KiB inline
buffers); coherent DMA below 4 GiB charged against the owner's budget; one
legacy INTx vector (`pci_alloc_irq_vectors` with `PCI_IRQ_LEGACY`).

Status after fx-gpuplat round 2 (commit `4776170b9`, merged into
`wt/beta-img53L` after this lane's integration merge started, so not yet in
this worktree; checked 2026-11-25 03:40 CET). The shared layer compiles 18
upstream units of `third_party/linux-drm-6.1.100` on `ciuki_linuxdrm.h`. Eight
of them are also compiled by the vmwgfx port from
`third_party/linux-vmwgfx-6.1.100`, byte-identical (SHA-256 compared):
`drm_mm.c`, `drm_gem.c`, `drm_vma_manager.c`, `dma-fence.c`,
`dma-fence-array.c`, `dma-fence-chain.c`, `dma-resv.c`, `lib/rbtree.c`. The
port cannot move onto the shared header yet: the ten TTM units and
`drm_gem_ttm_helper.c` need services the shared layer adds only in its round 3
(TTM pages and pools, DMA, IRQ), and one module cannot be compiled against
two service headers. Until then the vmwgfx combine keeps every symbol but
`vmw_port_*` local, so both objects can be linked into one kernel without a
clash (the code is duplicated). At the move, the port takes those eight
units, its DRM core subset (`drm_adapter.c`) and its services from the
shared layer, and its vendored copies of the eight files go. The Gallium side
already uses fx-gpuplat's personality (S8).

### S8. Gallium svga + winsys (round 2: built and registered)

The svga pipe driver (`libsvga`, 57 units) and the svga/drm winsys
(`libsvgadrm`, 13 units) are compiled unchanged from the shared MG21 tree
(`third_party/mesa-21.3.9`; the lane copy `mesa-21.3.9-svga` is gone) by
`sdk/gallium/build.py`, from manifest entries re-derived from a meson build
with `-Dgallium-drivers=swrast,svga`, and linked into the one Gallium module
(`libciuki-gallium.so` on the host). The module's exports do not change: the
11 `cm_*` functions and, since fx-gpuplat round 2, the 17 `cm_device_*`
functions of `sdk/mesa/device.h`.

Family `CG_FAMILY_SVGA` (13, `sdk/gallium/svga.c`, registered in
`families.c`). `screen_create` is Mesa's static vmwgfx target
(`src/gallium/auxiliary/target-helpers/drm_helper.h:237-253`,
`pipe_vmwgfx_create_screen`): `svga_drm_winsys_screen_create(fd)` then
`svga_screen_create(sws)`, with the descriptor that the module's libdrm
personality opens for the display (`cg_drm_open`). Before it the family checks what the pipe
loader checks (`pipe_loader_drm.c:141-158` → `loader.c:102-117`: kernel driver
name `vmwgfx` from `drmGetVersion`) and refuses vmwgfx older than 2.17: below
that `vmw_svga_winsys_host_log` (`vmw_msg.c:451-466`, from
`svga_screen.c:853-872`) uses the VMware backdoor port from user mode, which
the module must never execute; Linux 6.1.100 vmwgfx is 2.20
(`vmwgfx_drv.h:58-60`). Glue differences: no `debug_screen_wrap`
(environment-selected wrappers, not in the core link); the winsys is
destroyed when `svga_screen_create` fails (upstream leaks it,
`svga_screen.c:1127-1130`); `sws->have_coherent` is cleared before the screen
is created. The winsys sets it for every vmwgfx >= 2.16
(`vmw_screen_ioctl.c:1142-1143`), and the driver would then create
persistently mapped buffers as coherent surfaces
(`svga_screen.c:366-367`, `svga_resource_buffer_upload.c:193-199`). The port
refuses those: there is no write-protect dirty tracking of client mappings
yet (`vmwgfx_page_dirty.c` is not compiled, fx-gpuplat D2). This is decision
S11.14.

Descriptor lifetime: the family keeps the personality's descriptor until
after the screen's own `destroy`, as upstream's pipe loader does
(`dri_screen.c:497-509`, then `pipe_loader_drm.c:240-249` closes the
descriptor). It wraps `screen->destroy` for that; the frontend and
`struct cg_family` stay unchanged. The winsys `dup()`s the descriptor
(`vmw_screen.c:153`), and the personality names a device by the file
identity that every duplicate shares, forgetting it at `cg_drm_close`. The
personality also keeps the `cm_display` pointer it is given, while the
frontend passes `cm_create`'s argument, which need not outlive the screen.
Each screen therefore owns a copy of the display (finding F-G1 for
fx-gpuplat, S13.9).

The winsys' refusals are upstream's: `vmw_dri1_check_version` (vmwgfx ≥ 2.1,
`vmw_screen_dri.c:68-89`), "No 3D enabled" when `DRM_VMW_PARAM_3D` is 0
(`vmw_screen_ioctl.c:1013-1020`), `GET_3D_CAP`/caps parsing failures
(`:1193-1207`). The legacy branch (no `SVGA_CAP_GBOBJECTS`) asks
`MAX_SURF_MEMORY` and the FIFO caps block (`:1148-1166`); the guest-backed
branch asks `MAX_MOB_MEMORY` (which makes the DRM file `gb_aware`,
`vmwgfx_ioctl.c:88-89`), `MAX_MOB_SIZE`, `DX`, `HW_CAPS2`, `SM4_1`, `SM5`,
`3D_CAPS_SIZE` (`:1054-1147`).

libdrm personality: fx-gpuplat's one personality of the module
(`sdk/gallium/libdrm.c`, `cg_drm.h`, `drm_platform.h`, `drm_wire.c`;
gpu-platform-complete.md 7.4 and its round-2 amendment N2). The lane's own
interim `drm_personality.c` (fake descriptors, archive-time symbol renames)
is gone. The winsys needs `drmCommandRead`, `drmCommandWrite`,
`drmCommandWriteRead`, `drmGetVersion`, `drmFreeVersion`,
`drmPrimeHandleToFD` and `drmPrimeFDToHandle` (nm of the built objects), all
implemented there with libdrm 2.4.110 semantics. Its descriptor is a real
one (host: `memfd_create`; CiukiOS: `/dev/dri/card0`), so the winsys'
`fstat`, `os_dupfd_cloexec` and `close` (`vmw_screen.c:138`, `:153`, `:190`,
`:207`) run unchanged. Its buffer-object mappings (`os_mmap`/`os_munmap`,
`vmw_screen_ioctl.c:691`, `:664`, `:717`) are bound to `cg_drm_mmap`/
`cg_drm_munmap` by the forced include `drm_platform.h` in every `libsvgadrm`
unit (`build.py LIBRARY_FORCED_INCLUDES`, listed in
`third_party/mesa-21.3.9/PATCHES.md`). Every request travels on the
display's channel `cm_display.ioctl(opaque, request, argument,
_IOC_SIZE(request))` with the Linux request number unchanged. A BO mapping
is `CG_DRM_IOCTL_MAP` (`struct cg_drm_map {offset, bytes, prot, pad,
address}`) and `CG_DRM_IOCTL_UNMAP` (`struct cg_drm_unmap {address,
bytes}`) on the same channel. On CiukiOS the channel is the device registry's
`CONTROL_REF` wire (`drm_wire.c`, `sdk/mesa/device.c` buffer-object device),
and the kernel side of MAP is `vmw_port_map` (S13.4).

Presentation (interim; fx-gpuplat D3 and S11.2 open, KMS units not compiled):
the colour resource is read back through the driver's own transfer path
(`texture_map(PIPE_MAP_READ)`, a `SURFACE_DMA` from the host surface into a
guest buffer) and copied by the CPU into the `cm_display` plane,
bounds-checked like the softpipe family. A device-rendered frame reaches the
display, but not by a GPU present. A buffer-object display of
`sdk/mesa/device.c` has no plane, so there present answers `-EINVAL` until
the kernel side of `CG_DRM_IOCTL_PRESENT` (gpu-platform-complete.md 4.8,
fx-gpuplat round 3) or D3 provides a GPU present.

Host evidence (round 2): `tests/host/test_gallium_svga.py` covers both
libraries in the ASan/UBSan and plain tiers: the winsys' libdrm calls all
resolved by the personality, its mappings bound to `cg_drm_mmap`/`munmap`
with no `mmap`/`munmap` of its own, and the module exports. It drives the
family through `cm_create` against a recording channel: no channel, wrong
driver, vmwgfx 2.16, no 3D ×40 (the process's open descriptors equal before
and after), legacy and guest-backed 3D up to `GET_3D_CAP`, each with its
exact request sequence. The personality's own tests are fx-gpuplat's
(`tests/host/test_linuxdrm.py`). End to end through the vmwgfx port: S13.8.

### S9. 2D: xf86-video-vmware 13.4.0, legacy path (round 2)

Recipe `src/kernel/drivers/video/vmwaresvga/ddx/build.py`, port
`third_party/xf86-video-vmware-13.4.0/ciuki/` (`vmware_port.h`). The nine
legacy sources of `vmware_drv_la_SOURCES` are compiled as they are,
`vmware.c` through `ciuki/gen/vmware.c` (PATCHES.md items 5–8, exact-match
insertions, nothing removed); one i686 object exporting only the 24
`vmware_port_*` symbols. The vmwgfx path is refused at build time, by
upstream's own logic: without libdrm and xatracker (`configure.ac:116-128`)
`BUILD_VMWGFX` is never defined (`:151-153`), so `vmware_bootstrap.c:296-300`
hooks `vmwlegacy_hookup` and `:232-258` logs "Driver was compiled without KMS-
and 3D support." before the legacy `VMWAREPreInit`. 3D stays with the vmwgfx
kernel port and Gallium, never with this DDX.

What the legacy path does on the device: ID negotiation, capabilities, host
depth/bpp, FIFO set-up (`VMWAREInitFIFO`), mode registers (`VMWAREModeInit`,
`PITCHLOCK` written only when offered, `GUEST_ID` = Linux), topology and
VMware Xinerama with `SVGA_CAP_DISPLAY_TOPOLOGY`/`MULTIMON`, ShadowFB damage →
`SVGA_CMD_UPDATE` (with the FIFO on the host no longer traces the framebuffer,
`svga_reg.h:1059-1062`: the presenter reports every rectangle it draws
through `vmware_port_damage_begin/_end`), the hardware cursor through cursor
bypass (`DEFINE_CURSOR` AND/XOR, `DEFINE_ALPHA_CURSOR` with
`SVGA_CAP_ALPHA_CURSOR`), palette registers for depth 8, VGA state through
vgaHW, LeaveVT/CloseScreen restoring the saved registers. It has **no 2D
acceleration** (13.4.0 dropped XAA): fills and copies are CPU writes plus
`SVGA_CMD_UPDATE`, where the native `engine.c` uses `RECT_FILL/COPY` today.
No interrupt, no bus mastering, no guest memory.

Stock QEMU v11: the legacy path needs no pitchlock (`vmware.c:881-882`), so 2D
works on `-vga vmware` while the vmwgfx port refuses (S5). Bounds and
failures: `vmwareWaitForFB`'s unbounded `SVGA_REG_BUSY` loop is one
supervised xddx engine wait (item 4, 0.5 s, then `engine_timeout` latches and
FIFO work is refused); a refused FIFO or framebuffer mapping ends
ScreenInit/EnterVT with the registers restored (item 5). FIFO hand-over to the
vmwgfx port (S3): `vmware_port_fifo_release` (drain proof, `VMWAREStopFIFO`,
everything else `-EBUSY` while lent) and `vmware_port_fifo_reclaim`
(`VMWAREInitFIFO`, then cursor redefinition and a full update).

Upstream findings: `VMWAREPreInit` saves the VGA state before
`hwp->IOBase` is set (`vmware.c:376` vs `:1394`), so its CRTC/status accesses
hit ports 04h/05h/0Ah of the ISA DMA controller: fixed in the view (item 8,
decision S11.10); `VMWARESave` saves the cursor registers only once
`hwCursor` is set (kept); `ModeReg.svga_reg_id` is never set (kept);
`DEFINE_CURSOR` carries a reserved `MOUSE_ID` of 1 (kept); the driver frees
option strings (xddx now hands out heap copies). xddx gained, once for every
port: ShadowFB damage hooks, the cursor record shown to `UseHWCursor`, the ARGB
cursor, three link-time hooks with weak defaults, the dix extension registry,
binary32 soft-float (`vmwaremodes.c:136-137`), and two fixes found by ASan
(cursor-record double free, option-string ownership); `docs/design/xddx.md`
needs those lines (S11.11).

Host evidence: `tests/host/test_vmware_ddx.py` (13 scenarios, 5845 checks
against an independent SVGA II 2D model with 84 cited protocol numbers, in
the 64-bit ASan/UBSan and the 32-bit soft-float build with equal
register-sequence digests; i686 object audit); every other DDX port's tests
still pass. Not wired into the kernel image: the owner glue
(`vmwaresvga/ddx.c`, as `mach64/ddx.c`) and the registry nomination follow
decision S11.3.

### S10. Round plan

1. Round 1 (done): contract, imports, transport port (S4), host model and
   tests (S6), truthful QEMU refusal (S5).
2. Round 2 (done, S13; the directive's round-2 list): the shared MG21 tree
   instead of the lane copy; the whole vmwgfx module (`vmwgfx_drv.c` probe/
   remove, TTM 6.1.100, VRAM/GMR/MOB/system managers, GEM, fences, resources,
   execbuf verifier, the `vmw_ioctls[]` table) with a client seam; the svga
   Gallium family and winsys (S8) on fx-gpuplat's libdrm personality; the
   xf86-video-vmware legacy DDX on xddx (S9); host tests of each and end to
   end (S13.8).
3. Round 3: move onto fx-gpuplat's `linuxdrm` as its round 3 lands (TTM, DMA,
   IRQ services; S13.6), deleting the port's `include/`, `port.c` services and
   `drm_adapter.c`; the owner integration: `vmwaresvga/ddx.c` and the registry
   nomination (S11.3), the FIFO hand-over (S3) between the DDX and
   `vmw_port_create/destroy`, the render3d service binding (`vmw_port_open/
   ioctl/map` behind `CIUKI_R3D_DRM CONTROL_REF`, the D2 client mappings),
   the kernel IRQ attachment; then `scripts/build_kernel.py` links the
   objects (today the vmwgfx object is compiled, staged, not linked).
4. Round 4: the ciuki-i686/PE profile of the svga libraries (fx-gpuplat round
   4), WGL through `opengl32`, a GPU present per S11.2/D3 (KMS units or a
   surface-to-screen blit), replay of real Mesa command streams; the lead's
   QEMU smoke (`-vga vmware`: DDX 2D, vmwgfx `no_pitchlock`) and hypervisor
   evidence on VirtualBox (legacy, VGPU10) and VMware.
5. Round 5: retire the f7-31 direct backend once the complete stack is
   admitted.

### S11. Decisions needed

1. **Guest-memory DMA by the virtual device** (round 1, still open; now
   exercised): command buffers, GMR2 page lists, MOB page tables and object
   tables hand guest pages to the device. Proposed: allowed for this family
   only, pages from the owner's pinned DMA service, retained on a lost device
   (as implemented, S13.5).
2. **Presentation with TRACES off** (S3): the DDX legacy path's damage →
   `SVGA_CMD_UPDATE` for 2D (S9); for 3D frames the interim CPU readback
   (S8) until a GPU present (KMS units as mode provider per fx-gpuplat D3, or
   a screen-object/`SURFACE_DMA`-to-framebuffer blit). Confirm.
3. **2D owner on SVGA II**: the DDX everywhere (upstream behaviour, no 2D
   acceleration: CPU writes + `SVGA_CMD_UPDATE`), or `engine.c` where the
   device offers `RECT_FILL/COPY` (QEMU) and the DDX on VirtualBox/VMware.
   Proposed: the DDX everywhere, measured on the presenter path before
   admission.
4. **Placement of the service layer** (S7, S13.6): confirmed direction is
   fx-gpuplat's `linuxdrm`; until its round 3 (TTM/DMA/IRQ) lands the port
   keeps its own layer and `drm_adapter.c` (listed in PATCHES.md).
5. **`vmwgfx_msg.c`** (backdoor): refused as upstream does without a
   hypervisor channel (S13.1); the Gallium family refuses vmwgfx < 2.17 so the
   user-mode backdoor never runs. Confirm both.
6. **Beta targets**: VirtualBox legacy and VGPU10 and VMware (unchanged).
7. **VRAM buffer objects and client mappings** (fx-gpuplat D2): on legacy
   (non-guest-backed) hosts vmwgfx moves DMA buffers into VRAM at validation
   (`vmw_vram_gmr_placement`); `vmw_port_map` then reports the BO's own BAR1
   aperture range (`iomem`). Proposed for this family: allow the client
   mapping of exactly that range (it is the hypervisor's memory, no
   register), revoked on every move; alternative: D2's RAM shadow.
8. **Staged object in the canonical build**: `scripts/build_kernel.py`
   compiles and combines the vmwgfx port (kernel flags, exports checked) but
   does not link it until an owner binds it; this also keeps
   `test_display_driver_model.py`'s complete build graph true. Confirm, or
   drop the step and exempt the recipe in that test.
9. **Upstream patch P1** (`vmw_bo_default_destroy` releases the GEM base):
   the only change to Linux code (PATCHES.md); confirm.
10. **DDX item 8** (VGA I/O base before the save, an upstream defect): keep
    the fix in the view, report upstream.
11. **xddx contract**: the new xddx entry points need their line in
    `docs/design/xddx.md` (the shared layer's design, not this lane's).
12. **EXECBUF errors seen by Mesa**: the upstream winsys aborts the client
    process on any `EXECBUF` error and retries forever on `-EBUSY`
    (`vmw_screen_ioctl.c:570-578`). Proposed: a lost port answers `-EIO` (the
    client ends, the OS and the 2D owner stay), never `-EBUSY` indefinitely.
13. **Mesa TGSI over-read** (`st_glsl_to_tgsi.cpp:6705`, S13.9): proposed to
    keep upstream unpatched, because the 32 bytes read stay in the caller's
    frame and are never used, and to build `st_program.c` without ASan stack
    redzones in the sanitizer tier only (`build.py UNIT_SANITIZE`, shared
    with fx-gpuplat). The alternative is a one-line listed patch that copies
    only the caller's array size.
14. **`have_coherent` cleared by the svga family** (S8): proposed until the
    port has dirty tracking of client mappings (fx-gpuplat D2, then
    `vmwgfx_page_dirty.c`). Coherent buffers then return as upstream has
    them.

### S12. Evidence each piece needs

| Piece | Host (lane) | QEMU (lead) | Hypervisor (lead/testers) |
| --- | --- | --- | --- |
| Imports, hashes, citations | done, `test_vmwgfx_port.py`, `test_vmware_ddx.py`, `test_gallium_svga.py` | — | — |
| Transport, fences, IRQ, command buffers, recovery | done against the model (S6) | — | serial log of the `vmw_port_*` bring-up once an owner binds it |
| Whole module: probe/remove, TTM/GMR/MOB, otables, resources, execbuf verifier, clients | done against the model (S13.7) | refusal smoke | VirtualBox legacy + VGPU10, VMware: 3D scenes, `vmw_port_*` log |
| Stock-QEMU refusal | done (QEMU v11 model) | `-vga vmware` boot smoke: `no_pitchlock`, 2D owner unchanged, image SHA-256 | — |
| Gallium svga family on fx-gpuplat's personality | done (refusals and protocol, S8; end to end with every part sanitized, S13.8) | — | GL applications on VirtualBox/VMware |
| DDX legacy 2D | done (S9) | `-vga vmware` 2D through the DDX after owner integration | modes, cursor, damage, DOS switch |

### S13. Round 2: the whole vmwgfx module (2026-11-25)

Written 2026-11-25 (`date`: 02:30–03:10 CET) for the directive's Round 2;
S7, S8, S13.6, S13.8 and S13.9 revised 03:40–03:50 CET after the alignment
with fx-gpuplat round 2.

#### S13.1 What is compiled and how it starts

`build.py` compiles 50 upstream units unchanged (31 vmwgfx units, 10 TTM
units, `drm_mm.c`, `drm_gem.c`, `drm_vma_manager.c`, `drm_gem_ttm_helper.c`,
`dma-fence.c`, `dma-fence-array.c`, `dma-fence-chain.c`, `dma-resv.c`,
`lib/rbtree.c`) and the glue (`port.c`, `drm_adapter.c`, `pending.c`,
`device.c`); `vmwgfx_bo.c` through patch P1 (applied to a copy,
PATCHES.md). Not compiled: the KMS display units, `vmwgfx_msg.c`, the
Linux client-mmap path (`vmwgfx_ttm_glue.c`, `vmwgfx_page_dirty.c`,
`ttm_bo_vm.c`); `pending.c` answers their entry points as upstream answers
an absent feature (PATCHES.md "Not compiled"). The i686 object (kernel flags,
4 KiB frame limit) exports 18 `vmw_port_*` symbols and needs only
`memcpy/memset/strlen` and the stack protector.

Bring-up is Linux's own: `vmw_port_create` (after the read-only preflight of
S5, plus the new `fifo_mapping` refusal) sets the module parameter
`force_coherent=1`, runs the `module_init` of `drm_module_pci_driver`,
matches the owner's function against `vmw_pci_id_list` and calls
`vmw_probe` (`vmwgfx_drv.c:1610-1652`): `devm_drm_dev_alloc`,
`vmw_driver_load` (`:845-1159`: TTM device, VRAM range manager over BAR1,
GMR and MOB id managers, system manager, IRQ, fence manager, devcaps,
display-unit choice, `vmw_request_device` with FIFO, command buffers, object
tables and the dummy query BO, driver id), `drm_dev_register`,
`vmw_svga_enable`. The glue then pins the owner's scanout at the start of
VRAM (S3; as the legacy unit pins its framebuffer). `vmw_port_destroy`
refuses while a client file is open, waits for the device to go idle (S13.5),
calls `vmw_remove` and releases the device.

Measured on the model: VirtualBox legacy → GMR2 present, screen-object
display unit, `vmw_supports_3d` **true** (round 1: false); VirtualBox VGPU10
→ GMRs and MOBs, six object tables set through `SET_OTABLE_BASE64` on
validated page tables, screen-target unit, shader model SM_5_1X from the
model's devcaps, `vmw_supports_3d` true; QEMU v11 and the no-3D/old-3D
profiles still refused before any write.

#### S13.2 TTM, GMR, MOB

Memory types as upstream sets them: `TTM_PL_VRAM` (range manager over all of
BAR1; the owner's scanout is a pinned BO at offset 0, so nothing else lands
there), `VMW_PL_GMR` and `VMW_PL_MOB` (id managers bounded by the device's
`GMR_MAX_IDS`/`GMRS_MAX_PAGES` and MOB memory), `VMW_PL_SYSTEM`, and TTM's
system/TT pages. Pages come from the owner's coherent DMA service below
4 GiB (`force_coherent`; single pages get a `struct page`, the pool uses
order 0), TTM's global limit is the owner's RAM budget (`si_meminfo`), and
there is no swap (`ttm_bo_swapout` cannot move pages out). Facts the tests
pinned down: a new `vmw_vram_sys_placement` BO stays in system pages (TTM
6.1's `ttm_resource_compat` accepts the busy placement), and moves into VRAM
or a GMR only at validation; a GMR is bound with `DEFINE_GMR2` +
`REMAP_GMR2` (PPN64 on the 64-bit host build, PPN32 on i686, where
`VMW_PPN_SIZE` is 4); MOB page tables use `SVGA3D_MOBFMT_PT64_*` on LP64
and `PT_*` on ILP32 for the same reason. Both are exercised: the runner's
`--m32` tier builds the module and the model for 32-bit (ILP32, as the i686
kernel) and the scenarios assert that it uses only PPN32 remaps and `PT_*`
tables, the 64-bit tiers only PPN64 and `PT64_*`.

#### S13.3 Resources and the command verifier

Contexts (legacy: `CONTEXT_DEFINE` at creation; guest-backed:
`DEFINE_GB_CONTEXT` + `BIND_GB_CONTEXT` to a backup MOB at first
validation; DX contexts with cotables), surfaces (legacy `SURFACE_DEFINE`;
guest-backed `DEFINE_GB_SURFACE_*` + `BIND_GB_SURFACE`), shaders, views,
stream output and the binding tracker are upstream's resource code; every
client command stream goes through upstream `vmw_execbuf_process`: the copy
into a kernel bounce buffer, the per-command table (`vmw_cmd_entries[]`:
size, user-allowed, guest-backed/legacy gating), handle → device-id
translation, buffer validation and relocation (`SVGAGuestPtr`/MOB ids
patched after TTM placement), fencing (`drm_vmw_fence_rep` to the caller).
Nothing a client sends reaches the device before that verifier has accepted
the whole stream (host scenario `verifier`).

#### S13.4 Clients (the thin seam; fx-gpuplat D2)

`vmw_port_open(port, pid, master)` is the DRM file open on the primary
(master: the lease holder) or render minor; `vmw_port_close` the release
(every GEM handle, TTM base object, fence and resource of the file);
`vmw_port_ioctl` one ioctl with Linux v6.1.100 `drm_ioctl` semantics on the
module's `vmw_ioctls[]` (the kernel's copy of the argument is the
`copy_from_user/copy_to_user` window of `drm_ioctl`, every embedded pointer
goes through the caller's accessors); `vmw_port_map` resolves a BO's
`map_handle` to its pages (`vmw_bo_vm_lookup` + the steps of
`ttm_bo_vm_fault_reserved` for the whole object; `-EACCES` without a handle in
that file), or to its own aperture range with `iomem` set when the BO is in
VRAM (decision S11.7). Every TTM move or release calls the owner's `unmap`
(`ttm_bo_unmap_virtual` → `unmap_mapping_range`), and the owner maps again
on the client's next access, as Linux faults the pages in again.

#### S13.5 Failure containment added in round 2

Preflight `fifo_mapping` (an owner mapping smaller than `SVGA_REG_MEM_SIZE`
is refused before any write); the registers the owner left are restored when
the probe fails or `BUG()`s (`vmw_device_init` would leave `ENABLE|HIDE`);
upstream's unbounded `SVGA_REG_BUSY` spin in `vmw_device_fini` is bounded in
the I/O service (upstream code unchanged); before `remove` the device must go
idle within upstream's own 10 s bound, else it is marked lost so no guest page
it may still access is freed (`vmw_cmdbuf_remove_pool` frees after a failed
idle, TTM frees GMR/MOB-bound pages at release); `BUG()` anywhere in the
module is contained per entry point (round 1). Host scenarios `wedged`,
`bug`, `loadfail`, `client-exit` (an open file blocks unload; a client that
exits with everything held is cleaned up by the file release).

#### S13.6 Alignment with fx-gpuplat's `linuxdrm` (its round 2, committed)

The seam mirrors `src/kernel/drivers/video/linuxdrm/linuxdrm.h` as committed
in fx-gpuplat round 2 (`4776170b9`; re-read 2026-11-25 03:40 CET, not yet
merged into this worktree): `vmw_port_io` ↔
`linuxdrm_platform` (alloc/free, now_ns, delay, step, log, DMA pages, unmap),
`vmw_port_config` ↔ `linuxdrm_owner` (PCI identity, BARs and mappings, IRQ,
RAM budget), `vmw_port_open/close/ioctl` ↔ `linuxdrm_open/close/ioctl`
(same argument-window rule; `linuxdrm_ioctl_out` corresponds to the port
writing the `_IOC_OUT` bytes back into the kernel copy), `vmw_port_poll` ↔
`linuxdrm_poll`, the probe through the module's own `pci_driver` ↔
`linuxdrm_module.probe`/`remove`. The module would register as
`{ "vmwgfx", CG_FAMILY_SVGA, &driver, NULL, LINUXDRM_SVC_GEM |
LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM | LINUXDRM_SVC_IRQ }`; `linuxdrm`'s
round 2 provides GEM, files, ioctl dispatch and fences but not yet TTM, DMA or
IRQ (its round 3), so the port keeps its own layer for now. Thin adapter that
goes away then: `drm_adapter.c` (PATCHES.md items 13–16), `include/` and the
`port.c` services. Already aligned: PRIME refused and `DRM_CAP_PRIME`
answered 0, `GEM_FLINK/OPEN` absent from the core table, the KMS client
capabilities refused, `BUG()` and hung waits unwound to the entry point.
Differences to settle then: `linuxdrm` renames upstream's `struct drm_driver`
(`drm_driver_linux`); the port compiles it under its own name because no
CiukiOS header is included by the Linux side. `linuxdrm_open` takes `render`
where `vmw_port_open` takes `master` (opposite polarity of one flag), and
`linuxdrm_ioctl` names the caller's argument with a 32-bit address where
`vmw_port_ioctl` takes 64 bits (the LP64 host harness needs them; the i686
kernel passes 32). The duplicated upstream units and the plan for them are
in S7. On the Gallium side the lane uses fx-gpuplat's personality
(`sdk/gallium/libdrm.c`) and has no personality of its own (S8).

#### S13.7 Host evidence (round 2)

`tests/host/test_vmwgfx_port.py` (default ASan+UBSan+LSan, `--ubsan`, and
`--m32`, the 32-bit ASan+UBSan build):
import hashes (Linux 155 files, xf86-video-vmware 89, the 125 svga files of
the shared Mesa tree), 160 model protocol numbers against the header lines
they cite, the i686 object (50 upstream + 4 glue units), and 19 scenarios:
the 15 of round 1 re-based on the real probe (`vbox`/`gb` now expect
`vmw_supports_3d` true and the object-table commands) and

- `gb-client` (VGPU10): `GET_PARAM` incl. the gb_aware switch of
  `3D_CAPS_SIZE`, `GET_3D_CAP` equal to the device's devcaps, a 3-page BO
  allocated, mapped (system pages, zeroed) and written by the client, no
  mapping from a file without a handle (`-EACCES`), a context and a
  guest-backed surface, `EXECBUF` of `SETRENDERTARGET` + `CLEAR` (the device
  sees the context id the module defined, not the client handle), the
  context and surface defined and bound to backup MOBs on validated page
  tables, the fence waited, everything destroyed on release; at unload no
  MOB lives on the device and all six object tables are cleared;
- `legacy-client` (VirtualBox legacy, 4 MiB VRAM of which 3 MiB scanout):
  two BOs created in system pages and mapped; `SURFACE_DMA` from each:
  validation moves one into the free VRAM (data copied, re-mapped as the
  aperture range, `iomem`) and binds the other as a GMR2 (page list
  validated by the model), each move revoking the client mapping; context,
  surface and GMRs destroyed on release;
- `verifier`: unheld surface and context handles, a header overrunning the
  stream, a 2D command a client may not send, an unreadable stream, an ioctl
  number of the wrong size, the backdoor `DRM_VMW_MSG`, PRIME export and a
  master-only ioctl from a render client are all refused and nothing reaches
  the device; `DRM_IOCTL_VERSION` answers vmwgfx 2.20.0;
- `client-exit`: an open file blocks unload, a client exiting with a context,
  a surface, a BO and an unreferenced fence is cleaned up by the release.

The model gained (header lines cited) GMR2 define/remap with page validation,
`SET_OTABLE_BASE(64)`, `DEFINE_GB_MOB64`/`DESTROY_GB_MOB` with page-table
walks (all `SVGAMobFormat`s), bind checks and `SURFACE_DMA` guest-pointer
checks against the framebuffer or a defined GMR. `tests/host/
test_display_driver_model.py` passes again (the staged recipe, S11.8).

#### S13.8 End to end: Gallium svga → personality → vmwgfx port → model

`tests/host/test_gallium_svga_e2e.py` links three parts into one host
process. (1) The Gallium module (`libciuki-gallium.so`) with Mesa 21.3.9
st/mesa, the svga driver and winsys and fx-gpuplat's libdrm personality,
exporting only `cm_*`/`cm_device_*`. (2) The Linux 6.1.100 vmwgfx port
(`libvmwgfx_port.so`, the recipe's 54 units, only `vmw_port_*` exported).
(3) The SVGA II model of `vmwgfx_svga_model.h` behind the port's owner
services. All three run under ASan, UBSan and LSan; `--plain-module` links
the module's plain tier. `tests/host/gallium_svga_e2e_test.c` is the kernel
transport: `cm_display.ioctl` hands DRM requests 1:1 to `vmw_port_ioctl`
(the argument copied in, its `_IOC_READ` bytes copied back, embedded user
pointers read and written through the caller's accessors), and
`CG_DRM_IOCTL_MAP` to `vmw_port_map`. All guest memory is one memfd. A
client mapping maps each page of the object (`MAP_SHARED|MAP_FIXED`) into
one reserved range, so the winsys, the port and the device model see the
same bytes. A revocation by the port (TTM move or release) makes the range
inaccessible, and the next access maps the object again through
`vmw_port_map` from a SIGSEGV handler, as `ttm_bo_vm_fault` would.

Two scenarios, each `cm_create` → `glClear` + one `GL_TRIANGLES` →
`cm_swap` → `glFinish` → `cm_destroy`:

- **VirtualBox VMSVGA10 (VGPU10, guest-backed):** Mesa reports `SVGA3D;
  build: RELEASE`, GL 4.0 compatibility. 23 kernel requests create the
  screen and context, 19 more draw and present (6 `EXECBUF`, all accepted by
  the upstream verifier). The device receives `DX_DEFINE_CONTEXT`,
  `DX_BIND_CONTEXT`, `DX_CLEAR_RENDERTARGET_VIEW` with the cleared colour
  (1, 0.25, 0, 1), two or more `DX_DEFINE_SHADER`, a `DX_DRAW`, and the
  present's `SURFACE_DMA` (`SVGA3D_READ_HOST_VRAM`) into a guest buffer. 24
  MOBs are live at the frame, 5121 guest pages are checked by the model,
  and there are 6 client maps, 6 revocations and 1 re-fault.
- **VirtualBox legacy VMSVGA (host-backed, GMR):** GL 2.1 with a Z16 visual.
  For 24/8 the frontend asks only `PIPE_FORMAT_Z24_UNORM_S8_UINT`
  (`frontend.c` `visual_of`), while Mesa's VGPU9 table offers
  `S8_UINT_Z24_UNORM`, `X8Z24` and `Z16` (`svga_format.c`), so Z16 is the
  visual both accept. 15 + 14
  requests, 6 `EXECBUF`; the device receives `SVGA_3D_CMD_CLEAR` with the
  packed colour `0xffff4000`, `DRAW_PRIMITIVES` and the present's
  `SURFACE_DMA`; 4102 guest pages are checked.

In both scenarios the presented plane equals, byte for byte, the guest
buffer that the last `SURFACE_DMA` names. The model does not rasterize, so
this checks the present path, not pixel colours. The guard bytes around the
plane stay intact. At teardown every client mapping has been unmapped by
the winsys, and no MOB, GMR, heap block or DMA page remains. The device
caps come from a per-scenario fixture that cites `svga3d_devcaps.h`: DX
format indices with the upstream operation mask, SM 4.1, no MSAA. Rendering
results depend only on the verified command streams.

The harness also found that the coherent-buffer path must stay off (S8,
S11.14), and an upstream over-read in Mesa's TGSI translation (S13.9).

#### S13.9 Findings and gaps

Upstream finding (Mesa 21.3.9): `st_translate_fragment_program` passes its
`inputMapping[VARYING_SLOT_MAX]` (`st_program.c:1058`) to
`st_translate_program`, which copies `VARYING_SLOT_TESS_MAX` bytes from it
(`st_glsl_to_tgsi.cpp:6669`, `:6705`). That is 32 bytes past the array on
every TGSI fragment program; ASan reports `stack-buffer-overflow`,
`READ of size 96`, at the svga family's first `glClear`. The bytes land in
the copy's patch-varying slots, which a fragment program never indexes.
The defect came with "st: Fix 64-bit vertex attrib index for TGSI path"
(staging/21.3,
<https://lists.freedesktop.org/archives/mesa-commit/2021-October/125233.html>).
softpipe takes NIR and never reaches it. Handling: decision S11.13.

Finding F-G1 (fx-gpuplat's personality): `cg_drm_open` and `cg_drm_mmap`
store the `cm_display` pointer they are given, and `cg_drm_munmap` later
calls through the stored pointer. The frontend passes `cm_create`'s argument
to `screen_create`, so a caller whose display does not outlive the screen
leaves a dangling pointer. The svga family passes its own copy (S8). A copy
inside the personality would fix it for every family; that is the
personality's owner's call.

Upstream findings (Linux 6.1.100): P1 (kernel-BO fence list leak at unload,
fixed by the listed patch); `ttm_pool_alloc` evaluates `__fls(0)` in its loop
step (harmless, the service returns 0); TTM 6.1 keeps new VRAM-preferring BOs
in system memory until validation (recorded, upstream behaviour);
`vmw_kms_init` failing would fail the whole load (KMS is not optional
upstream; the port's choice-only `vmw_kms_init` cannot fail). Gaps: the
32-bit runs are ILP32 host code, not the kernel's freestanding i686 object
running (that object is compiled and audited only); `vmw_port_map` of VRAM
depends on S11.7; KMS, cursor snooping consumers and
fence events have no CiukiOS reader yet; no owner binds the port.
