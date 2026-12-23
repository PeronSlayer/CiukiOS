# Mesa 21.3.9 — changes to upstream (fx-gpuplat)

Source: the official archive `mesa-21.3.9.tar.xz`
(<https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz>), SHA-256
`91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c`, as published
in the [release notes](https://docs.mesa3d.org/relnotes/21.3.9.html). The
vendored files are a byte-for-byte subset of that archive; `UPSTREAM.json`
lists each one with its SHA-256 and `tests/host/test_gallium_core.py` checks
them. The subset is the `vendor` list of `sdk/gallium/manifest.json`, which
`sdk/gallium/derive_manifest.py` derives from Mesa's own meson build of the
OSMesa/softpipe libraries (every file compiled, included or read by a
generator), plus the one recorded deviation of its `DEVIATIONS` table
(fx-chromeh6 part 7: `src/gallium/auxiliary/nir/nir_to_tgsi_info.c` in
libgallium, patch 0009 below).

## Changes to upstream files

No vendored byte differs from the archive. Listed changes are unified diffs
in `sdk/gallium/patches/`, applied exactly (`patch --fuzz=0`) by
`sdk/gallium/build.py` (`PATCHES`) to a copy in
`build/external/mesa-21.3.9-ciuki/`, which every profile and sanitizer tier
compiles instead of the vendored file:

| Patch | File | Change | Why |
| --- | --- | --- | --- |
| `0001-st-glsl-to-tgsi-bound-the-input-mapping-copy.patch` (fx-svga round 3, decision S11.13) | `src/mesa/state_tracker/st_glsl_to_tgsi.cpp` | `st_translate_program` copies from `attrToIndex` only the entries its caller's array has: `VERT_ATTRIB_MAX` for vertex programs, `VARYING_SLOT_MAX` for fragment programs, `sizeof(inputMapping)` (`VARYING_SLOT_TESS_MAX`) for the other stages | Upstream copied `sizeof` its own `inputMapping[VARYING_SLOT_TESS_MAX]` (96 bytes, `:6705`) from the vertex caller's `input_to_index[VERT_ATTRIB_MAX]` (32 bytes, `st_program.c:626`) and the fragment caller's `inputMapping[VARYING_SLOT_MAX]` (64 bytes, `st_program.c:1058`): a stack over-read on every TGSI vertex and fragment program (svga; softpipe takes NIR). See "fx-svga round 3" below for the provenance. |
| `0002-draw-wide-point-gl.patch` (fx-chromeh6 part 4) | `src/gallium/auxiliary/draw/draw_pipe_wide_point.c` | `draw_wide_point_gl(draw, gl)`: the wide point stage emits GL-rounded point sizes at snapped positions without the 1/8 pixel bias, and exact squares for sprites; off by default | The VIA Chrome9 upstream core patch `mesa-draw-wide-points.patch` (`third_party/via-chrome9-f27a5925/patches`), which only the Chrome9 driver enables. Adapted: upstream keeps the flag in `draw_context.pipeline.wide_point_gl` (`draw_private.h`) and declares the function in `draw_context.h`; here the flag is in the file-private `widepoint_stage` and the declaration in `sdk/gallium/chrome9/mesa26.h`, so no shared struct layout or vendored header changes. |
| `0003-draw-zero-wide-line-threshold.patch` (fx-chromeh6 part 4) | `src/gallium/auxiliary/draw/draw_pipe_validate.c` | A zero wide-line threshold converts every line, width 1.0 included | Upstream `mesa-draw-wide-lines.patch`, unchanged in substance. No other 21.3.9 driver sets a zero threshold (`draw_pipe.c` default 1.0, nv30/r300 1e7, svga >= 1). |
| `0004-draw-fs-scan-texcoord-cap.patch` (fx-chromeh6 part 4) | `src/gallium/auxiliary/draw/draw_fs.c` | `draw_create_fragment_shader` scans a NIR fragment shader with the screen's `PIPE_CAP_TGSI_TEXCOORD` instead of always `TGSI_SEMANTIC_TEXCOORD` | Upstream `mesa-draw-fs-texcoord.patch`; its 26.2.2 `screen->caps.tgsi_texcoord` read is `get_param(PIPE_CAP_TGSI_TEXCOORD)`, as `draw_pipe_wide_point.c:325` reads it. i915, the only other driver handing draw a NIR fragment shader, reports the cap as 1; svga, nv30, r300 and softpipe hand draw TGSI. fx-chromeh6 part 7 (review r2 finding 2; this replaces the part 6 text, which called the patch without effect because the scan was the empty inline of a build without draw LLVM): live for every driver, since patch 0009 compiles the scan into libgallium. i915 (cap 1, `i915_screen.c:402-403`) gets the same names as upstream's unpatched call with `true` (`draw_fs.c:54`); Chrome9 (cap 0) gets GENERIC n for TEXn, which its wide point stage matches against `sprite_coord_enable`. The e2e control `scan-texcoord` (`draw_fs.c` with this patch's call reverted) fails `sprite`. |
| `0005-nir-algebraic-sincos-constant-args.patch` (fx-chromeh6 part 4) | `src/compiler/nir/nir_opt_algebraic.py` (a generator input: `sdk/gallium/build.py` `generate()` runs the patched copy with the vendored sibling modules) | The `lower_sincos` polynomial replaces `fsin`/`fcos` only of a non-constant argument (`a(is_not_const)`, `nir_search_helpers.h:230`); constant folding evaluates the constant ones exactly | Upstream `mesa-nir-sincos.patch` (piglit glsl-fs-tan-2). No other 21.3.9 driver sets `lower_sincos` (i915 lowers sin/cos with its own pass, `i915_nir.c:77`; `nv50_ir_from_nir.cpp:3234` sets it false). The generated `nir_opt_algebraic.c` differs only in the two rules (a new `is_not_const` search variable shared by both). fx-chromeh6 part 7 (review r2 finding 1; this replaces the part 6 text, which called the rules unreachable): reachable through GLSL when `nir_opt_if`'s condition-use evaluation and `dead_cf` leave a constant argument before the first `nir_opt_algebraic` (`st_glsl_to_nir.cpp:286-301`; GLSL IR keeps a non-constant `?:` as an `if`, `ast_to_hir.cpp:1909-1943`). Covered by the e2e scenario `sincos-glsl` (`sin(b ? 0.5 : 0.75)` under `if (b)`: a constant lane bit-equal to `sinf(0.5)`) and control `0005-sincos`, which fails it with the patch reverted. An ARB program's constants are folded before its NIR optimisations (`st_program.c:389-390`), so the ARB `sincos` scenario does not reach the rules. Kept. |
| `0006-st-lowered-clip-planes-dirty-constants.patch` (fx-chromeh6 part 4) | `src/mesa/state_tracker/st_context.c` | With lowered user clip planes, enabling or disabling a plane also marks the VS and GS constants dirty | Upstream `mesa-st-clip-planes.patch`, second hunk: the lowered variant adds the plane parameters while it is created (`st_program.c:819`), after the constants were last marked dirty, so the first draw after enabling a plane used a buffer without them. The first hunk has no 21.3.9 counterpart (21.3.9's `lower_ucp` assigns no `driver_location`; a state reference's parameter index is its vec4 slot because matrix state is registered row by row, `ffvertex_prog.c:499-511`). Affects only drivers without `PIPE_CAP_CLIP_PLANES`. |
| `0007-st-proxy-depth-teximage-level-zero.patch` (fx-chromeh6 part 4; Chrome9 only since part 6) | `src/mesa/state_tracker/st_cb_texture.c` | `st_TestProxyTexImage` is unchanged; a second entry, `st_TestProxyTexImage_depth_level0`, tests one level for a mutable depth/stencil TexImage at level 0. `sdk/gallium/frontend.c` `cm_create` installs it as `ctx->Driver.TestProxyTexImage` for a family with `proxy_depth_level0` (`sdk/gallium/ciuki_gallium.h`), which only `cg_chrome9_family` sets (`sdk/gallium/chrome9.c`) | Upstream `mesa-st-depth-preflight.patch`: TexImage allocates only that level (`allocate_full_mipmap`, "depth/stencil textures are seldom mipmapped"). Mesa 26.2.2's `st_TestProxyTexImage` (`src/mesa/state_tracker/st_cb_texture.c:3596-3649`) has no depth condition, so the change is the via-chrome9 build's, not Mesa's; lead decision 5 (fx-chromeh6 part 6, review r1 finding 12) restricts it to Chrome9, and softpipe, svga, r300, i915 and nv30 answer as upstream. `tests/host/gallium_core_test.c` `test_proxy_depth` checks softpipe (a 16384x16384 GL_DEPTH_COMPONENT24 TexImage proxy refused for its full chain over `SP_MAX_TEXTURE_SIZE`, 8192x8192 and a one-level TexStorage proxy accepted); `test_gallium_core.py --control-0007` shows it fails with the branch in every driver's entry. In this build the Chrome9 driver refuses a depth texture without a depth binding before the branch matters (Z16 only with its llvmpipe fallback, `chrome9_resource.c` 386-389), so the patch changes no Chrome9 answer here (e2e `proxy`). |
| `0008-st-finalize-nir-unshifted-varying-slots.patch` (fx-chromeh6 part 4) | `src/mesa/state_tracker/st_glsl_to_nir.cpp` | `st_nir_fixup_varying_slots` returns before the `!PIPE_CAP_TGSI_TEXCOORD` shift (VARn to VAR(n+9), TEXn to VARn, PNTC to VAR8) when the screen has `finalize_nir` | 21.3.9 asserts no `finalize_nir` driver reaches the shift (`st_finalize_nir` runs at link time and per variant, so it would apply twice); Mesa 25.0 removed it for every driver (commit `000679b9`, MR 33146), and the back-ported Chrome9 driver (`finalize_nir`, no `TGSI_TEXCOORD`) reads the linker's slots. Found by `tests/host/test_gallium_chrome9_e2e.py` texture: glamor's `source_texture` arrived as VAR9 and the FS was rejected. Only Chrome9 is affected: i915, the other `finalize_nir` driver here, reports `TGSI_TEXCOORD`; svga, nv30, r300 and softpipe have no `finalize_nir`. |
| `0009-gallium-nir-tgsi-scan-without-draw-llvm.patch` (fx-chromeh6 part 7, review r2 finding 2) | `src/gallium/auxiliary/nir/nir_to_tgsi_info.h` (a header: `sdk/gallium/build.py` `HEADER_PATCHES` forces the patched copy, `-include`, into exactly the units that include it: `draw_fs.c`, `draw_gs.c`, `draw_tess.c`, `nir_to_tgsi_info.c`; its include guard keeps the vendored copy out) | `nir_tgsi_scan_shader` is declared for every build instead of an empty inline without `DRAW_LLVM_AVAILABLE`; `nir_to_tgsi_info.c` is compiled into libgallium | **Recorded deviation from upstream's build:** meson compiles `nir_to_tgsi_info.c` only under `draw_with_llvm` (`src/gallium/auxiliary/meson.build:343` and `:422`; 26.2.2 the same at `:294` and `:378`). CiukiOS builds without LLVM and gets the scan the LLVM build of every distribution ships. Without it `draw_create_fragment_shader` (`draw_fs.c:43-58`) left a NIR fragment shader's `tgsi_shader_info` empty: no sprite coordinate from the wide point stage (`draw_pipe_wide_point.c:233-262`), no inputs for the clip, flat shade, unfilled and primitive assembler stages (`draw_pipe_clip.c:787`, `draw_pipe_flatshade.c:201`, `draw_pipe_unfilled.c:260`, `draw_prim_assembler.c:60`). It reaches the drivers that hand draw a NIR fragment shader, i915 (`i915_state.c:546`) and Chrome9 (`chrome9_context.c:9267`); softpipe converts NIR to TGSI first (`sp_state_shader.c:145-149`), svga, nv30 and r300 hand draw TGSI. The file is the archive member (SHA-256 `ab487d19…` in `UPSTREAM.json`); `sdk/gallium/derive_manifest.py` `DEVIATIONS` adds it to libgallium after `nir_to_tgsi.c`. Tests: `tests/host/gallium_i915_test.c` `sprite` (a point sprite on the 915G: the generated s/t at the corners of the square, and with the end-to-end kernel the 16 texels) failed before and passes; `test_gallium_i915.py --control-0009` relinks the module with `draw_fs.c` on the vendored empty scan and requires that scene to fail; `test_gallium_core.py` checks the forced header census and that libgallium defines the scan its three callers reference; the Chrome9 e2e `sprite` fails with the scan skipped (control `scan-skipped`). |

## Build-time adaptations (outside the vendored bytes)

All of them live in `sdk/gallium/` and are applied by `sdk/gallium/build.py`
or the profile compat directories; each one names the upstream line it
answers.

| Adaptation | Where | Why |
| --- | --- | --- |
| `-include compat/host_glibc_c11.h` (C units, host profile) | `sdk/gallium/compat/host_glibc_c11.h` | glibc 2.43+ declares C23 `call_once`/`once_flag` in `<stdlib.h>` under `_GNU_SOURCE`; Mesa's `include/c11/threads_posix.h` defines its own. The header renames Mesa's pair after glibc's declaration. |
| `-Wno-error=incompatible-pointer-types-discards-qualifiers` (C units, host profile) | `sdk/gallium/build.py` `HOST_C_EXTRA` | glibc 2.43+ makes `memchr`/`strchr` const-preserving in C23 mode; upstream assigns their results to non-const pointers (e.g. `src/util/blob.c:352`) under its own `-Werror=incompatible-pointer-types`. |
| `/usr/include/libdrm` → `third_party/libdrm-headers` | `sdk/gallium/build.py` `SYSTEM_INCLUDES` | The oracle host compiled `renderonly.c` against the system libdrm; the recipe never reads host headers beyond the toolchain and C library. |
| Generators run with `PYTHONPATH=third_party/python-mako`, `PYTHONDONTWRITEBYTECODE=1` | `sdk/gallium/build.py` | Mesa's generators import Mako; no bytecode is written into `third_party`. Outputs are identical to the meson build's (`--oracle` check). |
| Sanitizer tier exemptions (`-fno-sanitize=null,object-size` for upstream units; `alignment` for `rtasm_x86sse.c`) | `sdk/gallium/build.py` `UPSTREAM_SANITIZE`, `UNIT_SANITIZE` | `src/util/list.h:178-192` computes member offsets through a NULL sample pointer; `src/gallium/auxiliary/rtasm/rtasm_x86sse.c:194-199` stores 32-bit immediates at byte offsets of generated x86 code. |
| `<endian.h>` forwarding to `<machine/endian.h>` (CiukiOS i686 profile) | `sdk/gallium/compat/ciuki/endian.h` | The CiukiOS sysroot (newlib) has no `<endian.h>`; `src/util/u_endian.h` needs it under `HAVE_ENDIAN_H`. |
| CiukiOS i686 profiles (`ciuki-i686`, `pe`): one decision per meson configure probe, CiukiOS defines (`DETECT_OS_UNIX=1`), flags removed/replaced, units replaced (`src/util/os_misc.c` → `platform/os_misc.c`) or excluded (PE: `src/gallium/auxiliary/util/u_network.c`), the SSE4.1 library omitted | `sdk/gallium/profiles.py` (`PROBES`, `PROFILE_DEFINES`, `REPLACED_UNITS`, `EXCLUDED_UNITS`, `REMOVED_FLAGS`, `OMITTED_LIBRARIES`) | The upstream units compile unchanged for the i686 baseline; every difference from the host oracle's configuration is listed there with its reason (`docs/design/gpu-platform-complete.md` 13.3). |
| Platform headers and units of the i686 profiles | `sdk/gallium/compat/ciuki/`, `sdk/gallium/compat/pe/`, `sdk/gallium/compat/cxx/`, `sdk/gallium/platform/` | The C library, POSIX and C++ library names the units call that the CiukiOS SDK sysroot or the existing `msvcrt.dll` do not provide; each file names the upstream lines it serves. |
| `include/GLES/glplatform.h` vendored (byte-identical archive member, SHA-256 `857bf0685ecb0dddf692157ea9ef98c95e9f58b5ed0c41b26fd3fe51ed1a3624`) | `third_party/mesa-21.3.9/include/GLES/` | Only the i686 profiles read it: `src/mapi/glapi/glapi_dispatch.c:44` compiles the C dispatch (which includes it at line 94) when `USE_X86_64_ASM` is off; the host profile's x86-64 assembly dispatch never includes it, so the meson-derived `vendor` list does not name it. |
| Lane libraries' `/usr/include/libdrm` (and the default-path `xf86drm.h`) → `third_party/libdrm-2.4.110` (`radeon`, `include/drm`, root; one libdrm tree since fx-nv30 round 8) | `sdk/gallium/build.py` `LANE_SYSTEM_INCLUDES` (fx-r300) | The oracle host compiled `libr300`/`libradeonwinsys` against its libdrm_radeon development files; the recipe uses the pinned libdrm 2.4.110 copies. Core units keep `SYSTEM_INCLUDES`. |
| UBSan `nonnull-attribute` off for `libr300` (host sanitizer tier) | `sdk/gallium/build.py` `LIBRARY_SANITIZE` (fx-r300) | `src/gallium/drivers/r300/compiler/radeon_code.c:71` and similar list growth copy zero bytes from a NULL list. |
| `-include sdk/gallium/drm_platform.h` for `libradeonwinsys` (every profile) | `sdk/gallium/build.py` `LIBRARY_FORCED_INCLUDES` (fx-r300, round 3; one table with fx-svga's `libsvgadrm` entry since the round-5 merge) | `src/gallium/winsys/radeon/drm/radeon_drm_bo.c:473` maps a buffer object with `os_mmap` (= `mmap`, `src/gallium/auxiliary/os/os_mman.h:61-62`) on its DRM descriptor and unmaps it at 373 and 605; fx-gpuplat's `drm_platform.h` binds `mmap`/`munmap` to the module's libdrm personality (`cg_drm_mmap`/`cg_drm_munmap`, a `CG_DRM_IOCTL_MAP`/`UNMAP` request for a DRM descriptor, the C library's call otherwise). `libr300` and libdrm's `radeon_surface.c` map nothing. |
| `/usr/include/libdrm/nouveau` → `third_party/libdrm-2.4.110/nouveau` and `include/drm` (fx-nv30; one libdrm tree since round 8) | `sdk/gallium/build.py` `SYSTEM_INCLUDES` | The oracle compiled the nouveau driver and winsys against the host's libdrm_nouveau (pkg-config `-I.../libdrm/nouveau`); the pinned libdrm 2.4.110 headers stand for it (`nouveau.h`, `nvif/*.h`; `nouveau_drm.h` from its `include/drm`). |
| libdrm 2.4.110 `config.h` spelled out as `-D` defines; `-include sdk/gallium/drm_platform.h` (fx-nv30) | `sdk/gallium/build.py` `LIBDRM_NOUVEAU` | libdrm's meson build forces its generated `config.h` (`meson.build:205-296`); the recipe never runs libdrm's configure. `drm_platform.h` binds `drm_mmap`/`drm_munmap` (`libdrm_macros.h:57-60`) to the CiukiOS personality; the libdrm files are unchanged (`third_party/libdrm-2.4.110/PATCHES.md`). |
| `-fno-sanitize=nonnull-attribute` for the four libdrm_nouveau units (sanitizer tier, fx-nv30) | `sdk/gallium/build.py` `libdrm_nouveau_commands` | `nouveau.c:277-279` copies class data with `memcpy(dst, NULL, 0)` for objects created without data (`nv30_screen.c:632`). |
| `HEADER_PATCHES`: a patched header forced (`-include`) into the units that include it (fx-chromeh6 part 7) | `sdk/gallium/build.py` | A unit finds a quoted header in its own directory first, so an include path cannot put a patched copy of `nir/nir_to_tgsi_info.h` before the vendored one for `nir_to_tgsi_info.c`; forcing the copy first makes its include guard skip the vendored file. `test_gallium_core.py` checks that the includers and the forced units are the same listed set. |
| `DEVIATIONS`: `nir_to_tgsi_info.c` added to libgallium (fx-chromeh6 part 7) | `sdk/gallium/derive_manifest.py`, `sdk/gallium/manifest.json` | Patch 0009 above: the scan upstream compiles only with draw LLVM. The only unit the manifest has that Mesa's meson build of this configuration does not compile. |
| `libgalliumvl_stub` linked instead of `libgalliumvl` (fx-nv30) | `sdk/gallium/build.py` `LANE_LINK` (shared with fx-r300), `sdk/gallium/manifest.json` | The nouveau driver references the video layer (`vl_*`); upstream links `libgalliumvl_stub` (`src/gallium/auxiliary/meson.build:547-556`) into targets without a video front end (xa, d3dadapter9). The CiukiOS module has no VA/VDPAU/XvMC front end. |

## fx-r300 lane (2026-11-25)

`sdk/gallium/derive_manifest.py` re-run on a meson oracle configured with
`-Dgallium-drivers=swrast,r300` added the libraries `libr300`,
`libradeonwinsys` and `libgalliumvl_stub` (62 units) and 139 files (the r300
driver and its shader compiler, the radeon winsys, `vl/vl_stubs.c`,
`include/pci_ids/{r300,r600,radeonsi}_pci_ids.h`, the AMD/vl headers they
include, and Mesa's r300 compiler unit tests). The core entries of the
manifest (host profile, the 14 core libraries, the 49 generators) are
identical to the gpuplat import; `derive_manifest.py` now refuses to write a
manifest whose core differs (`core_identity`). No vendored byte differs from
the archive. Upstream defects found by the lane's host tests and not patched:
the `st_translate_program` over-read (round 1-4: an ASan exemption of that
function; since round 5 the listed patch `0001-st-glsl-to-tgsi-bound-the-input-mapping-copy.patch`
of fx-svga bounds the copy and the exemption and `sdk/gallium/compat/asan-ignorelist.txt`
are gone), and a 24-byte leak per pre-R500 context
(`r300_render_stencilref.c:130` allocates `r300->stencilref_fallback`, which
`r300_destroy_context` never frees; suppressed by name in
`tests/host/test_gallium_r300.py`).

fx-r300 Round 11 (2026-11-27), glue only: the CPU fallback's r300 present
flush submits its staging-object blit without a duplicate client fence_finish.
Kernel PRESENT already waits for the source's reservation writers and applies
the bounded reset policy before reading it. Linear GTT staging is retained
until an operational ATI DDX provider can consume VRAM back buffers. The
legacy direct-scanout client's wait remains pending that provider and its
binding previous-front throttle. No upstream Mesa or winsys byte changes.

fx-r300 Round 9 (2026-11-26), glue only: the extra ACCEL_WORKING2 screen
gate in `sdk/gallium/r300.c` is removed (D-G3); the DDX keeps its upstream
check. `cg_drm_open` already owns its display copy (D-G6), so r300's redundant
copy is removed. The frontend correction, the leak suppression above and
the global present lock are retained (D-G1/G2/G9). No upstream byte or new
Mesa patch changed. D-G7/G8's asynchronous VRAM-back-buffer/DDX copy path
still requires the integration's unified server; current waits remain until
that reservation-aware path can replace them. D-G5's single libdrm tree is
on the integration branch and has not been copied into another local tree.

Round 3 (2026-11-25): the lane's thin libdrm personality (`sdk/gallium/drm_thin.[ch]`) is
removed; `sdk/gallium/r300.c` opens its device through fx-gpuplat's `libdrm.c`/`cg_drm.h`, and
the radeon winsys maps buffer objects through it (the forced include above). No vendored byte
differs from the archive.

Round 5 (2026-11-25): merged with fx-svga rounds 2-4. The r300 libraries and the svga libraries
are both lanes of `derive_manifest.py` `LANE_LIBRARIES` (r300 first, then svga); the manifest's
`libraries`, `units` and `vendor` lists and `UPSTREAM.json`'s `files` are the union of the two
lanes' derivations (no file of one lane's list changed in the other's), and `NOTICE.txt` is
`derive_manifest.notice()` re-run on the union (1849 files). The r300 TGSI path now runs the
patched `st_glsl_to_tgsi.cpp` with full ASan checks.

Round 7 of fx-nv30 (2026-11-25): merged with fx-gpuplat round 5 and fx-r300/fx-svga. The nouveau
libraries (`libnouveau`, `libnouveauwinsys`, with `libgalliumvl_stub` shared with r300) are a lane of
`derive_manifest.py` `LANE_LIBRARIES` after r300 and svga; the manifest's `libraries`, `units` and
`vendor` lists and `UPSTREAM.json`'s `files` are the union of the three lanes' derivations (no file of
one lane's list differs in another's; 2065 files, each hash checked against the vendored bytes),
and `NOTICE.txt` is `derive_manifest.notice()` re-run on the union with fx-gpuplat's two hand-written
notes on `include/GLES/glplatform.h` kept. The fx-nv30 sanitizer ignore list for `st_translate_program`
(`sdk/gallium/compat/sanitize-ignorelist.txt`) is gone: the listed patch 0001 bounds the copy, so the
nv30 TGSI path also runs fully checked.

## fx-svga round 2: the svga pipe driver and the svga/drm winsys

The VMware SVGA3D lane (`docs/directives/fx-svga.md`, round 2) builds the
`svga` pipe driver (`libsvga`, 57 units) and its DRM winsys (`libsvgadrm`,
13 units) from this tree. Its former lane copy `third_party/mesa-21.3.9-svga`
is gone: the manifest entries of both libraries come from a meson build of
the archive with `-Dgallium-drivers=swrast,svga` and otherwise the round-1
oracle options (`sdk/gallium/derive_manifest.py` docstring), re-derived with
`--libraries <the 14 core libraries> libsvga libsvgadrm`; the 14 core
library entries, the host profile and the 49 generators are unchanged. The
re-derivation vendored 127 more files (125 under `src/gallium/drivers/svga/`
and `src/gallium/winsys/svga/`, plus `src/gallium/auxiliary/os/os_mman.h`
and `src/gallium/auxiliary/util/u_debug_flush.h`), byte for byte from the
archive; `UPSTREAM.json` and `NOTICE.txt` are the tool's output.

Changes to upstream files: none.

Build-time adaptations (outside the vendored bytes):

| Adaptation | Where | Why |
| --- | --- | --- |
| `libsvga`, `libsvgadrm` in the module link | `sdk/gallium/build.py` `LINK_ORDER` | Mesa links them into `libgallium_dri` for `-Dgallium-drivers=svga`; here the `CG_FAMILY_SVGA` family (`sdk/gallium/svga.c`) references `svga_screen_create` and `svga_drm_winsys_screen_create`. |
| Forced include `sdk/gallium/drm_platform.h` in every C unit of `libsvgadrm` | `sdk/gallium/build.py` `LIBRARY_FORCED_INCLUDES` | The rule of `docs/design/gpu-platform-complete.md` 7.4 (fx-gpuplat round 2): the winsys maps buffer objects with `os_mmap`/`os_munmap` on its DRM descriptor (`vmw_screen_ioctl.c:691`, `:664`, `:717`; `src/gallium/auxiliary/os/os_mman.h` inlines `mmap`/`munmap`), which the header binds to the module's libdrm personality (`cg_drm_mmap`/`cg_drm_munmap`, `sdk/gallium/libdrm.c`): a DRM descriptor's mapping becomes a `CG_DRM_IOCTL_MAP`/`UNMAP` request of its display, every other mapping stays the C library's. The winsys' other descriptor calls (`fstat`, `os_dupfd_cloexec`, `close`: `vmw_screen.c:138`, `:153`, `:190`, `:207`) act on the personality's real descriptor unchanged. |
| svga glue include directories (`src/gallium/drivers/svga`, `.../svga/include`) | `sdk/gallium/build.py` `glue_command` | `svga.c` needs `svga_winsys.h` (`sws->have_coherent`, `sws->destroy`). |
| `sws->have_coherent` cleared by the family before `svga_screen_create` | `sdk/gallium/svga.c` | The winsys sets it for every vmwgfx >= 2.16 (`vmw_screen_ioctl.c:1142-1143`); the driver then reports `PIPE_CAP_BUFFER_MAP_PERSISTENT_COHERENT` (`svga_screen.c:366-367`) and creates persistently mapped buffers as coherent surfaces (`svga_resource_buffer_upload.c:193-199`). The CiukiOS vmwgfx port refuses coherent buffer objects (no write-protect dirty tracking of client mappings yet, fx-gpuplat D2), so the family runs the winsys in its pre-2.16 state. No vendored byte changes. |

Upstream behaviour recorded, not changed:

- The svga target leaks the winsys when `svga_screen_create` fails
  (`svga_screen.c:1127-1130`, `drm_helper.h:242-253`; the family destroys it).
- `vmw_ioctl_command` retries `DRM_VMW_EXECBUF` forever on
  `-EBUSY`/`-ERESTART` and calls `abort()` on any other error
  (`vmw_screen_ioctl.c:570-578`).
- With a kernel older than vmwgfx 2.17, `vmw_svga_winsys_host_log` uses the
  VMware backdoor port from user mode (`vmw_msg.c:451-466`, reached from
  `svga_screen_create`), so the family refuses such kernels before the winsys
  runs.

## fx-svga round 3: the TGSI input-mapping over-read (decision S11.13)

Round 2 built `st_program.c` without ASan stack redzones (`UNIT_SANITIZE`)
because `st_translate_program` (`src/mesa/state_tracker/st_glsl_to_tgsi.cpp:6669`,
`:6705`) copies `sizeof` its own `inputMapping[VARYING_SLOT_TESS_MAX]` (96
bytes) from the caller's array: `input_to_index[VERT_ATTRIB_MAX]` (32 bytes,
`st_program.c:626`) for vertex programs and `inputMapping[VARYING_SLOT_MAX]`
(64 bytes, `st_program.c:1058`) for fragment programs (ASan:
`stack-buffer-overflow`, `READ of size 96`, at the svga family's first
`glClear`). The lead's decision S11.13 (2026-11-25) asked for the upstream fix
"st: Fix 64-bit vertex attrib index for TGSI path" as a listed backport and
no sanitizer exemption. That commit is not a fix of this read: it is the
commit that introduced it (be6d584de43966ee58bf1fcac156ebf8040081d1, Neha
Bhende, 2021-10-14, main and staging/21.3, Part-of
<https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/13363>; the patch
text, read from a mirror of the repository because gitlab.freedesktop.org
and lists.freedesktop.org refused the automated fetches, adds exactly the
`inputMapping[VARYING_SLOT_TESS_MAX]` copy and the `memcpy`), and it is
already part of 21.3.9. Upstream never bounded the copy afterwards: 21.3.9 is
the last 21.3 release, and Mesa 22.2 removed the GLSL-to-TGSI path (GLSL is
always translated to NIR, TGSI drivers use `nir_to_tgsi`). There is therefore
no upstream fix to backport. The listed patch above is the minimal CiukiOS
change with the decision's intent (a listed change in the shared tree, no
sanitizer exemption): the copy takes only the entries each caller supplies,
so the result is unchanged for every index a program reads
(`t->inputMapping[attr]` with `attr` below the caller's bound). The
`UNIT_SANITIZE` entry of round 2 is gone. This deviation from the wording of
S11.13 is reported to the lead (fx-svga round 3 report).


## fx-i915 lane, gen3 (round 4, 2026-11-25): the i915 pipe driver and the i915/drm winsys

The Intel 915G/915GM/945G/945GM lane (`docs/directives/fx-i915.md`, round 4,
P6 client half) builds Mesa's `i915` pipe driver (`libi915`, 26 units) and
its DRM winsys (`libi915drm`, 4 units) from this tree, on libdrm 2.4.110's
`libdrm_intel` (the intel subset of `third_party/libdrm-2.4.110`, its `PATCHES.md`; one tree since fx-i915 round 9).
The manifest entries come from one meson oracle of the archive with
`-Dgallium-drivers=swrast,r300,svga,i915` and otherwise the round-1 options
(every lane of `derive_manifest.py` `LANE_LIBRARIES` in one oracle;
`LANE_LIBRARIES` order r300, i915, svga). The core, r300 and svga entries
came out identical; re-running `derive_manifest.py --out` on that oracle
reproduces `sdk/gallium/manifest.json` byte for byte, and
`derive_manifest.notice()` reproduces `NOTICE.txt` (1898 files). The
derivation vendored 49 more files, byte for byte from the archive: the 41
files of `src/gallium/drivers/i915/` the build reads, the 7 of
`src/gallium/winsys/i915/drm/`, and `include/drm-uapi/i915_drm.h`.

Changes to upstream files: none.

Build-time adaptations (outside the vendored bytes):

| Adaptation | Where | Why |
| --- | --- | --- |
| `libi915`, `libi915drm`, `libdrm_intel` in the module link | `sdk/gallium/build.py` `LINK_ORDER` | Mesa links `driver_i915` (`libi915` + `libi915drm`) into `libgallium_dri` for `-Dgallium-drivers=i915` (`src/gallium/meson.build`); `libdrm_intel` is the buffer manager the winsys calls. The `CG_FAMILY_I915` family (`sdk/gallium/i915.c`) references `i915_drm_winsys_create` and `i915_screen_create`, as the static DRM target does (`src/gallium/auxiliary/target-helpers/drm_helper.h:76-88`). |
| `-include sdk/gallium/drm_platform_ioctl.h` in every C unit of `libi915drm` (and of `libdrm_intel`, beside `drm_platform.h`) | `sdk/gallium/build.py` `LIBRARY_FORCED_INCLUDES` | The winsys reads the device ID with `ioctl(2)` on its DRM descriptor (`src/gallium/winsys/i915/drm/i915_drm_winsys.c:27`, `DRM_IOCTL_I915_GETPARAM`) instead of `drmIoctl`; the header binds `ioctl` to the module's libdrm personality (`cg_drm_ioctl`, `sdk/gallium/libdrm.c`: one request on the display's ioctl path for a DRM descriptor, the C library's `ioctl` otherwise), the rule of `docs/design/gpu-platform-complete.md` 7.4. |
| `/usr/include/libdrm` of `libi915drm` → `third_party/libdrm-2.4.110/{intel,include/drm,.}` | `sdk/gallium/build.py` `LIBRARY_SYSTEM_INCLUDES` | The oracle host compiled the winsys against its libdrm_intel development files (`intel_bufmgr.h`); the recipe reads the pinned libdrm 2.4.110 copies. The manifest's `-DWITH_GZFILEOP` of `libi915drm` is the oracle host's `pkg-config libdrm_intel` (libpciaccess) flag, kept as derived; no source reads it. |
| i915 glue include directories (`third_party/libdrm-2.4.110/intel`, `sdk/gallium/compat/i915`) | `sdk/gallium/build.py` `glue_command` | `i915.c` reads `i915_drm_winsys.h` (the winsys' buffer manager), which includes `intel_bufmgr.h`, and answers libdrm_intel's libpciaccess calls (`compat/i915/pciaccess.h`). |
| Winsys table entries decorated by the family before `i915_screen_create` | `sdk/gallium/i915.c` | `buffer_create_tiled` asks the upstream winsys for `I915_TILE_NONE` (the contract of `i915_winsys.h:147-156`; the winsys reports the mode it asked for, `i915_drm_buffer.c:72-82`, and the CiukiOS kernel port gives clients no fence-detiled GTT view); `buffer_map` records the mapping's purpose the winsys drops (`i915_drm_buffer.c:172-196`); libdrm's VMA cache is set to 0 (`drm_intel_bufmgr_gem_set_vma_cache_size`, `intel_bufmgr_gem.c:3047-3056`). Buffer-object maps are served as process-local shadows uploaded with `GEM_PWRITE` and read back with `GEM_PREAD` (no client mapping of the aperture, `gpu-platform-complete.md` 4.3). No vendored byte changes. |
| Every context's vertex buffers unbound before the driver's destroy | `sdk/gallium/i915.c` `context_destroy` | `i915_set_vertex_buffers` keeps a reference to each bound buffer (`i915_state.c:973-975`) and `i915_destroy` (`i915_context.c:137-166`) never releases them, while `cso_unbind_context` unbinds no vertex buffer (`cso_context.c:295-402`): each destroyed context kept the 512 KiB glBegin/glEnd upload buffer of `vbo_exec_vtx_map` (`vbo_exec_draw.c:248`). The family calls the driver's own `set_vertex_buffers(pipe, 0, 0, PIPE_MAX_ATTRIBS, false, NULL)` first; softpipe releases them in its destroy (`sp_context.c:116-117`). No vendored byte changes. |

Upstream behaviour recorded, not changed (host tests: `tests/host/test_gallium_i915.py`):

- Three upstream leaks of the i915 driver, suppressed by function name in the
  test's LeakSanitizer run (the r300 precedent above), none of them fixed in
  Mesa 24.1.7's copy of the same functions: `i915_delete_fs_state`
  (`i915_state.c:591-603`) never deletes the draw module's copy that
  `i915_create_fs_state` makes (`:546`, 3336 bytes per fragment shader);
  `i915_create_vs_state` (`:622`) never frees the `nir_to_tgsi` tokens it
  hands to `draw_create_vertex_shader`, which keeps its own copy
  (`draw_vs_exec.c:235`); `i915_destroy` never destroys the two transfer slab
  pools `i915_create_context` creates (`i915_context.c:206-207`; one slab
  page each per context that mapped a buffer or texture). Patching them is a
  lead decision (fx-i915 round 4 report).
- `i915_screen_create` also admits G33/Q33/Q35/Pineview and 945GME
  (`i915_screen.c:661-682`); the family admits only 915G, 915GM, 945G and
  945GM (lead decision 3) before the winsys runs. 0x258a (E7221), which
  Linux lists with the 915G (`i915_pciids.h` `INTEL_I915G_IDS`), is not in
  the Gallium driver's table.
- The static target leaks the winsys when `i915_screen_create` fails
  (`drm_helper.h:86-87`); the family destroys it.
- The fence wait of the winsys answers false after a completed wait
  (`i915_screen.c:607-617` compares the winsys' 0 with 1,
  `i915_drm_fence.c:65-80`); the family's present reads the result with a
  second, non-blocking query.
- libdrm 2.4.110 submits every batch with `DRM_IOCTL_I915_GEM_EXECBUFFER2_WR`
  (`intel_bufmgr_gem.c:2369`), the `_IOWR` form of the same request number.


## fx-r300 Round 10: one libdrm pin (2026-11-26)

All Gallium core, glue and profile compilation now resolves libdrm headers
from the integration's third_party/libdrm-2.4.110 tree, including its root
xf86drm.h and include/drm. No Gallium compile recipe uses the separate
libdrm-headers pin. Family subsets share the same tree. No Mesa byte
changed. The ATI DDX's previous-front radeon_bo_wait is explicitly retained
by the Round 10 contract; the actual DDX GPU-copy provider is not present
in this merge, so no claim of that presentation path is added here.


## fx-chromeh6 part 4: the VIA Chrome9 upstream core patches (2026-12-21)

`third_party/via-chrome9-f27a5925/patches/` holds eleven patches against
Mesa 26.2.2 and Linux 7.2. Six Mesa ones have 21.3.9 ports (0002-0007
above). The rest:

- `mesa-build.patch`: meson registration of the driver; replaced by
  `sdk/gallium/build.py` (`CHROME9_UNITS`, libchrome9 of the driver's
  `meson.build`).
- `mesa-dri-backbuffer.patch`: the DRI frontend passes
  `__DRI_IMAGE_USE_BACKBUFFER` on as `PIPE_BIND_BACKBUFFER` (the bit is
  defined in `sdk/gallium/chrome9/mesa26.h`). CiukiOS has no DRI frontend or
  loader; its frontend (`sdk/gallium/frontend.c:167`) creates window colour
  buffers that are not shared images (no `PIPE_BIND_SHARED`), and the
  driver tiles only shared back buffers (`chrome9_resource.c`
  `chrome9_tiled_back_buffer`: `BACKBUFFER` and `SHARED`), which the owner's
  CPU PRESENT copy could not read linearly anyway.
- `mesa-gallivm-legacy-booleans.patch`: gallivm (llvmpipe and the LLVM draw
  path); the CiukiOS core compiles no gallivm unit (`manifest.json`).
- `mesa-ntt-vertex-lod.patch`: sets 26.2.2's
  `nir_lower_tex_options.lower_invalid_implicit_lod` in `nir_to_tgsi`. 21.3.9
  has no such option because its `nir_lower_tex` always lowers an
  implicit-derivative lookup outside the fragment stage to an explicit LOD 0
  (`nir_lower_tex.c:1436-1443`), and `nir_to_tgsi.c:3006` runs it: already
  the patched behaviour.
- `linux-build.patch`: the kernel side (Kconfig/Makefile), replaced by
  `src/kernel/drivers/video/unichrome/chrome9/build.py`.
