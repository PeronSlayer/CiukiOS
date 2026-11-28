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

## Not done

The DRI screen bootstrap and the binding to the CiukiOS DRM transport (private driver id 19), the
CPU span functions for the software fallback on the leased surfaces (the client has no mapping of
local memory: fallbacks need the transport's READ/UPLOAD as Savage/Riva), and the WGL registration.
