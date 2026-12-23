# CiukiOS source qualification

## 2026-12-21 — fx-chromeh6

Pin: `rxrbln/via-chrome9` commit
`f27a5925a27d3420b7ffac73e6ec3d6c28ba1543`. `UPSTREAM.json` lists the
immutable URL, Git blob, byte size and SHA-256 of every imported file.
`SHA256SUMS` records the same pristine contents. The complete upstream
`linux/`, `mesa/` and `patches/` trees, and README, are present. No upstream
file is edited. The patches under `patches/` are the author's original
integration patches, not CiukiOS patches; none has been silently applied to
the existing Linux 6.1.100 or Mesa 21.3.9 ports.

The upstream README names Linux 7.2 and Mesa 26.2.2. This source inventory
does **not** make that stack a working CiukiOS driver. Full-module, ownership,
DDX, Gallium screen/context, ring/marker/IRQ and actual-ID runtime qualification
remain required. The source targets VX900 `1106:7122`; no ID is relabeled.

The host qualification helper `tests/host/chrome9_build.py:kernel_view`
generates the **complete** `chrome9_fragment.c` translation unit in
`build/host/chromeh6/view/`, applying exactly two checked replacements:

1. `program = kzalloc_obj(*program);` becomes
   `program = kzalloc(sizeof(*program), GFP_KERNEL);`. Linux 7.2
   [slab.h](https://github.com/torvalds/linux/blob/v7.2/include/linux/slab.h#L1113-L1157)
   defines the omitted flags as GFP_KERNEL and allocates one object of
   the expression's type. The existing Linux 6.1 allocation service has
   precisely the required size/zeroing/failure behavior.
2. `max(width, source->swizzle[component] + 1)` becomes
   `max_t(unsigned int, width, source->swizzle[component] + 1)`. This makes
   the comparison's common type explicit for the older Linux service macro;
   validated swizzle values and the stored result are unchanged.

The complete `chrome9_vertex.c` compiles unchanged. No shader validator,
resource allocation algorithm or device command encoding is replaced.
The shader qualification's Mesa files use the existing core's unchanged
scalar `util/macros.h` and `util/bitscan.h`; this is not a claim that the
new Gallium driver implements the old screen/context/NIR ABI.

The new host fixtures supply allocation, diagnostics, a byte comparison
helper and engine **configuration inputs** to the pure shader compilers.
They provide no MMIO, ring, IRQ, PCI-device or display-owner service. Both
upstream shader selftests run whole; 256 semantic IR/UAPI cases additionally
check constant/sign/swizzle encoding against the original offline encoder.
The oracle separately checks the original kernel's logical c16–31 to native
rows 32–47 relocation, absent from the raw offline template encoder. No
renderer feature is removed or capped to make those tests pass.

Sanitizer compilation uses the repository's existing
`-asan-globals-live-support=0` convention for object collision auditing.
Address/undefined checks remain enabled; the fixture itself leaves leak
detection at its default. The task's sandbox invocation sets
`ASAN_OPTIONS=detect_leaks=0` externally; the lead must rerun without it.
`nm` checks strong external definitions before linking, including both
kernel and Mesa shader units, with no symbol localization hiding duplicates.
The canonical i686 shader objects also receive the no-FPU/SIMD, external
symbol and 4 KiB stack-frame audits. No i386 binary/H1 execution is claimed.

Licensing: upstream retains its per-file copyright and SPDX identifiers.
The kernel driver is GPL-2.0-only; the Gallium driver/tests and both
Chrome9 UAPI copies are MIT. Full license texts already reside
in `third_party/linux-drm-6.1.100/LICENSES/preferred/{GPL-2.0,MIT}` and
`LICENSES/exceptions/Linux-syscall-note` under the same directory (the latter
applies to the existing generic Linux DRM UAPI headers, not Chrome9's MIT
header).

## 2026-12-21 — fx-chromeh6 part 2

Part 2 compiles the **whole** kernel module: the twelve units of the upstream
`linux/drivers/gpu/drm/chrome9/Makefile` (`chrome9_cbu.c` … `chrome9_hdmi.c`,
in its order) on the shared Linux 6.1.100 DRM layer, with the CiukiOS glue
in `src/kernel/drivers/video/unichrome/chrome9/` (recipe `build.py`, overlay
`include/ciuki_chrome9_overlay.h`, `glue.c`, seam `device.c`/`chrome9_port.h`).
The imported files stay byte-identical; `UPSTREAM.json` now also lists six
`docs/research/` notes of the same commit, which the host VX900 model cites
(git blobs checked against the pinned tree). The Gallium driver under `mesa/`
is not part of this part's build (see the report's remaining gaps).

### Changes to upstream code (four patches)

`src/kernel/drivers/video/unichrome/chrome9/patches/`, applied with
`patch --fuzz=0` to copies in `build/external/via-chrome9-f27a5925-ciuki/`.
Each replaces a Linux 7.2 interface with the 6.1.100 one the layer's DRM
core has, with the same behaviour:

- `0001-drv-linux61-driver-fields.patch` (`chrome9_drv.c`): adds
  `.date = "0"` to both `struct drm_driver` instances and drops
  `DRM_FBDEV_SHMEM_DRIVER_OPS`. Linux 6.1.100 `drm_version()` copies
  `driver->date` with `strlen` (`drm_ioctl.c` `drm_copy_field`); 7.2 has
  no field and reports `"0"`, the value given here. Without
  `CONFIG_DRM_FBDEV_EMULATION` 7.2's macro is `.fbdev_probe = NULL`
  (`include/drm/drm_fbdev_shmem.h`); 6.1.100 has no such field, so leaving
  it out is the same driver.
- `0002-engine-linux61-seqno64-fence.patch` (`chrome9_engine.c`): 7.2's
  `dma_fence_init64()` marks a fence's seqno as 64-bit
  (`DMA_FENCE_FLAG_SEQNO64_BIT`); 6.1.100 expresses the same with
  `dma_fence_ops.use_64bit_seqno = true` and `dma_fence_init()`. The fence
  ordering (`__dma_fence_is_later`) is identical.
- `0003-kms-linux61-fb-create.patch` (`chrome9_kms.c`): 7.2's
  `fb_create` receives the format info that `drm_internal_framebuffer_create`
  looked up; 6.1.100's callback has no such parameter, so a wrapper looks it
  up with `drm_get_format_info()` from the same `mode_cmd` and calls the
  unchanged upstream function.
- `0004-hdmi-linux61-mode-valid.patch` (`chrome9_hdmi.c`): 6.1.100's
  `drm_connector_helper_funcs.mode_valid` takes a non-const mode; the
  function only reads it.

### Linux sources added beside the layer

`third_party/linux-chrome9-support/` (pristine; `UPSTREAM.json` and
`SHA256SUMS` there, every git blob checked against the tag): the 6.1.100 GEM
shmem and DMA helpers, `lib/xxhash.c`, `iopoll.h`, `align.h`, `aperture.h`,
`video/vga.h`; from 7.2 `drm_exec.c/.h` (selected by the module's Kconfig;
added in 6.6, compiles unchanged on the 6.1.100 reservation core),
`drm_dumb_buffers.c/.h` for `drm_mode_size_dumb` (its other public entry
points renamed to `ciuki_chrome9_v72_*` by preprocessor definitions so the
6.1.100 core keeps its own), and the headers `drm_fbdev_shmem.h` and
`clients/drm_client_setup.h`. `aperture.h` is the 6.1.100 header with
`CONFIG_APERTURE_HELPERS` off: `aperture_remove_conflicting_pci_devices()`
answers 0 (CiukiOS has no firmware framebuffer driver to remove; the display
owner's lease is the handover). `drm_client_setup_with_fourcc()` is the 7.2
inline for `CONFIG_DRM_CLIENT_SETUP=n` (no fbdev client: CiukiOS has no
fbdev/fbcon; the console is the owner's).

### The overlay and glue (no upstream line changes)

Each item cites the Linux code it follows in the overlay or `glue.c`:

- 7.2 interfaces on 6.1.100: `kzalloc_obj` & co. (slab.h, `size_mul`
  saturation), `drm_gem_is_imported`, `drm_gem_shmem_vmap_locked` /
  `vunmap_locked` (the 6.1.100 helper's own `vmap_lock`, nested inside the
  reservation lock every caller holds), `drm_gem_vmap/vunmap` taking the
  reservation lock around 6.1.100's unlocked core, `kvrealloc` (3-argument
  form), `vmemdup_array_user`, `wait_event_hrtimeout` (rounded **up** to the
  layer's 1 ms jiffies, never shorter), `drm_edid_connector_add_modes`,
  `drm_gem_fb_init_with_funcs` (format info argument), `drm_atomic_commit` →
  `drm_atomic_state` (rename only), `drm_driver_color_mode_format`,
  `vm_flags_set/clear`.
- The PCI function, BARs and legacy VGA through the display owner: the
  module never scans PCI. Configuration reads reach only the GPU and the
  north-bridge functions 00:00.0/2/3; writes only `PCI_COMMAND` bus
  mastering, GPU `B0/B8/B9` and D0F2 `9E` (CBU routing), anything else is
  refused with a record. BAR0/BAR1 are accessor windows: every register
  access goes through the owner's gate (a revoked lease answers all-ones and
  takes the device out of service with `linuxdrm_quarantine_by_owner`); an
  access crossing a window's end is refused. BAR2 is the owner's mapping.
  VGA ports are limited to `0x3b0–0x3df`. `vga_get` answers `-ENODEV` after
  revocation, as `vgaarb.c` does for an unlisted device.
- x86 `clflush_cache_range` reaches the owner (the module flushes what its
  non-snooped GART pages hold; the layer's no-op is for snooping modules).
  `writeq/readq` exist only in the 64-bit host build (`chrome9_cbu.c`
  `CONFIG_64BIT` path), as `lo_hi` pairs inside a register window.
- Uniprocessor answers (`NR_CPUS == 1`): `smp_call_function_single` runs the
  function at once with interrupts excluded (`kernel/up.c`); kernel threads
  (only the gated snoop self-test creates one) run to their end on the
  creator's CPU, the order Linux gives a thread its creator wakes and then
  waits for; `kthread_stop` returns its result. `atomic64_cmpxchg` runs with
  the interrupt callback excluded (no `CMPXCHG8B` assumed).
- Module references (`__module_get`, `try_module_get`, `module_put`) are
  counted: upstream keeps itself loaded while its persistent engine or a
  quarantined engine lives, and the port's destroy then retains the module
  with its pages, as `delete_module` refuses a module in use.
- `remap_pfn_range` / `io_remap_pfn_range`: the layer gives a client a frame
  only from a fault handler during the mapping request, so the frames are
  recorded on the vma and its fault handler inserts them
  (`vmf_insert_pfn_prot`); same frames, same protection.
- Module parameters are settable through the seam as `chrome9.<name>=` would
  set them (`kernel/params.c` parsing; unsigned types refuse a sign, as
  `kstrtouint` does). The host test checks the seam names every
  `module_param_named` of the units (103).
- Recorded refusals of paths CiukiOS does not have: debugfs files (recorded,
  never shown: `chrome9_ppc` is not exposed), PRIME import/export (refused
  by the layer before any driver import; the reachable-only-after-import
  helpers warn once and refuse), sysfs (the `dev_groups` attributes
  `engine_quiesce` and `engine_timeout_segment` reach the owner through
  `chrome9_port_quiesce` / `chrome9_port_timeout_segment`, never a file).

### Shared layer changes this part needed (`src/kernel/drivers/video/linuxdrm`)

- shmem backing files hold pages: `shmem_read_mapping_page`,
  `shmem_truncate_range`, `invalidate_mapping_pages`, the file's release and
  `pagevec_release`/`put_page` follow `mm/shmem.c` for a shmem-helper module
  (TTM modules are unaffected; TTM swap-out to shmem stays refused).
  Since fx-h6land this is the shared `linuxdrm/shmem.c` service;
  `invalidate_mapping_pages` follows v6.1.100 `mm/truncate.c` (clean,
  unreferenced, unmapped pages leave); see
  `third_party/linux-drm-6.1.100/PATCHES.md` § fx-h6land.
- `vmalloc`/`vzalloc`/`vmalloc_array`/`vcalloc` return page-aligned memory as
  Linux does (`chrome9_engine.c` aligns its command headers relative to the
  vzalloc'd run staging buffer; an 8-aligned buffer produced misaligned
  headers the model rejected). `kvmalloc` stays `kmalloc`.
- `vsprintf`: `%pa`, `%pap`, `%pad` print the pointed-to address
  (`address_val`), `%*ph[CDN]` the bytes (`hex_string`, at most 64).
- One record line is 512 bytes (was 256, with `dev_printk` bodies cut at
  200): upstream's engine teardown counters are a ~420-character line;
  `dev_printk` now formats into the one buffer (no second frame).

## 2026-12-21 — fx-chromeh6 part 4

### The kernel module: four more patches

- `0005-engine-cpu-access-object.patch` (`chrome9_engine.c`, applied after
  0002): `chrome9_gem_cpu_access_ioctl` is factored into
  `chrome9_gem_cpu_access_object(drm, obj, args)`, the ioctl's body from the
  object checks on (owner device, not imported, range inside the object; the
  reservation wait of `CHROME9_DEP_TIMEOUT`; the CLFLUSH invalidate after
  device writes), and the ioctl, which keeps its flag validation, the handle
  lookup and the reference drop. No line of the rule changes. The display
  owner's window present (`chrome9_owner.c` `present_window_bo`) reads the
  object the adapter holds, which no handle of the client may name any more,
  through `chrome9_port_cpu_read_object` (`device.c`), i.e. the same rule
  upstream's userspace applies with `GEM_CPU_ACCESS PREPARE_READ`; the
  handle present calls the ioctl itself through `linuxdrm_ioctl`.
- The local (SL) pool mapped on demand (lead decision, Part 4: "map the SL
  pool on demand instead of whole, only the pages the module touches,
  cursor plane first, so cursor_sf=1 works without enlarging the kernel
  vmap region; keep upstream's no-pool path when the mapping fails").
  Upstream `chrome9_sl_init` `ioremap_wc`s the whole pool (BAR2 from 16 MiB
  to the occlusion page, 0x6fee000 bytes on a 128 MiB UMA), which the
  kernel's 64 MiB vmap region cannot hold, so the module ran without a pool
  and `cursor_sf=1` could not initialise. Three patches replace the one
  mapping by per-range mappings at the three places that touch the pool
  from the kernel (`cdev->sl_wc` stays NULL; `chrome9_drv.h` is unchanged):
  - `0006-gem-sl-pool-on-demand.patch` (`chrome9_gem.c`): `chrome9_sl_init`
    maps and unmaps the pool's first page (where the cursor images go,
    `DRM_MM_INSERT_LOW`) to prove the platform maps it on demand, else
    returns `-ENOMEM`, so upstream's "no local frame buffer pool" path
    (`chrome9_engine.c` 7956-7958) is kept; the takedown unmaps nothing;
    `chrome9_gem_create_local` clears a new object through write-combined
    windows of at most 1 MiB (`chrome9_sl_clear`), and a refused window
    fails the create with `-ENOMEM` after `drm_gem_object_put` returns the
    range (`chrome9_local_free`), as its other late failures do.
  - `0007-kms-cursor-sl-on-demand.patch` (`chrome9_kms.c`, after 0003):
    `chrome9_cursor_init` maps each of the two 16 KiB cursor images
    (`CHROME9_CURSOR_BYTES`) on its node and fails like a node allocation
    failure if it cannot; `chrome9_cursor_release` unmaps them (a
    "retaining cursor SL images" release keeps the nodes and their
    mappings, as upstream keeps the nodes).
  - `0008-cbu-sl-on-demand.patch` (`chrome9_cbu.c`): each CBU scratch
    surface maps its node, guards included, at allocation and unmaps it at
    free; `chrome9_cbu_sl` resolves an SL offset through the live surface
    whose node holds it (every access of the ladder is inside one), and the
    ladder no longer requires `sl_wc`.

### The Gallium driver on the CiukiOS Gallium 21.3.9 core (owner decision D1)

The sixteen units of libchrome9 (`mesa/src/gallium/drivers/chrome9/
meson.build`) are compiled into `ciukigl-chrome9.dll` (CG_FAMILY_CHROME9 24,
`sdk/gallium/build.py` `CHROME9_UNITS`, glue `sdk/gallium/chrome9.c`).
`chrome9_swfb.c` is not compiled: upstream builds it only `if
with_any_llvmpipe` (llvmpipe renders fragment programs beyond the hardware
limits); CiukiOS has no llvmpipe, so the driver runs its own
non-llvmpipe path, as upstream's build without llvmpipe does. The driver is
its own winsys: `chrome9_drm.c` is compiled unchanged, with
`sdk/gallium/chrome9/chrome9_platform.h` forced in to bind its `mmap`,
`munmap` and `ioctl` on the DRM descriptor to the module's libdrm
personality (as the other families' winsys units). The upstream unit tests
and smoke programs of the same `meson.build` are not part of the module.

Mesa 26.2.2 names the 21.3.9 core spells differently, with no change of
meaning, are mapped in the forced header `sdk/gallium/chrome9/mesa26.h`,
each with the 26.2.2 source line it restates (the `nir_ssa_def` →
`nir_def` renames, `mesa_prim`, `NIR_PASS` with `_`, the builder and
`nir_shader_*_pass` helpers, `nir_metadata_control_flow`, the texture
source helpers, `UNREACHABLE`, `u_upload_data_ref`, ...). Interfaces whose
21.3.9 shape differs are restated in:

- `chrome9_compat.c`/`.h`: 26.2.2 `u_init_pipe_screen_caps`
  (`u_screen.c:41-197`) and `tgsi_exec_init_shader_caps` on the driver's own
  records; 21.3.9's `get_param`, `get_paramf` and `get_shader_param`
  answered from those records (switches generated from the 21.3.9 enums: a
  cap that is a 26.2.2 record field returns it, renamed caps their 26.2.2
  successor, removed caps the behaviour 26.2.2 hard-codes or the 21.3.9
  default); `create_surface`/`surface_destroy`, which a 21.3.9 context needs
  and 26.2.2 removed (as 21.3.9 softpipe, `sp_texture.c:290-342`); 26.2.2
  `u_default_clear_texture` on 21.3.9 surfaces.
- `chrome9_pipe_caps.h`: 26.2.2 `struct pipe_caps`, `pipe_shader_caps` and
  their enums (`p_defines.h` 642-861), unchanged.
- `chrome9_framebuffer26.h`: 26.2.2 binds colour/depth targets by value
  (`pipe_framebuffer_state` with `pipe_surface` values, `texture == NULL`
  unbound); 21.3.9 by pointer. The driver keeps the 26.2.2 shape as
  `chrome9_framebuffer_state`/`chrome9_surface` (with the bound 21.3.9
  surface beside it) and converts at `set_framebuffer_state`; copy and
  release follow 26.2.2 `u_framebuffer.c:93-139`.
- `chrome9_nir26.c`: 26.2.2 NIR helpers 21.3.9 lacks
  (`nir_cf_node_cf_tree_prev`, `nir_instr_can_speculate`,
  `nir_block_contains_work`, `nir_remove_single_src_phis_block`,
  `nir_rematerialize_deref_in_use_blocks`, `is_only_used_by_fadd`, the
  `fp_class` analysis answered from 21.3.9 `nir_analyze_range`,
  `nir_loop.do_while` in a side table, and `lower_1d` of 26.2.2
  `nir_lower_tex` as `chrome9_nir_lower_tex_1d`).
- `include/util/{blend.h,format/u_formats.h,streaming-load-memcpy.h,
  u_debug_cb.h}`: 26.2.2 header names over their 21.3.9 homes.
- `third_party/mesa-26.2.2-nir/`: the three 26.2.2 NIR passes the driver
  calls that 21.3.9 lacks or has in an older form (`nir_opt_loop`,
  `nir_opt_peephole_select` with its options record, `nir_lower_tex_shadow`
  with per-sampler swizzles), pristine with `UPSTREAM.json`, compiled into
  libchrome9 only under renamed entry points; adapted hunks in
  `sdk/gallium/chrome9/patches/nir26/`.

The ALU floating-point controls: 26.2.2 `nir_alu_instr.fp_math_ctrl`
(`nir.h:1553-1605`) does not exist in 21.3.9, which records only `exact`.
`chrome9_fp_math_ctrl()` (`mesa26.h`) reads what 26.2.2 `glsl_to_nir.cpp`
assigns (exact assignments: `nir_fp_exact | preserve_nan | preserve_inf`,
`:1899-1902`; `fneg fabs flt fge` preserve_inf; `fsat fmin fmax feq fneu` and
the vector equalities preserve_nan and preserve_inf, `:2152-2537`), and
the bits the driver's own passes write on a float operation ride on its
`no_signed_wrap` (preserve_inf) and `no_unsigned_wrap` (preserve_nan) flags,
which 21.3.9 defines only for integer arithmetic and which clone,
serialize and CSE carry.

Same-named interfaces whose meaning differs between the two releases are
restated in `mesa26.h` too, under the 26.2.2 meaning:

- `nir_op_is_vec`: 26.2.2 answers `vec2`..`vec16` only (`nir.h:1357-1368`,
  with `nir_op_is_vec_or_mov` beside it); 21.3.9 also answers `mov`
  (`nir.h:1246-1260`). `chrome9_fs_pack_varyings` chased the second source
  of a `mov` (an ASan heap overflow in `gallium_chrome9_e2e_test.c`, the
  21.3.9 fixed-function texture shader); `mesa26.h` maps both names to the
  26.2.2 answers.
- Varying slots: 21.3.9 `st_nir_fixup_varying_slots` shifts VARn to
  VAR(n+9), TEXn to VARn and PNTC to VAR8 for a driver without
  `PIPE_CAP_TGSI_TEXCOORD`; Mesa 25.0 removed the shift (commit `000679b9`,
  MR 33146), so the driver reads the linker's slots (VAR0 + n and TEX0 + n
  as coordinate set n, `chrome9_fs_is_texcoord`; `chrome9_draw.c` finds
  VARn as GENERIC n). The core patch `sdk/gallium/patches/0008` skips the
  shift for a driver with `finalize_nir`, which 21.3.9 already asserts
  never reaches it (glamor's `source_texture` arrived as VAR9 and its
  fragment program was rejected).
- `nir_def_init`: 26.2.2 initialises the instruction's own def; in 21.3.9
  an ALU, phi, tex, intrinsic or deref def lives in its `nir_dest`, whose
  `is_ssa` only `nir_ssa_dest_init` sets (`nir.c:1608-1639`), and an ALU
  destination's `write_mask` is the creator's. A plain `nir_ssa_def_init`
  left `is_ssa` false, so `nir_instr_insert` took the def for a register
  (`add_reg_def_cb`, `nir.c:1018-1025`) and visited its "indirect" (the
  def's `if_uses` link): heap corruption at the bcsel of every flattened
  `if` (`nir_opt_peephole_select.c` 567), the phi of
  `merge_terminators` (`nir_opt_loop.c` 523) and the split carrier tex
  (`chrome9_fs_split.c` 632). `mesa26.h` `chrome9_def_init` calls
  `nir_ssa_dest_init` for those types and sets the ALU write mask; ASan
  SEGV in `add_use_cb` reproduced by the end-to-end `flow` scenario
  before the fix.
- `_mesa_hash_table_u64_create(mem_ctx)`: 26.2.2 allocates the table on
  `mem_ctx` and frees its 32-bit keys with a ralloc destructor
  (`util/hash_table.c:862-881`), so freeing the context frees it; 21.3.9
  callocs the table and (on 32-bit hosts, the i686 target) every key,
  freed only by `_mesa_hash_table_u64_destroy` (`hash_table.c:767-823`).
  The fragment-program proof memo (`chrome9_context.c` 3766) leaked per
  compiled shader (LeakSanitizer, `flow`); `chrome9_compat.c` ties the
  21.3.9 table to the context with a ralloc destructor.
- `nir_opt_shrink_vectors(shader, bool)`: the second argument is
  `shrink_start` in 26.2.2 and `shrink_image_store` in 21.3.9; `mesa26.h`
  passes `false` (no shader images). The 21.3.9 pass is weaker (no phi,
  tex or vector splitting, `nir_opt_shrink_vectors.c:244-634` of 26.2.2):
  more temporaries, no change of results; recorded in the lane report as
  a decision (port the 26.2.2 pass as a fourth NIR unit).

One hunk is a fix of upstream code rather than an interface restatement:
`chrome9_context.c` 9415, `chrome9_bind_vertex_elements_state` hands
`draw_set_vertex_elements` an empty array instead of `NULL` on an unbind
(`cso_unbind_context`), because the draw function's `memcpy` must not be
given a null source even for zero bytes (C11 7.24.1p2; UBSan
`nonnull-attribute` in the end-to-end teardown). 26.2.2's
`draw_set_vertex_elements` (`draw_context.c:429-443`) has the same
unguarded `memcpy`, so the behaviour is otherwise unchanged.

#### Adapted hunks of the driver (`sdk/gallium/chrome9/patches/driver/`)

Line numbers are the upstream file's (`@@ -N`). Applied with `--fuzz=0`
to copies in `build/external/via-chrome9-f27a5925-ciuki/`.

| 26.2.2 interface | 21.3.9 interface | Hunks |
| --- | --- | --- |
| interfaces 26.2.2 headers declare and 21.3.9's do not | `#include "chrome9_compat.h"` (`chrome9_create_surface`, `chrome9_surface_destroy`, `chrome9_u_default_clear_texture`, installed at 11139) and `#include "tgsi/tgsi_from_mesa.h"` (`tgsi_processor_to_shader_stage`, with which the `enum pipe_shader_type` wrappers below convert to `gl_shader_stage`) (part 6, review r1 finding 5) | `chrome9_context.c` 12 |
| SSA destination as `alu->def`, `intr->def`, `tex->def`, `phi->def` | `alu->dest.dest.ssa`, `intr->dest.ssa`, `tex->dest.ssa`, `phi->dest.ssa` (member path only) | `chrome9_context.c` 2289 2324 2509 2553 2715 3151 3342 3379 3517 3538 3711 4576 4595 4752 5631 6142 6172 6400 6697 6713 6728 6741 6778 6819 6851 6859 6918 6950 7010 9094; `chrome9_fs_split.c` 216 261 629; `chrome9_specialise.c` 50 59 74 95 291 355 386 403 416 491 517 583; `chrome9_tcl.c` 415 1038 1074 1086 1094 1157 1177 1211 1221 1309 1327 1340 1949 1962 1978 2007 2025 2053 2073 2083 2398 2466 2552 2586 2635 2701 2773 2826 2837 |
| `nir_alu_instr.fp_math_ctrl` | `chrome9_fp_math_ctrl()` / `chrome9_set_fp_math_ctrl()` (above) | `chrome9_context.c` 2528 3711 4007 4214 4383 6142 6881 6890 6918 6964 7010 |
| `pipe_screen.get_screen_fd` | `chrome9_screen_fd()` (made non-static, `chrome9_screen.c` 233) | `chrome9_context.c` 208 251 10076 10390 10778 10915; `chrome9_draw.c` 2554 3082 4295 4908 5087; `chrome9_resource.c` 594 685 770 1005 1166 1611 1721 1865; `chrome9_query.c` 49 |
| `pipe_screen.caps` / `shader_caps[]` / `nir_options[]` records | kept in `struct chrome9_screen`; `get_param`, `get_paramf`, `get_shader_param`, `get_compiler_options` answered from them | `chrome9_screen.c` 20 50 562 637 722 747; `chrome9_tcl.c` 3492 (`chrome9_screen_caps()`) |
| framebuffer and surfaces by value | `chrome9_framebuffer_state`, `chrome9_surface`; conversion at `set_framebuffer_state` | `chrome9_context.h` 8 277; `chrome9_context.c` 96 111 275 372 9762 9776 10231 10247 10260 10270 10506 10872; `chrome9_draw.c` 208 1293 1394 4717 4733; `chrome9_blit.c` 304; `chrome9_blit.h` 5 |
| `mesa_shader_stage` in `bind_sampler_states`, `set_sampler_views`, `set_constant_buffer`, `set_inlinable_constants` (FRAGMENT 4) | `enum pipe_shader_type` (FRAGMENT 1): a 21.3.9 wrapper converts with `tgsi_processor_to_shader_stage` and calls the unchanged 26.2.2 body (renamed `*26`); `draw_*` calls take `PIPE_SHADER_VERTEX` (0, the same value) | `chrome9_context.c` 626 648 665 691 9451 9472 9607 9635 9678 10462 10492 10714 10744 11154 |
| `set_sampler_views`, `set_constant_buffer` without ownership transfer | 21.3.9 `take_ownership`: the wrapper drops the reference it was handed after the 26.2.2 body took its own | `chrome9_context.c` 9451 9678 |
| `set_vertex_buffers(pipe, count, buffers)`; `pipe_vertex_element.src_stride` | 21.3.9 slot range, trailing unbind and `take_ownership` (`util_set_vertex_buffers_count`, `draw_set_vertex_buffers`); `pipe_vertex_buffer.stride` | `chrome9_context.c` 9430 10886; `chrome9_tcl.c` 3732 3741 |
| `clear(..., color/stencil masks)` | 21.3.9 `clear` without masks: the wrapper calls the 26.2.2 body with full masks (21.3.9's state tracker clears masked buffers with a quad, `st_cb_clear.c`) | `chrome9_context.c` 10327 |
| `set_stream_output_targets(..., output_prim)` | no `output_prim` | `chrome9_context.c` 10803 |
| `sampler_view_release`, `set_debug_callback`, `resource_release` defaults; `clear_texture` fallback | absent in 21.3.9 (the frontend drops view references itself; no `pipe_context.debug`); the context installs `create_surface`/`surface_destroy`, and `clear_texture` = `chrome9_u_default_clear_texture` because 26.2.2's state tracker falls back to `u_default_clear_texture` when a driver has no hook (`st_cb_texture.c:3793-3797`) while 21.3.9's calls the hook directly (part 6, review r1 finding 16) | `chrome9_context.c` 11113 11139 |
| `pipe_sampler_state.unnormalized_coords` | `normalized_coords` (negated) | `chrome9_context.c` 610; `chrome9_vs_texture.c` 313 |
| `pipe_blit_info.swizzle_enable` | none (a 21.3.9 blit is the identity swizzle) | `chrome9_blit.c` 171 |
| `pipe_blend_state.blend_coherent` | none (no 21.3.9 frontend asks for coherent advanced blending) | `chrome9_draw.c` 975 |
| `pipe_rasterizer_state.point_line_tri_clip` | `point_tri_clip` | `chrome9_tcl.c` 3461 3483 |
| `vbuf_render` callbacks returning `bool` | `boolean` | `chrome9_draw.c` 402 733 |
| `pipe_shader_state.ir.nir` as `nir_shader *` | `void *` (cast) | `chrome9_context.c` 9300 |
| `nir_function_impl.preamble`; `nir_variable.data.per_vertex` | neither exists (always NULL/false in 26.2.2 GL shaders the driver sees) | `chrome9_context.c` 788 816 827 1275 |
| `load_ubo_vec4` BASE index | none: the register is the offset source | `chrome9_context.c` 8054; `chrome9_fs_split.c` 661 |
| `nir_eval_const_opcode(..., &poison, ...)` | no poison argument | `chrome9_context.c` 8122 8132 |
| derivatives as `ddx`/`ddy` intrinsics | `fddx`/`fddy` ALU opcodes (what 21.3.9 `glsl_to_nir` emits) | `chrome9_tex_lower.c` 8 |
| `nir_lower_tex` `.lower_1d` | `chrome9_nir_lower_tex_1d` (26.2.2 `lower_1d`, `chrome9_nir26.c`) | `chrome9_tex_lower.c` 102 |
| `nir_shader_compiler_options` `.io_options`, `.no_integers`, `float_mul_add32`, `has_fcsel_ne` | 21.3.9 `lower_ffma32`/`fuse_ffma32` and `nir_lower_bool_to_float` (fcsel always); `io_options` stops a varying optimizer 21.3.9 does not have; `no_integers` gates a lowering every Chrome9 option set enables, so it always runs. Not the same fusion (part 6, review r1 finding 16): 26.2.2's `has_fmad | fuse` fuses every `fmul`+`fadd` into `fmad`, exact pairs included (`nir_opt_algebraic.py:3800-3815`: `fadd` without `(contract)` for `fmad`), while 21.3.9's `fuse_ffma32` fuses only inexact pairs (`~fadd`, `nir_opt_algebraic.py:2467`), so a `precise`/`invariant` multiply-add stays two instructions (MUL and ADD) where 26.2.2 emits one MAD; the values are the same, the backend's MAD being unfused | `chrome9_screen.c` 442 637; `chrome9_specialise.c` 291; `chrome9_tcl.c` 2950 2980 |
| `nir_opt_vectorize` callback returning a width; `nir_lower_alu_width` | 21.3.9 bool filter (vectorizes up to 4: width 4 = true, width 1 = false); `nir_lower_alu_to_scalar` with the same filter | `chrome9_tcl.c` 394 495 2980 |
| `finalize_nir(screen, nir)` returning `void` | 21.3.9 returns `char *` (an error message; the driver returns NULL) | `chrome9_screen.c` 442 |
| `type_size` callbacks returning `unsigned` | `int` (21.3.9 `nir_lower_io`/`nir_lower_vars_to_explicit_types` callback type) | `chrome9_tcl.c` 186 |

#### Adapted hunks of the 26.2.2 NIR passes (`sdk/gallium/chrome9/patches/nir26/`)

- `nir_lower_tex_shadow.c` 98: `tex->def` → `tex->dest.ssa`.
- `nir_opt_loop.c` 364 489: `nir_loop.do_while` → the side table
  (`chrome9_nir_loop_do_while`/`_set_do_while`); 520 543: `phi->def`; 583:
  `nir_foreach_def` → `nir_foreach_ssa_def`; 462: the initial-break peel
  lowers the exit block's LCSSA phis before the header's defs (26.2.2:
  header phis, header defs, exit phis). 21.3.9 lowers a def to a
  `nir_register` and rewrites every use into a register source, the exit
  phis' sources too (`nir_from_ssa.c` `dest_replace_ssa_with_reg`), which
  `nir_lower_phis_to_regs_block` then reads as SSA defs; 26.2.2 rewrites
  them to `load_reg` values, which stay SSA. The new order is 21.3.9's own
  peel's (`nir_opt_if.c:219-226`: phis, then defs); with the 26.2.2 order
  the end-to-end `flow` scenario (a uniform-bounded loop whose header
  carries a constant loop-carried phi) crashed in `add_use_cb`. The
  registers stay until the pass's end (`nir_lower_regs_to_ssa_impl`), as
  in 21.3.9's `nir_opt_if` (`nir_opt_if.c:1529-1549`): the walk visits a
  loop's body before its peel and not after it, LCSSA keeps the lowered
  defs' uses inside the loop and its exit phis (whose loads are SSA
  `mov`s), and `merge_terminators` reads only the conditions of siblings
  not yet walked. `can_constant_fold` (`nir_opt_loop.c:302-317`) does chase
  through them: it recurses with `nir_scalar_chase_alu_src`, 21.3.9's
  `nir_ssa_scalar_chase_alu_src`, which requires an SSA source
  (`nir.h:2790`), and it has two callers, `should_peel_initial_break` at
  364 (a loop marked `nir_loop_control_unroll`) and at 377 (every loop that
  is not a do-while and whose block after the header's `if` contains work),
  so a loop whose exit condition reads a value an earlier peel of the same
  run left in a register reaches a register source without any unroll
  mark (part 6, review r1 finding 1; the part 4 text said only the first
  caller could). Hunk 306 (part 6) answers false for an ALU source that is
  not SSA, before the recursion: in 26.2.2 the same value is a `load_reg`
  intrinsic, which the function already answers false.
  `chrome9_nir26_test.c` `loop-register_chase` builds that two-loop shape
  and fails with the hunk reverted.
- `nir_opt_peephole_select.c` 93: `nir_instr_type_cmat_call` (absent) →
  `nir_instr_type_parallel_copy` in the same `return false` group, as
  21.3.9's own pass (`nir_opt_peephole_select.c:88`); 113 142 153 195: cases
  for variable modes and intrinsics 21.3.9 does not have are dropped
  (`nir_var_image`, `load_constant_agx`, `load_preamble`, the AMD argument
  loads, `load_pixel_coord`, `load_frag_coord_xy/z/w/w_rcp`,
  `load_sample_pos_or_center`, `ballot_relaxed`, `load_push_data_intel`,
  `load_const_ir3`); 21.3.9's derivatives are ALU opcodes: the limited
  branch gates them on `alu_ok` as 26.2.2 gates the `ddx`/`ddy`
  intrinsics, and hunk 67 (part 6, review r1 finding 9) refuses
  `fddx`/`fddy` and their `_fine`/`_coarse` variants in the flatten-all
  branch (`limit == ~0`, `nir_opt_peephole_select.c:66-100`), which accepts
  only `CAN_REORDER` intrinsics and so refuses 26.2.2's derivative
  intrinsics ("cannot be moved across discards", `nir_intrinsics.py:510-515`);
  `chrome9_nir26_test.c` `select-discard_fddx` fails with the hunk reverted;
  `masked_swizzle_amd`/`quad_swizzle_amd` without 21.3.9's
  absent `FETCH_INACTIVE` index read it as unset (`return false`); 306 447
  472 586: `->def` member paths.

#### Upstream core patches

`third_party/via-chrome9-f27a5925/patches/mesa-*.patch` are ported onto
21.3.9 as `sdk/gallium/patches/0002`–`0007` (draw wide points, zero-wide
line threshold, draw FS texcoord cap, constant sin/cos, lowered clip-plane
constants, depth proxy level zero), and `0008` restates the 26.2.2
varying slots (above); `third_party/mesa-21.3.9/PATCHES.md`
lists each and why `mesa-build`, `mesa-dri-backbuffer`,
`mesa-gallivm-legacy-booleans` and `mesa-ntt-vertex-lod` have no 21.3.9
port (no meson, no DRI frontend, no gallivm, already 21.3.9's behaviour).

## 2026-12-21 — fx-chromeh6 part 5

Lead decision F3: the driver's `nir_opt_shrink_vectors(nir, true)`
(`chrome9_context.c` 8157, `chrome9_fs_split.c` 723, each in a fixpoint loop
with copy propagation and DCE) now runs the Mesa 26.2.2 pass, back-ported
as the fourth 26.2.2 NIR unit. It is vendored pristine as
`third_party/mesa-26.2.2-nir/src/compiler/nir/nir_opt_shrink_vectors.c`
(SHA-256 in that tree's `UPSTREAM.json`), compiled into libchrome9 only,
and renamed to `chrome9_nir_opt_shrink_vectors` (`mesa26.h`), as the other
three units are. This supersedes the Part 4 bullet on
`nir_opt_shrink_vectors`, which mapped the call onto 21.3.9's pass of the
same name with `false`. That mapping is removed. The 21.3.9 pass stays in
the core for the core's own callers.

The two passes differ in meaning, not just strength. 21.3.9's second
argument is `shrink_image_store` (`nir.h:5596`). Its pass also trims
`store_output`, `store_ssbo`, `store_shared`, `store_global` and
`store_scratch` sources by their write mask
(`nir_opt_shrink_vectors.c:211-246`), and it shrinks `load_uniform`
(`:197`). It does not shrink phis, sparse texture or image results, or the
leading components of a load, and it does not split vectors. 26.2.2 does
all of those (`nir_opt_shrink_vectors.c:81-155, 157-189, 191-287, 409-426,
492-582`), leaves stores alone, and drops `load_uniform`: a driver with
`lower_uniforms_to_ubo`, as Chrome9 is, sees only `load_ubo`/`load_ubo_vec4`.

### Adapted hunks (`sdk/gallium/chrome9/patches/nir26/nir_opt_shrink_vectors.c.patch`)

Line numbers are the upstream file's (`@@ -N`). The patch applies with
`--fuzz=0` to the copy in `build/external/mesa-26.2.2-nir-ciuki/`.

| Upstream line | 26.2.2 interface | 21.3.9 interface |
| --- | --- | --- |
| 157 (`shrink_intrinsic_to_non_sparse`), 412 (`opt_shrink_vectors_tex`), 195 (`create_smaller_vec`) and 248 (`opt_shrink_or_split_vector`), 289 (`opt_shrink_vectors_alu`), 492 and 514 (`opt_shrink_vectors_phi`), 371 (`opt_shrink_vectors_intrinsic`) | SSA destination as `instr->def`, `vec->def`, `tex->def`, `alu->def` | `intr->dest.ssa`, `alu->dest.dest.ssa`, `tex->dest.ssa`, `phi->dest.ssa` (member path only) |
| 358 (`opt_shrink_vectors_alu`, after `def->num_components = rounded`) | an ALU instruction has no write mask; a source's channels are its def's components (`nir.h:1711-1715`) | `instr->dest.write_mask = BITFIELD_MASK(rounded)`: 21.3.9 `nir_alu_instr_channel_used` reads the write mask (`nir.h:1467-1474`), and `nir_validate` rejects a mask wider than the destination (`nir_validate.c:349`). Dropping this line makes the translated upstream test `simple` fail validation (negative control in the lane report) |
| 178, 371 (two case lists) | `image_heap_sparse_load`, `load_per_primitive_input`, `load_ssbo_intel`, `load_push_data_intel`, `load_attribute_pan` | absent from 21.3.9 `nir_intrinsics.py`: cases dropped. Every other case keeps 26.2.2's list |

### Interfaces the pass needs, restated in `mesa26.h` and `chrome9_nir26.c`

- `nir_round_up_components` (26.2.2 `nir.h:129-133`) and
  `nir_component_mask` (`:141-146`): absent from 21.3.9.
  `nir_num_components_valid` is the same in both releases, and 21.3.9 has
  vec5.
- `nir_alu_has_trivial_src` (26.2.2 `nir.c:651-668`): 21.3.9's nearest,
  `nir_alu_src_is_trivial_ssa` (`nir.c:426-436`), also requires an SSA
  source without abs/negate modifiers. 26.2.2 has no source modifiers, so
  the function is restated without them.
- `nir_get_io_offset_src` (26.2.2 `nir_lower_io.c:1000-1144`): seventeen
  intrinsics both releases define have an offset source in 26.2.2 but no
  entry in 21.3.9's table (`nir_lower_io.c:2442-2516`):
  - `load_constant`, `load_push_constant`, `load_global_block_intel`,
    `load_shared_block_intel` and `load_shared_ir3` (source 0);
  - `load_ubo_vec4`, `load_buffer_amd`, `load_global_constant_bounded`,
    `load_global_constant_offset`, `load_ssbo_block_intel`,
    `store_global_block_intel`, `store_shared_block_intel` and
    `store_shared_ir3` (source 1);
  - `load_ssbo_ir3`, `store_buffer_amd` and `store_ssbo_block_intel`
    (source 2);
  - `store_ssbo_ir3` (source 3).

  The offset sits at the same source position in both releases. Every
  other intrinsic both releases define has the same entry; this was checked
  against the generated 21.3.9 `nir_intrinsics.h`. The 21.3.9-only
  per-operation atomics keep 21.3.9's answer. Before the change, neither
  the driver nor the other three units called the function.
- `nir_add_io_offset` (26.2.2 `nir_lower_io.c:104-205`, with
  `nir_io_offset_iadd` and `nir_set_io_offset`) is in `chrome9_nir26.c`.
  No 21.3.9 intrinsic has the `OFFSET_SHIFT` index, so the function takes
  26.2.2's shift-0 branch: it adds the difference in bytes and rewrites the
  offset source.
- `util/u_math.h` is now included by `mesa26.h`, for
  `util_next_power_of_two`.

The remaining 26.2.2 names the pass uses are the Part 4 renames, and each
has the same meaning in both releases:
- `nir_def`, `nir_scalar`, `nir_undef_instr`;
- `nir_def_components_read` (21.3.9 `nir.c:1756`);
- `nir_def_instr`, `nir_foreach_use_including_if`, `nir_src_is_if`,
  `nir_src_use_instr`;
- `nir_scalar_equal`, `nir_vec_scalars`;
- `nir_builder_create`, `nir_builder_at`, `nir_progress`,
  `nir_metadata_control_flow`;
- `nir_op_is_vec` (26.2.2 meaning).

### Class audit (same-named interfaces the pass reaches)

- `nir_scalar_resolved` maps to 21.3.9 `nir_ssa_scalar_resolved`
  (`nir.h:2815-2819`), which calls `nir_ssa_scalar_chase_movs`
  (`nir.c:2792-2810`). Unlike 26.2.2 (`nir.c:3152-3168`), the 21.3.9 version
  stops at a `mov` or `vecN` that carries a saturate or abs/negate modifier
  (`nir_alu_instr_is_copy`, `nir.c:2772-2789`). On modifier-free IR the two
  are the same. The IR the pass sees here has no modifiers. In the 21.3.9
  tree only `nir_to_tgsi` creates them (`nir_lower_to_source_mods`,
  `nir_to_tgsi.c:3134`), and it does so on the shader it consumes and frees
  (`:3200`). In the Chrome9 driver, `nir_to_tgsi` is reached only for the
  vertex shader handed to draw (`draw_vs_exec.c:229`), after the driver has
  cloned that shader (`chrome9_context.c` 730-735). The two shrink calls
  run on clones of the fragment shader (`chrome9_context.c` 7714 and 7717,
  `chrome9_fs_split.c` 645). draw only scans the fragment shader
  (`draw_fs.c:54`).
- `nir_alu_instr_src_read_mask` (21.3.9 `nir.h:1477-1487`, 26.2.2
  `nir.c:3265-3275`) gives the same answer once the write mask equals the
  destination's components. The hunk at upstream line 358 keeps that
  invariant on every ALU destination the pass shrinks. New ALU instructions
  come from the builder, which sets the mask.
- `nir_get_io_offset_src`: restated (above). Without the restatement,
  `load_constant`, `load_push_constant` and the other entries would never
  have their leading components trimmed.
- `nir_after_instr_and_phis`, `nir_num_components_valid`,
  `nir_def_components_read` and `nir_src_components_read` are the same in
  both releases. In 21.3.9, if-uses are on their own list, and
  `nir_ssa_def_components_read` visits that list as 26.2.2 does.

### Decisions recorded with this part

- Depth (lead decision 2): a 24-bit depth request gets Z16. This is
  upstream behaviour: `chrome9_is_format_supported` answers
  `PIPE_FORMAT_X8Z24_UNORM` and `PIPE_FORMAT_S8_UINT_Z24_UNORM` only under
  `debug_get_bool_option("CHROME9_EXPERIMENTAL_X8Z24", false)`
  (`mesa/src/gallium/drivers/chrome9/chrome9_resource.c` 366-380, "Enable
  only for guarded validation until the complete Gallium
  FBO/draw/clear/rebind path passes on silicon"). The switch is upstream's,
  and CiukiOS neither sets it nor changes it.
- Cursor (lead decision 3): `cursor_sf=1` with the one-time `cursor_sf=0`
  rebind (Part 4) is accepted for the beta. The tester logs confirm it on
  hardware.

## 2026-12-22 — fx-chromeh6 part 6

The fix round of review r1 (`build/codex/evidence/chromeh6-review-r1.md`)
under the lead decisions of 2026-12-22. Corrections to the part 4 text
are made in place above (findings 1, 5, 9 and 16) and marked "part 6".

### 21.3.9 units compiled again into libchrome9 (`sdk/gallium/chrome9/patches/nir21/`)

Patched copies of vendored 21.3.9 files, materialized in
`build/external/mesa-21.3.9-nir-chrome9` (`build.py` `CHROME9_NIR21`) and
compiled without the forced 26.2.2 headers. The core keeps its own copy of
each for every other caller.

- `nir_opt_if.c` as `chrome9_nir_opt_if` (finding 11, lead decision 4):
  the 21.3.9 implementations of the transforms 26.2.2's `nir_opt_if` keeps
  (safe list, merge, simplification, bcsel of phi, initial-if peel), without
  the loop rewrites 26.2.2 moved to `nir_opt_loop`; 26.2.2's
  `opt_if_phi_src_unused` and its `either_branch` evaluation are not
  back-ported (wording corrected in part 7, review r2 finding 3).
  Upstream `chrome9_tcl.c` 491 calls `nir_opt_if(nir, 0)`, and on 21.3.9
  that pass also rewrites loop terminators and last continues
  (`nir_opt_if.c:774`, `:955`, `:1422-1433`), which 26.2.2 moved to
  `nir_opt_loop` (`nir_opt_loop.c:122`, `:209`). Hunk 1419 drops the
  terminator rewrite and hunk 1430 the last-continue rewrite from the walk;
  hunks 720, 770 and 951 mark the helpers only those rewrites called
  `UNUSED`; hunk 1513 renames the entry point, takes 26.2.2's
  `nir_opt_if_options` and asserts 0 (21.3.9 has neither
  `opt_if_phi_is_condition` nor the 64-bit phi restriction); hunk 27
  declares it. `mesa26.h` defines the options enum and binds the name.
  `chrome9_nir26_test.c` `if-scope` fails with either rewrite back.
- Removed in part 7 (review r2 finding 2; the core compiles the scan, see
  "fx-chromeh6 part 7" below): `src/gallium/auxiliary/nir/nir_to_tgsi_info.c` as
  `chrome9_nir_tgsi_scan_shader` (the sprite scenario of finding 4): hunk
  27 drops the include of `nir_to_tgsi_info.h` (which, without draw LLVM,
  declares `nir_tgsi_scan_shader` an empty inline) and declares the renamed
  function; hunk 408 renames it. The file is vendored for this part from
  the 21.3.9 archive (`third_party/mesa-21.3.9/UPSTREAM.json`, SHA-256
  `ab487d19…`); the core does not compile it.

### The draw module's fragment shader scan

Superseded in part 7 (review r2 finding 2): the scan is in the shared core
(core patch 0009) and the Chrome9 wrapper below is removed; see
"fx-chromeh6 part 7". The part 6 text:

Upstream builds Mesa with LLVM (`README.md` 63-64, `-Dllvm=enabled`), and
both 21.3.9 and 26.2.2 compile `nir_to_tgsi_info.c` only with draw LLVM
(21.3.9 `src/gallium/auxiliary/meson.build:422`). Without it,
`draw_create_fragment_shader` leaves a NIR fragment shader's
`tgsi_shader_info` empty, so the wide point stage generates no sprite
coordinate, and the clip, flat shade and unfilled stages see no inputs.
Upstream's `mesa-draw-fs-texcoord.patch` (here core patch 0004) therefore
has no effect in this build. The driver's calls bind (`mesa26.h`) to
`chrome9_draw_create_fragment_shader` (`chrome9_compat.c`), which calls the
core function and then scans the shader with
`chrome9_nir_tgsi_scan_shader`, with the arguments 0004 gives
(`PIPE_CAP_TGSI_TEXCOORD`: GENERIC n for TEXn). Like upstream's scan, it
runs on the shader the driver received, before the driver lowers it. The
other drivers of the core (i915 also hands draw a NIR shader) keep the
empty scan, as upstream builds without LLVM do. Evidence: the e2e `sprite`
scenario (16 pixels, the texels (2i+1, 2j+1) of an 8x8 texture) fails with
the scan skipped (control `scan-skipped`) and with TEXCOORD names
(`scan-texcoord`, upstream `draw_fs.c` before the patch).

### Restated interfaces corrected (`mesa26.h`, `chrome9_nir26.c`)

- Finding 7: `nir_src_get_block` answers a phi source with its
  predecessor block (26.2.2 `nir.c:1654-1662`); test `deref-phi_src`.
- Finding 8: `nir_alu_has_trivial_src` answers false for a register
  source (21.3.9 sources may be registers, 26.2.2's are always SSA)
  without reading it as SSA; test `restated-helpers`, which fails under
  AddressSanitizer with the check removed (control `f8-register-source`).
- Finding 10: `nir_shader_clone` in libchrome9 binds to
  `chrome9_nir_shader_clone`, which calls the core clone and copies the
  do-while marks (the side table that stands for `nir_loop.do_while`) onto
  the clone's loops, as 26.2.2 `clone_loop` (`nir_clone.c:619`) copies the
  field; test `clone-do_while`. Constraint: a clone made inside the core
  (not through `mesa26.h`) does not copy the marks. In this pipeline the
  core never clones a shader the driver has peeled: the state tracker
  hands each variant its own shader (the first takes the program's, later
  ones deserialize the copy serialized before any driver pass,
  `st_program.c:700-716`), and every clone the driver makes
  (`chrome9_context.c` 748, 7727, 8689, 8786, 8930, 9205, 9287) goes
  through the wrapper.
- Finding 13: `chrome9_alu_is_float` classifies an operation as float
  when its result or any source is float (it read only the first source).
  21.3.9's `nir_opt_algebraic` and constant folding honour only `exact` of
  the 26.2.2 float controls the driver sets
  (`chrome9_fp_math_ctrl`/`chrome9_set_fp_math_ctrl`); the other bits are
  read by the driver's own passes alone. No 21.3.9 opcode has a
  non-float result and first source but a later float source
  (`nir_opcodes.py`), so the two definitions agree on the whole 21.3.9
  table and no case can tell them apart; the change keeps the
  classification right for any such opcode.
- Finding 14: the four 26.2.2 functions `chrome9_nir26.c` defines are
  exported as `chrome9_nir_block_contains_work`,
  `chrome9_nir_cf_node_cf_tree_prev`,
  `chrome9_nir_remove_single_src_phis_block` and `chrome9_nir_add_io_offset`,
  bound to the upstream names in `mesa26.h`. `test_chrome9_nir26.py`
  checks that no libchrome9 object defines or references the bare names.
- Finding 15: `nir_foreach_function_impl` is a single `for`, so a
  `break` in its body leaves the walk, as in 26.2.2; test
  `restated-helpers` (control `f15-single-loop`, the nested `for` back).

### Core patches 0002–0007 in this build

The e2e scenarios and their controls (`test_gallium_chrome9_e2e.py
--controls`, `test_gallium_core.py --control-0007`) give:

- 0002: `point` fails with the snap hunk reverted, and `point` and
  `sprite` fail with the 1/8-pixel bias back.
- 0003: `line` fails with the validate hunk reverted.
- 0004 (corrected in part 7): live for every driver since core patch 0009
  compiles the scan; `sprite` fails with its call reverted in `draw_fs.c`
  (control `scan-texcoord`).
- 0005 (corrected in part 7, review r2 finding 1): reachable through GLSL
  when `nir_opt_if`'s condition-use evaluation and `dead_cf` leave a
  constant argument before the first `nir_opt_algebraic`; covered by
  `sincos-glsl` and control `0005-sincos`. Keep 0005. (An ARB program's
  constants are folded before its NIR optimisations,
  `st_program.c:389-390`, so the ARB `sincos` scenario does not reach the
  rules.)
- 0006: `clip` stops with the hunk reverted, at an AddressSanitizer
  heap-use-after-free: the lowered vertex shader reads the constant storage
  that `lower_ucp` reallocated while adding the plane parameters
  (`st_program.c:742`, `prog_parameter.c:227`).
- 0007: Chrome9 only (lead decision 5; `third_party/mesa-21.3.9/PATCHES.md`).
  In this build the driver refuses every depth texture without a depth
  binding before the level-0 branch is reached: it accepts Z16 with
  `bindings` 0 only with its llvmpipe fallback
  (`chrome9_resource.c` 386-389, `chrome9_sw_enabled()`), and Z24 only under
  `CHROME9_EXPERIMENTAL_X8Z24`. The `proxy` scenario records the answers
  (depth proxies 0, a colour proxy 64), and the real
  `glTexImage2D(GL_DEPTH_COMPONENT16)` fails with GL_OUT_OF_MEMORY.

## 2026-12-22 — fx-chromeh6 part 7

The fix round of review r2 (`build/codex/evidence/chromeh6-review-r2.md`)
under the lead decisions of 2026-12-22 06:09. Corrections to the part 6
text are made in place above and marked "part 7".

### The draw module's fragment shader scan moves into the shared core

Finding 2: i915 hands the draw module its NIR fragment shader too
(`i915_state.c:546`) and had the same empty scan, so its point sprites got
no generated coordinate. Following the owner's rule for common-layer
defects, the fix is in the core, audited across every family: core patch
0009 (`sdk/gallium/patches/0009-gallium-nir-tgsi-scan-without-draw-llvm.patch`,
`third_party/mesa-21.3.9/PATCHES.md`) declares `nir_tgsi_scan_shader` for
every build and `sdk/gallium/derive_manifest.py` `DEVIATIONS` compiles
`nir_to_tgsi_info.c` into libgallium (upstream compiles it only under
`draw_with_llvm`). In the same change the Chrome9-only copy goes, so the
shader is scanned once:

- `chrome9_draw_create_fragment_shader` (`chrome9_compat.c`), its
  declarations and the `draw_create_fragment_shader` binding in
  `mesa26.h` are removed; `chrome9_context.c:9267` calls the core
  function, whose scan now runs, with core patch 0004's argument.
- `sdk/gallium/chrome9/patches/nir21/nir_to_tgsi_info.c.patch` and its
  `build.py` `CHROME9_NIR21` entry are removed; `nir_opt_if.c` is the only
  21.3.9 unit compiled again into libchrome9.
- `test_chrome9_nir26.py` checks that no libchrome9 object defines or
  references the removed names or `nir_tgsi_scan_shader`, and that
  `chrome9_context.c` references `draw_create_fragment_shader` directly.
- Controls (`test_gallium_chrome9_e2e.py --controls`): `scan-skipped`
  wraps the core `nir_tgsi_scan_shader` with a hook that does nothing (the
  empty scan of upstream's build without LLVM) and `scan-texcoord`
  compiles `draw_fs.c` with 0004's call reverted; both fail `sprite`. The
  i915 tier has the same proof: `gallium_i915_test.c` `sprite` failed
  before and passes, and `test_gallium_i915.py --control-0009` fails it
  with `draw_fs.c` on the vendored empty scan.

### Core patch 0005 is reachable (finding 1)

The e2e scenario `sincos-glsl` draws
`uniform float u; ... if (b) a = sin(b ? 0.5 : 0.75);` with `u = 1.0` and
requires a constant lane bit-equal to `sinf(0.5)` and every pixel within 1
of `sin(0.5)`. Control `0005-sincos` (the generator run on the reverted
rules) now targets it and fails at that check; its `'pass'` expectation is
removed.

### The varying packer has a test (finding 5)

The e2e scenario `pack` samples an 8x8 texture at `vec2(a.x, b.x)`, where
`a` and `b` are two `vec2` varyings (the linker's varying packing is off
for a driver with at most 8 texture indirections and no transform
feedback, 21.3.9 `st_extensions.c:1534-1541`; Chrome9 reports 1,
`chrome9_screen.c:557`, and no stream output buffer), so each takes its own
varying and the coordinate straddles both). Upstream
`chrome9_fs_pack_varyings` (`chrome9_context.c:9038-9250`) regroups the two
lanes from lane X of one empty varying: the decoded program is a TEX of
`VARYING n .xy` as its first instruction, moved to the colour, and every
pixel is the texel, exactly. Control `pack-off` (`CHROME9_PACK_VARYINGS=0`)
fails at the shape check (the unpacked program builds the coordinate with
two MOVs). `flow-pack` is retired: the flow shader has no straddling
operand.

### Wording (findings 3 and 4)

The `nir_opt_if` scope is restated in the patch header, its added comment,
`chrome9_nir26_test.c` and the part 6 text above; the controls docstring of
`test_gallium_chrome9_e2e.py` now says that an inert control records a
hunk or pass that leaves its scenario's result unchanged, and fails as
soon as it changes that result. `flow-peel` is the one inert control left.
