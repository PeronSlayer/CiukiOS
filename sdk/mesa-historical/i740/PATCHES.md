# Intel740 renderer in Mesa 6.5.3: changes relative to upstream

Owner decision 2026-11-26 (dev diary 2026-11-26-01): families without a complete historical open
renderer are completed inside Mesa 6.5.3, every CiukiOS addition listed here. Mesa 6.5.3 has no
`drivers/dri/i740`; the pinned archive (`third_party/mesa-6.5.3-historical`, SHA-256 checked by
`sdk/mesa-historical/build.py`) is used unchanged. The instruction grammar is
`docs/design/i740-3d-commands.md` (derived from Intel's PV4.0 Windows 98 driver for
interoperability; no vendor code or tables).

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
   separate specular, texture env BLEND/ADD, more than one texture unit, unsupported wraps/formats).
   Clears are 2D fills, the swap is the 2D back-to-front copy, textures are converted to RGB565 or
   ARGB4444 and stored in the strip layout through the transport's upload. The transport
   (`struct i740_transport`) is the CiukiOS kernel session: submit, upload, idle.
3. `build.py`: host build (core, driver, probe) with the historical flags.

## Host probe (tests only, not shipped)

`tests/host/i740_mesa_probe.c` links the whole matching core. Three upstream idioms abort a run with
`-fno-sanitize-recover=all`; the probe build compiles only these units with a narrower sanitizer set
(ASan stays on), and does not change them:

| Upstream unit | Idiom | Probe flag |
| --- | --- | --- |
| `swrast_setup/ss_context.c:123` | `SWOffset()`: offsetof through a null `SWvertex *` | `-fno-sanitize=undefined` |
| `swrast/*.c` (`s_blend.c:150`, `s_span.c:834`, ...) | signed left shifts in blending and stipple masks | `-fno-sanitize=shift` |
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

## Not done

Hardware qualification (the ledger's exact-chip items); WineD3D over this module is not checked.
