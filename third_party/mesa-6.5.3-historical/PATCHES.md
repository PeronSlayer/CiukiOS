# Upstream preservation

No changes to the original archive or the exposed upstream files.
`sdk/mesa-historical/build.py` applies these checked adaptations only to a
build-directory copy, retaining all notices:

1. `s3v_tritmp.h`: four negative colour-delta shifts become multiplication by
   128; eight packed signed high-half shifts become unsigned shifts; four
   flat colour/alpha high-half shifts become unsigned shifts. These preserve
   the original 32-bit register bits while removing C shift undefined behaviour
   on the reached colour-triangle path. Texture/line paths are not qualified.
2. `s3v_regs.h`: the command's bit 31 uses an unsigned literal. With the
   original signed shift, nonrecovering UBSan necessarily terminates context
   creation and the optimizer removes everything after that operation.
3. `s3v_context.c`: remove the stale `s3vInitSpanFuncs` call. Its replacement
   already exists upstream: `s3v_xmesa.c` calls `s3vSetSpanFunctions` for each
   renderbuffer. No empty span implementation is supplied.
4. `s3v_screen.c`: release the region descriptor allocation on every screen
   failure/close path, check its allocation and clear the destroyed pointer.
   The upstream mapping/unmapping loop remains disabled.
5. `s3v_xmesa.c`: destroy the texture heap after the Mesa context.
6. `s3v_tex.c`: call the matching core's `_mesa_delete_texture_object` after
   releasing the driver data, including objects that have no driver data.
   This restores the Mesa 6 callback lifetime contract. The original callback
   retained ten default/proxy texture objects per context. Add `texobj.h` for
   its original declaration.
7. `s3v_vb.c`: initialize the vertex stride for every context, keeping only the
   shared setup-table initialization behind the original first-time guard.
8. `trident_context.h`: route both 32-bit and byte MMIO helpers to an opaque
   copied capture. Records retain width as well as register/value. No GPU
   mapping is exposed or opened by these probes.
9. `trident_context.c`: invoke the existing `tridentFreeVB` during context
   teardown. The private loader shim supplies its missing prototype.
10. The primitive probes include the complete original `*_tris.c` units once.
    Private loader shims likewise replace `s3v_xmesa.c`/`trident_context.c`
    compilation with one complete inclusion and expose their existing static
    driver tables. ViRGE's original obsolete screen bootstrap was disabled;
    preserving only its unused static table let the compiler discard its
    callbacks even without linker section removal.
11. Build all 180 matching C core units plus seven common DRI units from their
    upstream source lists. The full core includes its C GLAPI dispatcher
    (`IN_DRI_DRIVER` is unset for core compilation); driver/common units use
    the DRI remap table. Reuse `sdk/mesa/dri_platform.c`'s device services with
    `CIUKI_MESA_DRI6`; only its Mesa 7 drawable wrappers are excluded. Complete
    original libdrm hash/PRNG utilities and recorded allocator glue close the
    remaining DRI utility symbols (their patches are recorded separately).
12. `s3v_context.h` adds private sticky transport-error and packet-reservation
    fields and includes `s3v_transport.h` after the complete context record.
    The private glue overrides only DMA staging macros; the original setup
    arithmetic and register packing remain. Each buffer acquisition is one
    shared `drmDMA` call; validate the reply and RAM-map bounds/alignment and
    refuse duplicate/overlapping buffers. Check every packet write and retain
    failed staging data. Reset and simple lock/flush/unlock use the shared
    `drmCommandNone` indices from the **module** header (1/10/11/12), with
    sticky failures and the matching Mesa core's GL error service. No raw
    `ioctl` remains in the complete ViRGE module's undefined symbols.
13. `s3v_context.c` replaces the two unbounded `GET_FIRST_DMA` expansions with
    checked staging initialization and calls the original complete destructor
    on either DMA or reset failure. `s3v_inithw.c` returns immediately on a
    failed shared reset; the loader shim exposes the original destructor for
    this unwind. The primitive probe also uses the checked staging transport
    and links its actual namespaced core/error service.
14. `s3v_span.c`: check flush/lock before the original templates compute
    framebuffer addresses or access pixels/readback output. A failed begin
    returns from the void callback. Cast the ARGB8888 alpha high-half shift
    to unsigned (including the monochrome pack), preserving its bits without
    signed-shift undefined behaviour.
15. `s3v_texmem.c`: refuse an already-failed context before allocation/LRU
    changes; check flush/lock before upload and unlock before clearing dirty
    images. Cast all six packed second-texel shifts to unsigned. The original
    texel conversions and allocation/LRU algorithm stay.
    This is client error propagation, not verified texture/resource admission.
16. `s3v_tex.c`: report `GL_OUT_OF_MEMORY` and return before using a failed
    private texture-object allocation. Preserve the old binding state.
17. Both original driver constructors check all four matching-core helper
    creation results and the driver vertex store; ViRGE additionally checks
    its texture heap. Publish the private context before helper creation and
    use the original destructor to unwind the initialized subset, guarding
    each helper destructor. Existing complete successful teardown is retained.
18. Matching core `vbo_context.c`: check the first allocation before use;
    release that provisional object and clear `swtnl_im` if arrayelt creation
    fails. No replacement VBO implementation or stub is added. These checks
    do not establish exhaustive nested-allocation OOM safety of Mesa 6.5.3.
19. Both drawable factories check framebuffer/front/back/depth allocations
    before dereferencing them, releasing the partially attached framebuffer
    on failure. Trident's screen initializer also copies the existing `cpp`
    field from its original DDX record; without that omitted assignment its
    ordinary drawable factory asserts on every valid screen. No Trident
    span callback or new renderer is supplied.
20. Both drawable factories use the existing fallible software stencil and
    accumulation attachment helpers directly, instead of the void wrapper
    which discards allocation failures. Release the partial framebuffer on
    either failure. Original attachment storage/rendering is unchanged.
21. `s3v_xmesa.c`: handle a null current context before accessing its drawable.
    Use the matching core's original null-context binding service. No new
    context-binding implementation or public ABI is introduced.
22. Matching core `vbo_context.c`: check the existing execution vertex buffer
    after `vbo_exec_init` and run `_vbo_DestroyContext` on allocation failure.
    This covers the third nested VBO allocation, which was previously ignored.
23. Matching core `context.c`: after attributes have initialized successfully,
    unwind either dispatch-table allocation failure through the original
    `_mesa_free_context_data` and return failure. The upstream path freed
    shared state and continued into dispatch initialization; complete cleanup
    releases the attributes/tables and decrements shared ownership, preserving
    an existing context's group. Earlier attribute-init failures remain a
    separate audit item; no exhaustive core OOM claim is made.
24. Matching core `context.c`: check all provisional shared hash tables before
    use, and include the missing ATI shader table in the original partial
    cleanup. No shared group is published if any constructor allocation fails.
25. Matching core `texobj.c`: return NULL before initializing a failed texture
    object allocation. This is the original factory for both shared default
    objects and per-context proxies; its callers already test its return value.
26. Matching core `texstate.c`: check texenv cache storage, clear deleted proxy
    pointers after partial cleanup, and guard absent proxy/cache storage in
    destruction. At the original failed-attribute boundary, `context.c` calls
    the full context-data destructor, preserving an existing sharing group.
27. Matching core `texstate.c`: release the actual five bindings of each
    texture unit at context close, balancing `_mesa_init_texture` and the
    original BindTexture references. The original code never released these
    references. Shared default-texture counts must survive successful, proxy/
    cache OOM and dispatch OOM creation/close roundtrips unchanged. Shared
    resident ViRGE texture ownership remains a separate unresolved boundary.
28. Matching core `vbo_exec_array.c`: bound `bind_array_obj`'s generic mirror
    copy by that array's actual element count. The original loop writes 32
    entries into the 16-element mirror on an ordinary `glDrawArrays`, corrupting
    the following state. Preserve all 16 original attribute mappings and retain
    nonrecovering sanitizer checks; no new renderer or API is introduced.
    Since fx-i740 round 9 this is the upstream fix itself, applied verbatim by
    `patch_vbo_bind_array_obj`: Mesa commit
    `8da09e6924ca22ba7951d5a7673dfab2a711a997` (Brian Paul, 2009-05-21, "vbo:
    fix incorrect loop limit in bind_array_obj()",
    https://gitlab.freedesktop.org/mesa/mesa/-/commit/8da09e6924ca22ba7951d5a7673dfab2a711a997,
    first released in Mesa 7.5; Mesa 7.7 keeps the bound, re-expressed by
    `8e3f6c0f96eb` as `Elements(arrayObj->VertexAttrib)` once 7.x had sized
    that array `MAX_VERTEX_ATTRIBS`). The hunk loops to `MAX_VERTEX_ATTRIBS`
    (16 in 6.5.3 `main/config.h`) with its two asserts; 7.7's literal
    `Elements(arrayObj->VertexAttrib)` would be 32 here (6.5.3 sizes it
    `VERT_ATTRIB_MAX`), so it is not used. Every Mesa 6.5.3 family takes the
    same change: ViRGE and Trident through `patch_failure_paths` (host and
    `target.py` builds), the Intel740 through `i740/build.py` `extract` (PE,
    native, host/WineD3D module and probe builds).
29. Matching core attribute initialization: propagate evaluator-map, lighting
    table and matrix-stack/vector/inverse allocation failure through checked
    private initializer results (with matching build-copy declarations).
    Check buffer-object factories before initialization, and required buffer,
    program-string, query-table, default-array and viewport storage at the
    original context boundary. Guard absent lighting lists, matrix stacks,
    query tables and buffer objects during existing complete cleanup. The
    whole-module oracle fails every actual `_mesa_create_context` allocation
    in both shared and unshared construction. This does not cover nested
    allocations after the core constructor, resident textures or arbitrary GL
    calls. Original archive/exposed bytes and public SDK headers stay intact.
30. Matching core `t_pipeline.c`: return the original stage-constructor
    boolean result, destroy the failed stage and every completed predecessor,
    and propagate failure through TNL and Trident context construction. Check
    original normal/lighting/fog/texgen/texmat/point/vertex-program vector and
    temporary storage. The vertex stage already checked its nested allocations.
    Private extracted `t_pipeline.h` agrees with its fallible result. Complete
    driver construction is allocation-swept with every original stage retained,
    including Trident's second installation. Successful pipeline/rendering
    behavior is preserved; no alternative renderer or public ABI is added.
31. Matching core `imports.c`: accept NULL in `_mesa_align_free` before its
    fallback address-header arithmetic. Partial TNL destruction calls it after
    failed aligned-vector allocation; non-NULL allocation/free is unchanged.
32. Matching core `ss_context.c`: check the original TNL clipspace vertex
    buffer after `_tnl_init_vertices`; return failure to the driver's subset
    cleanup if it is absent. The original software-setup constructor otherwise
    accepted a NULL buffer. No successful allocation or renderer is changed.
33. `s3v_context.c`: check the matching core's error after original default
    texture-function initialization. Its void bind callback already reports
    driver-private OOM; unwind through the original destructor before DMA
    rather than publishing an incompletely initialized context.
34. `s3v_texmem.c`: call private all-level extent preflight before original
    heap allocation/LRU work and after the selected block is known, before
    flush-lock or texel writes. Validate the declared framebuffer/heap/block,
    positive total size, level bounds, each selected image and rounded
    destination. Keep all six original packed converters. Refuse colour-index
    upload (its original destination is an absolute pointer) and odd texel
    counts (the original loop truncates the tail). No replacement converter,
    heap, shared residency, renderer or kernel resource policy is introduced.
    Failures retain dirty images and destination metadata with the existing
    sticky transport/GL error. The private helper is compiled on host and i386.
35. `s3v_span.c`: the existing template lock macro calls a private extent
    guard before original pointer arithmetic and CPU entry. Use the original
    front/back/depth row formulas, check declared mapping/alignment, drawable
    containment and every absolute clip rectangle. Preserve all callbacks and
    pixel formats. Invalid metadata cannot write pixels/readback buffers or
    acquire the CPU lock. This trusts loader-owned clip arrays and matching
    core GL arguments; it does not claim arbitrary pointer ownership or D5.

The private `s3v_records.c` glue converts the **original** incompatible SAREA
records field by field, including every clip rectangle and the texture-list
sentinel, with zero padding. Module-only `dirty` and `vertex_prim` are explicit
caller inputs; no shared-memory alias, ownership policy, verifier or wire ABI
is invented. Source mismatch detection remains in the oracle. The converter
is not bound to a production module.

`nm` checks every strong definition before each archive is packed and across
both complete modules. `objcopy` isolates all driver/core/utility/platform
definitions and references per family. Clang's coalescible common ASan
registration flag is instrumentation, not a duplicated driver symbol. No
included `.c` file is also compiled separately.

Source recovery and host linkage do not qualify runtime admission. The
primitive executable still uses section removal; separate complete-module
executables retain every section and resolve all historical private symbols,
without host libGL/libdrm. Target/WGL packaging, old xddx/DRM services,
safe submission, full verifiers and real-board evidence remain open. The
host context test now aborts on **any** raw ioctl. It tests reset refusal
through the actual shared callback and requires full constructor rollback;
successful resets only reach the RAM-only model callback. This does not
authorize a runtime reset or establish idle-proved release/quarantine.

## Round 10: owner-authorized CiukiOS renderer additions

The archive and every exposed upstream file remain byte-identical. The
following additions are CiukiOS code in `sdk/mesa-historical/`, not recovered
upstream functionality:

- `trident_render.c`: `extent`, `gpuhist_trident_xp_packet` and
  `gpuhist_trident_i1_packet`. XP uses the original application's quad/vertex
  encoding as its source; i1 uses VIA VT8601A rev.1.82 pp.115-118,126,128,133
  and X.Org `blade_xaa.c`'s base/stride definitions. They construct bounded
  copied colour streams. No texture/depth renderer or kernel verifier is
  implied. Only i1 1023:8500 and XP 1023:9910 are recognized by these helpers.
- `trident_probe.c`: `gpuhist_trident_application_triangle` binds real Mesa
  TNL output to those additions. The build copy fills the original empty
  `trident_draw_triangle` body with this call. The original debug experiment
  remains distinct. There is no runtime GPU mapping or registered backend.
- `trident_vb.c` build-copy adaptation: initialize the actual emitted stride
  on every vertex setup: 16 bytes for the tiny emitter (its loop advances by
  four DWORDs), 64-byte padded slots for larger formats, as allocated by the
  original driver. The original table's stride column was never populated
  by Mesa 6.5.3's shared template. Size initialization also runs independently
  of the cached format comparison. No transform/lighting/clip replacement.
- `probe.h`: shared private copied-sink record for the host module fixture;
  `trident_render.h`: private target/vertex records. Neither is installed.
- Build namespace isolation now also covers ELF COMDAT group signatures.
  ASan derives private global/string group keys from source paths shared by
  both cores. Rename those keys per family without dropping instrumentation,
  globals, or code. The combined primitive gate retains both complete cores;
  `nm` checks all external definitions and `readelf` checks group separation.

State/resource/format/clip refusal is explicit and output construction is
atomic. Sticky sink errors remain errors on later GL draws. The viewport's
original 0.125 Y offset is accepted at the clip boundary. Exact silicon edge
rules, textured/depth rendering, other Blade variants, full DRI/DDX binding,
trusted kernel ownership/verifier and native/PE/WGL packaging remain open.
See `docs/design/gpu-historical-ports.md` for sources and the precise boundary.

## Round 11: owner-authorized CiukiOS fallback and primitive additions

Original archive/exposed source bytes remain unchanged. Checked build-copy
adaptations and new private CiukiOS files implement the following:

- `trident_probe.c`: new `application_primitive` and
  `gpuhist_trident_application_quad`; the existing
  `gpuhist_trident_application_triangle` delegates to the former. Two checked
  triangle packets replace the original experimental quad body in the build
  copy, using Mesa's `(a,b,d),(b,c,d)` split and last-vertex flat colour.
  Reserve both before publishing either. Keep the original debug emitter.
- `trident_render.c`: the existing `gpuhist_trident_i1_packet` additionally
  enforces the VT8601A p.110 setup-engine extent/attribute-delta limits.
  Primitives beyond them go to the original Mesa raster fallback, without
  publishing a hardware packet. No new XP/other Blade register definitions.
- `trident_span.c`: **every function is a CiukiOS addition**: `refuse`,
  `begin`, `end`, `make_view`, `pixel`, `store`, `load`, `transfer`,
  `get_row`, `get_values`, `put_row`, `put_rgb`, `put_mono_row`, `put_values`,
  `put_mono_values`, `gpuhist_trident_span_functions`,
  `gpuhist_trident_span_init`, `gpuhist_trident_select_pipeline`,
  `gpuhist_trident_swap`. These implement checked framebuffer transport,
  format packing, original Mesa pipeline routing and a bounded CPU swap;
  none implements a replacement software point/line/triangle rasterizer.
  Register sources remain the Round 10 sources. CPU callback contracts and
  flat/fragment semantics follow matching Mesa drirenderbuffer/mtypes/swrast
  sources and OpenGL 1.5 sections 2.14.7,3,4.3; see the design document links.
- `trident_span.h`: private owner CPU-access hooks/error record. Missing
  hooks refuse access; the actual display owner must supply flush, bounded
  idle, authenticated map/clip pinning and release. No runtime owner or D5
  implementation is supplied by this interface. The build-copy context
  embeds it. No installed SDK or public ABI header changes.
- `trident_context.c` build copy: bind all four disabled span-initializer
  sites; use the depth format's actual 2/4-byte storage width independently
  of screen colour format; install Mesa's own clear/read/draw/copy/bitmap/
  accum functions and route swap to the checked CPU helper. Preserve all
  original allocation/error/destructor paths. The old hardware clear/swap
  units remain compiled but are not the registered callbacks.
- `trident_tris.c` build copy: select the whole Mesa swsetup pipeline for
  point/line primitives and unsupported fragment/raster/clip state before
  traversal; restore NDC requirements on both paths. Hardware colour quads
  use the new checked splitter. Original empty point/line functions remain
  byte-identical upstream and cannot be selected by the admitted fast path.
- Matching core `swrast_setup/ss_context.c` build copy: use standard
  `offsetof(SWvertex, MEMBER)` for its existing attribute offsets, replacing
  the null-pointer-member/subtraction idiom caught by nonrecovering UBSan.
  Keep every attribute, code path and sanitizer enabled.

These are private host renderer/fallback additions. Software texture/depth
rendering does not qualify hardware texture/depth acceleration. Runtime DRI,
full verifiers, other Blade engines, native/PE/WGL and image inclusion remain
open. `nm` still audits every compiled external definition and cross-library
collision, including source units included once through private wrappers.
- Matching core `swrast/s_blend.c` build copy: the existing `DIV255`
  macro multiplies `divtemp` by 256 instead of left-shifting a possibly
  negative channel difference. Input magnitude is at most 255*255, so the
  signed multiplication fits. Retain the original rounding and blend logic.
- `trident_context.c` build copy installs `_tnl_default_pipeline` rather
  than the incomplete local list: the original Mesa fog-coordinate, point
  attenuation and vertex-program stages join the already retained stages.
  All stage allocations remain checked by the original pipeline installer
  and the host constructor-failure sweep; no new transform stage is written.
- A sticky failed CPU-owner entry also refuses later application packets in
  `application_primitive`; a subsequent state switch cannot resume copied
  submission while that error remains. Runtime revoke/quarantine is still
  the production owner's responsibility.

## Round 12 kernel verification additions

No original archive, exposed source, notice or build-copy adaptation changes
in this round. `src/kernel/drivers/video/historical/trident_verify.[ch]` is
CiukiOS code, separate from the upstream renderer. Every function in that
unit is a CiukiOS addition: `surface`, `float_bound`, `coordinate`, `vertices`,
`pair`, `i1`, `xp`, `gpuhist_trident_verify`. It independently decodes the two
existing copied colour packet grammars against trusted owner surfaces; it
does not render, map registers, provide a lease or register a runtime backend.
Tests check actual GL-generated streams as well as hostile copied records.
The new `gpuhist_s3v_verify_stream` in the existing kernel verifier is also a
CiukiOS addition. It validates original-format colour state plus primitive
records, not the complete texture/depth/state grammar. See the Round 12
design section for register sources and exact limits.

## Round 12 shared-core Trident execution addition

Upstream bytes and the client encoder are unchanged. Every function of the
new private `src/kernel/drivers/video/historical/trident_submit.c` is a
CiukiOS addition: `ready`, `drain`, `gpuhist_trident_dma_submit`. It executes
only the already defined i1/XP colour packets after the existing shared
DMA platform's mandatory verification/publication and the independent
colour decoder. The caller pins kernel target resources and holds the
existing display reservation; the existing provider supplies bounded
exact-chip writes and full engine/command/write-buffer idle proof. Failed
execution retains pending storage for the existing idle/revoke cleanup.
There is no second DMA core, new rendering encoding, production registration
or claim of complete D5/hardware/transport qualification. See the design
record and `test_gpuhist.py` for independent host execution/fault evidence.
## Round 13 continuation: user target compilation

`sdk/mesa-historical/target.py` reuses the checked build view for complete
i686/newlib ELF and i686 Wine-CRT COFF static user libraries. It retains the
upstream driver/core/common source inventories and every object, uses x87
without SIMD, and namespaces definitions and references per family. Native
SDK ABI declarations are overlaid from the exact current headers, without
changing either public header or importing kernel libc headers. The Expat
declarations come from the repository's pinned NetSurf dependency archive;
the original XML configuration parser remains compiled and its Expat runtime
dependency is explicit. This is compilation/packaging, not WGL registration,
complete runtime transport, image inclusion or physical 3D admission.
PE archives retain the existing `sdk/mesa/pe_runtime.c` Windows 98 CRT
adapters. Compiler-generated COFF floating-point/string constants receive
per-unit COMDAT names, including their references, before per-family symbol
isolation. Ordinary duplicate functions/data are still rejected by nm.

The `s3v_state.c` build copy replaces its private Xlib include with the only
declaration it uses: `CARD32` as `uint32_t`. No function or state logic is
removed. Original archive/exposed source bytes remain unchanged.

## Round 17: owner-authorized CiukiOS i1 scene renderer (fx-tridentxp)

The archive and every exposed upstream file stay byte-identical (the five Trident units are also identical in Mesa 7.5.2,
the last release before the 2009 removal; no upstream code fills the empty triangle slot). All additions are CiukiOS code in
`sdk/mesa-historical/`; the two build-copy edits are in `sdk/mesa-historical/build.py`. Register source for everything below:
VIA VT8601A rev. 1.82 (CyberBlade i1, 1023:8500) pp.105-133; OpenGL 1.5 sections 3.8 and 4.1.5-4.1.8 for the GL semantics.
Only the i1 gains a scene grammar: XP (1023:9910) keeps the Round 10/11 colour quad and Z vertex word; no other Blade ID is admitted.

- `trident_render.c`: new `texel_bytes`, `i1_texture_ok` and `gpuhist_trident_i1_scene_packet` (one stateless command record per
  triangle: Z test/write/function, alpha test, blending, texture unit 0 with optional perspective; the setup-engine limits of p.110
  extended to U/V deltas; `-EOPNOTSUPP` sends the primitive to Mesa's original software path). `trident_render.h`: the
  `gpuhist_trident_scene_vertex`, `gpuhist_trident_i1_state`/`_texture` records, the hardware encodings, and `depth_cpp`,
  `texture_offset`, `texture_bytes` appended to the target record.
- `trident_span.c`: new `tex_changed`, `hook_teximage2d`, `hook_texsubimage2d`, `hook_copyteximage2d`,
  `hook_copytexsubimage2d`, `hook_deletetexture`, `install_texture_hooks` (Mesa's own store runs first; the hooks only mark texture
  residency stale; the originals are file-static because a hook can run while the context is being destroyed),
  `gl_compare`, `source_factor`, `destination_factor`, `wrap_mode`, `pow2_size`, `gpuhist_trident_scene_state` (GL state to scene
  state; anything the grammar cannot express returns `-EOPNOTSUPP`) and `gpuhist_trident_scene_texture` (level 0 converted to ARGB8888
  through the core's `FetchTexelc`, stored through the owner's CPU access, bump allocation in the owner's heap, whole-heap flush).
  `gpuhist_trident_select_pipeline` asks `gpuhist_trident_scene_state` for 1023:8500 instead of treating every texture/depth/blend/alpha
  state as software. `trident_span.h`: `texture_offset/texture_bytes` in `gpuhist_trident_cpu_access` and the new
  `gpuhist_trident_textures` residency record (all CiukiOS, none client-visible).
- `trident_probe.c`: `application_primitive` builds scene records for 1023:8500 when the state is expressible (and still the legacy
  15-pair colour record otherwise): per-vertex colour index by emitted format, texel coordinates and 1/w from the TEX0 emitter,
  Z normalised by the ratio of the driver's two viewport matrices and the buffer maximum (upstream's `depth_scale` and its
  viewport matrix disagree after context creation), perspective only when 1/w varies, texture residency before encoding, a
  failed residency or a setup-limit refusal falls back per primitive. A quad stays atomic.
- `build.py`: the copy of `trident_context.h` gains `struct gpuhist_trident_textures gpuhist_tex;` next to the Round 11 `gpuhist_cpu`.

## Round 17b: Blade-engine and XP grammars from Trident's own ICDs (fx-tridentxp round 2)

Owner decision 2026-11-28: grammars without a public reference are derived from the vendor's Windows OpenGL driver for
interoperability (EU Directive 2009/24/EC art. 6, Italian Law 633/1941 art. 64-quater). Evidence and method:
`docs/design/trident-blade-3d-commands.md` (captures of Trident's Windows 2000 Blade 3D and Blade XP ICDs in
`tests/host/trident_vendor/`, disassembly of their display drivers). No vendor code, table or string is in the tree. The archive
and every exposed upstream file stay byte-identical; all changes are CiukiOS code in `sdk/mesa-historical/`.

- `trident_render.h`: `gpuhist_trident_blade_device` (9880, 8400/8420, 8500/8520, 8600/8620: one Blade engine).
- `trident_render.c`: both Blade builders admit every Blade-engine ID; the Round 17 encodings that differ from the vendor ICD are
  replaced by the vendor's: polygon opcode 0101 (`0x50080001`; the manual's 1110 is X.Org's blit opcode), setup attribute bit 3
  (sub-pixel) on and bit 6 (Z normalisation) off with Z sent in buffer units (x 0xffff00 for 16-bit Z, x 2^23 in a 32-bit slot),
  the Z-write mode of 0x214c bits 6-5 (00 write, 01 no write, 10 write where alpha passed), the blend unit on (ONE, ZERO) whenever
  alpha testing, the alpha reference masked to bits 7-3 and the function 0 without alpha testing, Max U/Max V in the texture
  function/boundary registers with map shift on and the texture cache off.
- `trident_probe.c`, `trident_span.c`: `deviceID == 0x8500` checks become `gpuhist_trident_blade_device(deviceID)`.
- New `trident_xp.c`/`trident_xp.h` (not yet linked into the module; the XP client transport carries words, not pairs): the Blade XP
  (9910, 8820) scene record in the command-DMA grammar of Trident's Blade XP ICD (register tags, format word, draw word, vertices
  X Y [Z] ARGB; Z test/write/function, alpha test, blending, colour/back target, 565/8888, Z16/Z32).

The builders' records equal the vendor ICD's records field by field for the same GL state (`tests/host/test_trident_vendor.py`:
11 Blade triangle records, 40 XP triangle records).

## Round 20: the ViRGE client on the shared DRM transport

36. `s3v_state.c` (build copy): `s3vDDClear`'s own preprocessor switch `#if 1 /* soft (0)/hw (1)*/` selects the
    software branch (`_swrast_Clear`, already in the unit). The default branch is a 2D rectangle-fill BitBLT
    whose stride is the window pitch (`s3vUpdateClipping` SrcStride) while the 3D primitives use the screen
    pitch, and the kernel's verified 3D grammar admits no 2D command; the clear then runs on the RAM shadow of
    the planes (`sdk/mesa-historical/s3v_session.c`) and reaches the card as dirty rows. Hardware clear needs a
    DB019-B 2D Rectangle Fill grammar in the verifier first (recorded in the ledger, not written).
36b. `s3v_state.c` (build copy): the back buffer's `SrcStride` is the plane pitch (`fbWidth * cpp`) instead of the
    window pitch `((w + 31) & ~31) * cpp`. Upstream gives the 3D state block, the clear and the swap source the
    window pitch while its CPU span routines use the screen pitch (`driNewRenderbuffer`), so the hardware and the
    CPU disagree on the back plane of any drawable that is not a full-screen multiple of 32 pixels wide; the
    kernel pins and swaps planes of the screen pitch. One line, the arithmetic of the unit's own front-buffer
    branch. `s3v_span.c` (build copy): the colour spans of the back buffer use the same plane pitch
    (`sPriv->fbWidth * cpp`) instead of the window pitch, as the unit's own front-buffer spans do, and the two
    16 bit depth accessors index rows by `pitch` (`drb->pitch`) instead of the window's packed width
    (`_y*dPriv->w*2`), as the unit's own disabled 32 bit and 24/8 variants do.
37. `s3v_transport.c` (CiukiOS glue, not upstream): the texture extent check arms the heap diff and the span
    begin records the plane rows the original span routines are about to touch (`s3v_session.h`).
38. New CiukiOS units compiled into the family archive, no upstream line changed: `s3v_session.c` (the DRM client
    library), `s3v_gl.c` (the X-less DRI loader: `__DRIinterfaceMethods`, the screen record the DDX would fill,
    the SAREA, one drawable rectangle) and, outside the archive, `s3v_module.c` (the cm_* boundary of
    ciukigl-s3v.dll). The module's swap replaces `s3vSwapBuffers` (a 2D BitBLT without cliprects, upstream
    FIXME) by the kernel's own verified BitBLT: a CiukiOS addition, upstream code unchanged.
39. PE module build (`sdk/mesa-historical/target.py build_module`, CiukiOS recipe, no upstream line changed):
    the family archive of item 38, the module unit, `sdk/mesa-historical/pe_runtime.c` (the two MSVC compiler
    contracts `__chkstk`/`_fltused`) and `sdk/mesa/pe_runtime.c` (Windows 98 CRT adapters, its two platform entries
    renamed so the module's own `cm_platform_*` call them) are linked by the Gallium modules' `link_pe` into
    `ciukigl-s3v.dll`: every external definition except the `cm_*` boundary and the entry is renamed into the
    `gpuhist_s3v_` namespace; the image imports `msvcrt.dll` only. Round 22 (lead decision 2): **no Expat code is
    compiled or linked.** The original `xmlconfig.c` is in the archive (the whole archive is linked) and includes the
    pinned Expat declarations (`expat.h`, `expat_external.h`: compile-time only), but the s3v driver calls no `driParse*`
    function, so lld's `/opt:ref` removes everything that names Expat's `XML_*` functions. Round 20-21 had compiled and
    linked the pinned Expat 2.9.0 (with a `getentropy` shim for its hash salt) only to satisfy the link; round 22 links
    without it: `sdk/gallium/profiles.py link_pe(dead_undefined=('XML_',))` repeats a link whose only undefined symbols
    are `XML_*` with `/force:unresolved` (any other undefined symbol still fails), and `build_module` then proves from
    the link map that no live code reaches the option parser (`driParseConfigFiles`, `driParseOptionInfo`, the hash-salt
    functions) and that the forced symbols are the only map lines that name Expat; a live reference refuses the build.
    The image, its imports and its SHA-256 do not change (the dropped code was dead), and the release inventory, the
    staged notices and the module's build inputs no longer name Expat for this module (NetSurf's own Expat is unchanged).
40. `s3v_state.c` (build copy; round 21, lead decision 4: the hardware clear): `s3vDDClear`'s own hardware branch (`#if 1 /*
    soft (0)/hw (1)*/`, a 2D Rectangle Fill packet 0xa4d4..0xa50c, ROP 0xF0, DB019-B 15.4.4.2) is selected again where
    round 20 had selected the software branch, with these changes to what upstream shipped: (a) a new function
    `s3vHardwareClearBits` (a CiukiOS addition) names the buffers of `mask` the fill may clear (the whole drawable: no
    scissor box, which the shipped code ignored by its own FIXME; the colour planes' three colour channels writable; the
    buffer the context draws to (round 22: the back buffer of a double-buffered context and, with the correction of item 42,
    the screen plane of a single-buffered one; round 21 kept the front buffer on the CPU because the front branch of
    `s3vUpdateClipping` programs a rectangle height of `y1 = h - 1` lines); a writable depth buffer), the colour fill runs only when the colour buffer is named (it ran whatever `mask`
    asked), and every other bit of `mask` goes to `_swrast_Clear` (the shipped code left them uncleared); (b)
    `s3vDDClearColor` converted nothing: it passed the float colour to `s3vPackColor`'s `GLubyte` parameters (0 or 1 for any
    colour) and now converts with `UNCLAMPED_FLOAT_TO_UBYTE`; (c) the depth fill's clip was `(0, cw)` x `(0, ch)`, one
    pixel and one row past the inclusive bounds every other packet uses (and past the plane for a full-size drawable),
    now `cw - 1` and `ch - 1`, and its height field was `ch - 1` where DB019-B 15.4.4.2 says `H` (the line count), now `ch`.
    The kernel's D5 verifier admits exactly this packet for the client's own colour and depth planes
    (`s3v_verify.c s3v_fill`).
41. `s3v_gl.c` (CiukiOS glue, not upstream; round 21): `gpuhist_s3v_gl_make_current` returns at once for the context that is
    already current. opengl32 makes the context current before every GL call (`mesa.c gl_mesa_dispatch`), where the classic
    module's Mesa 7 makes that free; Mesa 6.5.3's `_mesa_make_current` runs `_mesa_resizebuffers`, which raises
    `GL_INVALID_OPERATION` inside `glBegin`/`glEnd`, so every Begin/End block through opengl32 failed (found by the WGL-level
    test `tests/host/s3v_wgl_test.c`).
42. `s3v_state.c` (build copy; round 22, lead decision 4: the front-buffer clear): the front branch of `s3vUpdateClipping`
    programmed `ScissorWH = (x1 << 16) | y1` with `x1 = x0 + w - 1` and `y1 = y0 + h - 1` (absolute coordinates: a rectangle of
    `h - 1` lines, and for a window not at the origin a width field of `x0 + w - 1`) and `DestXY = 0`, so a fill began at the
    screen's corner while the clip was the window's. It now programs `((w - 1) << 16) | h` (DB019-B 15.4.4.2: RWIDTH is W - 1,
    RHEIGHT is H, the line count) and `DestXY = (x0 << 16) | y0` (the window's corner). `s3vDDClear` reads these two
    registers only on the front branch (the back branch and the swap keep theirs), and `s3vHardwareClearBits` now names the
    buffer the context draws to, `BUFFER_BIT_FRONT_LEFT` for a single-buffered context, so its glClear is the engine's
    fill of the screen plane (the verifier admits it for a lease's own screen plane, never for a windowed client's). Host
    evidence: `tests/host/s3v_module_test.c front` (the whole plane, the last row too, the scissor and colour-mask cases
    on the CPU) and, over the real retained owner and a register-level chip, `tests/host/s3v_retained_test.c`.

## Round 17c: the Trident GL module (fx-tridentxp round 3)

The archive and every exposed upstream file stay byte-identical; all changes are CiukiOS code in `sdk/mesa-historical/`.

- `trident_render.c`: lead decision 2026-11-28 (vendor behaviour): the VT8601A p.110 setup limits (extent, colour and
  U/V deltas) no longer send a primitive to Mesa's software path; `max3f` replaces `fmaxf` (msvcrt has none).
- `probe.h`: `struct gpuhist_trident_capture` gains `words`/`word_count`/`word_capacity` (the XP command-DMA words),
  `flush` (a production sink sends what it holds before a record that does not fit) and `dropped`.
- `trident_probe.c`: `application_primitive` builds XP records with `trident_xp.c` when the sink carries words (Z,
  blending, alpha test from `gpuhist_trident_xp_scene_state`, Z normalised as for the Blade), sends a full sink through
  its `flush`, admits a window drawable that is one rectangle at the origin (records keep the plane's whole clip);
  `gpuhist_trident_write`/`_write8`/`_read`/`_read8`: a production sink drops the upstream driver's own register
  writes (its 2D clear/copy blits and `tridentUploadHwStateLocked`: not the verified grammar) and reads no register.
- `trident_span.c`: new `xp_factor` and `gpuhist_trident_xp_scene_state`; `gpuhist_trident_select_pipeline` admits the XP
  scene state when the sink carries words, and a window drawable at the origin. `trident_span.h` declares it.
- New CiukiOS units in the trident archive (no upstream line changed): `trident_xp.c` (round 2's builder, now linked),
  `trident_client.c` (DRM client library), `trident_gl.c` (X-less DRI loader: TRIDENTDRIRec from the kernel's OPEN
  answer, `tridentScreen->cpp` set after `tridentCreateScreen`, which does not copy it); outside the archive
  `trident_module.c` (cm_* boundary of `ciukigl-trident.dll`); `trident_wire.h`, `trident_client.h`, `trident_gl.h`.
- `build.py`: the trident family's CiukiOS sources list the three new archive units (built `-Werror`); `target.py`:
  `build_module(out, family)` builds `ciukigl-trident.dll` as it builds `ciukigl-s3v.dll`. Round 7 (merge of fx-gpuhist
  round 22): like s3v, the trident driver calls no `driParse*` function, so `ciukigl-trident.dll` links no Expat code
  either; the same link-map proof refuses the build if a live reference appears (the round-3 Expat link is gone).

Round 3 admissions (resumed 2026-11-29; grammar evidence in `docs/design/trident-blade-3d-commands.md` "Round 3
admissions"). Build-time edits of the extracted upstream copy (`build.py`, each asserted to match exactly once):
- `trident_tris.c`: upstream's empty `trident_draw_point` and `trident_draw_line` bodies call the CiukiOS
  `gpuhist_trident_application_point`/`_line` (declared beside the triangle/quad slots), as the empty triangle does.
- `trident_context.h`: `_TRIDENT_NEW_VERTEX` gains `_NEW_FOG`. Upstream defect: `tridentChooseVertexState`
  (`trident_vb.c`) selects the fog emit format from `ctx->Fog.Enabled`, but nothing re-ran it on a fog change, so the
  vertex carried no fog factor after `glEnable(GL_FOG)` unless a software fallback toggled.
CiukiOS code:
- `trident_xp.[ch]`: `gpuhist_trident_xp_prim_words` (triangles, one-pixel lines and points, per-vertex fog: 0x2c0c,
  0x2c10, 0x2c14 and the fog dword); `gpuhist_trident_xp_scene_words` is that call for one unfogged triangle; the
  record maximum is 44 words.
- `trident_render.[ch]`: `TRIDENT_TEXFN_DECAL` (colour function 3); minify bilinear allowed without mipmaps.
- `trident_span.c`: `gpuhist_trident_xp_scene_state` admits fog (tnl vertex fog, finite linear scale) and fills the
  vendor fog registers; `gpuhist_trident_select_pipeline` keeps one-pixel lines and points and XP fog on the hardware
  path, and Blade fog for untextured primitives; the Blade scene state maps `GL_DECAL` (RGB/RGBA only) and sets
  minify bilinear for `GL_LINEAR`.
- `trident_probe.c`: `application_primitive_kind` (points and lines in the vendor's coordinates, the fog factor from
  the vertex's specular alpha, the Blade CPU fog `blade_fogged`), the point and line entry points, `fallback_kind`.

## Round 17d: Blade lines/points, stipple, strips, glClear (fx-tridentxp round 4)

The archive and every exposed upstream file stay byte-identical. Grammar evidence: `docs/design/trident-blade-3d-commands.md`
"Round 4 admissions". Build-time edits of the extracted upstream copy (`build.py`, each asserted to match exactly once):
- `trident_tris.c`: `LINE_FALLBACK` loses `DD_LINE_STIPPLE` (both engines draw stippled lines: the Blade style line,
  the XP 0x2c8c pattern), so a stippled line reaches the CiukiOS line slot; upstream's empty `tridentResetLineStipple`
  ("Reset the hardware stipple counter.") clears `gpuhist_line_continue`, so the next stippled line restarts the pattern
  where GL restarts it (`t_vb_rendertmp.h` RESET_STIPPLE).
- `trident_context.h`: `struct trident_context` gains `gpuhist_line_continue`, `gpuhist_stipple_valid`,
  `gpuhist_stipple_flushes` and `gpuhist_stipple_rows[32]` (CiukiOS state, after the round-17c members).
CiukiOS code:
- `trident_render.[ch]`: `gpuhist_trident_i1_prim_packet` (Blade RE lines and points: Bresenham edge, colour and Z
  parameters, style, wide lines as one record per minor offset), `gpuhist_trident_i1_strip_packet` (strip/fan
  continuation records), `gpuhist_trident_i1_fill_packet` (the glClear fill); the scene record writes the drawing
  command after its state blocks (VT8601A p.126: the command latches them; the vendor's order).
- `trident_xp.[ch]`: line stipple (0x2c04 bit 11, 0x2c8c, draw bit 20), polygon stipple (bit 12) and
  `gpuhist_trident_xp_stipple_words` (table 3), `gpuhist_trident_xp_strip_words`, `gpuhist_trident_xp_fill_words` (2D
  solid fill, bases below 4 MiB).
- `trident_probe.c`: Blade lines and points through the RE records (untextured), straight into the sink; both
  engines place a line or point at the truncated window position (vendor); stippled and wide lines on both engines;
  the XP polygon-stipple table loaded once per submission and pattern (`probe.h`: `flushes`, counted by
  `trident_gl.c`); `gpuhist_trident_clear` replaces `_swrast_Clear` for the colour planes and a 16-bit Z (the rest stays
  `_swrast_Clear`).
- `trident_span.c`: `gpuhist_trident_span_init` binds `gpuhist_trident_clear`; `gpuhist_trident_select_pipeline` admits
  Blade lines/points (untextured), line widths up to 8, stippled lines, and XP polygon stipple (`DD_TRI_STIPPLE`);
  `gpuhist_trident_xp_scene_state` no longer refuses polygon stipple (triangles carry it).

## Round 17e: 24-bit Z encodings, XP texture unit, XP 2D range, strips through the render stage (fx-tridentxp round 5)

The archive and every exposed upstream file stay byte-identical. Grammar evidence: `docs/design/trident-blade-3d-commands.md`
"Round 5 admissions". Build-time edit of the extracted upstream copy (`build.py`, asserted to match exactly once):
- `trident_tris.c` `tridentChooseRenderState`: before `tnl->Driver.Render.PrimTabVerts = trident_render_tab_verts;`
  (the hardware render table, RenderIndex 0) the call `gpuhist_trident_hook_strips(trident_render_tab_verts)` replaces
  the table's `GL_TRIANGLE_STRIP` and `GL_TRIANGLE_FAN` entries with CiukiOS wrappers (declared with the other CiukiOS
  slots after `#include "trident_context.h"`). The wrappers send each run of up to 32 vertices as one engine strip
  record and otherwise call upstream's `trident_draw_triangle` in upstream's own order (`tnl/t_vb_rendertmp.h`
  `render_tri_strip`/`render_tri_fan`). The element table (`trident_render_tab_elts`) is unchanged.
CiukiOS code:
- `trident_render.c`: the Blade 24-bit Z in a 32-bit slot as the vendor's 24-bit pixel format sends it (vertices and RE
  Z (1 - z) x 0xffffff / 2; `blade_zunit`).
- `trident_xp.[ch]`: the XP texture unit (`gpuhist_trident_xp_texture_block`, `gpuhist_trident_xp_tex_words`,
  `gpuhist_trident_xp_tex_strip_words`: the ICD's two texture blocks, W and U/V vertex words); the 2D fill admits bases
  below 16 MiB (`GPUHIST_TRIDENT_XP_FILL_LIMIT`); triangle y up to height + 1/8 (upstream's top row).
- `trident_span.[ch]`: the depth spans store Mesa's 24-bit value as the engines do (Blade 0xffffff - d in bits 23-0,
  XP d x 0xffffffff / 0xffffff); `xp_texture_state` and `gpuhist_trident_xp_texture_resident` (the XP texture state and
  its residency in the owner's heap, every level at width x bytes per texel per row); textured lines and points stay
  Mesa's on both engines.
- `trident_probe.c`: the hardware glClear of the 24-bit Z (Blade (1 - z) x 0xffffff | 0x80000000, XP z x 0xffffffff);
  XP textured triangles straight into the sink; the strip/fan wrappers (`application_strip`,
  `gpuhist_trident_render_strip`, `gpuhist_trident_hook_strips`).

## Round 17f: XP texture load once, placement, BLEND and GL_CLAMP; Blade textured lines/points, wide points; indexed strips (fx-tridentxp round 6)

The archive and every exposed upstream file stay byte-identical. Grammar evidence: `docs/design/trident-blade-3d-commands.md`
"Round 6 admissions". Build-time edits of the extracted upstream copy (`build.py`, each asserted to match exactly once):
- `trident_tris.c` `tridentChooseRenderState`: the round-5 call becomes
  `gpuhist_trident_hook_strips(trident_render_tab_verts, trident_render_tab_elts)`, so the element table's
  `GL_TRIANGLE_STRIP` and `GL_TRIANGLE_FAN` entries (glDrawElements, `ELT(x) = elt[x]`) get the same CiukiOS wrappers as
  the vertex table; the declaration after `#include "trident_context.h"` takes both tables.
- `trident_context.h`: `struct trident_context` gains `gpuhist_xptex_valid`, `gpuhist_xptex_flushes` and
  `gpuhist_xptex_words[104]` (the XP texture blocks last sent and the submission they were sent in).
CiukiOS code:
- `trident_xp.[ch]`: `texture_resident` (a textured record without the blocks), BLEND words and the environment colour
  (0x2d08, 0x2d2c), GL_CLAMP (0x2d00 bits 1/4; 0x2d10 bits 15/14 with linear minification), triangle coordinates down
  to -0.5 - 2^-11 (`GPUHIST_TRIDENT_XP_TRI_MIN`).
- `trident_render.[ch]`: textured RE lines and points (texture block, attribute bits 30-29, command bit 24, U/V/W words
  with the vendor's normalisation), points of 2..8 pixels (one record per column, `gpuhist_trident_blade_point_origin`),
  `target.depth_bits` for the -z=32 path, the texture block factored into `i1_texture_pairs`.
- `trident_span.c`: `xp_texture_state` admits GL_CLAMP and BLEND (RGBA, RGB, LUMINANCE) with the environment colour in
  the vendor's encoding for the screen depth; `gpuhist_trident_select_pipeline` admits textured Blade lines and points
  and Blade points up to 8 pixels.
- `trident_probe.c`: XP triangles, strips and fans at the vendor's placement (upstream's window position less
  (SUBPIXEL_X + 0.5, SUBPIXEL_Y + 0.5 + 2^-11)); `xp_texture_mark`/`xp_texture_sent` (the blocks once per state and
  submission); Blade textured lines and points and wide points; textured Blade strips in `application_strip`;
  `gpuhist_trident_render_strip` reads the element table (`STRIP_VERT`).
Finding (not changed): upstream Mesa 6.5.3 core computes glDrawElements' index address as the element buffer's pointer
plus the GL offset also without a buffer object (`main/api_validate.c:89`, `tnl/t_draw.c:289`: NULL + offset). It is
the GL 1.5 buffer-offset idiom and works on the i686 build; `tests/host/test_trident_module.py` exempts only the
sanitizer's pointer-overflow check in the core objects. A build-time edit of the shared core would touch every
historical family and is the lead's decision.

## Round 17g: XP textured lines/points, wide points and wide lines; BLEND on ALPHA/LUMINANCE_ALPHA/INTENSITY (fx-tridentxp round 7)

The archive and every exposed upstream file stay byte-identical; no build-time edit of the extracted upstream copy
changed this round. Grammar evidence: `docs/design/trident-blade-3d-commands.md` "Round 7 admissions". CiukiOS code:
- `trident_xp.[ch]`: `gpuhist_trident_xp_tex_prim_words` (textured lines, stippled too, and points with the triangle's
  vertex layout); `gpuhist_trident_xp_point_grid_words` (a point of 1..8 pixels as the ICD's grid of one-pixel points,
  `GPUHIST_TRIDENT_XP_POINT_SIZE_MAX`, `GPUHIST_TRIDENT_XP_POINT_GRID_MAX`); the vendor's BLEND words on A8L8 and I8
  (`0x04d01212`, 0x2d00 bit 28); BLEND on A8 refused.
- `trident_span.c`: `xp_texture_state` maps GL_BLEND on GL_ALPHA to the vendor's MODULATE A8 record (GL 1.1 table 3.18
  gives the same result) and admits GL_BLEND on GL_LUMINANCE_ALPHA/GL_INTENSITY only where nothing reads the alpha result;
  `gpuhist_trident_select_pipeline` admits textured XP lines and points and XP points up to 8 pixels.
- `trident_probe.c`: one all-or-nothing path for every XP record that may carry texture blocks (textured triangles and
  quads, textured and wide or stippled lines, textured and wide points: `gpuhist_trident_blade_point_origin` gives the
  grid's origin); the XP wide-line offsets follow the XP ICD (x-major from -(w >> 1), y-major from -((w + 1) >> 1))
  instead of the Blade ICD's -((w - 1) >> 1), which round 4 had applied to both engines.
Merge of fx-gpuhist round 24 (lead's `git merge`, this round): `target.py` keeps gpuhist round 22's no-Expat module
link for both modules (the Round 17c note above records it for `ciukigl-trident.dll`).

## Round 17h: GL_ARB_multitexture on the XP engine (fx-tridentxp round 8)

The archive and every exposed upstream file stay byte-identical; no build-time edit of the extracted upstream copy
changed this round. Grammar evidence: `docs/design/trident-blade-3d-commands.md` "Round 8 admissions". CiukiOS code:
- `trident_span.c`: `gpuhist_trident_span_init` enables `ARB_multitexture` and sets `Const.MaxTextureUnits = 2` on the
  XP engine only (upstream's `tridentDDInitExtensions` enables nothing and its constructor sets one unit, "Permedia 3"),
  and sets `tmu_source[1] = 1` (upstream's TEX1 vertex emitter reads it; its constructor leaves it 0, unit 0's
  coordinates). `xp_texture_state` takes a unit: unit 1 BLEND only with unit 0's environment colour, unit 1's
  GL_NEAREST/GL_LINEAR filter pair refused (`gpuhist_trident_xp_filter_quirk`). `gpuhist_trident_xp_scene_state` admits
  units 0 and 0+1 (unit 1 alone and units 2-7 stay on Mesa's software path). `gpuhist_trident_xp_texture_resident`
  places both units' textures in the owner's heap (unit 0 again if placing unit 1 emptied the heap; Mesa draws when the
  two do not fit). `xp_env_colour` rounds ties to even, as the ICD does.
- `trident_probe.c`: the XP paths take upstream's TEX1 vertex (`vertex_format` 4: .. u0, v0, u1, v1) when unit 1 is on;
  the texture-load marking covers both units' blocks; strip room for 10-word vertices.
- `trident_xp.[ch]`: `gpuhist_trident_xp_texture_blocks`, `gpuhist_trident_xp_unit_slots`,
  `gpuhist_trident_xp_filter_quirk`; `gpuhist_trident_xp_state.texture1`/`tex1`; `gpuhist_trident_xp_texcoord.u1`/`v1`;
  records, strips, lines, points and the point grid with the second U/V pair.

## Round 25: no null-base pointer arithmetic in the shared core's glDrawElements path

43. `main/api_validate.c` and `tnl/t_draw.c` (build copy, shared core of every 6.5.3 family; `sdk/mesa-historical/build.py`
    `patch_failure_paths`; fx-gpuhist round 25, addendum 2, reported by fx-tridentxp round 6). Both lines did arithmetic on a
    null pointer (C99 6.5.6p8), which UBSan's pointer-overflow check stops under `glDrawElements`. (a)
    `_mesa_validate_DrawElements` (api_validate.c:89) added the index byte count to `indices`, which is a buffer offset in
    that branch (offset 0: NULL + bytes), and compared the result with the buffer's `Data + Size`; replaced by the integer
    test of later Mesa, Mesa 7.11.2 `main/api_validate.c:236-242`: `index_bytes(type, count) >
    ctx->Array.ElementArrayBufferObj->Size` (6.5.3 computes the same byte count in `indexBytes`). (b) `bind_indices`
    (t_draw.c:289) added the client's index pointer to the null buffer object's NULL `Pointer` when no element buffer is
    bound; now the mapping pointer is added only for a bound buffer object (`Name` nonzero) and a client pointer is used as
    is, as later Mesa does: Mesa 21.3.9 `main/draw.c:1174-1176` (ADD_POINTERS on `IndexBufferObj`'s mapping only when an
    index buffer object is bound) and `:1758-1764` (user indices passed as the pointer itself). The addresses Mesa reads
    are unchanged in both cases (a draw whose index bytes exceed the bound buffer is now refused with upstream's own
    warning, which the 6.5.3 pointer comparison against a heap address never did); no family needs a sanitizer exemption.

## Round 25: the 3D state at the head of every ViRGE stream

44. `s3v_transport.c` (CiukiOS glue, not upstream) and `s3v_context.h` (build copy: six private fields appended after
    item 37's `transport_error`/`packet_remaining`). The original client writes a state block (`s3vStartPrimitive`:
    `3DTRI_Z_BASE` or `3DLINE_Z_BASE`, 12 registers ending with `CMD_SET`) only when the primitive kind changes or a
    state change cleared `restore_primitive`, and its `DMAOUT_CHECK` and `glFlush`/`glFinish` flush without clearing
    it (only the swap does, `s3v_xmesa.c`): upstream relied on the chip's 3D registers keeping their values between
    DMA buffers (they are written only by 3D packets; the 2D fills and the kernel's swap BitBLT use the 2D block). The
    kernel verifier judges every stream on its own (`s3v_verify.c`: a stream that draws begins with a state block), so
    a stream that began with a primitive (any frame flushed twice, any run longer than one 64 KiB buffer, every
    `glDrawElements` after a draw) was refused. `gpuhist_s3v_reserve` now remembers the last state block and the
    command record written after it, and repeats them in front of the first primitive packet of a stream that has no
    state block; the values are those the chip already holds, so the rendering does not change. Host evidence:
    `tests/host/s3v_module_test.c elements` (a second triangle after a flush, 2400 triangles across DMA buffers,
    `glDrawElements` after a draw, every stream verified by the real verifier).

## Round 25: what WineD3D needs from the ViRGE driver (build copy only, `sdk/mesa-historical/build.py`)

45. `s3v_dd.c` `s3vInitExtensions` (was `/* None... */`) enables `GL_ARB_vertex_buffer_object` (`patch_s3v_extensions`):
    Mesa 6.5.3's savage, mga and i915 drivers export it through `card_extensions`; the core's buffer objects serve it from
    client memory and the context already creates the vbo module. WineD3D 9 calls `glBindBuffer` unconditionally
    (`dlls/wined3d/texture.c wined3d_texture_gl_allocate_mutable_storage`) and crashed on the NULL entry point.
46. `s3v_vb.c` `GET_VERTEX_SIZE()` is `1u << vertex_stride_shift` (`patch_s3v_vertex_stride`); it read `vertex_size`, which
    nothing assigns (0), while the vertex store is indexed with `<< vertex_stride_shift` (64 bytes). Vertices created by the
    clipper (`tnl/t_vb_cliptmp.h` -> `Render.Interp` -> `s3vRenderClippedPoly`) all landed on vertex 0 and the triangle read
    zeros (edge registers 0x80000000). Other drivers keep the two equal: `mga/mgavb.c:93`, `mach64/mach64_vb.c:91`,
    `i810/i810vb.c:109`. Test: `tests/host/test_gpuhist_r25_s3v_patches.py`; behaviour: the WineD3D harness (s3v).

## Round 27 (fx-gpuhist): scissored clears, the draw buffer, successive contexts, failed presentations

The archive and every exposed upstream file are unchanged. Build copy (`sdk/mesa-historical/build.py`):

47. `s3v_state.c` `s3vDDClear` (`patch_s3v_clear`, lead decision 1 of round 27): upstream clears through the 2D engine (the
    `#if 1 /* soft (0)/hw (1)*/` Rectangle Fill) and computes the draw buffer's box `cx, cy, cw, ch` from
    `_Xmin/_Ymin/_Xmax/_Ymax`, which carry the GL scissor, but leaves it unused ("XXX FIX ME: the cx,cy,cw,ch vars are
    currently ignored!"). The box is now the hardware clip (CLIP_L_R/CLIP_T_B, DB019-B 19.4, inclusive) of both fills, flipped
    to the engine's top-down rows and relative to the screen on the front branch; the depth fill's RDEST_XY and RWIDTH_HEIGHT
    are the box, the colour fill keeps the drawable's rectangle and the clip cuts it. `s3vHardwareClearBits` (round 21's
    CiukiOS function) no longer refuses a scissored clear; an empty box writes nothing. Unscissored, every word is the one
    round 22 emitted. A colour-masked clear still goes to `_swrast_Clear` (the fill has no write mask).
48. `s3v_state.c` `s3vDDSetDrawBuffer` (`patch_s3v_draw_buffer`): upstream records the new draw buffer's plane in
    `vmesa->drawOffset`, which nothing reads; the destination of the state block, the clears and their clip follows
    `vmesa->EnabledFlags & S3V_BACK_BUFFER` (`s3vUpdateClipping`), fixed at context creation. For a context with a back
    buffer outside a windowed session, the flag now follows the draw buffer Mesa resolved (`_ColorDrawBufferMask[0]`, set by
    `_mesa_drawbuffers` before `Driver.DrawBuffer`; upstream's switch on GL_FRONT_LEFT/GL_BACK_LEFT never sees the GL_FRONT
    an application passes), with `S3V_NEW_CLIP` and `restore_primitive = -1`; the pending DMA buffer is sent first
    (`DMAFLUSH`, upstream's own commented-out `FLUSH_BATCH( vmesa );`) because the kernel verifier binds one surface per stream.
    `gpuhist_s3v_wire_windowed` (CiukiOS client library) is declared locally.

CiukiOS code:
- `s3v_gl.c` (round 26 addendum, as fx-tridentxp round 10 did in `trident_gl.c`): `if_window_exists` answers no while the
  device's context is destroyed (`closing` around `destroyContext`), so upstream's `__driGarbageCollectDrawables` frees the
  drawable and its framebuffer with the context and the next context's first bind creates them with its own modes.
- `s3v_session.c`: a failed PRESENT_PLANE or PRESENT_WINDOW fails that request only (`presented()`), as `sdk/mesa/device.c`
  does; it no longer becomes the session's sticky error, which made every later GL call raise GL_INVALID_OPERATION.

## Round 28 (fx-gpuhist): near-degenerate triangles, refused streams, sanitized WineD3D tier

Build copy (`sdk/mesa-historical/build.py`):

49. `s3v_tritmp.h` (`patch_s3v_crossed_edges`, lead decision a of round 28, option A): after `SET_XY(); SET_DIR();` of
    `s3v_triangle` and of both halves of `s3v_quad`, a triangle whose setup crosses its edges is dropped with the action the
    original setup already takes for a triangle it cannot describe (`if (dy02 == 0) return;` / `goto second;`). The test is
    `gpuhist_s3v_edges_cross` (CiukiOS glue, `s3v_transport.c`): the kernel verifier's per-row rule (`s3v_verify.c
    s3v_geometry`: major X against minor X for the direction bit) on the same register integers, evaluated at the first and
    last row of each part because each difference is linear in the row. It happens when SET_DIR's integer `dy01` hides the
    sub-scanline height between vertices 0 and 1 (a sliver narrower than the setup's rounding). DB019-B 15.4.5.2 (p. 15-23)
    defines the L/R bit only by "the location of the 02 side" and says nothing about a span whose end precedes its start,
    so option B (admitting it in the verifier) has no databook basis.
50. `math/m_matrix.c` and `main/imports.h` (shared core of every 6.5.3 family; found by the sanitized WineD3D tier):
    `analyse_from_scratch`'s `mask |= (1<<31)` and the `ZERO(x)`/`ONE(x)` class macros shift an int into its sign bit
    (C11 6.5.7p4); Mesa 7.11.2 and 21.3.9 `math/m_matrix.c` keep the same expressions, so the constants become unsigned
    (the GLuint mask receives the same bits). `DIFFERENT_SIGNS` (USE_IEEE branch, `(bits ^ bits) & (1<<31)`, reached by every
    triangle the tnl clipper cuts) is Mesa 21.3.9 `main/macros.h` `signbit(x) != signbit(y)`.
51. `s3v_tritmp.h` `SET_UVWD` (in `patch_build_copy`): `rbaseu/rbasev = (base) << (16 - WidthLog2)` shifts a base that can be
    -1 (the texture base rounded down to whole texels); multiplication by the same power of two gives the two's-complement
    value the register receives, as round 25 did for the colour deltas.
52. `s3v_tex.c` (`patch_s3v_texture_formats`; found by the sanitized WineD3D tier, ASan heap-buffer-overflow at
    `s3v_texmem.c:153`): `s3vUploadTexLevel` converts a level by its `_BaseFormat` reading GLubyte components (RGB 3 bytes,
    RGBA 4, LUMINANCE_ALPHA 2, LUMINANCE/INTENSITY/ALPHA/COLOR_INDEX 1), but `s3vInitTextureFuncs` installed the generic
    `_mesa_choose_tex_format`, which stores sized formats packed (GL_RGB5 rgb565, GL_RGB5_A1 argb1555, GL_RGBA8 rgba8888).
    A new `s3vChooseTextureFormat` returns the GLubyte format of the base format, as Mesa 6.5.3's drivers whose upload reads
    fixed layouts do (`r128_tex.c` `r128ChooseTextureFormat`, `mgatex.c` `mgaChooseTextureFormat`); other base formats keep
    the generic chooser.

`s3v_context.h` (build copy): one more private field appended after round 25's (`refused_streams`).

CiukiOS code:
- `s3v_transport.c` `gpuhist_s3v_flush` (lead decision a, option C): a SUBMIT the kernel refused with -EINVAL (its verifier,
  before any hardware write) fails that request only, as the shared DRI1 core does since round 23 (Linux DRM's -EINVAL to the
  ioctl): the stream is dropped, the same staging buffer is refilled from its start and the next stream restates the 3D state
  at its head (`stream_state = 0`). No sticky transport error, no GL error. A real fault (-EIO and the rest) still ends the
  session.
- `s3v_session.c`: `gpuhist_s3v_wire_take_refusal` and the `refused` statistic; -EINVAL on SUBMIT is not the session's sticky
  error.
- Kernel (`src/kernel/drivers/video/historical/s3v_verify.c`, not a Mesa file): a stream holding a whole state block and no
  primitive is admitted (it draws nothing: the grammar requires AE in CMD_SET, DB019-B 15.4.3 and 19.4), because upstream's
  `s3vStartPrimitive` writes the state block before the triangle function, which may drop every triangle after it.

## Round 17i: unit 1 alone, the unit-1 filter pair, 5:5:5 desktops (fx-tridentxp round 9)

The archive and every exposed upstream file stay byte-identical. One build-time edit of the extracted copy:
- `trident_vb.c` (build copy, `sdk/mesa-historical/build.py patch_trident_renderer`): `tridentChooseVertexState` set
  the TEX0 vertex bit only when unit 0 was on, so unit 1 enabled alone had no coordinates. It now also sets it when
  unit 1 alone is on, with `tmu_source[0] = 1` (and `tmu_source[1] = 1` otherwise as before), as Mesa 6.5.3's mga
  driver does (`mgavb.c mgaChooseVertexState`, `mga_texstate.c mgaUpdateTextureState`: "If only OpenGL TEXTURE1 is
  enabled, then the hardware TEXTURE0 must be used"); the XP ICD programs unit 1 alone as its first stage
  (`docs/design/trident-blade-3d-commands.md` "Round 9 admissions").

CiukiOS code:
- `trident_span.c`: `xp_texture_state` takes the stage (unit 1 alone is stage 0 with its own environment colour, as the
  ICD writes it) and no longer refuses unit 1's GL_NEAREST-minify / GL_LINEAR-magnify pair (lead decision 2: the
  vendor's words); `gpuhist_trident_xp_scene_state` admits units 0, 0+1 and 1 alone; `gpuhist_trident_xp_texture_resident`
  places unit 1's texture for unit 1 alone. 5:5:5 desktops (lead decision 1): `gpuhist_trident_span_front_x1r5g5b5`
  (set by the loader from the kernel's `TRIDENT_DRM_INFO_FRONT_X1R5G5B5`): the front view stores and loads X1R5G5B5
  (pixman's channel rule), a draw buffer that includes the front plane selects Mesa's software path, and the CPU swap
  converts R5G6B5 to X1R5G5B5.
- `trident_probe.c`: `gpuhist_trident_clear` leaves the 5:5:5 front plane to `_swrast_Clear`.
- `trident_gl.c`: passes the reply's flag to the span glue. `trident_client.[ch]`, `trident_wire.h`: the reply's
  aperture_pitch bit 16 (`GPUHIST_TRIDENT_INFO_FRONT_X1R5G5B5`; other high bits refused; a rebind must keep it).

## Round 17j: successive contexts and the window's front buffer (fx-tridentxp round 10)

The archive, every exposed upstream file and the build copy's edits are unchanged. CiukiOS code only:
- `trident_gl.c` (the X-less loader): `if_window_exists` answers no while the device's context is destroyed
  (`gpuhist_trident_gl_destroy` sets `closing` around `destroyContext`), so upstream's `driDestroyContext` ->
  `__driGarbageCollectDrawables` frees the drawable and its framebuffer with the context, and the next context's first
  bind creates them with its own modes. Mesa 6.5.3 keeps the visual and the draw/read buffers in that framebuffer and
  `_mesa_make_current` re-applies neither (Mesa 7.11.2's `_mesa_update_draw_buffers` re-applies the draw buffers only).
- `trident_gl.c`: a windowed session's `TRIDENTDRIRec.frontOffset` is the back plane's offset (the window's one
  picture, which PRESENT_WINDOW shows), as the Riva 128's `riva_wire.c layout_of` does since gpuhist round 22; the
  single-buffered window refusal is removed; the X1R5G5B5 front rule of round 9 is set for a lease only.

## Round 17k: 32 bpp requests with a 16-bit depth buffer (fx-tridentxp round 11)

The archive, every exposed upstream file and the build copy's edits are unchanged. CiukiOS code only:
- `trident_gl.c` (the X-less loader), `gpuhist_trident_gl_create`: a request for a 16-bit depth buffer on a 32 bpp
  layout (whose depth buffer is 24-bit, `trident_3d_drm.c`) is served with that 24-bit buffer, and the context's
  `__GLcontextModes.depthBits` is 24, so the upstream driver (`trident_context.c tridentCreateBuffer`,
  `trident_state.c`) and the CiukiOS renderer program the 24-bit path the layout has. Any other mismatch is still
  refused. The ViRGE loader (`s3v_gl.c`) is unchanged.

Note (fx-gpumerge round 5): the sections below come from the fx-sis315 lane, merged after the gpuhist, Trident and
i740 work above. Their round numbers (18-29) are the SiS lane's own and their item numbers (36-77) continue the
lane's own list, so both collide with the gpuhist rounds 20-28 and items 36-52 above: cite a SiS item as
"fx-sis315 item N". Items 38 (`DIFFERENT_SIGNS`) and the two `math/m_matrix.c` sites of item 63 are one defect
class with gpuhist item 50: since this merge the shared core carries item 50's single fix (Mesa 21.3.9
`signbit` form, unsigned matrix constants) and `patch_sis315_core` only checks that it precedes it. Item 61's
NULL-guarded `ADD_POINTERS` and item 43(b)'s `bind_indices` coexist: item 43(b) is upstream's form for that call,
item 61 covers the macro's other null-base callers.

## Round 18 (fx-sis315): owner-authorized SiS 315/330 renderer additions

Owner decisions 2026-11-26 (renderer completed inside Mesa 6.5.3 where no
complete historical source exists) and 2026-11-28 (grammar derived from SiS's
own Windows OpenGL ICD for interoperability). No SiS 315 client existed in
Mesa 6.5.3; nothing below edits an upstream driver. CiukiOS additions:

36. `sdk/mesa-historical/sis315_emit.c/.h`: the command encoder of
    `docs/design/sis315-3d-commands.md` (context initialisation block, the
    2D fill packet used for clears, one state block per batch with its flush
    and end sequences, the vertex packet), for chip classes 0x400 and 0x800.
37. `sdk/mesa-historical/sis315_render.c/.h`: a TNL pipeline stage inserted
    between the matching core's `_tnl_vertex_program_stage` and
    `_tnl_render_stage` (the default pipeline otherwise unchanged). It sends
    object coordinates, the core's lit colours, transformed texture
    coordinates and `_ModelProjectMatrix` to the encoder, because the chip
    transforms vertices itself; any state outside the specification's subset,
    any vertex outside the view volume (`ClipOrMask`) and any texture it
    cannot place run on the unchanged core render stage and swrast, after the
    pending stream was submitted. It wraps `Driver.Clear` (2D fill of whole
    colour/depth surfaces, the rest to the saved swrast clear), `Finish`,
    `Flush`, the swrast `SpanRenderStart` (submit before any span access),
    and `TexImage2D`, `TexSubImage2D`, `CopyTexSubImage2D`, `DeleteTexture`
    (texture-heap invalidation); uninstall restores every saved hook.
38. Matching core build copy, `main/imports.h`: `DIFFERENT_SIGNS` tests the
    sign bit with unsigned operands (`1u<<31`) instead of shifting a signed 1
    into the sign bit. Same bit test; the clipping fallback of item 37 reaches
    it and nonrecovering UBSan stopped on the original form
    (`build.py` `patch_sis315_core`).

## Round 19 (fx-sis315 round 3): the remaining ICD features and ciukigl-sis315.dll

Lead decisions of 2026-11-28 (directive fx-sis315, Round 3). Still no edit of an upstream driver or core file in
the tree; the PE module applies the same build-copy patches as the host tests (item 38). CiukiOS additions:

39. `sdk/mesa-historical/sis315_emit.c/.h` extended: fog (linear, EXP, EXP2), stencil and the 3D clear of the
    24/8 surface (pre-transformed quad), culling on the chip, two texture units with every GL 1.3 environment
    (MODULATE, REPLACE, DECAL, BLEND, ADD), mipmap chains, the ICD's upload formats (A8R8G8B8, X8R8G8B8,
    A4R4G4B4, X1R5G5B5), narrow rows, mirror/border wrapping, Z16/Z32/Z24S8 depth, the per-unit invalidate word
    after an upload; every sequence as `docs/design/sis315-3d-commands.md` Sections 4-7 specify.
40. `sdk/mesa-historical/sis315_render.c/.h` extended: the stage maps those GL states (Mesa's fog, stencil,
    cull, texture unit 0/1, environment, filter, LOD and wrap state) to the encoder, chooses the upload format
    from the image's internal format as the ICD does (the TexImage2D hook records `GL_RGB` images given as
    5-6-5), places every mipmap level in the texture heap, clears inside the scissor box in hardware (2D fill;
    the 3D clear for depth/stencil of the 24/8 surface), and no longer falls back for primitives crossing the
    clip volume (the engine clips, as the ICD relies on). Fallbacks to the unchanged core remain for the
    states the ICD encodes but CiukiOS does not drive (Round 19 of `docs/design/gpu-historical-ports.md`).
41. `sdk/mesa-historical/sis315_spans.c/.h`: Mesa renderbuffers over the planes of the copied device's RAM
    aperture (A8R8G8B8 / R5G6B5 colour, 16-bit, Z32 and Z24S8 depth, stencil), for swrast and glReadPixels.
42. `sdk/mesa-historical/sis315_dri.c`, `sis315_module.c`, `sis315_wire.h`, `sis315_module.py`: the DRI bootstrap
    (context, visual and framebuffer creation over `sdk/mesa/device.c`, the transport of streams as DRM CONTROL
    records of family 17, texel uploads from the device's RAM image, span read/write-back), the `cm_*` boundary
    of `ciukigl-sis315.dll` and its PE build (Gallium PE profile, as `ciukigl-i740.dll`).

## Round 20 (fx-sis315 round 4): the vendor's 24/8 depth layout and texture pitch

Lead decisions of 2026-11-29 01:51 (directive fx-sis315, Round 4). Still no edit of an upstream driver or core
file; CiukiOS additions only:

43. `sdk/mesa-historical/sis315_emit.c/.h`: `struct sis315_target.stencil_layout`. A 24/8 surface is programmed in
    the 32-bit layout (and its depth cleared with the 2D fill) until the flag is set, in the stencil layout (and
    cleared with the 3D clear) afterwards; stencil draws need the flag. `sis315_texture_pitch` is the vendor
    display driver's rule, row bytes rounded up to 16 (`docs/design/sis315-3d-commands.md` 6.2, 6.4).
44. `sdk/mesa-historical/sis315_render.c/.h`: the layout switch as `sisgl.dll` does it, on Mesa's `Driver.Enable`
    (`GL_STENCIL_TEST`) and `Driver.ClearStencil` (non-zero), and at a stencil draw, swrast span or clear that finds
    the surface unswitched; the pending stream is submitted, then the new `stencil_layout` platform hook converts
    the depth plane. Before the switch a depth clear uses the 2D fill of the 32-bit word and a stencil clear to 0
    together with it emits nothing (the ICD's behaviour).
45. `sdk/mesa-historical/sis315_spans.c/.h`: the planes carry the layout; the 24/8 depth reads as the 32-bit word
    before the switch, and the surface has no stencil storage then (stencil reads 0, writes leave the depth word
    alone); `sis315_planes_stencil_layout` shifts every depth word right by two.
46. `sdk/mesa-historical/sis315_dri.c`: `t_stencil_layout` reads the depth plane from card memory (DRM READ),
    converts it and writes it back (DRM UPLOAD).

## Round 21 (fx-sis315 round 5): the vendor's 0x8B0C shadow and the words around the layout switch

Lead decisions of 2026-11-29 02:33 (directive fx-sis315, Round 5). Still no edit of an upstream driver or core
file; CiukiOS additions only (item 44's driver hooks are replaced):

47. `sdk/mesa-historical/sis315_emit.c/.h`: `sis315_zs_validate` (the per-context 0x8B0C shadow of `sisgl.dll`:
    creation `0xFFFFFFFF`, the stencil derive into bits [31:24], `0xFF000000` with stencil and no depth writes);
    `struct sis315_state.zs_tracked/zs_word` (the state block sends the caller's shadow, or a fresh context's word);
    `sis315_emit_clear3d` takes the shadow word and sends the vendor's clear words (0x8B04 bit 11 unless both depth
    and stencil are cleared; 0x8B0C = write mask << 24 for stencil only, `0x00FFFFFF` for depth only, none for
    both) (`docs/design/sis315-3d-commands.md` 6.2, 7.2).
48. `sdk/mesa-historical/sis315_render.c/.h`: the shadow per context, validated at every draw and `glClear` in
    `GL_RENDER`; `glStencilFunc`, `glStencilOp`, `glStencilMask`, `glClearStencil`, `glEnable`/`glDisable`
    (`GL_STENCIL_TEST`) and `glPopAttrib` are wrapped in the context's dispatch table (`ctx->Exec`, restored at
    uninstall), because Mesa drops redundant calls before its driver hooks and the vendor acts on every call; the
    layout switch moves from `Driver.Enable`/`Driver.ClearStencil` to those entry points and happens nowhere else
    (no switch at a stencil draw, swrast span or clear); a stencil clear before the switch emits nothing.

## Round 22 (fx-sis315 round 6): the select-mode stencil draw, the pixel operations

Lead decisions of 2026-11-29 03:07 (directive fx-sis315, Round 6). Still no edit of an upstream driver or core
file; CiukiOS additions only:

49. `sdk/mesa-historical/sis315_emit.c` and `sis315_render.c`: a stencil draw is emitted in the 32-bit layout too
    (before the first stencil use, the case `sisgl.dll` sends after a first stencil use in `GL_SELECT`); the state
    check and the Mesa glue no longer send it to swrast (`src/kernel/drivers/video/sis/sis315_3d_verify.c` admits
    the stencil-test bit on the binding's 32-bit depth surface in either layout).
50. `sdk/mesa-historical/sis315_render.c/.h`: `Driver.DrawPixels`, `Driver.CopyPixels` and `Driver.Bitmap` are
    wrapped to validate the 0x8B0C shadow before Mesa's own (the ICD validates at those calls); `Bitmap` also
    leaves the stencil derive pending, as the ICD does after its hardware bitmap; `glStencilFuncSeparate`,
    `glStencilOpSeparate` and `glStencilMaskSeparate` are wrapped in the dispatch table to re-derive the shadow like
    the one-face calls (the ICD does not export them); `saved[]` grows to 21 slots; the stencil clear before the
    switch is withheld from Mesa on every path (also when the clear goes to Mesa as a whole).
51. `sdk/mesa-historical/sis315_spans.c`: the stencil spans reach bits [31:24] in both layouts (before the switch
    too, where the ICD's CPU pixel path stores stencil); the depth spans leave a word that reads back as the value
    written (swrast writes back whole rows it read, also with the depth mask off).

## Round 23 (fx-sis315 round 7): the hardware glBitmap, the clear's clip words, the other validation points

Lead decisions of 2026-11-29 03:37 (directive fx-sis315, Round 7). Still no edit of an upstream driver or core
file; CiukiOS additions only:

52. `sdk/mesa-historical/sis315_emit.c/.h`: `sis315_emit_bitmap` (the ICD's hardware bitmap: the state block and
    flush of the draw, the bitmap block, the quad of seven-word vertices, the end sequence, unit 0 restored or
    invalidated), `sis315_bitmap_extent`, `sis315_bitmap_pitch`, `sis315_bitmap_row` (the texels, `0xFFFF` per set
    bit) and `sis315_raster_colour` (the ICD's raster colour quantisation); `sis315_emit_clear3d` names the clear's
    end in the clip words, one column and one row past it, as the ICD (`docs/design/sis315-3d-commands.md` 7.2,
    7.3).
53. `sdk/mesa-historical/sis315_render.c/.h`: `Driver.Bitmap` draws on the chip (`hardware_bitmap`: the texels,
    unpacked with Mesa's `_mesa_unpack_bitmap`, in the texture heap after the state's textures; Mesa's path for
    bitmaps over 2048, from a pixel buffer object, or under a state the hardware path does not take);
    `glBitmap` is wrapped in the dispatch table to keep the exact origin (the driver hook gets only the floored
    position); statistics `bitmaps_hw`/`bitmaps_sw`.
54. `sdk/mesa-historical/sis315_render.c/.h`: `Driver.ReadPixels` validates the 0x8B0C shadow before Mesa's own;
    every `RasterPos` and `WindowPos` entry of the dispatch table (48, restored at uninstall) validates first, in
    `GL_SELECT` leaving the stencil derive pending, as the ICD; `saved[]` grows to 23 slots.

## Round 24 (fx-sis315 round 8): the vertex colour packer, `glRasterPos` in `GL_FEEDBACK`

Lead decisions of 2026-11-29 04:28 (directive fx-sis315, Round 8). Still no edit of an upstream driver or core
file; CiukiOS additions only:

55. `sdk/mesa-historical/sis315_emit.c/.h`: `sis315_vertex_colour`, the ICD's vertex colour packer (each channel
    v + 1.0f, alpha v + 0x3F7FFFEF, rounded to single precision, then 255 / 0 / bits 22..15 by unsigned
    comparison; `docs/design/sis315-3d-commands.md` 7.4); `sis315_render.c` packs every vertex colour with it
    instead of rounding v * 255 (fog, environment and clear colours unchanged).
56. `sdk/mesa-historical/sis315_render.c`: the `RasterPos`/`WindowPos` wrappers validate in `GL_FEEDBACK` as in
    `GL_SELECT` (derive left pending), as the ICD (6.2).

## Round 25 (fx-sis315 round 9): on-chip transform and lighting

Lead decisions of 2026-11-29 04:57 (directive fx-sis315, Round 9). One core build-copy fix (item 57); the rest
are CiukiOS additions:

57. Core build copy, `vbo/vbo_exec_draw.c` `vbo_exec_bind_arrays` (applied by `sdk/mesa-historical/build.py`
    `patch_sis315_core`). The data pointer was advanced by the destination slot's size, `attrsz[attr]`. The
    per-vertex material arrays (`glMaterial` between `glBegin` and `glEnd`) map source slots 32-43 to arrays
    16-27, whose `attrsz` is 0, so every material array pointed at the first material's data. Each array now
    starts at its own source's offset in the vertex, `attrptr[src] - vertex`, as upstream Mesa computes it
    (Mesa 7.11.2 `src/mesa/vbo/vbo_exec_draw.c`, `vbo_exec_bind_arrays`). The display-list path
    (`vbo_save_draw.c`) is unchanged; see the fx-sis315 round 9 report. Round 10: the upstream commit that fixed
    this pointer is a2e6beade196aef269bda6bb3efb68809f85a683 (Brian Paul, 2008-05-16, "fix an attr/src mix-up when
    setting-up/binding vertex arrays", `data += exec->vtx.attrsz[src]`); item 57 computes the same offsets from
    `attrptr`. The display-list half is item 60.
58. `sdk/mesa-historical/sis315_emit.c/.h`: the transform-and-lighting engine
    (`docs/design/sis315-3d-commands.md` 5.1).
    - The words: `struct sis315_lighting`, `sis315_light_validate` (the ICD's validation, including its sticky
      separate-specular bits and 0x9400), the material and light-model blocks, and the slots of both classes.
    - The ICD's arithmetic: `sis315_icd_inverse`, `sis315_normal_words` with `sis315_rescale_factor`,
      `sis315_light_eye_position` and `sis315_light_eye_direction`, the cutoff cosine and the colour scalings.
    - The lit layouts: `sis315_vertex_words`, the 0x8ADC/0x8AB4 words and normals in the vertex packet.
    - The class 0x800 two-unit lit layout's tag order is c then d, as the ICD's.
59. `sdk/mesa-historical/sis315_render.c/.h`: the GL lighting state mapped to the engine.
    - Dispatch wrappers mark the ICD's validation pending after each call that triggers it: `glLight*`,
      `glLightModel*`, `glEnable`/`glDisable` of the lighting capabilities, `glShadeModel`, `glColorMask`,
      `glViewport` and `glPopAttrib` (round 10 extends the list, item 64).
    - The light positions and spot directions are computed with the ICD's arithmetic when specified.
    - The colour at each `glBegin` is recorded through vbo's `GLvertexformat`; the colour-material words use it
      and keep untracked components as the ICD does.
    - The ICD's rescale factor, and per-point material draws.
    - Colours are clamped to [0, 1] before the packer (lead decision 1).
    - A batch whose model-view the ICD would not invert is lit by Mesa and drawn unlit.

## Round 26 (fx-sis315 round 10): display-list materials, colour material, the remaining triggers

Lead decisions of 2026-11-29 11:44 (directive fx-sis315, Round 10). Four core build-copy changes (items 60-63,
applied by `sdk/mesa-historical/build.py` `patch_sis315_core`; they reach every family that uses the shared core,
and `tests/host/test_gpuhist.py` passes with them) and one CiukiOS addition (item 64). The upstream commits were
read in a blob-less clone of `https://gitlab.freedesktop.org/mesa/mesa.git` (tags `mesa_7_0_2`, `mesa_7_2`).

60. `vbo/vbo_save_draw.c` `vbo_bind_vertex_list` and `vbo/vbo_save.c`, `vbo/vbo_context.c`: the display-list
    binding. Mesa 6.5.3 bound each saved attribute to the array of its source index, so a list's per-vertex
    materials (sources 32-43) never reached the lighting stage's inputs 16-27 and every vertex was lit with the
    current material. Applied verbatim from upstream:
    - e04c58e06842e5157231f1bd4ba79ccbbaad8f1c (Haihao Xiang, 2007-09-14, "mesa: bind VBO_ATTRIB_XXX to correct
      input array when executing a display list. fix #10604"; on the 7.0 branch as
      18a4730f5bb7ae439632fe94e59b6bfc2822da97, Mesa 7.0.2): `src = map[attr]`, `attrsz[src]`;
    - 8fc1a6808d88bd1dd641751f2f50c867a05dcc07 (Haihao Xiang, 2007-09-20, "fix memory access error in
      vbo_bind_vertex_list"): the loop ends at `VERT_ATTRIB_MAX`, the size of `map[]`;
    - the `vbo_save_draw.c` hunk of a2e6beade196aef269bda6bb3efb68809f85a683 (Brian Paul, 2008-05-16):
      `data += node->attrsz[src]`;
    - f0676cc4223fe05d84cee9d16f1094a7bfa181d4 (Brian Paul, 2007-12-28, "fix vbo display list memleak upon context
      destruction"): `vbo_save_destroy` frees the stores of the list being compiled and `_vbo_DestroyContext`
      calls it.
    Host evidence: `tests/host/sis315_mesa_test.c` (a list's per-point materials draw exactly as immediate mode,
    lit triangles are pixel-identical); both checks fail on the unpatched file.
61. `main/imports.h` `ADD_POINTERS`: a NULL base (the null buffer object of client arrays and indices) returns the
    offset itself as the pointer instead of adding it to NULL, which C leaves undefined and nonrecovering UBSan
    stops on. Audited class: `api_arrayelt.c` (`glArrayElement`), `tnl/t_draw.c` `bind_indices` (client-side
    `glDrawElements`), `vbo/vbo_split_copy.c`, `vbo/vbo_rebase.c`; the other uses are inside buffer-object
    branches. Unchanged upstream up to Mesa 7.11.2.
62. `main/api_arrayelt.c` `_ae_loopback_array_elt`: exempted from `-fsanitize=function` alone. It calls the
    attribute entry points through the generic `array_func`/`attrib_func` types, whose pointer parameter differs
    from each entry point's (identical on every ABI Mesa supports); a typed table would rewrite more than 200
    upstream entries.
63. Signed shifts into the sign bit, audited over `main/`, `swrast/`, `tnl/`, `vbo/` and `math/`: a `GLubyte`
    promoted to `int` and shifted by 24 (`_mesa_unpack_polygon_stipple`, the RGBA8888 path of
    `_mesa_texstore_argb8888`, the `PACK_COLOR_8888`/`_REV` macros) and the literal `1 << 31` (`ONE()` and the
    `m[15]` test of `analyse_from_scratch` in `math/m_matrix.c`, `highBit` in `swrast/s_span.c`). Each is shifted
    as an unsigned value; the stored bits are unchanged.
64. `sdk/mesa-historical/sis315_render.c/.h` (CiukiOS addition): the ICD's validation triggers and colour-material
    colour (`docs/design/sis315-3d-commands.md` 5.1).
    - `SIS315_TRIGGER_ENTRIES` (the `glLight*` and `glLightModel*` forms, `glShadeModel`, `glColorMask`, the
      stipples, `glTexGen*`, `glDrawBuffer`, `glReadBuffer`, `glClearAccum`, `glClearDepth`, `glIndexMask`,
      `glLogicOp`, `glClipPlane`, `glPopClientAttrib`) and wrappers for `glHint` (three targets), `glRenderMode`,
      `glViewport` (a change only), the stencil calls, `glBitmap` and `glEnable`/`glDisable` (`light_cap`: lights
      and clip planes on a disable only when enabled, `GL_LINE_STIPPLE` on class 0x400 only).
    - The colour-material colour: `glBegin`, `glColor3f/3fv/4f/4fv` and `glVertexAttrib1-4f(v)NV` (attribute 3, the
      form a Mesa display list replays `glColor` in) replaced in vbo's `GLvertexformat`, `glColorMaterial` in the
      dispatch; each batch takes one colour; round 9's split of a batch at a `glBegin` with another colour is
      removed (the ICD does not split).
    - `GL_MULTISAMPLE` no longer sends a batch to Mesa's path: Mesa 6.5.3's visuals have no sample buffers, so it
      has no effect (GL 1.3 section 3.2.1), and the ICD draws with it on, its initial state.

## Round 27 (fx-sis315 round 11): packet boundaries, glAccum with an accumulation buffer

Lead decisions of 2026-11-29 12:38 (directive fx-sis315, Round 11): R10-2 copy the vendor's merging of separate
draws into one packet. Two core build-copy changes (items 65-66, applied by `sdk/mesa-historical/build.py`
`patch_sis315_core`; they reach every family that uses the shared core, and `tests/host/test_gpuhist.py` passes with
them) and one CiukiOS addition (item 67).

65. `swrast/s_accum.c`: every float-to-`GLshort` conversion (17 casts: `rescale_accum`, the clear value,
    `accum_add`, `accum_mult`, `accum_accum`, `accum_load`) goes through `accum_short`, which saturates to
    [-32768, 32767] (NaN gives 0). A value outside the `short` range made the plain cast C undefined behaviour
    (GL leaves accumulation values outside [-1, 1] undefined and does not clamp `glAccum`'s value);
    nonrecovering UBSan stopped on `glAccum(GL_ACCUM)` after `glAccum(GL_LOAD, 0.5)` in the rescale of the integer
    accumulation mode. Values in range convert as before. Unchanged upstream up to Mesa 7.11.2.
66. `main/imports.c`: `_mesa_memcpy`, `_mesa_memset`, `_mesa_bzero` and `_mesa_memcmp` return without calling the C
    library for a zero length (`memcpy` returns `dest`, `memcmp` 0). The ARB program grammar appends an empty byte
    array whose data pointer is NULL (`glProgramStringARB` showed it), and C17 7.24.1 requires valid pointers even
    for a zero length. Every other call is unchanged; Mesa 7.11.2 has the same wrappers (its grammar module is
    gone).
67. `sdk/mesa-historical/sis315_render.c/.h`, `sis315_emit.c/.h` (CiukiOS addition): the ICD's packet boundaries
    (`docs/design/sis315-3d-commands.md` Section 4, "Packet boundaries").
    - `sis315_emit_draw_state`: the records `sis315_emit_draw` sends before its vertex packet (refactored out of
      it, words unchanged).
    - The open packet: a context's staged vertices stay open across Mesa pipeline runs with their state, target and
      records; a run whose records are equal joins it (`joins`, `open_packet`, `close_packet`), every other record
      (`append`) and `sis315_render_flush` close it first.
    - The closing calls: dispatch wrappers for the matrix entry points, `glDepthRange`, `glPolygonOffset(EXT)`,
      `glPolygonStipple` (moved out of `SIS315_TRIGGER_ENTRIES`), `glAccum`, `glCopyTexSubImage2D`,
      `glMateriali/iv` and the point parameters; `glMaterialfv` in vbo's `GLvertexformat`; the rules of
      `glViewport`, `glEnable`/`glDisable` (`cap_close`), `glHint` and `glPopAttrib`; on class 0x800 every lighting
      validation trigger (`light_trigger`).
    - The colour-material batch spans packets (`batch_open` cleared only by the calls that end it, `run_open` for
      the once-per-run colour of a pending validation).

## Round 28 (fx-sis315 round 12): packet capacity, the vendor's extensions, copy-texture calls

Lead decisions of 2026-11-29 13:21 (directive fx-sis315, Round 12): R11-1 add the extension entry points the vendor
ICD advertises and Mesa 6.5.3 lacks; R11-3 fill packets to the vendor's size with its per-layout capacity rule;
probe and copy the copy-texture calls, the pixel calls in error cases and at an invalid raster position and the
colour matrix mode. Three core build-copy changes (items 68-70, applied by `sdk/mesa-historical/build.py`
`patch_sis315_core`; they reach every family that uses the shared core, and `tests/host/test_gpuhist.py` passes with
them) and CiukiOS additions (items 71-74).

68. `vbo/vbo_exec_api.c` `vbo_exec_wrap_buffers`: the continuation of a primitive that filled the vertex buffer
    starts in `prim[0]` with `begin` and `end` reset to 0 before `last_begin` is taken, as upstream (Mesa commit
    d79595bf0230, "vbo: fix GL_LINE_LOOP stray line bug", 2015; still so in mesa3d's `vbo_exec_api.c` of 2020,
    2fe771f4e96, lines 114-115). Mesa 6.5.3 (and 7.11.2) left the flags of whatever primitive used `prim[0]`
    before, so every piece of one long `glBegin`/`glEnd` primitive looked like a new GL primitive: Mesa's own
    `render_line_loop` drew a stray segment from the loop's first vertex to the previous piece's last one at each
    wrap, a line stipple restarted, and the SiS 315 stage restarted its packet chunks.
69. `vbo/vbo_save_api.c` `_save_copy_vertices`: a display list's triangle strip that fills the save buffer with an
    odd vertex count keeps an even number of triangles in the finished piece (the count is decremented), so the
    piece's last triangle is not drawn twice (once at its end, once at the start of the continuation, which
    starts from the last three vertices). Immediate mode already drops it (`vbo_exec_draw.c` "make sure the tri is
    not drawn twice"); current Mesa shares one `vbo_copy_vertices` between immediate mode and display lists
    (`vbo_exec.c`, `in_dlist`, `*pcount -= count % 2`; mesa3d main 224e91e39836, 2025). Mesa 7.11.2 has the
    6.5.3 code. The SiS 315 zcap mark c0_list showed it: 17 triangles more than the GL draw.
70. `main/drawpix.c` `_mesa_CopyPixels`: a type other than `GL_COLOR`, `GL_DEPTH`, `GL_STENCIL` or
    `GL_DEPTH_STENCIL_EXT` is `GL_INVALID_ENUM` before the buffer checks (Mesa 6.5.3 reported a Mesa
    "implementation error" from `_mesa_source_buffer_exists` and raised `GL_INVALID_OPERATION`; OpenGL 1.3 section
    4.3.3). As Mesa 7.11.2's `drawpix.c`.
71. `sdk/mesa-historical/sis315_render.c/.h`, `sis315_emit.h`, `sis315_wire.h` (CiukiOS addition): the ICD's packet
    capacity (`docs/design/sis315-3d-commands.md` Section 4, "Packet capacity"): `block_position` (the stream since
    CiukiOS's initialisation block plus the open packet, less the records the ICD's re-sent state block does not
    carry, `block_extra`), `block_check` (past 32768 words after a chunk or at the end of a draw: drain, submit),
    `chunk_size`/`chunk_step` (36-vertex chunks for glBegin/glEnd and lists, 144/72/36 for vertex arrays, a line
    loop's closing segment in its last chunk, `chunk_defer`), wrappers of vbo's `DrawArrays`, `DrawElements` and
    `DrawRangeElements` (`r->arrays`), staging for `SIS315_MAX_PACKET_WORDS / 4` vertices, `SIS315_RENDER_WORDS`
    and `CM_SIS315_MAX_WORDS` 40960 (the kernel's `SIS315_3D_MAX_WORDS`; `SIS315_3D_MAX_PACKET` 37520). A line loop
    Mesa continues after a wrap no longer draws the pair (first vertex, previous last vertex) as a segment.
72. `sis315_render.c/.h`, `sis315_module.c` (CiukiOS addition): `GL_SGIS_multitexture`, `GL_KTX_buffer_region` and
    `GL_WIN_swap_hint` as the ICD implements them (Section 9.1; `sis315_render_proc`, used by `cm_get_proc`), and
    the stage's `Driver.GetString` (Mesa 6.5.3 asserts it; `_mesa_init_driver_functions` leaves it NULL), which
    adds the three names to Mesa's `GL_EXTENSIONS`. The WGL front-end's generator lists their shapes
    (`sdk/mesa/generate_wgl_extensions.py` `FAMILY`).
73. `sis315_render.c` (CiukiOS addition): `glCopyTexImage1D`, `glCopyTexImage2D`, `glCopyTexSubImage1D` and
    `glCopyTexSubImage3D` close the packet and end the colour-material batch at every call, as the ICD's
    [C:zpkm/m_pk0-m_pk5].
74. `sis315_render.c` (CiukiOS addition): a quad strip's quad as the ICD splits it, (v0, v1, v2) and (v2, v1, v3)
    [C:zcap/c0_m8, c8_m8].

## Round 29 (fx-sis315 round 13): the clear state block, light slots in unlit blocks

Lead decisions of 2026-11-29 14:43 (directive fx-sis315, Round 13): R12-1 copy the ICD's clear state block and so
its per-record lengths; R12-2 copy the light-slot words the ICD sends in unlit blocks after lighting. CiukiOS
additions only (items 75-77); no core build-copy change.

75. `sdk/mesa-historical/sis315_render.c/.h`, `sis315_emit.c/.h` (CiukiOS addition): the state block the ICD sends
    before a `glClear`'s first fill while no draw has sent its block in the submission
    (`docs/design/sis315-3d-commands.md` Section 7.1): `clear_state` (the state a draw would have; no block when it
    is outside the hardware path or a unit's texture is not resident), `emit_fill`/`append_fill` (the block before
    the first fill of the call, `r->drawn` cleared at each submission and set by each appended draw,
    `r->clear_blocks`), `sis315_emit_clear_state` (the draw's state block, the records before 0x8AE8) and
    `sis315_emit_fill_words` (the fill whose end sequence carries the state's enable and state words;
    `sis315_emit_fill` keeps zeros), `sis315_state_words`.
76. `sis315_render.c` (CiukiOS addition): the capacity position counts the clear blocks as the ICD's
    (`r->block_extra_words`), and `block_extra` leaves 0x8B18 in the block with the alpha test and 0x8B5C/0x8B60
    with blending, where the ICD's block carries them [C:zclb/b_alpha, b_blend].
77. `sis315_emit.c/.h`, `sis315_render.c/.h` (CiukiOS addition): unlit draw and clear blocks after a lit draw carry
    that draw's light slots (`sis315_lighting.unlit_slots`; `r->slot_light`, `r->slot_lights`, `r->slots_valid`
    saved by `run` after each lit draw); the hardware `glBitmap` block keeps none (spec Section 5.1, "Slots in
    unlit blocks").
