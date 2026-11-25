# Changes to the upstream Linux v6.1.100 files

Every file in this directory is byte-identical to the file of the same path
in `linux-6.1.100.tar.xz` (SHA256SUMS; tests/host/test_i915_port.py checks
every hash on each run). The one change to upstream code (round 4) is a
patch applied exactly (`patch --fuzz=0`) to a copy in
`build/external/linux-i915-6.1.100-ciuki` by the recipe
(`src/kernel/drivers/video/intel2d/i915/build.py`, `PATCHES`), as fx-svga's
vmwgfx recipe does; the vendored bytes stay unchanged.

## Patches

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
  NULL entries, which `drm_ioctl` answers `-EINVAL`), the
  `struct linuxdrm_module` and its probe/remove glue around `linuxdrm_bind`.
  Round 7: `i915_port_gtt_copy` (the adapter's GTT_COPY request, the platform's
  PRESENT), the fenced GTT view of an object a CiukiOS client cannot map: the
  fence's X-tile address translation (`i915_tiling_ok`'s tile widths) and the
  module's detected bit-6 swizzle (`detect_bit_6_swizzle`), bit 17 from each
  page's physical address as `i915_gem_object_do_bit_17_swizzle` reads it,
  with `i915_gem_shmem_pread/pwrite`'s waits, locking and cache rule
  (contract 18.3).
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

When a later round must change an upstream file, the hunk is listed here with
its reason, as a patch file under `src/kernel/drivers/video/intel2d/i915/patches/`.
