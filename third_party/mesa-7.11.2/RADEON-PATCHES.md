# Classic Radeon R100/R200: platform adaptations

## fx-radeonops Round 2

Upstream is Mesa 7.11.2, pinned by UPSTREAM.json. No vendored source byte
changes. Both `src/mesa/drivers/dri/radeon/` and `r200/` remain complete.

`sdk/mesa/drivers/radeon/recipe.py` defines HAVE_LIBDRM_RADEON for both
drivers. This selects the real BO/CS constructors in
`radeon_bocs_wrapper.h`, the kernel-memory-manager paths in
`radeon_screen.c`, `radeon_common.c`, `radeon_common_context.c`, and the
family's original GEM command encoding throughout its remaining units.
The recipe replaces bundled CS_SOURCES with the complete existing
libdrm 2.4.110 radeon source group, following the original Makefiles'
RADEON_LDFLAGS branch. Common Mesa units are still compiled once; the
existing R200 screen/span namespace is unchanged. The pinned modern
radeon_drm.h is forced in before older fallback headers.

The recipe also forces the pinned libdrm Radeon public and internal BO/CS
headers before Mesa's copied declarations. Their shared guards select one
layout in every unit. In particular libdrm 2.4.110 adds a trailing CS id;
the legacy constructor must allocate that layout before modern dispatchers
or radeon_cs_get_id can consume it. A sanitized fixture constructs and
destroys both managers and reads the legacy CS id through libdrm.

`gem_platform.h` binds libdrm's raw ioctls and BO mmap/munmap to
`gem_transport.c`. The shared private DRI descriptor lookup borrows the
display's existing copied ioctl callback. BO placement, tiling, waits,
name import and command generation are all upstream; CiukiOS only
forwards process requests and retains refused mapping releases for retry.
The per-profile pthread header is reused from the existing classic i915
platform. No sanitizer default or upstream algorithm is changed.

The GEM fixture runs the real R100/R200 InitScreen2 and libdrm BO/CS
constructors on a scripted process transport and audits raw strong
definitions across the classic archive and PE source composition.
The native screen/context adapter still creates a DRI1 screen: a production
DRI2 drawable/context loader, attachment invalidation, renderer routing and
connected classic WGL presentation remain required. This record does not
claim completion of those paths.

The PE raw-nm audit distinguishes compiler-pooled constants from strong
driver definitions. Only reserved string/real/XMM constant names in
read-only LINK_ONCE_DISCARD COMDAT data sections may repeat, and their
section bytes must match. All other strong definitions remain unique.
This follows the [PE/COFF COMDAT selection rules](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#comdat-sections-object-only);
it does not localize or suppress a duplicate driver symbol.

The private PE libdrm binding uses a 64-bit off_t spelling after including
Wine's CRT sys/types.h. CRT _off_t and stat layouts remain unchanged, as in
the existing Gallium PE module; only these libdrm units' mmap offset type
changes. libdrm's large-file static assertion remains enabled, and the
copied process map request already carries a 64-bit offset.
The recipe compiles the libdrm units with `-D_FILE_OFFSET_BITS=64`, the
flag Meson gives every libdrm 2.4.110 unit off MSVC/Darwin
(`get_largefile_args`). It matters only on a 32-bit glibc host build,
which then keeps a 64-bit off_t as upstream does; no PE or CiukiOS
sysroot header reads it (fx-radeonops final round). It is a build setting
only; no source byte changes.

The GEM command binding preserves both the classic callback's negative
error result and libdrm's errno convention, including EINTR/EAGAIN retries.
Non-page-sized BO mappings
are passed intact to linuxdrm_map/ld_unmap, which perform the kernel's
page rounding. A retained release uses its original callback even after
the descriptor slot is reused. The PE-only O_CLOEXEC spelling imports the
existing Linux DRM flag value from CiukiOS abi.h; it is never passed to
msvcrt open. Reference: [upstream mmap manual](https://www.kernel.org/doc/man-pages/online/pages/man2/mmap.2.html),
libdrm 2.4.110 xf86drm.c command helpers and radeon_bo_gem.c.

## Round 2 continuation: native DRI2/WGL glue

Supersedes the earlier missing-loader statement above. Private renderer 23
now selects `sdk/mesa/drivers/radeon/kms.c` in the existing classic module.
It calls both original drivers' InitScreen2 and context/drawable entry
points. DRI2 callbacks provide private GEM colour/depth objects; original
libdrm supplies names, imports, tiling, mappings and CS. The upstream blit
vtable supplies copy-swap into the private front and copy into ATI's actual
server back. PRESENT uses the existing copied native DRM transport; ESTALE
asks BUFFERS once and replays the intact frame. Window clipping stays in
ATI's server PRESENT_WINDOW path. The family-7 DRI1 adapter is retained.

Generated views, applied with `patch --fuzz=0` by the recipe (both families
compile the shared common units once):

| Original Mesa 7.11.2 file | Listed patch | Reason |
| --- | --- | --- |
| `radeon/radeon_common_context.c` | `sdk/mesa/drivers/radeon/patches/0001-dri2-no-sarea.patch` | KMS has no SAREA; avoid null member formation. Select FRONT for a single-buffer visual and NULL for an absent depth attachment. |
| `radeon/radeon_fbo.c` | `sdk/mesa/drivers/radeon/patches/0002-single-buffer-resize.patch` | Avoid forming a member pointer through an absent back renderbuffer. |
| `radeon/radeon_common.c` | `sdk/mesa/drivers/radeon/patches/0003-no-depth-renderbuffer.patch` | Defined NULL depth/colour renderbuffer references for a depth-free visual. |
| `swrast_setup/ss_context.c` | `sdk/mesa/patches/0002-swsetup-defined-member-offset.patch` | Standard offsetof in the shared TNL meta-clear path; see CORE-PATCHES.md. |

No pinned source bytes or raster/register algorithms change. Private
attachments follow ATI 6.14.6 `radeon_dri2.c` and `drmmode_get_*_align`
(pre-R600 256-byte tiled pitch, 16-row height, 4 KiB base; macro colour,
macro+micro depth). Refused UNMAP records retain their original callback;
private device close retains the authenticated client and automatically
retries on a later open/close before freeing its callback owner.

Scripted native WGL tests cover fullscreen/window context dispatch, CS,
PRESENT, invalidation and refused cleanup. The i386 build uses the real
CONTROL_REF wire; its execution is a lead gate. The connected six-board
fixture runs classic Mesa through the actual Linux CS checker/CP and ATI
DDX; it is protocol evidence, not an R100/R200 pixel oracle. Read-only
capability contexts, a connected classic raster oracle and a live classic
context across reset/firmware handback still need implementation/evidence.
No hardware-support tier is raised by these tests.

## Round 2 continuation: read-only capability contexts

The private KMS loader now invokes the same original screen/context and
renderbuffer constructors for a capability context, without acquiring any
attachment storage. Only the PCI identity copied by QUERY is answered
locally. GEM_INFO refusal is handled by the original context constructor;
BO/CS/map requests remain refused. The zero-storage framebuffer supports
queries, flush and finish without opening a kernel client. Capability
screens never alias rendering screens or supply their vblank callback.
Tests cover native and WGL capability queries, flush/finish, sharing and
release; the native fixture also keeps both authorities alive together.
No upstream source byte, build selection or generated-view patch changes.

## Round 2 continuation: raw tiling fixture and retained drawable resize

`tests/host/radeon_classic_surface.py` verifies RADEON-SHA256SUMS and selects
the complete original `radeon_span.c` definitions `radeon_ptr_4byte`,
`radeon_ptr_2byte_8x2`, `r200_depth_2byte`, `r200_depth_4byte`, preserving
the original license notice. Only the consumed private types and a bounded
test wrapper are supplied. This view belongs only to the host fixture;
the production driver keeps its existing complete span unit. Independent
golden addresses and source bytes, rather than a canonical linear layout,
now check the classic model's 32-bit colour/texture accesses.

Private `sdk/mesa/drivers/radeon/kms.c` supplies per-drawable dimensions,
staged attachments and resize. After staging and the real BUFFERS query,
the original `radeon_prepare_render`/`radeon_update_renderbuffers` and
`driUpdateFramebufferSize` consume the stamp. No context or raster state is
reimplemented. Refused imports block rendering and retain storage for retry.
Private cm_resize/module dispatch is optional; no public SDK/kernel ABI
changes. Upstream files and the existing generated patches remain unchanged.
See docs/design/mesa-drm-port.md and build/codex/radeonops-report.md for host
evidence, source ranges and the remaining precision/IGP/admission limits.

## Round 2 continuation: 16-bit span address correction

Generated-view `sdk/mesa/drivers/radeon/patches/0004-16bit-span-address.patch`
applies to the complete `radeon/radeon_span.c` and identical
`r200/radeon_span.c`. It corrects two low-X terms which used a four-byte
step for two-byte pixels, dropping/overlapping X bits in both macro colour
branches. It also corrects the R200 Z16 tile-row pitch and bank parity
divisors from 256 to 128 bytes: each encoded tile has 64x16 two-byte pixels.
Those expressions otherwise alias distinct physical pixels. No other
span, format, register or depth algorithm is replaced. Both original files
and hashes remain pristine. The recipe preserves their family directories
in generated paths, retaining the existing R200 namespace and flags.

The host-only helper now selects the same corrected complete definitions.
Independent golden offsets and full-surface byte uniqueness cover both
pixel sizes, four tiling modes, four pitches and both depth families.
The production classic archive is separately tested through original Mesa
glReadPixels on independently seeded macro RGB565 and tiled Z16/Z24/S8
attachments, front and back, in R100 and R200 contexts. These are CPU span
and conversion checks, not a hardware raster precision claim. Raw nm and
the PE composition gate still require unique external driver definitions.
Primary sources and the unavailable-online-manual limitation are recorded
in `docs/design/mesa-drm-port.md`'s 16-bit span audit and the report.

## fx-radeonops continuation: integer fragment and RGB565 connected fixtures

Host-only
`tests/host/radeon_kms_classic_model.c` decodes the retained 7.11.2
`radeon/server/radeon_reg.h` and `r200/r200_reg.h` fragment vocabulary,
including separate R200 alpha/RGB blend registers. The existing complete
span source views provide raw colour/depth/texture addresses; original
Mesa GL entry points and readback remain in the connected module.
Independent packet vectors and connected real GEM/CS/DDX tests are in
`radeon_kms_classic_model_test.c`, `radeon_kms_gallium_ddx_test.c` and
`radeon_kms_worker_test.c`. No register producer or verifier is substituted.
Full ASIC interpolation/rounding, dithering and complete fixed-function
coverage remain unqualified. Exact sources, commands and scope are in
`docs/design/mesa-drm-port.md` and the continuation report.

Generated-view patch `sdk/mesa/drivers/radeon/patches/0005-r100-stencil-fallback.patch`
selects the complete existing swrast path for original R100's documented
unrepresentable GL_DECR and GL_INCR_WRAP operations. The exact source
`radeon_state.c:1259-1286` documents the opcode aliases and partial workaround;
`radeon_screen.c:612-619` sets RADEON_CHIPSET_BROKEN_STENCIL only on original
R100. The correction recomputes the existing RADEON_FALLBACK_STENCIL state
on stencil-operation and enable/framebuffer changes. It adds no stencil
algorithm, feature restriction, register encoding, external symbol or public
header. Both faces are checked, existing BO/span locking is retained, and
valid GPU state or disabling stencil clears this fallback. All original
vendored bytes and hashes remain unchanged. Raw ASIC-quirk vectors and
connected ideal GL endpoint/mask checks are separate oracles; the latter
must pass on R100 too. Primary evidence and the decision precede the change
in `docs/design/mesa-drm-port.md`.


## fx-radeonops: R100 GEM state-space accounting (2026-12-03)

Listed `0006-r100-state-size.patch` adapts generated views of the complete
Mesa 7.11.2 `radeon_state_init.c` and `radeon_swtcl.c`. The original context
checker omits the four-word screen-scissor batch emitted after ctx_emit_cs's
first batch. Count both batches while reserving exactly the first batch's
size in that emitter. R100's pre_emit_state forces ZBS dirty on every
EmitState; SW TCL flush and its VbufPrim each call EmitState. Run that same
pre-emit hook before prediction and account for the repeated ZBS atom using
its original check callback, in both reservation and prediction.

This corrects the underestimation exposed by connected RV100 scissor/depth
boundary draws. It retains the WARN_ONCE check, all original state/command
emitters and the complete SW TCL path. It adds no arbitrary padding, feature
fallback or duplicated implementation. The connected host gate prints the
original output and fails any command-size-underprediction warning. The
recipe selects each file's hunks from the multi-file patch with fuzz=0;
pristine release bytes and hashes remain unchanged. Raw native and PE nm
checks still cover the complete linked library, including included C units.

## R100 GEM texture environment constant

Listed `0007-r100-gem-texture-factor.patch` applies to the complete
`radeon_state_init.c` after patch 0006. The original GEM `tex_emit_cs`
omits `TEX_PP_TFACTOR`, although `radeonTexEnv` updates the atom and the
legacy emitter includes it. Extend the existing contiguous
TXCBLEND/TXABLEND packet by its third word, and increase the exact batch
reservation and all three kernel-mm texture checkers by one. R200's
separate TFACTOR atom and DRI1 emission stay unchanged. No constant is
invented by the host raster reference and no GL expectation is weakened.

The recipe now accepts an ordered tuple of patches for one complete unit;
its input stamp includes all patch bytes, and each patch applies with
`--fuzz=0` to a fresh copy. Original release files and SHA256SUMS stay intact.
See `docs/design/mesa-drm-port.md` and the resume report for connected
constant/combiner and command-size evidence, native/PE compilation and nm.
