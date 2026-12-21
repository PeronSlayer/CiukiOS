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
- `vmalloc`/`vzalloc`/`vmalloc_array`/`vcalloc` return page-aligned memory as
  Linux does (`chrome9_engine.c` aligns its command headers relative to the
  vzalloc'd run staging buffer; an 8-aligned buffer produced misaligned
  headers the model rejected). `kvmalloc` stays `kmalloc`.
- `vsprintf`: `%pa`, `%pap`, `%pad` print the pointed-to address
  (`address_val`), `%*ph[CDN]` the bytes (`hex_string`, at most 64).
- One record line is 512 bytes (was 256, with `dev_printk` bodies cut at
  200): upstream's engine teardown counters are a ~420-character line;
  `dev_printk` now formats into the one buffer (no second frame).
