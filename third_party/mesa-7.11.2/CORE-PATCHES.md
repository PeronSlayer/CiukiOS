# Mesa 7.11.2 shared classic core: changes to upstream code

The vendored files stay byte-identical to `MesaLib-7.11.2.tar.bz2` (SHA-256 in
`UPSTREAM.json`). A listed change is a unified diff in `sdk/mesa/patches/`,
applied exactly (`patch --fuzz=0`) by `sdk/mesa/build.py` (`CORE_PATCHES`,
`core_patched`) to a copy in `build/external/mesa-7.11.2-core-ciuki/`, which
every classic driver, profile (host, ciuki-i686, PE) and test tier compiles in
place of the vendored file. Driver-specific changes are listed beside their
driver (`I915-PATCHES.md`).

| File | Patch | Change | Origin |
| --- | --- | --- | --- |
| `src/mesa/program/prog_cache.c` | `sdk/mesa/patches/0001-mesa-dont-memcmp-off-the-end-of-a-cache-key.patch` | `struct cache_item` keeps its key's size; `_mesa_search_program_cache` compares it before `memcmp` (the `last` shortcut and the bucket walk); both insert functions record it | Backport of upstream Mesa commit `c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5` ("mesa: don't memcmp() off the end of a cache key.", Chris Forbes, authored 2013-04-01, committed to master 2013-04-06, Reviewed-by Paul Berry, marked a stable-branch candidate; parent `302f53dc2059`; Mesa 21.3.9 `prog_cache.c` 179-191 still has it). Commit checked 2026-11-25 on the Android mirror of Mesa's history, https://android.googlesource.com/platform/external/mesa3d/+/c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5 (one file, hunks `-37,6 +37,7`, `-174,7 +175,8`, `-183,7 +185,10`, `-207,6 +212,7`, `-235,6 +241,7`, identical to the listed patch); review thread https://lists.freedesktop.org/archives/mesa-dev/2013-March/036949.html, .../2013-April/037012.html, .../2013-April/037121.html. The upstream diff unchanged; it applies to the 7.11.2 release file with no offset. |
| `src/mesa/swrast_setup/ss_context.c` | `sdk/mesa/patches/0002-swsetup-defined-member-offset.patch` | Replace the null-pointer member/subtraction offset idiom with standard `offsetof`, preserving the exact SWvertex offsets | Reached by the R100 KMS meta-clear TNL path under UBSan. No rendering algorithm changes or sanitizer exemptions. |
| `src/mesa/swrast/s_span.c` | `sdk/mesa/patches/0003-swrast-clip-defined-interpolants.patch` | Advance only initialized fixed RGBA/Z fields with wide arithmetic; apply the deferred float/reciprocal-W clip offset once; use memmove for overlapping span arrays | fx-radeonops connected R100 stencil fallback exposed uninitialized obsolete indexStep in clip_span. Whole-class producer/consumer audit also found inactive fixed fields, attribute-bit confusion/double advancement and overlapping memcpy. Complete original span pipeline retained; no feature or sanitizer disabled. The fixed-colour advance is skipped for `ChanType == GL_FLOAT` because that channel type's consumer is `interpolate_active_attribs(FRAG_BIT_COL0)` (`s_span.c` 298-299), which applies leftClip to the float starts itself; the fixed fields are neither read nor guaranteed initialised there (review Low 4, `docs/design/mesa-drm-port.md`). |
| `src/mesa/tnl_dd/t_dd_vbtmp.h` | `sdk/mesa/patches/0004-tnl_dd-fake-projective-texture-clip-interpolation.patch` | The fake projective-texture interpolation (`HAVE_PTEX_VERTICES 0`) takes each end point's q from its TEX0 array (a vertex of the buffer) or from its stored w times its clip w (a vertex the clipper made), not from a stored w that `emit()` never wrote for a clipped vertex; the made vertex stores w * q, as `emit()` does, not w / q | CiukiOS change (fx-d3dbeta, 2026-12-19), not a backport: the drivers that compile this path (mga, i810) left Mesa in 8.0 and upstream never changed it. A header, so `sdk/mesa/build.py` `core_headers()` puts the patched copies' root ahead of the vendored `src/mesa` in `includes()` |

## Why (fx-i915 round 7, lead directive)

Mesa 7.11.2's `_mesa_search_program_cache` (173-190) compared a cached key
with `memcmp(c->key, key, keysize)`, the size of the key being looked up: a
read past a shorter cached key. The fixed-function program keys differ in size
(`texenvprogram.c` `make_state_key` returns `offsetof(struct state_key,
unit[nr_enabled_units])`), so any classic context that keeps fixed-function
fragment programs reads beyond a heap block; Mesa 7.11.2's i915 context (E7221)
showed it under ASan in fx-i915 round 6, which then suppressed the report in
its test. The backport removes the read; the suppression is gone.

Test: `tests/host/test_mesa_prog_cache.py` (`tests/host/mesa_prog_cache_test.c`,
ASan/UBSan): the patched copy passes; the unpatched release file stops with
`heap-buffer-overflow` in `_mesa_search_program_cache` on both paths.

## Why tnl_dd/t_dd_vbtmp.h (fx-d3dbeta, 2026-12-19)

The Mesa 7.11.2 drivers without projective-texture vertices (`mga/mgavb.c`,
`i810/i810vb.c`: `HAVE_PTEX_VERTICES 0`) fake a 4-component TEX0 by emitting
u = s/q, v = t/q and w = q * (1/clip w) (`emit()`, 268-280). When a
primitive crosses the clip volume, `tnl/t_vb_cliptmp.h` makes vertices
through `Render.Interp`, whose fake branch (532-549) recovered each end
point's q as the stored w over NdcPtr w. `emit()` writes no x, y, z or w for
a vertex outside the clip volume (`mask[i] != 0`, 236-241) and
`math/m_clip_tmp.h` `cliptest_points4` stores (0, 0, 0, 1) as its NdcPtr
entry, so the q of a clipped end point was the w the store held: 0 when the
previous vertex's `pv.q1 = 0` (300, dword 11: the next vertex's w in the
8-dword fake format) landed on it, otherwise whatever the store held. The
made vertex also stored w / q where `emit()` stores w * q. Every
clipped primitive with a 4-component TEX0 got wrong or non-finite texture
coordinates and rhw. Mesa's ARB_vertex_program results always have four
components (`tnl/t_vb_program.c`), so every WineD3D vertex-shader draw on
the G400 (the one DRI1 family with a GL vertex program besides R200, whose
hardware TCL does not use this template) took this path; a texture matrix or
Q texgen takes it in fixed function on mga and i810. On the G400 the
non-finite vertices met the kernel verifier (`src/kernel/drivers/video/
matrox/mesa_drm.c` `finite_vertex`), which refused `DRM_MGA_VERTEX` with
-EINVAL, and Mesa's `mgaioctl.c` then exits the process (`drmMgaSetFence:
-22`): WineD3D's screen-sized quad lies half a pixel outside the clip volume
(Wine 9 `dlls/wined3d/state.c` viewport position fixup), so the first draw
was enough.

The other templates of the class, audited in the same lane:

- mach64 compiles its own template, `mach64_native_vbtmp.h`, whose projective
  branch of `TAG(interp)` had the same NdcPtr read and the inverse q. Its
  projective vertices are real (hardware W), not faked. It is fixed by the
  numbered mach64 patch
  `MACH64-0002-native-projective-texture-clip-interpolation.patch`
  (`docs/validation/fx-mesamach64.md`,
  `tests/host/test_mesa_mach64_ptex_interp.py`).
- The Mesa 6.2.1 Glide driver (`sdk/voodoo/mesa`, `drivers/glide/fxvbtmp.h`)
  keeps each vertex's own 1/w (`oow`) in the store and rescales by it, so its
  interpolation is right.
- The Mesa 6.5.3 historical families (`sdk/mesa-historical`) are split. s3v
  has projective vertices (`HAVE_PTEX_VERTICES 1`) and does not compile this
  branch. trident (`HAVE_PTEX_VERTICES 0`) compiles the same branch of Mesa
  6.5.3's own `tnl_dd/t_dd_vbtmp.h`, whose `TAG(interp)` is identical to
  7.11.2's. This change applies to it at `--fuzz=0`; checked on a copy taken
  from `MesaLib-6.5.3.tar.gz`. That build belongs to lane fx-gpuhist, so
  applying it there is listed for the lead in `build/codex/d3dbeta-report.md`.

Test: `tests/host/test_mesa_ptex_interp.py`
(`tests/host/mesa_ptex_interp_test.c`, ASan/UBSan): the template
instantiated as mga and i810 do; the patched copy passes every case, the
release file makes the clipped vertex with a wrong w, u and v in every case.
`tests/host/win32/d3d9` `--driver mga` draws a WineD3D vs_1_1 quad (scene.c
`vshader89`) under D3D8 and D3D9.
