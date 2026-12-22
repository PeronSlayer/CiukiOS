# Intel740 renderer in Mesa 6.5.3: changes relative to upstream

Owner decision 2026-11-26 (dev diary 2026-11-26-01): families without a complete historical open
renderer are completed inside Mesa 6.5.3, every CiukiOS addition listed here. Mesa 6.5.3 has no
`drivers/dri/i740`; the pinned archive (`third_party/mesa-6.5.3-historical`, SHA-256 checked by
`sdk/mesa-historical/build.py`) is used unchanged (one listed upstream fix in the build copy,
item 20). The instruction grammar is `docs/design/i740-3d-commands.md` (derived from Intel's
PV4.0 Windows 98 driver for interoperability; no vendor code or tables).

## CiukiOS additions (new files, MIT)

1. `i740_hw.h`: instruction encoder (flush, registers, colour/depth/fog/texture records, palette and
   stipple loads, 2D fill and copy, primitives), the D3DTLVERTEX vertex packing and the texture strip
   layout (`i740_tex_level_bytes`, `i740_tex_byte`, `i740_tex_store`). Shared with the kernel tests.
2. `i740_context.c` / `i740_context.h`: the renderer. Its structure follows the same-era upstream
   Mesa 6.5.3 drivers without copying them: context creation on the core modules (swrast, vbo, tnl,
   swrast_setup) as `i810context.c`; hardware vertices through upstream `tnl/t_vertex.c`
   (`_tnl_install_attrs` with `EMIT_4F_VIEWPORT`, `EMIT_4UB_4F_BGRA`, `EMIT_1UB_1F`, `EMIT_2F`) as
   `savagetris.c`; tnl render callbacks for points, lines, triangles and quads; software rasterisation
   through `_swsetup_Wakeup` for state the grammar has no register for (line stipple, logic op,
   stencil, polygon modes and offset, two-sided lighting, wide/smooth primitives, colour masks,
   separate specular (on the chip since round 5, item 10), texture env BLEND/ADD, more than one texture unit, unsupported wraps/formats).
   Clears are 2D fills, the swap is the 2D back-to-front copy, textures are converted to RGB565 or
   ARGB4444 and stored in the strip layout through the transport's upload. The transport
   (`struct i740_transport`) is the CiukiOS kernel session: submit, upload, idle.
3. `build.py`: host build (core, driver, probe) with the historical flags.

## Host probe (tests only, not shipped)

`tests/host/i740_mesa_probe.c` and the WineD3D/WGL harnesses' sanitized module (`build_host_module`) link the whole matching core. These upstream idioms abort a run with
`-fno-sanitize-recover=all`; the probe build compiles only these units with a narrower sanitizer set
(ASan stays on), and does not change them:

| Upstream unit | Idiom | Probe flag |
| --- | --- | --- |
| `swrast_setup/ss_context.c:123` | `SWOffset()`: offsetof through a null `SWvertex *` | `-fno-sanitize=undefined` |
| `swrast/*.c` (`s_blend.c:150`, `s_span.c:834`, ...) | signed left shifts in blending and stipple masks | `-fno-sanitize=shift` |
| every upstream core unit, WineD3D/WGL harness module only (`host_unit_exceptions`, fx-i740 round 7) | sign-bit tests `bits & (1<<31)`: `main/imports.h` `IS_NEGATIVE`/`DIFFERENT_SIGNS` (tnl clipping, `t_vb_cliptmp.h:203`) and `math/m_matrix.c:1222` `analyse_from_scratch`, reached by WineD3D's vertices and matrices | `-fno-sanitize=shift-base` (the CiukiOS glue keeps every check) |
| `main/image.c:790` | `byte << 24` in `int` while unpacking a polygon stipple whose row starts with a byte >= 0x80 | none: the probe's stipple keeps those bytes below 0x80 |

## fx-i740 round 3 additions (new files, MIT; upstream files still unchanged)

4. `i740_wire.h`: the client's numbers of the DRM wire (driver id 19, chipset 0x7800, CONTROL
   commands SUBMIT/IDLE), compared with the kernel's `i740_3d_drm.h` by `tests/host/test_i740_3d.py`.
5. `i740_dri.c`: the DRI bootstrap on the shared copied device (`sdk/mesa/device.c`, `driver.h`), the
   part a DRI1 loader plays for the same-era drivers (`drivers/dri/common/dri_util.c` and the drivers'
   span setup such as `i810span.c`): `struct cm_driver` id 19 (create/destroy/make_current/swap/
   finish/cost/share/rebound); the transport (`SUBMIT` as one `CIUKI_DRM_CONTROL` record per stream,
   `IDLE` for glFinish, texels written into the device's RAM image of the AGP range and copied with
   `display.upload` so a reopened lease replays them); the framebuffer's renderbuffers over the
   device's RAM aperture (RGB565 colour planes, 16-bit depth) with Get/Put span functions, and
   swrast `SpanRenderStart`/`SpanRenderFinish` that flush the stream and move the planes through
   `display.span` (`CIUKI_DRM_READ`/`UPLOAD`, packed rows).
6. `i740_module.c`: the `cm_*` boundary of `ciukigl-i740.dll` over Mesa 6.5.3 (the counterpart of
   `sdk/mesa/loader.c`), `cm_drivers` with the one family; its `struct cm_context` starts with the
   driver pointer as the classic one does (opengl32 calls `cm_flipped` without a module rename).
7. `i740_context.c` / `.h`: `i740_context_lost` (a reopened lease resends every register and record)
   and `i740_fallback_reasons` (cost accounting).
8. `build.py`: `loader_flags`, the loader/device units in the host probe, and `build_pe` (the
   PE DLL with the Gallium PE profile and `link_pe`, as `sdk/voodoo/mesa/build.py`). The core units
   are compiled with `-include strings.h` on PE only: glibc's `<string.h>` declares `ffs`
   (`main/imports.c` `_mesa_ffs`), the PE profile's C library declares it in `<strings.h>`. No
   source change.
9. `scripts/win32/i740.py`: the cached build and image staging of `CIUKIGL-I740.DLL`
   (`C:\WINDOWS\SYSTEM`), loaded by opengl32 for DRM family 19 (`sdk/win32/opengl32/module.c`).
   fx-gpumerge round 4: folded into the shared GL module recipe `scripts/win32/glmodules.py`
   (`MODULES['CIUKIGL-I740.DLL']`, built by this directory's `build_pe`), which stages every family's
   module; `scripts/win32/i740.py` is gone (one staging implementation, driver rule 3).

## fx-i740 round 5 additions (CiukiOS files only; upstream files still unchanged)

10. `i740_context.c` / `.h`: the texture memory manager of Intel's raster layer (`gfxgldev.dll`
    PV4.0, docs/design/i740-3d-commands.md "Texture memory management") in place of the bump
    allocator: one manager per device (`struct i740_target.heap_key`, the DRI loader passes
    `cm_display.opaque`), page-rounded first fit, eviction by GL priority then creation order
    (Mesa's `PrioritizeTexture`/`TexParameter` hooks renumber a record as Intel's reposition does),
    the unsubmitted stream that still references a victim flushed first, one flush/idle and retry,
    then the software fallback; -ENOMEM from the kernel or the device retried inside written pages;
    `IsTextureResident` for `glAreTexturesResident`; `i740_stats` gains evictions, refusals and the
    resident count/bytes. OpenGL's colour sum (separate specular) on the chip: register 08
    (Intel's HAL: D3DRENDERSTATE_SPECULARENABLE) and the secondary colour in the vertex specular RGB
    (`EMIT_3UB_3F_BGR`), flat shading copying it from the provoking vertex; it is no longer a
    software fallback reason.
11. `i740_hw.h`: `I740_R_SPECULAR` (register 08).
12. `i740_dri.c`: the transport hands the texel bytes to `display.upload`, and the family sets
    `cm_driver.agp_sparse`, so the shared device keeps a sparse RAM image of the AGP range
    (`sdk/mesa/device.c`, CiukiOS shared code: address space reserved, a 64 KiB granule backed at
    its first upload; families without the flag unchanged).
13. `build.py`: default parallelism 2 for the core and PE builds (workstation lane rule).

## fx-i740 round 6 additions (CiukiOS files only; upstream files still unchanged)

14. `i740_context.c`: GL_EXT_paletted_texture as Intel's ICD sends it (docs/design/
    i740-3d-commands.md "Extensions, paletted textures and the LOD bias range"): every colour-index
    internal format (COLOR_INDEX4 included) chosen as Mesa's `ci8`, the texture's palette converted
    to 5-6-5 entries (format 028B, palettes without alpha) or 4-4-4-4 entries (0293, with alpha),
    each base format expanded as OpenGL 1.1 table 3.15 (Intel's LUMINANCE and ALPHA conversions are
    not copied: they are wrong), and the palette bulk load sent before every texture record; a
    changed palette changes only the record's format word, no texel upload.
15. `i740_context.c`: the extensions the renderer implements, enabled with
    `_mesa_enable_extension`: GL_EXT_secondary_color, GL_EXT_fog_coord, GL_EXT_texture_lod_bias
    (`MaxTextureLodBias` 4.0) and GL_EXT_cull_vertex, the last with Mesa 6.5.3's own TNL cull stage
    installed after the vertex transform as the release's i915 driver does (`i740_pipeline`).
16. `i740_context.c` / `i740_hw.h`: register 13 from the unit's and the texture object's LOD bias
    (`i740_lod_bias`: the GL layer's base plus 16 x bias truncated toward zero, clamped to -64..63,
    the HAL's D3DRENDERSTATE_MIPMAPLODBIAS rule).
17. `build.py`: `build_native` and `--native DIR`: `ciuki-i740.o`, the native (ciuki-i686 ELF)
    module: the same units with the installed SDK's ciuki-cc ABI (`sdk/gallium/profiles.py`
    `target_flags('ciuki-i686')`), one relocatable object whose only globals are the cm_* boundary
    (as `profiles.link_native`); `sdk/mesa/device.c` takes its native mmap/mprotect branch. The
    shared compile step is `_module_archives` (PE unchanged; at most 2 compilers).

## fx-i740 round 7 additions (CiukiOS files only; upstream files still unchanged)

18. `i740_context.c`: GL_ARB_vertex_buffer_object enabled with `_mesa_enable_extension`: Mesa
    6.5.3's core buffer objects in client memory (`main/bufferobj.c`, the vbo module), which the
    release's own savage, mga and i915 drivers export (their `card_extensions`). WineD3D 9 binds
    buffer objects unconditionally (`dlls/wined3d/texture.c`
    `wined3d_texture_gl_allocate_mutable_storage`: `glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0)`; 75
    `glBindBuffer` sites) and crashed on the NULL entry point without it. Mesa 6.5.3 binds the
    pixel targets without GL_EXT_pixel_buffer_object (`_mesa_BindBufferARB`), which stays
    unexported (the renderer's texture paths take client pointers).
19. `build.py`: `build_host_module` and `--host DIR`: `ciukigl-i740-host.o`, the same units for
    the host with the WineD3D harness's sanitizer tier (none, UBSan, or ASan+UBSan with the
    probe's `unit_exceptions`), packaged as the native module is (one relocatable object whose only
    globals are the cm_* boundary). `_module_archives` takes an optional per-unit flag hook (host
    profile only; PE and native unchanged).

## fx-i740 round 9 (upstream fix backported to the core build copy)

20. `build.py` `extract`: the pinned Mesa 6.5.3 tree with upstream Mesa commit
    `8da09e6924ca22ba7951d5a7673dfab2a711a997` ("vbo: fix incorrect loop limit in
    bind_array_obj()", Mesa 7.5 and later, 7.7 included) applied verbatim to the build copy's
    `vbo/vbo_exec_array.c` by the shared `sdk/mesa-historical/build.py`
    `patch_vbo_bind_array_obj` (historical record `third_party/mesa-6.5.3-historical/PATCHES.md`
    item 28, which ViRGE and Trident already took). Upstream 6.5.3 fills the 16-entry
    `generic_array` mirror with a `VERT_ATTRIB_MAX` (32) loop; the out-of-bounds writes stopped
    the sanitized `--backport` D3D9 tier at `vbo_exec_array.c:115`. Used by `build_pe`,
    `build_native`, `build_host_module` and the probe (`tests/host/test_i740_3d.py`). The archive
    and the vendored bytes stay unchanged. The WineD3D harness rebuilds the host module when
    the shared recipe changes (`module_family.py` entry `inputs`).

## fx-i740win (CiukiOS addition, no upstream file changed)

21. `i740_dri.c`: `cm_driver.window_present = 1`. The kernel's DRM driver serves a window drawable's
    client as a windowed session (private front, back and depth planes of the window's size,
    `src/kernel/drivers/video/i740/i740_3d_drm.c`) and shows its swap with `CIUKI_DRM_PRESENT_WINDOW`
    (one 2D copy per visible box, xf86-video-i740 `i740_accel.c` packet), so opengl32 binds a window's
    context to the device and presents the private front after the swap packet; the renderer itself is
    unchanged (the planes are its target as for a lease). opengl32 lists the family among the 16-bit
    window families (`sdk/win32/opengl32/module.c` `gl_module_window16`).

## fx-d3d89 (CiukiOS addition, no upstream file changed)

22. `i740_context.c`: `GL_NV_blend_square` exported. `blend_factor()` already programs the same-colour
    factors into either field of the blend register and Intel's HAL reports them on both sides
    (`gfxdd32.dll` PV4.0 `D3DPRIMCAPS` SrcBlendCaps = DestBlendCaps = `0x1B3F`, fx-i740 round 6), but Mesa
    6.5.3 `main/blend.c` refuses `GL_SRC_COLOR`/`GL_ONE_MINUS_SRC_COLOR` as source and `GL_DST_COLOR`/
    `GL_ONE_MINUS_DST_COLOR` as destination factors with `GL_INVALID_ENUM` unless the extension is on
    (https://registry.khronos.org/OpenGL/extensions/NV/NV_blend_square.txt). WineD3D advertises them only
    with it (`third_party/wine9-d3d/README.md`, fx-d3d89 W1); `tests/host/win32/d3d9` `blend_sweep89`
    draws each of them on the module with no GL error or fallback.

## fx-chromefin Part 16 (CiukiOS addition, no upstream file changed)

23. `i740_context.c` / `.h` and `i740_dri.c`: item 7's `i740_context_lost` is split. It keeps the part
    that holds whenever the device is admitted again (`hw_known` and `buffers_sent` cleared, so every
    register and buffer record goes with the next stream; the stream error cleared) and runs from
    `cm_driver.rebound`: a paused lease resumed on the session it kept, or after a reopen.
    `i740_session_lost` (the pending stream dropped: `emit.n` and `overflow` 0) runs from the new
    `cm_driver.reopened` only, on a new kernel session (`sdk/mesa/device.c` `cm_device_follow`). On a
    resume the stream the program built before it (a frame's clear and draws) still goes;
    `tests/host/i740_wgl_test.c` scenario `pause` shows that frame pixel for pixel.

## Not done

Hardware qualification (the ledger's exact-chip items). WineD3D over this module runs on the
host (`tests/host/win32/d3d9`, `--driver i740`, fx-i740 round 7) once a prepared Wine 9 tree is
present; its PE32 execution under CiukiOS is the lead's QEMU/hardware gate.
