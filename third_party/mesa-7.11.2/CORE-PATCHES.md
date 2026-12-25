# Mesa 7.11.2 shared classic core: changes to upstream code

The vendored files stay byte-identical to `MesaLib-7.11.2.tar.bz2` (SHA-256 in
`UPSTREAM.json`). A listed change is a unified diff in `sdk/mesa/patches/`,
applied exactly (`patch --fuzz=0`) by `sdk/mesa/build.py` (`CORE_PATCHES`,
`core_patched`) to a copy in `build/external/mesa-7.11.2-core-ciuki/`, which
every classic driver, profile (host, ciuki-i686, PE) and test tier compiles in
place of the vendored file. Driver-specific changes are listed beside their
driver (`I915-PATCHES.md`; the unichrome driver's fixes of upstream memory
safety in `UNICHROME-PATCHES.md`).

| File | Patch | Change | Origin |
| --- | --- | --- | --- |
| `src/mesa/program/prog_cache.c` | `sdk/mesa/patches/0001-mesa-dont-memcmp-off-the-end-of-a-cache-key.patch` | `struct cache_item` keeps its key's size; `_mesa_search_program_cache` compares it before `memcmp` (the `last` shortcut and the bucket walk); both insert functions record it | Backport of upstream Mesa commit `c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5` ("mesa: don't memcmp() off the end of a cache key.", Chris Forbes, authored 2013-04-01, committed to master 2013-04-06, Reviewed-by Paul Berry, marked a stable-branch candidate; parent `302f53dc2059`; Mesa 21.3.9 `prog_cache.c` 179-191 still has it). Commit checked 2026-11-25 on the Android mirror of Mesa's history, https://android.googlesource.com/platform/external/mesa3d/+/c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5 (one file, hunks `-37,6 +37,7`, `-174,7 +175,8`, `-183,7 +185,10`, `-207,6 +212,7`, `-235,6 +241,7`, identical to the listed patch); review thread https://lists.freedesktop.org/archives/mesa-dev/2013-March/036949.html, .../2013-April/037012.html, .../2013-April/037121.html. The upstream diff unchanged; it applies to the 7.11.2 release file with no offset. |
| `src/mesa/swrast_setup/ss_context.c` | `sdk/mesa/patches/0002-swsetup-defined-member-offset.patch` | Replace the null-pointer member/subtraction offset idiom with standard `offsetof`, preserving the exact SWvertex offsets | Reached by the R100 KMS meta-clear TNL path under UBSan. No rendering algorithm changes or sanitizer exemptions. |
| `src/mesa/swrast/s_span.c` | `sdk/mesa/patches/0003-swrast-clip-defined-interpolants.patch` | Advance only initialized fixed RGBA/Z fields with wide arithmetic; apply the deferred float/reciprocal-W clip offset once; use memmove for overlapping span arrays | fx-radeonops connected R100 stencil fallback exposed uninitialized obsolete indexStep in clip_span. Whole-class producer/consumer audit also found inactive fixed fields, attribute-bit confusion/double advancement and overlapping memcpy. Complete original span pipeline retained; no feature or sanitizer disabled. The fixed-colour advance is skipped for `ChanType == GL_FLOAT` because that channel type's consumer is `interpolate_active_attribs(FRAG_BIT_COL0)` (`s_span.c` 298-299), which applies leftClip to the float starts itself; the fixed fields are neither read nor guaranteed initialised there (review Low 4, `docs/design/mesa-drm-port.md`). |
| `src/mesa/tnl_dd/t_dd_vbtmp.h` | `sdk/mesa/patches/0004-tnl_dd-fake-projective-texture-clip-interpolation.patch` | The fake projective-texture interpolation (`HAVE_PTEX_VERTICES 0`) takes each end point's q from its TEX0 array (a vertex of the buffer) or from its stored w times its clip w (a vertex the clipper made), not from a stored w that `emit()` never wrote for a clipped vertex; the made vertex stores w * q, as `emit()` does, not w / q | CiukiOS change (fx-d3dbeta, 2026-12-19), not a backport: the drivers that compile this path (mga, i810) left Mesa in 8.0 and upstream never changed it. A header, so `sdk/mesa/build.py` `core_headers()` puts the patched copies' root ahead of the vendored `src/mesa` in `includes()` |
| `src/mesa/main/texstate.c` | `sdk/mesa/patches/0005-mesa-texture-matrix-stack-texstate.patch` | `glActiveTexture` in `GL_TEXTURE` matrix mode selects a texture matrix stack only for a unit below `MaxTextureCoordUnits` | CiukiOS change (fx-d3dbeta round 2, 2026-12-20), not a backport: Mesa 21.3.9 `texstate.c` 330-334 still selects the stack for every accepted unit. One change with 0006 and 0007 |
| `src/mesa/main/matrix.c` | `sdk/mesa/patches/0006-mesa-texture-matrix-stack-matrix.patch` | `invalid_texture_matrix`: `glFrustum`, `glOrtho`, `glPushMatrix`, `glPopMatrix`, `glLoadIdentity`, `glLoadMatrix`, `glMultMatrix`, `glRotate`, `glScale` and `glTranslate` raise `GL_INVALID_OPERATION` in `GL_TEXTURE` mode at a unit at or above `MaxTextureCoordUnits` (OpenGL 2.1 section 2.11.2); `glMatrixMode(GL_TEXTURE)` selects a stack only below it | As 0005 |
| `src/mesa/main/get.c` | `sdk/mesa/patches/0007-mesa-texture-matrix-stack-get.patch` | `GL_CURRENT_MATRIX_ARB`, `GL_TRANSPOSE_CURRENT_MATRIX_ARB` and `GL_CURRENT_MATRIX_STACK_DEPTH_ARB` raise `GL_INVALID_OPERATION` in that state (OpenGL 2.1 section 6.1.2) | As 0005 |
| `src/glsl/opt_copy_propagation.cpp` | `sdk/mesa/patches/0008-glsl-copy-propagation-killed-all-initialized.patch` | The visitor's constructor sets `killed_all = false` | Backport of the upstream initialisation (Mesa 21.3.9 `opt_copy_propagation_elements.cpp` 276-278 and `opt_constant_propagation.cpp` 84-85 set it in the constructor; 7.11.2's `opt_copy_propagation.cpp` became `opt_copy_propagation_elements.cpp` upstream). The upstream commit could not be fetched on 2026-12-20 (the Android mirror answered 401); the change is the one line |
| `src/glsl/opt_copy_propagation_elements.cpp` | `sdk/mesa/patches/0009-glsl-copy-propagation-elements-killed-all-initialized.patch` | The visitor's constructor sets `this->killed_all = false` | As 0008 |
| `src/glsl/opt_constant_propagation.cpp` | `sdk/mesa/patches/0010-glsl-constant-propagation-killed-all-initialized.patch` | The visitor's constructor sets `killed_all = false` | As 0008 |

## Fixed-function drawing and compressed uploads (fx-gtaperf)

These are local changes against 7.11.2. The Savage loader in
`sdk/mesa/drivers/savage/savage.c` enables Mesa's existing
`GL_EXT_vertex_array_bgra` support. Its software TNL path already reads
normalised BGRA bytes in `t_draw.c`. No texture extension gate changes.
Patch 0018 applies to the existing Savage port at `a2bba879b`, including
the copied-device upload hook and the fx-gtamenu2 dirty-tile cleanup.
The host patch check pins that input separately from the release digest.

| File in src/mesa | Patch in sdk/mesa/patches | Change and basis | Upstream |
| --- | --- | --- | --- |
| `tnl/t_vb_light.c` | `0011-tnl-validate-changing-shininess.patch` | Follow the comment in update_materials. prepare_materials validates before the loop. Only the two shininess bits invalidate the tables in main/light.c. | Mesa 10.0.5 still carries the XXX at t_vb_light.c:210–213. This implements that suggestion. |
| `main/api_arrayelt.c` | `0012-mesa-bgra-array-element.patch` | Keep glArrayElement colour order consistent with the TNL array decoder for normalised BGRA bytes. Use typed dispatch for both conventional colours and generic attributes. Emit attribute zero last via Vertex4f, avoiding the unsigned-byte end sentinel. | Local. Mesa 10.0.5 api_arrayelt.c has no BGRA handling. |
| `main/get.c` | `0013-mesa-bgra-array-size.patch` | Report the BGRA size token for conventional colour arrays, after patch 0007. | Local. The EXT state table includes BGRA. Mesa 10.0.5 still returns the component count for attribute size. |
| `main/varray.c` | `0014-mesa-bgra-attribute.patch` | Apply the [EXT_vertex_array_bgra](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_vertex_array_bgra.txt) normalisation rule and size query for generic attributes. | Local. [ARB v2](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_vertex_array_bgra.txt) and EXT rev. 5 specify INVALID_VALUE. Mesa 10.0.5 varray.c:282–289 uses GL 3.3 core INVALID_OPERATION and :740–741 returns array->Size. |
| `main/texstore.c` | `0015-mesa-compressed-mip-rows.patch` | Copy the final block row even for 2- and 1-texel mips. Check the destination before copying. See [EXT_texture_compression_s3tc](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt) and compressed_subtexture_error_check in main/teximage.c. | The rounded row count matches Mesa 8.0.5 main/texstore.c:4816. The destination check is local. |
| `tnl/t_draw.c` | `0016-tnl-draw-scratch.patch` | Reuse the first two small conversion blocks in get_space, typically colour and index data. Larger conversions and other blocks still expire after one pipeline run. | Local, no upstream counterpart. |
| `tnl/t_context.c` | `0017-tnl-destroy-scratch.patch` | Release the two lazy blocks from 0016 on context destruction. The zeroed TNLcontext owns at most 2 KiB of retained data plus two pointers. | Local, paired with 0016. |
| `drivers/dri/savage/savagetex.c` | `0018-savage-active-mips.patch` | Compute tile counts from each image. Reconsider the resident range when the base, maximum, LOD or minification changes. Retire changed layouts through the original timestamp and swap-out code. Program both S4 units and the S3D descriptor from the uploaded first level. Use Clang's inline copies for constant-sized PE subtile rows. Record the last frame in the existing age field to select the eviction direction in 0019. Followed by 0021. | Local. Mesa removed Savage in 8.0. |
| `drivers/dri/common/texmem.c` | `0019-dri-texture-eviction.patch` | The default entry point retains LRU. A single Savage heap whose LRU texture was used this frame walks the same list from the MRU end on allocation failure, following [Microsoft's managed texture policy](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/resource-management-best-practices). Keep the bound and reserved protections. The private device counts successful presents for the loader, including selected-plane presents. Count each resident swap separately from destruction, including DRI invalidations. | Local. No upstream counterpart for directional eviction or these counters. |
| `drivers/dri/common/texmem.h` | `0019-dri-texture-eviction-header.patch` | Keep swap counters per heap and declare the ordered allocator and frame query for the classic driver units. | Local, paired with 0019. |
| `vbo/vbo_split_copy.c` | `0020-vbo-split-copy-keep-bgra.patch` | Preserve src->Format on replay of raw attributes. Use client pointers directly when there is no buffer object. | Matches upstream. Mesa 19.0.0 `tnl/t_split_copy.c:531` copies the source vertex format, including BGRA (`main/mtypes.h:462-471`); 18.3.0 `:540` still sets GL_RGBA. The client-pointer selection matches 21.3.9 `:455-461` and `:476-481`. 7.11.2 `vbo_split_copy.c:515` and 10.0.5 `:523` hard-code GL_RGBA. |
| `drivers/dri/savage/savagetex.c` | `0021-savage-dirty-texture-upload.patch` | Applied after 0018. Dirty 2 KiB tile runs and reader-ticket ordering, submit before reuse of a fresh block, residency check, allocation, submission and upload under one hardware lock, software texturing for an object left without a block. See the 0021 section. | Local. Mesa removed Savage in 8.0; ordering follows upstream DRM 2.3's per-heap wait instead of a full drain. |

Coverage is in `tests/host/mesa_savage_test.c`, `tests/host/mesa_wgl_test.c` and the D3D8 `--rwframe`
test in `tests/host/win32/d3d9`. See `docs/validation/fx-gtaperf.md`.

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

## Why the texture matrix stacks (fx-d3dbeta round 2, 2026-12-20)

`glActiveTexture` accepts every unit below
`MAX2(MaxCombinedTextureImageUnits, MaxTextureCoordUnits)` (`texstate.c`
304-310): 32 on a context that keeps the core default of
`MAX_COMBINED_TEXTURE_IMAGE_UNITS` (the i830 context on Intel gen2, Savage,
the G400 and the other classic drivers that do not lower it), 24 on i915
(the E7221). The context has `MAX_TEXTURE_UNITS` (16, `config.h` 138)
texture matrix stacks. In `GL_TEXTURE` matrix mode, `glActiveTexture` and
`glMatrixMode` pointed `ctx->CurrentStack` at `TextureMatrixStack[unit]`
for any accepted unit, past the array from unit 16, and every matrix
command then wrote through it. WineD3D binds its dummy textures on every
combined unit and leaves the last one active; the meta clear restores it in
`GL_TEXTURE` mode (`drivers/common/meta.c` `_mesa_meta_end`), so the first
Direct3D 7 `Clear` on Intel gen2 computed `TextureMatrixStack[31]` (UBSan:
`texstate.c:322`, index 31 out of bounds for `gl_matrix_stack[16]`).

OpenGL 2.1 section 2.11.2 (p. 47): "If the texture coordinate set number
corresponding to the current value of ACTIVE TEXTURE is greater than or
equal to the implementation-dependent constant MAX TEXTURE COORDS, the error
INVALID OPERATION is generated by any such command" (the commands that use
the current matrix stack in `GL_TEXTURE` mode); section 6.1.2 (p. 249) says
the same of the queries of that state. The patches do exactly that, which is
also what the disabled block of `_mesa_MatrixMode` asks for ("do error
checking in other places when we actually try to access texture matrices
beyond MaxTextureCoordUnits"). `GL_TEXTURE_MATRIX` and
`GL_TEXTURE_STACK_DEPTH` already had `EXTRA_VALID_TEXTURE_UNIT`. Every
other `TextureMatrixStack[]` index of the core is bounded (loops over
`MaxTextureCoordUnits`, the ARB program parser's limit, a `MIN2` clamp in
`prog_statevars.c`). `GL_TRANSPOSE_TEXTURE_MATRIX_ARB` always reads stack 0
(`get.c:922`, `CONTEXT_MATRIX_T(TextureMatrixStack)`), upstream behaviour
left unchanged here and identical in Mesa 21.3.9 `get_hash_params.py:850`.
The Mesa 6.5.3 and 6.2.1 module families size the stack array by
their unit limit (8), so they have no such index.

## Why killed_all (fx-d3dbeta round 2, 2026-12-20)

The three GLSL visitors save `killed_all` when they enter a function
signature (`visit_enter(ir_function_signature *)`: `bool orig_killed_all =
this->killed_all;`), set it to false for the body and restore the saved
value on leaving. The 7.11.2 constructors never set the member, so the first
save reads an uninitialised `bool`. UBSan stopped on Intel gen2 at
`opt_copy_propagation_elements.cpp:145` ("load of value 117, which is not a
valid value for type 'bool'") and then at `opt_constant_propagation.cpp:223`
(value 167). Inside a function body the flag is always written before it is
used, so the value read is only carried back out and the compiled shaders
were not affected; the read is undefined behaviour all the same.

Host sanitizer note (`sdk/mesa/build.py`, host builds only): `src/glsl/
ralloc.c` is compiled without `-fsanitize=function`. Its destructor
callback calls a C++ destructor through `void (*)(void *)` by design (Mesa
21.3.9 `util/ralloc.h` 491-496, `DECLARE_ALLOC_CXX_OPERATORS_TEMPLATE`, does
the same); a patched header cannot take its place because the unit
includes it from its own directory.

Test: `tests/host/test_mesa_core_d3dbeta.py` (release pins, exact
patches, the compiled copies, the matrix-command and index audit).
`tests/host/win32/d3d9/mesa_common.inc` `texture_matrix_units` checks the
GL behaviour at `coords - 1`, `coords` and the highest accepted unit on every
Direct3D family (falling back to `GL_MAX_TEXTURE_UNITS` when
`GL_MAX_TEXTURE_COORDS` is unavailable), and the
UBSan runners of Intel gen2 and the E7221 run the Direct3D 7, 8 and 9
scenes clean.

## 0021: Savage dirty texture upload (fx-hlslow)

Upstream: [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
archive SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
The existing vendored port is preserved. Its original source pin in
`UPSTREAM.json` is unchanged. `sdk/mesa/build.py` applies
`0021-savage-dirty-texture-upload.patch` with `--fuzz=0` to a content-addressed
copy, after `0018-savage-active-mips.patch`, of the complete `src/mesa/drivers/dri/savage/savagetex.c` in every
host/native/PE profile. No replacement texture renderer or new source import.

Changes in that patch (fx-hlslow):

- Compute the number of tiles as the product of two rounded dimensions.
  The original left-associated multiply/divide overcounted, e.g. 17 instead
  of 16 for 128x128 at 16 bits. This prevented `savageMarkDirtyTiles` from
  accepting the vector. Patch 0018 already computes each mip's count
  from that mip's image; 0021 does not duplicate that change.
- Use an unsigned mask when marking tile 31.
- Submit Mesa's buffered readers before overwriting a resident allocation
  that its command buffer names. Always submit before newly allocated
  storage is reused, including partial overlap with an evicted allocation.
  Sample residency after the hardware lock ages the heaps. Buffered
  vertices are emitted before that lock, because `savageFlushVertices` may
  submit a full buffer through `savageFlushCmdBuf`, which takes the lock
  itself. The residency check, the allocation, the submission and the
  upload then share one critical section (fx-hllows round 2). The original
  function released the lock between the allocation and the upload, so
  another context could age the block out at the second lock; fx-hlslow's
  early return there left the object without a heap.
  Replace the DRM-minor upload wait branch with the port's verified
  per-page reader tickets. The loader still reports DRM 2.2, preserving
  batching without an extra event on every texture bind.
- After a failed allocation (upstream's `heap == -1` return) the object has
  no heap or block, and upstream's three callers read
  `t->base.heap->heapId` regardless. They now texture that unit in software
  (`SAVAGE_FALLBACK_TEXTURE`, cleared by `savageUpdateTextureState` at the
  next validation), as the r128, mga and i810 drivers of the same release
  fall back for a non-resident object (fx-hllows round 2). See
  `docs/validation/fx-hllows.md`.
- Keep the original `savageUploadTexLevel` and subtile copier. For complete,
  uncompressed 2 KiB tiles, transport contiguous dirty runs through the
  existing `cm_texture_update`, then consume the dirty vector. New storage
  is transported whole. Compressed, tiny and incomplete layouts are marked
  whole and retain the whole-object transport, so consuming other vectors
  cannot lose a later update. No cache invalidation register sequence changes.

The kernel tracks both validated texture units, complete mip footprints,
card and AGP heaps, inherited state and rejected command prefixes by the
existing physical command-buffer tickets. It conservatively rounds to
4 KiB pages. Reads, framebuffer access and teardown keep their full barriers;
WC write drains, uncached fallback and AGP cache writeback are retained.
See [validation](../../docs/validation/fx-hlslow.md) for sources, evidence and
hardware limits. Tests: `tests/host/test_mesa_savage.py` and the Mesa transfer,
async and owner cases in `tests/host/test_render3d.py`.

## fx-hllight: GPU-ordered Savage texture uploads (driver behaviour; no Mesa unit changed)

Owner decision 2026-12-22. Upstream Mesa 7.11.2 savage waits before every dirty
texture upload: `savagetex.c savageUploadTexImages` 1039-1049 waits for the heap
timestamp event (DRM 2.3) or flushes and waits for an idle engine
(`WAIT_IDLE_EMPTY_LOCKED`). Patch 0021 replaced that with the verified reader
ticket of the uploaded pages (fx-hlslow); the CiukiOS owner then still waited for
that reader, the batch just submitted, before the CPU store.

Since fx-hllight the owner (`src/kernel/drivers/video/s3savage/texture_stage.h`,
`savage3d.c savage3d_mesa_stage_upload`, `savage3d_owner.c mesa_transfer`) does
not wait when the pages still have a reader in flight: it writes the bytes Mesa
already tiled into a staging ring in card memory carved from the end of the
client's card texture heap (the heap Mesa receives is smaller by the ring and a
guard page), and the 2D engine copies them into the texture with the X.Org EXA
copy (`xf86-video-savage 2.3.9 savage_exa.c SavagePrepareCopy`/`SavageCopy`
352-428, linear `SavageSetBD` descriptors) inside the command stream, after the
readers. Rationale: trial upd14m (Half-Life, T23) blocked the game 170-340 ms per
second in these waits. Mesa's own code path is unchanged: it calls
`cm_texture_update` where 0021 does, and re-emits the texture address after the
upload (`savagestate.c` 1355-1386), which flushes the texture cache. The ring
full after one poll and one flush, an AGP destination, a range the copy cannot
take, pages that wait for their first use (lazily zeroed) or no retained claim
keep the reader-ticket wait. See [validation](../../docs/validation/fx-hllight.md).

Part 2 (review r1 finding 2 and section 6, the fold): the copy is placed as Mesa
7.11.2 i915 places a busy texture's blit, not as a batch of its own.
`intelTexSubImage` first submits the current batch (`intel_tex_subimage.c` 66,
`intel_flush`, `intel_context.c` 516), finds the destination busy (91,
`drm_intel_bo_busy`), writes the texels into a temporary buffer and emits the
blit into the next batch (176, `intelEmitCopyBlit`; `intel_blit.c` 140
`intel_batchbuffer_require_space`, 192-205 `BEGIN_BATCH_BLT ... ADVANCE_BATCH`,
207 `intel_batchbuffer_emit_mi_flush`) with no exec, fence or event of its own.
Patch 0021's submission of Mesa's buffered readers before the upload is the
`intel_flush` and stays. The owner keeps each stored copy as a pending prefix of
the client and feeds it in front of the words of the client's next control's
first submission, framed `BCI_CMD_WAIT|WAIT_2D|WAIT_3D`, planemask, the copies,
`BCI_CMD_WAIT|WAIT_2D|WAIT_3D` (the `MI_FLUSH` counterpart; Linux v6.1.100
`savage_state.c` 54/80/277 waits mid-stream the same way). The copies' pages and
ring slots take that control's final ticket, the value 0021's reader ages get.
What needs a copy before a next control does (an upload over its pages that the
copy cannot take, a READ, a plane or AGP transfer, a full prefix or ring, the
claim's hold expiry, a presentation, close) sends the prefix first as a fenced
batch of its own; a lost or quarantined engine, a generation change (the claim's
resume refused) or a refused submission drops it. No Mesa unit changes. Tests:
`tests/host/savage3d_async.inc hllight_staged3d`, `savage3d_owner_test.c` variant
100, the `fold` policy of `tests/host/mesa_hllight.inc` (validation, section 2).
Part 3 (review r2 finding 1): an upload that still waits after the prefix was
sent for it (prefix or ring full) waits for that batch, not for the ticket read
before staging: the owner reads the pages' ticket again after any staging attempt
that did not store, so the direct store follows the flushed copy. i915's CPU path
orders the same way: `intel_miptree_image_map` (`intel_mipmap_tree.c` 347/357)
calls `intel_region_map` (`intel_regions.c` 111-125), which submits the batch
(`intel_flush`) and then maps the buffer (`drm_intel_bo_map` or
`drm_intel_gem_bo_map_gtt`), a GEM set-domain that waits for every batch that
references the buffer, an earlier blit into it included.

CiukiOS glue only, also fx-hllight: `sdk/mesa/drivers/savage/savage.c
texture_stats` reports the bytes of evictable placeholders (`texmem.c
driTexturesGone` objects with no texture and not reserved, left over the whole
heap by `driAgeTextures`' reset of a zeroed SAREA) as `placeholder`, apart from
`used`; the allocator is unchanged.

## fx-intelops Round 8: i810 native frontend (platform glue only)

No pristine Mesa source changed. `sdk/mesa/drivers/i810/i810.c` and
`i810_wire.c` connect the real original InitScreen/CreateContext/CreateBuffer/
MakeCurrent/UnbindContext/SwapBuffers/Destroy methods to the kernel's native
DRI records through private `glx_wire.h` requests. The complete configuration
list comes from original InitScreen; this is not a substituted renderer or
in-kernel Mesa. Failed creation rolls native PREPARE back. Rebound compares
server/connection generations and reinstalls the records for surviving real
Mesa objects after a file/lease transition. The old copied verifier explicitly
refuses this transport, preserving its existing personality.

A newly tested failure before the texture group was installed exposed a heap
whose swapped-list head lived inside the soon-freed i810 context. The native
loader now destroys that unpublished heap through original driDestroyTextureHeap
while its head is live; normal shared-group lifetime is unchanged. This fixes
the entire pre-group failure path, including context-commit/OOM failures.
Read-only QUERY capability contexts have no opened DRM file: they skip the
native GLX handshake while retaining the actual Mesa visual/context API and
the existing prohibition on hardware operations. The WGL capability/window
regression exercises this alongside ordinary rendering contexts.

## fx-intelops Round 9 private transport corrections

No original Mesa unit changed. drivers/i810/glx_wire.h (private, uninstalled)
documents HELLO's output-only epoch/connection and CONFIG-needed flag. Native
module no-DRI returns ENODEV, so frontend fallback on EOPNOTSUPP continues to
mean transport absent. Kernel admission is shared with the copied verifier;
Mesa i810EmitDrawingRectangle's DR3 (width/height, one past the last pixel
on an inclusive hardware maximum; "exclusive" corrected in Round 10) stays
accepted. The kernel
keeps no texel copy: module clients share the original AGP texture heap, one
owner at a time; a claim empties it and answers -ESTALE, and sdk/mesa/device.c
(CiukiOS glue, not a Mesa unit) replays every uploaded granule from the
process's RAM image and retries the request (bounded), as a DRI1 client
re-uploads textures another context kicked out (driAgeTextures). The
original heap capacity is retained.

## fx-intelops Round 10 (review r3 findings 2 and 5)

No original Mesa unit changed. i810state.c:660-667's DR3 stays accepted; the
kernel module gives each client one guard scanline after its depth plane
(third_party/linux-dri1-drm/i810/PATCHES.md, Round 10). sdk/mesa/device.c
(CiukiOS glue) documents its replay bound: a request still -ESTALE after four
replays (four claims by other processes, each between a replay and its
retry) returns -ESTALE to the driver, and i810FlushPrimsLocked ignores
DRM_I810_VERTEX's result (i810ioctl.c:407-409, 454-456), so that batch is
dropped from the frame. The heap scrub on a claim is a CiukiOS isolation
addition, now limited to the granules written since the previous claim.
