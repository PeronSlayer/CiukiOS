# Changes to the upstream Linux v6.1.100 files

Every file in this directory is byte-identical to the file of the same path
in `linux-6.1.100.tar.xz` (SHA256SUMS; tests/host/test_i915_port.py checks
every hash on each run). The six listed changes to upstream code
are patches applied exactly (`patch --fuzz=0`) to copies in
`build/external/linux-i915-6.1.100-ciuki` by the recipe
(`src/kernel/drivers/video/intel2d/i915/build.py`, `PATCHES`), as fx-svga's
vmwgfx recipe does; the vendored bytes stay unchanged.

## Patches

fx-intelops Round 3 compiles complete Linux 6.1.100
`gem/i915_gem_shmem.c` and `gem/i915_gemfs.c` (plus its header), replacing
`region.c` and the extracted shmem release/predicate substitutes. Their
pristine bytes and MIT notices remain intact; SHA256SUMS/UPSTREAM.json
record them. Source: gregkh/linux tag v6.1.100, verified through its GitHub
contents endpoint. Shared platform shmem supplies resident, budgeted cached
pages, dirty/accessed state, write operations, file/page references and
truncation; PFN lookup covers pagecache allocations as well as direct
module allocations. SG walkers resolve PFNs across separately allocated
descriptors. The hugepage mount branch is unused on these generations
without an IOMMU; unavailable mount calls fail. Legacy implicit user-VMA
transport remains unavailable (-ENODEV); explicit mmap offsets retain the
original fault/revocation path. The whole upstream reset/display sequence
is preserved, including CPU-console fallback on a failed gen3 reset.

- `0005-shmem-release-partial-first-segment.patch`: in
  `shmem_sg_alloc_table`'s error path, test `st->nents`, not whether `sg`
  advanced beyond its first entry. OOM can occur after pinning pages into
  that first contiguous segment. The original branch loses those pins;
  release every populated segment with the existing upstream helper.
  Reproduced by the host `shmem-failure` case before the correction.
- `0006-phys-free-sg-on-page-read-error.patch`: in
  `i915_gem_object_get_pages_phys`, release the allocated SG table before
  freeing its descriptor when a backing-page read fails during copy-in.
  The existing coherent allocation unwind stays unchanged. Cursor models
  refuse a replacement after one cache page and verify the old cursor
  stays active, then verify complete cleanup and retry.

Both patches change error ownership only, applied to build copies with
`--fuzz=0`; no drawing, conversion, register or reset algorithm is replaced.
No new included-C source is selected; target/combined nm audits still
check that no external definition duplicates the shared Linux DRM library.

fx-intelops Round 2 continuation changes platform glue only: the native
diagnostic uses the kernel string/export boundary; scalar buffer access
proves live RAM membership without probing ROM through `virt_to_page`;
teardown refuses a display whose upstream interrupt service remains
disabled after a failed gen3 reset. The original reset/display algorithms
are unchanged. Owner tests cover native diagnostics, framebuffer lifetime,
gen2 wedging, successful gen3 reset and failed-reset retention. Overlay
tests cover all ten retained gen2/gen3 display IDs and packed/planar input.

- `src/kernel/drivers/video/intel2d/i915/patches/0004-overlay-source-offset-overflow.patch`
  (`display/intel_overlay.c`, `check_overlay_src`, fx-intelops Round 2):
  promote the Y/U/V source offsets to u64 before adding the bounded plane
  size. A source at 0xffffc000 plus 64 rows of 256 bytes wraps to zero in
  the original u32 addition, passing the object's extent check. The original
  format, size, stride, scale, filter and command paths are unchanged. The
  native primary/master ioctl is now wired to this whole upstream unit;
  malformed extents must not escape its BO. Host overlay tests cover packed
  Y and both planar chroma offsets, rejecting them before another flip.

- `src/kernel/drivers/video/intel2d/i915/patches/0001-intel-gtt-scratch-page-teardown-once.patch`
  (`drivers/char/agp/intel-gtt.c`, `intel_gtt_teardown_scratch_page`):
  returns when no scratch page is held and clears `intel_private.scratch_page`
  after freeing it. Reason: `intel_private` is the module's static state and
  outlives a probe; `intel_gmch_remove` frees the scratch page but leaves the
  pointer, so a later probe whose `intel_gtt_setup_scratch_page` fails tears
  the freed page down again through `intel_gtt_cleanup` (and a first probe
  whose allocation fails tears down a NULL page). Linux reaches this only on
  an i915 rebind with a failed page allocation; CiukiOS binds and unbinds the
  module at every 3D hand-over, so the path is an ordinary one there. Host
  evidence: the `faults` scenario of tests/host/test_i915_port.py (a layer out
  of pages while the GT comes up, after earlier ports in the same process).
- `src/kernel/drivers/video/intel2d/i915/patches/0002-i830-enable-pipe-before-crtc-init.patch`
  (`drivers/gpu/drm/i915/display/intel_display.c`, `i830_enable_pipe`, round
  11): when no CRTC names the pipe yet, the final wait for a moving scan line
  is made on the pipe itself (`pipe_scanline_is_moving(dev_priv, pipe)`, the
  same 100 ms bound and message) instead of
  `intel_wait_for_pipe_scanline_moving(crtc)`. Reason: on the 830M
  `intel_power_domains_init_hw` (called by `intel_modeset_init_noirq`, 8689,
  before `intel_mode_config_init`, 8700, and long before `intel_crtc_init`)
  takes the INIT power domain, which enables the "pipes" power well
  (`intel_display_power_well.c` 1032-1039); for each pipe the firmware left
  disabled that calls `i830_enable_pipe`, whose
  `intel_crtc_for_pipe` finds no CRTC and whose
  `wait_for_pipe_scanline_moving` (401-411) then reads `crtc->base.dev` and
  `crtc->pipe` through NULL. Linux reaches it on an 830M whose firmware
  enabled only one pipe; in CiukiOS it would be a kernel fault at the bind.
  The glue (`display.c ciuki_i915_display_noirq`) also makes the mode
  configuration's CRTC list an empty list before that call (upstream walks
  the device's zeroed memory there). Host evidence: the `display-gen2`
  scenario of tests/host/test_i915_port.py on the 830M (pipe B off at the
  bind, both pipes running afterwards). To be dropped if a later upstream
  release fixes the order; a decision for the lead (fx-i915 report, round 11).

## Outside these files (round 4: a whole module of the shared Linux DRM layer)

The port adapts Linux to CiukiOS only outside these files. Since round 4 the
DRM core (`drm_drv.c`, `drm_file.c`, `drm_ioctl.c`, `drm_gem.c`,
`drm_managed.c`, `drm_vma_manager.c`, `drm_mm.c`), dma-fence/dma-resv,
`lib/rbtree.c`, idr/xarray, memory, pages, waits, timers, work items, RCU and
user copies are the shared layer's (`src/kernel/drivers/video/linuxdrm`,
fx-gpuplat; its import `third_party/linux-drm-6.1.100`). `lib/rbtree.c` and
`drivers/gpu/drm/drm_mm.c` stay vendored here byte-identical to the layer's
copies (the test checks it) but are compiled once, by the layer.

- `src/kernel/drivers/video/intel2d/i915/include/ciuki_i915_overlay.h`
  ("linuxdrm module overlay"): forced first into every unit; includes the
  layer's `ciuki_linuxdrm.h` and adds only what the layer does not provide:
  the PCI functions of the lease and their configuration reads (writes
  refused except the two gen3 writes of lead decisions 5 and 8), the MMIO
  gate (`readl`/`writel` through the owner's lease), the CPU cache operations
  of non-snooping gen2/gen3 GPUs, the module's page record (`pfn_to_page`),
  hrtimers over the layer's timers, tasklets run at once, address-hashed wait
  queues, `cmpxchg64` without a libatomic call on i686, Kconfig defaults, and
  small Linux helpers (hash tables, EWMA, `sign_extend*`, ...).
  Differences from Linux are stated next to each item. Round 6 (fx-gpuplat
  round 6 merged): the PCI vocabulary (`struct resource`, `IORESOURCE_*`,
  `resource_size`, `struct pci_bus`, `struct pci_dev`, `struct device_driver`,
  `to_pci_dev`, `pci_resource_*`), `struct attribute`/`device_attribute`,
  `memchr_inv`, `lock_release` and `struct sync_file` with
  `sync_file_create`/`sync_file_get_fence` are the layer's, as are
  `lib/list_sort.c` and `lib/llist.c` (compiled by the layer unchanged); the
  overlay defines none of them. The family's `include/linux/sync_file.h`
  keeps only upstream's include list (`include/linux/sync_file.h` 15-21).
- `src/kernel/drivers/video/intel2d/i915/glue.c`: the overlay's
  implementations and the module parameters at their `i915_params.c`
  defaults (round 6: `llist_add_batch`, `list_sort` and `memchr_inv` are the
  layer's). The ioremap cookies and the gen3 flush page intel-gtt configured
  live as long as intel-gtt's own static state.
- `src/kernel/drivers/video/intel2d/i915/device.c`: the seam
  (`i915_port.h`), `struct drm_driver` (`i915_driver.c` 1812-1938 minus KMS,
  syncobj, PRIME, dumb buffers, mmap and the ioctls of units not compiled:
  NULL entries, which `drm_ioctl` answers `-EINVAL`; later rounds restored
  them: KMS, dumb buffers and mmap in rounds 8 and 11, the overlay ioctls in
  fx-intelops round 2 of 2026-12-03, REG_READ, PERF and QUERY in fx-intelops
  round 2 of 2026-12-19, so no entry is NULL any more), the
  `struct linuxdrm_module` and its probe/remove glue around `linuxdrm_bind`.
  Round 7's `i915_port_gtt_copy` (a software fence emulation behind the
  private GTT_COPY request) is gone in round 8: clients map objects through
  the GTT mmap path below. Round 8: `i915_port_present_gtt` (the platform's
  PRESENT) reads the client's colour object through the GTT with its fence
  register, in `vm_fault_gtt`'s order (gem/i915_gem_mman.c 316-394: ww lock,
  pages, `intel_gt_reset_trylock`, `i915_gem_object_ggtt_pin_ww(PIN_MAPPABLE)`,
  `i915_vma_pin_fence`) after the object's wait and
  `i915_gem_object_set_to_gtt_domain`, through the owner's write-combined
  view of the window (`i915_port_io.aperture_map`; contract 19.4). The
  `struct drm_driver` now has upstream's `.mmap = i915_gem_mmap` and the
  GEM_MMAP, MMAP_OFFSET (= MMAP_GTT) and USERPTR ioctls (i915_driver.c
  1812-1885); the owner record lends the window as `vram_first/vram_bytes`
  (the layer maps the GTT fault's aperture frames only there).
- `src/kernel/drivers/video/intel2d/i915/{probe,region,verifier,selftest}.c`:
  the probe/teardown order on the display owner's lease (`i915_driver_probe`'s
  GEM/GT subset with `devm_drm_dev_alloc`, the polled interrupt handler), the
  window-backed system region (pages from the layer as
  `i915_gem_internal.c` takes them), the CiukiOS batch verifier, the hardware
  probe — each naming the upstream function and lines it follows. Round 7:
  the verifier admits tiled maps and 3D buffers with whole tile rows (fenced
  addressing still refused); the gen2 prologue turns the depth and stencil
  tests and writes off (contract 18.5).
- `src/kernel/drivers/video/intel2d/i915/excluded.c`: the functions of units
  not compiled, classified ABSENT (the upstream gen2/gen3 no-op), REFUSED
  (uAPI features CiukiOS does not offer) or EXCLUDED (paths gen2/gen3 never
  take: a port fault). The shrink/purge list bookkeeping of
  `gem/i915_gem_shrinker.c` 475-588 is reproduced there (no shrinker is
  registered; round 2 review).
- Retired in round 4: `port.c` (the Linux services), `drm.c` (the DRM core
  subset), `include/ciuki_i915_linux.h` and its one-line `linux/`, `asm/`,
  `trace/`, `uapi/` headers, and `intel2d/i915_drm.c` (the owner's private
  DRM driver id 15): clients reach the module through the layer's CiukiOS
  adapter (`linuxdrm/adapter.c`, `linuxdrm_ciuki_driver`).

## Round 8 (2026-11-25): the GTT mmap path and USERPTR, no new patch

Three upstream units join the module unchanged (SHA256SUMS, `UPSTREAM.json`
`compiled_units`), with the one header they need: `gem/i915_gem_mman.c` (mmap
offsets, `i915_gem_mmap`, the GTT and CPU fault handlers, the anonymous mmap
file), `i915_mm.c` and `i915_mm.h` (`remap_io_mapping`, `remap_io_sg`), and
`gem/i915_gem_userptr.c` (with `CONFIG_MMU_NOTIFIER`). Changes outside the
files:

- `include/ciuki_i915_overlay.h`: `CONFIG_MMU_NOTIFIER`; `vm_mmap`,
  `find_vma`, `mmap_write_lock_killable` for `i915_gem_mmap_ioctl`'s legacy CPU
  mmap, which no object of the port reaches (no shmem file: the ioctl answers
  -ENXIO at 86-92 first; `vm_mmap` would fail -ENODEV); `PROT_READ/WRITE`,
  `MAP_SHARED`; `sg_alloc_table_from_pages_segment` (glue.c: lib/scatterlist.c
  565-581 over 442-535, unchained tables). `include/linux/mmu_context.h`,
  `include/linux/mempolicy.h`: one-line headers onto the overlay.
- `glue.c`: `ciuki_i915_pfn_lookup` also finds a USERPTR object's pinned user
  pages (the layer's `ldrm_user_pfn_to_page`).
- `excluded.c`: the stand-ins of `i915_gem_mman.c` (`*_release_mmap_*`,
  `i915_gem_mmap_gtt_version`) and `i915_gem_init_userptr` removed (the units
  are compiled); `intel_runtime_pm_init_early` and
  `intel_runtime_pm_driver_release` as upstream's for a device without runtime
  PM (intel_runtime_pm.c 629-660; the GTT fault handler extends the userfault
  wakeref, 416-418); `__i915_gem_object_release_shmem` as upstream's
  (gem/i915_gem_shmem.c 353-381; USERPTR's put_pages calls it).
- `probe.c`: `intel_runtime_pm_init_early` where `i915_driver_early_probe`
  calls it (i915_driver.c 359); at teardown, after the GGTT's release,
  `enable_rpm_wakeref_asserts` and `intel_runtime_pm_driver_release`
  (i915_driver.c 1023-1025, 1140).
- Shared layer (`src/kernel/drivers/video/linuxdrm`, listed for fx-gpuplat):
  refcounted anonymous files (`anon_inode_getfile`, `get_file`,
  `get_file_rcu`, `fput` releasing at the last reference, `vma_set_file` with
  Linux's reference swap; `struct file.kind_ciuki` appended), the vma's
  reference of its file (mmap_region 2732, remove_vma) and the address space
  of the file the driver's mmap set (`linuxdrm_map`), page-table entries of a
  client mapping (`pte_t`, `pfn_pte`, `pte_mkspecial`, `set_pte_at`,
  `apply_to_page_range` feeding the mapping collector), user memory
  (`struct mm_struct` per process, interval notifiers, `pin_user_pages_fast`/
  `unpin_user_pages` over the optional platform hooks `user_pin`/`user_unpin`/
  `user_plain`, `linuxdrm_user_invalidate`, a one-vma `VMA_ITERATOR`,
  `task_struct.flags`, `trylock_page`/`unlock_page`); contract 19.

## Round 9 (2026-11-25): stolen memory, the blitter present, user memory and PAT, no new patch

No upstream byte changed. `gem/i915_gem_stolen.c` (SHA-256
`2495276a0f6a5d444e944090f26f0b77cd2da613202aa878d2b2c221fd0d85b6`, from the
same archive) is compiled unchanged; `SHA256SUMS`/`UPSTREAM.json` list it.
Platform code around the module (contract section 20):

- `region.c`: the round-1 stand-ins of the stolen region
  (`i915_gem_stolen_smem_setup`, an empty region; `i915_gem_object_create_stolen`,
  `i915_gem_object_is_stolen`) removed: `i915_gem_stolen.c`'s.
- `excluded.c`: `i915_gem_stolen_lmem_setup` removed (the unit's own);
  `intel_gt_mcr_read_any` refused (only its gen12 local-memory path calls it).
- `glue.c`: `intel_graphics_stolen_res` (arch/x86/kernel/early-quirks.c's
  resource) is the stolen range the display owner lends from the base it
  decoded with early-quirks' rule, set before each probe (`present.c`
  `ciuki_i915_stolen_resource`); this round the pages its scanout occupies.
- `include/ciuki_i915_overlay.h`: `devm_request_mem_region` succeeds (the
  range is the owner's lease, checked not to be PMM memory); the
  `pat_enabled()` stand-in (always false) removed: the layer's.
- `present.c` (new glue): the initial plane object as
  `display/intel_plane_initial.c` `initial_plane_vma` makes it (the firmware
  scanout, a stolen object at the plane's base, taken over in the probe
  before GEM init as `intel_modeset_init_nogem` does), without the fixed GGTT
  pin (the GGTT outside the window stays the owner's) and without the fbcon
  size rule; the present client (a DRM file of the module) and the X server's
  copy (xf86-video-intel 2.21.15 `I830DRI2CopyRegion` + `intel_uxa_copy`)
  through the module's execbuffer.
- `verifier.c`: the present client's scan-line wait (two
  `MI_LOAD_SCAN_LINES_INCL` of the scanout's pipe inside its lines, then
  `MI_WAIT_FOR_EVENT` on that pipe's scan-line window) admitted for that file
  only; every client batch keeps the refusal.
- `probe.c`: the takeover after the memory regions and before GEM init; its
  release first in the teardown. `device.c`: the stolen resource before the
  bind, the present client after it, closed before the unbind.
- Shared layer (listed for fx-gpuplat): the optional platform hook
  `pat_enabled` and `linuxdrm_pat_enabled()` behind every module's
  `pat_enabled()` (`ciuki_linuxdrm.h`); a WC/UC view of a write-back RAM page
  (vmap with `pgprot_writecombine`, a WC client mapping) changes the page
  run's type first (`set_caching`, as `set_pages_array_wc/uc`), so every
  alias keeps one type; `linuxdrm_user_release` (exit_mmap's
  `mmu_notifier_release`, the task `PF_EXITING`) and the lock-free
  `linuxdrm_user_watched`; statistics `caching_converted_ciuki`,
  `user_releases_ciuki`, `user_invalidations_ciuki`. Kernel platform
  (`linuxdrm/kernel.c`): `user_pin`/`user_unpin`/`user_plain` over the memory
  core's long-lived pins (`proc/uaddr.c` `ua_user_pin`), the core's change
  notifier forwarded under the DRM reservation, `pat_enabled` from
  `core/mtrr.c`.

## Round 10 (2026-11-25): the whole stolen range and the fixed plane address, no new patch

No upstream file changed; no new upstream file. Platform glue only
(`f7-family-intel-gen2-gen3.md` section 21):

- `glue.c`: the aperture io_mapping resolves a range of stolen frames (the
  module's `i915->dsm`) to the owner's write-combined aperture view
  (`io.aperture_map`), kept until `io_mapping_unmap` (a stolen ring:
  `intel_ring_pin` -> `i915_vma_pin_iomap`); the GTT gate admits the scanout
  lease's entries with their leased values only.
- `probe.c`: the scanout lease recorded with its values; the initial plane
  object pinned before the balloon (as Linux pins it before `init_ggtt`); the
  balloon leaves the window and the lease (with one colour guard page on each
  side) free, up to three nodes; a clear of the lease writes the leased
  values back; the GGTT cleanup and the teardown put the lease back and check
  it; leftover aperture views released at teardown.
- `present.c`: the takeover checks the 1:1 mapping against `i915->dsm.start`
  and pins the object with `initial_plane_vma`'s flags (`PIN_GLOBAL |
  PIN_OFFSET_FIXED | base | PIN_MAPPABLE`); the release unpins it first.
- `intel2d/i915_platform.c`: the whole decoded stolen range lent; the
  scanout's entries leased (valid, contiguous), the owner's PTE bound admits
  their leased values, the take-back requires them intact.
- `scripts/build_kernel.py`: `intel2d_i915_pte_count` among the platform's
  kernel imports.

## Round 11 (2026-11-26): the display units (port plan P4a), upstream's fbdev console, one patch, one build-level rename

Contract: `f7-family-intel-gen2-gen3.md` section 22. 149 files added from the
same archive (UPSTREAM.json `fetched`; 438 in all); 50 more units compiled
unchanged (`build.py DISPLAY`, `FBDEV` and `drm_fb_helper.c` in
`UPSTREAM_OTHER`; 112 upstream units in all), one of them from a patched
copy.

- **Patch** `0002-i830-enable-pipe-before-crtc-init.patch` (listed under
  "Patches" above): `display/intel_display.c i830_enable_pipe` waits on the
  pipe when no CRTC exists yet.
- **Build-level rename** (`build.py UNIT_RENAMES`, the unit
  `gt/intel_reset.c` only): its two references
  `intel_runtime_pm_disable_interrupts` and
  `intel_runtime_pm_enable_interrupts` (`intel_gt_reset` 1150-1161, around a
  GPU reset that clobbers the display) are compiled as
  `ciuki_i915_reset_irq_disable/enable` (`display.c`), which call upstream's
  functions (`i915_irq.c` 4614-4640) when the owner lent the display and do
  nothing on the window lease of rounds 1-10 (whose reset wrote no
  interrupt, error-mask or `PIPESTAT` register; those two functions were
  empty stand-ins until this round). The source file is unchanged.
- **Overlay** (`include/ciuki_i915_display.h`, included by the overlay; the
  one-line headers `linux/{dmi,pwm,backlight,async,acpi,console,sysrq,input,
  time,tty}.h`, `acpi/{video,button}.h`, `asm/vga.h`, `media/cec-notifier.h`):
  Linux's own answers for options CiukiOS builds without (`CONFIG_DMI`,
  `CONFIG_PWM`, `CONFIG_ACPI_VIDEO`, `CONFIG_VGA_ARB`, `CONFIG_DEBUG_FS`,
  `CONFIG_CEC_NOTIFIER`: the stubs of `include/linux/dmi.h`, `pwm.h`,
  `include/acpi/video.h`, `vgaarb.h`), `CONFIG_BACKLIGHT_CLASS_DEVICE` on
  with the class device kept by `display.c` (no sysfs, no notifier chain),
  wait-queue entries of a sleeping task (`DEFINE_WAIT`, `prepare_to_wait`,
  `finish_wait`, bit wait queues), three bitmap operations, `inb`/`outb` on
  the owner's VGA port lease, `pci_map_rom` on the owner's video BIOS image,
  `request_irq` through the port's wrapper. Differences from Linux: no DMI
  table (no quirk table matches), no external PWM, no ACPI OpRegion (the VBT
  comes from the ROM image or upstream's defaults), VGA ports only in
  0x3c0-0x3df and only with the lease.
- **Glue** `display.c`: the display stages of `i915_driver_probe` and
  `i915_driver_remove` in upstream's order (the stages and what is not
  called are listed in its header); interrupts stay polled (`IER` never
  written): the layer's one action is the port's handler, which calls the
  handler `intel_irq_install` registered and then signals the breadcrumbs as
  before. `probe.c`: `intel_uncore_mmio_debug_init_early`, `intel_pm_setup`,
  the display locks, `intel_power_domains_init`, `intel_irq_init`,
  `intel_init_display_hooks` and `intel_init_clock_gating_hooks` run for
  every bind (software state, as upstream's early probe); a bind without the
  display is set up as a device without display the way
  `intel_device_info_runtime_init` does (432-444), without calling it (it
  reads the display raw clock), with an initialised empty mode
  configuration; with the display, `intel_device_info_runtime_init`,
  `intel_init_clock_gating` and the display stages run where upstream runs
  them, the whole GTT is the module's (the firmware's entries recorded and
  put back at the hand-back), and upstream's `intel_plane_initial.c` takes
  the firmware plane over in place of the round 9-10 stand-in.
  `device.c`: the `drm_driver` has `DRIVER_MODESET | DRIVER_ATOMIC`,
  `dumb_create`, `dumb_map_offset`, `lastclose` and the
  `GET_PIPE_FROM_CRTC_ID` and `SET_SPRITE_COLORKEY` ioctls as upstream; the
  overlay ioctls stayed NULL until plan P4e (since fx-intelops round 2 of
  2026-12-03 they are `display/intel_overlay.c`'s, `DRM_MASTER`); the module
  record declares
  `LINUXDRM_KMS_PROVIDER` with `LINUXDRM_SVC_KMS | LINUXDRM_SVC_VBLANK`.
- **Glue** `excluded_display.c`: 216 functions of units not compiled, in
  three kinds: 133 EXCLUDED (a fault if reached), 70 ABSENT (the upstream
  function returns at once on gen2/gen3; the condition is cited at each),
  and 13 whose upstream body is reproduced for the gen2/gen3 branch because
  these chips do run them: `intel_pps_setup`, `intel_pps_unlock_regs_wa`,
  `assert_pps_unlocked` (`display/intel_pps.c` 1464-1554),
  `intel_hdmi_infoframe_enable` (one `(int)` cast for the glue's
  `-Wsign-compare`), `intel_hdmi_limited_color_range` (`intel_hdmi.c`
  580-600, 2148-2174), `intel_drrs_type_str`, `intel_crtc_drrs_init`
  (`intel_drrs.c` 50-62, 294-299, without the downclock work),
  `intel_dp_mst_is_slave_trans` (`intel_dp_mst.c` 1011-1015),
  `intel_shared_dpll_init`, `intel_dpll_dump_hw_state` (`intel_dpll_mgr.c`),
  `intel_dbuf_init` with its state duplicate/destroy functions
  (`skl_watermark.c` 3300-3348), `drm_dsc_dp_rc_buffer_size`
  (`drivers/gpu/drm/display/drm_dsc_helper.c` 61-77) and
  `intel_runtime_pm_get_raw`. `excluded.c` loses the 20 stand-ins whose
  units are now compiled.
- **Glue** `present.c`: with the display the present client is an internal
  DRM client (`drm_client_init`/`drm_client_register`, released by its
  unregister callback) whose requests are the ioctl functions called with
  its file; PRESENT reads the committed primary plane's framebuffer under
  the mode-setting locks and copies into it in one layer operation, refused
  while a file is the DRM master (`drm_master_internal_acquire`).
  `verifier.c`: the present client's scan-line wait is admitted for the pipe
  and lines of that scanout. `display.c`: `i915_port_display_suspend` and
  `_resume`, upstream's system suspend/resume steps (`i915_driver.c`
  1154-1440) without the PCI power steps, plus the firmware's GTT entries
  and VGA plane state for the firmware's turn; `device.c`: the port's `open`
  refuses a new file in between (CiukiOS glue).
- **fbdev console** (section 22.9): `display/intel_fbdev.c` and
  `drivers/gpu/drm/drm_fb_helper.c` are compiled unchanged, the second
  against upstream's `include/linux/fb.h` (the layer's `linux/fb.h` is a
  reduced one for other families: the module's `include/linux/fb.h` is a
  two-line wrapper that includes the vendored file by the path the recipe
  passes as `CIUKI_I915_LINUX_FB_H`, after undefining the two macros the
  layer header and upstream's both define). Overlay additions
  (`ciuki_i915_display.h`): `CONFIG_FB`, `CONFIG_DRM_FBDEV_EMULATION`,
  `CONFIG_DRM_FBDEV_OVERALLOC` 100 and `CONFIG_FB_DEFERRED_IO` (as the i915
  Kconfig selects them), `console_lock` and its companions as no-ops (one
  layer operation runs at a time; there is no fbcon), the sysrq and
  `async_schedule` answers (`async_schedule` runs its function at once, as
  Linux may), and the stubs Linux has for the options off. **Glue**
  `fbdev.c`: the functions of `drivers/video/fbdev/core` those two units
  call, for a system whose console is the Ciuki desktop:
  `framebuffer_alloc`/`framebuffer_release` (as `fbsysfs.c` 36-94),
  `register_framebuffer` (records the one `fb_info` and calls its
  `fb_set_par` as fbcon does when it takes a framebuffer over,
  `fbcon.c fbcon_init` 1092-1093),
  `unregister_framebuffer`, `fb_set_suspend`, `fb_alloc_cmap` and
  `fb_dealloc_cmap`; the drawing, deferred-I/O and `sys_`/`cfb_` entry
  points are faults if reached (nothing calls an `fb_ops` drawing hook:
  the desktop draws in the mapping). The same file carries the owner's
  console seam (`i915_port_console`, `_console_blank`, `_console_mode`):
  mode changes select the size through the connector command-line mode
  upstream's `drm_fb_helper` honours (`drm_client_modeset.c
  drm_connector_pick_cmdline_mode` 162-232), then run upstream's own
  `drm_fb_helper_hotplug_event` (same framebuffer) or `intel_fbdev_fini` +
  `intel_fbdev_init` + `intel_fbdev_initial_config_async` (a larger
  framebuffer); a fixed panel is driven at a size below its native mode by
  a user mode from `drm_cvt_mode` on its CRTC, the way the DDX's
  `intel_output_panel_edid` scaled modes reach the kernel
  (xf86-video-intel 2.21.15 `src/uxa/intel_display.c` 961-1004, set with
  `drmModeSetCrtc` at 503).
- **Later in round 11** (contract 22.9-22.11; no upstream file changed):
  - *Overlay* (`ciuki_i915_display.h`): `queue_work` on `system_highpri_wq`
    from inside a work item runs the work at once. Only
    `display/intel_display.c intel_atomic_commit_tail` (7665-7666) queues
    there in this module (the old state's cleanup, deferred upstream "to not
    impede the current task"). The next commit but one on the same CRTC
    waits for it (`drm_atomic_helper.c stall_checks`, 10 s, then
    "cleanup_done timed out"); a hotplug or poll work commits three times in
    a row when its fbdev reconfiguration probes the TV connector (a load
    detection: two commits on a free pipe) and then commits the console.
    Linux runs the cleanup on another worker meanwhile; the layer runs one
    work item at a time. Outside a work item nothing changes.
  - *Glue* `probe.c`: with the display lent `i915_ggtt_enable_hw` runs at
    upstream's place (`i915_driver_hw_probe` 638); `glue.c` admits its one
    configuration write on gen2 (`intel-gtt.c intel_gmch_enable_gtt`: the
    bridge's `I830_GMCH_CTRL` word with exactly `I830_GMCH_ENABLED` added;
    not written when the bit is already set). The teardown frees the
    deferred objects before the memory regions go
    (`i915_gem_drain_freed_objects`, then
    `intel_memory_regions_driver_release`): upstream's unwinding of a failed
    `i915_gem_init` has the opposite order (954-958) and relies on the free
    work having run on its worker; here queued work runs at wait steps only
    (found as a use after free by the host model). The polled interrupt
    wrapper does nothing while the firmware has the display.
  - *Glue* `display.c`: the return from the firmware calls
    `i915_ggtt_enable_hw` first (`i915_drm_resume` 1312) and stops with
    `-EIO`, the display still handed over, when it fails (upstream logs and
    goes on); the early half of the return runs once per hand-over so the
    call may be repeated. `release_inherited_state`: a probe that failed
    after the hardware state readout is unwound without
    `drm_atomic_helper_shutdown` (the firmware's picture stays for the
    generic driver), so the pins and references the readout took are
    released the way the commit paths release them
    (`intel_plane_unpin_fb`, `intel_frontbuffer_track(old, NULL, bit)`, the
    connector reference of a connector state that loses its CRTC); no
    register is written. The panel backlight seam
    (`i915_port_backlight`, `_set`): Linux's `backlight_device_set_brightness`
    and `actual_brightness` on the class device `intel_backlight.c`
    registers. `device.c`: the port's `unlocked_ioctl` is `drm_ioctl`
    behind one check: while the firmware has the display every ioctl of an
    open file answers `-EBUSY` (the part Linux's process freezer plays;
    CiukiOS glue).
  - *Glue* `fbdev.c`: a mode change whose framebuffer must grow first
    obtains and gives back the memory of the new one, as `intelfb_alloc`
    would allocate it, while the current one is held (the DDX's order,
    `intel_xf86crtc_resize` 1551-1562); `-ENOMEM` leaves the console
    untouched. `i915_port_output`: a connector's forced probe with its
    modes (`fill_modes`, as `drm_mode_getconnector` for the master), the
    layer's `linuxdrm_kms_output` records. A console blank is refused
    while the firmware has the display.
- **Upstream defects met** (not patched beyond 0002):
  1. `display/intel_dvo.c intel_dvo_init` leaks the connector state
     `intel_connector_alloc` allocated when no DVO transmitter answers (it
     frees the connector alone, 548): one small block per bind of a gen2
     chip without a transmitter, suppressed by count in the host test
     (`display-gen2`), not patched.
  2. `display/intel_hotplug.c i915_hpd_poll_init_work` (623-632) hands
     `connector->polled` to the DRM core only for connectors with a hotplug
     pin, so a connector without one (VGA on every gen2/gen3 chip but the
     945 family, TV) is never polled although its driver asks for
     `DRM_CONNECTOR_POLL_CONNECT` (`intel_crt.c` 1074, `intel_tv.c` 1958):
     a monitor plugged in after the bind is found at the next forced probe
     only. Not patched: `i915_port_output` is that probe (Display
     Properties' rescan).
  3. `i915_driver.c i915_driver_probe`'s unwinding of a failure after the
     hardware state readout (944-948, "FIXME clean up the error path")
     destroys plane states that still pin their framebuffer's vma (a WARN
     in `intel_plane_destroy_state`, the object and its stolen range kept)
     and connectors whose state still holds their reference ("connector
     leaked"). Not patched: the glue releases them before upstream's
     removal functions run (`display.c release_inherited_state`).
- **Shared layer** (listed for fx-gpuplat): `struct seq_file` gains
  `private` and `struct device` a `power.is_suspended` flag
  (`ciuki_linuxdrm.h`: fields upstream units read; no behaviour); one
  `struct pid` object per process while referenced (`port.c ldrm_set_pid`,
  `ldrm_put_pid`: upstream's `drm_master_check_perm` compares the pointers,
  so a former master could not set the master again once another client had
  used the layer); `linuxdrm_call_user` (`linuxdrm.h`, `device.c`):
  `linuxdrm_call` with a user accessor for an in-kernel client's requests.
  For the console (`port.c`, `ciuki_linuxdrm.h`): a work item run at a wait
  step whose first `mutex_lock` meets a mutex the waiting code holds is put
  back on its queue and run when the lock is free (it was a "self-deadlock"
  fault; Linux would run it on another thread that sleeps on the mutex);
  `flush_workqueue` runs the items of that queue alone (it ran every queue,
  so a flush of the commit-cleanup queue from inside a commit ran unrelated
  works under the commit's locks); `ldrm_work_after_locks(work)` marks a
  work the layer starts only when no layer mutex is held (the i915 glue
  marks upstream's hotplug, poll-init, fbdev-suspend and output-poll works,
  which on Linux run on threads that block on the mode-setting locks).
  Known limit, unchanged: a work item cannot wait for another work item to
  finish (`fbdev.c` flushes the commit-cleanup queue after each console
  commit for that reason).

When a later round must change an upstream file, the hunk is listed here with
its reason, as a patch file under `src/kernel/drivers/video/intel2d/i915/patches/`.

## Round 12

`0003-fbdev-transaction-seam.patch` appends the platform include
`ciuki_i915_fbdev.inc` to intel_fbdev.c. It exposes allocate/pin/map,
adopt and discard operations over the private intel_fbdev record, using
unchanged intelfb_create and the original cleanup. No upstream algorithm
is replaced. Display Properties commits through a separate internal DRM
client before adopting the candidate. The layer no longer restarts work
callbacks on mutex contention; only explicitly marked work defers before
entry. Its four built-in workqueues now have distinct identities.

The candidate cleanup drops its framebuffer reference with drm_framebuffer_put,
not RMFB: a resize within the same allocation still uses that framebuffer.
It balances the extra iomap pin before releasing the candidate. The regular
io_mapping_map_wc seam now returns NULL on failure, as i915_vma_pin_iomap
checks; only the one-page atomic/local forms use the bounded sink. Resume
checks platform authority between stages and contains a late loss before
readout; no upstream file is changed for these platform checks.

## fx-intelops Round 3 continuation: original GEM_MMAP

No new upstream patch or source import. The family overlay delegates
vm_mmap/find_vma/mmap_write_lock_killable to the shared DRM file/VMA
service. This executes the unchanged 6.1.100 `gem/i915_gem_mman.c` handler,
including its WC-protection adjustment. A missing caller mapping
transport returns ENODEV, and no kernel pointer reaches an ordinary
process ioctl. The shared adaptation and native-mmap model are recorded
in `third_party/linux-drm-6.1.100/PATCHES.md`.

## fx-intelops persistent-owner native transport

No upstream hunk. `intel2d/i915_kms.inc: intel_i915_ddx_services` installs
the shared native primary-file transport on this persistent provider,
requiring complete caller VM callbacks. The original operation hooks
exclude/republish the console across master changes; shutdown refuses
retained files/maps before module removal. A binding generation survives
scanout changes. Failed console publication reaches the native caller;
a consumed close token retries without releasing the Linux file twice.
Refused module removal preserves the installed service for re-entry.
This is host-tested platform glue, not a kernel lazy-VM
implementation or full UXA/DDX admission. Source decisions and exact
upstream master/event/GEM_MMAP references are recorded in the latest
continuation of `docs/design/intel-ddx-port.md`.

## fx-intelops complete shared DMI matching

`include/ciuki_i915_display.h` now imports the exact shared Linux 6.1.100
DMI declarations instead of its former always-no-match functions. The
shared layer owns BIOS/SMBIOS scan, complete field/device/OEM decoding and
the original matcher/callback routines on a binding-owned snapshot. All
original i915 DMI tables and callbacks remain unchanged. The actual AOpen
no-LVDS callback in `display/intel_lvds.c` is exercised on 915GM, beside
the nonmatching connected panel and repeated suspend/resume/bind cycles.
No original i915 source byte, source list, register or reset sequence is
changed. Shared decoder adaptations and the DRM minor OOM cleanup patch
are enumerated in `third_party/linux-drm-6.1.100/PATCHES.md`.
The original OpRegion VBT and mailbox services remain implementation work;
this shared metadata service alone does not admit operational UXA/DDX.

## fx-intelops native kernel mapping continuation

No upstream file, patch hunk or unit list changes. The persistent owner's
`intel_i915_ddx_services(services, NULL)` selects the shared native kernel
CPU/GTT mapper on its existing device. `intel_i915_ddx_call` supplies the
guarded callback and display reservation. The original GEM/file VMA fault,
fence, reset, mode-setting and firmware sequences are unchanged. Default
installation/master/lastclose and ten-chip VM/fault fixtures are host
evidence; they do not supply full UXA/DRI1 or OpRegion admission.

## fx-intelops final round (2026-12-19): the ACPI OpRegion

No upstream hunk; two whole units added. `drivers/gpu/drm/i915/display/intel_opregion.c`
(git blob caa07ef34f21ef75fb53a0ea6b8d4649161f8038) and `display/intel_acpi.c`
(blob 9df78e7caa2bd7886c4df3376802179f6be91532) are vendored byte-identical
from v6.1.100 (`SHA256SUMS`, `UPSTREAM.json` record `intelops_final_opregion`)
and compiled by the recipe's `DISPLAY` list, as `i915-$(CONFIG_ACPI)` of the
i915 Makefile (263-265) adds them. The family overlay
(`include/ciuki_i915_display.h`) turns on `CONFIG_ACPI` and `CONFIG_ACPI_VIDEO`
(i915 Kconfig 22-29: DRM_I915 selects ACPI_VIDEO if ACPI) and supplies the
ACPI vocabulary those units name: `ACPI_HANDLE`/`ACPI_COMPANION` answer NULL
(CiukiOS attaches no ACPI companion to the PCI device, so `_DSM` and the
connector firmware nodes are never evaluated: `intel_dsm_detect`,
`intel_dsm_get_bios_data_funcs_supported` and
`intel_acpi_assign_connector_fwnodes` take their upstream no-handle exits),
and include/acpi/video.h's backlight type from the shared layer's port of
`drivers/acpi/video_detect.c` autodetection. The shared layer adds memremap
of firmware memory (kernel/iomem.c) and the ACPI notifier chain
(drivers/acpi/event.c, kernel/notifier.c); see
`third_party/linux-drm-6.1.100/PATCHES.md`. CiukiOS glue calls the unchanged
entry points at upstream's places: `intel_opregion_setup` after
`i915_ggtt_enable_hw` (i915_driver.c 674), `intel_register_dsm_handler` /
`intel_unregister_dsm_handler` (757, 774), `intel_opregion_suspend(PCI_D1)` /
`intel_opregion_resume` around the firmware hand-over (1200-1201, 1356), and
`intel_opregion_unregister` from `intel_display_driver_unregister` (or at a
failed probe's teardown). The ASLE interrupt is upstream's
(`i915_irq.c` I915_ASLE_INTERRUPT and the PIPESTAT BLC event).

## fx-intelops round 2 (2026-12-19): the ioctl table's handlers, no new patch

No upstream hunk; four whole units added, vendored byte-identical from tag
v6.1.100 of https://github.com/gregkh/linux (bytes from
`https://raw.githubusercontent.com/gregkh/linux/v6.1.100/<path>`, git blob ids
equal to the GitHub contents API; `SHA256SUMS`, `UPSTREAM.json` record
`intelops_round2_ioctls`): `drivers/gpu/drm/i915/i915_ioctl.c` (with
`i915_ioctl.h`), `i915_query.c` (with `i915_query.h`), `i915_perf.c` and
`gt/intel_sseu.c`, all `i915-y` units of the i915 Makefile, compiled by the
recipe's `IOCTLS` list. `device.c`'s table now names upstream's handlers with
upstream's flags (`i915_driver.c` 1883-1891): `I915_REG_READ`
`i915_reg_read_ioctl`, `I915_PERF_OPEN`/`ADD_CONFIG`/`REMOVE_CONFIG`
`i915_perf_*_ioctl`, `I915_QUERY` `i915_query_ioctl`, each
`DRM_RENDER_ALLOW`. On gen2/gen3 they answer as Linux 6.1 does: `REG_READ`
`-EINVAL` (its whitelist, `RING_TIMESTAMP`, starts at graphics version 4),
the PERF ioctls `-ENOTSUPP` (`i915_perf_init` sets no OA operation below
Haswell, so `perf->i915` stays NULL), `QUERY` the engine list (RCS0) and the
system memory region with data, `-ENODEV` for topology (no slices),
perf configs, the hwconfig blob and geometry subslices.

CiukiOS glue at upstream's places: `i915_perf_init` before
`intel_gt_assign_ggtt` (`i915_driver_hw_probe` 612, `probe.c`),
`i915_perf_fini` where `i915_driver_hw_remove` runs (712, `probe.c`
teardown, also the probe's `err_perf` unwinding), `i915_perf_register`
after `drm_dev_register` and `i915_perf_unregister` before
`drm_dev_unregister` (747, 784, `device.c`), and
`i915_perf_sysctl_register`/`_unregister` in the module's init functions
(`i915_module.c` 73-74, `probe.c`). `I915_PARAM_PERF_REVISION` now comes
from `i915_perf.c`'s own `i915_perf_ioctl_version`.

Overlay additions (`include/ciuki_i915_overlay.h`, upstream semantics):
`lib/bitmap.c` `bitmap_from_arr32` (both word sizes), `bitmap_intersects`,
`bitmap_shift_right` and `include/linux/bitmap.h` `bitmap_copy_clear_tail`;
`kernel/time/hrtimer.c` `hrtimer_forward` and `hrtimer_forward_now` on the
overlay's hrtimers (resolution one tick, `LOW_RES_NSEC` without
`CONFIG_HIGH_RES_TIMERS`); `poll_wait` as `include/linux/poll.h`'s function
instead of the layer's function-like macro, which would expand the stream
operation call `stream->ops->poll_wait(...)`; `fs/anon_inodes.c`
`anon_inode_getfd` over the overlay's descriptor policy (no descriptor to
give: `-EOPNOTSUPP`, never reached on gen2/gen3); `lib/uuid.c`
`uuid_is_valid`; `struct kobj_attribute` with its `show`/`store` members
(`include/linux/kobject.h` 143-149); `include/linux/sysfs.h` without
`CONFIG_SYSFS` (`sysfs_create_group` 0, `sysfs_remove_group` nothing,
`sysfs_attr_init` empty) and `S_IRUGO`; `include/linux/sysctl.h` without
`CONFIG_SYSCTL` (`struct ctl_table`, `register_sysctl` NULL,
`unregister_sysctl_table` nothing).

`excluded.c`: `kobject_create_and_add`/`kobject_put` (`lib/kobject.c`) and
`intel_gt_clock_interval_to_ns`/`intel_gt_ns_to_clock_interval`
(`gt/intel_gt_clock_utils.c`) are EXCLUDED: only `i915_perf.c`'s OA paths
name them, after `perf->i915` is set; `sysctl_vals` and
`proc_dointvec_minmax` (`-ENOSYS`) are `kernel/sysctl.c`'s definitions
without `CONFIG_PROC_SYSCTL`. The former stubs of `intel_sseu.c`
(`intel_sseu_info_init`, `intel_sseu_dump`, `intel_sseu_subslice_total`,
`intel_sseu_get_hsw_subslices`, `intel_slicemask_from_xehp_dssmask`) and of
`i915_perf_ioctl_version` are gone: the compiled units define them
(`intel_sseu_info_init` has no branch below Haswell, so the topology stays
empty, as before).

## fx-intelops round 2, addendum 2 (2026-12-19): the layer's backlight class

No upstream hunk. `CONFIG_BACKLIGHT_CLASS_DEVICE` stays on, but the class is
no longer the overlay's private copy kept by `display.c`: `ciuki_i915_display.h`
includes the shared layer's `ciuki_linuxdrm_backlight.h`
(`src/kernel/drivers/video/linuxdrm/backlight.c`, Linux v6.1.100
`drivers/video/backlight/backlight.c`, see
`third_party/linux-drm-6.1.100/PATCHES.md`), and `display/intel_backlight.c`
links to it unchanged: `intel_backlight_device_register` (941-1021)
registers `intel_backlight` only when `acpi_video_backlight_use_native()`
answers true (958, `drivers/acpi/video_detect.c` compiled whole in the
layer), and `intel_backlight_device_unregister` (1023-1031) removes it. The port's
backlight seam (`i915_port_backlight`, `_set`) finds the binding's device
through the layer (`ldrm_backlight_of`), and `i915_port_stats` counts them
(`ldrm_backlight_count`). The layer publishes the device to the kernel's
NATIVE brightness method (`core/backlight.c`, third after ACPI video and
the ThinkPad NVRAM level), so call 73 and the ACPI video bus's brightness
notifications reach it; `asle_set_backlight` (`intel_opregion.c` 470-474)
still ignores the firmware's ASLE requests when the type is native. The
SWSCI configuration word (E8h) is written through the owner with the
display lent (lead decision 4b; `glue.c`, `driver.c` admits only SCISEL and
GSSCIE changes), and the firmware's IGD handlers reach the OpRegion and
E4h/E8h through the ACPI runtime's grant (`src/kernel/acpi/regions.c`).

## fx-intelops round 3 (2026-12-19): brightness precedence

No upstream hunk. Addendum 2's "third after ACPI video and the ThinkPad NVRAM
level" is superseded by the lead's round-3 decision: the kernel's method
service ranks the published `intel_backlight` as
`__acpi_video_get_backlight_type` does (ACPI video, unless Windows 8+
firmware prefers native; then native; then the vendor method), so on
firmware without ACPI brightness control `intel_backlight` replaces the
ThinkPad NVRAM level and the ThinkPad level stays off
(`third_party/linux-drm-6.1.100/PATCHES.md`, round 3).

## fx-intelops round 4 (2026-12-20): the X server's scanout and flink

No upstream hunk. The owner's X server (`intel2d/i915_uxa.inc`) needs two
glue functions:
- `i915_port_scanout` (`i915/fbdev.c`) reads the front the master's
  framebuffer puts on the planes, under `drm_modeset_lock_all`. Every
  configured CRTC (`drm_crtc_state.enable`) must have that object as its
  primary plane's framebuffer, through the GGTT view the module pinned
  (`intel_plane_state.ggtt_vma`, `intel_plane_pin_fb`; on gen2/gen3 a tiled
  scanout is fenced, `intel_pin_and_fence_fb_obj`). The function returns the
  offset, pitch, format and the aperture bus address. `enable` and not
  `active`: the master's DPMS off (`drm_atomic_connector_commit_dpms`) clears
  only `active`, and the plane keeps its framebuffer and pinned view
  (`intel_plane_copy_uapi_to_hw_state` 328, `intel_prepare_plane_fb`
  1027-1031).
- `i915_port_flink` (`i915/present.c`) names a client's object for the
  server with `drm_gem_flink_ioctl`. An object the adapter holds without a
  handle gets a temporary handle on the owner's present file
  (`drm_gem_handle_create`). In Linux a flink name lives only while the
  object has a handle: the last handle's close removes it
  (`drm_gem.c` `drm_gem_object_handle_put_unlocked` 218-219,
  `drm_gem_object_handle_free` 182-191), and `drm_gem_open_ioctl` finds
  names only in `object_name_idr` (870). So the temporary handle stays
  until the server's copy has opened and released the object
  (`i915_port_flink_put`, after `intel_uxa_present`). Closing it right
  after the flink made the server's GEM_OPEN fail with -ENOENT.
- `i915_port_scanout` (`i915/fbdev.c`) also records which file committed
  the scanout while it is the DRM master (`drm_is_current_master`), the
  pipes of its active CRTCs and each pipe's visible lines (the mode's
  `vdisplay`, at most the framebuffer's height). `i915_port_server_clear`
  forgets them when the owner's server leaves or stops (LeaveVT, close),
  inside the port's section. `ciuki_i915_server_client` answers for the
  verifier (below).

The CiukiOS gen2/gen3 batch verifier (`i915/verifier.c`, decision D5 of
`docs/design/f7-family-intel-gen2-gen3.md`) admits
`MI_LOAD_SCAN_LINES_INCL` and `MI_WAIT_FOR_EVENT` from that file, which is
what `I830DRI2CopyRegion` (xf86-video-intel 2.21.15 `src/uxa/intel_dri.c`
427-545) emits before its copy: two loads of one pipe (bit 20 of the first
dword selects pipe B) whose pipe must be one the server scans out and whose
lines must lie within that pipe's visible lines, then one wait on the same
pipe's scan-line window event (`MI_WAIT_FOR_PIPEA_SCAN_LINE_WINDOW` bit 1,
`MI_WAIT_FOR_PIPEB_SCAN_LINE_WINDOW` bit 5). Before this round only the
owner's own present client could emit the sequence. Each wait now needs its
own pair of loads, for the present client too (`present.c` emits one pair
per wait). A wait without its loads, on the other pipe, or on a pipe the
server does not scan out is refused (-EACCES), as before for any other
client.
