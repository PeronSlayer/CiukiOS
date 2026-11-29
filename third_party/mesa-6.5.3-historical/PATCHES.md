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
