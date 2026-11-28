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

